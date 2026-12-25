// Quicksave - standalone tick hook.
//
// The mod needs a tick on the game's script thread. The script interpreter
// (`script_tick`, 0x3DE2550) calls 0x671590 unconditionally once it is past its
// state check. That E8 is patched to a nearby thunk which runs
// quicksave::on_game_tick() and then tail-jumps to the original callee.
// Hooking a call site deeper in the function is independent of any entry hook
// another mod may install, so nothing else has to cooperate.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Hook.hpp"

#include "Common.hpp"

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace quicksave {
namespace {

// First unconditional call in script_tick (0x3DE2550), verified against the
// 1.0.2.1 disassembly: 0x3DE25C2 E8 -> 0x671590.
constexpr uint64_t kScriptTickCallSiteRva = 0x3DE25C2;
constexpr uint64_t kScriptTickCallTargetRva = 0x671590;

uint8_t* g_site = nullptr;
uint8_t* g_thunk = nullptr;
uint8_t g_original[5]{};
bool g_active = false;

void put8(uint8_t*& p, uint8_t value) { *p++ = value; }
void put32(uint8_t*& p, uint32_t value)
{
    std::memcpy(p, &value, sizeof(value));
    p += sizeof(value);
}
void put64(uint8_t*& p, uint64_t value)
{
    std::memcpy(p, &value, sizeof(value));
    p += sizeof(value);
}

// A page within +-1 GiB of target, for rel32 jumps and calls. The title image
// is well under a gigabyte, so a page near one address stays in rel32 reach of
// the others.
uint8_t* alloc_near(uint64_t target, size_t size)
{
    constexpr uint64_t kReach = 0x40000000ull;
    const uint64_t lo = target > kReach ? target - kReach : 0x10000;
    const uint64_t hi = target + kReach;
    const uint64_t preferred = (target + 0x10000000ull) & ~0xFFFFull;
    for (uint64_t at = preferred; at < hi; at += 0x10000) {
        if (void* p = VirtualAlloc(reinterpret_cast<void*>(at), size,
                                  MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE))
            return static_cast<uint8_t*>(p);
    }
    const uint64_t down = target > 0x10000000ull ? target - 0x10000000ull : lo;
    for (uint64_t at = down & ~0xFFFFull; at > lo; at -= 0x10000) {
        if (void* p = VirtualAlloc(reinterpret_cast<void*>(at), size,
                                  MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE))
            return static_cast<uint8_t*>(p);
    }
    return nullptr;
}

// The shared tick-thunk shape (this mod's and larp-exit-game's are
// identical): register saves, mov rax, tick; call rax, restores, jmp rel32.
bool looks_like_tick_thunk(uint64_t at)
{
    if (!readable64(at, 37))
        return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(at);
    static constexpr uint8_t kPrefix[12] = {
        0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x48, 0x83, 0xEC, 0x08, 0x48, 0xB8};
    return std::memcmp(p, kPrefix, sizeof(kPrefix)) == 0 && p[20] == 0xFF && p[21] == 0xD0 &&
           p[32] == 0xE9;
}

// Runs in place of the patched call: save the volatile argument registers,
// run the mod tick, restore them and tail-jump to the original callee.
bool build_thunk(uint8_t* thunk, uint64_t tick_fn, uint64_t target)
{
    uint8_t* p = thunk;
    put8(p, 0x51);                                      // push rcx
    put8(p, 0x52);                                      // push rdx
    put8(p, 0x41); put8(p, 0x50);                        // push r8
    put8(p, 0x41); put8(p, 0x51);                        // push r9
    put8(p, 0x48); put8(p, 0x83); put8(p, 0xEC); put8(p, 0x08); // sub rsp, 8
    put8(p, 0x48); put8(p, 0xB8); put64(p, tick_fn);     // mov rax, tick
    put8(p, 0xFF); put8(p, 0xD0);                        // call rax
    put8(p, 0x48); put8(p, 0x83); put8(p, 0xC4); put8(p, 0x08); // add rsp, 8
    put8(p, 0x41); put8(p, 0x59);                        // pop r9
    put8(p, 0x41); put8(p, 0x58);                        // pop r8
    put8(p, 0x5A);                                      // pop rdx
    put8(p, 0x59);                                      // pop rcx
    put8(p, 0xE9);                                      // jmp target
    const int64_t rel = static_cast<int64_t>(target) -
                        static_cast<int64_t>(reinterpret_cast<uintptr_t>(p) + 4);
    if (rel < INT32_MIN || rel > INT32_MAX)
        return false;
    put32(p, static_cast<uint32_t>(rel));
    if (!FlushInstructionCache(GetCurrentProcess(), thunk, static_cast<SIZE_T>(p - thunk))) {
        log_info("hook: cannot flush the thunk instruction cache");
        return false;
    }
    return true;
}

bool hook_script_tick(uint64_t base)
{
    g_site = reinterpret_cast<uint8_t*>(base + kScriptTickCallSiteRva);
    const uint64_t target = base + kScriptTickCallTargetRva;
    if (g_site[0] != 0xE8) {
        log_info("hook: script tick call site is not an E8");
        return false;
    }
    int32_t original_rel = 0;
    std::memcpy(&original_rel, g_site + 1, sizeof(original_rel));
    const uint64_t to = reinterpret_cast<uint64_t>(g_site + 5) + static_cast<int64_t>(original_rel);
    uint64_t jump_to = target;
    if (to != target) {
        // larp-exit-game hooks this same call site for its save-on-quit
        // tick. Whichever mod loads second chains onto the first mod's
        // thunk (recognised by shape): ours runs, then theirs, then the
        // original callee, so both ticks run regardless of load order.
        if (!looks_like_tick_thunk(to)) {
            log_info("hook: script tick call target changed");
            return false;
        }
        log_info("hook: chaining onto the existing tick thunk");
        jump_to = to;
    }
    std::memcpy(g_original, g_site, sizeof(g_original));

    g_thunk = alloc_near(base + kScriptTickCallSiteRva, 0x1000);
    if (!g_thunk) {
        log_info("hook: no thunk page within 2 GiB of the script tick");
        return false;
    }
    if (!build_thunk(g_thunk, reinterpret_cast<uint64_t>(&on_game_tick), jump_to)) {
        log_info("hook: script tick thunk target out of range");
        return false;
    }
    const int64_t delta = static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_thunk)) -
                          static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_site) + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) {
        log_info("hook: script tick thunk out of range");
        return false;
    }
    uint8_t patch[5];
    patch[0] = 0xE8;
    const int32_t rel = static_cast<int32_t>(delta);
    std::memcpy(patch + 1, &rel, sizeof(rel));
    DWORD old = 0;
    if (!VirtualProtect(g_site, sizeof(patch), PAGE_EXECUTE_READWRITE, &old)) {
        log_info("hook: cannot write the script tick call site");
        return false;
    }
    std::memcpy(g_site, patch, sizeof(patch));
    const bool flushed = FlushInstructionCache(GetCurrentProcess(), g_site, sizeof(patch)) != 0;
    DWORD ignored = 0;
    const bool restored = VirtualProtect(g_site, sizeof(patch), old, &ignored) != 0;
    if (!flushed || !restored) {
        // The patch bytes are in place but cleaning up after them failed.
        // Put the original call back; if even that protection change
        // fails, the (working) thunk is left in place and reported.
        log_info("hook: cleanup after patching the call site failed; restoring original bytes");
        DWORD now_old = 0;
        if (VirtualProtect(g_site, sizeof(patch), PAGE_EXECUTE_READWRITE, &now_old)) {
            std::memcpy(g_site, g_original, sizeof(g_original));
            FlushInstructionCache(GetCurrentProcess(), g_site, sizeof(g_original));
            DWORD ignored2 = 0;
            VirtualProtect(g_site, sizeof(patch), old, &ignored2);
            return false;
        }
        log_info("hook: original bytes could not be restored; patched thunk left in place");
    }
    return true;
}

} // namespace

bool install_hooks(uint64_t base)
{
    if (g_active)
        return true;
    if (!hook_script_tick(base))
        return false;
    g_active = true;
    log_info("hooks installed: script tick call site");
    return true;
}

bool hooks_installed() { return g_active; }

} // namespace quicksave

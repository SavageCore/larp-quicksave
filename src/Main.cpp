// Quicksave - standalone native mod: quick save and quick load keys.
//
// Loaded from the runner's mods folder as an ordinary DLL. A worker finds the
// title image, checks the build signature and installs the tick hooks.
//
// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from GPL-3.0-or-later larp-family reverse-engineering and probe
// work. The save key steers the title's own save (autosave dirty flag); the load key replays the
// pause-menu load action for the current slot.
// Keep every user-visible change in the README next to these files.

#include "Common.hpp"
#include "Hook.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>

namespace quicksave {
namespace {

std::atomic<bool> g_stop{false};
std::atomic<bool> g_tick_running{false};
HANDLE g_stop_event = nullptr;
HANDLE g_worker_thread = nullptr;
HANDLE g_instance_mutex = nullptr;

constexpr DWORD kScanRetryMs = 5000; // throttle VAS scans while the game loads
// 1.0.2.1 identity (COFF timestamp + image size).
constexpr uint32_t kExeTimeDateStamp = 0x6AF783D4u;
constexpr uint32_t kExeImageSize = 184995840u; // 0x0B06D000
// 18-byte build signature at the autosave tick entry: push rsi; push rdi;
// sub rsp,198h; cmp byte ptr [rip+disp],0 (the autosave stale flag); je.
// Verified against the 1.0.2.1 disassembly (dumpbin at VA 0x14289B800).
constexpr uint8_t kTickSig[18] = {
    0x56, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x01, 0x00, 0x00,
    0x80, 0x3D, 0x0C, 0x16, 0x03, 0x05, 0x00, 0x74, 0x58,
};

// VAS scan for the game image (the runner maps the title without a loader
// entry, so GetModuleHandleW cannot find it). Pass 1 matches a mapped PE by
// COFF timestamp + image size. Pass 2 scans executable pages for the
// build-specific tick signature, for mappings with wiped headers.
// Returns null when nothing matches yet (game still loading); the caller
// retries later.
HMODULE scan_game_image()
{
    // Pass 1: PE header identity.
    for (const uint8_t* p = nullptr;;) {
        if (g_stop.load(std::memory_order_relaxed))
            return nullptr;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0)
            break;
        const uint8_t* const base = static_cast<const uint8_t*>(mbi.BaseAddress);
        const uint64_t end = reinterpret_cast<uint64_t>(base) + mbi.RegionSize;
        const bool readable = (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                              PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                              PAGE_EXECUTE_WRITECOPY)) != 0;
        if ((mbi.State == MEM_COMMIT) && readable && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
            mbi.RegionSize >= 0x1000 && base[0] == 'M' && base[1] == 'Z') {
            const uint32_t e_lfanew = *reinterpret_cast<const uint32_t*>(base + 0x3C);
            if (e_lfanew < mbi.RegionSize - 0x100) {
                const uint8_t* const pe = base + e_lfanew;
                if (pe[0] == 'P' && pe[1] == 'E' && pe[2] == 0 && pe[3] == 0 &&
                    *reinterpret_cast<const uint32_t*>(pe + 8) == kExeTimeDateStamp &&
                    *reinterpret_cast<const uint16_t*>(pe + 24) == 0x20B &&
                    *reinterpret_cast<const uint32_t*>(pe + 24 + 56) == kExeImageSize) {
                    return reinterpret_cast<HMODULE>(const_cast<uint8_t*>(base));
                }
            }
        }
        if (end <= reinterpret_cast<uint64_t>(p))
            break;
        p = reinterpret_cast<const uint8_t*>(end);
    }
    // Pass 2: build-specific tick signature in executable pages.
    for (const uint8_t* p = nullptr;;) {
        if (g_stop.load(std::memory_order_relaxed))
            return nullptr;
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0)
            break;
        const uint8_t* const base = static_cast<const uint8_t*>(mbi.BaseAddress);
        const uint64_t end = reinterpret_cast<uint64_t>(base) + mbi.RegionSize;
        const bool exec = (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                         PAGE_EXECUTE_WRITECOPY)) != 0;
        const bool readable = (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                                              PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                              PAGE_EXECUTE_WRITECOPY)) != 0;
        if ((mbi.State == MEM_COMMIT) && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && exec &&
            readable && mbi.RegionSize >= sizeof(kTickSig)) {
            const uint64_t n = mbi.RegionSize - sizeof(kTickSig) + 1;
            for (uint64_t i = 0; i < n; ++i) {
                if ((i & 0xFFF) == 0 && g_stop.load(std::memory_order_relaxed))
                    return nullptr;
                if (std::memcmp(base + i, kTickSig, sizeof(kTickSig)) != 0)
                    continue;
                // The signature sits at image base + tick RVA, in whatever
                // region it fell (a region-relative offset says nothing
                // about the RVA). The implied base must be the base of its
                // allocation — the title image is one mapping, which also
                // covers the runner-generated program whose image is a
                // little larger than the original (pass 1 then misses).
                const uint8_t* const va = base + i;
                if (va < reinterpret_cast<const uint8_t*>(kAutosaveTickRva))
                    continue;
                const uint8_t* const candidate = va - kAutosaveTickRva;
                if ((reinterpret_cast<uintptr_t>(candidate) & 0xFFFF) != 0)
                    continue;
                MEMORY_BASIC_INFORMATION at{};
                if (VirtualQuery(candidate, &at, sizeof(at)) == 0 || at.AllocationBase != candidate)
                    continue;
                return reinterpret_cast<HMODULE>(const_cast<uint8_t*>(candidate));
            }
        }
        if (end <= reinterpret_cast<uint64_t>(p))
            break;
        p = reinterpret_cast<const uint8_t*>(end);
    }
    return nullptr;
}

HMODULE find_game_base()
{
    if (HMODULE h = GetModuleHandleW(L"game_scarlett_master.exe"))
        return h;
    __try {
        return scan_game_image();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool wait_or_stop(DWORD ms)
{
    if (g_stop_event)
        return WaitForSingleObject(g_stop_event, ms) == WAIT_OBJECT_0;
    Sleep(ms);
    return g_stop.load(std::memory_order_relaxed);
}

// Rising-edge key detection: the async latch (& 1) OR a key-down edge.
bool key_pressed(int vk, bool& was_down)
{
    const SHORT keys = GetAsyncKeyState(vk);
    const bool down = (keys & 0x8000) != 0;
    const bool pressed = ((keys & 1) != 0) || (down && !was_down);
    was_down = down;
    return pressed;
}

void tick_body()
{
    const uint64_t base = g_game_base.load(std::memory_order_acquire);
    if (!base)
        return;
    static int s_ticks = 0;
    if (s_ticks < 3) {
        ++s_ticks;
        char hb[64];
        snprintf(hb, sizeof(hb), "tick alive #%d", s_ticks);
        log_info(hb);
    }
    static bool s_f5_down = false;
    static bool s_f6_down = false;
    if (key_pressed(g_config.save_vk, s_f5_down)) {
        char buf[48];
        snprintf(buf, sizeof(buf), "save key pressed (VK 0x%02X)", g_config.save_vk);
        log_info(buf);
        save_press(base);
    }
    if (key_pressed(g_config.load_vk, s_f6_down)) {
        char buf[48];
        snprintf(buf, sizeof(buf), "load key pressed (VK 0x%02X)", g_config.load_vk);
        log_info(buf);
        load_press(base);
    }
    save_tick(base);
    load_tick(base);
}

DWORD WINAPI worker(void*)
{
    // Let DllMain return and the loader lock clear before doing real work.
    if (wait_or_stop(500))
        return 0;
    g_instance_mutex = CreateMutexW(nullptr, FALSE, L"Local\\quicksave-mod");
    if (g_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        log_info("another quicksave instance is already loaded; standing down");
        return 0;
    }
    log_info("standalone " QUICKSAVE_VERSION " loaded");
    load_config();

    bool wait_logged = false;
    while (!g_stop.load(std::memory_order_relaxed)) {
        uint64_t base = g_game_base.load(std::memory_order_acquire);
        if (!base) {
            if (!wait_logged) {
                wait_logged = true;
                log_info("waiting for the title image");
            }
            HMODULE game = find_game_base();
            if (!game) {
                wait_or_stop(kScanRetryMs);
                continue;
            }
            base = reinterpret_cast<uint64_t>(game);
            g_game_base.store(base, std::memory_order_release);
            char buf[96];
            snprintf(buf, sizeof(buf), "game image at 0x%llX",
                     static_cast<unsigned long long>(base));
            log_info(buf);
        }
        if (!readable64(base + kAutosaveTickRva, sizeof(kTickSig))) {
            wait_or_stop(1000);
            continue;
        }
        if (std::memcmp(reinterpret_cast<const void*>(base + kAutosaveTickRva), kTickSig,
                        sizeof(kTickSig)) != 0) {
            log_info("unsupported game build, standing down (1.0.2.1 only)");
            break;
        }
        if (install_hooks(base))
            break;
        wait_or_stop(5000);
    }
    return 0;
}

} // namespace

// Serialised entry for every hook: nested calls are dropped, and two hooks on
// different threads never run the state machines at the same time.
void on_game_tick()
{
    thread_local bool nested = false;
    if (nested)
        return;
    bool expected = false;
    if (!g_tick_running.compare_exchange_strong(expected, true, std::memory_order_acquire))
        return;
    // The script interpreter visits many threads per frame; the state
    // machines only need a steady tick, not every visit.
    static DWORD s_last_run = 0;
    const DWORD now = GetTickCount();
    if (s_last_run != 0 && now - s_last_run < 8) {
        g_tick_running.store(false, std::memory_order_release);
        return;
    }
    s_last_run = now;
    nested = true;
    tick_body();
    nested = false;
    g_tick_running.store(false, std::memory_order_release);
}

// Called from DllMain on process attach.
void attach(HMODULE module)
{
    DisableThreadLibraryCalls(module);
    g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_worker_thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
}

// Called from DllMain on process detach.
void detach()
{
    g_stop.store(true);
    if (g_stop_event)
        SetEvent(g_stop_event);
}

// Test/loader helper: stops the worker and reports whether the module can be
// unloaded safely (1 = yes, 0 = no).
int stop_and_check()
{
    detach();
    if (g_worker_thread) {
        if (WaitForSingleObject(g_worker_thread, 5000) != WAIT_OBJECT_0)
            return 0;
        CloseHandle(g_worker_thread);
        g_worker_thread = nullptr;
    }
    close_log();
    return hooks_installed() ? 0 : 1;
}

} // namespace quicksave

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
        quicksave::attach(module);
    else if (reason == DLL_PROCESS_DETACH)
        quicksave::detach();
    return TRUE;
}

extern "C" __declspec(dllexport) int __cdecl quicksave_stop()
{
    return quicksave::stop_and_check();
}

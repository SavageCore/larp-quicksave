// Quicksave for VISE - F5 quick save and F6 quick load, no pause menu.
//
// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from GPL-3.0-or-later larp-family reverse-engineering and probe
// work. F5 steers the title's own save (native request, else the autosave
// dirty flag); F6 replays the pause-menu load action for the current slot.
// Keep every user-visible change in the README next to these files.

#include "Common.hpp"

#include <cstring>

namespace quicksave {

namespace {

// Plugin version: overridden by the release workflow from the git tag
// (QUICKSAVE_VERSION); falls back to a dev version for local builds.
#ifndef QUICKSAVE_VERSION
#define QUICKSAVE_VERSION "0.1.0-dev"
#endif

vise_handle_t g_tick{};
HMODULE g_game = nullptr;
bool g_build_ok = false;
bool g_build_checked = false;

constexpr DWORD kScanRetryMs = 5000; // throttle VAS scans while the game loads
// 1.0.2.1 identity, as echoed by VISE ("matched target image").
constexpr uint32_t kExeTimeDateStamp = 0x6AF783D4u;
constexpr uint32_t kExeImageSize = 184995840u; // 0x0B06D000
// 18-byte build signature at the autosave tick entry: push rsi; push rdi;
// sub rsp,198h; cmp byte ptr [rip+disp],0 (the autosave stale flag); je.
// Verified against the 1.0.2.1 disassembly (dumpbin at VA 0x14289B800).
constexpr uint8_t kTickSig[18] = {
    0x56, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x01, 0x00, 0x00,
    0x80, 0x3D, 0x0C, 0x16, 0x03, 0x05, 0x00, 0x74, 0x58,
};

// VAS scan for the game image (last resort: hosts without target_image
// and runs where the loader has no entry). Pass 1 matches a mapped PE by
// COFF timestamp + image size. Pass 2 scans executable pages for the
// build-specific tick signature, for mappings with wiped headers.
// Returns null when nothing matches yet (game still loading); the caller
// retries later.
HMODULE scan_game_image()
{
    // Pass 1: PE header identity.
    for (const uint8_t* p = nullptr;;) {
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
                if (std::memcmp(base + i, kTickSig, sizeof(kTickSig)) != 0)
                    continue;
                // The signature sits at base+tick RVA; reject hits that
                // cannot be a plausible image base (64 KiB aligned).
                if (i < kAutosaveTickRva)
                    continue;
                const uint8_t* const candidate = base + i - kAutosaveTickRva;
                if ((reinterpret_cast<uintptr_t>(candidate) & 0xFFFF) != 0)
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

// Locate the 1.0.2.1 image. The runner maps the title without a loader
// entry, so GetModuleHandleW can never find it there: VISE's matched
// target image (ABI 1.2+) is authoritative. Older hosts fall back to the
// loader, then to a throttled VAS scan. Anything reading memory in the
// scan is SEH-guarded.
HMODULE find_game_base()
{
    vise_target_image_info_v1 info{};
    info.size = sizeof(info);
    if (g_host.target_image(&info) == VISE_OK && info.base_address != 0)
        return reinterpret_cast<HMODULE>(static_cast<uintptr_t>(info.base_address));
    if (HMODULE h = GetModuleHandleW(L"game_scarlett_master.exe"))
        return h;
    static DWORD s_last_try = 0;
    static bool s_tried = false;
    const DWORD now = GetTickCount();
    if (s_tried && now - s_last_try < kScanRetryMs)
        return nullptr;
    s_tried = true;
    s_last_try = now;
    __try {
        return scan_game_image();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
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

void VISE_CALL on_tick(void*, double)
{
    // Heartbeat first: proves ticks arrive even when no title image is
    // mapped yet (offline host, early boot).
    static int s_ticks = 0;
    if (s_ticks < 3) {
        ++s_ticks;
        char hb[64];
        snprintf(hb, sizeof(hb), "tick alive #%d", s_ticks);
        log_info(hb);
    }

    if (!g_game) {
        g_game = find_game_base();
        if (!g_game) {
            // Offline host or title not mapped yet; retry silently.
            static bool s_wait_logged = false;
            if (!s_wait_logged) {
                s_wait_logged = true;
                log_info("waiting for the title image");
            }
            return;
        }
        char buf[96];
        snprintf(buf, sizeof(buf), "game image at 0x%llX",
                 static_cast<unsigned long long>(reinterpret_cast<uint64_t>(g_game)));
        log_info(buf);
    }
    const uint64_t base = reinterpret_cast<uint64_t>(g_game);
    if (!g_build_checked) {
        // Not readable yet while the image is still being mapped: retry
        // next tick instead of standing down on a half-mapped image.
        if (!readable64(base + kAutosaveTickRva, sizeof(kTickSig)))
            return;
        g_build_checked = true;
        g_build_ok = std::memcmp(reinterpret_cast<void*>(base + kAutosaveTickRva), kTickSig,
                                sizeof(kTickSig)) == 0;
        if (!g_build_ok)
            log_info("unsupported game build, standing down (1.0.2.1 only)");
    }
    if (!g_build_ok)
        return;

    // Edge-detected key press. Two detectors, because either alone is
    // unreliable: the latch bit (& 1) can be consumed by other key
    // pollers in the process, and a tap shorter than one tick is
    // invisible to key-down sampling.
    static bool s_f5_down = false;
    static bool s_f6_down = false;
    if (key_pressed(g_config.save_vk, s_f5_down)) {
        log_info("F5 pressed");
        save_press(base);
    }
    if (key_pressed(g_config.load_vk, s_f6_down)) {
        log_info("F6 pressed");
        load_press(base);
    }
    save_tick(base);
    load_tick(base);
}

} // namespace

} // namespace quicksave

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info)
{
    const vise::Host api(host);
    if (const auto st = api.check(); st != VISE_OK)
        return st;
    if (quicksave::g_host.get())
        return VISE_ERR_ALREADY_REGISTERED;
    if (!host->unregister_tick || !api.has_capability("script_tick"))
        return VISE_ERR_NOT_SUPPORTED;
    if (const auto st = vise::fill_info(info, "quicksave", QUICKSAVE_VERSION,
                                       "quicksave contributors");
        st != VISE_OK)
        return st;
    if (const auto st = api.register_tick(quicksave::on_tick, nullptr, &quicksave::g_tick);
        st != VISE_OK)
        return st;

    quicksave::g_host = api;
    quicksave::load_config();
    quicksave::g_host.log(VISE_LOG_INFO, "quicksave loaded (F5 quick save, F6 quick load)");
    quicksave::g_host.log(VISE_LOG_INFO,
                          quicksave::g_host.has_capability("events")
                              ? "events capability: yes (toasts enabled)"
                              : "events capability: no (toasts log-only)");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host)
{
    if (quicksave::g_host.get() != host)
        return;
    (void)quicksave::g_host.unregister_tick(quicksave::g_tick);
    quicksave::g_host.log(VISE_LOG_INFO, "quicksave unloaded");
    quicksave::g_host = vise::Host(nullptr);
}

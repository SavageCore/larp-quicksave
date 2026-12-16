// Quicksave for VISE - shared helpers: host logging, toasts, guarded
// title-memory access and the gameplay check.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Common.hpp"

#include <cstdio>

namespace quicksave {

vise::Host g_host(nullptr);
std::atomic<DWORD> g_last_poke{0};

void log_info(const char* text)
{
    char buf[192];
    snprintf(buf, sizeof(buf), "quicksave: %s", text);
    // vise::Host::log takes a plain string (see the SDK minimal example).
    g_host.log(VISE_LOG_INFO, buf);
}

// Native toast via the Luau companion (quicksave_hud.luau): the host
// bridges C++ host events to vise.events listeners. Degrades to log-only
// when the events capability is absent (old hosts, offline smoke test).
void toast(const char* text)
{
    log_info(text);
    if (!g_host.has_capability("events")) {
        log_info("toast skipped: no events capability");
        return;
    }
    char json[224];
    snprintf(json, sizeof(json), "{\"text\":\"%s\"}", text);
    if (g_host.emit_event("quicksave:toast", json) != VISE_OK)
        log_info("toast skipped: event emit failed");
}

// VirtualQuery-guarded readability probe. writable additionally requires a
// writable mapping (used before the writes this plugin performs).
bool readable64(uint64_t at, SIZE_T len, bool writable)
{
    uint8_t* p = reinterpret_cast<uint8_t*>(at);
    while (len > 0) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(p, &mbi, sizeof(mbi)) == 0)
            return false;
        if ((mbi.State != MEM_COMMIT) || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        if (writable && !(mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE |
                                        PAGE_EXECUTE_WRITECOPY)))
            return false;
        uint64_t end = reinterpret_cast<uint64_t>(mbi.BaseAddress) + mbi.RegionSize;
        uint64_t cover = end - reinterpret_cast<uint64_t>(p);
        if (cover > len)
            cover = len;
        if (cover == 0)
            return false;
        p += cover;
        len -= static_cast<SIZE_T>(cover);
    }
    return true;
}

uint8_t read_u8(uint64_t at) { return *reinterpret_cast<volatile uint8_t*>(at); }
uint32_t read_u32(uint64_t at) { return *reinterpret_cast<volatile uint32_t*>(at); }
uint64_t read_u64(uint64_t at) { return *reinterpret_cast<volatile uint64_t*>(at); }

// True while the player is in gameplay (no frontend, pause, map, or missing
// local player). Same four flags the layer checks before quicksaving.
bool in_play(uint64_t base)
{
    if (read_u8(base + kUiFrontendActiveRva) != 0)
        return false;
    if (read_u8(base + kUserPauseRva) != 0)
        return false;
    if (read_u8(base + kMenuPauseRva) != 0)
        return false;
    if (read_u8(base + kSysPauseRva) != 0)
        return false;
    return read_u64(base + kLocalPlayerRva) != 0;
}

} // namespace quicksave

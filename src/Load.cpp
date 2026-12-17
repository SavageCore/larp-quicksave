// Quicksave - F6 quick load by replaying the pause-menu load action.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The pause-menu load action (handler 0x427DE38B) is: show the loading page
// 0xB16658E1, run its pre-load step, then 0x28BBF90(slot). The page alone
// does not drive the load: the save/load manager update (normally run by the
// save-list page) consumes the queued op, so this replays that update from
// the plugin tick as well. Without it the loading screen loops forever.

#include "Common.hpp"

#include <cstdio>
#include <cstring>

namespace quicksave {

namespace {

using ui_get_fn = uint64_t (*)();
using page_show_fn = void (*)(uint64_t, uint32_t, uint64_t, uint8_t);
using preload_fn = void (*)(uint32_t);
using load_start_fn = void (*)(uint32_t);
using header_read_fn = void (*)(uint64_t, uint64_t, uint64_t, uint32_t);
using manager_update_fn = uint64_t (*)(uint64_t);

// 1 MiB: the whole save (header + data) is under this.
constexpr uint32_t kHeaderReadSize = 0x100000;
// How long the load watch runs before giving up.
constexpr DWORD kLoadWatchMs = 120000;

bool g_load_kicked = false;
DWORD g_load_kick_time = 0;

// Slot named by the current save's file name ("SARC00NN"), or ~0u.
uint32_t slot_from_name(uint64_t base)
{
    if (!readable64(base + kSlotNameRva, 8))
        return ~0u;
    char n[9]{};
    memcpy(n, reinterpret_cast<void*>(base + kSlotNameRva), 8);
    if (strncmp(n, "SARC00", 6) != 0)
        return ~0u;
    uint32_t value = 0;
    for (int i = 6; i < 8; ++i) {
        if (n[i] < '0' || n[i] > '9')
            return ~0u;
        value = value * 10 + static_cast<uint32_t>(n[i] - '0');
    }
    return value < 16 ? value : ~0u;
}

// Shows the loading page, starts the load, and kicks the header read.
// Every title call is SEH-guarded; a raised call is logged and aborts.
bool run_load_action(uint64_t base, uint32_t slot)
{
    // 0x44EC8B40 is skipped: it dereferences thread-local UI state that
    // the script-tick thread lacks (it faulted there). The pause-menu
    // handler ignores its return value; 0x44EC8B50 below just reads the
    // global context pointer.
    uint64_t ctx = 0;
    __try {
        ctx = reinterpret_cast<ui_get_fn>(base + kUiContextRva)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("load action: ui context raised");
        return false;
    }
    char buf[128];
    snprintf(buf, sizeof(buf), "load action: ctx=0x%llX",
             static_cast<unsigned long long>(ctx));
    log_info(buf);
    __try {
        reinterpret_cast<page_show_fn>(base + kLoadPageShowRva)(ctx, kLoadPageId, 0, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("load action: page show raised");
        return false;
    }
    __try {
        reinterpret_cast<preload_fn>(base + kPreLoadRva)(0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("load action: pre-load raised");
        return false;
    }
    // 0x28BBF90 only queues its op while the save/load manager reads 5
    // (the save list sets that while a save is being chosen).
    if (readable64(base + kSaveListStateRva, 4)) {
        snprintf(buf, sizeof(buf), "load action: cb764=%u -> 5",
                 read_u32(base + kSaveListStateRva));
        log_info(buf);
        *reinterpret_cast<volatile uint32_t*>(base + kSaveListStateRva) = 5;
    }
    __try {
        reinterpret_cast<load_start_fn>(base + kLoadStartRva)(slot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("load action: load start raised");
        return false;
    }
    // The working menu flow starts the header read right after the load
    // start; the manager update then drives the data read and apply.
    const uint64_t op = base + kSaveMgrRva + static_cast<uint64_t>(slot) * kSlotStride;
    char name[0x2B]{};
    if (readable64(base + kSlotNameRva, 0x2A)) {
        memcpy(name, reinterpret_cast<void*>(base + kSlotNameRva), 0x2A);
        name[0x2A] = 0;
    }
    snprintf(buf, sizeof(buf), "load action: slot name \"%s\"", name);
    log_info(buf);
    void* buffer = VirtualAlloc(nullptr, kHeaderReadSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!buffer) {
        log_info("load action: no read buffer");
        return false;
    }
    __try {
        reinterpret_cast<header_read_fn>(base + kHeaderReadRva)(
            op, base + kSlotNameRva, reinterpret_cast<uint64_t>(buffer), kHeaderReadSize);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("load action: header read raised");
        return false;
    }
    return true;
}

} // namespace

void load_press(uint64_t base)
{
    if (!in_play(base)) {
        toast("Quick load needs gameplay");
        return;
    }
    // The slot file name (SARC00NN) is the most reliable identity; the
    // pause-menu selection (cb760) and 0x78CCE28 are fallbacks.
    uint32_t slot = slot_from_name(base);
    if (slot >= 16 && readable64(base + kLastLoadSlotRva, 4)) {
        const uint32_t last = read_u32(base + kLastLoadSlotRva);
        if (last < 16)
            slot = last;
    }
    if (slot >= 16)
        slot = read_u32(base + kSlotRva);
    char slot_buf[96];
    snprintf(slot_buf, sizeof(slot_buf), "quick load: slot=%u (current=%u)", slot,
             read_u32(base + kSlotRva));
    log_info(slot_buf);
    if (slot >= 16) {
        toast("Quick load: no current slot");
        return;
    }
    // Never start a load on top of a pending one.
    if (!readable64(base + kLoadPendingRva, 8) || read_u8(base + kLoadPendingRva) != 0 ||
        read_u32(base + kSavegameStateRva) != 0) {
        toast("A load is already running");
        return;
    }
    const DWORD now = GetTickCount();
    const DWORD last = g_last_poke.load(std::memory_order_relaxed);
    if (last != 0 && now - last < g_config.quiet_ms) {
        toast("Cooling down - try again shortly");
        return;
    }
    if (!run_load_action(base, slot)) {
        toast("Quick load failed");
        return;
    }
    g_last_poke.store(now, std::memory_order_relaxed);
    g_load_kicked = true;
    g_load_kick_time = now;
    log_info("quick load dispatched (menu load action)");
    toast("Loading...");
}

void load_tick(uint64_t base)
{
    if (!g_load_kicked)
        return;
    static uint8_t s_last_pending = 0xFF;
    static uint32_t s_last_state = ~0u;
    const uint8_t pending = read_u8(base + kLoadPendingRva);
    const uint32_t state = read_u32(base + kSavegameStateRva);
    if (pending != s_last_pending || state != s_last_state) {
        char buf[96];
        snprintf(buf, sizeof(buf), "load: pending=%u state=%u", pending, state);
        log_info(buf);
        const bool was_pending = s_last_pending == 1;
        s_last_pending = pending;
        s_last_state = state;
        if (was_pending && pending == 0) {
            g_load_kicked = false;
            log_info("load watch: pending cleared");
            return;
        }
    }
    if (GetTickCount() - g_load_kick_time > kLoadWatchMs) {
        g_load_kicked = false;
        log_info("load watch ended");
        return;
    }
    // Drive the save/load manager update the save-list page normally runs.
    if (readable64(base + kSaveMgrObjRva, 0x100)) {
        __try {
            reinterpret_cast<manager_update_fn>(base + kSaveMgrUpdateRva)(base + kSaveMgrObjRva);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_load_kicked = false;
            log_info("load drive: manager update raised");
        }
    }
}

} // namespace quicksave

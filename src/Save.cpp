// Quicksave - quick save through the title's own script save request.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The direct path calls the same function behind the MISC::_REQUEST_SCRIPT_SAVE
// native (0x44817F0), under the save lock the native handler uses. It starts
// the title's fully staged save immediately. If it refuses, the
// autosave-dirty flag is the fallback: the engine's own poller then performs
// the save. Messages go through the title's own HUD as toasts.

#include "Common.hpp"

#include <cstdio>

namespace quicksave {
namespace {

enum class Wait { None, Direct, Flag };

Wait g_waiting = Wait::None;
bool g_seen_busy = false;
DWORD g_next_log = 0;

using bool_fn = bool (*)();
using lock_fn = void (*)(void*);

// Calls a title bool function; a raised call is logged and reads as false.
bool call_bool(uint64_t fn)
{
    __try {
        return reinterpret_cast<bool_fn>(fn)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        log_info("save: title call raised");
        return false;
    }
}

void* ui_lock(uint64_t base) { return reinterpret_cast<void*>(base + kScriptUiLockRva); }

// The body of MISC::_REQUEST_SCRIPT_SAVE: ask the title to save the current
// game now. The native handler holds the save lock around it.
bool request_script_save(uint64_t base)
{
    const auto acquire = reinterpret_cast<lock_fn>(base + kLockAcquireRva);
    const auto release = reinterpret_cast<lock_fn>(base + kLockReleaseRva);
    void* const lock = ui_lock(base);
    acquire(lock);
    const bool ok = call_bool(base + kScriptSaveRequestRva);
    release(lock);
    return ok;
}

bool save_busy(uint64_t base)
{
    const auto acquire = reinterpret_cast<lock_fn>(base + kLockAcquireRva);
    const auto release = reinterpret_cast<lock_fn>(base + kLockReleaseRva);
    void* const lock = ui_lock(base);
    acquire(lock);
    const bool busy = call_bool(base + kIsSaveInProgressRva) ||
                      call_bool(base + kIsAutosavePendingRva) ||
                      call_bool(base + kIsAutosaveQueuedRva);
    release(lock);
    return busy;
}

// Fallback: steer the engine's next autosave poll down the slow path.
void poke_autosave_flag(uint64_t base, DWORD now)
{
    if (!readable64(base + kAutosaveStaleRva, 1, true))
        return;
    *reinterpret_cast<volatile uint8_t*>(base + kAutosaveStaleRva) = 0;
    // The flag is only consumed when the save-manager state machine reaches
    // its autosave state. If it is idle, ask for that state now; the game's
    // own update then performs the save. If it is busy, leave it alone.
    if (readable64(base + kSaveMgrStateRva, 4, true) &&
        read_u32(base + kSaveMgrStateRva) == 0) {
        *reinterpret_cast<volatile uint32_t*>(base + kSaveMgrStateRva) = kSaveMgrStateAutosave;
        log_info("save: asked the save manager to run the autosave state");
    }
    g_last_poke.store(now, std::memory_order_relaxed);
    g_waiting = Wait::Flag;
    g_next_log = 0;
}

} // namespace

void save_press(uint64_t base)
{
    if (!in_play(base)) {
        log_info("refused: not in gameplay (pause, map, or no player)");
        toast("Quick save needs gameplay");
        return;
    }
    // Ops live in 16 slots of 0x7F0 bytes; the current slot is global
    // 0x78CCE28. State <= 1 is idle (the dispatcher's own begin guard);
    // anything else is busy - never stack a save on top of one.
    const uint32_t slot = read_u32(base + kSlotRva);
    if (slot < 16) {
        const uint64_t op = base + kSaveMgrRva + slot * kSlotStride;
        if (readable64(op, 4) && read_u32(op) > 1) {
            toast("Slot busy - try again shortly");
            return;
        }
    }
    const DWORD now = GetTickCount();
    const DWORD last = g_last_poke.load(std::memory_order_relaxed);
    if (last != 0 && now - last < g_config.quiet_ms) {
        toast("Cooling down - try again shortly");
        return;
    }
    if (save_busy(base)) {
        toast("A save is already running");
        return;
    }

    if (request_script_save(base)) {
        g_last_poke.store(now, std::memory_order_relaxed);
        g_waiting = Wait::Direct;
        g_seen_busy = false;
        g_next_log = 0;
        log_info("script save requested, waiting for completion");
        toast("Saving...");
        return;
    }

    log_info("script save refused, falling back to the autosave flag");
    poke_autosave_flag(base, now);
    log_info("poke (save key), waiting for confirm");
    toast("Saving...");
}

void save_tick(uint64_t base)
{
    if (g_waiting == Wait::None)
        return;
    const DWORD elapsed = GetTickCount() - g_last_poke.load(std::memory_order_relaxed);
    if (GetTickCount() >= g_next_log) {
        g_next_log = GetTickCount() + 1000;
        const uint32_t slot = read_u32(base + kSlotRva);
        const uint64_t op = base + kSaveMgrRva + (slot < 16 ? slot : 0) * kSlotStride;
        char buf[160];
        snprintf(buf, sizeof(buf), "waiting (%s): flag=%u op=%u elapsed=%lu ms",
                 g_waiting == Wait::Direct ? "direct" : "flag", read_u8(base + kAutosaveStaleRva),
                 readable64(op, 4) ? read_u32(op) : ~0u,
                 static_cast<unsigned long>(elapsed));
        log_info(buf);
    }

    bool done = false;
    if (g_waiting == Wait::Direct) {
        const bool busy = save_busy(base);
        if (busy)
            g_seen_busy = true;
        // Not busy after having been seen busy, or after a grace period when
        // a fast save finished before the first poll.
        if (!busy && (g_seen_busy || elapsed > 1000))
            done = true;
    } else if (readable64(base + kAutosaveStaleRva, 1) &&
               read_u8(base + kAutosaveStaleRva) != 0) {
        done = true;
    }

    if (done) {
        g_waiting = Wait::None;
        char buf[96];
        snprintf(buf, sizeof(buf), "save confirmed after %lu ms",
                 static_cast<unsigned long>(elapsed));
        log_info(buf);
        toast("Quick saved");
    } else if (elapsed > g_config.confirm_timeout_ms) {
        g_waiting = Wait::None;
        char buf[96];
        snprintf(buf, sizeof(buf), "no confirm after %lu ms", static_cast<unsigned long>(elapsed));
        log_info(buf);
        toast("Save not confirmed");
    }
}

} // namespace quicksave

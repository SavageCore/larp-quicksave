// Quicksave for VISE - F5 quick save through the title's own save paths.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Preferred path: the game's own script save request (VISE natives). It
// starts immediately, unlike the autosave dirty flag which waits for the
// engine's poll. Fallback: write the autosave-dirty flag, which makes the
// title's own poller perform a fully staged save of the current slot - the
// engine validates it, so the worst failure is its "couldn't autosave"
// dialog, never a corrupt slot.

#include "Common.hpp"

#include <cstdio>

namespace quicksave {

// ---- Native save path (VISE natives, ABI 1.1) ----
// Same technique as the GoldenHour autosave.luau mod, called from C++.
namespace {

enum SaveMode { kSaveNone, kSaveFlag, kSaveNative };

uint64_t g_save_native = 0;
uint64_t g_save_busy_native = 0;
uint64_t g_autosave_pending_native = 0;
uint64_t g_autosave_queued_native = 0;
bool g_natives_resolved = false;

bool resolve_save_natives()
{
    if (g_natives_resolved)
        return g_save_native != 0;
    g_natives_resolved = true;
    if (!g_host.has_natives())
        return false;
    struct Wanted {
        const char* name;
        uint64_t* out;
    };
    Wanted wanted[] = {
        {"MISC::_REQUEST_SCRIPT_SAVE", &g_save_native},
        {"MISC::_IS_SAVE_IN_PROGRESS", &g_save_busy_native},
        {"MISC::_IS_AUTO_SAVE_PENDING", &g_autosave_pending_native},
        {"MISC::_IS_AUTOSAVE_QUEUED", &g_autosave_queued_native},
    };
    for (const Wanted& w : wanted)
        if (g_host.resolve_native_name(w.name, w.out) != VISE_OK)
            *w.out = 0;
    return g_save_native != 0;
}

bool native_bool(uint64_t hash)
{
    if (!hash)
        return false;
    vise::NativeCall call;
    if (g_host.invoke_native(hash, call) != VISE_OK)
        return false;
    return call.return_bool();
}

bool native_save_busy()
{
    return native_bool(g_save_busy_native) || native_bool(g_autosave_pending_native) ||
           native_bool(g_autosave_queued_native);
}

// A requested save awaiting its confirmation.
SaveMode g_waiting = kSaveNone;
bool g_native_seen = false;
DWORD g_next_log = 0;

// Starts a save unless one is pending or the game is not in a state to
// save from. Refuses instead of stacking saves: the engine rejects a
// second in-flight save with its own dialog.
SaveMode request_save(uint64_t base, const char* why)
{
    if (!readable64(base + kAutosaveStaleRva, 1))
        return kSaveNone;
    if (!in_play(base)) {
        log_info("refused: not in gameplay (pause, map, or no player)");
        toast("Quick save needs gameplay");
        return kSaveNone;
    }
    // Ops live in 16 slots of 0x7F0 bytes; the current slot is global
    // 0x78CCE28. State <= 1 is idle (the dispatcher's own begin guard);
    // anything else is busy - never stack a poke on top of one, the
    // engine rejects it with a dialog.
    const uint32_t slot = read_u32(base + kSlotRva);
    if (slot < 16) {
        const uint64_t op = base + kSaveMgrRva + slot * kSlotStride;
        if (readable64(op, 4) && read_u32(op) > 1) {
            toast("Slot busy - try again shortly");
            return kSaveNone;
        }
    }
    const DWORD now = GetTickCount();
    if (now - g_last_poke.load(std::memory_order_relaxed) < g_config.quiet_ms) {
        toast("Cooling down - try again shortly");
        return kSaveNone;
    }
    // Prefer the game's own script save request: it starts immediately
    // instead of waiting for the autosave poll.
    if (resolve_save_natives()) {
        if (native_save_busy()) {
            toast("A save is already running");
            return kSaveNone;
        }
        vise::NativeCall call;
        if (g_host.invoke_native(g_save_native, call) == VISE_OK && call.return_bool()) {
            g_last_poke.store(now, std::memory_order_relaxed);
            log_info("native save requested, waiting for completion");
            toast("Saving...");
            return kSaveNative;
        }
        log_info("native save refused, falling back to flag poke");
    }
    *reinterpret_cast<volatile uint8_t*>(base + kAutosaveStaleRva) = 0;
    g_last_poke.store(now, std::memory_order_relaxed);
    char buf[96];
    snprintf(buf, sizeof(buf), "poke (%s), waiting for confirm", why);
    log_info(buf);
    toast("Saving...");
    return kSaveFlag;
}

} // namespace

void save_press(uint64_t base)
{
    const SaveMode mode = request_save(base, "F5");
    if (mode != kSaveNone) {
        g_waiting = mode;
        g_native_seen = false;
        g_next_log = 0;
    }
}

void save_tick(uint64_t base)
{
    if (g_waiting == kSaveNone)
        return;
    const DWORD elapsed = GetTickCount() - g_last_poke.load(std::memory_order_relaxed);
    // Once a second: what is the engine doing during the wait?
    if (GetTickCount() >= g_next_log) {
        g_next_log = GetTickCount() + 1000;
        const uint32_t slot = read_u32(base + kSlotRva);
        const uint64_t op = base + kSaveMgrRva + (slot < 16 ? slot : 0) * kSlotStride;
        char buf[160];
        snprintf(buf, sizeof(buf), "waiting (%s): flag=%u op=%u busy=%d elapsed=%lu ms",
                 g_waiting == kSaveNative ? "native" : "flag", read_u8(base + kAutosaveStaleRva),
                 readable64(op, 4) ? read_u32(op) : ~0u,
                 native_bool(g_save_busy_native) ? 1 : 0,
                 static_cast<unsigned long>(elapsed));
        log_info(buf);
    }
    bool done = false;
    if (g_waiting == kSaveNative) {
        if (native_bool(g_save_busy_native))
            g_native_seen = true;
        else if (g_native_seen)
            done = true;
    } else if (readable64(base + kAutosaveStaleRva, 1) &&
               read_u8(base + kAutosaveStaleRva) != 0) {
        done = true;
    }
    if (done) {
        char buf[96];
        snprintf(buf, sizeof(buf), "%s confirmed after %lu ms",
                 g_waiting == kSaveNative ? "native save" : "flag round-trip",
                 static_cast<unsigned long>(elapsed));
        g_waiting = kSaveNone;
        log_info(buf);
        toast("Quick saved");
    } else if (elapsed > g_config.confirm_timeout_ms) {
        g_waiting = kSaveNone;
        char buf[96];
        snprintf(buf, sizeof(buf), "no confirm after %lu ms",
                 static_cast<unsigned long>(elapsed));
        log_info(buf);
        toast("Save not confirmed");
    }
}

} // namespace quicksave

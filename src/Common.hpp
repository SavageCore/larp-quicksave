// Quicksave - shared declarations.
//
// SPDX-License-Identifier: GPL-3.0-or-later
// Derived from GPL-3.0-or-later larp-family reverse-engineering and probe
// work. Keep every user-visible change in the README next to these files.

#pragma once

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#error "Quicksave targets the Windows x64 title build only."
#endif

#include <atomic>
#include <cstdint>

// Plugin version: overridden by the release workflow from the git tag
// (QUICKSAVE_VERSION); falls back to a dev version for local builds.
#ifndef QUICKSAVE_VERSION
#define QUICKSAVE_VERSION "0.2.0-dev"
#endif

namespace quicksave {

// ---- Configuration (quicksave.ini beside the plugin; defaults when absent) ----
struct Config {
    int save_vk = VK_F5;             // quick-save key
    int load_vk = VK_F6;             // quick-load key (the runners' own live keys are F7-F12, clear of these)
    DWORD quiet_ms = 10000;         // min gap between actions
    DWORD confirm_timeout_ms = 60000; // give up waiting for a save confirm
};
extern Config g_config;
// Reads quicksave.ini from the plugin's folder; keeps the defaults for any
// missing file, key or invalid value, and logs what it settled on.
void load_config();

// ---- Title 1.0.2.1 RVAs (build-locked; see the README) ----
inline constexpr uint64_t kAutosaveStaleRva = 0x78CCE1C; // u8 dirty flag; 0 = save now
inline constexpr uint64_t kSlotRva = 0x78CCE28;          // u32 current save slot
inline constexpr uint64_t kSaveMgrRva = 0x79F7858;       // 16 save ops, 0x7F0 each
inline constexpr uint32_t kSlotStride = 0x7F0;
inline constexpr uint64_t kSlotNameRva = 0x78B4880;    // narrow slot file name
inline constexpr uint64_t kSlotDisplayRva = 0x78B48A0; // UTF-16 display name
inline constexpr uint64_t kAutosaveTickRva = 0x289B800;   // autosave tick entry
inline constexpr uint64_t kUiFrontendActiveRva = 0x09848c01;
inline constexpr uint64_t kUserPauseRva = 0x0abbe2e0;
inline constexpr uint64_t kMenuPauseRva = 0x0abbe2e1;
inline constexpr uint64_t kSysPauseRva = 0x07446278;
inline constexpr uint64_t kLocalPlayerRva = 0x0ab56e38;

// Load path: 0x28BBF90(index) is what the save/load UI calls to start a
// load; 0x9DF77C0 is its pending flag and 0x9DF77C4 the savegame state enum.
inline constexpr uint64_t kLoadStartRva = 0x28BBF90;
inline constexpr uint64_t kLoadPendingRva = 0x9DF77C0;
inline constexpr uint64_t kSavegameStateRva = 0x9DF77C4;
// The rest of the pause-menu load action (handler 0x427DE38B): show the
// loading page 0xB16658E1, run its pre-load step, then start the load.
// 0x44EC8B50 returns the UI context the page is shown on.
inline constexpr uint64_t kUiContextRva = 0x4EC8B50;
inline constexpr uint64_t kLoadPageShowRva = 0x2308A30;
inline constexpr uint64_t kPreLoadRva = 0x14406B0;
inline constexpr uint32_t kLoadPageId = 0xB16658E1u;
// Save/load manager state the pause-menu list sets while a save is being
// chosen (0x78CB764 == 5); 0x28BBF90 only queues its op in that state.
inline constexpr uint64_t kSaveListStateRva = 0x78CB764;
// Slot the save/load UI last acted on (the pause-menu selection).
inline constexpr uint64_t kLastLoadSlotRva = 0x78CB760;
// Header read start (0x28D3310(op, name, buffer, size)) the menu load runs
// right after the load start.
inline constexpr uint64_t kHeaderReadRva = 0x28D3310;
// The save/load manager object and its per-frame update (what the save
// list page normally drives).
inline constexpr uint64_t kSaveMgrObjRva = 0x78CB6D8;
inline constexpr uint64_t kSaveMgrUpdateRva = 0x289CB60;
// Save-manager state machine (0x289A590) index. State 0 is idle; 0xE is the
// autosave-tick handler that performs a save.
inline constexpr uint64_t kSaveMgrStateRva = 0x78CCD78;
inline constexpr uint32_t kSaveMgrStateAutosave = 0xE;

// Direct save request: the body of the MISC::_REQUEST_SCRIPT_SAVE native and
// its state polls, all guarded by the scripts' UI lock the native handlers
// take (the HUD message path uses the same lock).
inline constexpr uint64_t kScriptUiLockRva = 0xAAD44E0;
inline constexpr uint64_t kLockAcquireRva = 0x4B40;
inline constexpr uint64_t kLockReleaseRva = 0x4D9DAB0;
inline constexpr uint64_t kScriptSaveRequestRva = 0x44817F0;
inline constexpr uint64_t kIsSaveInProgressRva = 0x1580E80;
inline constexpr uint64_t kIsAutosavePendingRva = 0x4482E20;
inline constexpr uint64_t kIsAutosaveQueuedRva = 0x4482E30;

// Title HUD message path: manager, record allocator, toast constructor,
// string setter and post.
inline constexpr uint64_t kHudManagerRva = 0x1390610;
inline constexpr uint64_t kHudAllocateRva = 0x4F97130;
inline constexpr uint64_t kHudCtorToastRva = 0x5A7A130;
inline constexpr uint64_t kHudSetStringRva = 0xC1B970;
inline constexpr uint64_t kHudPostRva = 0x1CA1CD0;

// Title state shared by the modules.
extern std::atomic<uint64_t> g_game_base; // mapped title image, 0 until found
extern std::atomic<DWORD> g_last_poke; // GetTickCount wrap-safe: only differences used

// Logging and native HUD toasts.
void log_info(const char* text);
void toast(const char* text);
// Closes the log file (used before unloading the module in the smoke test).
void close_log();

// One tick of the mod, run from a hook on the game's script thread.
void on_game_tick();

// VirtualQuery-guarded title-memory access.
bool readable64(uint64_t at, SIZE_T len, bool writable = false);
uint8_t read_u8(uint64_t at);
uint32_t read_u32(uint64_t at);
uint64_t read_u64(uint64_t at);

// True while the player is in gameplay (no frontend, pause, map, or
// missing local player).
bool in_play(uint64_t base);

// Save path: steer the title's own save and watch it land.
void save_press(uint64_t base);
void save_tick(uint64_t base);

// Load path: replay the pause-menu load action and drive it.
void load_press(uint64_t base);
void load_tick(uint64_t base);

} // namespace quicksave

# Quicksave: F5 quick save, F6 quick load

`quicksave.dll` gives the title quick save and quick load keys. F5 saves the
current game into the current slot and F6 loads it back, both without opening
the pause menu. (The runners' own live keys sit clear of these: F7 first
person, F8 auto-center, F9 figures, F10 settings, F11 on-foot mode, F12 cursor
unlock.) It is a standalone native mod: copy it into the runner's `mods`
folder. Messages appear as the title's own HUD toasts, and everything is
written to `quicksave.log`.

- The save key steers the title's own save. It flips the autosave-dirty flag, so the
  engine performs its fully staged save on its own thread the same way it does
  for its own autosaves. The mod writes no save data itself.
- The load key replays the pause-menu load action for the current slot. It shows the
  loading page, runs its pre-load step, starts the load, and drives the
  save/load manager update that the save-list page normally runs. That update
  consumes the queued op, reads the save and applies it. Without the manager
  update the loading screen has nothing driving it and loops.

## Install

1. Copy `quicksave.dll` and `quicksave.ini` into the `mods` folder next to the
   runner executable (`<runner>\mods\`, for example beside `vodka.exe`).
2. Start the game through the runner as usual.
3. Save and load outcomes appear as native HUD toasts; `mods\quicksave.log`
   has the full details.

To remove it, delete `quicksave.dll` from `mods`.

Windows x64 only. On Linux, run the runner under Proton/Wine: the DLL is a
Windows binary.

## Configuration

`quicksave.ini` beside the DLL is read at start; missing keys keep their
defaults:

- `[keys] save` / `load`: virtual-key codes of the quick keys (`F5` / `F6` by
  default, or a number such as `0x74`).
- `[timing] quiet_ms`: minimum gap between actions (`10000`). It doubles as the
  collision guard, so a new action never starts on top of a recent save or
  load.
- `[timing] confirm_timeout_ms`: how long to wait for the engine to take a save
  (`60000`).

## Log

`quicksave.log` is written next to the DLL (in `mods\`). It records the version,
the game image base, the hook install, save/load waits and the reason for any
refusal. Toast text is logged there too, so the log is the full story.

## My other mods

- [Exit Game](https://github.com/SavageCore/larp-exit-game): shows the pause
  menu's Exit Game item and makes it quit the title to the desktop.
- [GTA+ Unlock](https://github.com/SavageCore/larp-gta-plus-unlock): makes the
  title's local GTA+ membership checks report an active membership.
- [RSG Account](https://github.com/SavageCore/larp-rsg-account): makes the
  Rockstar Account Linking Reward report as owned.

## Build

Needs Visual Studio 2022 (C++ workload) and CMake >= 3.24. No external SDK is
needed:

```cmd
build.cmd
```

or directly:

```cmd
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

This produces `build\Release\quicksave.dll`. The CTest smoke test loads the DLL
without the game, checks that it starts and waits for the title image, and
unloads it again.

## Releases

Push a tag and CI builds, tests and publishes the release:

```cmd
git tag v0.2.0
git push origin main v0.2.0
```

That produces `larp-quicksave-v0.2.0-windows-x64.zip` (the DLL, the ini, README
and GPL text) on the GitHub release. The tag name becomes the version reported
in the log; untagged builds report `0.2.0-dev`.

## Design notes

- The mod is loaded from `mods` like any other DLL. A worker thread finds the
  mapped title image by walking the virtual address space: first a mapped PE
  with the 1.0.2.1 COFF timestamp and image size, then the build-specific
  autosave tick signature for mappings with wiped headers. `GetModuleHandleW`
  is only a fast path for hosts that map the title as a normal module.
- The tick comes from a call site inside the script interpreter
  (`script_tick`, `0x3DE2550`): the first unconditional `E8` at `0x3DE25C2`
  (to `0x671590`) is redirected to a nearby thunk that runs the mod tick and
  tail-jumps to the original callee. Hooking a call site deeper in the
  function is independent of any entry hook another mod may install.
  The call site and its target are byte-checked before patching. Exit Game
  hooks this same call site for its save-on-quit tick; whichever mod loads
  second recognises the other's thunk shape and chains onto it, so both
  ticks run regardless of load order.
- The save poke target is the u8 at `image base + 0x78CCE1C`. The in-play
  guards read the same four flags the layer checks (`0x09848c01`,
  `0x0abbE2E0/0x0abbE2E1`, `0x07446278`, all zero) plus a non-null local
  player at `0x0ab56e38`.
- Save ops live in 16 slots of `0x7F0` bytes at `0x79F7858`, indexed by the
  current slot at `0x78CCE28`.
- Load uses the same slot, read from the save file name (`SARC00NN` at
  `0x78B4880`), then the pause-menu selection (`0x78CB760`), then
  `0x78CCE28`. It shows loading page `0xB16658E1`, starts the load with
  `0x28BBF90(slot)`, kicks the header read (`0x28D3310`), and calls the
  save/load manager update (`0x4289CB60`) until the pending flag clears.
- Toasts are the title's own HUD messages: the mod takes the scripts' UI
  lock, builds a type-11 record through the HUD manager, sets its text and
  posts it. The call sequence follows VISE's game UI bridge (MIT); no VISE
  code is copied and VISE need not be installed.

## License and credits

GPL-3.0-or-later (see `LICENSE`). The mechanism descends from GPL-3.0-or-later
larp-family reverse-engineering and probe work. Offsets, constants, and
behavior notes credit that work. The native HUD toast sequence follows VISE's
game UI bridge (MIT); no VISE code is copied.

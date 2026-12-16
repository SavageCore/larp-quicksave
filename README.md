# Quicksave (VISE plugin): F5 quick save, F6 quick load

`quicksave.asi` gives the title quick save and quick load keys. F5 saves the
current game into the current slot and F6 loads it back, both without opening
the pause menu.

- F5 steers the title's own save. It prefers the game's script save request
  (`MISC::_REQUEST_SCRIPT_SAVE`) and falls back to flipping the autosave-dirty
  flag, so the engine performs its fully staged save on its own thread the
  same way it does for its own autosaves. The plugin writes no save data
  itself.
- F6 replays the pause-menu load action for the current slot. It shows the
  loading page, runs its pre-load step, starts the load, and drives the
  save/load manager update that the save-list page normally runs. That update
  consumes the queued op, reads the save and applies it. Without the manager
  update the loading screen has nothing driving it and loops.

## Install

1. Install [VISE](https://github.com/letilav0/VISE/).
2. Copy `quicksave.asi` to VISE's `plugins/` folder. It also loads as a plain
   ASI in `mods/`-style loaders: it uses no VISE features beyond the tick
   callback. Release zips already contain the `plugins/` and `scripts/`
   folders, so extract them in place.
3. Optional toasts: copy `quicksave_hud.luau` to VISE's `scripts/` folder
   (needs `vise-luau`). F5/F6 outcomes then show as native toasts; without it
   the plugin logs to `vise.log` only.
4. Start the game. `vise.log` shows `quicksave loaded` and
   `quicksave: game image at 0x...`, and pressing F5 in gameplay logs
   `quicksave: poke (F5), waiting for confirm` followed by
   `quicksave: Quick saved` once the engine takes the save.

On Linux, run VISE's Windows bundle under Proton/Wine (for example PengVIn's
`run.sh`): `quicksave.asi` is a Windows x64 binary, not a native `.so`.

## Configuration

`quicksave.ini` beside the plugin (in `plugins/`) is read at start; missing keys
keep their defaults:

- `[keys] save` / `load`: virtual-key codes of the quick keys (`F5` / `F6` by
  default, or a number such as `0x74`).
- `[timing] quiet_ms`: minimum gap between actions (`10000`). It doubles as the
  collision guard, so a new action never starts on top of a recent save or
  load.
- `[timing] confirm_timeout_ms`: how long to wait for the engine to take a save
  (`60000`).

## My other mods

- [Exit Game](https://github.com/SavageCore/larp-exit-game): shows the pause
  menu's Exit Game item and makes it quit the title to the desktop.
- [GTA+ Unlock](https://github.com/SavageCore/larp-gta-plus-unlock): makes the
  title's local GTA+ membership checks report an active membership.

## Build

Needs Visual Studio 2022 (C++ workload), CMake ≥ 3.24, and the VISE Developer
SDK (the `VISE-Offline-Luau-*-windows-x64` package):

```cmd
set VISE_SDK=C:\SDK\VISE-Offline-Luau-<version>-windows-x64
build.cmd
```

This produces `build\Release\quicksave.asi` (`build\` is gitignored).
Smoke-test it without the game using the offline host shipped with the SDK:

```cmd
"%VISE_SDK%\bin\vise-sdk-host.exe" build\Release\quicksave.asi
```

`vise-sdk-host.exe` has no title image, so the plugin idles: init, quiet
ticks, `waiting for the title image`, clean shutdown.

## Releases

Push a tag and CI builds, smoke-tests, and publishes the release:

```cmd
git tag v0.1.0
git push origin main v0.1.0
```

That produces `larp-quicksave-v0.1.0-windows-x64.zip` (`quicksave.asi` + the HUD
script + README + GPL text) on the GitHub release. The tag name becomes the
version reported by the plugin; untagged builds report `0.1.0-dev`. The
workflow pins the VISE Developer SDK download in `VISE_SDK_URL`, so bump it
when moving SDKs.

## Design notes

- The save poke target is the u8 at `image base + 0x78CCE1C`. The in-play
  guards read the same four flags the layer checks (`0x09848c01`,
  `0x0abbE2E0/0x0abbE2E1`, `0x07446278`, all zero) plus a non-null local
  player at `0x0ab56e38`.
- The base comes from VISE's matched target image (`target_image`, ABI 1.2),
  because larp-family runners map the title without a loader entry.
  `GetModuleHandleW` and a throttled VAS scan (PE timestamp + image size, then
  the tick signature) are fallbacks for older hosts.
- F5 ops live in 16 slots of `0x7F0` bytes at `0x79F7858`, indexed by the
  current slot at `0x78CCE28`.
- F6 uses the same slot, read from the save file name (`SARC00NN` at
  `0x78B4880`), then the pause-menu selection (`0x78CB760`), then
  `0x78CCE28`. It shows loading page `0xB16658E1`, starts the load with
  `0x28BBF90(slot)`, kicks the header read (`0x28D3310`), and calls the
  save/load manager update (`0x4289CB60`) until the pending flag clears.

## License and credits

GPL-3.0-or-later (see `LICENSE`). The mechanism descends from GPL-3.0-or-later
larp-family reverse-engineering and probe work. Offsets, constants, and
behavior notes credit that work, and the plugin itself is new code against the
MIT-licensed VISE SDK.

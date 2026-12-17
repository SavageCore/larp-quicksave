Standalone native mod that adds quick save and quick load keys to the supported build. F5 saves the current game into the current slot, F6 loads it back, both without opening the pause menu. Messages appear as the title's own HUD toasts and are also written to `quicksave.log`.

## Install

1. Download the release zip below.
2. Copy `mods/quicksave.dll` and `mods/quicksave.ini` into your runner's `mods` folder (`<runner>\mods\`), for example beside `vodka.exe`.
3. Start the game. Press F5 in gameplay to save and F6 to load.

## Upgrading from 0.1.0

0.2.0 is a standalone DLL, no longer a VISE plugin. Remove the old files first:

- `plugins\quicksave.asi`
- `plugins\quicksave.ini`
- `scripts\quicksave_hud.luau`

Then copy `mods\quicksave.dll` and `mods\quicksave.ini` from this release.

`mods/quicksave.ini` holds the key bindings and timing settings; missing keys keep their defaults (F5, F6, 10 second quiet gap, 60 second save timeout).

Windows x64 only. On Linux, run the runner under Proton/Wine: the DLL is a Windows binary.

See the README in the zip for configuration and notes.

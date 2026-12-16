Standalone VISE plugin that adds quick save and quick load keys to the supported build. F5 saves the current game into the current slot, F6 loads it back, both without opening the pause menu.

## Install

1. Install [VISE](https://github.com/letilav0/VISE/).
2. Download the release zip below and extract it into your VISE setup. The zip contains the `plugins/` and `scripts/` folders, so extract them in place:
   - `plugins/quicksave.asi`
   - `plugins/quicksave.ini`
   - `scripts/quicksave_hud.luau`
3. Start the game. Press F5 in gameplay to save and F6 to load.

The HUD script shows native toasts for save and load outcomes and needs `vise-luau`. Without it the plugin still works and logs to `vise.log`.

`plugins/quicksave.ini` holds the key bindings and timing settings; missing keys keep their defaults (F5, F6, 10 second quiet gap, 60 second save timeout).

On Linux, run VISE's Windows bundle under Proton/Wine (for example PengVIn's `run.sh`). `quicksave.asi` is a Windows x64 binary, not a native `.so`.

See the README in the zip for configuration and notes.

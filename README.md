# FS32 Doom

**[Play in your browser](https://imperishableneet.github.io/fs32-doom/)** · [Download the player and cartridge](https://github.com/ImperishableNEET/fs32-doom/releases/latest)

![Freedoom Phase 2 gameplay on Field Station 32 in 4:3, with the player firing a pistol in the opening level](screenshots/freedoom-phase-2.png)

The Field Station 32 port uses the 256-color video mode, 4:3 scanout and the engine's palette flashes. Play either phase of Freedoom from the launcher. To use a legally acquired Doom or Doom II base IWAD, choose **Mount local IWAD**. The browser reads the file locally.

WASD moves and strafes. Q/R or arrow keys turn. Shift runs, E or Space uses doors and switches, and Ctrl or left click fires. Click the playfield for mouse aiming. Esc releases the mouse and opens the game menu. F8 cycles brightness.

To build the player, clone [Field Station 32](https://github.com/ImperishableNEET/field-station-32) alongside this repo, then run `python -B iwad/build.py --out dist`. For a private offline player with your own base IWAD baked in, run `python iwad/patch.pyw` or pass the IWAD path to the builder. Keep the patched output private.

Uses [wasmdoom v0.0.2](https://github.com/theMagicalKarp/wasmdoom/tree/v0.0.2) and [Freedoom 0.13.0](https://github.com/freedoom/freedoom/releases/tag/v0.13.0). The engine runs on the host through the cartridge SDK and draws through the emulated indexed display. See the [port notes](iwad/README.md) for details.

## License and source

The integrated FS32 Doom player and its original integration code are distributed under [GPL-2.0-only](COPYING). The standalone Field Station 32 emulator keeps its MIT license. Freedoom game data, the OPL component, and the bundled interpreter and parser retain their respective upstream licenses.

The [corresponding source archive](https://github.com/ImperishableNEET/fs32-doom/releases/latest/download/FS32-Doom-source.zip) contains the exact player integration, emulator source, upstream engine source, and build scripts used for this release. The browser player also provides notices at [#licenses](https://imperishableneet.github.io/fs32-doom/#licenses).

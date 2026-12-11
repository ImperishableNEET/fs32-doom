# Field Station 32 · IWAD reader

Run **Field Station 32 - IWAD.html** directly in a modern browser. The first
two choices stream the existing Freedoom phases from the wasmdoom project
when selected (about 29 MB each). The third reads a base IWAD on your device.
It does not upload the file. Use a trusted, extracted IWAD, not a ZIP or PWAD.
Reload the page to eject. Audio may require a click or keypress.

To make a private offline copy, open **patch.pyw** with Python 3 and Tk.
Choose the base IWAD and a destination. Alternatively run from the repository root

    python -B iwad/build.py "path/to/DOOM.WAD" --out dist

Both .private.html and .private.fc32 include the selected game data. Keep them
private. The original remains unchanged. Without an IWAD argument, the builder
produces the generic launcher and iwad.fc32. Serving the repository over localhost
also supports emulator.html?cart=iwad after that build. Building needs Python 3
and network access for the first digest-checked engine download.

The FC32 firmware schedules SDK frames and input. The host runs the existing
[wasmdoom v0.0.2 engine](https://github.com/theMagicalKarp/wasmdoom/tree/v0.0.2)
at 35 ticks per second. The SDK copies 320×200 one-byte indices directly into
the alternate video bank and reloads all 256 RGB888 entries each frame, including
damage and pickup flashes. Scanout repeats lines at 5:6 to produce 320×240
(4:3) and performs one palette lookup per output pixel. The engine and IWAD occupy host
memory outside the 2 MiB CPU. The loader uses Web Audio and an OPL worklet
where available. Browser audio policy can restrict playback. The station
battery is separate from Theseus. All installed IWAD save slots share one
384 KiB dictionary and may exhaust it. The browser may isolate saves by file URL.

The integrated player is GPL-2.0-only. The standalone emulator is MIT-licensed
and the OPL component includes LGPL v2.1 terms. See the player's #licenses
view for the texts and the [release](https://github.com/ImperishableNEET/fs32-doom/releases/latest)
for the matching player, emulator and engine source. The generic cartridge
loads game data separately. [Freedoom](https://freedoom.github.io/) supplies the
public browser edition's data.

## Display registers

Device offset 0x120 selects RGB555 (0, reset) or indexed (1). Indexed mode
aliases the first 64,000 bytes of each video bank. Each VRAM word holds four
pixels, low byte first. Clear at 0x10c uses the low byte. Select a palette entry
at 0x124 and write 0x00RRGGBB to 0x128 to advance the cursor modulo 256.
Reads leave the cursor in place. Both banks share the palette. Flip at 0x104
latches the resulting picture. The SDK bulk upload leaves the cursor unchanged.
Use the triangle rasterizer in RGB555 mode only.

Press F8 during play to cycle between normal brightness and three lighter
settings. This display setting resets on reload. It operates after the game
palette, so pickup and damage effects continue to work.

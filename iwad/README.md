# Field Station 32 · IWAD reader

Run **Field Station 32 - IWAD.html** directly in a modern browser. The first
two choices stream the existing Freedoom phases from the wasmdoom project
when selected (about 29 MB each). The third reads a base IWAD on your device.
It does not upload the file. Use a trusted, extracted IWAD, not a ZIP or PWAD.
Confirm the game's Quit prompt to return to the disc menu. A private cartridge
offers its built-in IWAD there so it can boot again. Audio may require a click
or keypress. Use the fullscreen button in the disc menu or F10 during play.
The default Doom view fills the 4:3 picture above the original status bar.

Impact effects start enabled. Toggle **Impact effects** in the disc menu or
press **Shift+B** in game. Hits throw directional, palette-lit droplets,
streaks and clots, with a short red mist at the impact. Melee, shotgun pellets, explosions and overkill deaths
produce distinct deposits. Droplets vary in size and spray from a slightly
different wound position on each hit. Larger airborne droplets leave larger
marks. Wet walls and low ceilings shed droplets that can reach the floor and
enlarge small pools. Surface deposits blend with the Doom palette so walls
and floors retain texture. The effects have their own 35 Hz updates, bounded
lifetime and random stream. They do not enter saved games or change damage.

Press **Shift+I** to show the input trace in a recording. It shows the
pointer lock and focus state, time since the last lock change, mouse deltas
and report count on the last input tic, and the yaw of the player and the
rendered view in degrees. **Sent X** and **Queue** are signed Doom input units.
**Filtered** counts anomalously large captured mouse reports that were damped.
**CLIPPED** means the pending queue reached its limit. **Sens** is the Doom
setting. The browser reports relative motion, not the device's hardware DPI.

To make a private offline copy, open **patch.pyw** with Python 3 and Tk.
Choose the base IWAD and a destination. Alternatively run from the repository root

    python -B iwad/build.py "path/to/DOOM.WAD" --out dist

Both .private.html and .private.fc32 include the selected game data. Keep them
private. The original remains unchanged. Without an IWAD argument, the builder
produces the generic launcher and iwad.fc32. Serving the repository over localhost
also supports emulator.html?cart=iwad after that build. Building needs Python 3
and network access for the first digest-checked license downloads.
To rebuild the bundled game and music modules, extract the wasmdoom v0.0.2 source and run
`python -B iwad/build-engine.py path/to/wasmdoom-0.0.2` with Zig 0.16.0.
The build script adds the FS32 Quit event at the engine shutdown entry point,
mixes host controller input into game tics, draws native automap counters,
corrects the IWAD OPL pitch path, and exposes positional sound and live sector
openings to the FS32 mixer.

The IWAD OPL option uses the mounted disc's GENMIDI records and DOS Doom's
octave convention, signed voice offsets, fixed drum notes and second-voice
detune. The sampled instruments use concert-pitch MIDI roots. This keeps the
OPL convention out of sample metadata. For a new bank, run
`python iwad/audit-bank-tuning.py path/to/bank-data.js` with NumPy installed.
It compares periodic waveforms against their declared roots and flags candidates
for review. Drum hits and noisy or unstable recordings need listening.

Open F4 and switch **Stereo reply** to compare the same performance in
place. The FS32 mixer sends a quiet stereo return from both the original
OPL and sampled music, as well as game effects. It keeps the stronger
reflection on the source side. The sampled bank also uses the hardware
voice table for pan motion on selected held guitars and melodic patches.
The first step holds their authored pan, with zero detune and unity level
throughout. Music tone and trims remain independently adjustable.

The FC32 firmware schedules SDK frames and input. The host runs the existing
[wasmdoom v0.0.2 engine](https://github.com/theMagicalKarp/wasmdoom/tree/v0.0.2)
at 35 ticks per second. The SDK copies 320×200 one-byte indices directly into
the alternate video bank and reloads all 256 RGB888 entries each frame, including
damage and pickup flashes. Gameplay still advances on Doom's original 35 Hz tics.
The renderer interpolates the camera between tics during active play, allowing
about 60 distinct FS32 scanouts per second at 60 Hz. Menu, pause, automap, level
wipes, and teleport snaps preserve their original timing. Firefox and Edge
were checked on the original Doom E1M1 using a privately mounted IWAD. Scanout repeats lines at 5:6 to produce 320×240
(4:3) and performs one palette lookup per source pixel. On repeated lines
scanout copies the expanded row. The engine and IWAD occupy host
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

Hold Home for a 2x field loupe centered above the status bar. Release it to restore normal scanout.

Press F8 during play to cycle between normal brightness and three lighter
settings. This display setting resets on reload. It operates after the game
palette, so pickup and damage effects continue to work. Press F9 to download a
320×240 PNG of the current scanout, including the active palette and
brightness setting.

Press Tab to show the automap and its live kill, item and secret counts, plus
elapsed level time. It uses the same counters as the intermission. The
engine draws the counters in its native level-title lettering. They appear in captured scanout.
Inspired by [Crispy Doom's level stats](https://github.com/fabiangreffrath/crispy-doom/wiki/Crispness-Menu#show-level-stats).

Pad support uses the browser's standard gamepad mapping. Press and release any
button to wake the controller. The D-pad and A operate the disc and game menus.
In game the left stick moves and strafes, the right stick turns, LT runs, RT
fires and A uses. LB and RB cycle owned weapon slots. The two shotguns share the
original weapon slot. View opens the automap and Menu opens the game menu.
On the automap, Y toggles following, the D-pad pans with follow off, and LB/RB
zoom. B cancels prompts or opens the game menu. The analog controls and
controller weapon shortcuts draw on [Doom 64's manual](https://www.retrogames.cz/manualy/N64/Doom_64_-_Nintendo_64_-_Manual.pdf#page=6)
and [Chocolate Doom's gamepad support](https://www.chocolate-doom.org/Gamepad.html).

On equipped stations, the FS32 samples the player's position five times a
second and follows the mounted map's classic BSP into its sector. Sky and
opposing wall distances distinguish broad open ground from narrow outdoor
cuts. Tall, dim indoor sectors receive the cave return; other roofed sectors
use the short room return. Unsupported node layouts fall back to open ground.

World acoustics are enabled by default. A read-only handoff from the engine
supplies simultaneous emitter positions and live sector heights. The player
looks for a clear ray first, then for a short path through an open portal.
An obstructed cry or mechanism loses high frequencies, and its apparent
source moves to the opening when one is found. In enclosed spaces, a single
early reflection can arrive from a nearby wall independently of the dry sound.
Doors and lifts change the available openings as they move.

Doors, enemy calls and explosions feed the room return at full send. Most
weapon attacks use half send and reload mechanisms use a quarter. Pickup,
blocked-use and radio cues stay dry. Clear sources retain the engine's
distance, pan and pitch. The score bypasses the room send. Music and effects
meet in the FS32 stereo tone stage, where a bass shelf, recessed midrange and
brief high-frequency attack accent shape the final output.

The launcher opens with **Instrument bank: Original IWAD**. Cycle through
**FS32 sampled guitar and bass** and **FS32 Thrash** before mounting a disc.
The smaller sampled bank substitutes programs 29, 30 and 34. Thrash uses
additional guitar articulations, bass recordings and acoustic drum hits, plus
recorded instruments for the organ and other parts heard in Doom II. The
mounted IWAD supplies the score and the OPL patches for programs outside the
sampled bank. All modes use the same stereo tone stage.
See [recording sources and candidate comparison](recorded-bank-sources.md) and [sample credits for The Demon's Dead](demon-bank-sources.md).

Press **F4** for music and effects trims, left/right peak meters, and flat
or arcade music tone. The effects tone stays on the arcade profile.

The player reads Doom MUS and standard format 0/1 MIDI into the FS32 music
clock. It renders both Freedoom discs' built-in scores with the disc's
GENMIDI and any optional sampled instruments selected in the launcher.
Some MIDI controls beyond the Doom music driver have no equivalent.

**Phase 1 episode four: Double Impact** can be selected before mounting
Freedoom Phase 1. It substitutes the nine episode-four tracks in memory
using the CC0 [Double Impact MIDI Pack](https://opengameart.org/content/double-impact-midi-pack)
by continuum.mid, Matzu, R0rque, Korp, and ZeMystic. The base IWAD and save
namespace use the original disc.

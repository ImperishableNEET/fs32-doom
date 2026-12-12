# Recorded instruments for The Demon's Dead

The Thrash bank plays the original `D_DEAD` MUS from the supplied Doom II IWAD. Its samples replace the matching General MIDI programs and percussion timbres. They also respond to those same patches in other songs. The cartridge includes no Doom II music or IWAD data in its sampler assets.

| GM program (zero-based) | Voices | Source |
| --- | --- | --- |
| 32 | Pizzicato contrabass for acoustic bass | Solo contrabass in [Versilian Studios Chamber Orchestra 2 Community Edition](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e/Strings/Solo%20Contrabass/Pizz), CC0 |
| 43 | Bowed non-vibrato contrabass | [VSCO 2 CE Solo Contrabass](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e/Strings/Solo%20Contrabass/SusNV), CC0 |
| 46 | Concert harp | [VSCO 2 CE Harp](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e/Strings/Harp), CC0 |
| 47 | Timpani with two takes per drum | [VSCO 2 CE Timpani](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e/Percussion/Timpani), CC0 |
| 107 | Three notes from a 13-string koto performance | [Koto performance by Torsodog](https://commons.wikimedia.org/wiki/File:Koto_performance.ogg), [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/) |
| Drum note 52 | Two overhead china cymbal hits | [Karoryfer Big Rusty Drums](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/tree/f07ce00df34a46b6b08375be56fe116cf15782bc/Samples/china_18/cn/oh), CC0 |

The bank uses the shared VSCO quiet pipe-organ recording for GM rock organ (18), alongside the shared distorted guitars and drum kit. The IWAD synthesizes the synth brass (63), square (80), calliope (82) and sweep pad (95).

The koto extracts were cut down to individual plucks, pitch-adjusted where needed, mixed to mono, filtered, trimmed and encoded as 22.05 kHz 8-bit logarithmic PCM. The source recording's hash is verified before the build. Other samples were selected and processed in the same format. The VSCO contrabass filename convention uses middle C = C3, and the selection uses sounding MIDI roots. For timpani, the struck resonance determines each root and fine tuning.

Run `python build-demon-bank.py` with NumPy and FFmpeg available to rebuild `demon-bank-data.js` from its pinned sources.

# Recorded Doom cartridge bank

Karoryfer dedicates all its free sample libraries to the public domain under CC0, explicitly including older downloads bearing earlier notices. The samples below use public-domain audio. See [the additional sample credits](demon-bank-sources.md) for the other sources used by Thrash. [Karoryfer license statement](https://shop.karoryfer.com/pages/free-samples)

| MUS program | Instrument and source | Cartridge treatment |
| --- | --- | --- |
| 29 Overdriven Guitar | Brian Wood’s green Gretsch Anniversary, ordinary forte twang samples, round robin 1. [Black And Green Guitars](https://github.com/sfzinstruments/karoryfer.black-and-green-guitars/tree/b3b3249d37dc977a1a297bd2dc053e6d9b6b805c) | Moderate soft clipping, 4.1 kHz low-pass |
| 30 Distortion Guitar | Brian Wood’s black Höfner Club from the same session, ordinary forte twang samples, round robin 1. [Recording notes](https://github.com/sfzinstruments/karoryfer.black-and-green-guitars/blob/b3b3249d37dc977a1a297bd2dc053e6d9b6b805c/readme.txt) | Higher soft clipping, 3.5 kHz low-pass |
| 34 Electric Bass (pick) | Squier Jazz Bass, both pickups, direct recording, forte sustained samples, round robin 1. The source documentation leaves the picking technique unspecified. [Growlybass recording notes](https://github.com/sfzinstruments/karoryfer.growlybass/blob/4f483268fc66b5a6d5781d421c0d11b8d08d3fc6/readme.txt) | Gentle saturation, 4.1 kHz low-pass |

## Candidate comparison

The measurements below compare individual recorded attacks before processing. Attack level is the RMS over the first 100 ms after onset, and body level is the RMS from 300 to 400 ms. The centroid uses power weighting and a Hann window over the attack. These measurements informed the selection. Listening preference remains open.

| Candidate | Source note | Attack above body | Attack centroid |
| --- | --- | ---: | ---: |
| Green Gretsch | A2 | 1.4 dB | 421 Hz |
| Black Höfner | A2 | 2.9 dB | 474 Hz |
| [Shinyguitar electric](https://github.com/sfzinstruments/karoryfer.shinyguitar/tree/57243cca85277dbcc120ce17c6178032f93c80f3) | A2 | 7.3 dB | 452 Hz |
| Growlybass direct | A1 | 8.7 dB | 559 Hz |
| [Fashionbass neck pickup](https://github.com/sfzinstruments/karoryfer.fashionbass/tree/0703973b300a6bacb837602be9b588ab64732a72) | A♭1 | 8.7 dB | 394 Hz |

The Gretsch retains the most body under drive. The Höfner gives the second guitar a sharper attack, while Shinyguitar loses more level over the same interval. Growlybass has more upper-harmonic energy than the neighboring Fashionbass recording at onset.

## Rebuilding

Run `python build-recorded-bank.py` with NumPy installed and FFmpeg on PATH. The builder fetches named WAV files from immutable Git revisions and prints the SHA-256 of each original. It trims the leading silence, filters and saturates each recording, resamples to 22,050 Hz, fades the tail, and encodes the mono PCM using 8-bit logarithmic companding. The round-robin and velocity selections are fixed. Each note uses the closest available root with playback-rate transposition. The bank contains eight roots per guitar and seven bass roots. The bass roots use sounding pitch, one octave below the library’s written SFZ key centers.

The three changed programs in D_E1M1 have 1,630 note attacks. The longest guitar gate is 0.807 seconds and the longest bass gate is 0.193 seconds. Samples have up to 2.15 seconds of recorded decay. The build uses only the instrument recordings. The original score and stock GENMIDI bank come from the player’s IWAD at runtime.

## Thrash

- Program 30 uses eleven bridge-pickup roots from the [FreePats FSBS Distorted #2 bank](https://github.com/freepats/electric-guitar-FSBS-dist2/tree/21261b8bcb02d1cbf52dc02f1b1636df52d4a947), a recorded Fender processed through an amplifier and effects rack. E2, A2 and D3 use alternate picks from the same session. Both FreePats distortion banks derive from the same performance set. In the 100 ms attack window, #2's low E had a 913 Hz spectral centroid, compared with 478 Hz for #1. [FreePats CC0 release and recording notes](https://freepats.zenvoid.org/ElectricGuitar/distorted-electric-guitar.html)
- Program 29 uses eighteen Gretsch staccato roots for notes up to 22 MUS ticks. The eight added upper roots use two takes apiece. Sustained notes use the open recordings. The source identifies these takes as staccato and leaves the muting technique unspecified. [Gretsch recording library](https://github.com/sfzinstruments/karoryfer.black-and-green-guitars/tree/b3b3249d37dc977a1a297bd2dc053e6d9b6b805c)
- Program 34 uses seven concert-pitch roots from Andrea Biasior's picked Yamaha RBX recordings and Karoryfer's Blue five-string recordings. The Blue filenames are an octave above sounding pitch. Correcting those roots restores the written bass register, including E1M1’s 164 E2 attacks. E1 cycles through four takes and E2 through three. The Blue takes start just before their main attack, with the first 50 ms energy matched to the untrimmed take. Program 37 uses brighter Yamaha fingerstyle recordings for the slap-bass part. Both bass patches have an 18 ms release to keep repeated notes distinct. [FreePats Yamaha recordings](https://freepats.zenvoid.org/ElectricGuitar/clean-electric-bass.html) · [Blue bass recordings](https://github.com/sfzinstruments/karoryfer.black-and-blue-basses/tree/6e7d674cdb41be7a54dbccb15472401ad01099b9)
- Program 18 uses Simon Dalzell’s quiet pipe-organ recordings, with roots spanning D♯3 to A5, for the rock-organ part. [VSCO 2 organ recordings](https://github.com/sgossner/VSCO-2-CE/tree/440300901dfe9275fd84e0b7763af1f8443ae62e/Keys/Organ)
- The [Big Rusty Drums kit](https://github.com/sfzinstruments/karoryfer.big-rusty-drums/tree/f07ce00df34a46b6b08375be56fe116cf15782bc) covers every kit note in Entryway and E1M1. The extra kick, two toms and ride preserve the additional percussion notes heard in Entryway. The 15-inch center strike and 18-inch mallet strike also supply the separate pitched drum programs 117 and 118. [Karoryfer’s CC0 grant](https://shop.karoryfer.com/pages/free-samples)

For a pitched instrument, the closest recorded root is chosen before cycling its takes per MIDI channel and note. A new song or an explicit restart resets the counters. The preserved event sequence still controls velocity, gate, bend and timing. Stock OPL and the existing Sampled bank remain the other launcher choices.

Run `python build-thrash-bank.py` to rebuild the additional sample ROM. It
fetches the pinned source recordings and prints their SHA-256 digests.

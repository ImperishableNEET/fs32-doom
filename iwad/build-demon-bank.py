"""Pack the recorded harp, strings, timpani, koto and china cymbal."""
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
from tempfile import gettempdir
from urllib.parse import quote
from urllib.request import Request, urlopen

import numpy as np

HERE = Path(__file__).resolve().parent
CACHE = Path(gettempdir()) / "fs32-demon-bank"
VSCO = "https://raw.githubusercontent.com/sgossner/VSCO-2-CE/440300901dfe9275fd84e0b7763af1f8443ae62e/"
DRUMS = "https://raw.githubusercontent.com/sfzinstruments/karoryfer.big-rusty-drums/f07ce00df34a46b6b08375be56fe116cf15782bc/"
KOTO = "https://upload.wikimedia.org/wikipedia/commons/2/2e/Koto_performance.ogg"
KOTO_SHA1 = "34f41c29fc7ee3ecfb631d7f09d58dd61322f82d"
RATE = 22050


def fetch(url):
    filename = hashlib.sha256(url.encode()).hexdigest()[:16] + "-" + url.split("/")[-1]
    cached = CACHE / filename
    if not cached.is_file():
        with urlopen(Request(url, headers={"User-Agent": "FS32 audio asset builder/1.0"}), timeout=45) as response:
            content = response.read()
        if content[:4] not in (b"RIFF", b"fLaC", b"OggS"):
            raise ValueError(f"Expected a recording from {url}")
        cached.write_bytes(content)
    if url == KOTO and hashlib.sha1(cached.read_bytes()).hexdigest() != KOTO_SHA1:
        raise ValueError("Koto source hash has changed")
    return cached


def pack(item):
    program, note, url, start, duration, filters, gain, cents = item
    recording = fetch(url)
    if cents:
        filters += f",asetrate={round(RATE * 2 ** (cents / 1200))},aresample={RATE}"
    decoder = ["ffmpeg", "-v", "error", "-ss", str(start), "-i", str(recording),
               "-t", str(duration), "-ac", "1", "-af", f"aresample={RATE},{filters}",
               "-ar", str(RATE), "-f", "f32le", "-"]
    pcm = np.frombuffer(subprocess.check_output(decoder), dtype="<f4").copy()
    peak = np.max(np.abs(pcm))
    if not peak:
        raise ValueError(f"No audio in {recording}")
    if not start:
        onset = np.flatnonzero(np.abs(pcm) > peak * .016)[0]
        pcm = pcm[max(0, onset - 32):]
    pcm *= .88 / np.max(np.abs(pcm))
    attack = 36 if program == 107 else 4
    pcm[:attack] *= np.linspace(0, 1, attack)
    fade = min(len(pcm) // 2, int(RATE * (.07 if program == 107 else .15)))
    pcm[-fade:] *= np.linspace(1, 0, fade)
    encoded = np.sign(pcm) * np.log1p(255 * np.abs(pcm)) / np.log(256)
    return [program, note, base64.b64encode((encoded * 127).round().astype(np.int8)).decode(), gain]


def main():
    CACHE.mkdir(exist_ok=True)
    items = []
    for note, name in [(59, "B3"), (62, "D4"), (65, "F4"), (69, "A4"),
                       (72, "C5"), (76, "E5"), (79, "G5"), (83, "B5")]:
        url = VSCO + f"Strings/Harp/KSHarp_{name}_mf.wav"
        items.append((46, note, url, 0, 1.55, "highpass=f=75,lowpass=f=7600", .112, 0))

    # VSCO contrabass file pitch labels use middle C = C3.
    basses = [(28, "E0"), (31, "G0"), (34, "A#0"), (36, "C1"),
              (38, "D1"), (40, "E1"), (42, "F#1"), (45, "A1"), (49, "C#2")]
    for note, name in basses:
        volume = 3 if name in ("E0", "G0", "A#0", "C1", "E1") else 1
        for take in (1, 2):
            url = VSCO + quote(f"Strings/Solo Contrabass/Pizz/BKCtbss_Pizz_{name}_v{volume}_rr{take}.wav")
            items.append((32, note, url, 0, 1.35, "highpass=f=27,lowpass=f=5800", .138, 0))
        url = VSCO + quote(f"Strings/Solo Contrabass/SusNV/BKCtbss_SusNV_{name}_v1_rr1.wav")
        items.append((43, note, url, 0, 3.8, "highpass=f=22,lowpass=f=4400", .095, 0))

    # Center each drum on its measured resonance and tune it to concert pitch.
    for drum, (note, cents) in enumerate(((41, -49), (47, 34), (50, 46), (52, -44), (54, -53)), 1):
        for take in (1, 2):
            url = VSCO + f"Percussion/Timpani/Timpani{drum}_Hit_v3_rr{take}_Sum.wav"
            items.append((47, note, url, 0, 1.35, "highpass=f=30,lowpass=f=6500", .142, cents))

    # Cut single attacks between the adjacent plucks in the Commons performance.
    for note, start, duration, cents in [(63, .020, .149, 0), (65, 27.306, .56, -12),
                                          (70, 28.137, .65, 18)]:
        items.append((107, note, KOTO, start, duration, "highpass=f=245,lowpass=f=6800", .142, cents))

    for take in (1, 2):
        url = DRUMS + f"Samples/china_18/cn/oh/cn_vl2_rr{take}.flac"
        items.append((145, 52, url, 0, 1.25, "highpass=f=150,lowpass=f=9600", .061, 0))

    # Load all source files first so multiple koto cuts share the same cache safely.
    sources = sorted({item[2] for item in items})
    with ThreadPoolExecutor(max_workers=8) as pool:
        list(pool.map(fetch, sources))
        rows = list(pool.map(pack, items))
    attribution = (
        "// Koto extracts from Koto performance.ogg by Torsodog, CC BY 3.0.\n"
        "// Trimmed to individual notes, pitch adjusted, filtered and mono encoded.\n"
        "// https://commons.wikimedia.org/wiki/File:Koto_performance.ogg\n"
        "// https://creativecommons.org/licenses/by/3.0/\n"
    )
    header = "'use strict';\n// Generated by build-demon-bank.py.\n" + attribution
    payload = ",\n".join(json.dumps(row, separators=(",", ":")) for row in rows)
    (HERE / "demon-bank-data.js").write_text(header + "globalThis.FieldDemonBankData = [\n" +
                                           payload + "\n];\n", encoding="ascii")


if __name__ == "__main__":
    main()

"""Pack the CC0 thrash recordings for the FS32 sampler."""
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess
from tempfile import gettempdir
from urllib.parse import quote
from urllib.request import urlopen

import numpy as np

HERE = Path(__file__).resolve().parent
CACHE = Path(gettempdir()) / "fs32-karoryfer"
GUITAR = ("freepats/electric-guitar-FSBS-dist2", "21261b8bcb02d1cbf52dc02f1b1636df52d4a947")
STACCATO = ("sfzinstruments/karoryfer.black-and-green-guitars", "b3b3249d37dc977a1a297bd2dc053e6d9b6b805c")
BASS = ("sfzinstruments/karoryfer.black-and-blue-basses", "6e7d674cdb41be7a54dbccb15472401ad01099b9")
LOW_BASS = ("freepats/electric-bass-YR", "8dcb7ea9116f417273ef8c030d15e7b3aa654301")
DRUMS = ("sfzinstruments/karoryfer.big-rusty-drums", "f07ce00df34a46b6b08375be56fe116cf15782bc")
ORGAN = ("sgossner/VSCO-2-CE", "440300901dfe9275fd84e0b7763af1f8443ae62e")
RATE = 22050


def extract(item):
    program, note, source, name, gain, seconds = item
    repo, revision = source
    cached = CACHE / (revision + "-" + name.replace("/", "-"))
    if not cached.is_file():
        url = f"https://raw.githubusercontent.com/{repo}/{revision}/{quote(name)}"
        with urlopen(url, timeout=45) as response:
            content = response.read()
        if content[:4] not in (b"RIFF", b"fLaC"):
            raise ValueError(f"Expected original recording from {url}")
        cached.write_bytes(content)
    drum = program >= 128 or program in (117, 118)
    if drum:
        filters = "highpass=f=30"
    elif program == 18:
        filters = "highpass=f=160,lowpass=f=3100,equalizer=f=1550:t=q:w=0.85:g=-3"
    elif program == 37:
        filters = "highpass=f=33,equalizer=f=1050:t=q:w=0.85:g=5,lowpass=f=5500"
    elif program == 34:
        filters = "highpass=f=31,equalizer=f=740:t=q:w=0.85:g=2,lowpass=f=5000"
    else:
        filters = "highpass=f=95,lowpass=f=5400"
    data = subprocess.check_output([
        "ffmpeg", "-v", "error", "-i", str(cached), "-t", str(seconds),
        "-af", filters, "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"
    ])
    waveform = np.frombuffer(data, dtype="<f4").copy()
    peak = np.max(np.abs(waveform))
    start = np.flatnonzero(np.abs(waveform) > peak * .018)[0]
    preroll = 4 if drum else 120 if program == 18 else 17
    waveform = waveform[max(0, start - preroll):]
    if program == -29:
        waveform = np.tanh(waveform * (2.4 / np.percentile(np.abs(waveform[:4000]), 95)))
    waveform *= .9 / np.max(np.abs(waveform))
    if source == BASS:
        # These DI takes have a quiet lead-in before the string's main attack.
        # Keep a short lead-in at the rise, then match the original 50 ms energy.
        window = round(RATE * .005)
        early = waveform[:round(RATE * .080)]
        energy = np.concatenate(([0.], np.cumsum(early.astype(np.float64)**2)))
        envelope = energy[window:] - energy[:-window]
        rise = np.flatnonzero(envelope >= envelope.max() * .55**2)[0]
        start = max(0, rise - round(RATE * .003))
        short_note = round(RATE * .050)
        original_energy = np.sum(waveform[:short_note]**2)
        waveform = waveform[start:].copy()
        attack_fade = round(RATE * .002)
        waveform[:attack_fade] *= np.linspace(0, 1, attack_fade)
        gain *= float(np.sqrt(original_energy / np.sum(waveform[:short_note]**2)))
    fade = min(len(waveform), int(RATE*(.05 if drum else .09)))
    waveform[-fade:] *= np.linspace(1, 0, fade)
    waveform[:4] *= np.linspace(0, 1, 4)
    encoded = np.sign(waveform) * np.log1p(255 * np.abs(waveform)) / np.log(256)
    packed = base64.b64encode((encoded * 127).round().astype(np.int8)).decode()
    row = [program, note, packed, gain]
    if program in (34, 37):
        row.append(.018)
    return row, hashlib.sha256(cached.read_bytes()).hexdigest()


def main():
    CACHE.mkdir(exist_ok=True)
    guitars = [(40, "E2_s1", 3), (41, "F2_s1", 1), (45, "A2_s2", 2),
               (48, "C3_s2", 1), (50, "D3_s3", 2), (52, "E3_s3", 1),
               (55, "G3_s4", 1), (59, "B3_s5", 1), (64, "E4_s6", 1),
               (72, "C5_s6", 1), (82, "A#5_s6", 1)]
    items = [(30, note, GUITAR, f"samples/bridge/{name}_{take:02}.flac", .084, 1.25)
             for note, name, takes in guitars for take in range(1, takes+1)]
    staccato = [(40, "e3", 3), (45, "a3", 2), (46, "bb3", 1), (47, "b3", 1),
                (48, "c4", 1), (49, "db4", 1), (50, "d4", 2), (52, "e4", 1),
                (55, "g4", 1), (57, "a4", 1)]
    items += [(-29, note, STACCATO, f"Samples/green/stac/staccato_{name}_rr{take}.wav", .081, .48)
              for note, name, takes in staccato for take in range(1, takes+1)]
    lead = [(59, "b4"), (61, "db5"), (64, "e5"), (67, "g5"), (71, "b5"),
            (72, "c6"), (76, "e6"), (81, "a6")]
    items += [(-29, note, STACCATO, f"Samples/green/stac/staccato_{name}_rr{take}.wav", .105, .48)
              for note, name in lead for take in (1,2)]
    # Retain the Yamaha picked A and alternate bass performances on E1.
    # The Blue sample filenames use pitches an octave above concert pitch.
    items += [(34, note, LOW_BASS, f"samples/pick/{name}.flac", .093, 1.1)
              for note, name in [(28, "E"), (33, "A")]]
    basses = [(23, "b1", 1), (25, "db2", 1), (28, "e2", 3), (31, "g2", 1),
              (37, "db3", 1), (40, "e3", 3)]
    items += [(34, note, BASS, f"Samples/babyblue/reg/babyblue_{name}_f_rr{take}.wav", .104, 1.1)
              for note, name, takes in basses for take in range(1, takes+1)]
    # For the slap-bass slot, give the secondary bass part a distinct, bright
    # finger attack and keep it below the primary picked bass.
    items += [(37, note, LOW_BASS, f"samples/finger/{name}.flac", .084, .95)
              for note, name in [(28,"E"), (31,"G"), (34,"A#"), (36,"C"), (39,"D#")]]
    # Simon Dalzell's pipe organ. The header numbers are take indexes rather
    # than pitches. The pipe fundamentals were checked against concert pitch.
    items += [(18, note, ORGAN, f"Keys/Organ/Quiet/NT5_Man3Quiet_{take}_rr1.wav", .058, 3.6)
              for note, take in [(51,137), (54,140), (57,143), (60,146), (63,149), (66,152),
                                 (69,155), (72,158), (75,161), (78,164), (81,167)]]
    # The two played drum patches respond chromatically, as in the score.
    items += [(117, 41, DRUMS, "Samples/tom_15/center/cl/t15_vl5_rr1.flac", .075, .47),
              (118, 40, DRUMS, "Samples/tom_18/mallet/cl/t18_m_vl5_rr1.flac", .077, .53)]
    drums = [
        (35, "kick_24/kick/kick/k_vl5_rr{rr}", .106, .39, (1,2)),
        (36, "kick_24/kick/kick/k_vl12_rr{rr}", .119, .39, (1,2,3,4)),
        (38, "snare_14/center/top/sn_center_vl8_rr{rr}", .087, .55, (1,2)),
        (40, "snare_14/rimshot/top/sn_rims_vl4_rr{rr}", .093, .55, (1,2,3,4)),
        (41, "tom_22/center/cl/t22_vl5_rr{rr}", .080, .64, (1,)),
        (42, "hihat_14/cl/cl/ht_cl_vl4_rr{rr}", .040, .34, (1,2)),
        (43, "tom_22/center/oh/t22_vl5_rr{rr}", .070, .58, (1,)),
        (44, "hihat_14/chik/cl/ht_chik_vl4_rr{rr}", .033, .34, (1,2)),
        (45, "tom_18/center/cl/t18_vl5_rr{rr}", .076, .60, (1,)),
        (46, "hihat_14/open/cl/ht_open_vl4_rr{rr}", .039, .68, (1,2,3)),
        (47, "tom_15/center/cl/t15_vl5_rr{rr}", .070, .54, (1,)),
        (48, "tom_15/center/oh/t15_vl5_rr{rr}", .066, .54, (1,)),
        (49, "crash_17/cr/oh/cr_vl5_rr{rr}", .055, 1.58, (1,)),
        (50, "tom_14/center/cl/t14_vl5_rr{rr}", .070, .54, (1,)),
        (51, "ride_22/rd/cl/rd_vl5_rr{rr}", .041, .75, (1,)),
        (53, "ride_22/bl/cl/rd_bl_vl4_rr{rr}", .044, .73, (1,)),
        (57, "crash_sizzle_17/cr/oh/crs_vl5_rr{rr}", .051, 1.45, (1,)),
        (59, "ride_sizzle_19/rd/cl/rds_vl5_rr{rr}", .039, .86, (1,)),
    ]
    for note, stem, gain, seconds, variants in drums:
        for rr in variants:
            items.append((128+note-35,note,DRUMS,"Samples/"+stem.format(rr=rr)+".flac",gain,seconds))
    with ThreadPoolExecutor(max_workers=8) as pool:
        results=list(pool.map(extract,items))
    header="'use strict';\n// Generated by build-thrash-bank.py from CC0 recordings.\n"
    payload=",\n".join(json.dumps(row,separators=(",",":")) for row,_ in results)
    (HERE/"thrash-bank-data.js").write_text(header+"globalThis.FieldThrashBankData = [\n"+payload+"\n];\n",encoding="ascii")
    for item,(_,digest) in zip(items,results):
        print(digest,item[3])


if __name__ == "__main__":
    main()

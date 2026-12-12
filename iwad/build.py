"""Build an SDK cartridge. Optionally bind a private, user-supplied base IWAD."""
import argparse, hashlib, struct, sys, tempfile, urllib.request, zlib
from pathlib import Path
HERE = Path(__file__).resolve().parent
station = HERE.parent
if not (station/'build_cart.py').is_file():
    station = HERE.parent.parent/'field-station-32'/'machine'
    if not (station/'build_cart.py').is_file():
        raise SystemExit('Clone field-station-32 beside fs32-doom to build cartridges.')
sys.path.insert(0, str(station))
from build_cart import HEADER, build_firmware
from build_portable import build
SOURCE = 'https://github.com/theMagicalKarp/wasmdoom'
TAG = 'v0.0.2'
RAW = 'https://raw.githubusercontent.com/theMagicalKarp/wasmdoom/' + TAG + '/'
PLAYER_SOURCE = 'https://github.com/ImperishableNEET/fs32-doom/releases/download/fs32-doom-0.2.6/FS32-Doom-source.zip'

def dependency(name, url, digest):
    cache = Path(tempfile.gettempdir()) / ('fieldstation-' + digest)
    data = cache.read_bytes() if cache.is_file() else b''
    if hashlib.sha256(data).hexdigest() != digest:
        with urllib.request.urlopen(url, timeout=45) as r:
            data = r.read()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError('Unexpected digest for ' + name)
        cache.write_bytes(data)
    return data

def make(wad=None):
    sources = ('index.html','acoustics.js','sampled-mus.js','midi.js','recorded-bank-data.js',
               'recorded-bank.js','thrash-bank-data.js','demon-bank-data.js','double-impact.json','audio.js','loader.js')
    files = {name: (HERE/name).read_bytes().replace(b'\r\n', b'\n') for name in sources}
    files['indexed.sdk'] = b'1'
    files['engine'] = (HERE/'wasmdoom-fs32.wasm').read_bytes()
    files['music'] = (HERE/'wasmdoom-music-fs32.wasm').read_bytes()
    notices = ('FS32 Doom integration, copyright (c) 2026 ImperishableNEET\n'
               'Integrated player: GPL-2.0-only. Standalone emulator: MIT.\n'
               'Corresponding player, emulator and engine source: '+PLAYER_SOURCE+'\n'
               'wasmdoom '+TAG+' with FS32 launcher, input, automap, OPL pitch, interpolated presentation, and world audio changes\n'
               'Upstream source: '+SOURCE+'/tree/'+TAG+'\n'
               'FS32 engine patch and build recipe: iwad/build-engine.py in the player source tree.\n'
               'Koto samples adapted from Koto performance.ogg by Torsodog, CC BY 3.0.\n'
               'Trimmed, pitch-adjusted, filtered, and encoded in mono.\n'
               'https://commons.wikimedia.org/wiki/File:Koto_performance.ogg\n'
               'https://creativecommons.org/licenses/by/3.0/\n')
    for path, digest in [('LICENSE','8177f97513213526df2cf6184d8ff986c675afb514d4e68a404010521b880643'),
                         ('src/music/opl/LICENSE','e6463343a7f3233d42e58c159eba9f9cd2cccaa517267e1dec59cdb80e6fe784')]:
        notices += path+'\n'+dependency(path, RAW+path,digest).decode()+'\n'
    files['COPYING'] = notices.encode()
    if wad:
        if wad.stat().st_size > 64*1024**2:
            raise ValueError('IWAD exceeds 64 MiB')
        data = wad.read_bytes()
        if data[:4] != b'IWAD' or len(data)<12:
            raise ValueError('Select a base IWAD, not a patch or archive')
        count, start = struct.unpack_from('<II', data, 4)
        if not count or start + count*16 > len(data):
            raise ValueError('Invalid IWAD directory')
        files['user.iwad'] = data
    code = build_firmware()
    rom = bytearray(HEADER.pack(b'FC32',1,len(code),0,0,len(files))) + code
    for key, data in files.items():
        rom.extend(struct.pack('<HI',len(key),len(data))+key.encode()+data)
    rom.extend(struct.pack('<I',zlib.crc32(rom)))
    return rom, notices

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wad', nargs='?', type=Path)
    parser.add_argument('--out', type=Path, default=Path.cwd())
    args = parser.parse_args()
    if args.wad and args.wad.suffix.lower() not in ('.wad','.iwad'):
        parser.error('Select an extracted IWAD file.')
    rom, notices = make(args.wad)
    args.out.mkdir(parents=True,exist_ok=True)
    stem = 'Field Station 32 - IWAD' if not args.wad else args.wad.stem+'.private'
    cart = args.out/('iwad.fc32' if not args.wad else stem+'.fc32')
    html = args.out/(stem+'.html')
    if args.wad and (cart.exists() or html.exists()):
        parser.error('Private output exists. Choose another --out directory.')
    cart.write_bytes(rom)
    build(html, rom, notices)
    print(cart, len(rom))

'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const wasm = new WebAssembly.Module(fs.readFileSync(path.join(__dirname, 'wasmdoom-music-fs32.wasm')));
const rate = 44100;

function measure({note, base = 0, fixed = null, channel = 0, bend = 128, changePatch = false}) {
  const opl = new WebAssembly.Instance(wasm).exports;
  opl.wasmdoom_music_init(rate);
  function transfer(bytes) {
    const address = opl.wasmdoom_music_alloc(bytes.length);
    new Uint8Array(opl.memory.buffer, address, bytes.length).set(bytes);
    return address;
  }
  // Neutral sustained sine carrier, plus a deliberately different patch for
  // checking that an already-held note keeps its original pitch assignment.
  const bank = Buffer.alloc(8 + 175 * 36);
  bank.write('#OPL_II#');
  const patch = 8 + (channel === 15 ? 128 + note - 35 : 0) * 36;
  bank[patch] = Number(fixed !== null);
  bank[patch + 2] = 128;
  bank[patch + 3] = fixed ?? 0;
  bank[patch + 4] = 0x21;
  bank[patch + 9] = 63;
  bank[patch + 11] = 0x21;
  bank[patch + 12] = 0xf0;
  bank.writeInt16LE(base, patch + 18);
  bank[8 + 36] = 1;
  bank[8 + 36 + 3] = 30;
  opl.wasmdoom_music_set_genmidi(transfer(bank), bank.length);
  const events = [
    0x90 | channel, note | 128, 120, 4,
    ...(changePatch ? [0x40 | channel, 0, 1] : []),
    0xa0 | channel, bend, 0x81, 0x0c, 0x60
  ];
  const song = Buffer.alloc(16 + events.length);
  song.write('MUS\x1a');
  song.writeUInt16LE(events.length, 4);
  song.writeUInt16LE(16, 6);
  song.set(events, 16);
  opl.wasmdoom_music_register(1, transfer(song), song.length);
  opl.wasmdoom_music_play(1, 0);
  opl.wasmdoom_music_set_volume(15);
  const audio = [];
  for (let block = 0; block < 40; block++) {
    const address = opl.wasmdoom_music_render(256);
    const samples = new Float32Array(opl.memory.buffer, address, 512);
    if (block >= 20) for (let i = 0; i < 512; i += 2) audio.push(samples[i]);
  }
  const crossings = [];
  for (let i = 1; i < audio.length; i++) {
    if (audio[i - 1] <= 0 && audio[i] > 0) {
      crossings.push(i - audio[i] / (audio[i] - audio[i - 1]));
    }
  }
  return rate * (crossings.length - 1) / (crossings.at(-1) - crossings[0]);
}

for (const [event, expectedNote] of [
  [{note: 69}, 81],
  [{note: 69, base: -12}, 69],
  [{note: 69, fixed: 57, base: -12}, 69],
  [{note: 69, fixed: 57, bend: 192}, 70],
  [{note: 69, changePatch: true}, 81],
  [{note: 100}, 100],
  [{note: 36, channel: 15}, 72]
]) {
  const expected = 440 * 2**((expectedNote - 69) / 12);
  const actual = measure(event);
  assert.ok(Math.abs(actual / expected - 1) < .005, `${JSON.stringify(event)} played ${actual} Hz, expected ${expected}`);
}
console.log('DOS OPL octave convention, signed offsets, fixed notes, bends, held voice identity, octave folding and drum pitch passed.');

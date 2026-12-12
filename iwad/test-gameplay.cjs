'use strict';

// node iwad/test-gameplay.cjs <built.fc32> <base.iwad>
// The cartridge supplies the pinned engine. Run the loader in this checkout
// under controlled presentation clocks, with the real FS32 display device.
const assert = require('node:assert/strict');
const { createHash, webcrypto } = require('node:crypto');
const { readFileSync } = require('node:fs');
const path = require('node:path');
const { createContext, runInContext } = require('node:vm');

const [cartPath, wadPath] = process.argv.slice(2);
if (!cartPath || !wadPath) {
  console.error('Usage: node iwad/test-gameplay.cjs <built.fc32> <base.iwad>');
  process.exit(2);
}
require('../../field-station-32/machine/devices.js');

const cart = readFileSync(cartPath);
assert.equal(cart.toString('ascii', 0, 4), 'FC32');
assert.equal(cart.readUInt32LE(4), 1);
const assets = new Map();
let offset = 24 + cart.readUInt32LE(8) + cart.readUInt32LE(12) + cart.readUInt32LE(16);
for (let i = 0; i < cart.readUInt32LE(20); i++) {
  const nameLength = cart.readUInt16LE(offset);
  const size = cart.readUInt32LE(offset + 2);
  offset += 6;
  const name = cart.toString('utf8', offset, offset + nameLength);
  offset += nameLength;
  assets.set(name, cart.subarray(offset, offset + size));
  offset += size;
}
assert.equal(offset + 4, cart.length, 'Cartridge file directory should end before the CRC');
const engineBytes = assets.get('engine');
assert.ok(engineBytes?.length, 'Build an IWAD cartridge before running the replay');
const wad = readFileSync(wadPath);
const source = name => readFileSync(path.join(__dirname, name), 'utf8');
const sha = data => createHash('sha256').update(data).digest('hex');
const step = 1000 / 35;
const replayTics = 310;
const end = (replayTics - 1) * step + 5;
const tap = key => [[key, true], [key, false]];

const actions = new Map([
  // Enter starts the first map. Allow the original melt to complete before moving.
  [62, [['q', true]]],
  [68, [['q', false], ['r', true]]],
  [75, [['r', false]]],
  [78, [['w', true]]],
  [81, [['ArrowUp', true]]],
  [83, [['w', false]]],
  [91, [['ArrowUp', false]]],
  [98, [['Control', true]]],
  [132, [['Control', false]]],
  [138, 'idbeholdr'],      // Exercise the normal radiation-suit PLAYPAL path.
  [152, 'idbeholdr'],
  [166, [['F8', true]]],
  [177, [['F8', true]]],
  [186, [['Home', true]]],
  [194, [['Home', false]]],
  [197, [['e', true]]],
  [199, [['e', false]]],
  [224, tap('F2')],
  [228, tap('Enter')],   // Select the first save slot.
  [232, 'fs32'],
  [236, tap('Enter')],
  [243, [['r', true]]],
  [259, [['r', false]]],
  [270, tap('F3')],
  [274, tap('Enter')],   // Load the first save slot.
]);

async function replay(intervals, isCommercial, withPad = false) {
  const display = {
    createImageData: (width, height) => ({ width, height, data: new Uint8ClampedArray(width * height * 4) }),
    putImageData() {},
    drawImage() {},
  };
  const documentListeners = new Map();
  const document = { addEventListener: (event, fn) => documentListeners.set(event, fn) };
  const makeCanvas = () => ({
    dataset: {}, ownerDocument: document, width: 320, height: 240,
    hasAttribute: () => true, getContext: () => display,
  });
  const canvas = makeCanvas(), status = { textContent: '' }, menu = { hidden: false };
  document.createElement = makeCanvas;
  document.getElementById = () => status;
  document.querySelector = tag => ({ main: menu, canvas, input: {} })[tag];
  document.querySelectorAll = () => Array.from({ length: 5 }, () => ({ focus() {} }));
  const devices = new FieldDevices(canvas);
  const listeners = new Map();
  const frames = new Map(), trace = [], keys = [], mouse = [];
  const battery = new Map();
  let callback, tick = 0, audioTics = 0;
  let ready;
  const readyPromise = new Promise(resolve => { ready = resolve; });
  const context = createContext({
    TextDecoder, TextEncoder, URL, File, crypto: webcrypto, atob, btoa, document,
    localStorage: {
      getItem: key => battery.get(key), setItem: (key, value) => battery.set(key, value),
      persisted: true,
    },
    fieldResource: name => name === 'user.iwad' ? wad : assets.get(name),
    matchMedia: () => ({ matches: false }),
    addEventListener: (event, fn) => listeners.set(event, fn),
    requestAnimationFrame(fn) { callback = fn; ready(); },
    focus() {},
    makeCartAudio: () => ({
      panelOpen: () => false, unlock() {}, setLevel() {}, refreshSpatial() {}, tick() { audioTics++; },
    }),
    fieldTransfer(table) {
      devices.write(0x130, 0);
      if (table) for (const color of table) devices.write(0x134, color);
      devices.write(0x12c, Number(Boolean(table)));
    },
    fieldLoupe(enabled, x = 160, y = 120) {
      devices.write(0x14c, (y & 255) << 16 | x & 511);
      devices.write(0x148, Number(enabled));
    },
    fieldIndexedFrame(indices, palette, output, doubleLines) {
      assert.equal(output, canvas);
      assert.deepEqual([output.width, output.height], [320, 240]);
      devices.write(0x138, Number(doubleLines));
      const screen = devices.indexedFrame(indices, palette);
      frames.set(tick, [sha(devices.image.data), devices.read(0x12c), devices.read(0x148)]);
      return screen;
    },
    WebAssembly: {
      async instantiate(bytes) {
        const { instance } = await WebAssembly.instantiate(bytes);
        const real = instance.exports;
        const wrapped = { ...real };
        for (const [binding, direction] of [['wasmdoom_keydown', 'down'], ['wasmdoom_keyup', 'up']]) {
          wrapped[binding] = code => {
            keys.push([tick, code, direction]);
            real[binding](code);
          };
        }
        wrapped.wasmdoom_send_mouse = (buttons, dx, dy) => {
          mouse.push([tick + 1, buttons, dx, dy]);
          real.wasmdoom_send_mouse(buttons, dx, dy);
        };
        wrapped.wasmdoom_tick = () => {
          tick++;
          let input = withPad ? null : actions.get(tick);
          if (!withPad && (tick === 2 || tick === 5 || tick === 8 || (tick === 11 && !isCommercial))) {
            input = tap('Enter');
          }
          if (typeof input === 'string') input = [...input].flatMap(tap);
          for (const [key, down] of input ?? []) listeners.get(down ? 'keydown' : 'keyup')({ key });
          // A pointer-locked mouse move and click both arrive before the next tic.
          if (!withPad && tick === 202) {
            document.pointerLockElement = canvas;
            documentListeners.get('pointerlockchange')();
            documentListeners.get('mousemove')({ movementX: 12 });
            canvas.onpointerdown({ button: 0 });
            documentListeners.get('mouseup')({ button: 0 });
          }
          real.wasmdoom_tick();
          // Sample the authoritative frame at the tic boundary. The normal display
          // independently interpolates from this state using the host clock.
          real.fs32_render?.(65536);
          const { buffer } = real.memory;
          const events = new DataView(buffer, real.wasmdoom_events_ptr(), real.wasmdoom_events_len());
          const tags = [];
          for (let i = 0; i < events.byteLength;) {
            assert.ok(i + 4 <= events.byteLength, 'Truncated event header');
            tags.push(events.getUint16(i, true));
            i += 4 + events.getUint16(i + 2, true);
            assert.ok(i <= events.byteLength, 'Truncated event payload');
          }
          const player = real.wasmdoom_snapshot_player()
            ? new DataView(buffer, real.wasmdoom_player_snapshot_ptr(), 164)
            : null;
          trace.push({
            tags,
            position: player && [128, 132, 136].map(byte => player.getInt32(byte, true)),
            angle: player?.getUint32(140, true),
            weapon: player?.getInt32(12, true),
            ammo: player?.getInt32(72, true),
            use: player?.getInt32(56, true),
            palette: sha(new Uint8Array(buffer, real.wasmdoom_get_palette(), 768)),
            indexed: sha(new Uint8Array(buffer, real.wasmdoom_get_framebuffer(), 64000)),
          });
        };
        return { instance: { exports: wrapped } };
      },
    },
  });
  context.window = context;
  runInContext(source('midi.js'), context);
  runInContext(source('loader.js'), context);
  let timer;
  try {
    await Promise.race([readyPromise, new Promise((_, reject) => {
      timer = setTimeout(() => reject(Error('Cartridge failed to start. ' + status.textContent)), 5000);
    })]);
  } finally { clearTimeout(timer); }
  if (withPad) {
    context.navigator = { getGamepads() {
      const tic = tick + 1;
      if (tic >= 112 && tic < 118) return [];
      const activate = [2, 5, 8, ...isCommercial ? [] : [11]].includes(tic);
      const buttons = Array.from({ length: 17 }, (_, button) => ({ pressed:
        button === 0 && activate || button === 4 && tic === 126 ||
        button === 5 && tic === 155 || button === 7 && tic >= 98 && tic < 118 ||
        button === 8 && (tic === 182 || tic === 195) ||
        button === 9 && (tic === 188 || tic === 192),
      }));
      return [{ id: 'Standard test gamepad', index: 0, mapping: 'standard', connected: true, buttons,
        axes: [0, tic >= 62 && tic <= 74 ? -.7 : 0, tic >= 78 && tic <= 80 ? .55 : tic >= 85 && tic <= 87 ? 1 : .1, 0] }];
    } };
  }
  for (let i = 0, now = 0;; i++) {
    const draw = callback;
    callback = null;
    assert.ok(draw, 'Cartridge stopped its display loop. ' + status.textContent);
    draw(now);
    assert.equal(menu.hidden, true, 'Cartridge returned to the launcher. ' + status.textContent);
    if (now === end) break;
    now = Math.min(end, now + intervals[i % intervals.length]);
  }
  assert.equal(audioTics, tick + 1, 'Audio should drain once on boot and once per game tic');
  return { trace, frames, keys, mouse, battery, level: canvas.dataset.level };
}

async function main() {
  const count = wad.readUInt32LE(4), directory = wad.readUInt32LE(8);
  assert.equal(wad.toString('ascii', 0, 4), 'IWAD');
  assert.ok(directory + 16 * count <= wad.length, 'Expected a complete IWAD directory');
  const isCommercial = Array.from({ length: count }, (_, i) => directory + i * 16 + 8)
    .some(i => wad.toString('ascii', i, i + 6) === 'MAP01\0');
  const steady = await replay([1000 / 120], isCommercial);
  const uneven = await replay([1000 / 60, 7, 31, 12, 42], isCommercial);
  assert.equal(steady.trace.length, replayTics, 'Wrong number of 35 Hz game tics');
  assert.deepEqual(uneven.trace, steady.trace, 'Engine state, events, pixels and palettes must match at each tic');
  assert.deepEqual(uneven.keys, steady.keys);
  assert.deepEqual(uneven.mouse, steady.mouse);
  assert.deepEqual(uneven.battery, steady.battery);

  const { trace, frames } = steady;
  const at = tick => trace[tick - 1];
  assert.equal(steady.level, '1/1', 'Expected to reach the mounted IWAD’s first map');
  assert.ok(at(19).position?.some(value => value !== 0), 'Expected a live in-map player');
  assert.ok((at(67).angle - at(61).angle | 0) > 0, 'Q should turn the player left');
  assert.ok((at(75).angle - at(67).angle | 0) < 0, 'R should turn the player right');
  assert.deepEqual(steady.keys.filter(([, key]) => key === 173), [[78, 173, 'down'], [91, 173, 'up']],
    'Releasing W must keep forward held until its ArrowUp alias is released');
  assert.notDeepEqual(at(91).position, at(77).position, 'Forward should move the player');
  assert.ok(at(132).ammo < at(97).ammo && trace.some(entry => entry.tags.includes(120)),
    'Keyboard fire should emit a weapon event and use ammunition');
  assert.notEqual(at(143).palette, at(137).palette, 'The radiation suit should replace the active palette');
  assert.notEqual(at(158).palette, at(143).palette, 'Removing the suit should restore the game colors');
  assert.ok(frames.size > uneven.frames.size, 'Uneven presentation should batch some tics');
  const scanoutAt = tic => {
    while (tic > 0 && !frames.has(tic)) tic--;
    return frames.get(tic);
  };
  assert.equal(scanoutAt(165)[1], 0, 'Brightness starts with the normal transfer');
  assert.equal(frames.get(166)[1], 1, 'F8 should enable the DAC transfer');
  assert.notEqual(scanoutAt(165)[0], frames.get(166)[0], 'Brightness should affect scanout');
  assert.equal(frames.get(186)[2], 1, 'Home should enable the loupe');
  assert.notEqual(scanoutAt(185)[0], frames.get(186)[0], 'Loupe should affect scanout');
  assert.equal(frames.get(194)[2], 0, 'Releasing Home should clear the loupe');
  assert.equal(at(197).use, 1, 'E must reach the engine as Use');
  assert.equal(at(199).use, 0, 'Releasing E must clear Use');
  assert.notEqual(at(203).angle, at(202).angle, 'Pointer-locked mouse movement should turn the player');
  assert.deepEqual(steady.mouse, [[203, 1, 24, 0], [204, 0, 0, 0]], 'A click between tics should send a single-tic pulse');
  assert.ok(at(218).ammo < at(202).ammo, 'The mouse pulse should fire the weapon');
  const saveAt = trace.findIndex(entry => entry.tags.includes(30)) + 1;
  const payload = steady.battery.get('slot-' + sha(wad).slice(0, 16) + '-0');
  assert.ok(saveAt > 0 && payload, 'F2 should persist the first slot under this IWAD’s namespace');
  assert.notEqual(at(269).angle, at(saveAt).angle, 'View must change before reloading the saved state');
  assert.equal(at(replayTics).angle, at(saveAt).angle, 'F3 should restore the saved view');
  assert.deepEqual(at(replayTics).position, at(saveAt).position, 'F3 should restore the saved position');
  const pad = await replay([1000 / 120], isCommercial, true);
  const padAt = tic => pad.trace[tic - 1];
  assert.equal(pad.level, '1/1', 'Controller A should start the first map from the Doom menu');
  assert.notDeepEqual(padAt(74).position, padAt(61).position, 'Analog stick should move the live player');
  const partialTurn = padAt(80).angle - padAt(77).angle | 0;
  const fullTurn = padAt(87).angle - padAt(84).angle | 0;
  assert.ok(fullTurn < partialTurn && partialTurn < 0, 'A wider stick tilt should turn right faster');
  assert.equal(padAt(97).angle, padAt(87).angle, 'Neutral stick drift should remain inside the dead zone');
  assert.ok(padAt(112).ammo < padAt(97).ammo, 'Controller RT should fire the pistol');
  assert.equal(padAt(125).ammo, padAt(112).ammo, 'Disconnect should release the trigger');
  assert.equal(padAt(154).weapon, 0, 'LB should cycle to the fist');
  assert.equal(padAt(181).weapon, 1, 'RB should cycle back to the pistol');
  assert.notEqual(padAt(185).indexed, padAt(196).indexed, 'Closing the automap should return to the 3D view');
  console.log('Controller menu, analog input, trigger disconnect, weapon cycling and automap passed');
  console.log(`IWAD SHA-256 ${sha(wad)}`);
  console.log(`${replayTics} matching tics · ${frames.size}/${uneven.frames.size} presents · 320×240 FS32 scanout`);
  console.log(`Replay SHA-256 ${sha(JSON.stringify(trace))}`);
}
main().catch(error => {
  console.error(error);
  process.exitCode = 1;
});

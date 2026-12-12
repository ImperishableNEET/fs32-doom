'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const { performance } = require('node:perf_hooks');
const [stockPath, fxPath, wadPath] = process.argv.slice(2);
assert.ok(wadPath, 'Usage: node test-blood.cjs <stock wasm> <effects wasm> <Freedoom Phase 2 IWAD>');
const wad = fs.readFileSync(wadPath);

async function boot(path, mode) {
  const {instance: {exports: engine}} = await WebAssembly.instantiate(fs.readFileSync(path));
  const ptr = engine.wasmdoom_wad_alloc(wad.length);
  const mem = () => new Uint8Array(engine.memory.buffer);
  mem().set(wad, ptr);
  mem().set(Buffer.from('-mode\0commercial\0-warp\x001\0\0'), engine.wasmdoom_argv_ptr());
  engine.fs32_blood?.(mode);
  engine.wasmdoom_init();
  return engine;
}

function bytes(engine, pointer, size) {
  return Buffer.from(new Uint8Array(engine.memory.buffer, pointer, size));
}

async function verify() {
  const [stock, off, on] = await Promise.all([boot(stockPath, 0), boot(fxPath, 0), boot(fxPath, 1)]);
  let diffFrames = 0;
  const timing = new Map([stock, off, on].map(engine => [engine, []]));
  for (let tic = 0; tic < 360; ++tic) {
    const sample = [];
    for (const engine of [stock, off, on]) {
      // Bring a real Freedoom trooper into the starting room through the SDK
      // so the same otherwise unmodified map reliably exercises native combat.
      if (tic === 45) {
        const count = engine.wasmdoom_snapshot_map_objects();
        const actors = new DataView(engine.memory.buffer, engine.wasmdoom_map_objects_ptr(), count * 32);
        for (let i = 0; i < count * 32; i += 32) {
          if (actors.getInt32(i + 16, true) !== 1) continue;
          actors.setInt32(i, -72 * 65536, true);
          actors.setInt32(i + 4, -192 * 65536, true);
          actors.setInt32(i + 8, 0, true);
          actors.setInt32(i + 12, 0x80000000, true);
          actors.setInt32(i + 28, 8, true);
          engine.wasmdoom_apply_map_objects();
          break;
        }
      }
      if (tic === 58) engine.wasmdoom_keydown(157);
      if (tic === 70) engine.wasmdoom_keydown(173);
      if (tic === 90) engine.wasmdoom_keyup(173);
      if (tic === 185) engine.wasmdoom_keydown(174);
      if (tic === 197) engine.wasmdoom_keyup(174);
      if (tic === 214) engine.wasmdoom_keydown(173);
      if (tic === 233) engine.wasmdoom_keyup(173);
      if (tic === 315) engine.wasmdoom_keyup(157);
      engine.wasmdoom_tick();
      const start = performance.now();
      engine.fs32_render(21954);
      if (tic % 7 < 5) engine.fs32_render(54613); // 12 frames across 7 game tics.
      if (tic >= 60 && tic < 220) timing.get(engine).push(performance.now() - start);
      const frame = bytes(engine, engine.wasmdoom_get_framebuffer(), 64000);
      const state = engine.wasmdoom_snapshot_player() ? bytes(engine, engine.wasmdoom_player_snapshot_ptr(), 164) : null;
      const count = engine.wasmdoom_snapshot_map_objects();
      const actors = bytes(engine, engine.wasmdoom_map_objects_ptr(), count * 32);
      const events = bytes(engine, engine.wasmdoom_events_ptr(), engine.wasmdoom_events_len());
      engine.wasmdoom_events_clear();
      sample.push({frame, state, actors, events});
    }
    const [a, b, c] = sample;
    for (const field of ['state', 'actors']) {
      assert.deepEqual(a[field], b[field], field + ' (stock/disabled), tic ' + tic);
      assert.deepEqual(a[field], c[field], field + ' (stock/enabled), tic ' + tic);
    }
    assert.deepEqual(b.events, c.events, 'Native event stream differs at tic ' + tic);
    assert.ok(a.frame.equals(b.frame), 'Stock and disabled frames differ at tic ' + tic);
    if (!a.frame.equals(c.frame)) {
      ++diffFrames;
      if (process.env.FS32_BLOOD_CAPTURE && diffFrames % 10 === 1) {
        const palette = bytes(on, on.wasmdoom_get_palette(), 768);
        const pixels = Buffer.alloc(64000 * 3);
        for (let i = 0; i < 64000; i++) palette.copy(pixels, i * 3, c.frame[i] * 3, c.frame[i] * 3 + 3);
        fs.writeFileSync(process.env.FS32_BLOOD_CAPTURE + '/' + tic + '.ppm',
          Buffer.concat([Buffer.from('P6\n320 200\n255\n'), pixels]));
      }
    }
  }
  const [spawned, landed, pixels, wallLanded, floorPixels, wallPixels, drips, dripDeposits, mistPuffs] = [0, 1, 2, 3, 4, 5, 6, 7, 8].map(i => on.fs32_blood_stats(i));
  console.log({spawned, landed, pixels, wallLanded, floorPixels, wallPixels, drips, dripDeposits, mistPuffs, diffFrames});
  for (const [label, engine] of Object.entries({stock, off, on})) {
    const durations = timing.get(engine).sort((a,b) => a-b);
    console.log(label + ' render p95 ms per tic: ' + durations[Math.floor(durations.length * .95)].toFixed(2));
  }
  assert.ok(spawned > 0 && landed > 0 && floorPixels > 0 && wallLanded > 0 && wallPixels > 0 && diffFrames > 0, 'Expected visible impact effects');
  assert.ok(mistPuffs > 0, 'Impacts should produce short-lived mist');
  assert.ok(drips > 0 && dripDeposits > 0 && dripDeposits <= drips, 'Wall runoff should reach the floor');
  on.fs32_blood(0);
  for (const i of [0, 1, 2, 3, 4, 5, 6, 7, 8]) assert.equal(on.fs32_blood_stats(i), 0);
  on.fs32_render(54613);
  off.fs32_render(54613);
  assert.deepEqual(bytes(on, on.wasmdoom_get_framebuffer(), 64000), bytes(off, off.wasmdoom_get_framebuffer(), 64000));
  console.log('Freedoom combat replay preserves native state, events and opt-out raster');
}

verify().catch(error => { console.error(error); process.exitCode = 1; });

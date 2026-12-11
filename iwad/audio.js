'use strict';

(() => {
 const MUSIC = {
  instruments: 20, register: 21, play: 22, pause: 23,
  resume: 24, stop: 25, unregister: 26, volume: 27
 };

 // Serialized into an AudioWorklet module to keep synthesis off the page thread.
 function installMusicProcessor() {
  class CartMusicProcessor extends AudioWorkletProcessor {
   constructor() {
    super();
    this.synth = null;
    this.port.onmessage = ({data: [tag, value, extra]}) => {
     if (tag === 'init') {
      this.synth = new WebAssembly.Instance(new WebAssembly.Module(value)).exports;
      this.synth.wasmdoom_music_init(sampleRate);
      return;
     }

     const synth = this.synth;
     if (tag === 20 || tag === 21) {
      const bytes = tag === 20 ? value : extra;
      const address = synth.wasmdoom_music_alloc(bytes.byteLength);
      if (!address) return;
      new Uint8Array(synth.memory.buffer, address, bytes.byteLength).set(bytes);
      if (tag === 20) synth.wasmdoom_music_set_genmidi(address, bytes.byteLength);
      else synth.wasmdoom_music_register(value, address, bytes.byteLength);
      return;
     }

     switch (tag) {
      case 22: synth.wasmdoom_music_play(value, extra); break;
      case 23: synth.wasmdoom_music_pause(value); break;
      case 24: synth.wasmdoom_music_resume(value); break;
      case 25: synth.wasmdoom_music_stop(value); break;
      case 26: synth.wasmdoom_music_unregister(value); break;
      case 27: synth.wasmdoom_music_set_volume(value); break;
     }
    };
   }

   process(_inputs, [[left, right]]) {
    if (!this.synth || !left || !right) return true;
    const address = this.synth.wasmdoom_music_render(left.length);
    if (!address) return true;
    const samples = new Float32Array(this.synth.memory.buffer, address, left.length * 2);
    for (let sample = 0; sample < left.length; sample++) {
     left[sample] = samples[sample * 2];
     right[sample] = samples[sample * 2 + 1];
    }
    return true;
   }
  }

  registerProcessor('field-cart-music', CartMusicProcessor);
 }

 window.makeCartAudio = function makeCartAudio(engine, _wadBytes, musicBytes) {
  const samples = new Map();
  const voices = new Map();
  const songs = new Map();
  let context, musicNode, instruments, activeSong, volume;
  let musicUnavailable = !musicBytes?.byteLength;

  function bytesAt(address, length) {
   const buffer = engine.memory.buffer;
   if (length <= 0 || address > buffer.byteLength - length) return null;
   return new Uint8Array(buffer, address, length);
  }

  function stopVoice(handle) {
   const voice = voices.get(handle);
   if (voice) voice.source.stop();
  }

  function setVoice(voice, volume, pan, pitch) {
   voice.gain.gain.value = Math.min(1, Math.max(0, volume / 127));
   voice.panner.pan.value = Math.min(1, Math.max(-1, (pan - 128) / 127));
   voice.source.playbackRate.value = Math.max(1, pitch) / 128;
  }

  function startVoice(handle, id, address, length, volume, pan, pitch) {
   if (!context || context.state !== 'running') return;
   let sample = samples.get(id);
   if (!sample) {
    const bytes = bytesAt(address, length);
    if (!bytes || bytes.length <= 8) return;
    const header = new DataView(bytes.buffer, bytes.byteOffset, 8);
    const rate = header.getUint16(2, true);
    const count = Math.min(header.getUint32(4, true), bytes.length - 8);
    if (header.getUint16(0, true) !== 3 || !count || rate < 3000) return;
    sample = context.createBuffer(1, count, rate);
    const pcm = sample.getChannelData(0);
    for (let i = 0; i < count; i++) pcm[i] = (bytes[i + 8] - 128) / 128;
    samples.set(id, sample);
   }

   stopVoice(handle);
   const source = context.createBufferSource();
   const panner = context.createStereoPanner();
   const gain = context.createGain();
   const voice = { source, panner, gain };
   source.buffer = sample;
   source.connect(panner).connect(gain).connect(context.destination);
   setVoice(voice, volume, pan, pitch);
   source.onended = () => {
    if (voices.get(handle) === voice) voices.delete(handle);
    source.disconnect();
    panner.disconnect();
    gain.disconnect();
   };
   voices.set(handle, voice);
   source.start();
  }

  async function startMusic() {
   if (!context.audioWorklet) {
    musicUnavailable = true;
    return;
   }

   const worklet = new Blob(['(', installMusicProcessor.toString(), ')();'], {type: 'text/javascript'});
   const url = URL.createObjectURL(worklet);
   try {
    await context.audioWorklet.addModule(url);
    const node = new AudioWorkletNode(context, 'field-cart-music', {
     numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2]
    });
    node.onprocessorerror = () => {
     node.disconnect();
     musicNode = null;
     musicUnavailable = true;
    };
    node.connect(context.destination);
    node.port.postMessage(['init', musicBytes]);
    if (instruments) node.port.postMessage([MUSIC.instruments, instruments]);
    if (volume !== undefined) node.port.postMessage([MUSIC.volume, volume]);
    for (const [handle, bytes] of songs) node.port.postMessage([MUSIC.register, handle, bytes]);
    if (activeSong) {
     node.port.postMessage([MUSIC.play, activeSong.handle, activeSong.loop]);
     if (activeSong.paused) node.port.postMessage([MUSIC.pause, activeSong.handle]);
    }
    musicNode = node;
   } catch (error) {
    musicUnavailable = true;
    console.warn('Cartridge music unavailable', error);
   } finally {
    URL.revokeObjectURL(url);
   }
  }

  function musicEvent(tag, length, read) {
   if (musicUnavailable || length < 4) return;
   const value = read(0);
   let extra;
   switch (tag) {
    case MUSIC.instruments:
     if (length < 8) return;
     instruments = bytesAt(value >>> 0, read(4))?.slice();
     if (!instruments) return;
     musicNode?.port.postMessage([tag, instruments]);
     return;
    case MUSIC.register:
     if (length < 12) return;
     extra = bytesAt(read(4) >>> 0, read(8))?.slice();
     if (!extra) return;
     songs.set(value, extra);
     break;
    case MUSIC.play:
     if (length < 8) return;
     extra = read(4);
     activeSong = {handle: value, loop: extra, paused: false};
     break;
    case MUSIC.pause:
    case MUSIC.resume:
     if (activeSong?.handle === value) activeSong.paused = tag === MUSIC.pause;
     break;
    case MUSIC.unregister:
     songs.delete(value);
     // The synth also stops the active song when it is unregistered.
     if (activeSong?.handle === value) activeSong = null;
     break;
    case MUSIC.stop:
     if (activeSong?.handle === value) activeSong = null;
     break;
    case MUSIC.volume:
     volume = value;
     break;
    default:
     return;
   }
   musicNode?.port.postMessage([tag, value, extra]);
  }

  function tick() {
   const size = engine.wasmdoom_events_len() >>> 0;
   if (!size) return;
   const start = engine.wasmdoom_events_ptr() >>> 0;
   const bytes = bytesAt(start, size);
   if (!bytes) return;
   const events = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
   for (let offset = 0; offset + 4 <= size;) {
    const tag = events.getUint16(offset, true);
    const length = events.getUint16(offset + 2, true);
    const record = offset + 4;
    offset = record + length;
    if (offset > size) break;
    const read = at => events.getInt32(record + at, true);
    if (tag === 10 && length >= 28) {
     startVoice(read(0), read(4), read(8) >>> 0, read(12), read(16), read(20), read(24));
    } else if (tag === 11 && length >= 4) {
     stopVoice(read(0));
    } else if (tag === 12 && length >= 16) {
     const voice = voices.get(read(0));
     if (voice) setVoice(voice, read(4), read(8), read(12));
    } else if (tag >= 20 && tag <= 27) {
     musicEvent(tag, length, read);
    }
   }
  }

  function unlock() {
   if (!window.AudioContext) return;
   if (!context) {
    context = new AudioContext();
    if (!musicUnavailable) void startMusic();
   }
   if (context.state !== 'running') void context.resume().catch(() => {});
  }

  return {unlock, tick};
 };
})();

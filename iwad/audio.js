'use strict';

(() => {
 const MUSIC = {
  instruments: 20, register: 21, play: 22, pause: 23,
  resume: 24, stop: 25, unregister: 26, volume: 27
 };

 // Serialized into an AudioWorklet module to keep synthesis off the page thread.
 function installMusicProcessor(sampled=false) {
  class CartMusicProcessor extends AudioWorkletProcessor {
   constructor() {
    super();
    this.synth = null;
    this.notes = sampled ? new FieldSampledMus(sampleRate,globalThis.FieldRecordedBank.select) : null;
    this.bankPrograms = sampled ? globalThis.FieldRecordedBank.programs : [];
    this.tracks = new Map();
    this.playing = null;
    this.port.onmessage = ({data: [tag, value, extra]}) => {
     if (tag === 'init') {
      this.synth = new WebAssembly.Instance(new WebAssembly.Module(value)).exports;
      this.synth.wasmdoom_music_init(sampleRate);
      return;
     }
    if(tag==='stereoReply'){
     this.notes?.setStereoReply(Boolean(value));
     return;
    }

     const synth = this.synth;
     if (tag === 20 || tag === 21) {
      const bytes = tag === 20
       ? (sampled ? fieldQuietOplInstruments(value,this.bankPrograms) : value)
       : extra;
      const address = synth.wasmdoom_music_alloc(bytes.byteLength);
      if (!address) return;
      new Uint8Array(synth.memory.buffer, address, bytes.byteLength).set(bytes);
      if (tag === 20) synth.wasmdoom_music_set_genmidi(address, bytes.byteLength);
      else {
       synth.wasmdoom_music_register(value, address, bytes.byteLength);
       if(this.notes)this.tracks.set(value,fieldMusEvents(bytes));
      }
      return;
     }

     switch (tag) {
      case 22:
       synth.wasmdoom_music_play(value, extra);
       this.playing=value;
       this.notes?.play(this.tracks.get(value),extra);
       break;
      case 23:
       synth.wasmdoom_music_pause(value);
       if(this.notes&&this.playing===value)this.notes.paused=true;
       break;
      case 24:
       synth.wasmdoom_music_resume(value);
       if(this.notes&&this.playing===value)this.notes.paused=false;
       break;
      case 25:
       synth.wasmdoom_music_stop(value);
       if(this.playing===value)this.notes?.stop();
       break;
      case 26:
       synth.wasmdoom_music_unregister(value);
       this.tracks.delete(value);
       if(this.playing===value)this.notes?.stop();
       break;
      case 27:
       synth.wasmdoom_music_set_volume(value);
       if(this.notes)this.notes.volume=Math.min(15,Math.max(0,value))/16;
       break;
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
    this.notes?.render(left,right);
    return true;
   }
  }

  registerProcessor('field-cart-music', CartMusicProcessor);
 }

 function musicProcessorSource({pcm='',bankData='',bankCode='',extraData=''}={}){
  const sampled=Boolean(pcm&&bankData&&bankCode);
  const core=sampled
   ? [pcm,bankData,extraData,bankCode,fieldMusEvents.toString(),fieldQuietOplInstruments.toString(),FieldSampledMus.toString()]
   : [];
  return [...core,'(',installMusicProcessor.toString(),')('+sampled+');'].join('\n');
 }

 // Sound ids in the pinned wasmdoom 0.0.2 engine's src/sounds.h. Distinct ids
 // can share PCM (e.g. chaingun and pistol), so routing uses the event id.
 function roomSendForSound(id){
  switch(id){
   case 32: case 33: case 81: case 93: case 108: // pickups, blocked-use, radio
    return 0;
   case 3: case 5: case 6: case 7: case 10: case 11: // reloads and saw handling
    return .25;
   case 1: case 2: case 4: case 8: case 9: case 12: case 13: case 14: case 83: case 86:
    return .5; // near weapon attacks (shared by monsters where applicable)
   default:
    return 1; // doors, monsters, explosions, and other positional world sounds
  }
 }

 function makeEffectsRoutes(context,effects,room){
  if(!room||room===effects)return ()=>effects;
  function split(send){
   const input=context.createGain();
   const direct=context.createGain(),reflection=context.createGain();
   // The FS32 room bus includes unity dry. The two paths always add to unity
   // before the shared effects trim, whether the reflection worklet is ready or not.
   direct.gain.value=1-send;
   reflection.gain.value=send;
   input.connect(direct).connect(effects);
   input.connect(reflection).connect(room);
   return input;
  }
  const buses=new Map([[0,effects],[.25,split(.25)],[.5,split(.5)],[1,room]]);
  return id=>buses.get(roomSendForSound(id));
 }

 if(typeof module!=='undefined')module.exports={musicProcessorSource,makeEffectsRoutes};
 if(typeof window==='undefined')return;

 window.makeCartAudio = function makeCartAudio(engine, _wadBytes, musicBytes, bank,episodeScore,routeSound) {
  const samples = new Map();
  const voices = new Map();
  const songs = new Map();
  let context, musicBus, effectsBus, effectBusFor, musicNode, instruments, activeSong, volume, panel;
  let stereoReply=false;
  let musicUnavailable = !musicBytes?.byteLength;
  let levelScore;

  function bytesAt(address, length) {
   const buffer = engine.memory.buffer;
   if (length <= 0 || address > buffer.byteLength - length) return null;
   return new Uint8Array(buffer, address, length);
  }

  function stopVoice(handle) {
   const voice = voices.get(handle);
   if (voice) voice.source.stop();
  }

  function setVoice(voice, volume, pan, pitch, immediate=false) {
   voice.gain.gain.value = Math.min(1, Math.max(0, volume / 127));
   voice.nativePan=Math.min(1, Math.max(-1, (pan - 128) / 127));
   voice.source.playbackRate.value = Math.max(1, pitch) / 128;
   if(!voice.spatial){voice.panner.pan.value=voice.nativePan;return;}
   if(immediate)placeVoice(voice,true);
  }

  function placeVoice(voice,immediate=false){
   const {nativePan}=voice;
   const route=routeSound(voice.handle,nativePan);
   voice.spatial.set(route?{...route,pan:route.route==='direct'?nativePan:route.pan}:{pan:nativePan},immediate);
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
   const gain = context.createGain();
   const voice = { source, gain, handle };
   source.buffer = sample;
   source.connect(gain);
   if(window.fieldSpatialVoice&&routeSound&&roomSendForSound(id)>0){
    voice.spatial=window.fieldSpatialVoice(context,gain,effectBusFor(id),effectsBus);
   }else{
    voice.panner=context.createStereoPanner();
    gain.connect(voice.panner).connect(effectBusFor(id));
   }
   setVoice(voice, volume, pan, pitch,true);
   source.onended = () => {
    if (voices.get(handle) === voice) voices.delete(handle);
    source.disconnect();
    if(voice.spatial)voice.spatial.finish();
    else{gain.disconnect();voice.panner.disconnect();}
   };
   voices.set(handle, voice);
   source.start();
  }

  async function startMusic() {
   if (!context.audioWorklet) {
    musicUnavailable = true;
    return;
   }

   const source=bank!=='iwad'&&window.fieldPcmSource&&window.fieldResource
    ? {
     pcm:window.fieldPcmSource,
     bankData:new TextDecoder().decode(window.fieldResource('recorded-bank-data.js')),
     bankCode:new TextDecoder().decode(window.fieldResource('recorded-bank.js')),
     extraData:bank==='thrash'
      ? ['thrash-bank-data.js','demon-bank-data.js'].map(name=>new TextDecoder().decode(window.fieldResource(name))).join('\n')
      : '',
    }
    : undefined;
   const worklet = new Blob([musicProcessorSource(source)], {type: 'text/javascript'});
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
    node.connect(musicBus);
    node.port.postMessage(['init', musicBytes]);
    node.port.postMessage(['stereoReply', stereoReply]);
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
     const source = bytesAt(value >>> 0, read(4));
     if (!source) return;
     instruments = source.slice();
     musicNode?.port.postMessage([tag, instruments]);
     return;
    case MUSIC.register:
     if (length < 12) return;
     extra = bytesAt(read(4) >>> 0, read(8))?.slice();
     if (!extra) return;
     if(levelScore)extra=levelScore;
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
    const mixer=window.fieldAudioMixer?.(context,context.destination,'arcade');
    const legacy=mixer?null:window.fieldMixBus?.(context,context.destination,'arcade')??context.destination;
    musicBus=mixer?.music??legacy;
    const legacyRoom=window.fieldRoomProfile?[]:[369,593,46,34];
    effectsBus=mixer?.effects??legacy;
    const room=window.fieldRoomBus?.(context,effectsBus,...legacyRoom);
    effectBusFor=makeEffectsRoutes(context,effectsBus,room);
    if(mixer&&window.fieldAudioPanel)panel=new window.fieldAudioPanel(document,mixer,{
     key:'fs32-doom-mixer',profile:'arcade',profileLabel:'Arcade',
     stereoReply:mixer.setStereoReply?enabled=>{
      const changed=stereoReply!==enabled;
      stereoReply=enabled;
      mixer.setStereoReply(enabled ? (bank==='iwad' ? .15 : .105) : 0, enabled ? .13 : 0);
      if(changed)musicNode?.port.postMessage(['stereoReply',enabled]);
     }:undefined
    });
    if (!musicUnavailable) void startMusic();
   }
   if (context.state !== 'running') void context.resume().catch(() => {});
  }

  return {
   unlock,tick,
   refreshSpatial(){
    if(context?.state!=='running')return;
    for(const voice of voices.values())if(voice.spatial)placeVoice(voice);
   },
   setLevel(episode,map){levelScore=episode===4?episodeScore?.['D_E4M'+map]:null},
   togglePanel(){panel?.toggle()},panelOpen(){return panel?.open===true}
  };
 };
})();

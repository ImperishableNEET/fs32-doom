'use strict';
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const vm=require('node:vm');
const pcmSource=fs.existsSync(path.join(__dirname,'../pcm.js'))?'../pcm.js':'../../field-station-32/machine/pcm.js';
const {fieldDecodePcm,FieldPcmVoices}=require(pcmSource);
const {FieldSampledMus}=require('./sampled-mus.js');

function loadBank(thrash){
 const context=vm.createContext({fieldDecodePcm});
 const scripts=['recorded-bank-data.js',...(thrash?['thrash-bank-data.js','demon-bank-data.js']:[]),'recorded-bank.js'];
 for(const script of scripts)vm.runInContext(fs.readFileSync(path.join(__dirname,script),'utf8'),context);
 return context.FieldRecordedBank;
}
const sampled=loadBank(false),thrash=loadBank(true);
assert.deepEqual(Array.from(sampled.programs),[29,30,34]);
assert.equal(sampled.select(34,40,false,0),sampled.select(34,40,false,1));
assert.equal(thrash.select(34,28).rootNote,28);
assert.equal(thrash.select(34,33).rootNote,33);
assert.equal(thrash.select(34,40).rootNote,40);
assert.equal(thrash.select(30,82).rootNote,82);
assert.equal(thrash.select(34,40).release,.018);
assert.equal(sampled.select(34,40).release,undefined);
for(const note of [35,43,48,59])assert.equal(thrash.select(128+note-35,note).rootNote,note);
for(const program of [18,32,37,43,46,47,107,117,118,145]){
 assert.ok(thrash.programs.includes(program));
 assert.equal(sampled.programs.includes(program),false);
}
for(const [program,note,short,takes] of [[30,40,false,3],[29,40,true,3],[29,64,true,2],[34,28,false,4],[34,40,false,3],[129,36,false,4],[133,40,false,4],[135,42,false,2]]){
 const hits=Array.from({length:takes+1},(_,i)=>thrash.select(program,note,short,i));
 assert.equal(new Set(hits).size,takes);
 assert.equal(hits[0],hits[takes]);
 assert.ok(hits.every(sample=>sample.rootNote===note&&sample.pcm.length>0));
 assert.notDeepEqual(hits[0].pcm,hits[1].pcm);
}
assert.notEqual(thrash.select(29,40,true),thrash.select(29,40,false));
assert.equal(thrash.select(31,40),null);

// A short E1 note must have an audible onset on every round-robin take.
// Measure five-millisecond RMS windows over the beginning of the encoded sample.
for(const note of [28,40])for(let hit=0;hit<(note===28?4:3);hit++){
 const {pcm,sampleRate}=thrash.select(34,note,false,hit);
 const window=Math.round(sampleRate*.005),end=Math.round(sampleRate*.080)-window;
 const power=Array.from({length:end+1},(_,start)=>{
  let total=0;
  for(let i=start;i<start+window;i++)total+=pcm[i]**2;
  return total;
 });
 const threshold=Math.max(...power)*.25;
 const onset=power.findIndex(value=>value>=threshold);
 assert.ok(onset>=0&&onset/sampleRate<.005,`Late picked bass attack at note ${note}, take ${hit+1}`);
}

globalThis.FieldPcmVoices=FieldPcmVoices;
const player=new FieldSampledMus(44100,thrash.select);
const program=channel=>({type:4,channel,a:0,b:30});
const attack=channel=>({type:1,channel,a:40,b:100});
function run(){
 player.play([],false);
 player.event(program(0));player.event(program(1));
 player.event(attack(0));player.event(attack(0));player.event(attack(1));
 return player.pcm.voices.map(voice=>voice.sample);
}
const voices=run();
assert.equal(voices[0],voices[2]);
assert.notEqual(voices[0],voices[1]);
assert.deepEqual(run(),voices);
player.play([],false);
player.setStereoReply(true);
player.event(program(0));
player.event({...attack(0),short:false});
assert.equal(player.pcm.voices[0].sequence.table.length,4);
assert.equal(player.pcm.voices[0].sequence.table[0].panOffset,0);
assert(player.pcm.voices[0].sequence.table.every(step=>step.ratio===1));
player.event(program(1));
player.event({...attack(1),short:true});
assert.equal(player.pcm.voices[1].sequence,undefined);
player.event({type:4,channel:2,a:0,b:34});
player.event({...attack(2),short:false});
assert.equal(player.pcm.voices[2].sequence,undefined);
player.setStereoReply(false);
assert.equal(player.pcm.voices[0].sequence,null);
console.log('Thrash PCM selection, pitched and percussion takes, song restart and legacy bank passed');

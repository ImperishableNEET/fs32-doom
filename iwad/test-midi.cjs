'use strict';
const assert=require('node:assert/strict');
const {fieldMidiToMus,fieldPrepareScores}=require('./midi.js');
const {fieldMusEvents}=require('./sampled-mus.js');
const track=events=>Buffer.concat([Buffer.from([77,84,114,107,0,0,0,events.length]),Buffer.from(events)]);
const midi=Buffer.concat([
 Buffer.from([77,84,104,100,0,0,0,6,0,1,0,2,0,96]),
 track([0,255,81,3,7,161,32,96,255,81,3,15,66,64,96,255,47,0]),
 track([0,192,29,0,144,40,100,0,153,36,120,96,144,40,0,0,53,80,96,53,0,0,255,47,0])
]);
const little=fieldMidiToMus(midi);
const decoded=fieldMusEvents(little);
assert.deepEqual(decoded.map(({type,channel,a,b,delay})=>[type,channel,a,b,delay]),[
 [4,0,0,29,0],[1,0,168,100,0],[1,15,164,120,70],
 [0,0,40,-1,0],[1,0,181,80,140],[0,0,53,-1,1]
]);
assert.equal(fieldMidiToMus(midi.subarray(0,-1)),null);
assert.equal(fieldMidiToMus(little),little);

const directory=Buffer.alloc(16);
directory.writeUInt32LE(12);
directory.writeUInt32LE(midi.length,4);
directory.write('D_E1M1',8);
const head=Buffer.from([73,87,65,68,1,0,0,0,0,0,0,0]);
head.writeUInt32LE(head.length+midi.length,8);
const wad=Buffer.concat([head,midi,directory]),converted=Buffer.from(fieldPrepareScores(wad));
const row=converted.readUInt32LE(8),start=converted.readUInt32LE(row),length=converted.readUInt32LE(row+4);
assert.deepEqual(converted.subarray(start,start+length),Buffer.from(little));
assert.equal(wad.toString('ascii',12,16),'MThd');
console.log('MIDI tempo changes, running status, drums, zero-velocity release and in-memory IWAD conversion passed');

'use strict';

// FS32 cartridge instrument ROM. Each patch uses a single two-operator FM voice.
// Operator bytes are mode/multiplier, attack-decay, sustain-release, waveform,
// key scaling and level. A larger modulator level byte attenuates its harmonics.
const fieldInstrumentBank=new Map([
 // Overdriven guitar: a 2:1 pick edge falls into a sustained, open fundamental.
 [29,{mod:[0x22,0xf8,0x68,0,0x40,15],feedback:0x08,carrier:[0x21,0xf4,0x29,0,0,0]}],
 // Distortion guitar: a denser feedback rasp sustains under the lead.
 [30,{mod:[0x21,0xf4,0x38,1,0x40,10],feedback:0x0c,carrier:[0x21,0xf3,0x29,0,0,0]}],
 // Pick bass: half-rate carrier with a fast, higher partial at the front.
 [34,{mod:[0x22,0xfb,0xa8,0,0,13],feedback:0x04,carrier:[0x20,0xf5,0x28,0,0,0]}]
]);

function fieldMusicInstruments(input,bank){
 if(bank!=='fs32'||input.length<8+175*36||
    ![35,79,80,76,95,73,73,35].every((v,i)=>input[i]===v))return input;
 const result=new Uint8Array(input);
 for(const [program,patch] of fieldInstrumentBank){
  const offset=8+program*36;
  result.fill(0,offset,offset+36);
  result[offset+2]=128;
  result.set(patch.mod,offset+4);
  result[offset+10]=patch.feedback;
  result.set(patch.carrier,offset+11);
 }
 return result;
}
if(typeof module!=='undefined'&&module.exports)module.exports={fieldMusicInstruments};

'use strict';
const assert=require('node:assert/strict');
const {fieldMusicInstruments}=require('./instrument-bank.js');
const bank=Uint8Array.from({length:6308+5600},(_,i)=>i%251);
bank.set(Buffer.from('#OPL_II#'));
const copy=bank.slice(),styled=fieldMusicInstruments(bank,'fs32');
const altered=new Set();
for(let i=0;i<bank.length;i++)if(styled[i]!==bank[i])altered.add(Math.floor((i-8)/36));
assert.deepEqual([...altered],[29,30,34]);
assert.deepEqual(bank,copy);
assert.equal(fieldMusicInstruments(bank,'iwad'),bank);
assert.equal(fieldMusicInstruments(bank.subarray(0,4),'fs32').length,4);
for(const id of altered){
 const p=8+36*id;
 assert.deepEqual(Array.from(styled.slice(p,p+4)),[0,0,128,0]);
 assert.equal(styled[p+18],0);assert.equal(styled[p+19],0);
}
console.log('Three original FS32 patches validated; other voices, percussion, names, input and original-bank option preserved');

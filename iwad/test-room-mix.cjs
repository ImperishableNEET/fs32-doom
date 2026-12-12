const assert = require('node:assert/strict');
const {makeEffectsRoutes} = require('./audio.js');

function gain(){
 return {gain:{value:1}, outputs:[], connect(output){this.outputs.push(output);return output}};
}

function sumAt(input,target,amplitude=1){
 if(input===target)return amplitude;
 return input.outputs.reduce((sum,output)=>sum+sumAt(output,target,amplitude*input.gain.value),0);
}

const effects=gain(),room=gain();
room.connect(effects); // FS32 room hardware keeps a unity dry path.
const effectBusFor=makeEffectsRoutes({createGain:gain},effects,room);
for(const [id,send] of [[32,0],[108,0],[3,.25],[7,.25],[1,.5],[86,.5],[15,1],[20,1],[36,1],[999,1]]){
 const input=effectBusFor(id);
 assert.equal(sumAt(input,effects),1,`Sound ${id} dry output`);
 assert.equal(sumAt(input,room),send,`Sound ${id} room send`);
}
assert.strictEqual(effectBusFor(3),effectBusFor(7));
assert.strictEqual(effectBusFor(1),effectBusFor(86));
assert.strictEqual(makeEffectsRoutes({},effects)(1),effects);
assert.strictEqual(makeEffectsRoutes({},effects,effects)(1),effects);
console.log('FS32 Doom effects sends preserve dry output and share fixed routes');

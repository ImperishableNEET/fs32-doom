'use strict';

function fieldMusEvents(bytes){
 if(bytes.length<16||bytes[0]!==77||bytes[1]!==85||bytes[2]!==83||bytes[3]!==26)return null;
 let pos=bytes[6]|bytes[7]<<8;
 const end=pos+(bytes[4]|bytes[5]<<8);
 if(pos<16||end>bytes.length)return null;
 const events=[];
 let time=0;
 const held=new Map();
 while(pos<end){
  const status=bytes[pos++],type=status>>4&7,channel=status&15;
  if(type===6)return time>0?events:null;
  if(type>4||pos>=end)return null;
  const a=bytes[pos++];
  let b=-1,delay=0;
  if(type===4||(type===1&&a&128)){
   if(pos>=end)return null;
   b=bytes[pos++]&127;
  }
  if(status&128){
   let value;
   do{
    if(pos>=end||delay>0xffffff)return null;
    value=bytes[pos++];
    delay=delay*128+(value&127);
   }while(value&128);
  }
  const event={type,channel,a,b,delay};
  if(type===0||type===1){
   const key=channel*128+(a&127);
   const prior=held.get(key);
   if(prior)prior.event.short=time-prior.time<=22;
   if(type===1)held.set(key,{event,time});
   else held.delete(key);
  }
  events.push(event);
  time+=delay;
 }
 return null;
}

function fieldQuietOplInstruments(bytes,programs){
 if(bytes.length<6308||![35,79,80,76,95,73,73,35].every((n,i)=>bytes[i]===n))return bytes;
 const bank=bytes.slice();
 for(const program of programs){
   if(!Number.isInteger(program)||program<0||program>=175)continue;
  const record=8+program*36;
  for(const voice of [record+4,record+20]){
   // Keep the original flags and allocation. Both operators have no attack,
   // maximum attenuation and fast release for the sampled programs.
   for(const op of [voice,voice+7]){
    bank[op+1]=0;
    bank[op+2]=255;
    bank[op+5]=63;
   }
  }
 }
 return bank;
}

class FieldSampledMus {
 constructor(rate,select){
  this.rate=rate;
  this.select=select;
  this.pcm=new FieldPcmVoices(rate);
  this.volume=1;
  this.stereoReply=false;
  this.stop();
 }

 play(events,loop){
  this.stop();
  if(!events)return;
  this.channels=Array.from({length:16},()=>({
   program:0,velocity:100,volume:127,bend:128,pan:64,notes:new Map()
  }));
  this.events=events;
  this.drumHits=new Uint16Array(128);
  this.toneHits=new Uint16Array(16*128);
  this.openHat=null;
  this.loop=loop;
  this.cursor=this.delay=this.fraction=0;
 }

 stop(){
  this.pcm.clear();
  this.events=null;
  this.paused=false;
 }

 bend(channel,baseRate){return baseRate*2**((channel.bend-128)/768)}
 pan(channel){return (channel.pan-64)/64}

 release(channel,note,immediate=false){
  const held=channel.notes.get(note);
  if(!held)return;
  this.pcm.stop(held.voice,immediate?0:held.voice.sample.release??.035);
  channel.notes.delete(note);
 }

 event({type,channel:address,a,b,short}){
  const channel=this.channels[address];
  if(address===15&&(type===0||type===1)){
   if(type===0)return;
   if(b>=0)channel.velocity=b;
   const note=a&127;
   if(note<35||note>81||!channel.velocity)return;
   const sample=this.select(128+note-35,note,false,this.drumHits[note]++);
   if(!sample)return;
   if((note===42||note===44||note===46)&&this.openHat)this.pcm.stop(this.openHat,.028);
   const voice=this.pcm.start(sample,{gain:sample.gain*(channel.velocity/127)**1.45*channel.volume/127});
   if(note===46)this.openHat=voice;
   return;
  }
  if(type===0){this.release(channel,a&127);return;}
  if(type===1){
   if(b>=0)channel.velocity=b;
   const note=a&127;
   this.release(channel,note);
   const sample=this.select(channel.program,note,short,this.toneHits[address*128+note]++);
   if(!sample||!channel.velocity)return;
   const rate=2**((note-sample.rootNote)/12);
   const gain=sample.gain*(channel.velocity/127)**1.45;
   const voice=this.pcm.start(sample,{
    rate:this.bend(channel,rate),gain:gain*channel.volume/127,pan:this.pan(channel)
   });
   // Let the first step carry the original attack. Bass, drums and short
   // rhythm notes keep their original pan throughout.
   if(voice&&this.stereoReply&&short===false&&[18,29,30,43,46,107].includes(channel.program)){
    this.pcm.setSequence(voice,[[0,64,0],[0,64,-12],[0,64,0],[0,64,12]],
     Math.round(this.rate*.09),Math.round(this.rate*.004));
   }
   if(voice)channel.notes.set(note,{voice,rate,gain});
   return;
  }
  if(type===4&&a===0){channel.program=b;return;}
  if(type===3&&(a===10||a===11)){
   for(const note of channel.notes.keys())this.release(channel,note,a===10);
   return;
  }
  if(type===2)channel.bend=a;
  if(type===4&&a===3)channel.volume=b;
  if(type===4&&a===4)channel.pan=b;
  if(type===3&&a===14)Object.assign(channel,{volume:127,bend:128,pan:64});
  for(const {voice,gain,rate} of channel.notes.values()){
   voice.rate=this.bend(channel,rate);
   voice.pan=this.pan(channel);
   voice.gain=gain*channel.volume/127;
  }
 }

 setStereoReply(enabled){
  this.stereoReply=enabled;
  if(!enabled)for(const voice of this.pcm.voices)this.pcm.setSequence(voice,null);
 }

 render(left,right){
  if(this.paused||!this.events)return;
  // Use the OPL module's exact tick accumulation and dispatch order.
  this.fraction+=left.length*140/this.rate;
  let ticks=Math.floor(this.fraction);
  this.fraction-=ticks;
  while(ticks>0){
   const consumed=Math.min(ticks,this.delay);
   ticks-=consumed;
   this.delay-=consumed;
   if(this.delay>0)break;
   if(this.cursor===this.events.length){
    if(!this.loop){this.stop();return;}
    this.cursor=0;
    continue;
   }
   const event=this.events[this.cursor++];
   this.event(event);
   this.delay=event.delay;
  }
  this.pcm.render(left,right,this.volume);
 }
}

if(typeof module!=='undefined')module.exports={fieldMusEvents,fieldQuietOplInstruments,FieldSampledMus};

'use strict';
(()=>{
 const menu=document.querySelector('main'),canvas=document.querySelector('canvas'),ctx=canvas.getContext('2d');
 const file=document.querySelector('input'),status=document.getElementById('status'),notice=document.getElementById('notice');
 const buttons=[...document.querySelectorAll('button')];
 const map={ArrowUp:173,ArrowDown:175,ArrowLeft:172,ArrowRight:174,q:172,r:174,w:173,s:175,a:44,d:46,
  Shift:182,Control:157,'mouse-fire':157,f:157,' ':32,e:32,Enter:13,Escape:27,Backspace:127,Tab:9,F2:188,F3:189};
 let engine,audio,busy=false,live=false,index=0,namespace,stamp,accum=0;
 let mouseTurn=0,mouseButtons=0,mouseSent=0,mouseTap=0,mouseCaptureFailed=false;
 const held=new Map(),decoder=new TextDecoder();
 function fail(err){
  live=false;busy=false;menu.hidden=false;canvas.hidden=true;
  status.textContent=String(err.message||err).slice(0,180);
  for(const b of buttons)b.disabled=false;
 }
 function saveWarning(){
  notice.hidden=false;notice.textContent='Battery unavailable or full. Save is temporary.';
  setTimeout(()=>notice.hidden=true,4500);
 }
 function drain(){
  const e=engine,view=new DataView(e.memory.buffer,e.wasmdoom_events_ptr(),e.wasmdoom_events_len());
  for(let i=0;i+4<=view.byteLength;){
   const tag=view.getUint16(i,true),length=view.getUint16(i+2,true);i+=4;
   if(i+length>view.byteLength)throw Error('Incomplete engine event');
   if(tag===101)canvas.dataset.level=view.getUint32(i,true)+'/'+view.getUint32(i+4,true);
   if(tag===3)throw Error(decoder.decode(new Uint8Array(view.buffer,view.byteOffset+i,length)));
   if(tag===30&&length>=12){
    const slot=view.getUint32(i,true),p=view.getUint32(i+4,true),n=view.getUint32(i+8,true);
    const save=new Uint8Array(view.buffer,p,n);
    let data='';
    for(let j=0;j<n;j+=8192)data+=String.fromCharCode(...save.subarray(j,j+8192));
    try{localStorage.setItem(namespace+slot,btoa(data));if(!localStorage.persisted)saveWarning()}catch{saveWarning()}
   }
   i+=length;
  }
  audio.tick();e.wasmdoom_events_clear();
 }
 function frame(now){
  if(!live)return;
  try{
   accum+=Math.min(100,now-(stamp??now));stamp=now;
   let draw=false;
   while(accum>=1000/35){
    const buttons=mouseButtons||mouseTap;
    if(mouseTurn||buttons!==mouseSent){
     engine.wasmdoom_send_mouse(buttons,Math.trunc(mouseTurn),0);
     mouseTurn=0;mouseSent=buttons;
    }
    mouseTap=0;
    engine.wasmdoom_tick();drain();accum-=1000/35;draw=true;
   }
   if(draw){
    const buffer=engine.memory.buffer;
    const indices=new Uint8Array(buffer,engine.wasmdoom_get_framebuffer(),64000);
    const palette=new Uint8Array(buffer,engine.wasmdoom_get_palette(),768);
    ctx.drawImage(fieldIndexedFrame(indices,palette),0,0);
   }
   requestAnimationFrame(frame);
  }catch(e){fail(e)}
 }
 async function launch(source){
  if(busy)return;
  busy=true;buttons.forEach(b=>b.disabled=true);
  try{
   status.textContent='Reading discÃ¢â‚¬Â¦';
   let wad;
   if(typeof source==='number'){
    const base=window.fieldDiscBase?new URL(window.fieldDiscBase,parent.location.href):'https://themagicalkarp.github.io/wasmdoom/wads/';
    const res=await fetch(new URL('freedoom'+source+'.wad',base));
    if(!res.ok)throw Error('Disc unavailable. Mount an extracted Freedoom IWAD instead.');
    wad=new Uint8Array(await res.arrayBuffer());
   }else if(source instanceof File){
    if(source.size>67108864)throw Error('Base IWAD exceeds 64 MiB.');
    wad=new Uint8Array(await source.arrayBuffer());
   }else wad=source;
   if(wad.length<12||decoder.decode(wad.subarray(0,4))!=='IWAD')throw Error('Choose an extracted base IWAD. Patch WADs and ZIP files cannot boot alone.');
   const dir=new DataView(wad.buffer,wad.byteOffset,wad.length),count=dir.getUint32(4,true),base=dir.getUint32(8,true);
   if(!count||base+16*count>wad.length)throw Error('Invalid disc directory.');
   const names=new Set();
   for(let i=base;i<base+16*count;i+=16){
    const size=dir.getUint32(i+4,true);
    if(size&&dir.getUint32(i,true)+size>wad.length)throw Error('Truncated IWAD.');
    names.add(decoder.decode(wad.subarray(i+8,i+16)).split('\0')[0]);
   }
   if(!names.has('PLAYPAL')||!names.has('TITLEPIC')||(!names.has('MAP01')&&!names.has('E1M1')))throw Error('Unsupported base game.');
   const id=new Uint8Array(await crypto.subtle.digest('SHA-256',wad));
   namespace='slot-'+Array.from(id.slice(0,8),b=>b.toString(16).padStart(2,'0')).join('')+'-';
   const {instance}=await WebAssembly.instantiate(fieldResource('engine'));
   engine=instance.exports;
   const ptr=engine.wasmdoom_wad_alloc(wad.length);
   if(!ptr)throw Error('Insufficient SDK memory.');
   new Uint8Array(engine.memory.buffer,ptr,wad.length).set(wad);
   for(let i=0;i<8;i++){
    try{
     const saved=localStorage.getItem(namespace+i);if(!saved)continue;
     const data=atob(saved);if(data.length>0x2c000)continue;
     new Uint8Array(engine.memory.buffer,engine.wasmdoom_save_slot_ptr(i),data.length).set(Uint8Array.from(data,c=>c.charCodeAt(0)));
     engine.wasmdoom_save_commit(i,data.length);
    }catch{saveWarning()}
   }
   audio=makeCartAudio(engine,wad,fieldResource('music'));
   window.fieldUnlockAudio=audio.unlock;
   // Infer the edition from map markers, even if the file was renamed.
   const mode=names.has('MAP01')?'commercial':names.has('E4M1')?'retail':names.has('E2M1')?'registered':'shareware';
   const flags=new TextEncoder().encode('-mode\0'+mode+'\0\0');
   new Uint8Array(engine.memory.buffer,engine.wasmdoom_argv_ptr(),flags.length).set(flags);
   try{engine.wasmdoom_init()}finally{drain()}
   menu.hidden=true;canvas.hidden=false;live=true;stamp=null;accum=1000/35;
   audio.unlock();window.focus();requestAnimationFrame(frame);
  }catch(err){fail(err)}
 }
 buttons.forEach((b,i)=>{
  b.onfocus=()=>index=i;
  b.onclick=()=>i<2?launch(i+1):file.click();
 });
 file.onchange=()=>{if(file.files[0])launch(file.files[0]);file.value=''};
 let brightness=0;
 function input(k,down){
  if(!live){
   if(!down||busy)return;
   if(k==='ArrowUp'||k==='ArrowDown'){
    index=(index+(k==='ArrowUp'?2:1))%3;buttons[index].focus();
   }else if(k==='Enter')buttons[index].click();
   return;
  }
  if(down)audio.unlock();
  if(k==='F8'&&down&&typeof fieldTransfer==='function'){
   brightness=(brightness+1)%4;
   fieldTransfer(brightness?Uint32Array.from({length:256},(_,i)=>
    Math.round(255*(i/255)**(1/(1+.2*brightness)))*0x010101):null);
   canvas.dataset.brightness=brightness;
   return;
  }
  const key=map[k]??(k.length===1?k.charCodeAt(0):0);
  if(!key)return;
  if(down){
   if(held.has(k))return;
   if(![...held.values()].includes(key))engine.wasmdoom_keydown(key);
   held.set(k,key);
   if(k.length===1)engine.wasmdoom_keydown(256|k.charCodeAt(0));
  }else if(held.delete(k)&&![...held.values()].includes(key))engine.wasmdoom_keyup(key);
 }
 addEventListener('keydown',e=>input(e.key,true));
 addEventListener('keyup',e=>input(e.key,false));
 function clearMouse(){
  mouseTurn=mouseButtons=mouseTap=0;
  input('mouse-fire',false);
 }
 addEventListener('blur',()=>{for(const k of held.keys())input(k,false);clearMouse()});
 document.addEventListener('pointerlockchange',clearMouse);
 document.addEventListener('pointerlockerror',()=>{mouseCaptureFailed=true});
 document.addEventListener('mousemove',e=>{
  if(live&&document.pointerLockElement===canvas)mouseTurn+=e.movementX*2;
 });
 document.addEventListener('mouseup',e=>{if(e.button===0){mouseButtons=0;input('mouse-fire',false)}});
 canvas.onpointerdown=e=>{
  if(!live||e.button!==0)return;
  audio.unlock();
  if(document.pointerLockElement===canvas){mouseButtons=mouseTap=1;return}
  if(!mouseCaptureFailed&&typeof canvas.requestPointerLock==='function'){
   try{canvas.requestPointerLock()?.catch(()=>{mouseCaptureFailed=true})}
   catch{mouseCaptureFailed=true}
   return;
  }
  canvas.setPointerCapture(e.pointerId);input('mouse-fire',true);
 };
 canvas.onlostpointercapture=()=>input('mouse-fire',false);
 const bound=fieldResource('user.iwad');
 if(bound)launch(bound);else buttons[0].focus();
})();

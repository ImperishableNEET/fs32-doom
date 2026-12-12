'use strict';
(()=>{
 const menu=document.querySelector('main'),canvas=document.querySelector('canvas');
 const file=document.querySelector('input'),status=document.getElementById('status'),notice=document.getElementById('notice');
 const inputDebug=document.getElementById('input-debug');
 const buttons=[...document.querySelectorAll('button')];
 const bound=fieldResource('user.iwad');
 const map={ArrowUp:173,ArrowDown:175,ArrowLeft:172,ArrowRight:174,q:172,r:174,w:173,s:175,a:44,d:46,
  Shift:182,Control:157,'mouse-fire':157,f:157,'map-follow':102,' ':32,e:32,Enter:13,Escape:27,Backspace:127,Tab:9,F2:188,F3:189};
 let bank='iwad';
 let doubleImpact=false;
 let bloodEffects=true;
 const banks=['iwad','samples','thrash'];
 const bankNames=['Original IWAD','FS32 sampled guitar and bass','FS32 Thrash'];
 let engine,audio,busy=false,live=false,index=0,namespace,stamp,accum=0;
 let indices,indexWords,palette,noticeTimeout,loadAcoustics,acoustics,nextAcousticTick=0,nextSpatialTick=0;
 const lastIndices=new Uint8Array(64000),lastWords=new Uint32Array(lastIndices.buffer),lastPalette=new Uint8Array(768);
 let displayDirty=true;
 let acousticProfile;
 function setAcoustics(profile){
  if(profile===acousticProfile)return;
  acousticProfile=profile;window.fieldRoomProfile?.(profile);
  canvas.dataset.acoustics=profile;
 }
 function listenPosition(){
  if(!acoustics||!engine.wasmdoom_snapshot_player())return;
  const position=new DataView(engine.memory.buffer,engine.wasmdoom_player_snapshot_ptr()+128,8);
  setAcoustics(acoustics(position.getInt32(0,true)/65536,position.getInt32(4,true)/65536));
 }
 function routeSound(handle,nativePan){
  if(!acoustics?.spatial||!engine.fs32_sound_position||!engine.fs32_sound_opening)return null;
  const pointer=engine.fs32_sound_position(handle);
  if(!pointer)return null;
  const values=new Int32Array(engine.memory.buffer,pointer,6);
  if(!values[3])return null;
  const listener={x:values[0]/65536,y:values[1]/65536,angle:(values[2]>>>0)*Math.PI/2147483648};
  const source={x:values[4]/65536,y:values[5]/65536};
  const heights=new Map();
  const read=room=>{
   if(!heights.has(room.index)){
    const pair=engine.fs32_sound_opening(room.index);
    heights.set(room.index,{floor:pair<<16>>16,ceiling:pair>>16});
   }
   return heights.get(room.index);
  };
  // Outdoors, keep the geometry for occlusion but reserve echoes for
  // rooms and narrow cuts. Reuse the previous profile between probes.
  return acoustics.spatial(listener,source,read,nativePan,acousticProfile!=='open');
 }
 const teleportRows=new Int16Array(240),teleportTicks=10;
 const reducedMotion=matchMedia('(prefers-reduced-motion: reduce)');
 let teleportLeft=0,teleportScrollActive=false;
 // A signed 16-bit Doom turn command cannot encode the fastest mouse flicks in one tic.
 const maxMouseUnitsPerTic=1024;
 const maxPendingMouseUnits=5*maxMouseUnitsPerTic;
 let mouseTurn=0,mouseButtons=0,mouseSent=0,mouseTap=0,mouseCaptureFailed=false;
 let recentMouseStep=0,lastMouseReport=0;
 let inputTrace=null,lockChangedAt=0;
 function toggleInputDebug(){
  inputTrace=inputTrace?null:{rawX:0,rawY:0,reports:0,peak:0,filtered:0,capped:false,packets:'-',consumed:0};
  inputDebug.hidden=!inputTrace;
 }
 function showInputDebug(now,gap,interpolated){
  if(!inputTrace)return;
  const snapshot=engine.wasmdoom_snapshot_player();
  engine.wasmdoom_snapshot_settings();
  const data=new DataView(engine.memory.buffer);
  const game=snapshot?data.getUint32(engine.wasmdoom_player_snapshot_ptr()+140,true):null;
  const render=engine.fs32_view_angle?.();
  const sensitivity=data.getInt32(engine.wasmdoom_settings_ptr()+24,true);
  const degrees=angle=>angle==null?'-':((angle>>>0)*360/4294967296).toFixed(1);
  const keys=[...held.values()];
  const tank=keys.includes(172)?'left':keys.includes(174)?'right':'-';
  const lock=document.pointerLockElement===canvas?'locked':'free';
  inputDebug.textContent=[
   'MOUSE TRACE   SHIFT+I',
   'Pointer '+lock+'  '+Math.max(0,now-lockChangedAt).toFixed(0)+' ms  '+(document.hasFocus()?'focus':'blur'),
   'Last input tic  '+inputTrace.packets,
   'Sent X '+inputTrace.consumed+'  Queue '+Math.trunc(mouseTurn)+'  Sens '+sensitivity+'  Tank '+tank,
   'Yaw '+degrees(game)+' / View '+(snapshot?degrees(render):'-')+'  '+gap.toFixed(1)+' ms'+(interpolated?'  interp':'')
  ].join('\n');
 }
 const held=new Map(),decoder=new TextDecoder();
 const padKeys=new Map();
 const padDirections=['ArrowUp','ArrowDown','ArrowLeft','ArrowRight'];
 let padDevice,padButtons=[],padArmed=false,padMode,padBlurred=false;
 function fail(err){
  window.fieldLoupe?.(false);
  stopTeleportScroll();
  live=false;busy=false;menu.hidden=false;canvas.hidden=true;
  if(inputTrace)toggleInputDebug();
  status.textContent=String(err.message||err).slice(0,180);
  for(const b of buttons)b.disabled=false;
 }
 function showNotice(message){
  notice.hidden=false;notice.textContent=message;
  clearTimeout(noticeTimeout);
  noticeTimeout=setTimeout(()=>notice.hidden=true,4500);
 }
 async function toggleFullscreen(){
  // Fullscreen the host frame so the native HUD, mixer and notices stay together.
  const target=window.frameElement??document.documentElement;
  const owner=target.ownerDocument;
  try{
   if(owner.fullscreenElement)await owner.exitFullscreen();
   else await target.requestFullscreen();
   window.focus();
  }catch{showNotice('Fullscreen unavailable. Use the browser fullscreen command.')}
 }
 addEventListener('keydown',event=>{
  if(event.key!=='F10'||event.altKey||event.metaKey)return;
  event.preventDefault();
  if(!event.repeat)toggleFullscreen();
 });
 function saveWarning(){
  showNotice('Battery unavailable or full. Save is temporary.');
 }
 function captureFrame(){
  if(!indices)return;
  const download=document.createElement('a');
  download.download='FS32-Doom-'+new Date().toISOString().replace(/[:.]/g,'-')+'.png';
  download.href=canvas.toDataURL('image/png');
  download.click();
  showNotice(canvas.width+' × '+canvas.height+' screenshot captured.');
 }
 function stopTeleportScroll(){
  teleportLeft=0;
  if(teleportScrollActive){window.fieldLineScroll?.(null);displayDirty=true}
  teleportScrollActive=false;
 }
 function updateTeleportScroll(){
  if(!window.fieldLineScroll)return;
  if(teleportLeft<=0||reducedMotion.matches){stopTeleportScroll();return}
  const age=teleportTicks-teleportLeft,strength=6*(teleportLeft/teleportTicks)**1.65;
  // In the aspect-corrected image the status bar starts at line 201.
  // Keep it still and feather the upper and lower ends of the displacement.
  for(let y=8;y<197;y++){
   const edge=Math.min(1,(y-8)/15,(197-y)/18);
   teleportRows[y]=Math.round(edge*strength*(.72*Math.sin(y*.19-age*.87)+.28*Math.sin(y*.49+age*.63)));
  }
  window.fieldLineScroll(teleportRows);
  teleportScrollActive=displayDirty=true;
 }
 function drain(){
  const e=engine,view=new DataView(e.memory.buffer,e.wasmdoom_events_ptr(),e.wasmdoom_events_len());
  let quitting=false;
  for(let i=0;i+4<=view.byteLength;){
   const tag=view.getUint16(i,true),length=view.getUint16(i+2,true);i+=4;
   if(i+length>view.byteLength)throw Error('Incomplete engine event');
   if(tag===4&&length===0)quitting=true;
   if(tag===101){
    audio.setLevel(view.getUint32(i,true),view.getUint32(i+4,true));
    canvas.dataset.level=view.getUint32(i,true)+'/'+view.getUint32(i+4,true);
    acoustics=loadAcoustics?.(view.getUint32(i,true),view.getUint32(i+4,true));
    nextAcousticTick=0;nextSpatialTick=0;setAcoustics('open');listenPosition();stopTeleportScroll();
   }
   if(tag===100&&length>=8&&view.getUint32(i+4,true)!==0){
    audio.setLevel(0,0);
    acoustics=null;setAcoustics('open');
   }
   // The upstream TELEPORT payload starts with mobjtype. MT_PLAYER is zero.
   if(tag===163&&length>=12&&view.getUint32(i,true)===0)teleportLeft=teleportTicks;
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
  if(quitting){
   live=false;
   window.fieldQuitToLauncher();
  }
 }
 function presentFrame(){
  const buffer=engine.memory.buffer;
  if(indices?.buffer!==buffer){
   const ptr=engine.wasmdoom_get_framebuffer();
   indices=new Uint8Array(buffer,ptr,lastIndices.length);
   indexWords=ptr%4?null:new Uint32Array(buffer,ptr,lastWords.length);
   palette=new Uint8Array(buffer,engine.wasmdoom_get_palette(),lastPalette.length);
  }
  updateTeleportScroll();
  const current=indexWords??indices,previous=indexWords?lastWords:lastIndices;
  if(!displayDirty){
   let i=0;
   while(i<current.length&&current[i]===previous[i])i++;
   if(i===current.length){
    let color=0;
    while(color<palette.length&&palette[color]===lastPalette[color])color++;
    if(color===palette.length)return;
   }
  }
  const scanout=fieldIndexedFrame(indices,palette,canvas,true);
  if(scanout!==canvas)canvas.getContext('2d',{alpha:false}).drawImage(scanout,0,0);
  lastIndices.set(indices);lastPalette.set(palette);displayDirty=false;
 }
 function readPad(){
  try{
   const gamepads=window.navigator?.getGamepads?.()??[];
   const pads=Array.from(gamepads).filter(pad=>pad?.connected&&pad.mapping==='standard');
   return pads.find(pad=>pad.index===padDevice?.index&&pad.id===padDevice.id)??pads[0];
  }catch{}
 }
 function stick(value){
  const length=Math.abs(value??0),deadZone=.18;
  return length>deadZone?Math.sign(value)*Math.min(1,(length-deadZone)/(1-deadZone)):0;
 }
 function releasePadKeys(){
  for(const [button,key] of padKeys)input(key,false,'pad-'+button);
  padKeys.clear();
 }
 function pollPad(){
  const pad=padBlurred||audio?.panelOpen()?null:readPad();
  if(!pad||pad.index!==padDevice?.index||pad.id!==padDevice.id){
   releasePadKeys();
   padDevice=pad;
   padArmed=false;
   padButtons=[];
  }
  if(!pad)return;
  const buttons=pad.buttons.map(button=>button.pressed||button.value>.5);
  const mode=live?(engine.fs32_input_mode?.()??0):-1;
  if(padMode!==mode){releasePadKeys();padMode=mode}
  if(!padArmed){padArmed=!buttons.some(Boolean);return}
  const edge=button=>buttons[button]&&!padButtons[button];
  function bind(button,key){
   if(edge(button)){
    input(key,true,'pad-'+button);
    if(live)padKeys.set(button,key);
   }else if(!buttons[button]&&padKeys.has(button)){
    input(padKeys.get(button),false,'pad-'+button);
    padKeys.delete(button);
   }
  }
  if(mode<0){
   bind(0,'Enter');bind(12,'ArrowUp');bind(13,'ArrowDown');
  }else{
   bind(0,mode===4?'y':mode===1||mode===3?' ':'Enter');
   bind(1,mode===4?'n':'Escape');
   bind(9,'Escape');
   if(mode!==1)padDirections.forEach((key,index)=>bind(index+12,key));
   if(mode===1||mode===3)bind(7,'Control');
   if(mode===1||mode===2)bind(8,'Tab');
   if(mode===2){bind(3,'map-follow');bind(4,'-');bind(5,'=')}
   if(mode===1){
    const running=buttons[6],turn=stick(pad.axes[2]);
    const forward=Math.round(-stick(pad.axes[1])*(running?50:25));
    const side=Math.round(stick(pad.axes[0])*(running?40:24));
    const weaponStep=Number(Boolean(edge(5)))-Number(Boolean(edge(4)));
    engine.fs32_pad?.(forward,side,Math.round(Math.sign(turn)*turn**2*1300),weaponStep);
   }
  }
  padButtons=buttons;
 }
 function pollLauncherPad(){
  if(live)return;
  if(!busy)pollPad();
  requestAnimationFrame(pollLauncherPad);
 }
 function frame(now){
  if(!live)return;
  try{
   const gap=now-(stamp??now);
   accum+=Math.min(100,gap);stamp=now;
   let draw=false;
   while(accum>=1000/35){
    pollPad();
    const buttons=mouseButtons||mouseTap;
    const dx=Math.trunc(Math.max(-maxMouseUnitsPerTic,Math.min(maxMouseUnitsPerTic,mouseTurn)));
    if(dx||buttons!==mouseSent){
     engine.wasmdoom_send_mouse(buttons,dx,0);
     mouseTurn-=dx;mouseSent=buttons;
    }
    if(inputTrace){
     inputTrace.consumed=dx;
     if(inputTrace.reports){
      const {rawX,rawY,reports,peak,filtered,capped}=inputTrace;
      inputTrace.packets='X '+rawX+' Y '+rawY+'  #'+reports+'  Peak '+peak+
       (filtered?'  Filtered '+filtered:'')+(capped?'  CLIPPED':'');
      inputTrace.rawX=inputTrace.rawY=inputTrace.reports=inputTrace.peak=inputTrace.filtered=0;
      inputTrace.capped=false;
     }
    }
    mouseTap=0;
    if(teleportLeft>0)teleportLeft--;
    engine.wasmdoom_tick();drain();
    if(!live)return;
    if(--nextAcousticTick<=0){listenPosition();nextAcousticTick=7}
    if(--nextSpatialTick<=0){audio.refreshSpatial();nextSpatialTick=3}
    accum-=1000/35;draw=true;
   }
   const interpolated=engine.fs32_render(Math.floor(accum*35*65536/1000));
   if(interpolated||draw)presentFrame();
   showInputDebug(now,gap,interpolated);
   requestAnimationFrame(frame);
  }catch(e){fail(e)}
 }
 async function launch(source){
  if(busy)return;
  busy=true;buttons.forEach(b=>b.disabled=true);
  try{
   status.textContent='Reading disc...';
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
   loadAcoustics=window.fieldRoomProfile||window.fieldSpatialVoice?doomAcousticMaps(wad,names.has('MAP01')):null;
   const id=new Uint8Array(await crypto.subtle.digest('SHA-256',wad));
   namespace='slot-'+Array.from(id.slice(0,8),b=>b.toString(16).padStart(2,'0')).join('')+'-';
   const episodeScore=doubleImpact&&names.has('FREEDOOM')&&names.has('E4M1')&&!names.has('MAP01')
    ?Object.fromEntries(Object.entries(JSON.parse(decoder.decode(fieldResource('double-impact.json'))))
     .map(([name,midi])=>[name,fieldMidiToMus(Uint8Array.from(atob(midi),c=>c.charCodeAt(0)))])):undefined;
   wad=fieldPrepareScores(wad);
   const {instance}=await WebAssembly.instantiate(fieldResource('engine'));
   engine=instance.exports;
   engine.fs32_blood?.(Number(bloodEffects));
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
   audio=makeCartAudio(engine,wad,fieldResource('music'),bank,episodeScore,routeSound);
   window.fieldUnlockAudio=audio.unlock;
   // Infer the edition from map markers, even if the file was renamed.
   const mode=names.has('MAP01')?'commercial':names.has('E4M1')?'retail':names.has('E2M1')?'registered':'shareware';
   const flags=new TextEncoder().encode('-mode\0'+mode+'\0\0');
   new Uint8Array(engine.memory.buffer,engine.wasmdoom_argv_ptr(),flags.length).set(flags);
   try{engine.wasmdoom_init()}finally{drain()}
   menu.hidden=true;canvas.hidden=false;live=true;stamp=null;accum=1000/35;displayDirty=true;
   audio.unlock();window.focus();requestAnimationFrame(frame);
  }catch(err){fail(err)}
 }
 function toggleBloodEffects(){
  bloodEffects=!bloodEffects;
  engine?.fs32_blood?.(Number(bloodEffects));
  const button=document.getElementById('blood-effects');
  button.textContent='Impact effects: '+(bloodEffects?'On':'Off');
  button.setAttribute('aria-pressed',String(bloodEffects));
  if(live)showNotice(button.textContent);
 }
 buttons.forEach((b,i)=>{
  b.onfocus=()=>index=i;
  b.onclick=()=>{
   if(i<2)return launch(i+1);
   if(b.id==='fullscreen')return toggleFullscreen();
   if(b.id==='blood-effects')return toggleBloodEffects();
   if(b.id==='browse')return file.click();
   if(b.id==='phase-one-score'){
    doubleImpact=!doubleImpact;
    b.textContent='Phase 1 episode four: '+(doubleImpact?'Double Impact':'Original score');
    b.setAttribute('aria-pressed',String(doubleImpact));
    return;
   }
   const next=(banks.indexOf(bank)+1)%banks.length;
   bank=banks[next];
   b.textContent='Instrument bank: '+bankNames[next];
  };
 });
 file.onchange=()=>{if(file.files[0])launch(file.files[0]);file.value=''};
 let brightness=0;
 function input(k,down,source=k){
  if(!live){
   if(!down||busy)return;
   if(k==='ArrowUp'||k==='ArrowDown'){
    index=(index+(k==='ArrowUp'?buttons.length-1:1))%buttons.length;buttons[index].focus();
   }else if(k==='Enter')buttons[index].click();
   return;
  }
  if(audio.panelOpen())return;
  if(down)audio.unlock();
  if(k==='Home'){
   window.fieldLoupe?.(down,160,100);
   displayDirty=true;
   return;
  }
  if(k==='F9'){
   if(down)captureFrame();
   return;
  }
  if(k==='F8'&&down&&typeof fieldTransfer==='function'){
   brightness=(brightness+1)%4;
   fieldTransfer(brightness?Uint32Array.from({length:256},(_,i)=>
    Math.round(255*(i/255)**(1/(1+.2*brightness)))*0x010101):null);
   canvas.dataset.brightness=brightness;
   displayDirty=true;
   return;
  }
  const key=map[k]??(k.length===1?k.charCodeAt(0):0);
  if(!key)return;
  if(down){
   if(held.has(source))return;
   if(![...held.values()].includes(key))engine.wasmdoom_keydown(key);
   held.set(source,key);
   if(k.length===1)engine.wasmdoom_keydown(256|k.charCodeAt(0));
  }else if(held.delete(source)&&![...held.values()].includes(key))engine.wasmdoom_keyup(key);
 }
 addEventListener('keydown',e=>{
  if(live&&e.key.toLowerCase()==='i'&&(e.shiftKey||held.has('Shift'))&&!audio.panelOpen()){
   engine.wasmdoom_snapshot_settings();
   const nativeUI=new DataView(engine.memory.buffer,engine.wasmdoom_settings_ptr()+40,8);
   if(!nativeUI.getInt32(0,true)&&!nativeUI.getInt32(4,true)){
    e.preventDefault();
    if(!e.repeat)toggleInputDebug();
    return;
   }
  }
  if(live&&e.key.toLowerCase()==='b'&&(e.shiftKey||held.has('Shift'))&&!audio.panelOpen()){
   e.preventDefault();
   if(!e.repeat)toggleBloodEffects();
   return;
  }
  if(live&&e.key==='Tab'&&!audio.panelOpen())e.preventDefault();
  input(e.key,true);
 });
 addEventListener('keyup',e=>input(e.key,false));
 window.fieldToggleAudioPanel=()=>{
  if(!live)return;
  audio.unlock();
  if(!audio.panelOpen()){
   releasePadKeys();
   for(const key of held.keys())input(key,false);
   clearMouse();
   if(document.pointerLockElement===canvas)document.exitPointerLock();
  }
  audio.togglePanel();
 };
 function clearMouse(){
  mouseTurn=mouseButtons=mouseTap=0;
  recentMouseStep=lastMouseReport=0;
  input('mouse-fire',false);
 }
 addEventListener('blur',()=>{
  padBlurred=true;padArmed=false;releasePadKeys();
  window.fieldLoupe?.(false);displayDirty=true;
  for(const k of held.keys())input(k,false);
  clearMouse();
 });
 addEventListener('focus',()=>{padBlurred=false});
 document.addEventListener('pointerlockchange',()=>{
  lockChangedAt=window.performance?.now()??stamp??0;clearMouse();
 });
 document.addEventListener('pointerlockerror',()=>{mouseCaptureFailed=true});
 document.addEventListener('mousemove',e=>{
  if(!live||document.pointerLockElement!==canvas||!Number.isFinite(e.movementX))return;
  const now=e.timeStamp || 0;
  if(now-lastMouseReport>100)recentMouseStep=0;
  lastMouseReport=now;
  const step=Math.abs(e.movementX);
  // A locked pointer can still issue an anomalously large relative report.
  // Keep ordinary packets intact, including sustained motion at higher DPI.
  const outlier=step>Math.min(maxMouseUnitsPerTic/2,Math.max(192,recentMouseStep*6));
  const limitedStep=Math.max(32,Math.round(recentMouseStep*2));
  const accepted=outlier?Math.sign(e.movementX)*Math.min(maxMouseUnitsPerTic/2,limitedStep):e.movementX;
  if(!outlier)recentMouseStep=recentMouseStep*.75+step*.25;
  const queued=mouseTurn+accepted*2;
  mouseTurn=Math.max(-maxPendingMouseUnits,Math.min(maxPendingMouseUnits,queued));
  if(inputTrace){
   inputTrace.rawX+=e.movementX;
   inputTrace.rawY+=Number.isFinite(e.movementY)?e.movementY:0;
   inputTrace.reports++;
   inputTrace.peak=Math.max(inputTrace.peak,step);
   inputTrace.filtered+=Number(outlier);
   inputTrace.capped||=mouseTurn!==queued;
  }
 });
 document.addEventListener('mouseup',e=>{if(e.button===0){mouseButtons=0;input('mouse-fire',false)}});
 canvas.onpointerdown=e=>{
  if(!live||audio.panelOpen()||e.button!==0)return;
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
 if(bound&&window.fieldShowDiscMenu){
  const mounted=document.createElement('button');
  mounted.textContent='Play mounted IWAD';
  mounted.onclick=()=>launch(bound);
  mounted.onfocus=()=>{index=buttons.length-1};
  menu.insertBefore(mounted,file);buttons.push(mounted);mounted.focus();
 }else if(bound)launch(bound);
 else buttons[0].focus();
 if(window.navigator?.getGamepads)requestAnimationFrame(pollLauncherPad);
})();

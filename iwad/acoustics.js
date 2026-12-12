'use strict';
const doomAcousticCell=128;

function doomAcousticGrid(lines){
 const cells=new Map(),long=[];
 const cell=n=>Math.floor(n/doomAcousticCell);
 for(const line of lines){
  const x0=cell(Math.min(line.x,line.x+line.dx)),x1=cell(Math.max(line.x,line.x+line.dx));
  const y0=cell(Math.min(line.y,line.y+line.dy)),y1=cell(Math.max(line.y,line.y+line.dy));
  if((x1-x0+1)*(y1-y0+1)>48){long.push(line);continue;}
  for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
   const key=x+','+y;
   if(!cells.has(key))cells.set(key,[]);
   cells.get(key).push(line);
  }
 }
 let visit=0;
 return (x0,y0,x1,y1,check)=>{
  const scan=++visit;
  for(const line of long)check(line);
  for(let y=cell(Math.min(y0,y1));y<=cell(Math.max(y0,y1));y++)
   for(let x=cell(Math.min(x0,x1));x<=cell(Math.max(x0,x1));x++)
    for(const line of cells.get(x+','+y)??[]){
     if(line.visit===scan)continue;
     line.visit=scan;check(line);
    }
 };
}

function doomSpatialRoutes(near){
 const cross=(a,b,c,d)=>a*d-b*c;
 const length=(a,b)=>Math.hypot(a.x-b.x,a.y-b.y);
 const opening=(line,read)=>{
  if(!line.front||!line.back)return 0;
  const a=read(line.front),b=read(line.back);
  return Math.min(a.ceiling,b.ceiling)-Math.max(a.floor,b.floor);
 };
 function cast(a,b,read,ignore=null){
  let hit=null;
  const dx=b.x-a.x,dy=b.y-a.y;
  near(a.x,a.y,b.x,b.y,line=>{
   if(line===ignore)return;
   const denom=cross(dx,dy,line.dx,line.dy);
   if(Math.abs(denom)<.001)return;
   const x=line.x-a.x,y=line.y-a.y;
   const t=cross(x,y,line.dx,line.dy)/denom,u=cross(x,y,dx,dy)/denom;
   if(t<.005||t>.995||u<0||u>1||hit&&t>=hit.t)return;
   const gap=opening(line,read);
   if(gap<24)hit={line,t,gap,x:a.x+dx*t,y:a.y+dy*t};
  });
  return hit;
 }
 function throughOpening(listener,source,read){
  const candidates=[];
  near(listener.x-256,listener.y-256,listener.x+256,listener.y+256,line=>{
   if(opening(line,read)<24)return;
   const t=Math.min(.85,Math.max(.15,((listener.x+source.x-2*line.x)*line.dx+
     (listener.y+source.y-2*line.y)*line.dy)/(2*(line.dx**2+line.dy**2))));
   const point={x:line.x+line.dx*t,y:line.y+line.dy*t};
   const firstLeg=length(point,listener);
   if(firstLeg>256)return;
   const cost=firstLeg+length(point,source);
   if(candidates.length===8&&cost>=candidates.at(-1).cost)return;
   candidates.push({point,line,cost});candidates.sort((a,b)=>a.cost-b.cost);
   if(candidates.length>8)candidates.pop();
  });
  return candidates.find(({point,line})=>!cast(listener,point,read,line)&&!cast(point,source,read,line))?.point;
 }
 function aroundCorner(listener,source,hit,read){
  const {x,y,dx,dy}=hit.line;
  const direct=length(listener,source);
  let best=null,cost=direct+Math.min(70,direct*.7);
  for(const [endX,endY] of [[x,y],[x+dx,y+dy]]){
   const sign=endX===x&&endY===y?1:-1;
   let continuous=false;
   near(endX-1,endY-1,endX+1,endY+1,line=>{
    if(line===hit.line||opening(line,read)>=24)return;
    const direction=line.x===endX&&line.y===endY?1
     :line.x+line.dx===endX&&line.y+line.dy===endY?-1:0;
    if(direction&&cross(dx,dy,line.dx,line.dy)===0&&
       sign*direction*(dx*line.dx+dy*line.dy)<0)continuous=true;
   });
   if(continuous)continue;
   for(const [ox,oy] of [[5,0],[-5,0],[0,5],[0,-5]]){
    const point={x:endX+ox,y:endY+oy};
    const distance=length(listener,point)+length(point,source);
    if(distance>=cost||cast(listener,point,read)||cast(point,source,read))continue;
    best=point;cost=distance;
   }
  }
  return best;
 }
 function pan(listener,point){
  const dx=point.x-listener.x,dy=point.y-listener.y;
  return Math.max(-1,Math.min(1,(dx*Math.sin(listener.angle)-dy*Math.cos(listener.angle))/Math.max(16,Math.hypot(dx,dy))));
 }
 function bounce(listener,source,read){
  const candidates=[];
  // Mirror the emitter across a finite wall edge and keep the nearest
  // unobstructed return. A live opening cannot reflect.
  near(listener.x-144,listener.y-144,listener.x+144,listener.y+144,line=>{
   if(opening(line,read)>=24)return;
   const square=line.dx**2+line.dy**2;
   if(!square)return;
   const sided=cross(source.x-line.x,source.y-line.y,line.dx,line.dy);
   if(sided*cross(listener.x-line.x,listener.y-line.y,line.dx,line.dy)<0)return;
   const mx=source.x-2*sided*line.dy/square,my=source.y+2*sided*line.dx/square;
   const vx=mx-listener.x,vy=my-listener.y;
   const denom=cross(vx,vy,line.dx,line.dy);
   if(Math.abs(denom)<.001)return;
   const t=cross(line.x-listener.x,line.y-listener.y,line.dx,line.dy)/denom;
   const u=cross(line.x-listener.x,line.y-listener.y,vx,vy)/denom;
   if(t<=0||t>=1||u<.04||u>.96)return;
   const point={x:listener.x+vx*t,y:listener.y+vy*t};
   if(length(listener,point)>144)return;
   const distance=Math.hypot(vx,vy);
   if(candidates.length===6&&distance>=candidates.at(-1).distance)return;
   candidates.push({point,distance,line});candidates.sort((a,b)=>a.distance-b.distance);
   if(candidates.length>6)candidates.pop();
  });
  return candidates.find(({point,line})=>!cast(listener,point,read,line)&&!cast(source,point,read,line));
 }
 return (listener,source,read,nativePan,allowReturn)=>{
  const blocked=cast(listener,source,read);
  const portal=blocked&&throughOpening(listener,source,read);
  const corner=blocked&&!portal&&aroundCorner(listener,source,blocked,read);
  const around=portal||corner||blocked;
  const reflected=allowReturn&&!blocked?bounce(listener,source,read):null;
  return {
   pan:around?pan(listener,around)*.82:nativePan,
   brightness:portal ? .48 : corner ? .37 : blocked ? Math.max(.21,.24+blocked.gap*.013) : 1,
   send:reflected?Math.max(.055,.19-reflected.distance/2200):0,
   reflectionPan:reflected?pan(listener,reflected.point)*.9:nativePan,
   reflectionDelay:reflected?Math.min(.115,.023+Math.max(0,reflected.distance-length(listener,source))*.00018):.047,
   reflectionBrightness:.43,
   route:portal?'opening':corner?'corner':blocked?'blocked':'direct'
  };
 };
}
// Classic Doom BSP selects the listener's subsector; four wall probes measure
// the available outdoor span. All geometry is read from the mounted IWAD.
function doomAcousticMaps(wad,commercial){
 const dir=new DataView(wad.buffer,wad.byteOffset,wad.byteLength),decode=new TextDecoder();
 const lumps=[],maps=new Map();
 for(let i=0,n=dir.getUint32(4,true),at=dir.getUint32(8,true);i<n;i++,at+=16){
  const name=decode.decode(wad.subarray(at+8,at+16)).split('\0')[0];
  if(/^(MAP\d\d|E\dM\d)$/.test(name))maps.set(name,i);
  lumps.push({name,start:dir.getUint32(at,true),length:dir.getUint32(at+4,true)});
 }
 return (episode,map)=>{
  const index=maps.get(commercial?'MAP'+String(map).padStart(2,'0'):'E'+episode+'M'+map);
  if(index===undefined)return null;
  // Non-classic node formats keep the dry fallback.
  const entries={};
  for(let i=index+1;i<Math.min(index+11,lumps.length);i++){
   const {name,start,length}=lumps[i];
   if(start>wad.length-length)return null;
   entries[name]=new DataView(wad.buffer,wad.byteOffset+start,length);
  }
  const {NODES:nodes,SSECTORS:subs,SEGS:segs,LINEDEFS:lines,SIDEDEFS:sides,SECTORS:sectors,VERTEXES:verts}=entries;
  if(!nodes||!subs||!segs||!lines||!sides||!sectors||!verts||
     nodes.byteLength%28||subs.byteLength%4||segs.byteLength%12||lines.byteLength%14||
     sides.byteLength%30||sectors.byteLength%26||verts.byteLength%4)return null;
  const rooms=[],walls=[],leaves=[],edges=[];
  const u=(v,p)=>v.getUint16(p,true),s=(v,p)=>v.getInt16(p,true);
  for(let j=0;j<sectors.byteLength;j+=26){
   const ceiling=decode.decode(new Uint8Array(sectors.buffer,sectors.byteOffset+j+12,8)).split('\0')[0];
   rooms.push({index:j/26,floor:s(sectors,j),ceiling:s(sectors,j+2),sky:ceiling==='F_SKY1',light:s(sectors,j+20)});
  }
  const sectorAtSide=side=>side*30+30<=sides.byteLength?u(sides,side*30+28):-1;
  for(let j=0;j<subs.byteLength;j+=4){
   const seg=u(subs,j+2)*12;
   if(seg+12>segs.byteLength)return null;
   const line=u(segs,seg+6)*14,side=u(segs,seg+8);
   if(line+14>lines.byteLength||side>1)return null;
   leaves.push(rooms[sectorAtSide(u(lines,line+10+side*2))]);
  }
  for(let j=0;j<lines.byteLength;j+=14){
   const front=rooms[sectorAtSide(u(lines,j+10))],back=rooms[sectorAtSide(u(lines,j+12))];
   const a=u(lines,j)*4,b=u(lines,j+2)*4;
   if(a+4>verts.byteLength||b+4>verts.byteLength)return null;
   const x=s(verts,a),y=s(verts,a+2),endX=s(verts,b),endY=s(verts,b+2);
   if(x===endX&&y===endY)continue;
   edges.push({x,y,dx:endX-x,dy:endY-y,front,back});
   if(front&&back&&Math.abs(front.floor-back.floor)<64)continue;
   walls.push([x,y,endX,endY]);
  }
  const locate=(x,y)=>{
   let child=nodes.byteLength?nodes.byteLength/28-1:0x8000;
   for(let hops=0;!(child&0x8000);hops++){
    const j=child*28;
    if(hops>=128||j+28>nodes.byteLength)return 'open';
    const dx=s(nodes,j+4),dy=s(nodes,j+6),px=x-s(nodes,j),py=y-s(nodes,j+2);
    const back=dx===0?(px<=0?dy>0:dy<0):dy===0?(py<=0?dx<0:dx>0):py*dx>=px*dy;
    child=u(nodes,j+24+2*Number(back));
   }
   const room=leaves[child&32767];if(!room)return 'open';
   if(!room.sky)return room.ceiling-room.floor>=160&&room.light<160?'cave':'room';
   let west=768,east=768,north=768,south=768;
   for(const [x1,y1,x2,y2] of walls){
    if((y1>y)!==(y2>y)){
     const dx=x1+(y-y1)*(x2-x1)/(y2-y1)-x;
     if(dx>0)east=Math.min(east,dx);else west=Math.min(west,-dx);
    }
    if((x1>x)!==(x2>x)){
     const dy=y1+(x-x1)*(y2-y1)/(x2-x1)-y;
     if(dy>0)north=Math.min(north,dy);else south=Math.min(south,-dy);
    }
   }
   const short=Math.min(east+west,north+south),long=Math.max(east+west,north+south);
   return short<=448&&long>=1.6*short?'canyon':'open';
  };
  locate.spatial=doomSpatialRoutes(doomAcousticGrid(edges));
  return locate;
 };
}
if(typeof module!=='undefined'&&module.exports)module.exports={doomAcousticMaps,doomAcousticGrid,doomSpatialRoutes};

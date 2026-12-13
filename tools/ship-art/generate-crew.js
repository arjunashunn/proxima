"use strict";

// Original procedural pressure-workwear study. No third-party character assets.
const fs = require("node:fs"), path = require("node:path"), crypto = require("node:crypto"), zlib=require("node:zlib");
const dir = path.resolve(__dirname, "../../content/ship-art/characters/original-crew");
fs.mkdirSync(dir, {recursive:true});
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function chunk(type,data){const t=Buffer.from(type),len=Buffer.alloc(4),check=Buffer.alloc(4);len.writeUInt32BE(data.length);check.writeUInt32BE(crc(Buffer.concat([t,data])));return Buffer.concat([len,t,data,check]);}
function png(name,pixel) {
  const width=256,height=256,raw=Buffer.alloc(height*(width*3+1));
  for(let y=0;y<height;y++)for(let x=0;x<width;x++) {
    const rgb=pixel(x,y), at=y*(width*3+1)+1+x*3;
    rgb.forEach((v,i)=>{raw[at+i]=Math.max(0,Math.min(255,Math.round(v)));});
  }
  const header=Buffer.alloc(13);header.writeUInt32BE(width,0);header.writeUInt32BE(height,4);header[8]=8;header[9]=2;
  fs.writeFileSync(path.join(dir,name),Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",header),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]));
}
const height=(x,y)=>.6*Math.sin(x*2*Math.PI*16/256)+.4*Math.sin(y*2*Math.PI*24/256);
png("crew_fabric_base.png",(x,y)=>{const v=241+5*height(x,y);return [v,v,v];});
png("crew_fabric_mr.png",(x,y)=>[255,226+5*height(x,y),0]);
png("crew_fabric_normal.png",(x,y)=>{
  const dx=(height(x+1,y)-height(x-1,y))*.25,dy=(height(x,y+1)-height(x,y-1))*.25;
  const n=Math.hypot(dx,dy,1);return [127.5*(1-dx/n),127.5*(1-dy/n),127.5*(1+1/n)];
});
const V = {
  add:(a,b)=>a.map((v,i)=>v+b[i]), sub:(a,b)=>a.map((v,i)=>v-b[i]),
  mul:(a,k)=>a.map(v=>v*k), dot:(a,b)=>a.reduce((s,v,i)=>s+v*b[i],0),
  cross:(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]],
  norm:a=>{const n=Math.hypot(...a); if(n<1e-10) throw Error("zero vector"); return a.map(x=>x/n);}
};

// Positions are bind-pose world positions: metres, glTF +Y up, +Z facing.
const joints = [
  ["root",-1,[0,0,0]], ["hips",0,[0,0.96,0]], ["spine",1,[0,1.13,0]],
  ["chest",2,[0,1.34,0]], ["neck",3,[0,1.56,0]], ["head",4,[0,1.67,0]],
  ["thigh_l",1,[-0.105,0.96,0]], ["shin_l",6,[-0.105,0.52,0]],
  ["foot_l",7,[-0.105,0.105,0.015]], ["thigh_r",1,[0.105,0.96,0]],
  ["shin_r",9,[0.105,0.52,0]], ["foot_r",10,[0.105,0.105,0.015]],
  ["upperarm_l",3,[-0.235,1.47,0]], ["forearm_l",12,[-0.425,1.18,0]],
  ["hand_l",13,[-0.555,0.99,0]], ["upperarm_r",3,[0.235,1.47,0]],
  ["forearm_r",15,[0.425,1.18,0]], ["hand_r",16,[0.555,0.99,0]]
];
const J = Object.fromEntries(joints.map(([name],i)=>[name,i]));
const palettes = {
  civilian: {
    suit:[0.24,0.31,0.30,1], undersuit:[0.055,0.078,0.082,1], plates:[0.36,0.42,0.40,1],
    accent:[0.82,0.31,0.045,1], visor:[0.025,0.105,0.13,1], metal:[0.36,0.40,0.40,1],
    light:[0.72,0.88,0.75,1], dark:[0.035,0.047,0.048,1]
  },
  security: {
    suit:[0.12,0.17,0.20,1], undersuit:[0.045,0.06,0.07,1], plates:[0.22,0.28,0.30,1],
    accent:[0.75,0.55,0.075,1], visor:[0.025,0.105,0.13,1], metal:[0.36,0.40,0.40,1],
    light:[0.72,0.88,0.75,1], dark:[0.035,0.047,0.048,1]
  },
  player: {
    suit:[0.20,0.24,0.27,1], undersuit:[0.05,0.06,0.07,1], plates:[0.30,0.34,0.36,1],
    accent:[0.12,0.55,0.57,1], visor:[0.025,0.105,0.13,1], metal:[0.36,0.40,0.40,1],
    light:[0.72,0.88,0.75,1], dark:[0.035,0.047,0.048,1]
  }
};
const materialNames = Object.keys(palettes.civilian);
const parts = Object.fromEntries(materialNames.map(m=>[m,{p:[], n:[], uv:[], j:[], w:[], i:[]}]));
const rigid = name=>[[J[name],1]];
const blend = (a,b,t)=>[[J[a],1-t],[J[b],t]].filter(x=>x[1]>1e-8);

function vertex(part, p, n, uv, weights) {
  const sum=weights.reduce((s,x)=>s+x[1],0);
  if(Math.abs(sum-1)>1e-7 || weights.length>4) throw Error("invalid weights");
  const index=part.p.length/3;
  part.p.push(...p); part.n.push(...V.norm(n)); part.uv.push(...uv);
  part.j.push(...weights.map(x=>x[0]),...Array(4-weights.length).fill(0));
  part.w.push(...weights.map(x=>x[1]),...Array(4-weights.length).fill(0));
  return index;
}

// Ring surfaces have smooth shared normals and deliberately separate seam vertices.
function tube(material, rings, segments=20, subdivisions=1) {
  if(subdivisions>1) {
    const interpolated=[];
    for(let i=0;i<rings.length-1;i++) {
      const a=rings[i],b=rings[i+1];
      for(let step=0;step<subdivisions;step++) {
        const t=step/subdivisions, weights=new Map();
        for(const [joint,w] of a.weights) weights.set(joint,(weights.get(joint)||0)+w*(1-t));
        for(const [joint,w] of b.weights) weights.set(joint,(weights.get(joint)||0)+w*t);
        interpolated.push({
          c:a.c.map((v,k)=>v*(1-t)+b.c[k]*t),
          rx:a.rx*(1-t)+b.rx*t, rz:a.rz*(1-t)+b.rz*t,
          weights:[...weights].filter(([,w])=>w>1e-8)
        });
      }
    }
    interpolated.push(rings.at(-1));
    rings=interpolated;
  }
  const part=parts[material], direction=V.norm(V.sub(rings.at(-1).c,rings[0].c));
  let u=V.cross([0,0,1],direction);
  if(Math.hypot(...u)<0.001) u=V.cross([0,1,0],direction);
  u=V.norm(u);
  const v=V.norm(V.cross(direction,u)), start=part.p.length/3;
  for(let r=0;r<rings.length;r++) {
    const ring=rings[r];
    const prev=rings[Math.max(0,r-1)], next=rings[Math.min(rings.length-1,r+1)];
    for(let k=0;k<=segments;k++) {
      const t=2*Math.PI*k/segments, co=Math.cos(t), si=Math.sin(t);
      const p=V.add(ring.c,V.add(V.mul(u,ring.rx*co),V.mul(v,ring.rz*si)));
      const tangent=V.add(V.mul(u,-ring.rx*si),V.mul(v,ring.rz*co));
      const meridian=V.add(V.sub(next.c,prev.c),
        V.add(V.mul(u,(next.rx-prev.rx)*co),V.mul(v,(next.rz-prev.rz)*si)));
      const n=V.cross(tangent,meridian);
      vertex(part,p,n,[k/segments,r/(rings.length-1)],ring.weights);
    }
  }
  for(let r=0;r<rings.length-1;r++) for(let k=0;k<segments;k++) {
    const a=start+r*(segments+1)+k, b=a+segments+1, c=a+1, d=b+1;
    part.i.push(a,c,b,c,d,b);
  }
  for(const [r,sign] of [[0,-1],[rings.length-1,1]]) {
    const ring=rings[r], normal=V.mul(direction,sign);
    const center=vertex(part,ring.c,normal,[0.5,0.5],ring.weights), edge=[];
    for(let k=0;k<=segments;k++) {
      const t=2*Math.PI*k/segments;
      const p=V.add(ring.c,V.add(V.mul(u,ring.rx*Math.cos(t)),V.mul(v,ring.rz*Math.sin(t))));
      edge.push(vertex(part,p,normal,[(1+Math.cos(t))/2,(1+Math.sin(t))/2],ring.weights));
    }
    for(let k=0;k<segments;k++) {
      if(sign>0) part.i.push(center,edge[k],edge[k+1]);
      else part.i.push(center,edge[k+1],edge[k]);
    }
  }
}
function ellipsoid(mat,c,r,j,segments=20,steps=10) {
  const rings=[];
  for(let i=0;i<=steps;i++) {
    const t=-Math.PI/2+Math.PI*i/steps, s=Math.max(0.01,Math.cos(t));
    rings.push({c:[c[0],c[1]+r[1]*Math.sin(t),c[2]],rx:r[0]*s,rz:r[2]*s,weights:rigid(j)});
  }
  tube(mat,rings,segments);
}
function vertical(mat,x,z,rows,weights) {
  tube(mat, rows.map(([y,rx,rz],i)=>({c:[x,y,z],rx,rz,weights:weights[i]})),24,mat==="suit"?4:1);
}
function band(mat,c,r,j) { ellipsoid(mat,c,r,j,24,8); }
function link(mat,a,b,r,j) {
  tube(mat,[{c:a,rx:r,rz:r,weights:rigid(j)},{c:b,rx:r,rz:r,weights:rigid(j)}],12);
}

// One closed pressure suit with a molded torso, gloves, boot gaiters and a sealed helmet.
vertical("suit",0,0,[[.83,.16,.10],[.94,.18,.11],[1.08,.165,.105],[1.20,.17,.105],[1.35,.205,.115],[1.49,.195,.105]],
  [rigid("hips"),rigid("hips"),blend("hips","spine",.7),rigid("spine"),rigid("chest"),rigid("chest")]);
vertical("plates",0,.012,[[1.18,.15,.105],[1.27,.185,.12],[1.40,.205,.115],[1.48,.185,.10]],
  [rigid("chest"),rigid("chest"),rigid("chest"),rigid("chest")]);
vertical("dark",0,0,[[.89,.178,.11],[.94,.185,.116],[.975,.18,.115]],
  [rigid("hips"),rigid("hips"),rigid("hips")]);
band("accent",[0,.935,.112],[.045,.028,.018],"hips");
band("plates",[0,1.39,-.115],[.15,.16,.075],"chest");
band("dark",[0,1.39,-.18],[.105,.12,.02],"chest");
band("light",[0,1.45,-.202],[.05,.014,.006],"chest");
band("dark",[0,1.36,.129],[.075,.07,.025],"chest");
band("accent",[0,1.38,.15],[.053,.014,.008],"chest");
for(const side of [-1,1]) {
  link("dark",[side*.13,1.45,.09],[side*.115,1.20,.12],.017,"chest");
  band("metal",[side*.116,1.30,.135],[.025,.032,.013],"chest");
  link("dark",[side*.10,1.47,-.10],[side*.09,1.22,-.13],.017,"chest");
  band("dark",[side*.14,1.17,.085],[.045,.085,.045],"chest");
  band("accent",[side*.14,1.19,.128],[.03,.012,.008],"chest");
}
for(const side of [-1,1]) {
  const n=side<0?"l":"r", thigh=`thigh_${n}`, shin=`shin_${n}`, foot=`foot_${n}`;
  const x=side*.105;
  vertical("suit",x,0,[[.17,.071,.075],[.35,.075,.078],[.49,.086,.084],[.56,.087,.085],[.72,.10,.095],[.93,.105,.10]],
    [rigid(shin),rigid(shin),blend(shin,thigh,.25),blend(shin,thigh,.65),rigid(thigh),rigid(thigh)]);
  band("undersuit",[x,.52,.045],[.091,.074,.065],shin);
  band("plates",[x,.55,.09],[.078,.075,.032],shin);
  band("dark",[x,.165,0],[.083,.055,.09],foot);
  band("plates",[x,.095,.037],[.09,.085,.145],foot);
  band("dark",[x,.032,.048],[.092,.028,.15],foot);
  band("accent",[x,.805,.096],[.067,.02,.018],thigh);
  const upper=`upperarm_${n}`, fore=`forearm_${n}`, hand=`hand_${n}`;
  const points=[
    [side*.555,.99,0,.06,.062,rigid(hand)],
    [side*.50,1.07,0,.065,.067,rigid(fore)],
    [side*.435,1.17,0,.072,.07,blend(fore,upper,.2)],
    [side*.405,1.215,0,.074,.075,blend(fore,upper,.65)],
    [side*.32,1.35,0,.082,.08,rigid(upper)],
    [side*.245,1.465,0,.093,.09,rigid(upper)]
  ];
  tube("suit",points.map(([x,y,z,rx,rz,weights])=>({c:[x,y,z],rx,rz,weights})),20,4);
  band("plates",[side*.245,1.47,0],[.112,.105,.10],upper);
  band("accent",[side*.285,1.45,.071],[.075,.028,.025],upper);
  band("undersuit",[side*.43,1.18,.015],[.075,.07,.072],fore);
  band("plates",[side*.475,1.10,.049],[.075,.095,.045],fore);
  band("dark",[side*.555,.98,.003],[.066,.07,.062],hand);
  band("plates",[side*.57,.945,.035],[.068,.075,.065],hand);
  band("dark",[side*.61,.955,.04],[.027,.049,.043],hand);
  for(let finger=0;finger<4;finger++)
    band("undersuit",[side*(.525+finger*.028),.883+Math.abs(finger-1.5)*.004,.055],
      [.017,.043,.023],hand);
  band("dark",[side*.17,.91,.08],[.045,.07,.05],"hips");
  band("plates",[side*.155,.855,.095],[.052,.065,.043],"hips");
  band("dark",[side*.155,.85,.132],[.035,.035,.01],"hips");
  band("metal",[side*.155,.86,.143],[.02,.007,.004],"hips");
  link("dark",[side*.175,.76,.048],[side*.175,.69,.048],.012,thigh);
}
vertical("undersuit",0,0,[[1.48,.105,.09],[1.58,.105,.09],[1.62,.105,.09]],
  [rigid("neck"),rigid("neck"),rigid("neck")]);
band("metal",[0,1.585,0],[.135,.035,.115],"neck");
ellipsoid("plates",[0,1.72,0],[.139,.165,.13],"head",28,16);
ellipsoid("dark",[0,1.725,.100],[.12,.105,.055],"head",24,12);
ellipsoid("visor",[0,1.735,.129],[.105,.069,.036],"head",24,12);
band("light",[-.05,1.77,.16],[.029,.008,.004],"head");
band("metal",[0,1.66,.155],[.054,.031,.03],"head");
band("dark",[0,1.665,.177],[.035,.014,.012],"head");
for(const s of [-1,1]) {
  band("metal",[s*.132,1.71,0],[.025,.045,.045],"head");
  band("accent",[s*.15,1.71,.005],[.009,.025,.025],"head");
  link("dark",[s*.135,1.66,-.02],[s*.165,1.54,-.055],.014,"head");
}

const chunks=[], views=[], accessors=[];
let bytes=0;
function accessor(data,type,componentType,components,minmax=false,target=undefined) {
  const size=componentType===5126?4:componentType===5123?2:1;
  const padding=(4-bytes%4)%4; if(padding){chunks.push(Buffer.alloc(padding));bytes+=padding;}
  const buf=Buffer.alloc(data.length*size);
  data.forEach((value,i)=>{
    if(componentType===5126)buf.writeFloatLE(value,i*size);
    else if(componentType===5123)buf.writeUInt16LE(value,i*size);
    else buf.writeUInt8(value,i);
  });
  const view=views.length;
  const spec={buffer:0,byteOffset:bytes,byteLength:buf.length};
  if(target)spec.target=target;
  views.push(spec); chunks.push(buf); bytes+=buf.length;
  const entry={bufferView:view,componentType,count:data.length/components,type};
  if(minmax) {
    const encoded=componentType===5126?data.map(Math.fround):data;
    entry.min=Array.from({length:components},(_,c)=>Math.min(...encoded.filter((_,i)=>i%components===c)));
    entry.max=Array.from({length:components},(_,c)=>Math.max(...encoded.filter((_,i)=>i%components===c)));
  }
  accessors.push(entry); return accessors.length-1;
}
const primitives=materialNames.map((name,index)=>{
  const p=parts[name];
  if(p.p.length/3>=65536)throw Error("part exceeds 16-bit indices");
  return {attributes:{
    POSITION:accessor(p.p,"VEC3",5126,3,true,34962),NORMAL:accessor(p.n,"VEC3",5126,3,false,34962),
    TEXCOORD_0:accessor(p.uv,"VEC2",5126,2,false,34962),
    JOINTS_0:accessor(p.j,"VEC4",5121,4,false,34962),WEIGHTS_0:accessor(p.w,"VEC4",5126,4,false,34962)
  },indices:accessor(p.i,"SCALAR",5123,1,false,34963),material:index};
});
const matrices=[];
for(const [, , pos] of joints) matrices.push(1,0,0,0,0,1,0,0,0,0,1,0,-pos[0],-pos[1],-pos[2],1);
const inverse=accessor(matrices,"MAT4",5126,16);
const animations=[];
function animation(name,times,tracks,translations=[],looping=true) {
  const time=accessor(times,"SCALAR",5126,1,true), samplers=[],channels=[];
  for(const [bone,axis,degrees] of tracks) {
    const output=[];
    for(const angle of degrees) {
      const r=angle*Math.PI/360, s=Math.sin(r);
      output.push(axis[0]*s,axis[1]*s,axis[2]*s,Math.cos(r));
    }
    samplers.push({input:time,output:accessor(output,"VEC4",5126,4),interpolation:"LINEAR"});
    channels.push({sampler:samplers.length-1,target:{node:J[bone],path:"rotation"}});
  }
  for(const [bone,values] of translations) {
    samplers.push({input:time,output:accessor(values.flat(),"VEC3",5126,3),interpolation:"LINEAR"});
    channels.push({sampler:samplers.length-1,target:{node:J[bone],path:"translation"}});
  }
  animations.push({name,samplers,channels,extras:{looping}});
}
animation("idle_breath", [0,.5,1,1.5,2], [
  ["spine",[1,0,0],[0,1.2,0,-1.2,0]], ["chest",[0,0,1],[0,.8,0,-.8,0]],
  ["upperarm_l",[0,0,1],[0,-1,0,1,0]], ["upperarm_r",[0,0,1],[0,1,0,-1,0]]
]);
animation("walk_in_place", [0,.25,.5,.75,1], [
  ["thigh_l",[1,0,0],[25,0,-25,0,25]], ["thigh_r",[1,0,0],[-25,0,25,0,-25]],
  ["shin_l",[1,0,0],[5,26,10,5,5]], ["shin_r",[1,0,0],[10,5,5,26,10]],
  ["upperarm_l",[1,0,0],[-18,0,18,0,-18]], ["upperarm_r",[1,0,0],[18,0,-18,0,18]],
  ["forearm_l",[1,0,0],[6,10,6,3,6]], ["forearm_r",[1,0,0],[6,3,6,10,6]]
]);
animation("run_in_place", [0,.15,.3,.45,.6], [
  ["thigh_l",[1,0,0],[32,0,-32,0,32]], ["thigh_r",[1,0,0],[-32,0,32,0,-32]],
  ["shin_l",[1,0,0],[8,35,12,8,8]], ["shin_r",[1,0,0],[12,8,8,35,12]],
  ["upperarm_l",[1,0,0],[-28,0,28,0,-28]], ["upperarm_r",[1,0,0],[28,0,-28,0,28]],
  ["forearm_l",[1,0,0],[35,35,35,35,35]], ["forearm_r",[1,0,0],[35,35,35,35,35]]
]);
const poseTracks=(count,pose)=>Object.entries(pose).map(([joint,angle])=>
  [joint,[1,0,0],Array(count).fill(angle)]);
const crouch={hips:0,spine:70,thigh_l:65,thigh_r:65,shin_l:-33,shin_r:-33,
  foot_l:-32,foot_r:-32,upperarm_l:-35,upperarm_r:-35};
const prone={hips:85,spine:0,thigh_l:-3,thigh_r:-3,shin_l:0,shin_r:0,
  foot_l:-82,foot_r:-82,upperarm_l:0,upperarm_r:0};
const hipsAt=(height,count)=>[["hips",Array.from({length:count},()=>[0,height,0])]];
animation("crouch_idle",[0,1,2],poseTracks(3,crouch),hipsAt(.672,3));
const crouchWalk=poseTracks(5,crouch).map(([name,axis,angles])=>{
  if(name==="thigh_l")angles=[65,68,65,62,65];
  if(name==="thigh_r")angles=[65,62,65,68,65];
  if(name==="shin_l")angles=[-33,-35,-33,-31,-33];
  if(name==="shin_r")angles=[-33,-31,-33,-35,-33];
  return [name,axis,angles];
});
animation("crouch_walk_in_place",[0,.3,.6,.9,1.2],crouchWalk,hipsAt(.672,5));
animation("prone_idle",[0,1,2],poseTracks(3,prone),hipsAt(.24,3));
const crawl=poseTracks(5,prone).map(([name,axis,angles])=>{
  if(name==="thigh_l")angles=[-3,-2.5,-3,-3.5,-3];
  if(name==="thigh_r")angles=[-3,-3.5,-3,-2.5,-3];
  if(name==="upperarm_l")angles=[0,-5,0,5,0];
  if(name==="upperarm_r")angles=[0,5,0,-5,0];
  return [name,axis,angles];
});
animation("prone_crawl_in_place",[0,.35,.7,1.05,1.4],crawl,hipsAt(.24,5));
const transition=(a,b)=>Object.keys(b).map(name=>[name,[1,0,0],[a[name]||0,b[name]]]);
animation("stand_to_crouch",[0,.125,.25,.375,.5],
  Object.entries(crouch).map(([name,value])=>[name,[1,0,0],[0,value*.25,value*.5,value*.75,value]]),
  [["hips",[[0,.96,0],[0,.945,0],[0,.88,0],[0,.786,0],[0,.672,0]]]],false);
animation("crouch_to_prone",[0,.65],transition(crouch,prone),
  [["hips",[[0,.672,0],[0,.24,0]]]],false);
const nodes=joints.map(([name,parent,pos])=>{
  const p=parent<0?[0,0,0]:joints[parent][2], children=[];
  joints.forEach(([,par],idx)=>{if(par===J[name])children.push(idx);});
  const node={name,translation:V.sub(pos,p)};
  if(children.length)node.children=children;
  return node;
});
nodes.push({name:"CrewMesh",mesh:0,skin:0});
const bin=Buffer.concat(chunks);
fs.writeFileSync(path.join(dir,"crew.bin"),bin);
for(const role of Object.keys(palettes)) {
  const mats=materialNames.map(name=>{
    const mat={name, pbrMetallicRoughness:{
      baseColorFactor:palettes[role][name], metallicFactor:name==="metal"?.65:name==="visor"?.20:0,
      roughnessFactor:name==="visor"?.24:name==="metal"?.42:.76
    }};
    if(name==="suit"||name==="undersuit") {
      mat.pbrMetallicRoughness.baseColorTexture={index:0};
      mat.pbrMetallicRoughness.metallicRoughnessTexture={index:1};
      mat.pbrMetallicRoughness.roughnessFactor=1;
      mat.normalTexture={index:2,scale:.4};
    }
    return mat;
  });
  const doc={
    asset:{version:"2.0",generator:"Proxima original crew generator",copyright:"Original project-authored geometry, materials, rig and animation; no third-party content."},
    scene:0,scenes:[{nodes:[0,joints.length]}],nodes,meshes:[{name:`Crew_${role}`,primitives}],
    skins:[{name:"CrewRig",inverseBindMatrices:inverse,skeleton:0,joints:joints.map((_,i)=>i)}],
    animations,materials:mats,
    images:["crew_fabric_base.png","crew_fabric_mr.png","crew_fabric_normal.png"].map(uri=>({uri})),
    textures:[0,1,2].map(source=>({source,sampler:0})),
    samplers:[{wrapS:10497,wrapT:10497,magFilter:9729,minFilter:9987}],
    buffers:[{uri:"crew.bin",byteLength:bin.length}],bufferViews:views,accessors
  };
  fs.writeFileSync(path.join(dir,`crew_${role}.gltf`),JSON.stringify(doc,null,2)+"\n");
}
const hashes={};
for(const name of ["crew.bin","crew_fabric_base.png","crew_fabric_mr.png","crew_fabric_normal.png",...Object.keys(palettes).map(r=>`crew_${r}.gltf`)])
  hashes[name]=crypto.createHash("sha256").update(fs.readFileSync(path.join(dir,name))).digest("hex");
fs.writeFileSync(path.join(dir,"source-lock.json"),JSON.stringify({
  schema:1,status:"rejected-draft-not-for-game",files:hashes
},null,2)+"\n");
console.log(`Generated ${Object.values(parts).reduce((n,p)=>n+p.p.length/3,0)} vertices and ${Object.values(parts).reduce((n,p)=>n+p.i.length/3,0)} triangles.`);
console.log(hashes);

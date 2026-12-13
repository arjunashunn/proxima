"use strict";

// Dependency-free offline orthographic sanity preview; not an Unreal render.
const fs=require("node:fs"), path=require("node:path"), zlib=require("node:zlib");
const dir=path.resolve(__dirname,"../../content/ship-art/kit");
const names=[
  "SM_Deck_300","SM_Deck_300_Service","SM_Bulkhead_300x600","SM_Bulkhead_300x600_Conduit",
  "SM_Bulkhead_300x600_Intake","SM_Overhead_300","SM_Overhead_300_Service","SM_Cover_300",
  "SM_Sign_Maintenance","SM_Sign_Transit","SM_Sign_Reclamation","SM_Luminaire_180",
  "SM_ServiceBench","SM_ServiceCart","SM_CoolantManifold","SM_ReclamationVessel",
  "SM_TransitKiosk","SM_TransitBench","SM_Cover_300x250","SM_Bulkhead_25x600"
];
const sceneMode=process.argv.includes("--scenes");
const prop=(name,x,y,z,yaw=0)=>({name,x,y,z,yaw});
const floor=[];
for(const x of [-150,150]) for(const y of [-150,150])
  floor.push(prop(x===y?"SM_Deck_300_Service":"SM_Deck_300",x,y,-50));
function background(first,second) {
  return [...floor,prop(first,-300,-150,300),prop(second,-300,150,300),
    prop("SM_Bulkhead_300x600",150,-300,300,90),prop("SM_Bulkhead_300x600_Conduit",-150,-300,300,90),
    prop("SM_Luminaire_180",0,-120,570),prop("SM_Luminaire_180",0,160,570)];
}
const scenes=[
  [...background("SM_Bulkhead_300x600_Conduit","SM_Bulkhead_300x600"),
    prop("SM_Sign_Maintenance",-270,130,450),prop("SM_CoolantManifold",-150,100,110),
    prop("SM_ServiceBench",40,165,55),prop("SM_ServiceCart",120,-70,65)],
  [...background("SM_Bulkhead_300x600","SM_Bulkhead_300x600"),
    prop("SM_Sign_Transit",-270,130,450),prop("SM_TransitKiosk",-145,100,110),
    prop("SM_TransitBench",30,-120,50),prop("SM_TransitBench",140,150,50,90)],
  [...background("SM_Bulkhead_300x600_Intake","SM_Bulkhead_300x600_Conduit"),
    prop("SM_Sign_Reclamation",-270,130,450),prop("SM_ReclamationVessel",-120,100,100),
    prop("SM_CoolantManifold",50,-80,110),prop("SM_Cover_300x250",180,150,125)]
];
const cells=sceneMode?scenes:names.map(name=>[prop(name,0,0,0)]);
const columns=sceneMode?3:4,cw=sceneMode?500:300,ch=sceneMode?500:260;
const W=columns*cw,H=Math.ceil(cells.length/columns)*ch, pixels=Buffer.alloc(W*H*4);
for(let y=0;y<H;y++) for(let x=0;x<W;x++) {
  const i=(y*W+x)*4, border=x%cw===0||y%ch===0;
  pixels[i]=border?73:29; pixels[i+1]=border?79:35; pixels[i+2]=border?82:39; pixels[i+3]=255;
}
const color={}; let material;
for(const line of fs.readFileSync(path.join(dir,"ShipKit.mtl"),"utf8").split(/\r?\n/)) {
  const [tag,...v]=line.split(/\s+/);
  if(tag==="newmtl") material=v[0];
  if(tag==="Kd") color[material]=v.map(Number);
}
const texturesDir=path.resolve(dir,"../materials");
const definitions=JSON.parse(fs.readFileSync(path.join(texturesDir,"materials.json"),"utf8")).materials;
const assignments={Hull:"Hull",Panel:"Hull",Frame:"Hull",Deck:"Deck",DeckPanel:"Deck",Grip:"Deck",
  Metal:"Metal",Fastener:"Metal",Safety:"Safety",Transit:"Transit",Reclamation:"Reclamation"};
function readTexture(name,kind) {
  const file=fs.readFileSync(path.join(texturesDir,`T_Kit_${name}_${kind}.png`));
  let at=8, width=0, height=0; const payload=[];
  while(at<file.length) {
    const length=file.readUInt32BE(at), tag=file.toString("ascii",at+4,at+8), data=file.subarray(at+8,at+8+length);
    if(tag==="IHDR"){width=data.readUInt32BE(0);height=data.readUInt32BE(4);}
    if(tag==="IDAT")payload.push(data);
    at+=length+12;
  }
  const raw=zlib.inflateSync(Buffer.concat(payload));
  return {width,height,raw};
}
const maps={};
for(const name of Object.keys(definitions))
  maps[name]={base:readTexture(name,"BaseColor"),normal:readTexture(name,"Normal"),rough:readTexture(name,"Roughness")};
function sample(image,u,v) {
  const x=Math.floor((u-Math.floor(u))*image.width)%image.width;
  const y=Math.floor((v-Math.floor(v))*image.height)%image.height;
  const i=y*(image.width*3+1)+1+x*3;
  return [image.raw[i],image.raw[i+1],image.raw[i+2]];
}
const dot=(a,b)=>a.reduce((s,n,i)=>s+n*b[i],0);
const norm=a=>{const l=Math.hypot(...a);return a.map(v=>v/l);};
const right=[Math.SQRT1_2,-Math.SQRT1_2,0];
const light=[0.35,-0.15,0.92], depth=new Float64Array(W*H); depth.fill(-Infinity);
for(let cell=0;cell<cells.length;cell++) {
  const underside=!sceneMode&&(cell===5||cell===6||cell===11);
  const up=[(underside?1:-1)/Math.sqrt(6),(underside?1:-1)/Math.sqrt(6),2/Math.sqrt(6)];
  const eye=[1/Math.sqrt(3),1/Math.sqrt(3),(underside?-1:1)/Math.sqrt(3)];
  const vertices=[], normals=[], texcoords=[], faces=[];
  for(const object of cells[cell]) {
    let mat="";
    const vertexOffset=vertices.length,uvOffset=texcoords.length,normalOffset=normals.length;
    const radians=object.yaw*Math.PI/180, cos=Math.cos(radians),sin=Math.sin(radians);
    const rotate=([x,y,z])=>[cos*x-sin*y,sin*x+cos*y,z];
    for(const line of fs.readFileSync(path.join(dir,object.name+".obj"),"utf8").split(/\r?\n/)) {
      const [tag,...v]=line.trim().split(/\s+/);
      if(tag==="v") vertices.push(rotate(v.map(Number)).map((value,i)=>value+[object.x,object.y,object.z][i]));
      else if(tag==="vn") normals.push(rotate(v.map(Number)));
      else if(tag==="vt") texcoords.push(v.map(Number));
      else if(tag==="usemtl") mat=v[0];
      else if(tag==="f") faces.push({refs:v.map(s=>s.split("/").map((n,i)=>Number(n)+[vertexOffset,uvOffset,normalOffset][i])),mat});
    }
  }
  const uv=vertices.map(v=>[dot(v,right),dot(v,up),dot(v,eye)]);
  const min=[0,1].map(i=>Math.min(...uv.map(v=>v[i]))), max=[0,1].map(i=>Math.max(...uv.map(v=>v[i])));
  const scale=Math.min((cw-42)/(max[0]-min[0]),(ch-42)/(max[1]-min[1]));
  const cx=(cell%columns)*cw+cw/2, cy=Math.floor(cell/columns)*ch+ch/2;
  const points=uv.map(([u,v,z])=>[cx+(u-(min[0]+max[0])/2)*scale,cy-(v-(min[1]+max[1])/2)*scale,z]);
  for(const f of faces) {
    const n=normals[f.refs[0][2]-1];
    if(dot(n,eye)<=0) continue;
    const [a,b,c]=f.refs.map(([i])=>points[i-1]);
    const [va,vb,vc]=f.refs.map(([i])=>vertices[i-1]);
    const [ta,tb,tc]=f.refs.map(([,i])=>texcoords[i-1]);
    const du1=tb[0]-ta[0],dv1=tb[1]-ta[1],du2=tc[0]-ta[0],dv2=tc[1]-ta[1];
    const determinant=du1*dv2-du2*dv1;
    const e1=vb.map((x,i)=>x-va[i]),e2=vc.map((x,i)=>x-va[i]);
    const tangent=norm(e1.map((x,i)=>(x*dv2-e2[i]*dv1)/determinant));
    const bitangent=norm(e1.map((x,i)=>(e2[i]*du1-x*du2)/determinant));
    const area=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);
    if(Math.abs(area)<1e-8) continue;
    const x0=Math.max((cell%columns)*cw+1,Math.floor(Math.min(a[0],b[0],c[0])));
    const x1=Math.min((cell%columns+1)*cw-1,Math.ceil(Math.max(a[0],b[0],c[0])));
    const y0=Math.max(Math.floor(cell/columns)*ch+1,Math.floor(Math.min(a[1],b[1],c[1])));
    const y1=Math.min((Math.floor(cell/columns)+1)*ch-1,Math.ceil(Math.max(a[1],b[1],c[1])));
    for(let y=y0;y<=y1;y++) for(let x=x0;x<=x1;x++) {
      const px=x+0.5,py=y+0.5;
      const w1=((px-a[0])*(c[1]-a[1])-(py-a[1])*(c[0]-a[0]))/area;
      const w2=((b[0]-a[0])*(py-a[1])-(b[1]-a[1])*(px-a[0]))/area;
      const w0=1-w1-w2;
      if(w0<0||w1<0||w2<0) continue;
      const z=w0*a[2]+w1*b[2]+w2*c[2], index=y*W+x;
      if(z<=depth[index]) continue;
      let faceNormal=n, albedo=(color[f.mat]||[0.5,0.5,0.5]).map(v=>v*255),roughness=0.7;
      const family=assignments[f.mat];
      if(family) {
        const u=w0*ta[0]+w1*tb[0]+w2*tc[0],v=w0*ta[1]+w1*tb[1]+w2*tc[1];
        const texture=maps[family], albedoMap=sample(texture.base,u,v), normalMap=sample(texture.normal,u,v);
        roughness=sample(texture.rough,u,v)[0]/255;
        const sourceBase=definitions[family].base;
        albedo=albedoMap.map((value,i)=>value*((color[f.mat]||[0.5,0.5,0.5])[i]*255/sourceBase[i]));
        const local=normalMap.map(n=>n/127.5-1);
        faceNormal=norm(n.map((v,i)=>tangent[i]*local[0]+bitangent[i]*local[1]+v*local[2]));
      }
      const shade=0.43+0.57*Math.max(0,dot(faceNormal,light));
      const fakeHighlight=Math.pow(Math.max(0,dot(faceNormal,light)),8)*(1-roughness)*12;
      const rgb=albedo.map(v=>Math.round(Math.min(255,v*shade+fakeHighlight)));
      depth[index]=z; const i=index*4; pixels[i]=rgb[0]; pixels[i+1]=rgb[1]; pixels[i+2]=rgb[2];
    }
  }
}
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++) c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return (c^0xffffffff)>>>0;};
function chunk(type,data) {const t=Buffer.from(type),len=Buffer.alloc(4),check=Buffer.alloc(4);len.writeUInt32BE(data.length);check.writeUInt32BE(crc(Buffer.concat([t,data])));return Buffer.concat([len,t,data,check]);}
const header=Buffer.alloc(13); header.writeUInt32BE(W,0);header.writeUInt32BE(H,4);header[8]=8;header[9]=6;
const raw=Buffer.alloc((W*4+1)*H);
for(let y=0;y<H;y++) pixels.copy(raw,y*(W*4+1)+1,y*W*4,(y+1)*W*4);
const out=Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",header),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]);
const output=sceneMode?"scene-preview.png":"preview.png";
fs.writeFileSync(path.join(dir,output),out);
console.log(`Wrote ${output}; not an actual map, Unreal render, PBR render or art approval.`);

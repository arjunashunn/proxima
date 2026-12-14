"use strict";
// Orthographic CPU sketch of the actual weighted source; not an Unreal/PBR render.
const fs=require("node:fs"),path=require("node:path"),zlib=require("node:zlib");
const {dir,load,pose,png}=require("./crew-gltf");
const fabric=png("crew_fabric_base.png");
const stances=process.argv.includes("--stances");
const W=1440,H=650,CW=480,pixels=Buffer.alloc(W*H*4),depth=new Float64Array(W*H);
depth.fill(-Infinity);
for(let y=0;y<H;y++)for(let x=0;x<W;x++){
  const i=(y*W+x)*4, border=x%CW===0||y===0;
  pixels[i]=border?74:25;pixels[i+1]=border?86:34;pixels[i+2]=border?90:39;pixels[i+3]=255;
}
const dot=(a,b)=>a.reduce((s,v,i)=>s+v*b[i],0), norm=a=>{const n=Math.hypot(...a);return a.map(v=>v/n);};
const cross=(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]];
const views=stances?[
  {role:"player",eye:[.8,.15,.8],animation:"crouch_idle",time:0},
  {role:"player",eye:[1,.25,.45],animation:"prone_idle",time:0},
  {role:"player",eye:[1,.25,.45],animation:"prone_crawl_in_place",time:.35}
]:[
  {role:"civilian",eye:[0,0,1],animation:null,time:0},
  {role:"security",eye:[.65,.05,1],animation:"idle_breath",time:.5},
  {role:"player",eye:[-.7,.04,1],animation:"walk_in_place",time:.25}
];
const light=norm([-.35,.75,1]);
for(let cell=0;cell<views.length;cell++){
  const view=views[cell], model=load(view.role), eye=norm(view.eye), right=norm(cross([0,1,0],eye)), up=norm(cross(eye,right));
  const prims=pose(model,view.animation,view.time);
  for(const p of prims) {
    const material=model.doc.materials[p.material];
    const color=material.pbrMetallicRoughness.baseColorFactor.slice(0,3)
      .map(x=>Math.round(255*(x<=.0031308?12.92*x:1.055*Math.pow(x,1/2.4)-.055)));
    const scale=stances?210:285;
    const projected=p.points.map(v=>[cell*CW+CW/2+dot(v,right)*scale, H-55-dot(v,up)*scale,dot(v,eye)]);
    for(let i=0;i<p.indices.length;i+=3){
      const ids=p.indices.slice(i,i+3),[a,b,c]=ids.map(j=>projected[j]);
      const area=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);
      if(Math.abs(area)<1e-8)continue;
      const n=norm(ids.reduce((s,j)=>s.map((v,k)=>v+p.normals[j][k]),[0,0,0]));
      if(dot(n,eye)<=0)continue;
      const x0=Math.max(cell*CW+1,Math.floor(Math.min(a[0],b[0],c[0]))),x1=Math.min((cell+1)*CW-1,Math.ceil(Math.max(a[0],b[0],c[0])));
      const y0=Math.max(1,Math.floor(Math.min(a[1],b[1],c[1]))),y1=Math.min(H-1,Math.ceil(Math.max(a[1],b[1],c[1])));
      for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
        const px=x+.5,py=y+.5;
        const w1=((px-a[0])*(c[1]-a[1])-(py-a[1])*(c[0]-a[0]))/area;
        const w2=((b[0]-a[0])*(py-a[1])-(b[1]-a[1])*(px-a[0]))/area,w0=1-w1-w2;
        if(w0<0||w1<0||w2<0)continue;
        const z=w0*a[2]+w1*b[2]+w2*c[2],at=y*W+x;
        if(z<=depth[at])continue;
        depth[at]=z;
        const smooth=norm(p.normals[ids[0]].map((v,k)=>
          w0*v+w1*p.normals[ids[1]][k]+w2*p.normals[ids[2]][k]));
        const shade=.34+.66*Math.max(0,dot(smooth,light));
        let texture=1;
        if(material.pbrMetallicRoughness.baseColorTexture) {
          const uv=p.uv[ids[0]].map((v,k)=>w0*v+w1*p.uv[ids[1]][k]+w2*p.uv[ids[2]][k]);
          const tx=Math.floor((uv[0]-Math.floor(uv[0]))*fabric.width),
                ty=Math.floor((uv[1]-Math.floor(uv[1]))*fabric.height);
          texture=fabric.raw[ty*(fabric.width*3+1)+1+tx*3]/255;
        }
        for(let k=0;k<3;k++)pixels[at*4+k]=Math.round(color[k]*shade*texture);
      }
    }
  }
}
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function chunk(type,data){const t=Buffer.from(type),len=Buffer.alloc(4),check=Buffer.alloc(4);len.writeUInt32BE(data.length);check.writeUInt32BE(crc(Buffer.concat([t,data])));return Buffer.concat([len,t,data,check]);}
const header=Buffer.alloc(13);header.writeUInt32BE(W,0);header.writeUInt32BE(H,4);header[8]=8;header[9]=6;
const raw=Buffer.alloc((W*4+1)*H);
for(let y=0;y<H;y++)pixels.copy(raw,y*(W*4+1)+1,y*W*4,(y+1)*W*4);
const name=stances?"preview-stances.png":"preview.png";
fs.writeFileSync(path.join(dir,name),Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",header),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]));
console.log(`Wrote ${name}; source software preview, not Unreal or PBR.`);

"use strict";
// CPU sketch of the rejected target only; this is not an Unreal render.
const fs=require("node:fs"),path=require("node:path"),zlib=require("node:zlib");
const {pose,read,png}=require("./crew-gltf");
const root=fs.realpathSync(path.resolve(__dirname,"../../content/ship-art/characters"));
const dir=fs.realpathSync(path.resolve(process.argv[2]||path.join(root,"accad-crew-retarget-v1")));
if(path.dirname(dir)!==root)throw Error("Input must be a direct child of the character source directory");
const floorGuide=process.argv.includes("--floor-guide");
const output=path.join(dir,floorGuide?"retarget-floor-preview.png":"retarget-preview.png");
if(fs.existsSync(output))throw Error("Refusing to overwrite preview");
const doc=JSON.parse(fs.readFileSync(path.join(dir,"retargeted.gltf"),"utf8"));
const model={doc,buffer:fs.readFileSync(path.join(dir,doc.buffers[0].uri))};
const fabric=png("crew_fabric_base.png",{root:dir});
const width=1440,height=1000,cellW=480,cellH=500;
const pixels=Buffer.alloc(width*height*4),depth=new Float64Array(width*height);
depth.fill(-Infinity);
for(let y=0;y<height;y++)for(let x=0;x<width;x++){
  const i=(y*width+x)*4,border=x%cellW===0||y%cellH===0;
  pixels[i]=border?74:25;pixels[i+1]=border?86:34;pixels[i+2]=border?90:39;pixels[i+3]=255;
}
const dot=(a,b)=>a.reduce((s,v,i)=>s+v*b[i],0),norm=a=>{const n=Math.hypot(...a);return a.map(v=>v/n);};
const cross=(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]];
const views=[
  ["crouch_transition",.7],["crouch_to_lying",.5],["lying_transition",.9],
  ["crawl_forward_loop",.3],["crawl_forward_loop",.8],["crawl_backward_loop",.5]
];
const eye=norm([.8,.22,.8]),right=norm(cross([0,1,0],eye)),up=norm(cross(eye,right)),light=norm([-.35,.75,1]);
if(floorGuide)for(let cell=0;cell<views.length;cell++){
  const left=(cell%3)*cellW,top=Math.floor(cell/3)*cellH;
  const project=v=>[left+cellW/2+dot(v,right)*210,top+cellH-45-dot(v,up)*210];
  for(let step=-4;step<=4;step++)for(let axis=0;axis<2;axis++){
    const n=step*.25,a=axis?[n,0,-1]:[-1,0,n],b=axis?[n,0,1]:[1,0,n];
    const [x0,y0]=project(a),[x1,y1]=project(b),count=Math.ceil(Math.hypot(x1-x0,y1-y0));
    for(let i=0;i<=count;i++){
      const x=Math.round(x0+(x1-x0)*i/count),y=Math.round(y0+(y1-y0)*i/count);
      if(x<=left||x>=left+cellW||y<=top||y>=top+cellH)continue;
      const at=(y*width+x)*4;pixels[at]=56;pixels[at+1]=85;pixels[at+2]=86;
    }
  }
}
for(let cell=0;cell<views.length;cell++){
  const [name,fraction]=views[cell],anim=doc.animations.find(a=>a.name===name);
  if(!anim)throw Error(`Missing ${name}`);
  const times=read(model,anim.samplers[0].input),time=times.at(-1)[0]*fraction;
  const left=(cell%3)*cellW,top=Math.floor(cell/3)*cellH;
  for(const p of pose(model,name,time)){
    const material=doc.materials[p.material];
    const color=material.pbrMetallicRoughness.baseColorFactor.slice(0,3)
      .map(x=>Math.round(255*(x<=.0031308?12.92*x:1.055*Math.pow(x,1/2.4)-.055)));
    const projected=p.points.map(v=>[left+cellW/2+dot(v,right)*210,top+cellH-45-dot(v,up)*210,dot(v,eye)]);
    for(let i=0;i<p.indices.length;i+=3){
      const ids=p.indices.slice(i,i+3),[a,b,c]=ids.map(j=>projected[j]);
      const area=(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]);
      if(Math.abs(area)<1e-8)continue;
      const normal=norm(ids.reduce((s,j)=>s.map((v,k)=>v+p.normals[j][k]),[0,0,0]));
      if(dot(normal,eye)<=0)continue;
      const x0=Math.max(left+1,Math.floor(Math.min(a[0],b[0],c[0]))),x1=Math.min(left+cellW-1,Math.ceil(Math.max(a[0],b[0],c[0])));
      const y0=Math.max(top+1,Math.floor(Math.min(a[1],b[1],c[1]))),y1=Math.min(top+cellH-1,Math.ceil(Math.max(a[1],b[1],c[1])));
      for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
        const px=x+.5,py=y+.5,w1=((px-a[0])*(c[1]-a[1])-(py-a[1])*(c[0]-a[0]))/area;
        const w2=((b[0]-a[0])*(py-a[1])-(b[1]-a[1])*(px-a[0]))/area,w0=1-w1-w2;
        if(w0<0||w1<0||w2<0)continue;
        const z=w0*a[2]+w1*b[2]+w2*c[2],at=y*width+x;
        if(z<=depth[at])continue;
        depth[at]=z;
        const smooth=norm(p.normals[ids[0]].map((v,k)=>w0*v+w1*p.normals[ids[1]][k]+w2*p.normals[ids[2]][k]));
        let texture=1;
        if(material.pbrMetallicRoughness.baseColorTexture){
          const uv=p.uv[ids[0]].map((v,k)=>w0*v+w1*p.uv[ids[1]][k]+w2*p.uv[ids[2]][k]);
          const tx=Math.floor((uv[0]-Math.floor(uv[0]))*fabric.width),ty=Math.floor((uv[1]-Math.floor(uv[1]))*fabric.height);
          texture=fabric.raw[ty*(fabric.width*3+1)+1+tx*3]/255;
        }
        const shade=.34+.66*Math.max(0,dot(smooth,light));
        for(let k=0;k<3;k++)pixels[at*4+k]=Math.round(color[k]*shade*texture);
      }
    }
  }
}
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return(c>>>0);});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function chunk(type,data){const t=Buffer.from(type),len=Buffer.alloc(4),check=Buffer.alloc(4);len.writeUInt32BE(data.length);check.writeUInt32BE(crc(Buffer.concat([t,data])));return Buffer.concat([len,t,data,check]);}
const header=Buffer.alloc(13);header.writeUInt32BE(width,0);header.writeUInt32BE(height,4);header[8]=8;header[9]=6;
const raw=Buffer.alloc((width*4+1)*height);
for(let y=0;y<height;y++)pixels.copy(raw,y*(width*4+1)+1,y*width*4,(y+1)*width*4);
fs.writeFileSync(output,Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",header),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]));
console.log("Wrote offline rejected-target pose samples; not an Unreal render or quality approval.");

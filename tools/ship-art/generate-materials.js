"use strict";

// Original procedural texture studies, not copied from third-party imagery.
const fs=require("node:fs"),path=require("node:path"),zlib=require("node:zlib");
const dir=path.resolve(__dirname,"../../content/ship-art/materials");
fs.mkdirSync(dir,{recursive:true});
const size=512;
const materials={
  Hull:{base:[99,108,105],roughness:0.66,metallic:0,seed:11},
  Deck:{base:[67,75,76],roughness:0.74,metallic:0,seed:23},
  Safety:{base:[166,105,34],roughness:0.58,metallic:0,seed:37},
  Transit:{base:[35,91,104],roughness:0.61,metallic:0,seed:41},
  Reclamation:{base:[59,100,68],roughness:0.67,metallic:0,seed:53},
  Metal:{base:[142,145,145],roughness:0.4,metallic:1,seed:71}
};
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function chunk(type,data) {const tag=Buffer.from(type),len=Buffer.alloc(4),check=Buffer.alloc(4);len.writeUInt32BE(data.length);check.writeUInt32BE(crc(Buffer.concat([tag,data])));return Buffer.concat([len,tag,data,check]);}
function png(name,pixels) {
  const head=Buffer.alloc(13);head.writeUInt32BE(size,0);head.writeUInt32BE(size,4);head[8]=8;head[9]=2;
  const raw=Buffer.alloc((size*3+1)*size);
  for(let y=0;y<size;y++) pixels.copy(raw,y*(size*3+1)+1,y*size*3,(y+1)*size*3);
  const bytes=Buffer.concat([Buffer.from([137,80,78,71,13,10,26,10]),chunk("IHDR",head),chunk("IDAT",zlib.deflateSync(raw)),chunk("IEND",Buffer.alloc(0))]);
  fs.writeFileSync(path.join(dir,name),bytes);
}
const clamp=n=>Math.max(0,Math.min(255,Math.round(n)));
const smooth=t=>t*t*(3-2*t);
function hash(x,y,seed) {
  let v=Math.imul((x+8)%8+1,374761393)^Math.imul((y+8)%8+1,668265263)^seed;
  v=Math.imul(v^(v>>>13),1274126177); return ((v^(v>>>16))>>>0)/4294967295;
}
function noise(x,y,seed) {
  x=((x%size)+size)%size/(size/8); y=((y%size)+size)%size/(size/8);
  const ix=Math.floor(x),iy=Math.floor(y),fx=smooth(x-ix),fy=smooth(y-iy);
  const a=hash(ix,iy,seed)*(1-fx)+hash(ix+1,iy,seed)*fx;
  const b=hash(ix,iy+1,seed)*(1-fx)+hash(ix+1,iy+1,seed)*fx;
  return a*(1-fy)+b*fy;
}
function height(x,y,seed) {
  const grain=Math.sin(2*Math.PI*(x*96+y*3)/size);
  return (noise(x,y,seed)-0.5)*0.32+grain*0.012;
}
for(const [name,settings] of Object.entries(materials)) {
  const base=Buffer.alloc(size*size*3),rough=Buffer.alloc(base.length),normal=Buffer.alloc(base.length),packed=Buffer.alloc(base.length);
  for(let y=0;y<size;y++) for(let x=0;x<size;x++) {
    const index=(y*size+x)*3,n=noise(x,y,settings.seed);
    const scratches=Math.pow(Math.max(0,Math.sin(2*Math.PI*(x*5+y*17)/size)),36)*Math.max(0,(noise(x,y,settings.seed+101)-0.4)*1.5);
    const tone=0.91+0.18*n+0.018*Math.sin(2*Math.PI*(x+y)/size)+0.055*scratches;
    for(let i=0;i<3;i++) base[index+i]=clamp(settings.base[i]*tone);
    const r=clamp(255*(settings.roughness+(n-0.5)*0.08+0.04*scratches)); rough.fill(r,index,index+3);
    packed[index]=255; packed[index+1]=r; packed[index+2]=settings.metallic*255;
    const dx=(height(x+1,y,settings.seed)-height(x-1,y,settings.seed))*size/200;
    const dy=(height(x,y+1,settings.seed)-height(x,y-1,settings.seed))*size/200;
    const length=Math.hypot(dx,dy,1);
    normal[index]=clamp(127.5*(1-dx/length));
    normal[index+1]=clamp(127.5*(1-dy/length));
    normal[index+2]=clamp(127.5*(1+1/length));
  }
  png(`T_Kit_${name}_BaseColor.png`,base);
  png(`T_Kit_${name}_Roughness.png`,rough);
  png(`T_Kit_${name}_Normal.png`,normal);
  png(`T_Kit_${name}_MetallicRoughness.png`,packed);
}
fs.writeFileSync(path.join(dir,"materials.json"),JSON.stringify({
  status:"draft",size:[size,size],encoding:{
    BaseColor:"sRGB RGB",Roughness:"linear RGB (same value in R,G,B)",Normal:"linear RGB tangent normal; verify green-channel convention in Unreal",
    MetallicRoughness:"linear RGB: R=1, G=roughness, B=metallic (glTF 2.0)"
  },materials
},null,2)+"\n");
console.log(`Wrote ${Object.keys(materials).length} original material-study texture sets to ${dir}`);

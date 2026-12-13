"use strict";
const fs=require("node:fs"),path=require("node:path"),zlib=require("node:zlib"),assert=require("node:assert/strict");
const dir=path.resolve(__dirname,"../../content/ship-art/materials");
const meta=JSON.parse(fs.readFileSync(path.join(dir,"materials.json"),"utf8"));
assert.deepEqual(meta.size,[512,512]);
assert.match(meta.encoding.BaseColor,/sRGB/);
assert.match(meta.encoding.Roughness,/linear/);
assert.match(meta.encoding.Normal,/linear/);
const table=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=table[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function read(file) {
  const b=fs.readFileSync(file);
  assert(b.subarray(0,8).equals(Buffer.from([137,80,78,71,13,10,26,10])));
  let at=8,header=null,end=false;const chunks=[];
  while(at<b.length) {
    const len=b.readUInt32BE(at),tag=b.toString("ascii",at+4,at+8),data=b.subarray(at+8,at+8+len);
    assert.equal(b.readUInt32BE(at+8+len),crc(b.subarray(at+4,at+8+len)),`${file} CRC`);
    if(tag==="IHDR") header=data;
    if(tag==="IDAT") chunks.push(data);
    if(tag==="IEND") end=true;
    at+=len+12;
  }
  assert(end&&header&&chunks.length);
  const w=header.readUInt32BE(0),h=header.readUInt32BE(4);
  assert.deepEqual([w,h,header[8],header[9]],[512,512,8,2]);
  const data=zlib.inflateSync(Buffer.concat(chunks));
  assert.equal(data.length,(w*3+1)*h);
  for(let y=0;y<h;y++) assert.equal(data[y*(w*3+1)],0,"unexpected PNG filter");
  return {w,h,data,pixel:(x,y)=>data.subarray(y*(w*3+1)+1+x*3,y*(w*3+1)+1+x*3+3)};
}
for(const name of Object.keys(meta.materials)) {
  const definition=meta.materials[name];
  assert(definition.metallic===0||definition.metallic===1,`${name}: mixed base metallic`);
  assert(definition.roughness>=0.25&&definition.roughness<=0.9,`${name}: out-of-study roughness`);
  assert(definition.base.every(x=>Number.isInteger(x)&&x>=0&&x<=255),`${name}: invalid base color`);
  for(const kind of ["BaseColor","Roughness","Normal"]) {
    const image=read(path.join(dir,`T_Kit_${name}_${kind}.png`));
    let min=255,max=0,maxSeam=0;
    for(let y=0;y<image.h;y++) for(let x=0;x<image.w;x++) {
      const p=image.pixel(x,y); min=Math.min(min,p[0]);max=Math.max(max,p[0]);
      if(kind==="Roughness") assert(p[0]===p[1]&&p[1]===p[2]);
      if(kind==="Normal") {
        const n=[p[0]/127.5-1,p[1]/127.5-1,p[2]/127.5-1];
        assert(Math.abs(Math.hypot(...n)-1)<0.02);
      }
    }
    for(let i=0;i<image.w;i++) for(let c=0;c<3;c++) {
      maxSeam=Math.max(maxSeam,Math.abs(image.pixel(0,i)[c]-image.pixel(image.w-1,i)[c]),
        Math.abs(image.pixel(i,0)[c]-image.pixel(i,image.h-1)[c]));
    }
    assert(max>min,`${name} ${kind}: no variation`);
    assert(maxSeam<=12,`${name} ${kind}: edge jump ${maxSeam}`);
    console.log(`${name} ${kind}: 512px RGB, valid CRC, variation and edge continuity (max ${maxSeam})`);
  }
  const mr=read(path.join(dir,`T_Kit_${name}_MetallicRoughness.png`));
  const rough=read(path.join(dir,`T_Kit_${name}_Roughness.png`));
  for(let y=0;y<mr.h;y++) for(let x=0;x<mr.w;x++) {
    const p=mr.pixel(x,y);
    assert.equal(p[0],255,`${name}: unused packed red`);
    assert.equal(p[1],rough.pixel(x,y)[0],`${name}: packed roughness`);
    assert.equal(p[2],definition.metallic*255,`${name}: packed metallic`);
  }
  console.log(`${name} packed metallic-roughness channels pass`);
}
console.log("Offline texture checks only; PBR values, shading and Unreal import are unverified.");

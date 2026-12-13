"use strict";
const fs=require("node:fs"), path=require("node:path"), zlib=require("node:zlib"), assert=require("node:assert/strict");
const dir=path.resolve(__dirname,"../../content/ship-art/characters/original-crew");
const crcTable=Array.from({length:256},(_,i)=>{let c=i;for(let j=0;j<8;j++)c=c&1?0xedb88320^(c>>>1):c>>>1;return c>>>0;});
const crc=buf=>{let c=0xffffffff;for(const b of buf)c=crcTable[(c^b)&255]^(c>>>8);return(c^0xffffffff)>>>0;};
function png(name, options) {
  const root=options?.root||dir;
  const file=fs.readFileSync(path.join(root,name)), data=[]; let at=8, width=0,height=0,end=false;
  assert(file.subarray(0,8).equals(Buffer.from([137,80,78,71,13,10,26,10])));
  while(at<file.length) {
    const length=file.readUInt32BE(at), type=file.toString("ascii",at+4,at+8), body=file.subarray(at+8,at+8+length);
    assert.equal(file.readUInt32BE(at+8+length),crc(file.subarray(at+4,at+8+length)));
    if(type==="IHDR"){width=body.readUInt32BE(0);height=body.readUInt32BE(4);assert(body[8]===8&&body[9]===2);}
    if(type==="IDAT")data.push(body);
    if(type==="IEND")end=true;
    at+=12+length;
  }
  assert(end&&width===256&&height===256);
  const raw=zlib.inflateSync(Buffer.concat(data)); assert.equal(raw.length,(width*3+1)*height);
  for(let y=0;y<height;y++)assert.equal(raw[y*(width*3+1)],0);
  return {width,height,raw};
}
function load(role) {
  const file=path.join(dir,`crew_${role}.gltf`), doc=JSON.parse(fs.readFileSync(file,"utf8"));
  const buffer=fs.readFileSync(path.join(dir,doc.buffers[0].uri));
  assert.equal(buffer.length,doc.buffers[0].byteLength);
  return {doc,buffer};
}
const widths={SCALAR:1,VEC2:2,VEC3:3,VEC4:4,MAT4:16};
const types={5121:[1,"readUInt8"],5123:[2,"readUInt16LE"],5126:[4,"readFloatLE"]};
function read(model,index) {
  if(model._accessors && model._accessors[index])return model._accessors[index];
  const {doc,buffer}=model, a=doc.accessors[index], view=doc.bufferViews[a.bufferView];
  assert(a && view && types[a.componentType] && widths[a.type]);
  const [size,method]=types[a.componentType], n=widths[a.type], offset=(view.byteOffset||0)+(a.byteOffset||0);
  const stride=view.byteStride||size*n, end=offset+(a.count-1)*stride+size*n;
  assert(view.buffer===0 && offset>=0 && end<=(view.byteOffset||0)+view.byteLength && end<=buffer.length);
  const result=Array.from({length:a.count},(_,i)=>Array.from({length:n},(_,k)=>buffer[method](offset+i*stride+k*size)));
  if(!model._accessors)model._accessors=[];
  model._accessors[index]=result;
  return result;
}
const add=(a,b)=>a.map((v,i)=>v+b[i]), sub=(a,b)=>a.map((v,i)=>v-b[i]);
const mul=(a,b)=>a.map(v=>v*b);
function qmul(a,b) { return [
  a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
  a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
  a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
  a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]
]; }
function rotate(q,v) {
  const r=qmul(qmul(q,[...v,0]),[-q[0],-q[1],-q[2],q[3]]);
  return r.slice(0,3);
}
function pose(model, animationName=null, time=0) {
  const {doc}=model, skin=doc.skins[0], rotations={}, translations={};
  if(animationName) {
    const anim=doc.animations.find(a=>a.name===animationName);
    assert(anim);
    for(const channel of anim.channels) {
      const sampler=anim.samplers[channel.sampler], times=read(model,sampler.input).map(t=>t[0]), values=read(model,sampler.output);
      let i=times.findIndex((t,k)=>k<times.length-1 && time>=t && time<=times[k+1]);
      if(i<0)i=time<=times[0]?0:times.length-2;
      const t=Math.max(0,Math.min(1,(time-times[i])/(times[i+1]-times[i])));
      let b=values[i+1], a=values[i];
      if(channel.target.path==="translation") {
        translations[channel.target.node]=a.map((v,k)=>v*(1-t)+b[k]*t);
        continue;
      }
      assert.equal(channel.target.path,"rotation");
      let cosine=a.reduce((s,v,k)=>s+v*b[k],0);
      if(cosine<0){b=b.map(v=>-v);cosine=-cosine;}
      cosine=Math.min(1,cosine);
      const angle=Math.acos(cosine), sin=Math.sin(angle);
      const wa=sin<1e-6?1-t:Math.sin((1-t)*angle)/sin;
      const wb=sin<1e-6?t:Math.sin(t*angle)/sin;
      const q=a.map((v,k)=>v*wa+b[k]*wb), len=Math.hypot(...q);
      rotations[channel.target.node]=q.map(v=>v/len);
    }
  }
  const parent={};
  for(let i=0;i<doc.nodes.length;i++)for(const child of doc.nodes[i].children||[])parent[child]=i;
  const global=[], bind=[];
  function get(i) {
    if(global[i])return global[i];
    const node=doc.nodes[i], p=parent[i]===undefined?null:get(parent[i]), q=rotations[i]||[0,0,0,1];
    const translation=translations[i]||node.translation||[0,0,0];
    global[i]=p?{p:add(p.p,rotate(p.q,translation)),q:qmul(p.q,q)}:{p:translation,q};
    return global[i];
  }
  function getBind(i) {
    if(bind[i])return bind[i];
    const p=parent[i]===undefined?[0,0,0]:getBind(parent[i]);
    bind[i]=add(p,doc.nodes[i].translation||[0,0,0]); return bind[i];
  }
  for(const node of skin.joints) {get(node);getBind(node);}
  return doc.meshes[0].primitives.map(primitive=>{
    const pos=read(model,primitive.attributes.POSITION), normals=read(model,primitive.attributes.NORMAL);
    const ids=read(model,primitive.attributes.JOINTS_0), weights=read(model,primitive.attributes.WEIGHTS_0);
    const points=pos.map((v,i)=>ids[i].reduce((out,j,k)=>{
      const node=skin.joints[j], w=weights[i][k];
      return add(out,mul(add(global[node].p,rotate(global[node].q,sub(v,bind[node]))),w));
    },[0,0,0]));
    const ns=normals.map((v,i)=>ids[i].reduce((out,j,k)=>add(out,mul(rotate(global[skin.joints[j]].q,v),weights[i][k])),[0,0,0]));
    return {points,normals:ns,uv:read(model,primitive.attributes.TEXCOORD_0),indices:read(model,primitive.indices).map(x=>x[0]),material:primitive.material};
  });
}
module.exports={dir,load,read,pose,png};

"use strict";
const {test}=require("node:test"),assert=require("node:assert/strict"),fs=require("node:fs"),path=require("node:path");
const {read,pose}=require("./crew-gltf");
const dir=path.resolve(__dirname,"../../content/ship-art/characters/accad-crew-retarget-v1");
const doc=JSON.parse(fs.readFileSync(path.join(dir,"retargeted.gltf"),"utf8"));
const model={doc,buffer:fs.readFileSync(path.join(dir,doc.buffers[0].uri))};

test("retarget data is finite and the loop seam matches",()=>{
  assert.equal(model.buffer.length,doc.buffers[0].byteLength);
  assert.match(doc.asset.copyright,/ACCAD.*CC BY 3\.0/);
  for(const anim of doc.animations)for(const channel of anim.channels){
    const sampler=anim.samplers[channel.sampler],times=read(model,sampler.input),values=read(model,sampler.output);
    assert.equal(times.length,values.length);
    for(let i=0;i<times.length;i++){
      assert(Number.isFinite(times[i][0])&&(i===0||times[i][0]>times[i-1][0]));
      assert(values[i].every(Number.isFinite));
      if(channel.target.path==="rotation")assert(Math.abs(Math.hypot(...values[i])-1)<1e-5);
    }
    if(anim.extras.looping){
      if(channel.target.path==="rotation")
        assert(Math.abs(values[0].reduce((s,v,i)=>s+v*values.at(-1)[i],0))>1-1e-5);
      else assert(values[0].every((v,i)=>Math.abs(v-values.at(-1)[i])<1e-6));
    }
  }
});

test("rejected target can be CPU-skinned at motion samples",()=>{
  const animation=doc.animations.find(a=>a.name==="crawl_forward_loop");
  const times=read(model,animation.samplers[0].input),last=times.at(-1)[0];
  for(const t of [0,last*.5,last]){
    const primitives=pose(model,animation.name,t);
    assert(primitives.length>0&&primitives.every(p=>p.points.every(point=>point.every(Number.isFinite))));
  }
});

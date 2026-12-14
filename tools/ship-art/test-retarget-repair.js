"use strict";
const {test}=require("node:test"),assert=require("node:assert/strict"),fs=require("node:fs"),path=require("node:path");
const {read,pose}=require("./crew-gltf");
const dir=path.resolve(__dirname,"../../content/ship-art/characters/accad-crew-retarget-v2");
const doc=JSON.parse(fs.readFileSync(path.join(dir,"retargeted.gltf"),"utf8"));
const model={doc,buffer:fs.readFileSync(path.join(dir,doc.buffers[0].uri))};
const diagnostics=JSON.parse(fs.readFileSync(path.join(dir,"repair-diagnostics.json"),"utf8"));

test("saved looping curves have matching positions and zero vector velocity at the seam",()=>{
  for(const anim of doc.animations.filter(a=>a.extras.looping))for(const channel of anim.channels){
    const values=read(model,anim.samplers[channel.sampler].output),n=values.length;
    for(let k=0;k<values[0].length;k++){
      assert.equal(values[0][k],values[1][k],`${anim.name} first velocity`);
      assert.equal(values[0][k],values[n-2][k],`${anim.name} final velocity`);
      assert.equal(values[0][k],values[n-1][k],`${anim.name} seam`);
    }
  }
});

test("actual saved, CPU-skinned vertices meet the sampled floor margin",()=>{
  for(const anim of doc.animations){
    const times=read(model,anim.samplers[0].input),end=times.at(-1)[0];
    assert(diagnostics.clips[anim.name].minimum_mesh_y_after_m>=.002-1e-6);
    for(const time of [0,end/4,end/2,3*end/4,end]){
      const points=pose(model,anim.name,time).flatMap(p=>p.points);
      const min=points.reduce((m,p)=>Math.min(m,p[1]),Infinity);
      assert(min>=.0019,`${anim.name} at ${time}: ${min}`);
    }
  }
});

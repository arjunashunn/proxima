"use strict";
// Sparse CPU-skinned floor proxies; these do not prove physical contact.
const fs=require("node:fs"),path=require("node:path"),{pose,read}=require("./crew-gltf");
const root=fs.realpathSync(path.resolve(__dirname,"../../content/ship-art/characters"));
const dir=fs.realpathSync(path.resolve(process.argv[2]||path.join(root,"accad-crew-retarget-v1")));
if(path.dirname(dir)!==root)throw Error("Input must be a direct child of the character source directory");
const output=path.join(dir,"skin-diagnostics.json");
if(fs.existsSync(output))throw Error("Refusing to overwrite diagnostics");
const doc=JSON.parse(fs.readFileSync(path.join(dir,"retargeted.gltf"),"utf8"));
const model={doc,buffer:fs.readFileSync(path.join(dir,doc.buffers[0].uri))};
const joints=doc.skins[0].joints;
const feet=Object.fromEntries(["foot_l","foot_r"].map(name=>[name,joints.findIndex(i=>doc.nodes[i].name===name)]));
if(Object.values(feet).some(i=>i<0))throw Error("Missing test rig foot joint");
const groups=doc.meshes[0].primitives.map(p=>{
  const ids=read(model,p.attributes.JOINTS_0),weights=read(model,p.attributes.WEIGHTS_0),result={foot_l:[],foot_r:[]};
  for(let i=0;i<ids.length;i++)for(const [name,joint] of Object.entries(feet))
    if(ids[i].reduce((sum,id,k)=>sum+(id===joint?weights[i][k]:0),0)>.5)result[name].push(i);
  return result;
});
const report={status:"rejected_target_sparse_proxy_only",sample_count:9,assumed_floor_y_m:0,near_floor_tolerance_m:.03,
  warning:"CPU samples only: neither physical contact nor continuous-time sliding, collision, visible anatomy, Unreal or gameplay validation.",
  clips:{}};
for(const animation of doc.animations){
  const times=read(model,animation.samplers[0].input),duration=times.at(-1)[0],samples=[];
  for(let sample=0;sample<9;sample++){
    const time=duration*sample/8,primitives=pose(model,animation.name,time),result={time_s:time,whole_mesh_min_y_m:Infinity};
    for(const name of Object.keys(feet))result[name]={min_y_m:Infinity,centroid:[0,0,0],count:0};
    for(let p=0;p<primitives.length;p++){
      const points=primitives[p].points;
      for(const point of points)result.whole_mesh_min_y_m=Math.min(result.whole_mesh_min_y_m,point[1]);
      for(const name of Object.keys(feet))for(const i of groups[p][name]){
        const point=points[i],foot=result[name];foot.min_y_m=Math.min(foot.min_y_m,point[1]);
        for(let k=0;k<3;k++)foot.centroid[k]+=point[k];foot.count++;
      }
    }
    for(const name of Object.keys(feet)){
      const foot=result[name];
      if(!foot.count)throw Error(`No skinned vertices for ${name}`);
      foot.centroid=foot.centroid.map(x=>x/foot.count);
      foot.near_floor=Math.abs(foot.min_y_m)<=report.near_floor_tolerance_m;
      delete foot.count;
    }
    samples.push(result);
  }
  const footSummary={};
  for(const name of Object.keys(feet)){
    const contactPairs=[];
    for(let i=1;i<samples.length;i++){
      const a=samples[i-1],b=samples[i];
      if(a[name].near_floor&&b[name].near_floor)
        contactPairs.push(Math.hypot(b[name].centroid[0]-a[name].centroid[0],b[name].centroid[2]-a[name].centroid[2])/(b.time_s-a.time_s));
    }
    footSummary[name]={min_sampled_y_m:Math.min(...samples.map(s=>s[name].min_y_m)),
      near_floor_samples:samples.filter(s=>s[name].near_floor).length,
      near_floor_pair_count:contactPairs.length,
      max_sampled_near_floor_horizontal_centroid_speed_m_per_s:contactPairs.length?Math.max(...contactPairs):null};
  }
  report.clips[animation.name]={duration_s:duration,minimum_sampled_mesh_y_m:Math.min(...samples.map(s=>s.whole_mesh_min_y_m)),feet:footSummary,samples};
}
fs.writeFileSync(output,JSON.stringify(report,null,2)+"\n");
console.log("Wrote sparse CPU-skinned floor proxies; not physical contact validation.");

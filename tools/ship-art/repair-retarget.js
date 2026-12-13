"use strict";
// Source-only experiment: cyclic seam conditioning and conservative skinned-floor lift.
const fs=require("node:fs"),path=require("node:path"),{read}=require("./crew-gltf");
const root=fs.realpathSync(path.resolve(__dirname,"../../content/ship-art/characters"));
const input=fs.realpathSync(path.resolve(process.argv[2]||""));
const output=path.resolve(process.argv[3]||"");
if(path.dirname(input)!==root||path.dirname(output)!==root||fs.existsSync(output))
  throw Error("Input and new output must be direct children of the character source directory");
const doc=JSON.parse(fs.readFileSync(path.join(input,"retargeted.gltf"),"utf8"));
const src=fs.readFileSync(path.join(input,doc.buffers[0].uri)),buffer=Buffer.from(src),model={doc,buffer};
const joints=doc.skins[0].joints,nodes=doc.nodes,parents={};
for(let i=0;i<nodes.length;i++)for(const child of nodes[i].children||[])parents[child]=i;
const bind=[];
for(const node of joints){
  const local=nodes[node].translation||[0,0,0],parent=parents[node];
  bind[node]=parent===undefined?local:local.map((x,k)=>x+bind[parent][k]);
}
const feet=["foot_l","foot_r"].map(name=>joints.findIndex(i=>nodes[i].name===name));
if(feet.some(i=>i<0))throw Error("Missing test rig feet");
const vertices=[];
for(const primitive of doc.meshes[0].primitives){
  const pos=read(model,primitive.attributes.POSITION),ids=read(model,primitive.attributes.JOINTS_0),weights=read(model,primitive.attributes.WEIGHTS_0);
  for(let i=0;i<pos.length;i++){
    const influences=ids[i].map((id,k)=>[id,weights[i][k]]).filter(x=>x[1]>1e-8);
    if(Math.abs(influences.reduce((s,x)=>s+x[1],0)-1)>1e-5)throw Error("Non-unit skin weights");
    const foot=feet.map(j=>influences.reduce((s,x)=>s+(x[0]===j?x[1]:0),0)>.5);
    vertices.push({p:pos[i],influences,foot});
  }
}
const qmul=(a,b)=>[
  a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
  a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
  a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
  a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]
];
const rotate=(q,v)=>qmul(qmul(q,[...v,0]),[-q[0],-q[1],-q[2],q[3]]).slice(0,3);
function slerp(a,b,t){
  let d=a.reduce((s,x,i)=>s+x*b[i],0);
  if(d<0){b=b.map(x=>-x);d=-d;}d=Math.min(1,d);
  let result;
  if(d>.9995)result=a.map((x,i)=>x+(b[i]-x)*t);
  else{const angle=Math.acos(d),den=Math.sin(angle);result=a.map((x,i)=>(Math.sin((1-t)*angle)*x+Math.sin(t*angle)*b[i])/den);}
  const len=Math.hypot(...result);return result.map(x=>x/len);
}
function setValues(accessor,values){
  const a=doc.accessors[accessor],v=doc.bufferViews[a.bufferView],offset=(v.byteOffset||0)+(a.byteOffset||0);
  const n=a.type==="VEC4"?4:3;
  if(a.componentType!==5126||a.count!==values.length||v.byteStride)throw Error("Unsupported animation accessor");
  values.forEach((value,i)=>value.forEach((x,k)=>buffer.writeFloatLE(x,offset+(i*n+k)*4)));
}
const report={status:"rejected_target_unapproved_experiment",subsamples_per_interval:4,assumed_floor_y_m:0,
  safety_margin_m:.002,max_lift_rate_m_per_s:.8,
  warning:"Bound applies only to the sampled skinned vertices and times, not continuous motion, physical foot contact, capsule clearance or visual approval.",clips:{}};
for(const animation of doc.animations){
  const tracks={},times=read(model,animation.samplers[0].input).map(x=>x[0]);
  for(const channel of animation.channels){
    const sampler=animation.samplers[channel.sampler],name=nodes[channel.target.node].name;
    tracks[name+":"+channel.target.path]={accessor:sampler.output,values:read(model,sampler.output).map(v=>v.slice())};
  }
  const hips=tracks["hips:translation"].values,count=hips.length,loop=animation.extras?.looping===true;
  const rotations=Object.fromEntries(Object.entries(tracks).filter(([k])=>k.endsWith(":rotation")).map(([k,v])=>[k.split(":")[0],v.values]));
  if(loop){
    if(count<12)throw Error("Loop too short for seam conditioning");
    for(let i=1;i<=6;i++){
      const u=Math.max(0,Math.min(1,(i-1)/5)),weight=u*u*(3-2*u);
      for(const seq of Object.values(rotations)){
        seq[i]=slerp(seq[0],seq[i],weight);seq[count-1-i]=slerp(seq[0],seq[count-1-i],weight);
      }
      for(let k=0;k<3;k++){
        hips[i][k]=hips[0][k]+(hips[i][k]-hips[0][k])*weight;
        hips[count-1-i][k]=hips[0][k]+(hips[count-1-i][k]-hips[0][k])*weight;
      }
    }
    for(const seq of Object.values(rotations))seq[count-1]=seq[0].slice();
    hips[count-1]=hips[0].slice();
  }
  function minAt(i,t){
    const worldPos={},worldQ={},coef=[];
    for(const node of joints){
      const name=nodes[node].name,parent=parents[node],seq=rotations[name];
      const q=seq?slerp(seq[i],seq[Math.min(i+1,count-1)],t):[0,0,0,1];
      const tr=name==="hips"?hips[i].map((x,k)=>x+(hips[Math.min(i+1,count-1)][k]-x)*t):(nodes[node].translation||[0,0,0]);
      if(parent===undefined){worldPos[node]=tr;worldQ[node]=q;}
      else{const delta=rotate(worldQ[parent],tr);worldPos[node]=worldPos[parent].map((x,k)=>x+delta[k]);worldQ[node]=qmul(worldQ[parent],q);}
      const [x,y,z,w]=worldQ[node],row=[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)];
      coef.push([row[0],row[1],row[2],worldPos[node][1]-row.reduce((s,v,k)=>s+v*bind[node][k],0)]);
    }
    let min=Infinity,foot=[Infinity,Infinity];
    for(const vertex of vertices){
      let y=0;
      for(const [joint,weight] of vertex.influences){const c=coef[joint];y+=weight*(c[0]*vertex.p[0]+c[1]*vertex.p[1]+c[2]*vertex.p[2]+c[3]);}
      min=Math.min(min,y);
      for(let k=0;k<2;k++)if(vertex.foot[k])foot[k]=Math.min(foot[k],y);
    }
    return {min,foot};
  }
  const required=new Float64Array(count),samples=[];
  for(let i=0;i<count-1;i++)for(let sub=0;sub<4;sub++){
    const t=sub/4,s=minAt(i,t),lift=Math.max(0,report.safety_margin_m-s.min);
    required[i]=Math.max(required[i],lift);required[i+1]=Math.max(required[i+1],lift);samples.push({i,t,...s});
  }
  const last=minAt(count-1,0);required[count-1]=Math.max(required[count-1],report.safety_margin_m-last.min,0);
  samples.push({i:count-1,t:0,...last});
  const lifts=Array.from(required),maxStep=report.max_lift_rate_m_per_s*(times[1]-times[0]);
  for(let pass=0;pass<count;pass++){
    let changed=false;
    if(loop){
      const edges=[0,1,count-2,count-1],high=Math.max(...edges.map(i=>lifts[i]));
      for(const i of edges)if(lifts[i]<high){lifts[i]=high;changed=true;}
    }
    for(let i=1;i<count;i++){const value=lifts[i-1]-maxStep;if(lifts[i]<value){lifts[i]=value;changed=true;}}
    for(let i=count-2;i>=0;i--){const value=lifts[i+1]-maxStep;if(lifts[i]<value){lifts[i]=value;changed=true;}}
    if(!changed)break;
    if(pass===count-1)throw Error("Floor lift did not converge");
  }
  const footBefore=[Infinity,Infinity],footAfter=[Infinity,Infinity],footAfterMax=[-Infinity,-Infinity];
  let before=Infinity,after=Infinity;
  for(const s of samples){
    const lift=lifts[s.i]+((lifts[Math.min(s.i+1,count-1)]-lifts[s.i])*s.t);
    before=Math.min(before,s.min);after=Math.min(after,s.min+lift);
    for(let k=0;k<2;k++){footBefore[k]=Math.min(footBefore[k],s.foot[k]);footAfter[k]=Math.min(footAfter[k],s.foot[k]+lift);footAfterMax[k]=Math.max(footAfterMax[k],s.foot[k]+lift);}
  }
  if(after<report.safety_margin_m-1e-6)throw Error("Sampled floor constraint failed");
  for(let i=0;i<count;i++)hips[i][1]+=lifts[i];
  for(const [key,track] of Object.entries(tracks)){
    const name=key.split(":")[0];setValues(track.accessor,key.endsWith(":rotation")?rotations[name]:hips);
  }
  report.clips[animation.name]={samples:samples.length,minimum_mesh_y_before_m:before,minimum_mesh_y_after_m:after,
    foot_minimum_y_before_m:footBefore,foot_minimum_y_after_m:footAfter,foot_maximum_y_after_m:footAfterMax,
    max_root_lift_m:Math.max(...lifts),loop_seam_conditioned:loop};
  animation.extras.status="unapproved_floor_and_seam_experiment";
}
doc.asset.copyright+=" Further adapted with cyclic seam conditioning and vertical floor lift.";
doc.buffers[0].uri="retargeted.bin";
fs.mkdirSync(output);
fs.writeFileSync(path.join(output,"retargeted.gltf"),JSON.stringify(doc,null,2)+"\n");
fs.writeFileSync(path.join(output,"retargeted.bin"),buffer);
for(const image of doc.images)fs.copyFileSync(path.join(input,image.uri),path.join(output,image.uri),fs.constants.COPYFILE_EXCL);
fs.writeFileSync(path.join(output,"repair-diagnostics.json"),JSON.stringify(report,null,2)+"\n");
console.log(`Repaired source-only retarget in ${output}; sampled floor bound and seam require independent verification.`);

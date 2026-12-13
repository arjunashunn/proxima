"use strict";
const assert=require("node:assert/strict"),fs=require("node:fs"),path=require("node:path"),
  crypto=require("node:crypto"), {dir,load,read,pose,png}=require("./crew-gltf");
const lock=JSON.parse(fs.readFileSync(path.join(dir,"source-lock.json"),"utf8"));
assert.equal(lock.status,"rejected-draft-not-for-game");
assert.deepEqual(Object.keys(lock.files).sort(),[
  "crew.bin","crew_civilian.gltf","crew_fabric_base.png","crew_fabric_mr.png",
  "crew_fabric_normal.png","crew_player.gltf","crew_security.gltf"
]);
for(const [file,expected] of Object.entries(lock.files))
  assert.equal(crypto.createHash("sha256").update(fs.readFileSync(path.join(dir,file))).digest("hex"),expected,`${file}: source drift`);
const maps=["crew_fabric_base.png","crew_fabric_mr.png","crew_fabric_normal.png"].map(png);
for(let y=0;y<256;y++)for(let x=0;x<256;x++) {
  const i=y*(256*3+1)+1+x*3, rough=maps[1].raw, normal=maps[2].raw;
  assert(rough[i]===255&&rough[i+2]===0&&rough[i+1]>200);
  const n=[0,1,2].map(k=>(normal[i+k]/127.5)-1);
  assert(Math.abs(Math.hypot(...n)-1)<.015);
}
const roles=["civilian","security","player"];
for(const role of roles) {
  const m=load(role), d=m.doc, skin=d.skins[0];
  assert.equal(d.asset.version,"2.0");
  for(let i=0;i<d.accessors.length;i++) {
    const a=d.accessors[i];
    if(!a.min)continue;
    const values=read(m,i);
    for(let k=0;k<a.min.length;k++) {
      const actual=values.map(v=>v[k]);
      assert.equal(a.min[k],Math.min(...actual),`accessor ${i} minimum differs from binary`);
      assert.equal(a.max[k],Math.max(...actual),`accessor ${i} maximum differs from binary`);
    }
  }
  assert.deepEqual(d.images.map(i=>i.uri),["crew_fabric_base.png","crew_fabric_mr.png","crew_fabric_normal.png"]);
  for(const name of ["suit","undersuit"]) {
    const mat=d.materials.find(m=>m.name===name);
    assert.equal(mat.pbrMetallicRoughness.baseColorTexture.index,0);
    assert.equal(mat.pbrMetallicRoughness.metallicRoughnessTexture.index,1);
    assert.equal(mat.normalTexture.index,2);
  }
  assert.equal(skin.joints.length,18);
  assert.equal(skin.skeleton,0);
  assert.deepEqual(d.animations.map(a=>a.name),[
    "idle_breath","walk_in_place","run_in_place","crouch_idle","crouch_walk_in_place",
    "prone_idle","prone_crawl_in_place","stand_to_crouch","crouch_to_prone"
  ]);
  const seen=new Set(), parents=new Map();
  for(let i=0;i<d.nodes.length;i++)for(const c of d.nodes[i].children||[]) {
    assert(!parents.has(c)); parents.set(c,i);
  }
  for(const joint of skin.joints) {
    assert(!seen.has(joint)); seen.add(joint);
    let node=joint, count=0;
    while(parents.has(node)) { node=parents.get(node); assert(++count<skin.joints.length); }
    assert.equal(node,skin.skeleton);
  }
  const bind=read(m,skin.inverseBindMatrices);
  assert.equal(bind.length,skin.joints.length);
  for(let j=0;j<skin.joints.length;j++) {
    let n=skin.joints[j], position=[0,0,0];
    while(n!==undefined) {position=position.map((v,i)=>v+(d.nodes[n].translation||[0,0,0])[i]);n=parents.get(n);}
    for(let i=0;i<3;i++)assert(Math.abs(bind[j][12+i]+position[i])<1e-6);
  }
  let verts=0,tris=0,weighted=0;
  const readPosition=[];
  const bounds=[[Infinity,Infinity,Infinity],[-Infinity,-Infinity,-Infinity]];
  for(const p of d.meshes[0].primitives) {
    const pos=read(m,p.attributes.POSITION), normal=read(m,p.attributes.NORMAL), uv=read(m,p.attributes.TEXCOORD_0);
    readPosition.push(pos);
    const ids=read(m,p.attributes.JOINTS_0), weights=read(m,p.attributes.WEIGHTS_0), indices=read(m,p.indices).map(v=>v[0]);
    assert(pos.length===normal.length && pos.length===uv.length && pos.length===ids.length && pos.length===weights.length);
    assert(indices.length%3===0 && p.material<d.materials.length);
    for(let i=0;i<pos.length;i++) {
      assert(pos[i].every(Number.isFinite) && normal[i].every(Number.isFinite) && uv[i].every(Number.isFinite));
      assert(Math.abs(Math.hypot(...normal[i])-1)<1e-5);
      assert(ids[i].every(x=>Number.isInteger(x)&&x<skin.joints.length));
      assert(weights[i].every(x=>x>=0&&x<=1) && Math.abs(weights[i].reduce((a,b)=>a+b,0)-1)<1e-5);
      if(weights[i].filter(w=>w>1e-5).length>1)weighted++;
      for(let k=0;k<3;k++) {bounds[0][k]=Math.min(bounds[0][k],pos[i][k]);bounds[1][k]=Math.max(bounds[1][k],pos[i][k]);}
    }
    for(let i=0;i<indices.length;i+=3) {
      const [ia,ib,ic]=indices.slice(i,i+3); assert(ia<pos.length&&ib<pos.length&&ic<pos.length);
      const a=pos[ia],b=pos[ib],c=pos[ic], u=b.map((v,k)=>v-a[k]),v=c.map((n,k)=>n-a[k]);
      const cross=[u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]];
      assert(Math.hypot(...cross)>1e-10,"degenerate triangle");
      assert(cross.reduce((s,x,k)=>s+x*normal[ia][k],0)>0,"inconsistent winding");
    }
    verts+=pos.length; tris+=indices.length/3;
  }
  assert(weighted>100,"no meaningful blended skin weights");
  assert(bounds[0][1]>=-0.01 && bounds[1][1]>1.8 && bounds[1][1]<2.0);
  for(const anim of d.animations) {
    assert(anim.channels.length>0);
    for(const channel of anim.channels) {
      assert(skin.joints.includes(channel.target.node));
      const sampler=anim.samplers[channel.sampler], times=read(m,sampler.input).map(v=>v[0]), q=read(m,sampler.output);
      assert(["rotation","translation"].includes(channel.target.path));
      assert.equal(sampler.interpolation,"LINEAR"); assert(times.length===q.length && times[0]===0);
      for(let i=0;i<times.length;i++) {
        assert(i===0||times[i]>times[i-1]);
        assert(q[i].every(Number.isFinite));
        if(channel.target.path==="rotation")assert(Math.abs(Math.hypot(...q[i])-1)<1e-5);
      }
      if(anim.extras.looping)for(let k=0;k<q[0].length;k++)
        assert(Math.abs(q[0][k]-q.at(-1)[k])<1e-5,"animation loop discontinuity");
    }
  }
  const rest=pose(m), walk=pose(m,"walk_in_place",.25), idle=pose(m,"idle_breath",.5);
  let motion=0,idleMotion=0;
  for(let p=0;p<rest.length;p++)for(let i=0;i<rest[p].points.length;i++) {
    const r=rest[p].points[i],w=walk[p].points[i],b=idle[p].points[i];
    const source=readPosition[p][i];
    assert(Math.hypot(...r.map((v,k)=>v-source[k]))<1e-5,"bind pose changes vertices");
    assert(w.every(Number.isFinite)&&b.every(Number.isFinite));
    const distance=Math.hypot(...r.map((v,k)=>v-w[k])); motion=Math.max(motion,distance);
    idleMotion=Math.max(idleMotion,Math.hypot(...r.map((v,k)=>v-b[k])));
    assert(distance<.65,"unreasonable skinned displacement");
  }
  assert(motion>.1,"walk does not deform mesh");
  assert(idleMotion>.001,"idle does not deform mesh");
  if(role==="player") {
    function samePose(a,b) {
      for(let p=0;p<a.length;p++)for(let i=0;i<a[p].points.length;i++)
        assert(Math.hypot(...a[p].points[i].map((v,k)=>v-b[p].points[i][k]))<1e-5,
          "stance transition endpoint mismatch");
    }
    const crouched=pose(m,"crouch_idle",0), prone=pose(m,"prone_idle",0);
    samePose(rest,pose(m,"stand_to_crouch",0));
    samePose(crouched,pose(m,"stand_to_crouch",.5));
    samePose(crouched,pose(m,"crouch_to_prone",0));
    samePose(prone,pose(m,"crouch_to_prone",.65));
    for(const [name,ceiling] of [["crouch_idle",1.20],["crouch_walk_in_place",1.20],
                                ["prone_idle",.72],["prone_crawl_in_place",.72]]) {
      const anim=d.animations.find(a=>a.name===name);
      const duration=read(m,anim.samplers[0].input).at(-1)[0];
      for(let frame=0;frame<=8;frame++) {
        let min=Infinity,max=-Infinity;
        for(const part of pose(m,name,duration*frame/8))for(const point of part.points) {
          min=Math.min(min,point[1]); max=Math.max(max,point[1]);
        }
        assert(min>=-.01 && max<=ceiling,`${name} failed sampled vertical bounds: ${min}..${max}`);
      }
    }
  }
  console.log(`${role}: ${verts} vertices, ${tris} triangles, ${weighted} blended vertices, ${skin.joints.length} joints; rest/idle/walk math passes; height ${bounds[1][1].toFixed(3)} m.`);
}
console.log("Offline structural and skinning checks only; no glTF conformance certification, Unreal import, animation blueprint, visual or gameplay approval.");

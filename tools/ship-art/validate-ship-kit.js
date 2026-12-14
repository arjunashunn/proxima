"use strict";
const fs=require("node:fs"), path=require("node:path"), assert=require("node:assert/strict");
const dir=path.resolve(__dirname,"../../content/ship-art/kit");
const specs={
  SM_Deck_300:[[-150,-150,-50],[150,150,50]],
  SM_Deck_300_Service:[[-150,-150,-50],[150,150,50]],
  SM_Bulkhead_300x600:[[-25,-150,-300],[25,150,300]],
  SM_Bulkhead_300x600_Conduit:[[-25,-150,-300],[25,150,300]],
  SM_Bulkhead_300x600_Intake:[[-25,-150,-300],[25,150,300]],
  SM_Overhead_300:[[-150,-150,-50],[150,150,50]],
  SM_Overhead_300_Service:[[-150,-150,-50],[150,150,50]],
  SM_Cover_300:[[-25,-150,-100],[25,150,100]],
  SM_Cover_300x250:[[-25,-150,-125],[25,150,125]],
  SM_Cover_50x250:[[-25,-25,-125],[25,25,125]],
  SM_Deck_50x300:[[-25,-150,-50],[25,150,50]],
  SM_Deck_50:[[-25,-25,-50],[25,25,50]],
  SM_Overhead_50x300:[[-25,-150,-50],[25,150,50]],
  SM_Overhead_50:[[-25,-25,-50],[25,25,50]],
  SM_Bulkhead_50x600:[[-25,-25,-300],[25,25,300]],
  SM_Bulkhead_25x600:[[-25,-12.5,-300],[25,12.5,300]],
  SM_Cover_50:[[-25,-25,-100],[25,25,100]],
  SM_Luminaire_180:[[-90,-18,-10],[90,18,10]],
  SM_Sign_Maintenance:[[-5,-90,-30],[5,90,30]],
  SM_Sign_Transit:[[-5,-90,-30],[5,90,30]],
  SM_Sign_Reclamation:[[-5,-90,-30],[5,90,30]],
  SM_Sign_Maintenance_Reverse:[[-5,-90,-30],[5,90,30]],
  SM_Sign_Transit_Reverse:[[-5,-90,-30],[5,90,30]],
  SM_Sign_Reclamation_Reverse:[[-5,-90,-30],[5,90,30]],
  SM_ServiceBench:[[-90,-40,-55],[90,40,47]],
  SM_TransitBench:[[-100,-30,-50],[100,30,62]],
  SM_ReclamationVessel:[[-47,-47,-100],[49,47,78]],
  SM_CoolantManifold:[[-110,-75,-110],[110,75,114]],
  SM_TransitKiosk:[[-52,-70,-110],[52,70,112]],
  SM_ServiceCart:[[-82,-54,-65],[82,54,100]]
};
assert.deepEqual(
  fs.readdirSync(dir).filter(name=>name.endsWith(".obj")).map(name=>name.slice(0,-4)).sort(),
  Object.keys(specs).sort(),
  "Mesh file set and validation contract differ"
);
const materials=new Set([...fs.readFileSync(path.join(dir,"ShipKit.mtl"),"utf8").matchAll(/^newmtl (\S+)/gm)].map(x=>x[1]));
for(const [name,[expectedMin,expectedMax]] of Object.entries(specs)) {
  const lines=fs.readFileSync(path.join(dir,name+".obj"),"utf8").split(/\r?\n/);
  const vertices=[], tex=[], normals=[], used=new Set(); let triangles=0, active=null;
  assert(lines.includes("mtllib ShipKit.mtl"));
  for(const line of lines) {
    const [tag,...values]=line.trim().split(/\s+/);
    if(tag==="s") throw Error(`${name}: unexpected smoothing statement`);
    if(tag==="v"||tag==="vt"||tag==="vn") {
      const n=values.map(Number); assert(n.every(Number.isFinite));
      if(tag==="v") { assert.equal(n.length,3); vertices.push(n); }
      if(tag==="vt") { assert.equal(n.length,2); tex.push(n); }
      if(tag==="vn") { assert.equal(n.length,3); assert(Math.abs(Math.hypot(...n)-1)<1e-4); normals.push(n); }
    } else if(tag==="usemtl") {
      active=values[0]; assert(materials.has(active),`${name}: missing material ${active}`); used.add(active);
    } else if(tag==="f") {
      assert(active && values.length===3,`${name}: invalid triangle`);
      const refs=values.map(v=>v.split("/").map(Number));
      for(const [v,t,n] of refs) assert(v>0&&v<=vertices.length&&t>0&&t<=tex.length&&n>0&&n<=normals.length);
      const [a,b,c]=refs.map(([i])=>vertices[i-1]);
      const u=b.map((v,i)=>v-a[i]), w=c.map((v,i)=>v-a[i]);
      const n=[u[1]*w[2]-u[2]*w[1],u[2]*w[0]-u[0]*w[2],u[0]*w[1]-u[1]*w[0]];
      assert(Math.hypot(...n)>1e-7,`${name}: degenerate face`);
      assert(n.reduce((s,v,i)=>s+v*normals[refs[0][2]-1][i],0)>0,`${name}: winding`);
      const [ta,tb,tc]=refs.map(([,i])=>tex[i-1]);
      const uvArea=Math.abs((tb[0]-ta[0])*(tc[1]-ta[1])-(tb[1]-ta[1])*(tc[0]-ta[0]));
      assert(uvArea>1e-10,`${name}: degenerate UV`);
      assert(Math.abs(uvArea*10000/Math.hypot(...n)-1)<0.02,`${name}: inconsistent metric UV density`);
      const points=[a,b,c],uvs=[ta,tb,tc];
      for(let i=0;i<3;i++) {
        const j=(i+1)%3,world=Math.hypot(...points[i].map((v,k)=>v-points[j][k]));
        const texels=Math.hypot(uvs[i][0]-uvs[j][0],uvs[i][1]-uvs[j][1])*100;
        assert(Math.abs(world-texels)<Math.max(0.002,world*0.02),`${name}: anisotropic face UV`);
      }
      triangles++;
    }
  }
  assert(triangles>100 && used.size>=2,`${name}: missing assembly detail or materials`);
  assert.deepEqual([0,1,2].map(i=>Math.min(...vertices.map(v=>v[i]))),expectedMin,`${name}: minimum bounds`);
  assert.deepEqual([0,1,2].map(i=>Math.max(...vertices.map(v=>v[i]))),expectedMax,`${name}: maximum bounds`);
  console.log(`${name}: ${triangles} triangles; ${used.size} material slots; bounds, winding and metric UVs pass`);
}
console.log("Source checks only; no Unreal import, collision, appearance, illumination or gameplay validation.");

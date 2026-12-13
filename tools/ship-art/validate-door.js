"use strict";

const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const dir = path.resolve(__dirname, "../../content/ship-art/doors");
const materials = new Set([...fs.readFileSync(path.join(dir, "ShipDoor.mtl"), "utf8").matchAll(/^newmtl (\S+)/gm)].map(m => m[1]));
const meshes = [
  ["SM_ShipDoor_Leaf.obj", [-4,0,0], [4,296,396]],
  ["SM_ShipDoor_Frame.obj", [-12,-16,0], [12,316,416]],
];
for (const [file, expectedMin, expectedMax] of meshes) {
  const vertices=[], texcoords=[], normals=[];
  let triangles=0, activeMaterial=null;
  for (const line of fs.readFileSync(path.join(dir,file),"utf8").split(/\r?\n/)) {
    const [tag,...values]=line.trim().split(/\s+/);
    if (tag === "v" || tag === "vt" || tag === "vn") {
      const nums=values.map(Number);
      assert(nums.every(Number.isFinite), `${file}: non-finite ${tag}`);
      if (tag === "v") { assert.equal(nums.length,3); vertices.push(nums); }
      if (tag === "vt") { assert.equal(nums.length,2); assert(nums.every(v => v>=0 && v<=1)); texcoords.push(nums); }
      if (tag === "vn") { assert.equal(nums.length,3); assert(Math.abs(Math.hypot(...nums)-1)<1e-4); normals.push(nums); }
    } else if (tag === "usemtl") {
      activeMaterial=values[0]; assert(materials.has(activeMaterial), `${file}: missing material ${activeMaterial}`);
    } else if (tag === "f") {
      assert(activeMaterial && values.length===3, `${file}: unmaterialed/non-triangle face`);
      const refs=values.map(s => s.split("/").map(Number));
      for (const [v,t,n] of refs) {
        assert(v>0 && v<=vertices.length && t>0 && t<=texcoords.length && n>0 && n<=normals.length);
      }
      const [a,b,c]=refs.map(([i]) => vertices[i-1]);
      const ab=b.map((x,i)=>x-a[i]), ac=c.map((x,i)=>x-a[i]);
      const normal=[ab[1]*ac[2]-ab[2]*ac[1],ab[2]*ac[0]-ab[0]*ac[2],ab[0]*ac[1]-ab[1]*ac[0]];
      assert(Math.hypot(...normal)>1e-7, `${file}: degenerate face`);
      assert(normal.reduce((s,x,i)=>s+x*normals[refs[0][2]-1][i],0)>0, `${file}: normal winding mismatch`);
      const [ta,tb,tc]=refs.map(([,i])=>texcoords[i-1]);
      assert(Math.abs((tb[0]-ta[0])*(tc[1]-ta[1])-(tb[1]-ta[1])*(tc[0]-ta[0]))>1e-9, `${file}: degenerate UV`);
      triangles++;
    }
  }
  assert(triangles>100, `${file}: unexpectedly sparse mesh`);
  const min=[0,1,2].map(i=>Math.min(...vertices.map(v=>v[i])));
  const max=[0,1,2].map(i=>Math.max(...vertices.map(v=>v[i])));
  assert.deepEqual(min,expectedMin,`${file}: minimum bounds`);
  assert.deepEqual(max,expectedMax,`${file}: maximum bounds`);
  if (file.includes("Frame")) {
    assert(vertices.every(([,y,z])=>y<=0 || y>=300 || z>=400), "frame enters nominal clear opening");
  } else {
    // At +90° local yaw, x'=-y, y'=x; the inner aperture loses at most 4 cm.
    const openedY=vertices.map(([x])=>x);
    assert(Math.max(...openedY)<=4 && Math.min(...openedY)>=-4);
    for (const yaw of [0,90]) {
      const radians=yaw*Math.PI/180, cos=Math.round(Math.cos(radians)), sin=Math.round(Math.sin(radians));
      const localY=vertices.map(([x,y])=>sin*x+cos*y);
      assert(yaw===0 ? Math.max(...localY)===296 : Math.max(...localY)===4);
    }
  }
  console.log(`${file}: ${vertices.length} vertices, ${triangles} triangles; bounds and source checks pass`);
}
console.log("Offline checks only: no Unreal import, collision, appearance, or gameplay validation.");

"use strict";
const fs=require("node:fs"),path=require("node:path"),assert=require("node:assert/strict");
const root=path.resolve(__dirname,"../..");
const dir=path.join(root,"content","ship-layouts");
function tiles(length,unit) {
  assert(Number.isInteger(length) && length>0 && length%unit===0,`unsupported length ${length}`);
  const big=Math.floor(length/300),small=(length-big*300)/unit;
  assert.equal(big*300+small*unit,length);
  return {big,small};
}
for(const name of fs.readdirSync(dir).filter(n=>n.endsWith(".json")).sort()) {
  const layout=JSON.parse(fs.readFileSync(path.join(dir,name),"utf8"));
  const [x,y,z]=layout.floor.size;
  assert.equal(z,100,`${name}: deck thickness`);
  const a=tiles(x,50), b=tiles(y,50);
  const area=a.big*b.big*300*300+(a.big*b.small+a.small*b.big)*300*50+a.small*b.small*50*50;
  assert.equal(area,x*y,`${name}: floor/overhead decomposition`);
  let count=0,quarter=0;
  for(const wall of layout.walls) {
    const [wx,wy,height]=wall.size;
    assert(wx===50||wy===50,`${name}/${wall.name}: wall thickness`);
    const length=wx===50?wy:wx;
    if(wall.mesh_role==="cover") {
      assert(height===200||height===250,`${name}/${wall.name}: cover height`);
      tiles(length,50);
    } else {
      assert.equal(height,600,`${name}/${wall.name}: bulkhead height`);
      const whole50=Math.floor(length/50)*50;
      tiles(whole50,50);
      assert(length-whole50===0||length-whole50===25,`${name}/${wall.name}: endpoint`);
      if(length!==whole50) quarter++;
    }
    count++;
  }
  for(const door of layout.doors) {
    assert.equal(door.clear_width_cm,300);
    assert.equal(door.clear_height_cm,400);
  }
  console.log(`${layout.area_id}: floor ${x}×${y}, ${count} wall/cover records, ${quarter} 25cm infills; dimensions tile`);
}
console.log("Dimension arithmetic only; not placement, collision, nav, swing clearance or visual validation.");

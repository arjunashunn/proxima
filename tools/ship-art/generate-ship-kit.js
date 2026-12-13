"use strict";

// Original centimetre-scale geometry; no engine assets or external references.
const fs = require("node:fs");
const path = require("node:path");
const dir = path.resolve(__dirname, "../../content/ship-art/kit");
fs.mkdirSync(dir, {recursive:true});
const identity = p => p;
const vertical = p => [p[1], p[2], p[0]];
const cross = (a,b) => [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]];
const sub = (a,b) => a.map((v,i)=>v-b[i]);
const dot = (a,b) => a.reduce((s,v,i)=>s+v*b[i],0);
const unit = a => { const l=Math.hypot(...a); if (l<1e-8) throw Error("degenerate face"); return a.map(v=>v/l); };

class Mesh {
  constructor(name) {
    this.name=name; this.lines=[`# Original draft: ${name}; cm; centred pivot`, "mtllib ShipKit.mtl", `o ${name}`];
    this.v=0; this.t=0; this.n=0;
  }
  face(points, material) {
    const u=unit(sub(points[1],points[0]));
    const n=unit(cross(sub(points[1],points[0]),sub(points[2],points[0])));
    const v=cross(n,u);
    const coords=points.map(p=>[dot(sub(p,points[0]),u),dot(sub(p,points[0]),v)]);
    this.lines.push(`usemtl ${material}`);
    for (const p of points) this.lines.push(`v ${p.map(x=>x.toFixed(5)).join(" ")}`);
    for (const uv of coords) this.lines.push(`vt ${uv.map(x=>(x/100).toFixed(6)).join(" ")}`);
    this.lines.push(`vn ${n.map(x=>x.toFixed(6)).join(" ")}`);
    for (let i=1;i<points.length-1;i++)
      this.lines.push(`f ${[0,i,i+1].map(k=>`${this.v+k+1}/${this.t+k+1}/${this.n+1}`).join(" ")}`);
    this.v+=points.length; this.t+=points.length; this.n++;
  }
  panel(x0,x1,y0,y1,z0,z1,corner,bevel,material,transform=identity) {
    const ring=(x, inset)=>{
      const a=y0+inset,b=y1-inset,c=z0+inset,d=z1-inset,k=Math.max(0.01,corner-inset);
      return [[x,a+k,c],[x,b-k,c],[x,b,c+k],[x,b,d-k],[x,b-k,d],[x,a+k,d],[x,a,d-k],[x,a,c+k]].map(transform);
    };
    const r=[ring(x0,bevel),ring(x0+bevel,0),ring(x1-bevel,0),ring(x1,bevel)];
    this.face([...r[0]].reverse(),material);
    for (let h=0;h<3;h++) for (let i=0;i<8;i++) {
      const j=(i+1)%8;
      this.face([r[h][i],r[h][j],r[h+1][j],r[h+1][i]],material);
    }
    this.face(r[3],material);
  }
  cylinder(z0,z1,cx,cy,radius,material,transform=identity) {
    const n=16, r0=[],r1=[];
    for(let i=0;i<n;i++) {
      const a=2*Math.PI*i/n, x=cx+radius*Math.cos(a),y=cy+radius*Math.sin(a);
      r0.push(transform([x,y,z0])); r1.push(transform([x,y,z1]));
    }
    this.face([...r0].reverse(),material);
    for(let i=0;i<n;i++) {let j=(i+1)%n; this.face([r0[i],r0[j],r1[j],r1[i]],material);}
    this.face(r1,material);
  }
  lathe(rings,cx,cy,material) {
    const n=24;
    const rs=rings.map(([z,r])=>Array.from({length:n},(_,i)=>{
      const a=2*Math.PI*i/n; return [cx+r*Math.cos(a),cy+r*Math.sin(a),z];
    }));
    this.face([...rs[0]].reverse(),material);
    for(let k=0;k<rs.length-1;k++) for(let i=0;i<n;i++) {
      const j=(i+1)%n; this.face([rs[k][i],rs[k][j],rs[k+1][j],rs[k+1][i]],material);
    }
    this.face(rs[rs.length-1],material);
  }
  torusX(x,cy,cz,major,minor,material) {
    const count=24,sides=8;
    const at=(i,j)=>{
      const u=2*Math.PI*i/count,v=2*Math.PI*j/sides,r=major+minor*Math.sin(v);
      return [x+minor*Math.cos(v),cy+r*Math.cos(u),cz+r*Math.sin(u)];
    };
    for(let i=0;i<count;i++) for(let j=0;j<sides;j++)
      this.face([at(i,j),at(i,j+1),at(i+1,j+1),at(i+1,j)],material);
  }
  save() { fs.writeFileSync(path.join(dir,`${this.name}.obj`),this.lines.join("\n")+"\n"); }
}
const panel=(m,...args)=>m.panel(...args);
function horizontal(m,z0,z1,x0,x1,y0,y1,c,b,material) {
  m.panel(z0,z1,x0,x1,y0,y1,c,b,material,vertical);
}
function stroke(m,y0,z0,y1,z1,width,material) {
  const dy=y1-y0,dz=z1-z0,length=Math.hypot(dy,dz), oy=-dz/length*width/2, oz=dy/length*width/2;
  const ring=x=>[[x,y0+oy,z0+oz],[x,y1+oy,z1+oz],[x,y1-oy,z1-oz],[x,y0-oy,z0-oz]];
  const a=ring(4.5),b=ring(5);
  m.face(a,material);
  for(let i=0;i<4;i++){const j=(i+1)%4;m.face([a[i],b[i],b[j],a[j]],material);}
  m.face([...b].reverse(),material);
}
function boltX(m,side,y,z,r=1.5) {
  const [a,b]=side<0?[-25,-24.6]:[24.6,25];
  m.cylinder(a,b,y,z,r,"Fastener",p=>[p[2],p[0],p[1]]);
}

// Structural modules carry details inside their nominal bounding boxes.
let m=new Mesh("SM_Deck_300");
horizontal(m,-50,49, -150,150,-150,150,3,1,"Deck");
for (const x of [-75,75]) for (const y of [-75,75]) {
  horizontal(m,48.8,49.6,x-69,x+69,y-69,y+69,3,0.2,"DeckPanel");
  for(const d of [-48,-32,-16,0,16,32,48])
    horizontal(m,49.5,50,x-55,x+55,y+d-1,y+d+1,0.5,0.1,"Grip");
}
for(const x of [-148,148]) for(const y of [-148,148])
  m.cylinder(49,50,x,y,2,"Fastener");
m.save();

m=new Mesh("SM_Deck_300_Service");
horizontal(m,-50,49,-150,150,-150,150,3,1,"Deck");
horizontal(m,48.8,49.5,-115,115,-115,115,8,0.2,"Seal");
horizontal(m,49.4,49.8,-107,107,-107,107,8,0.1,"DeckPanel");
for(const x of [-95,95]) for(const y of [-95,95]) m.cylinder(49.7,50,x,y,3,"Fastener");
for(const x of [-138,138]) horizontal(m,49.5,50,x-3,x+3,-145,145,1,0.1,"Metal");
for(const y of [-138,138]) horizontal(m,49.5,50,-130,130,y-3,y+3,1,0.1,"Metal");
for(const x of [-70,70]) horizontal(m,49.7,50,x-2,x+2,-65,65,1,0.1,"Grip");
horizontal(m,49.7,50,-68,68,-2,2,1,0.1,"Grip");
m.save();

m=new Mesh("SM_Bulkhead_300x600");
panel(m,-24,24,-150,150,-300,300,3,1,"Hull");
for(const side of [-1,1]) {
  const layer=(a,b)=>side<0?[-b,-a]:[a,b];
  for(const z of [-200,0,200]) panel(m,...layer(23.8,24.5),-135,135,z-91,z+91,5,0.2,"Panel");
  for(const y of [-141,141]) panel(m,...layer(24.4,25),y-3,y+3,-280,280,1,0.2,"Frame");
  panel(m,...layer(24.4,25),-125,125,-8,8,2,0.2,"Frame");
  for(const z of [-200,0,200]) {
    panel(m,...layer(24.4,24.7),-115,-63,z-65,z+65,3,0.1,"Seal");
    for(let dz=-54;dz<=54;dz+=18)
      panel(m,...layer(24.65,25),-110,-68,z+dz-2,z+dz+2,1,0.1,"Metal");
    panel(m,...layer(24.4,24.8),52,112,z-51,z+51,5,0.1,"Seal");
    panel(m,...layer(24.75,24.95),58,106,z-45,z+45,4,0.05,"Hull");
    for(const y of [-126,126]) for(const dz of [-76,76]) boltX(m,side,y,z+dz);
  }
}
m.save();

for(const kind of ["Conduit","Intake"]) {
  m=new Mesh(`SM_Bulkhead_300x600_${kind}`);
  panel(m,-24,24,-150,150,-300,300,3,1,"Hull");
  for(const side of [-1,1]) {
    const layer=(a,b)=>side<0?[-b,-a]:[a,b];
    for(const y of [-141,141]) panel(m,...layer(24.4,25),y-3,y+3,-280,280,1,0.2,"Frame");
    if(kind==="Conduit") {
      for(const y of [-105,-76,-47]) {
        m.cylinder(-275,275,side*21.5,y,3.5,"Metal");
        for(const z of [-220,0,220]) panel(m,...layer(24.3,25),y-6,y+6,z-4,z+4,1,0.2,"Frame");
      }
      for(const z of [-175,125]) {
        panel(m,...layer(23.8,24.6),-10,120,z-65,z+65,5,0.2,"Seal");
        panel(m,...layer(24.5,24.9),-4,114,z-59,z+59,4,0.1,"Panel");
        for(const y of [5,105]) for(const dz of [-50,50]) boltX(m,side,y,z+dz);
      }
    } else {
      for(const z of [-200,0,200]) {
        panel(m,...layer(23.8,24.7),-120,120,z-82,z+82,5,0.2,"Seal");
        for(let dz=-60;dz<=60;dz+=15)
          panel(m,...layer(24.6,25),-105,105,z+dz-3,z+dz+3,1,0.1,"Metal");
        for(const y of [-128,128]) for(const dz of [-76,76]) boltX(m,side,y,z+dz);
      }
    }
  }
  m.save();
}

m=new Mesh("SM_Overhead_300");
horizontal(m,-49,50,-150,150,-150,150,3,1,"Hull");
for(const x of [-75,75]) for(const y of [-75,75]) {
  horizontal(m,-49.6,-48.8,x-68,x+68,y-68,y+68,4,0.2,"Panel");
  for(const d of [-42,-28,-14,0,14,28,42])
    horizontal(m,-50,-49.5,x-44,x+44,y+d-1,y+d+1,0.5,0.1,"Frame");
}
for(const x of [-140,140]) horizontal(m,-50,-49,x-3,x+3,-140,140,1,0.2,"Frame");
m.save();

m=new Mesh("SM_Overhead_300_Service");
horizontal(m,-49,50,-150,150,-150,150,3,1,"Hull");
horizontal(m,-49.6,-48.8,-130,130,-130,130,6,0.2,"Seal");
horizontal(m,-49.8,-49.4,-121,121,-121,121,5,0.1,"Panel");
for(const x of [-100,-50,0,50,100])
  horizontal(m,-50,-49.7,x-3,x+3,-115,115,1,0.1,"Metal");
for(const y of [-110,110])
  horizontal(m,-50,-49.7,-110,110,y-2,y+2,1,0.1,"Frame");
m.save();

m=new Mesh("SM_Cover_300");
panel(m,-24,24,-150,150,-100,100,4,1,"Frame");
for(const side of [-1,1]) {
  const layer=(a,b)=>side<0?[-b,-a]:[a,b];
  for(const y of [-96,0,96]) panel(m,...layer(23.8,24.6),y-43,y+43,-88,88,5,0.2,"Panel");
  for(const z of [-75,75]) panel(m,...layer(24.5,25),-133,133,z-3,z+3,1,0.2,"Frame");
  for(const y of [-130,-62,0,62,130]) for(const z of [-85,85]) boltX(m,side,y,z,1.3);
}
m.save();

for(const [length,ys] of [[300,[-96,0,96]],[50,[0]]]) {
  m=new Mesh(`SM_Cover_${length}x250`);
  const half=length/2;
  panel(m,-24,24,-half,half,-125,125,3,1,"Frame");
  for(const side of [-1,1]) {
    const layer=(a,b)=>side<0?[-b,-a]:[a,b];
    for(const y of ys) panel(m,...layer(23.8,24.6),y-(length===300?43:20),y+(length===300?43:20),-113,113,4,0.2,"Panel");
    panel(m,...layer(24.5,25),-half+5,half-5,-3,3,1,0.2,"Frame");
  }
  m.save();
}

// Dedicated 50 cm infill pieces avoid distorting the full-size panel details.
for (const [prefix,under] of [["Deck",false],["Overhead",true]]) {
  for (const [suffix,halfY] of [["50x300",150],["50",25]]) {
    m=new Mesh(`SM_${prefix}_${suffix}`);
    horizontal(m,under?-49:-50,under?50:49,-25,25,-halfY,halfY,2,1,under?"Hull":"Deck");
    const count=halfY===150 ? 3 : 1;
    for(let i=0;i<count;i++) {
      const cy=halfY===150 ? -100+i*100 : 0;
      if(under) horizontal(m,-50,-49.2,-19,19,cy-(halfY===150?44:19),cy+(halfY===150?44:19),2,0.2,"Panel");
      else horizontal(m,49.2,50,-19,19,cy-(halfY===150?44:19),cy+(halfY===150?44:19),2,0.2,"DeckPanel");
    }
    m.save();
  }
}
m=new Mesh("SM_Bulkhead_50x600");
panel(m,-24,24,-25,25,-300,300,3,1,"Hull");
for(const side of [-1,1]) {
  const layer=(a,b)=>side<0?[-b,-a]:[a,b];
  for(const z of [-200,0,200]) panel(m,...layer(23.8,25),-20,20,z-91,z+91,3,0.2,"Panel");
}
m.save();
m=new Mesh("SM_Bulkhead_25x600");
panel(m,-24,24,-12.5,12.5,-300,300,2,1,"Hull");
for(const side of [-1,1]) {
  const layer=(a,b)=>side<0?[-b,-a]:[a,b];
  for(const z of [-200,0,200]) panel(m,...layer(23.8,25),-9,9,z-91,z+91,2,0.2,"Panel");
}
m.save();
m=new Mesh("SM_Cover_50");
panel(m,-24,24,-25,25,-100,100,3,1,"Frame");
for(const side of [-1,1]) {
  const layer=(a,b)=>side<0?[-b,-a]:[a,b];
  panel(m,...layer(23.8,25),-20,20,-90,90,3,0.2,"Panel");
}
m.save();

// Lamp is only a mesh; a real light and emissive UE material are separate.
m=new Mesh("SM_Luminaire_180");
horizontal(m,-9,10,-90,90,-18,18,3,1,"Frame");
horizontal(m,-9.8,-8.8,-78,78,-10,10,3,0.2,"Diffuser");
for(const x of [-62,-31,0,31,62]) horizontal(m,-10,-9.6,x-1,x+1,-13,13,0.5,0.1,"Fastener");
m.save();

for(const [name,accent,kind] of [
  ["SM_Sign_Maintenance","Safety","tool"],
  ["SM_Sign_Transit","Transit","transit"],
  ["SM_Sign_Reclamation","Reclamation","cycle"]
]) for(const reverse of [false,true]) {
  m=new Mesh(name+(reverse?"_Reverse":""));
  if(reverse) {
    const face=m.face.bind(m);
    m.face=(points,material)=>face(points.map(p=>[p[0],-p[1],p[2]]).reverse(),material);
  }
  panel(m,-5,4,-90,90,-30,30,4,1,"Frame");
  panel(m,3.8,4.6,-84,84,-24,24,3,0.2,accent);
  if(kind==="tool") {
    for(const segment of [[-60,-14,-34,10],[-34,10,-32,19],[-34,10,-23,10],[-32,19,-22,17]])
      stroke(m,...segment,3,"Marking");
  } else if(kind==="transit") {
    for(const segment of [[-70,-14,-55,0],[-55,0,-70,14],[-48,-14,-33,0],[-33,0,-48,14]])
      stroke(m,...segment,3,"Marking");
  } else {
    for(const segment of [[-65,-13,-45,-13],[-45,-13,-35,4],[-35,4,-45,16],[-45,16,-65,16],[-65,16,-73,2],[-73,2,-65,-13]])
      stroke(m,...segment,3,"Marking");
  }
  for(const segment of [[22,0,66,0],[66,0,55,10],[66,0,55,-10]]) stroke(m,...segment,3,"Marking");
  m.save();
}

// Maintenance service table: top, open legs, under-shelf and tool rail.
m=new Mesh("SM_ServiceBench");
horizontal(m,30,42,-90,90,-40,40,4,1,"Frame");
horizontal(m,41.5,43,-84,84,-34,34,3,0.2,"DeckPanel");
for(const x of [-76,76]) for(const y of [-28,28])
  horizontal(m,-55,31,x-5,x+5,y-5,y+5,1,0.4,"Frame");
horizontal(m,-43,-40,-76,76,-27,27,3,0.5,"Panel");
horizontal(m,43,47,-70,70,25,32,1,0.5,"Safety");
m.save();

// Transit bench with separate backrest, seat and two pedestal supports.
m=new Mesh("SM_TransitBench");
horizontal(m,-4,10,-100,100,-30,30,6,1,"Frame");
horizontal(m,9.5,11,-94,94,-24,24,4,0.2,"Transit");
const rotateBack = p => [p[1],-p[0],p[2]];
panel(m,20,30,-100,100,4,62,5,1,"Frame",rotateBack);
panel(m,19.5,20.5,-94,94,12,56,4,0.2,"Transit",rotateBack);
for(const x of [-70,70]) horizontal(m,-50,-4,x-8,x+8,-23,23,2,0.5,"Frame");
m.save();

// Reclamation cylinder with raised ring bands, support feet and inspection plate.
m=new Mesh("SM_ReclamationVessel");
m.cylinder(-78,78,0,0,45,"Reclamation");
for(const z of [-60,0,60]) m.cylinder(z-3,z+3,0,0,47,"Frame");
for(const x of [-28,28]) for(const y of [-28,28])
  horizontal(m,-100,-75,x-6,x+6,y-6,y+6,1,0.5,"Frame");
panel(m,44,48,-18,18,-20,20,3,0.5,"Safety");
panel(m,47.5,49,-12,12,-14,14,2,0.2,"Marking");
m.save();

// Mechanical assemblies are visual source only; none is an interactable.
m=new Mesh("SM_CoolantManifold");
horizontal(m,-110,-92,-110,110,-75,75,5,1,"Frame");
horizontal(m,-91,-84,-103,103,-68,68,4,0.5,"DeckPanel");
for(const x of [-92,92]) for(const y of [-57,57])
  horizontal(m,-110,110,x-5,x+5,y-5,y+5,1,0.5,"Metal");
horizontal(m,105,114,-100,100,-65,65,4,0.5,"Frame");
m.lathe([[-84,31],[-79,39],[62,39],[72,31]],-45,0,"Reclamation");
for(const z of [-68,5,54]) m.cylinder(z-3,z+3,-45,0,41,"Metal");
m.cylinder(72,89,-45,0,17,"Metal");
m.cylinder(89,101,-45,0,9,"Safety");
// Junction pipe is oriented along X; fittings are concentric cylinders.
const alongX=p=>[p[2],p[0],p[1]];
m.cylinder(-30,60,0,20,11,"Metal",alongX);
m.cylinder(-28,-20,0,20,16,"Frame",alongX);
m.cylinder(44,52,0,20,16,"Frame",alongX);
panel(m,44,85,-43,43,-71,80,5,1,"Frame");
panel(m,84,86,-35,35,-58,65,4,0.2,"Panel");
panel(m,85.8,87,-26,26,12,53,3,0.2,"Screen");
for(const z of [-38,-30,-22]) panel(m,85.8,87,-26,26,z,z+3,1,0.2,"Seal");
m.torusX(92,0,-3,13,2,"Safety");
m.cylinder(86,94,0,-3,2.5,"Metal",alongX);
for(const y of [-9,9]) panel(m,92,94,y-1,y+1,-13,7,0.5,0.2,"Metal");
m.save();

m=new Mesh("SM_TransitKiosk");
horizontal(m,-110,-96,-52,52,-70,70,6,1,"Frame");
panel(m,-25,25,-57,57,-96,105,8,2,"Hull");
panel(m,24,30,-48,48,-48,96,6,1,"Frame");
panel(m,29.8,31,-42,42,7,87,4,0.2,"Screen");
panel(m,30.8,32,-35,35,67,72,1,0.2,"Transit");
for(const z of [-34,-25,-16]) panel(m,29.8,31,-36,36,z,z+2,0.5,0.1,"Seal");
for(const y of [-39,39]) for(const z of [-38,92])
  m.cylinder(30,32,y,z,1.5,"Fastener",alongX);
horizontal(m,105,112,-30,30,-60,60,4,0.5,"Frame");
m.save();

m=new Mesh("SM_ServiceCart");
horizontal(m,-45,-35,-82,82,-48,48,5,1,"Frame");
for(const x of [-65,65]) for(const y of [-30,30])
  horizontal(m,-35,58,x-4,x+4,y-4,y+4,1,0.5,"Metal");
horizontal(m,55,63,-82,82,-48,48,5,1,"Frame");
horizontal(m,62,64,-76,76,-42,42,3,0.2,"Safety");
panel(m,-65,65,-32,32,-28,49,4,1,"Panel");
for(const z of [-12,11,34]) {
  panel(m,64,66,-28,28,z-8,z+8,2,0.5,"Frame");
  panel(m,65.8,67,-12,12,z-2,z+2,1,0.2,"Metal");
}
const alongY=p=>[p[0],p[2],-p[1]];
for(const x of [-62,62]) for(const side of [-1,1]) {
  const [a,b]=side<0?[-53,-45]:[45,53];
  m.cylinder(a,b,x,53,12,"Seal",alongY);
  m.cylinder(side<0?-54:52,side<0?-52:54,x,53,5,"Metal",alongY);
}
for(const y of [-35,35]) horizontal(m,60,96,76,80,y-3,y+3,1,0.5,"Metal");
horizontal(m,94,100,76,80,-38,38,1,0.5,"Metal");
m.save();

const colors={
  Hull:[0.21,0.25,0.25], Panel:[0.34,0.38,0.37], Frame:[0.12,0.15,0.16],
  Deck:[0.13,0.16,0.17], DeckPanel:[0.24,0.27,0.27], Grip:[0.11,0.13,0.13],
  Seal:[0.045,0.055,0.055], Metal:[0.45,0.47,0.46], Fastener:[0.45,0.48,0.46],
  Diffuser:[0.82,0.85,0.75], Screen:[0.05,0.11,0.12], Safety:[0.68,0.42,0.11], Transit:[0.13,0.35,0.42],
  Reclamation:[0.24,0.38,0.27], Marking:[0.84,0.83,0.70]
};
let mtl="# Original draft flat material swatches; no textures; not a UE PBR material.\n";
for(const [name,c] of Object.entries(colors))
  mtl+=`newmtl ${name}\nKd ${c.join(" ")}\nKs 0.1 0.1 0.1\nNs 24\n`;
fs.writeFileSync(path.join(dir,"ShipKit.mtl"),mtl);
console.log(`Generated thirty original draft meshes and palette in ${dir}`);

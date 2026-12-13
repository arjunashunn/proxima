"use strict";

// Original geometry, authored in centimetres, +X thickness, +Y width, +Z up.
const fs = require("node:fs");
const path = require("node:path");
const root = path.resolve(__dirname, "../../content/ship-art/doors");
fs.mkdirSync(root, { recursive: true });

class Mesh {
  constructor(name) {
    this.lines = [`# ${name}; units centimetres; hinge at origin`, "mtllib ShipDoor.mtl", `o ${name}`];
    this.v = 0;
    this.vt = 0;
    this.vn = 0;
  }
  face(points, material) {
    const sub = (a, b) => a.map((v, i) => v - b[i]);
    const cross = (a, b) => [a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]];
    const dot = (a, b) => a.reduce((s, v, i) => s + v*b[i], 0);
    const unit = a => { const length = Math.hypot(...a); if (length < 1e-8) throw Error("degenerate face"); return a.map(v => v/length); };
    const u = unit(sub(points[1], points[0]));
    const n = unit(cross(sub(points[1], points[0]), sub(points[2], points[0])));
    const v = cross(n, u);
    const uv = points.map(p => [dot(sub(p, points[0]), u), dot(sub(p, points[0]), v)]);
    const min = [0, 1].map(i => Math.min(...uv.map(t => t[i])));
    const max = [0, 1].map(i => Math.max(...uv.map(t => t[i])));
    this.lines.push(`usemtl ${material}`, "s off");
    for (const p of points) this.lines.push(`v ${p.map(n => n.toFixed(5)).join(" ")}`);
    for (const t of uv) this.lines.push(`vt ${t.map((n, i) => ((n-min[i])/(max[i]-min[i] || 1)).toFixed(6)).join(" ")}`);
    this.lines.push(`vn ${n.map(n => n.toFixed(6)).join(" ")}`);
    for (let i=1; i<points.length-1; i++) {
      const indices = [0, i, i+1].map(j => `${this.v+j+1}/${this.vt+j+1}/${this.vn+1}`);
      this.lines.push(`f ${indices.join(" ")}`);
    }
    this.v += points.length;
    this.vt += points.length;
    this.vn++;
  }
  // Chamfered YZ outline, plus narrow bevels on both faces.
  panel(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (x, inset) => {
      const a=y0+inset, b=y1-inset, c=z0+inset, d=z1-inset;
      const k=Math.max(0.01, corner-inset);
      return [[x,a+k,c],[x,b-k,c],[x,b,c+k],[x,b,d-k],[x,b-k,d],[x,a+k,d],[x,a,d-k],[x,a,c+k]];
    };
    const rings = [ring(x0,bevel),ring(x0+bevel,0),ring(x1-bevel,0),ring(x1,bevel)];
    this.face([...rings[0]].reverse(),material);
    for (let r=0;r<3;r++) for (let i=0;i<8;i++) {
      const j=(i+1)%8;
      this.face([rings[r][i],rings[r][j],rings[r+1][j],rings[r+1][i]],material);
    }
    this.face(rings[3],material);
  }
  save() { fs.writeFileSync(path.join(root, `${this.lines[2].slice(2)}.obj`), this.lines.join("\n")+"\n"); }
}

const leaf = new Mesh("SM_ShipDoor_Leaf");
leaf.panel(-3.2,3.2,0,296,0,396,4,1,"PaintedMetal");
for (const side of [-1,1]) {
  const layer = (inner, outer) => side < 0 ? [-outer,-inner] : [inner,outer];
  leaf.panel(...layer(3.1,3.5),18,278,28,368,6,0.1,"Seal");
  leaf.panel(...layer(3.4,3.7),27,269,37,359,6,0.1,"Panel");
  for (const z of [65, 135, 205, 275, 345]) {
    leaf.panel(...layer(3.6,4),42,225,z,z+3,1,0.1,"Reinforcement");
  }
  leaf.panel(...layer(3.6,3.9),236,262,160,230,3,0.1,"Handle");
  leaf.panel(...layer(3.8,4),242,256,178,212,2,0.05,"Seal");
}
leaf.save();

const frame = new Mesh("SM_ShipDoor_Frame");
frame.panel(-11.5,11.5,-16,0,0,400,2,1,"Frame");
frame.panel(-11.5,11.5,300,316,0,400,2,1,"Frame");
frame.panel(-11.5,11.5,-16,316,400,416,2,1,"Frame");
for (const side of [-1,1]) {
  const [x0,x1] = side < 0 ? [-12,-11.4] : [11.4,12];
  frame.panel(x0,x1,-13,-3,20,380,1,0.2,"Reinforcement");
  frame.panel(x0,x1,303,313,20,380,1,0.2,"Reinforcement");
  frame.panel(x0,x1,10,290,403,413,1,0.2,"Reinforcement");
}
frame.save();

fs.writeFileSync(path.join(root, "ShipDoor.mtl"), `# Original draft flat material swatches; replace/tune after Unreal review.
newmtl PaintedMetal
Kd 0.24 0.28 0.29
Ks 0.15 0.15 0.15
Ns 35
newmtl Panel
Kd 0.38 0.41 0.40
Ks 0.12 0.12 0.12
Ns 28
newmtl Seal
Kd 0.055 0.065 0.067
Ks 0.03 0.03 0.03
Ns 8
newmtl Reinforcement
Kd 0.16 0.19 0.19
Ks 0.17 0.17 0.17
Ns 40
newmtl Handle
Kd 0.55 0.35 0.12
Ks 0.18 0.18 0.18
Ns 32
newmtl Frame
Kd 0.21 0.24 0.24
Ks 0.12 0.12 0.12
Ns 30
`);
console.log(`Wrote original OBJ and MTL sources to ${root}`);

"use strict";

// Reproducible generator for original hard-sci-fi gameplay prop OBJ meshes.
// Units: centimetres (1 UV unit = 100 cm). Outward normals, triangulated faces.
const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const outDir = path.resolve(__dirname, "../../content/ship-art/props");
fs.mkdirSync(outDir, { recursive: true });

const identity = p => p;
const swapZX = p => [p[2], p[1], p[0]];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0]
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const unit = a => {
  const len = Math.hypot(a[0], a[1], a[2]);
  if (len < 1e-8) throw Error(`Degenerate vector: ${a.join(",")}`);
  return [a[0] / len, a[1] / len, a[2] / len];
};

class PropMesh {
  constructor(name, comment) {
    this.name = name;
    this.lines = [
      `# Original hard-sci-fi asset: ${name}; units centimetres; ${comment}`,
      "mtllib ShipProps.mtl",
      `o ${name}`
    ];
    this.v = 0;
    this.vt = 0;
    this.vn = 0;
    this.triangles = 0;
    this.usedMaterials = new Set();
    this.min = [Infinity, Infinity, Infinity];
    this.max = [-Infinity, -Infinity, -Infinity];
  }

  _track(p) {
    for (let i = 0; i < 3; i++) {
      if (p[i] < this.min[i]) this.min[i] = p[i];
      if (p[i] > this.max[i]) this.max[i] = p[i];
    }
  }

  face(points, material) {
    const e1 = sub(points[1], points[0]);
    const e2 = sub(points[2], points[0]);
    const u = unit(e1);
    const n = unit(cross(e1, e2));
    const v = cross(n, u);
    const uvs = points.map(p => {
      const d = sub(p, points[0]);
      return [dot(d, u) / 100, dot(d, v) / 100];
    });
    this.usedMaterials.add(material);
    this.lines.push(`usemtl ${material}`);
    for (const p of points) {
      this._track(p);
      this.lines.push(`v ${p.map(x => x.toFixed(5)).join(" ")}`);
    }
    for (const uv of uvs) {
      this.lines.push(`vt ${uv.map(x => x.toFixed(6)).join(" ")}`);
    }
    this.lines.push(`vn ${n.map(x => x.toFixed(6)).join(" ")}`);
    for (let i = 1; i < points.length - 1; i++) {
      const tri = [0, i, i + 1].map(k => `${this.v + k + 1}/${this.vt + k + 1}/${this.vn + 1}`);
      this.lines.push(`f ${tri.join(" ")}`);
      this.triangles++;
    }
    this.v += points.length;
    this.vt += points.length;
    this.vn += 1;
  }

  // Axis-aligned box [x0,x1] x [y0,y1] x [z0,z1]
  box(x0, x1, y0, y1, z0, z1, material) {
    const p = [
      [x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0],
      [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1]
    ];
    this.face([p[0], p[3], p[2], p[1]], material); // -Z
    this.face([p[4], p[5], p[6], p[7]], material); // +Z
    this.face([p[0], p[1], p[5], p[4]], material); // -Y
    this.face([p[2], p[3], p[7], p[6]], material); // +Y
    this.face([p[0], p[4], p[7], p[3]], material); // -X
    this.face([p[1], p[2], p[6], p[5]], material); // +X
  }

  // Chamfered box extruded along X with octagonal YZ cross-section & end bevels
  chamferX(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (x, inset) => {
      const a = y0 + inset, b = y1 - inset, c = z0 + inset, d = z1 - inset;
      const k = Math.max(0.05, corner - inset);
      return [
        [x, a + k, c], [x, b - k, c], [x, b, c + k], [x, b, d - k],
        [x, b - k, d], [x, a + k, d], [x, a, d - k], [x, a, c + k]
      ];
    };
    const rings = [ring(x0, bevel), ring(x0 + bevel, 0), ring(x1 - bevel, 0), ring(x1, bevel)];
    this.face([...rings[0]].reverse(), material);
    for (let r = 0; r < 3; r++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[r][i], rings[r][j], rings[r + 1][j], rings[r + 1][i]], material);
      }
    }
    this.face(rings[3], material);
  }

  // Chamfered box extruded along Z with octagonal XY cross-section & top/bottom bevels
  chamferZ(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (z, inset) => {
      const a = x0 + inset, b = x1 - inset, c = y0 + inset, d = y1 - inset;
      const k = Math.max(0.05, corner - inset);
      return [
        [a + k, c, z], [b - k, c, z], [b, c + k, z], [b, d - k, z],
        [b - k, d, z], [a + k, d, z], [a, d - k, z], [a, c + k, z]
      ];
    };
    const rings = [ring(z0, bevel), ring(z0 + bevel, 0), ring(z1 - bevel, 0), ring(z1, bevel)];
    this.face([...rings[0]].reverse(), material);
    for (let r = 0; r < 3; r++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[r][i], rings[r][j], rings[r + 1][j], rings[r + 1][i]], material);
      }
    }
    this.face(rings[3], material);
  }

  // Extrude a 2D convex CCW polygon in XZ along Y in [y0, y1]
  prismXZ(polyXZ, y0, y1, material) {
    const n = polyXZ.length;
    const f0 = polyXZ.map(([x, z]) => [x, y0, z]);
    const f1 = polyXZ.map(([x, z]) => [x, y1, z]);
    // Ensure f0 faces -Y (CCW in XZ has normal +Y? Check: (1,0,0)x(0,0,1)=(0,-1,0) -> -Y!)
    this.face(f0, material);
    this.face([...f1].reverse(), material);
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n;
      this.face([f0[i], f1[i], f1[j], f0[j]], material);
    }
  }

  // Cylinder along Z from z0 to z1
  cylinderZ(z0, z1, cx, cy, r0, r1, segments, material) {
    const ring0 = [], ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cx + r0 * ca, cy + r0 * sa, z0]);
      ring1.push([cx + r1 * ca, cy + r1 * sa, z1]);
    }
    this.face([...ring0].reverse(), material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring0[j], ring1[j], ring1[i]], material);
    }
    this.face(ring1, material);
  }

  // Cylinder along X from x0 to x1 (pointing +X)
  cylinderX(x0, x1, cy, cz, r0, r1, segments, material) {
    const ring0 = [], ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([x0, cy + r0 * ca, cz + r0 * sa]);
      ring1.push([x1, cy + r1 * ca, cz + r1 * sa]);
    }
    this.face([...ring0].reverse(), material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring0[j], ring1[j], ring1[i]], material);
    }
    this.face(ring1, material);
  }

  // Cylinder along Y from y0 to y1
  cylinderY(y0, y1, cx, cz, r, segments, material) {
    const ring0 = [], ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cx + r * ca, y0, cz + r * sa]);
      ring1.push([cx + r * ca, y1, cz + r * sa]);
    }
    // Check winding: in XZ plane, increasing a goes (+X -> +Z), cross = (0,-1,0) -> faces -Y!
    this.face(ring0, material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring1[i], ring1[j], ring0[j]], material);
    }
    this.face([...ring1].reverse(), material);
  }

  // Lathe along +X: rings is array of [x, radius]
  latheX(rings, cy, cz, segments, material) {
    const built = rings.map(([x, r]) =>
      Array.from({ length: segments }, (_, i) => {
        const a = (2 * Math.PI * i) / segments;
        return [x, cy + r * Math.cos(a), cz + r * Math.sin(a)];
      })
    );
    this.face([...built[0]].reverse(), material);
    for (let k = 0; k < built.length - 1; k++) {
      for (let i = 0; i < segments; i++) {
        const j = (i + 1) % segments;
        this.face([built[k][i], built[k][j], built[k + 1][j], built[k + 1][i]], material);
      }
    }
    this.face(built[built.length - 1], material);
  }

  save() {
    const filePath = path.join(outDir, `${this.name}.obj`);
    fs.writeFileSync(filePath, this.lines.join("\n") + "\n", "utf8");
    return filePath;
  }
}

// ---------------------------------------------------------------------------
// 1. SM_ShipLootCrate (~90 x 55 x 50 cm, Z base at 0)
// Sealed hard-sci-fi bulkhead supply/cargo case with reinforced corner bumpers,
// latch bar, recessed lid, handle rails.
// ---------------------------------------------------------------------------
function buildLootCrate() {
  const m = new PropMesh("SM_ShipLootCrate", "pivot at deck centre (Z=0 base); 90x55x50 cm");

  // Heavy deck runner skids along bottom (Z: 0..3.5)
  for (const x of [-33, 33]) {
    m.chamferZ(x - 8, x + 8, -25.5, 25.5, 0, 3.5, 2.0, 0.5, "CrateSeal");
  }
  m.box(-25, 25, -23.5, 23.5, 1.5, 3.5, "CrateSeal");

  // Main lower cargo case body (Z: 3.5..37.5)
  m.chamferZ(-43.5, 43.5, -26.0, 26.0, 3.5, 37.5, 3.5, 1.0, "CrateBody");

  // Structural vertical strengthening ribs on front (+Y) and back (-Y) faces
  for (const x of [-26, -10, 10, 26]) {
    m.box(x - 1.6, x + 1.6, -26.8, -25.8, 7.0, 34.5, "CrateBody");
    m.box(x - 1.6, x + 1.6, 25.8, 26.8, 7.0, 34.5, "CrateBody");
  }

  // Gasket seal lip between lower case and lid (Z: 37.0..40.0)
  m.chamferZ(-44.0, 44.0, -26.5, 26.5, 37.0, 40.0, 3.5, 0.4, "CrateSeal");

  // Upper lid outer rim (Z: 39.8..50.0) with recessed top deck
  m.chamferZ(-43.5, 43.5, -26.0, 26.0, 39.8, 46.8, 3.5, 0.8, "CrateBody");
  // Raised perimeter frame creating a crisp recessed lid well
  m.box(-42.5, 42.5, -25.2, -19.2, 46.5, 50.0, "CrateBody"); // back rim
  m.box(-42.5, 42.5, 19.2, 25.2, 46.5, 50.0, "CrateBody");   // front rim
  m.box(-42.5, -35.5, -19.2, 19.2, 46.5, 50.0, "CrateBody"); // left rim
  m.box(35.5, 42.5, -19.2, 19.2, 46.5, 50.0, "CrateBody");   // right rim
  // Cross stiffeners inside recessed lid well
  for (const x of [-18, 0, 18]) {
    m.box(x - 2.0, x + 2.0, -19.0, 19.0, 46.5, 48.6, "CrateMetal");
  }
  // Center ID stencil plate inside lid well
  m.box(-12.0, 12.0, -9.0, 9.0, 46.5, 48.0, "CrateSafety");

  // Reinforced corner bumpers (8 corners: bottom & top) reaching exact 90x55x50 bounds
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const x0 = sx < 0 ? -45.0 : 37.5;
      const x1 = sx < 0 ? -37.5 : 45.0;
      const y0 = sy < 0 ? -27.5 : 20.5;
      const y1 = sy < 0 ? -20.5 : 27.5;
      // Lower corner bumper
      m.chamferZ(x0, x1, y0, y1, 1.5, 11.5, 1.5, 0.5, "CrateSafety");
      // Upper corner bumper
      m.chamferZ(x0, x1, y0, y1, 41.5, 50.0, 1.5, 0.5, "CrateSafety");
      // Vertical bumper guard strap
      const gx0 = sx < 0 ? -44.6 : 42.4;
      const gx1 = sx < 0 ? -42.4 : 44.6;
      const gy0 = sy < 0 ? -27.1 : 24.9;
      const gy1 = sy < 0 ? -24.9 : 27.1;
      m.box(gx0, gx1, gy0, gy1, 11.0, 42.0, "CrateMetal");
    }
  }

  // Front (+Y) heavy compression latch bar assembly
  for (const x of [-20, 20]) {
    m.box(x - 4.0, x + 4.0, 25.8, 27.4, 31.0, 44.5, "CrateMetal");
    m.box(x - 2.4, x + 2.4, 26.8, 27.5, 33.0, 42.5, "CrateSafety");
  }
  // Horizontal latch crossbar connecting both clasps
  m.cylinderX(-21.5, 21.5, 26.4, 38.2, 1.0, 1.0, 12, "CrateMetal");
  // Central padlock / seal hasp
  m.box(-4.0, 4.0, 25.8, 27.4, 34.5, 42.0, "CrateMetal");

  // Rear (-Y) heavy hinge knuckles
  for (const x of [-24, 0, 24]) {
    m.box(x - 4.5, x + 4.5, -27.2, -25.8, 35.5, 42.5, "CrateMetal");
    m.cylinderX(x - 5.2, x + 5.2, -26.4, 39.0, 1.0, 1.0, 12, "CrateMetal");
  }

  // Side (-X and +X) industrial tubular handle rails with mounting brackets
  for (const sx of [-1, 1]) {
    const bx0 = sx < 0 ? -44.2 : 42.2;
    const bx1 = sx < 0 ? -42.2 : 44.2;
    for (const y of [-11.5, 11.5]) {
      m.box(bx0, bx1, y - 2.2, y + 2.2, 23.0, 29.0, "CrateMetal");
    }
    const barX = sx < 0 ? -43.6 : 43.6;
    m.cylinderY(-12.5, 12.5, barX, 26.0, 1.0, 12, "CrateMetal");
    // Rubberized grip sleeve on center of handle
    m.cylinderY(-6.5, 6.5, barX, 26.0, 1.35, 12, "CrateSeal");
  }

  // Side fastener bolts on lid rim
  for (const x of [-30, 0, 30]) {
    m.cylinderY(-26.3, -25.7, x, 43.5, 1.0, 10, "CrateMetal");
    m.cylinderY(25.7, 26.3, x, 43.5, 1.0, 10, "CrateMetal");
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 2. SM_PressureRivetCarbine (~75 x 12 x 24 cm, pointing +X)
// Hard-sci-fi industrial repair-yard pressure rivet carbine:
// heavy cylindrical pneumatic barrel, pressure canister under-rail,
// ribbed receiver housing, rear stock/grip, iron sight rail.
// ---------------------------------------------------------------------------
function buildPressureRivetCarbine() {
  const m = new PropMesh(
    "SM_PressureRivetCarbine",
    "pointing +X, +Z up; grip near origin; 75x12x24 cm"
  );

  // Rear stock buttplate & skeletal girder stock (X: -22..-4)
  m.chamferX(-22.0, -19.5, -2.4, 2.4, -5.5, 7.5, 0.8, 0.3, "WeaponReceiver");
  // Upper stock comb rail
  m.box(-20.0, -3.0, -1.8, 1.8, 4.2, 7.2, "WeaponReceiver");
  // Lower angled stock strut
  m.prismXZ(
    [[-20.0, -4.5], [-19.5, -2.2], [-3.5, 1.8], [-3.5, -0.4]],
    -1.3, 1.3, "WeaponMetal"
  );
  // Stock reinforcement cross-web
  m.box(-14.5, -12.5, -1.5, 1.5, -2.5, 4.5, "WeaponMetal");

  // Main ribbed receiver housing (X: -4..26, Y: -4.2..4.2, Z: -0.5..9.2)
  m.chamferX(-4.0, 26.0, -4.2, 4.2, -0.5, 9.2, 1.4, 0.5, "WeaponReceiver");

  // External cooling / structural ribs along both sides of receiver (reach Y = +-5.0)
  for (let x = 0; x <= 22; x += 3.6) {
    m.box(x, x + 1.6, -5.0, 5.0, 1.2, 7.8, "WeaponReceiver");
  }

  // Side pneumatic bolt / charging lever on +Y side and pressure manifold valve on -Y (Y: -6..6)
  m.box(5.0, 14.0, 4.0, 5.2, 4.6, 6.8, "WeaponMetal");
  m.cylinderY(4.4, 6.0, 7.2, 5.7, 1.0, 12, "WeaponMetal");
  // Left-side pressure relief manifold & regulator dial (-Y to -6.0)
  m.cylinderY(-6.0, -4.2, 11.5, 4.5, 1.8, 14, "WeaponCanister");
  m.cylinderY(-6.0, -5.5, 11.5, 4.5, 1.1, 12, "WeaponMetal");

  // Rear receiver pressure-ready indicator bar (emissive accent)
  m.box(-4.2, -3.5, -2.2, 2.2, 7.4, 8.6, "WeaponAccent");
  m.box(1.5, 8.5, -4.4, 4.4, 7.6, 8.4, "WeaponAccent");

  // Angled pistol grip (Z down to -11.0) & heavy industrial trigger guard
  m.prismXZ(
    [[-3.2, -11.0], [1.6, -11.0], [4.2, -0.2], [-0.8, -0.2]],
    -1.9, 1.9, "WeaponReceiver"
  );
  // Grip texture plates
  m.prismXZ(
    [[-2.2, -9.8], [0.8, -9.8], [2.8, -1.6], [-0.2, -1.6]],
    -2.2, 2.2, "WeaponMetal"
  );
  // Trigger guard loop & industrial trigger blade
  m.box(2.5, 10.2, -1.2, 1.2, -5.2, -4.2, "WeaponMetal");
  m.box(9.2, 10.2, -1.2, 1.2, -4.5, -0.3, "WeaponMetal");
  m.box(4.8, 6.2, -0.5, 0.5, -3.6, -0.4, "WeaponCanister");

  // Forward handguard / pneumatic shroud (X: 25.5..42.5)
  m.chamferX(25.5, 42.5, -3.4, 3.4, 0.8, 8.4, 1.2, 0.4, "WeaponReceiver");
  for (let x = 28.0; x <= 39.5; x += 3.8) {
    m.box(x, x + 1.5, -3.9, 3.9, 2.0, 7.2, "WeaponMetal");
  }

  // Heavy cylindrical pneumatic barrel pointing +X (X: 25.0..53.0, centered Y=0, Z=5.2)
  m.latheX(
    [
      [25.0, 2.4],
      [42.2, 2.4],
      [42.6, 2.8], // barrel collar step
      [44.8, 2.8],
      [45.2, 2.1], // exposed heavy barrel tube
      [49.4, 2.1],
      [49.7, 2.6], // muzzle rivet-guide compensator
      [52.6, 2.6],
      [53.0, 2.0]  // chamfered muzzle crown
    ],
    0, 5.2, 20, "WeaponMetal"
  );
  // Barrel cooling collar fins
  for (const x of [46.0, 47.6]) {
    m.cylinderX(x, x + 0.7, 0, 5.2, 2.55, 2.55, 16, "WeaponReceiver");
  }

  // Under-rail mount + pressurized pneumatic canister (X: 14.0..41.0, Z around -2.6)
  m.box(14.5, 40.5, -2.0, 2.0, -0.9, 0.9, "WeaponMetal");
  // Under-rail cylindrical pressure canister (reaches Z = -6.0)
  m.latheX(
    [
      [14.5, 1.6],
      [16.0, 2.9],
      [37.8, 2.9],
      [39.8, 2.3],
      [41.5, 1.3]
    ],
    0, -3.1, 20, "WeaponCanister"
  );
  // Twin steel retention clamps around canister
  for (const x of [19.5, 34.5]) {
    m.cylinderX(x, x + 2.0, 0, -3.1, 3.2, 3.2, 16, "WeaponMetal");
  }
  // Pneumatic feed hose elbow connecting canister front into barrel block
  m.box(38.5, 41.2, -1.1, 1.1, -2.5, 3.2, "WeaponMetal");

  // Top iron sight rail (X: -2.0..41.0, Z: 9.0..10.6)
  m.box(-2.0, 41.0, -1.6, 1.6, 9.0, 10.6, "WeaponMetal");
  // Rail cross-slots
  for (let x = 0.0; x <= 38.0; x += 3.2) {
    m.box(x, x + 1.4, -1.9, 1.9, 10.0, 10.8, "WeaponMetal");
  }
  // Rear iron aperture sight housing (Z up to 13.0)
  m.box(-1.5, 3.5, -2.1, -0.9, 10.4, 13.0, "WeaponMetal");
  m.box(-1.5, 3.5, 0.9, 2.1, 10.4, 13.0, "WeaponMetal");
  m.box(-1.5, 3.5, -2.1, 2.1, 12.2, 13.0, "WeaponMetal");
  // Front iron sight hood & blade post (Z up to 13.0)
  m.box(37.5, 40.5, -1.9, -1.1, 10.4, 12.8, "WeaponMetal");
  m.box(37.5, 40.5, 1.1, 1.9, 10.4, 12.8, "WeaponMetal");
  m.box(38.4, 39.6, -0.35, 0.35, 10.4, 13.0, "WeaponCanister");

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 3. SM_ExtractionTerminal (~70 depth X x 110 width Y x 210 height Z cm)
// Hard-sci-fi airlock return beacon / bulkhead console with angled display
// housing, status light frame, side stanchions, heavy deck plinth.
// Front faces +X; deck base at Z = 0.
// ---------------------------------------------------------------------------
function buildExtractionTerminal() {
  const m = new PropMesh(
    "SM_ExtractionTerminal",
    "front +X, Z=0 deck base; 70x110x210 cm (110 wide x 70 deep x 210 tall)"
  );

  // Heavy deck plinth (X: -35..35, Y: -55..55, Z: 0..24)
  m.chamferZ(-35.0, 35.0, -55.0, 55.0, 0.0, 16.0, 5.0, 1.5, "TerminalHull");
  m.chamferZ(-32.0, 32.0, -51.0, 51.0, 15.5, 24.0, 4.0, 1.0, "TerminalHull");
  // Hazard safety trim strips on plinth front & sides
  m.box(31.5, 34.2, -46.0, 46.0, 3.0, 9.5, "TerminalSafety");
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -54.2 : 51.5;
    const y1 = sy < 0 ? -51.5 : 54.2;
    m.box(-28.0, 28.0, y0, y1, 3.0, 9.5, "TerminalSafety");
  }
  // 4 deck anchor bolts on plinth corners
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      m.cylinderZ(15.5, 19.0, sx * 28.5, sy * 47.0, 2.2, 2.2, 12, "TerminalMetal");
    }
  }

  // Rear bulkhead equipment column (X: -32..6, Y: -44..44, Z: 23.5..178)
  m.chamferZ(-32.0, 6.0, -44.0, 44.0, 23.5, 178.0, 4.0, 1.2, "TerminalHull");
  // Rear cooling louvre ribs (-X face)
  for (let z = 42; z <= 154; z += 14) {
    m.box(-33.8, -31.5, -34.0, 34.0, z, z + 5.0, "TerminalMetal");
  }

  // Twin heavy side stanchions framing the terminal (Y: +-44..+-53, Z: 23..206)
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -53.0 : 44.0;
    const y1 = sy < 0 ? -44.0 : 53.0;
    m.chamferZ(-26.0, 22.0, y0, y1, 23.0, 108.0, 2.0, 0.8, "TerminalMetal");
    // Upper stanchion post continuing up to beacon crown
    m.chamferZ(-24.0, 12.0, y0 + 1.0, y1 - 1.0, 107.0, 204.0, 1.8, 0.7, "TerminalMetal");
    // Vertical glowing status strip inset on outer stanchion front edge
    const by0 = sy < 0 ? -50.8 : 46.2;
    const by1 = sy < 0 ? -46.2 : 50.8;
    m.box(10.8, 13.0, by0, by1, 114.0, 192.0, "TerminalBeacon");
  }

  // Lower front console pedestal & access hatch (X: 5..26, Y: -40..40, Z: 23.5..92)
  m.chamferZ(5.0, 26.0, -40.0, 40.0, 23.5, 92.0, 3.0, 1.0, "TerminalHull");
  m.box(25.2, 27.2, -31.0, 31.0, 34.0, 82.0, "TerminalMetal");
  m.box(26.8, 28.2, -24.0, 24.0, 56.0, 62.0, "TerminalSafety");

  // Angled console keyboard / control deck (sloped forward toward +X, Z: 90..110)
  m.prismXZ(
    [[4.0, 90.0], [33.5, 90.0], [33.5, 97.5], [14.0, 110.0], [4.0, 110.0]],
    -42.0, 42.0, "TerminalHull"
  );
  // Recessed keypad / tactile switch bezel on sloped control deck
  m.prismXZ(
    [[14.5, 109.2], [31.5, 98.2], [32.6, 99.8], [15.6, 110.8]],
    -30.0, 12.0, "TerminalMetal"
  );
  // Airlock manual-override lever on right side of console (+Y side)
  m.box(19.0, 27.0, 20.0, 34.0, 99.5, 106.5, "TerminalMetal");
  m.cylinderY(22.0, 32.0, 25.5, 110.5, 2.0, 12, "TerminalSafety");

  // Angled primary display housing (sloped back for eye-level FPS readability, Z: 108..168)
  m.prismXZ(
    [[4.0, 108.0], [22.0, 108.0], [11.0, 168.0], [4.0, 168.0]],
    -42.0, 42.0, "TerminalHull"
  );
  // Metallic display bezel frame
  m.prismXZ(
    [[18.0, 113.0], [22.4, 113.0], [12.8, 164.0], [8.4, 164.0]],
    -37.0, 37.0, "TerminalMetal"
  );
  // Glowing emerald-cyan extraction status display screen
  m.prismXZ(
    [[19.8, 116.5], [22.8, 116.5], [14.2, 160.5], [11.2, 160.5]],
    -33.0, 33.0, "TerminalBeacon"
  );

  // Protective top hood / visor shielding the angled display
  m.prismXZ(
    [[-10.0, 167.0], [23.0, 167.0], [25.0, 173.5], [-10.0, 177.0]],
    -44.0, 44.0, "TerminalMetal"
  );

  // Upper airlock return beacon / status light frame (Z: 176..210)
  // Top structural crossbeam crown reaching exact Z = 210
  m.chamferZ(-24.0, 18.0, -52.0, 52.0, 198.0, 210.0, 3.0, 1.2, "TerminalHull");
  // Beacon light bar housing & protective side brackets
  m.box(-16.0, 16.0, -42.0, 42.0, 176.0, 182.0, "TerminalMetal");
  // Main glowing extraction beacon light bar (visible from front +X and rear -X!)
  m.chamferZ(-10.0, 16.5, -39.0, 39.0, 181.5, 198.5, 1.5, 0.5, "TerminalBeacon");
  // Protective vertical guard bars across beacon light frame
  for (const y of [-24, 0, 24]) {
    m.box(15.2, 18.0, y - 1.5, y + 1.5, 178.0, 200.0, "TerminalMetal");
  }
  // Top communication transponder stub antennas
  for (const y of [-36, 36]) {
    m.cylinderZ(206.0, 210.0, -6.0, y, 2.6, 2.0, 12, "TerminalMetal");
  }

  m.save();
  return m;
}

function writeMtl() {
  const mtlPath = path.join(outDir, "ShipProps.mtl");
  const content = `# Original hard-sci-fi gameplay prop material slots
newmtl CrateBody
Kd 0.24 0.27 0.26
Ks 0.14 0.14 0.14
Ns 32
newmtl CrateMetal
Kd 0.45 0.47 0.48
Ks 0.35 0.35 0.35
Ns 60
newmtl CrateSafety
Kd 0.65 0.41 0.13
Ks 0.16 0.16 0.16
Ns 30
newmtl CrateSeal
Kd 0.10 0.11 0.12
Ks 0.05 0.05 0.05
Ns 12
newmtl WeaponReceiver
Kd 0.18 0.20 0.22
Ks 0.22 0.22 0.22
Ns 48
newmtl WeaponMetal
Kd 0.46 0.49 0.50
Ks 0.40 0.40 0.40
Ns 72
newmtl WeaponCanister
Kd 0.66 0.42 0.14
Ks 0.24 0.24 0.24
Ns 42
newmtl WeaponAccent
Kd 0.12 0.85 0.72
Ks 0.30 0.30 0.30
Ns 64
newmtl TerminalHull
Kd 0.26 0.29 0.29
Ks 0.14 0.14 0.14
Ns 32
newmtl TerminalMetal
Kd 0.44 0.46 0.47
Ks 0.34 0.34 0.34
Ns 58
newmtl TerminalSafety
Kd 0.65 0.41 0.13
Ks 0.16 0.16 0.16
Ns 30
newmtl TerminalBeacon
Kd 0.10 0.90 0.74
Ks 0.35 0.35 0.35
Ns 80
`;
  fs.writeFileSync(mtlPath, content, "utf8");
  return mtlPath;
}

function validateObj(name, expectedMin, expectedMax) {
  const filePath = path.join(outDir, `${name}.obj`);
  const mtlText = fs.readFileSync(path.join(outDir, "ShipProps.mtl"), "utf8");
  const mtlNames = new Set([...mtlText.matchAll(/^newmtl (\S+)/gm)].map(m => m[1]));
  const lines = fs.readFileSync(filePath, "utf8").split(/\r?\n/);
  const verts = [], uvs = [], norms = [], used = new Set();
  let triangles = 0, active = null;
  assert(lines.includes("mtllib ShipProps.mtl"), `${name}: missing mtllib`);
  for (const line of lines) {
    const [tag, ...vals] = line.trim().split(/\s+/);
    if (!tag || tag.startsWith("#") || tag === "o" || tag === "mtllib") continue;
    if (tag === "v" || tag === "vt" || tag === "vn") {
      const nums = vals.map(Number);
      assert(nums.every(Number.isFinite), `${name}: non-finite ${tag}`);
      if (tag === "v") { assert.equal(nums.length, 3); verts.push(nums); }
      if (tag === "vt") { assert.equal(nums.length, 2); uvs.push(nums); }
      if (tag === "vn") {
        assert.equal(nums.length, 3);
        assert(Math.abs(Math.hypot(...nums) - 1) < 1e-4, `${name}: non-unit normal`);
        norms.push(nums);
      }
    } else if (tag === "usemtl") {
      active = vals[0];
      assert(mtlNames.has(active), `${name}: unknown material ${active}`);
      used.add(active);
    } else if (tag === "f") {
      assert(active && vals.length === 3, `${name}: non-triangle face`);
      const refs = vals.map(v => v.split("/").map(Number));
      for (const [vi, ti, ni] of refs) {
        assert(vi >= 1 && vi <= verts.length && ti >= 1 && ti <= uvs.length && ni >= 1 && ni <= norms.length);
      }
      const [a, b, c] = refs.map(([vi]) => verts[vi - 1]);
      const e1 = sub(b, a), e2 = sub(c, a);
      const fn = cross(e1, e2);
      const area2 = Math.hypot(...fn);
      assert(area2 > 1e-6, `${name}: degenerate triangle`);
      const wn = norms[refs[0][2] - 1];
      assert(dot(fn, wn) > 0, `${name}: winding disagrees with normal`);
      const [ta, tb, tc] = refs.map(([, ti]) => uvs[ti - 1]);
      const uvArea2 = Math.abs((tb[0] - ta[0]) * (tc[1] - ta[1]) - (tb[1] - ta[1]) * (tc[0] - ta[0]));
      assert(uvArea2 > 1e-10, `${name}: degenerate UV`);
      assert(Math.abs((uvArea2 * 10000) / area2 - 1) < 0.02, `${name}: non-metric UV density`);
      triangles++;
    }
  }
  const actualMin = [0, 1, 2].map(i => Math.min(...verts.map(v => v[i])));
  const actualMax = [0, 1, 2].map(i => Math.max(...verts.map(v => v[i])));
  for (let i = 0; i < 3; i++) {
    assert(Math.abs(actualMin[i] - expectedMin[i]) < 0.05, `${name}: min[${i}] ${actualMin[i]} != ${expectedMin[i]}`);
    assert(Math.abs(actualMax[i] - expectedMax[i]) < 0.05, `${name}: max[${i}] ${actualMax[i]} != ${expectedMax[i]}`);
  }
  const size = actualMax.map((v, i) => (v - actualMin[i]).toFixed(1));
  console.log(`${name}: ${triangles} tris, ${used.size} slots [${[...used].join(", ")}], size ${size.join("x")} cm OK`);
}

function main() {
  writeMtl();
  buildLootCrate();
  buildPressureRivetCarbine();
  buildExtractionTerminal();
  validateObj("SM_ShipLootCrate", [-45.0, -27.5, 0.0], [45.0, 27.5, 50.0]);
  validateObj("SM_PressureRivetCarbine", [-22.0, -6.0, -11.0], [53.0, 6.0, 13.0]);
  validateObj("SM_ExtractionTerminal", [-35.0, -55.0, 0.0], [35.0, 55.0, 210.0]);
  console.log(`Wrote and verified 3 original gameplay prop OBJs in ${outDir}`);
}

main();

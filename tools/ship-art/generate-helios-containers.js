"use strict";

// Reproducible generator for 8 original Helios Arc hard-sci-fi 3D loot container OBJ meshes
// matching docs/art/containers.png.
// Units: centimetres (1 UV unit = 100 cm), pivot at deck centre (Z = 0 base),
// outward unit normals, triangulated faces, zero degenerate triangles.

const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const OUT_DIR = path.resolve(__dirname, "../../content/ship-art/containers");
fs.mkdirSync(OUT_DIR, { recursive: true });

const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const len3 = (a) => Math.hypot(a[0], a[1], a[2]);
const unit = (a) => {
  const l = len3(a);
  if (l < 1e-8) throw new Error(`Degenerate vector: ${a.join(",")}`);
  return [a[0] / l, a[1] / l, a[2] / l];
};

class ContainerMesh {
  constructor(name, comment) {
    this.name = name;
    this.lines = [
      `# Helios Arc original 3D loot container: ${name}; units cm; Z=0 base; ${comment}`,
      "mtllib HeliosContainers.mtl",
      `o ${name}`,
    ];
    this.v = 0;
    this.vt = 0;
    this.vn = 0;
    this.triangles = 0;
    this.degenerateTris = 0;
    this.usedMaterials = new Set();
    this.min = [Infinity, Infinity, Infinity];
    this.max = [-Infinity, -Infinity, -Infinity];
  }

  _track(p) {
    for (let i = 0; i < 3; i++) {
      if (!Number.isFinite(p[i])) throw new Error(`Non-finite vertex on ${this.name}`);
      if (p[i] < this.min[i]) this.min[i] = p[i];
      if (p[i] > this.max[i]) this.max[i] = p[i];
    }
  }

  face(points, material) {
    const e1 = sub(points[1], points[0]);
    const e2 = sub(points[2], points[0]);
    const cr = cross(e1, e2);
    if (len3(cr) < 1e-7) {
      this.degenerateTris++;
      throw new Error(`Degenerate face in ${this.name}`);
    }
    const u = unit(e1);
    const n = unit(cr);
    const v = cross(n, u);
    const uvs = points.map((p) => {
      const d = sub(p, points[0]);
      return [dot(d, u) / 100, dot(d, v) / 100];
    });
    this.usedMaterials.add(material);
    this.lines.push(`usemtl ${material}`);
    for (const p of points) {
      this._track(p);
      this.lines.push(`v ${p.map((x) => x.toFixed(5)).join(" ")}`);
    }
    for (const uv of uvs) {
      this.lines.push(`vt ${uv.map((x) => x.toFixed(6)).join(" ")}`);
    }
    this.lines.push(`vn ${n.map((x) => x.toFixed(6)).join(" ")}`);
    for (let i = 1; i < points.length - 1; i++) {
      const triCr = cross(sub(points[i], points[0]), sub(points[i + 1], points[0]));
      if (len3(triCr) < 1e-7) this.degenerateTris++;
      const tri = [0, i, i + 1].map((k) => `${this.v + k + 1}/${this.vt + k + 1}/${this.vn + 1}`);
      this.lines.push(`f ${tri.join(" ")}`);
      this.triangles++;
    }
    this.v += points.length;
    this.vt += points.length;
    this.vn += 1;
  }

  box(x0, x1, y0, y1, z0, z1, material) {
    assert(x1 > x0 && y1 > y0 && z1 > z0, `Invalid box on ${this.name}: [${x0},${x1}] [${y0},${y1}] [${z0},${z1}]`);
    const p = [
      [x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0],
      [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1],
    ];
    this.face([p[0], p[3], p[2], p[1]], material); // -Z
    this.face([p[4], p[5], p[6], p[7]], material); // +Z
    this.face([p[0], p[1], p[5], p[4]], material); // -Y
    this.face([p[2], p[3], p[7], p[6]], material); // +Y
    this.face([p[0], p[4], p[7], p[3]], material); // -X
    this.face([p[1], p[2], p[6], p[5]], material); // +X
  }

  chamferZ(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (z, inset) => {
      const a = x0 + inset, b = x1 - inset, c = y0 + inset, d = y1 - inset;
      const k = Math.max(0.05, corner - inset);
      return [
        [a + k, c, z], [b - k, c, z], [b, c + k, z], [b, d - k, z],
        [b - k, d, z], [a + k, d, z], [a, d - k, z], [a, c + k, z],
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

  cylinderY(y0, y1, cx, cz, r, segments, material) {
    const ring0 = [], ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cx + r * ca, y0, cz + r * sa]);
      ring1.push([cx + r * ca, y1, cz + r * sa]);
    }
    this.face(ring0, material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring1[i], ring1[j], ring0[j]], material);
    }
    this.face([...ring1].reverse(), material);
  }

  save() {
    const filePath = path.join(OUT_DIR, `${this.name}.obj`);
    fs.writeFileSync(filePath, this.lines.join("\n") + "\n", "utf8");
    return filePath;
  }
}

// ===========================================================================
// 1. SM_Container_WeaponCrate (130 x 45 x 38 cm)
// Long reinforced tactical rifle case with amber latches & side carry handles
// ===========================================================================
function buildWeaponCrate() {
  const m = new ContainerMesh("SM_Container_WeaponCrate", "130x45x38 cm reinforced tactical rifle case");

  // Deck skid rails (Z: 0..2.8)
  for (const x of [-48, 0, 48]) {
    m.chamferZ(x - 10, x + 10, -20.5, 20.5, 0, 2.8, 1.5, 0.4, "ContainerMetal");
  }
  m.box(-56, 56, -18.5, 18.5, 1.4, 2.8, "ContainerMetal");

  // Lower case shell (Z: 2.8..25.5)
  m.chamferZ(-63.0, 63.0, -21.2, 21.2, 2.8, 25.5, 2.8, 0.8, "ContainerBody");

  // Vertical reinforcement ribs on front (+Y) and rear (-Y)
  for (const x of [-46, -28, -10, 10, 28, 46]) {
    m.box(x - 1.8, x + 1.8, 21.0, 22.1, 5.0, 24.0, "ContainerBody");
    m.box(x - 1.8, x + 1.8, -22.1, -21.0, 5.0, 24.0, "ContainerBody");
  }

  // Waterproof gasket seam (Z: 25.0..27.4)
  m.chamferZ(-63.5, 63.5, -21.6, 21.6, 25.0, 27.4, 2.8, 0.35, "ContainerMetal");

  // Upper beveled lid (Z: 27.2..38.0) with recessed tactical channels
  m.chamferZ(-63.0, 63.0, -21.2, 21.2, 27.2, 35.0, 2.8, 0.7, "ContainerBody");
  // Perimeter raised frame on lid top
  m.box(-61.5, 61.5, -20.2, -14.5, 34.8, 38.0, "ContainerBody");
  m.box(-61.5, 61.5, 14.5, 20.2, 34.8, 38.0, "ContainerBody");
  m.box(-61.5, -53.5, -14.5, 14.5, 34.8, 38.0, "ContainerBody");
  m.box(53.5, 61.5, -14.5, 14.5, 34.8, 38.0, "ContainerBody");
  // Cross stiffener ribs across lid deck
  for (const x of [-34, -12, 12, 34]) {
    m.box(x - 2.2, x + 2.2, -14.5, 14.5, 34.8, 37.2, "ContainerMetal");
  }
  // Center armory stencil plaque
  m.box(-9.0, 9.0, -6.5, 6.5, 34.8, 36.2, "ContainerSafety");

  // Corner shock guards (reaching exact X:+-65, Y:+-22.5, Z:38)
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const x0 = sx < 0 ? -64.4 : 58.0;
      const x1 = sx < 0 ? -58.0 : 64.4;
      const y0 = sy < 0 ? -22.5 : 16.5;
      const y1 = sy < 0 ? -16.5 : 22.5;
      m.chamferZ(x0, x1, y0, y1, 1.5, 8.5, 1.2, 0.4, "ContainerMetal");
      m.chamferZ(x0, x1, y0, y1, 31.5, 38.0, 1.2, 0.4, "ContainerMetal");
    }
  }

  // 4 front (+Y) amber tactical compression latches
  for (const x of [-42, -16, 16, 42]) {
    m.box(x - 3.6, x + 3.6, 21.0, 22.3, 20.5, 32.0, "ContainerMetal");
    m.box(x - 2.2, x + 2.2, 21.8, 22.5, 22.0, 30.5, "ContainerSafety");
  }

  // Rear (-Y) hinge barrels
  for (const x of [-44, -15, 15, 44]) {
    m.box(x - 4.0, x + 4.0, -22.5, -21.0, 23.5, 29.5, "ContainerMetal");
    m.cylinderX(x - 4.6, x + 4.6, -21.6, 26.4, 0.9, 0.9, 10, "ContainerMetal");
  }

  // Side (-X and +X) carry handles reaching exact +-65 cm
  for (const sx of [-1, 1]) {
    const bx0 = sx < 0 ? -64.0 : 62.2;
    const bx1 = sx < 0 ? -62.2 : 64.0;
    for (const y of [-9.5, 9.5]) {
      m.box(bx0, bx1, y - 2.0, y + 2.0, 15.0, 20.5, "ContainerMetal");
    }
    const barX = sx < 0 ? -63.9 : 63.9;
    m.cylinderY(-10.5, 10.5, barX, 17.8, 0.85, 12, "ContainerMetal");
    m.cylinderY(-5.5, 5.5, barX, 17.8, 1.1, 12, "ContainerSafety");
  }

  // Front center fold-down carry handle
  for (const x of [-6.0, 6.0]) {
    m.box(x - 1.4, x + 1.4, 21.0, 22.4, 13.5, 17.5, "ContainerMetal");
  }
  m.cylinderX(-6.8, 6.8, 21.8, 15.5, 0.7, 0.7, 10, "ContainerMetal");

  m.save();
  return m;
}

// ===========================================================================
// 2. SM_Container_FootLocker (95 x 50 x 48 cm)
// Heavy military steel foot locker with recessed lid & front hasp
// ===========================================================================
function buildFootLocker() {
  const m = new ContainerMesh("SM_Container_FootLocker", "95x50x48 cm heavy military steel foot locker");

  // Bottom steel runners (Z: 0..3.0)
  for (const x of [-34, 34]) {
    m.box(x - 8, x + 8, -23.5, 23.5, 0, 3.0, "ContainerMetal");
  }
  m.box(-26, 26, -22.0, 22.0, 1.5, 3.0, "ContainerMetal");

  // Main welded steel trunk body (Z: 3.0..37.5)
  m.chamferZ(-46.2, 46.2, -23.8, 23.8, 3.0, 37.5, 2.0, 0.6, "ContainerBody");

  // Horizontal swage reinforcement bands around trunk
  for (const z of [11.0, 26.5]) {
    m.box(-46.8, 46.8, -24.3, 24.3, z, z + 2.4, "ContainerMetal");
  }

  // Corner steel angle straps (8 corners)
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const x0 = sx < 0 ? -47.2 : 42.2;
      const x1 = sx < 0 ? -42.2 : 47.2;
      const y0 = sy < 0 ? -24.8 : 19.8;
      const y1 = sy < 0 ? -19.8 : 24.8;
      m.box(x0, x1, y0, y1, 2.5, 38.0, "ContainerMetal");
      m.box(x0, x1, y0, y1, 39.0, 48.0, "ContainerMetal");
    }
  }

  // Lid gasket seam (Z: 37.2..39.2)
  m.box(-46.6, 46.6, -24.2, 24.2, 37.2, 39.2, "ContainerMetal");

  // Recessed steel lid (Z: 39.0..48.0)
  m.chamferZ(-46.4, 46.4, -24.0, 24.0, 39.0, 45.2, 2.0, 0.5, "ContainerBody");
  // Raised perimeter lip forming recessed top tray
  m.box(-46.0, 46.0, -23.6, -18.5, 45.0, 48.0, "ContainerBody");
  m.box(-46.0, 46.0, 18.5, 23.6, 45.0, 48.0, "ContainerBody");
  m.box(-46.0, -40.5, -18.5, 18.5, 45.0, 48.0, "ContainerBody");
  m.box(40.5, 46.0, -18.5, 18.5, 45.0, 48.0, "ContainerBody");
  // Lid cross ribs
  for (const x of [-20, 0, 20]) {
    m.box(x - 1.8, x + 1.8, -18.5, 18.5, 45.0, 46.8, "ContainerMetal");
  }

  // Front (+Y) center padlock hasp + twin flanking draw-latches (reaching +25.0)
  m.box(-4.2, 4.2, 23.6, 25.0, 32.0, 43.0, "ContainerSafety");
  m.box(-2.2, 2.2, 24.2, 25.0, 34.0, 38.5, "ContainerMetal");
  for (const x of [-26, 26]) {
    m.box(x - 3.2, x + 3.2, 23.6, 24.9, 33.5, 43.0, "ContainerMetal");
    m.box(x - 1.8, x + 1.8, 24.3, 25.0, 35.0, 41.5, "ContainerSafety");
  }

  // Rear (-Y) hinges reaching -25.0
  for (const x of [-30, 0, 30]) {
    m.box(x - 4.0, x + 4.0, -25.0, -23.6, 35.0, 42.0, "ContainerMetal");
    m.cylinderX(x - 4.5, x + 4.5, -24.3, 38.5, 0.7, 0.7, 10, "ContainerMetal");
  }

  // Heavy side steel bail handles reaching X = +-47.5
  for (const sx of [-1, 1]) {
    const px0 = sx < 0 ? -47.0 : 45.6;
    const px1 = sx < 0 ? -45.6 : 47.0;
    m.box(px0, px1, -11.0, 11.0, 21.0, 29.0, "ContainerMetal");
    const bx = sx < 0 ? -46.8 : 46.8;
    m.cylinderY(-8.5, 8.5, bx, 23.5, 0.7, 10, "ContainerSafety");
  }

  m.save();
  return m;
}

// ===========================================================================
// 3. SM_Container_LockerMulti (150 x 55 x 200 cm)
// 3-bay vertical crew locker bank with louver vents & handles
// ===========================================================================
function buildLockerMulti() {
  const m = new ContainerMesh("SM_Container_LockerMulti", "150x55x200 cm 3-bay vertical crew locker bank");

  // Recessed kick-plinth base (Z: 0..8)
  m.box(-74.0, 74.0, -26.5, 23.5, 0, 8.0, "ContainerMetal");
  // Toe-kick reinforcement rail
  m.box(-75.0, 75.0, -27.5, -25.5, 0, 8.0, "ContainerMetal");

  // Outer structural steel shell (Z: 8..194)
  // Rear wall
  m.box(-75.0, 75.0, -27.5, -24.0, 8.0, 196.0, "ContainerMetal");
  // Left and right side walls
  m.box(-75.0, -71.5, -24.0, 25.5, 8.0, 196.0, "ContainerMetal");
  m.box(71.5, 75.0, -24.0, 25.5, 8.0, 196.0, "ContainerMetal");
  // Bottom shelf & top cap cornice (reaching Z=200)
  m.box(-75.0, 75.0, -27.5, 25.5, 8.0, 12.0, "ContainerMetal");
  m.box(-75.0, 75.0, -27.5, 26.5, 194.0, 200.0, "ContainerMetal");
  // Top ventilation hood cap
  m.chamferZ(-72.0, 72.0, -24.5, 22.5, 196.0, 200.0, 1.5, 0.5, "ContainerBody");

  // 2 internal bay mullions separating the 3 locker bays
  for (const x of [-25.0, 25.0]) {
    m.box(x - 1.8, x + 1.8, -24.0, 25.5, 12.0, 194.0, "ContainerMetal");
  }

  // 3 full-height recessed steel doors (Bays centered at -49.2, 0, +49.2)
  const bayCenters = [-49.2, 0.0, 49.2];
  for (const cx of bayCenters) {
    // Door backing slab (front at Y=25.8)
    m.box(cx - 21.8, cx + 21.8, 22.5, 25.8, 13.5, 192.5, "ContainerBody");
    // Beveled door border ribs
    m.box(cx - 21.8, cx + 21.8, 25.4, 26.4, 189.5, 192.5, "ContainerMetal");
    m.box(cx - 21.8, cx + 21.8, 25.4, 26.4, 13.5, 16.5, "ContainerMetal");

    // Upper louver vent slats (6 angled-look horizontal ribs)
    for (let i = 0; i < 6; i++) {
      const z = 166.0 + i * 3.2;
      m.box(cx - 14.5, cx + 14.5, 25.6, 26.8, z, z + 1.5, "ContainerMetal");
    }
    // Lower louver vent slats (5 horizontal ribs)
    for (let i = 0; i < 5; i++) {
      const z = 23.0 + i * 3.2;
      m.box(cx - 14.5, cx + 14.5, 25.6, 26.8, z, z + 1.5, "ContainerMetal");
    }

    // Crew ID nameplate frame above mid-line
    m.box(cx - 9.0, cx + 9.0, 25.6, 26.5, 148.0, 155.0, "ContainerSafety");

    // Vertical latch pocket + pull handle on right side of each door (reaching Y=27.5)
    const hx = cx + 16.2;
    m.box(hx - 2.6, hx + 2.6, 25.5, 26.5, 96.0, 118.0, "ContainerMetal");
    m.box(hx - 1.1, hx + 1.1, 26.2, 27.5, 100.0, 114.0, "ContainerSafety");

    // External door hinge knuckles on left edge of each door
    for (const hz of [36.0, 104.0, 172.0]) {
      m.cylinderZ(hz - 2.8, hz + 2.8, cx - 21.6, 26.1, 0.9, 0.9, 10, "ContainerMetal");
    }
  }

  // Side vertical reinforcement channels
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -75.0 : 73.5;
    const x1 = sx < 0 ? -73.5 : 75.0;
    for (const y of [-14.0, 10.0]) {
      m.box(x0, x1, y - 2.0, y + 2.0, 14.0, 190.0, "ContainerBody");
    }
  }

  m.save();
  return m;
}

// ===========================================================================
// 4. SM_Container_MedicalStorage (75 x 55 x 135 cm)
// Refrigerated colony medical cabinet with recessed glass door & cross plaque
// ===========================================================================
function buildMedicalStorage() {
  const m = new ContainerMesh("SM_Container_MedicalStorage", "75x55x135 cm refrigerated colony medical cabinet");

  // 4 rubber leveling feet (Z: 0..3.5)
  for (const x of [-31, 31]) {
    for (const y of [-21, 21]) {
      m.cylinderZ(0, 3.5, x, y, 3.2, 3.6, 12, "ContainerMetal");
    }
  }

  // Bottom compressor plinth & cooling grille (Z: 3.5..20.0)
  m.chamferZ(-37.0, 37.0, -27.0, 25.0, 3.5, 20.0, 2.0, 0.6, "ContainerMetal");
  for (let i = 0; i < 4; i++) {
    const z = 6.5 + i * 2.8;
    m.box(-28.0, 28.0, 24.8, 26.2, z, z + 1.3, "ContainerBody");
  }

  // Main insulated medical cabinet body (Z: 20.0..128.0)
  m.chamferZ(-37.5, 37.5, -27.5, 22.5, 20.0, 128.0, 2.5, 0.8, "ContainerClean");

  // Top refrigeration header hood + digital temperature bar (Z: 127.0..135.0)
  m.chamferZ(-37.5, 37.5, -27.5, 25.5, 127.0, 135.0, 2.2, 0.6, "ContainerMetal");
  // Recessed temperature readout screen
  m.box(-18.0, 18.0, 25.0, 26.3, 129.0, 133.2, "ContainerAccent");

  // Front insulated door outer frame (Y: 22.2..26.0, Z: 22.0..125.5)
  // Top, bottom, left, right rails framing a recessed glass viewport
  m.box(-35.5, 35.5, 22.2, 26.0, 22.0, 62.0, "ContainerClean");   // solid lower door panel
  m.box(-35.5, 35.5, 22.2, 26.0, 117.5, 125.5, "ContainerClean"); // top rail
  m.box(-35.5, -27.0, 22.2, 26.0, 62.0, 117.5, "ContainerClean"); // left stile
  m.box(27.0, 35.5, 22.2, 26.0, 62.0, 117.5, "ContainerClean");   // right stile
  // Metal trim surround around viewport
  m.box(-27.0, 27.0, 24.4, 26.2, 62.0, 64.5, "ContainerMetal");
  m.box(-27.0, 27.0, 24.4, 26.2, 115.0, 117.5, "ContainerMetal");
  m.box(-27.0, -24.5, 24.4, 26.2, 64.5, 115.0, "ContainerMetal");
  m.box(24.5, 27.0, 24.4, 26.2, 64.5, 115.0, "ContainerMetal");

  // Recessed transparent-look glass door pane
  m.box(-24.5, 24.5, 23.0, 24.6, 64.5, 115.0, "ContainerGlass");

  // Internal visible medical shelves behind glass (relief ribs for depth)
  for (const sz of [78.0, 96.0]) {
    m.box(-23.5, 23.5, 22.2, 23.2, sz, sz + 1.8, "ContainerMetal");
  }

  // Bold raised medical cross emblem plaque on lower solid door panel
  m.box(-14.0, 14.0, 25.6, 26.6, 28.0, 56.0, "ContainerMetal"); // recessed plaque backing
  m.box(-3.6, 3.6, 26.4, 27.3, 31.5, 52.5, "ContainerSafety");  // vertical bar of cross
  m.box(-10.5, 10.5, 26.4, 27.3, 38.4, 45.6, "ContainerSafety");// horizontal bar of cross

  // Vertical heavy medical compression latch handle on right stile (reaching Y=27.5)
  m.box(29.0, 33.0, 25.8, 27.0, 68.0, 72.0, "ContainerMetal");
  m.box(29.0, 33.0, 25.8, 27.0, 96.0, 100.0, "ContainerMetal");
  m.cylinderZ(69.0, 99.0, 31.0, 26.5, 1.0, 1.0, 12, "ContainerMetal");

  // Left-edge heavy hinges
  for (const hz of [34.0, 112.0]) {
    m.cylinderZ(hz - 3.5, hz + 3.5, -35.8, 25.2, 1.1, 1.1, 10, "ContainerMetal");
  }

  m.save();
  return m;
}

// ===========================================================================
// 5. SM_Container_Safe (72 x 68 x 85 cm)
// Armored shipboard vault safe with heavy dial/wheel lock & recessed frame
// ===========================================================================
function buildSafe() {
  const m = new ContainerMesh("SM_Container_Safe", "72x68x85 cm armored shipboard vault safe");

  // Heavy deck-bolted base plinth (Z: 0..5.0)
  m.chamferZ(-35.5, 35.5, -33.5, 31.5, 0, 5.0, 2.0, 0.5, "ContainerMetal");

  // Main thick-walled armored vault body (Z: 5.0..85.0)
  m.chamferZ(-36.0, 36.0, -34.0, 28.0, 5.0, 85.0, 3.0, 1.2, "ContainerBody");

  // Front recessed armored door frame surround (Y: 27.5..32.5)
  m.box(-34.0, 34.0, 27.5, 32.5, 6.0, 13.0, "ContainerMetal");   // bottom sill
  m.box(-34.0, 34.0, 27.5, 32.5, 77.0, 84.0, "ContainerMetal");  // top lintel
  m.box(-34.0, -27.5, 27.5, 32.5, 13.0, 77.0, "ContainerMetal"); // left jamb
  m.box(27.5, 34.0, 27.5, 32.5, 13.0, 77.0, "ContainerMetal");   // right jamb

  // Recessed armored slab door (Y: 27.8..31.0)
  m.chamferZ(-26.8, 26.8, 27.8, 31.0, 13.8, 76.2, 1.4, 0.5, "ContainerBody");

  // Heavy brass/amber circular combination dial & locking wheel on door front (reaching Y=34.0)
  m.cylinderY(30.6, 32.4, 3.0, 45.0, 9.2, 20, "ContainerMetal"); // outer dial bezel
  m.cylinderY(32.0, 33.4, 3.0, 45.0, 6.2, 20, "ContainerSafety"); // amber dial ring
  m.cylinderY(33.0, 34.0, 3.0, 45.0, 2.8, 16, "ContainerMetal"); // central hub
  // 3 radial locking spokes around the wheel hub
  for (let i = 0; i < 3; i++) {
    const a = (i * 2 * Math.PI) / 3 + Math.PI / 6;
    const x0 = 3.0 + Math.cos(a) * 2.0;
    const z0 = 45.0 + Math.sin(a) * 2.0;
    const x1 = 3.0 + Math.cos(a) * 8.0;
    const z1 = 45.0 + Math.sin(a) * 8.0;
    const mx0 = Math.min(x0, x1) - 0.9, mx1 = Math.max(x0, x1) + 0.9;
    const mz0 = Math.min(z0, z1) - 0.9, mz1 = Math.max(z0, z1) + 0.9;
    m.box(mx0, mx1, 32.6, 33.8, mz0, mz1, "ContainerSafety");
  }

  // Digital override keypad panel to the right of the wheel
  m.box(14.5, 24.5, 30.8, 32.4, 38.0, 54.0, "ContainerMetal");
  m.box(16.0, 23.0, 32.2, 32.8, 48.0, 52.5, "ContainerAccent");
  // Keypad button grid
  for (let r = 0; r < 3; r++) {
    for (let c = 0; c < 3; c++) {
      const bx = 16.4 + c * 2.2;
      const bz = 39.5 + r * 2.4;
      m.box(bx, bx + 1.4, 32.2, 32.8, bz, bz + 1.5, "ContainerSafety");
    }
  }

  // Helios emblem relief plaque top-left of door
  m.box(-22.5, -10.5, 30.8, 31.8, 56.0, 68.0, "ContainerSafety");

  // External armored barrel hinges on right side (+X)
  for (const hz of [24.0, 66.0]) {
    m.box(26.0, 33.5, 29.0, 33.2, hz - 4.5, hz + 4.5, "ContainerMetal");
    m.cylinderZ(hz - 5.5, hz + 5.5, 31.2, 31.8, 2.0, 2.0, 14, "ContainerMetal");
  }

  // Side armored lifting lugs
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -36.0 : 34.0;
    const x1 = sx < 0 ? -34.0 : 36.0;
    m.box(x0, x1, -8.0, 8.0, 66.0, 74.0, "ContainerMetal");
  }

  m.save();
  return m;
}

// ===========================================================================
// 6. SM_Container_BiometricCase (78 x 46 x 34 cm)
// Hard-shell biometric security case with glowing cyan scanner pad
// ===========================================================================
function buildBiometricCase() {
  const m = new ContainerMesh("SM_Container_BiometricCase", "78x46x34 cm hard-shell biometric security case");

  // 4 shock-absorbing rubber corner feet (Z: 0..2.5)
  for (const x of [-31, 31]) {
    for (const y of [-16, 16]) {
      m.chamferZ(x - 6, x + 6, y - 5, y + 5, 0, 2.5, 1.2, 0.3, "ContainerMetal");
    }
  }

  // Lower armored polymer/titanium case body (Z: 2.5..22.5)
  m.chamferZ(-38.0, 38.0, -22.0, 22.0, 2.5, 22.5, 3.2, 0.9, "ContainerBody");

  // Exterior structural protective ribs
  for (const x of [-25, -14, 14, 25]) {
    m.box(x - 1.5, x + 1.5, 21.6, 22.7, 5.0, 21.0, "ContainerBody");
    m.box(x - 1.5, x + 1.5, -22.7, -21.6, 5.0, 21.0, "ContainerBody");
  }

  // Hermetic locking collar band (Z: 22.0..24.8)
  m.chamferZ(-38.5, 38.5, -22.4, 22.4, 22.0, 24.8, 3.2, 0.35, "ContainerMetal");

  // Upper beveled lid (Z: 24.6..34.0)
  m.chamferZ(-38.0, 38.0, -22.0, 22.0, 24.6, 31.8, 3.2, 0.8, "ContainerBody");
  // Raised lid armor ribs reaching Z=34.0
  m.box(-34.0, 34.0, -19.5, -14.0, 31.5, 34.0, "ContainerBody");
  m.box(-34.0, 34.0, 14.0, 19.5, 31.5, 34.0, "ContainerBody");
  for (const x of [-22, 0, 22]) {
    m.box(x - 2.4, x + 2.4, -14.0, 14.0, 31.5, 33.4, "ContainerMetal");
  }

  // 4 reinforced corner armor bumpers reaching X=+-39.0, Y=+-23.0
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const x0 = sx < 0 ? -39.0 : 32.5;
      const x1 = sx < 0 ? -32.5 : 39.0;
      const y0 = sy < 0 ? -23.0 : 17.0;
      const y1 = sy < 0 ? -17.0 : 23.0;
      m.chamferZ(x0, x1, y0, y1, 2.0, 10.0, 1.5, 0.4, "ContainerMetal");
      m.chamferZ(x0, x1, y0, y1, 26.5, 34.0, 1.5, 0.4, "ContainerMetal");
    }
  }

  // Front-center BIOMETRIC SCANNER MODULE housing + glowing cyan scanner pad
  m.chamferZ(-8.5, 8.5, 21.0, 23.0, 10.5, 27.5, 1.2, 0.35, "ContainerMetal");
  // Glowing cyan biometric fingerprint pad
  m.box(-5.6, 5.6, 22.4, 23.0, 13.5, 24.5, "ContainerAccent");
  // Status LED strip above scanner
  m.box(-4.8, 4.8, 22.4, 23.0, 25.4, 26.4, "ContainerSafety");

  // Twin flanking heavy security latch clasps
  for (const x of [-22, 22]) {
    m.box(x - 3.2, x + 3.2, 21.5, 22.8, 18.0, 29.0, "ContainerMetal");
    m.box(x - 1.9, x + 1.9, 22.2, 23.0, 19.5, 27.5, "ContainerSafety");
  }

  // Rear hinges
  for (const x of [-22, 0, 22]) {
    m.box(x - 3.6, x + 3.6, -23.0, -21.6, 20.5, 26.5, "ContainerMetal");
  }

  // Side recessed handle brackets
  for (const sx of [-1, 1]) {
    const bx0 = sx < 0 ? -38.8 : 37.4;
    const bx1 = sx < 0 ? -37.4 : 38.8;
    m.box(bx0, bx1, -8.0, 8.0, 13.0, 18.0, "ContainerMetal");
  }

  m.save();
  return m;
}

// ===========================================================================
// 7. SM_Container_ServerRack (80 x 90 x 210 cm)
// Tall generation-ship data node rack with blade slots & LED status bar
// ===========================================================================
function buildServerRack() {
  const m = new ContainerMesh("SM_Container_ServerRack", "80x90x210 cm generation-ship data node server rack");

  // Heavy deck-bolted seismic plinth (Z: 0..10)
  m.chamferZ(-40.0, 40.0, -45.0, 45.0, 0, 10.0, 2.0, 0.5, "ContainerMetal");

  // 4 vertical structural corner rack posts (Z: 10..202)
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const x0 = sx < 0 ? -40.0 : 34.0;
      const x1 = sx < 0 ? -34.0 : 40.0;
      const y0 = sy < 0 ? -45.0 : 39.0;
      const y1 = sy < 0 ? -39.0 : 45.0;
      m.box(x0, x1, y0, y1, 10.0, 202.0, "ContainerMetal");
    }
  }

  // Side & rear ventilated enclosure panels (recessed slightly from corner posts)
  m.box(-38.5, 38.5, -44.0, -39.5, 10.0, 202.0, "ContainerBody"); // rear panel
  m.box(-39.0, -35.0, -39.5, 39.5, 10.0, 202.0, "ContainerBody"); // left side
  m.box(35.0, 39.0, -39.5, 39.5, 10.0, 202.0, "ContainerBody");   // right side
  // Side cooling louver bands
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -39.6 : 38.6;
    const x1 = sx < 0 ? -38.6 : 39.6;
    for (let z = 30; z <= 180; z += 18) {
      m.box(x0, x1, -30.0, 30.0, z, z + 6.0, "ContainerMetal");
    }
  }

  // Top cable-conduit manifold & cooling fan shroud (Z: 202..210)
  m.chamferZ(-40.0, 40.0, -45.0, 45.0, 202.0, 210.0, 2.0, 0.6, "ContainerMetal");
  // Top status light bar header
  m.box(-26.0, 26.0, 43.2, 45.0, 204.0, 207.8, "ContainerAccent");

  // Internal server chassis core (recessed behind front rack rails)
  m.box(-34.0, 34.0, -39.5, 37.5, 10.0, 202.0, "ContainerBody");

  // 10 stacked hot-swap blade server units in front bay (Z: 14..194)
  for (let i = 0; i < 10; i++) {
    const z0 = 15.0 + i * 18.0;
    const z1 = z0 + 15.2;
    // Blade faceplate
    m.box(-33.0, 33.0, 37.5, 42.2, z0, z1, i % 3 === 0 ? "ContainerMetal" : "ContainerBody");
    // Left & right rack-ear pull handles
    for (const sx of [-1, 1]) {
      const hx0 = sx < 0 ? -32.2 : 29.2;
      const hx1 = sx < 0 ? -29.2 : 32.2;
      m.box(hx0, hx1, 42.0, 44.2, z0 + 2.5, z1 - 2.5, "ContainerMetal");
    }
    // Drive bay divider slots (4 bays per blade)
    for (const bx of [-16, -2, 12]) {
      m.box(bx - 0.6, bx + 0.6, 42.0, 42.8, z0 + 1.5, z1 - 1.5, "ContainerMetal");
    }
    // Illuminated LED status indicators across each blade
    m.box(-26.0, -19.0, 42.0, 43.0, z1 - 3.6, z1 - 1.6, "ContainerAccent");
    m.box(16.0, 25.0, 42.0, 43.0, z1 - 3.6, z1 - 1.6, i % 2 === 0 ? "ContainerSafety" : "ContainerAccent");
  }

  // Front top & bottom cross-headers
  m.box(-34.0, 34.0, 39.0, 45.0, 10.0, 14.5, "ContainerMetal");
  m.box(-34.0, 34.0, 39.0, 45.0, 196.0, 202.0, "ContainerMetal");

  m.save();
  return m;
}

// ===========================================================================
// 8. SM_Container_ToolChest (95 x 52 x 112 cm)
// Rolling red industrial multi-drawer mechanic tool chest with casters & top grip
// ===========================================================================
function buildToolChest() {
  const m = new ContainerMesh("SM_Container_ToolChest", "95x52x112 cm rolling industrial multi-drawer tool chest");

  // 4 heavy-duty caster wheels + steel forks (Z: 0..12.0)
  for (const x of [-38.0, 34.0]) {
    for (const y of [-18.5, 18.5]) {
      // Wheel axle cylinder along Y (bottom at Z=0, radius=4.8, center Z=4.8)
      m.cylinderY(y - 2.0, y + 2.0, x, 4.8, 4.8, 16, "ContainerBody");
      // Hubcap
      m.cylinderY(y - 2.3, y + 2.3, x, 4.8, 2.0, 12, "ContainerMetal");
      // Swivel fork bracket & mounting plate (Z: 4.8..12.0)
      m.box(x - 3.8, x + 3.8, y - 3.2, y + 3.2, 8.8, 12.0, "ContainerMetal");
      m.box(x - 2.2, x + 2.2, y - 3.0, y - 2.0, 4.2, 9.2, "ContainerMetal");
      m.box(x - 2.2, x + 2.2, y + 2.0, y + 3.0, 4.2, 9.2, "ContainerMetal");
    }
  }

  // Heavy lower chassis base frame (Z: 12.0..16.5)
  m.box(-46.5, 42.5, -25.5, 25.5, 12.0, 16.5, "ContainerMetal");

  // Main red industrial steel cabinet carcass (Z: 16.5..106.5)
  // Left wall, right wall, rear wall, top deck
  m.box(-46.5, 42.5, -26.0, -22.5, 16.5, 106.5, "ContainerSafety"); // back
  m.box(-46.5, -42.5, -22.5, 24.0, 16.5, 106.5, "ContainerSafety"); // left
  m.box(38.5, 42.5, -22.5, 24.0, 16.5, 106.5, "ContainerSafety");   // right
  m.box(-46.5, 42.5, -26.0, 24.5, 103.5, 106.5, "ContainerSafety"); // top deck

  // Internal cabinet backing behind drawers
  m.box(-42.5, 38.5, -22.5, 20.5, 16.5, 103.5, "ContainerBody");

  // 6 graduated pull-out mechanic tool drawers (bottom deeper, top shallower)
  // Z range: 17.5..102.5 -> heights: 21, 16, 13, 11, 10, 9 cm with 1 cm gaps
  const drawerHeights = [20.5, 15.5, 13.0, 11.0, 9.8, 9.2];
  let curZ = 17.8;
  for (let i = 0; i < drawerHeights.length; i++) {
    const h = drawerHeights[i];
    const z0 = curZ;
    const z1 = curZ + h;
    // Drawer front panel (red painted steel)
    m.box(-41.5, 37.5, 20.5, 24.6, z0, z1, "ContainerSafety");
    // Full-width extruded aluminum pull bar at top of each drawer (reaching Y=26.0)
    m.box(-40.5, 36.5, 24.4, 26.0, z1 - 2.6, z1 - 0.5, "ContainerMetal");
    curZ = z1 + 1.0;
  }

  // Vertical central security lock bar / cylinder at top front rail
  m.cylinderY(24.0, 25.4, -2.0, 104.8, 1.3, 12, "ContainerMetal");

  // Top recessed rubberized work-mat tray with raised side/rear safety lip (Z: 106.5..112.0)
  m.box(-45.0, 41.0, -24.5, 23.0, 106.5, 108.0, "ContainerBody"); // work mat
  m.box(-46.5, 42.5, -26.0, -23.5, 106.5, 112.0, "ContainerMetal"); // back lip
  m.box(-46.5, -43.5, -23.5, 24.5, 106.5, 112.0, "ContainerMetal"); // left lip
  m.box(39.5, 42.5, -23.5, 24.5, 106.5, 112.0, "ContainerMetal");   // right lip

  // Tubular industrial side push handle on +X side (reaching exact X=+47.5)
  for (const y of [-18.5, 18.5]) {
    m.box(42.3, 46.5, y - 1.6, y + 1.6, 95.0, 98.5, "ContainerMetal");
  }
  m.cylinderY(-19.5, 19.5, 46.3, 96.8, 1.2, 12, "ContainerMetal");

  // Corner vertical black bumper guards on front-left & front-right edges
  m.box(-47.5, -44.5, 22.0, 25.5, 16.5, 106.5, "ContainerBody");
  m.box(40.5, 43.5, 22.0, 25.5, 16.5, 106.5, "ContainerBody");

  m.save();
  return m;
}

// ===========================================================================
// Write HeliosContainers.mtl
// ===========================================================================
function writeMtl() {
  const mtl = `# Material library for Helios Arc 3D loot container meshes
# Mapped in UE 5.8 by tools/ship-art/import_helios_containers_lootables.py to:
#   ContainerBody   -> /Game/ShipArt/Materials/M_ShipLootCrate
#   ContainerMetal  -> /Game/ShipArt/Materials/M_ShipMetal
#   ContainerClean  -> /Game/ShipArt/Materials/M_ShipClean
#   ContainerGlass  -> /Game/ShipArt/Materials/M_ShipClean
#   ContainerSafety -> /Game/ShipArt/Materials/M_ShipSafety
#   ContainerAccent -> /Game/ShipArt/Materials/M_ShipSafety

newmtl ContainerBody
Kd 0.24 0.26 0.24
Ka 0.04 0.04 0.04
Ks 0.25 0.25 0.25
Ns 42.0

newmtl ContainerMetal
Kd 0.36 0.39 0.42
Ka 0.06 0.06 0.07
Ks 0.55 0.55 0.58
Ns 85.0

newmtl ContainerClean
Kd 0.72 0.76 0.78
Ka 0.08 0.08 0.09
Ks 0.45 0.48 0.50
Ns 96.0

newmtl ContainerGlass
Kd 0.46 0.62 0.68
Ka 0.05 0.08 0.10
Ks 0.80 0.85 0.90
Ns 128.0

newmtl ContainerSafety
Kd 0.78 0.36 0.14
Ka 0.08 0.04 0.02
Ks 0.35 0.30 0.25
Ns 55.0

newmtl ContainerAccent
Kd 0.18 0.76 0.88
Ka 0.06 0.18 0.22
Ks 0.65 0.80 0.90
Ns 110.0
`;
  const mtlPath = path.join(OUT_DIR, "HeliosContainers.mtl");
  fs.writeFileSync(mtlPath, mtl, "utf8");
  return mtlPath;
}

// ===========================================================================
// Generate & Validate All 8 Meshes
// ===========================================================================
const SPECS = [
  { build: buildWeaponCrate,    target: [130, 45, 38] },
  { build: buildFootLocker,     target: [95, 50, 48] },
  { build: buildLockerMulti,    target: [150, 55, 200] },
  { build: buildMedicalStorage, target: [75, 55, 135] },
  { build: buildSafe,           target: [72, 68, 85] },
  { build: buildBiometricCase,  target: [78, 46, 34] },
  { build: buildServerRack,     target: [80, 90, 210] },
  { build: buildToolChest,      target: [95, 52, 112] },
];

writeMtl();
const summary = [];

for (const { build, target } of SPECS) {
  const m = build();
  const dims = [
    +(m.max[0] - m.min[0]).toFixed(2),
    +(m.max[1] - m.min[1]).toFixed(2),
    +(m.max[2] - m.min[2]).toFixed(2),
  ];
  assert.equal(m.degenerateTris, 0, `${m.name} has degenerate triangles`);
  assert(Math.abs(m.min[2]) < 1e-4, `${m.name} Z-min must rest at Z=0, got ${m.min[2]}`);
  for (let i = 0; i < 3; i++) {
    assert(
      Math.abs(dims[i] - target[i]) <= 1.0,
      `${m.name} axis ${i} expected ${target[i]} cm (+/-1.0), got ${dims[i]} cm`
    );
  }
  summary.push({
    mesh: `${m.name}.obj`,
    dims_cm: `${dims[0]} x ${dims[1]} x ${dims[2]}`,
    z_min: +m.min[2].toFixed(4),
    vertices: m.v,
    triangles: m.triangles,
    materials: [...m.usedMaterials],
  });
}

console.log(`Generated ${summary.length} Helios Arc 3D container OBJ meshes + HeliosContainers.mtl in ${OUT_DIR}:`);
for (const s of summary) {
  console.log(
    `  ${s.mesh.padEnd(32)} | ${s.dims_cm.padEnd(22)} | Zmin=${s.z_min} | verts=${String(s.vertices).padStart(5)} | tris=${String(s.triangles).padStart(4)} | mats=${s.materials.join(",")}`
  );
}

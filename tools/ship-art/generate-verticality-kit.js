"use strict";

// Reproducible generator for hard-sci-fi multi-story verticality & large-span OBJ meshes.
// Units: centimetres (1 UV unit = 100 cm). Outward normals, triangulated faces, zero degenerate tris.
// Story grid: Deck 0 Z=0, Deck 1 Z=450, Deck 2 Z=900, Deck 3 Z=1350.
const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const outDir = path.resolve(__dirname, "../../content/ship-art/verticality");
fs.mkdirSync(outDir, { recursive: true });

const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const scale = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0],
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const unit = (a) => {
  const len = Math.hypot(a[0], a[1], a[2]);
  if (len < 1e-8) throw Error(`Degenerate vector: ${a.join(",")}`);
  return [a[0] / len, a[1] / len, a[2] / len];
};

class VertMesh {
  constructor(name, comment) {
    this.name = name;
    this.lines = [
      `# Original hard-sci-fi verticality asset: ${name}; cm; ${comment}`,
      "mtllib VerticalityKit.mtl",
      `o ${name}`,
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
    if (points.length < 3) throw Error(`${this.name}: face needs >= 3 points`);
    const e1 = sub(points[1], points[0]);
    const e2 = sub(points[2], points[0]);
    const u = unit(e1);
    const n = unit(cross(e1, e2));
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
      const tri = [0, i, i + 1].map((k) => `${this.v + k + 1}/${this.vt + k + 1}/${this.vn + 1}`);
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
      [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1],
    ];
    this.face([p[0], p[3], p[2], p[1]], material); // -Z
    this.face([p[4], p[5], p[6], p[7]], material); // +Z
    this.face([p[0], p[1], p[5], p[4]], material); // -Y
    this.face([p[2], p[3], p[7], p[6]], material); // +Y
    this.face([p[0], p[4], p[7], p[3]], material); // -X
    this.face([p[1], p[2], p[6], p[5]], material); // +X
  }

  // Chamfered box extruded along X with octagonal YZ profile and beveled ends
  chamferX(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (x, inset) => {
      const a = y0 + inset, b = y1 - inset, c = z0 + inset, d = z1 - inset;
      const k = Math.max(0.05, corner - inset);
      return [
        [x, a + k, c], [x, b - k, c], [x, b, c + k], [x, b, d - k],
        [x, b - k, d], [x, a + k, d], [x, a, d - k], [x, a, c + k],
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

  // Chamfered box extruded along Y with octagonal XZ profile and beveled ends
  chamferY(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const ring = (y, inset) => {
      const a = x0 + inset, b = x1 - inset, c = z0 + inset, d = z1 - inset;
      const k = Math.max(0.05, corner - inset);
      // CCW in XZ when looking from -Y toward +Y -> normal points -Y
      return [
        [a + k, y, c], [b - k, y, c], [b, y, c + k], [b, y, d - k],
        [b - k, y, d], [a + k, y, d], [a, y, d - k], [a, y, c + k],
      ];
    };
    const rings = [ring(y0, bevel), ring(y0 + bevel, 0), ring(y1 - bevel, 0), ring(y1, bevel)];
    this.face(rings[0], material); // -Y normal
    for (let r = 0; r < 3; r++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[r][i], rings[r + 1][i], rings[r + 1][j], rings[r][j]], material);
      }
    }
    this.face([...rings[3]].reverse(), material); // +Y normal
  }

  // Chamfered box extruded along Z with octagonal XY profile and beveled ends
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

  // Extrude a 2D convex polygon in XZ along Y in [y0, y1]; auto-ensures outward normals.
  prismXZ(polyXZ, y0, y1, material) {
    let area2 = 0;
    for (let i = 0; i < polyXZ.length; i++) {
      const [x0, z0] = polyXZ[i];
      const [x1, z1] = polyXZ[(i + 1) % polyXZ.length];
      area2 += x0 * z1 - x1 * z0;
    }
    const pts = area2 >= 0 ? polyXZ : [...polyXZ].reverse();
    // With positive area2 in (X,Z), (e1 x e2) in 3D points along -Y!
    const f0 = pts.map(([x, z]) => [x, y0, z]);
    const f1 = pts.map(([x, z]) => [x, y1, z]);
    this.face(f0, material); // -Y
    this.face([...f1].reverse(), material); // +Y
    for (let i = 0; i < pts.length; i++) {
      const j = (i + 1) % pts.length;
      this.face([f0[i], f1[i], f1[j], f0[j]], material);
    }
  }

  // Cylindrical strut between two 3D points p0 -> p1 with outward normals and capped ends
  strut(p0, p1, radius, segments, material) {
    const axis = unit(sub(p1, p0));
    const ref = Math.abs(axis[2]) < 0.9 ? [0, 0, 1] : [1, 0, 0];
    const u = unit(cross(axis, ref));
    const v = unit(cross(axis, u));
    const r0 = [];
    const r1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const radial = add(scale(u, radius * Math.cos(a)), scale(v, radius * Math.sin(a)));
      r0.push(add(p0, radial));
      r1.push(add(p1, radial));
    }
    // Check orientation of r0 -> (u x v) = axis, so r0 reversed faces -axis, r1 faces +axis
    this.face([...r0].reverse(), material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([r0[i], r0[j], r1[j], r1[i]], material);
    }
    this.face(r1, material);
  }

  // Structural I-beam running along X
  iBeamX(x0, x1, cy, z0, z1, flangeW, flangeT, webT, material) {
    const hw = flangeW / 2;
    const hweb = webT / 2;
    this.box(x0, x1, cy - hw, cy + hw, z0, z0 + flangeT, material);
    this.box(x0, x1, cy - hw, cy + hw, z1 - flangeT, z1, material);
    this.box(x0, x1, cy - hweb, cy + hweb, z0 + flangeT, z1 - flangeT, material);
  }

  // Structural I-beam running along Y
  iBeamY(cx, y0, y1, z0, z1, flangeW, flangeT, webT, material) {
    const hw = flangeW / 2;
    const hweb = webT / 2;
    this.box(cx - hw, cx + hw, y0, y1, z0, z0 + flangeT, material);
    this.box(cx - hw, cx + hw, y0, y1, z1 - flangeT, z1, material);
    this.box(cx - hweb, cx + hweb, y0, y1, z0 + flangeT, z1 - flangeT, material);
  }

  save() {
    fs.writeFileSync(path.join(outDir, `${this.name}.obj`), this.lines.join("\n") + "\n");
  }
}

// ---------------------------------------------------------------------------
// 1. SM_ShipRamp_900x300x450
// Walkable industrial deck ramp connecting Deck 0 (Z=0) to Deck 1 (Z=450)
// over 900 cm horizontal run (26.565 deg slope), 300 cm wide, origin at
// bottom-center-start (X: 0..900, Y: -150..150, walkable deck Z: 0..450,
// safety guardrails rising 110 cm above ramp surface to Z=560).
// ---------------------------------------------------------------------------
function buildShipRamp() {
  const m = new VertMesh(
    "SM_ShipRamp_900x300x450",
    "origin bottom-center-start; X 0..900, Y -150..150, deck Z 0..450 (26.565 deg), guardrails +110 cm"
  );

  const zSlope = (x) => 0.5 * x;

  // Main continuous walkable sloped steel deck slab (Y: -136..136)
  // Top face smoothly connects (0, 0) -> (900, 450); underside stays >= Z=0.
  m.prismXZ(
    [
      [0, 0],
      [40, 0],
      [900, 430],
      [900, 450],
    ],
    -136,
    136,
    "GantrySteel"
  );

  // Subtle anti-slip tread ribs along walkable surface (0.6 cm proud for smooth capsule step-up)
  for (let x = 28; x <= 872; x += 28) {
    const z0 = zSlope(x);
    const z1 = zSlope(x + 4);
    m.prismXZ(
      [
        [x, z0 - 0.5],
        [x + 4, z1 - 0.5],
        [x + 4, z1 + 0.5],
        [x, z0 + 0.5],
      ],
      -130,
      130,
      "DeckPlate"
    );
  }

  // Entry and exit hazard nosing strips (flush at Z=0 start and Z=450 landing)
  m.prismXZ(
    [
      [2, 0.8],
      [14, 6.8],
      [14, 7.3],
      [2, 1.3],
    ],
    -132,
    132,
    "SafetyTrim"
  );
  m.prismXZ(
    [
      [884, 441.8],
      [898, 448.8],
      [898, 449.3],
      [884, 442.3],
    ],
    -132,
    132,
    "SafetyTrim"
  );

  // Raised structural side stringers & toe-kick curbs along Y = [-150..-136] and [136..150]
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -150 : 136;
    const y1 = sy < 0 ? -136 : 150;
    m.prismXZ(
      [
        [0, 0],
        [52, 0],
        [900, 424],
        [900, 464],
        [0, 14],
      ],
      y0,
      y1,
      "StructMetal"
    );

    // Inner safety-amber toe-kick accent band along stringer
    const ty0 = sy < 0 ? -136.5 : 135.5;
    const ty1 = sy < 0 ? -135.5 : 136.5;
    m.prismXZ(
      [
        [10, 8],
        [890, 448],
        [890, 458],
        [10, 18],
      ],
      ty0,
      ty1,
      "SafetyTrim"
    );

    // Safety handrail stanchions rising 110 cm above ramp surface
    const railY = sy * 143;
    const postXs = [18, 192, 366, 540, 714, 888];
    for (const px of postXs) {
      const zBase = zSlope(px) + 10;
      const zTop = zSlope(px) + 108;
      m.box(px - 3, px + 3, railY - 3, railY + 3, zBase, zTop, "StructMetal");
      // Welded stanchion collar plate
      m.box(px - 5, px + 5, railY - 5, railY + 5, zBase, zBase + 6, "StructMetal");
    }

    // Continuous sloped top safety handrail (exact top reaches Z = 560 at X = 900)
    m.prismXZ(
      [
        [4, 107],
        [900, 555],
        [900, 560],
        [4, 112],
      ],
      railY - 3,
      railY + 3,
      "StructMetal"
    );

    // Continuous sloped mid safety rail
    m.prismXZ(
      [
        [4, 57],
        [900, 505],
        [900, 509],
        [4, 61],
      ],
      railY - 2.2,
      railY + 2.2,
      "StructMetal"
    );
  }

  // Underside longitudinal steel carrier girders under the ramp deck
  for (const gy of [-85, 0, 85]) {
    m.prismXZ(
      [
        [80, 16],
        [900, 412],
        [900, 430],
        [80, 34],
      ],
      gy - 6,
      gy + 6,
      "StructMetal"
    );
  }

  // Underside vertical structural trestle support struts & cross-bracing
  const trestles = [
    { x: 300, zTop: 132 },
    { x: 600, zTop: 282 },
    { x: 882, zTop: 422 },
  ];
  for (const t of trestles) {
    for (const sy of [-1, 1]) {
      const cy = sy * 124;
      // Floor bolted baseplate (flush at Z=0)
      m.box(t.x - 16, t.x + 16, cy - 16, cy + 16, 0, 6, "StructMetal");
      // Vertical support column
      m.box(t.x - 8, t.x + 8, cy - 8, cy + 8, 6, t.zTop, "StructMetal");
    }
    // Horizontal crossbeam tying left & right trestle legs
    m.box(t.x - 7, t.x + 7, -124, 124, t.zTop - 16, t.zTop, "StructMetal");
    if (t.zTop > 180) {
      // Lower horizontal tie & X-bracing struts on taller trestles
      const zMid = Math.round(t.zTop * 0.45);
      m.box(t.x - 5, t.x + 5, -120, 120, zMid - 5, zMid + 5, "StructMetal");
      m.strut([t.x, -118, 12], [t.x, 118, t.zTop - 14], 3.2, 8, "StructMetal");
      m.strut([t.x, 118, 12], [t.x, -118, t.zTop - 14], 3.2, 8, "StructMetal");
    }
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 2. SM_ShipGantry_600x300
// 600 x 300 cm elevated catwalk / mezzanine walkway deck with structural
// I-beam frame, steel grating surface (Z=0), and 110 cm safety guardrails
// along both sides (X: -300..300, Y: -150..150, Z: -30..110).
// ---------------------------------------------------------------------------
function buildShipGantry(withGuardrails) {
  const name = withGuardrails ? "SM_ShipGantry_600x300" : "SM_ShipGantryOpen_600x300";
  const zNote = withGuardrails ? "Z -30..110 (deck at 0, rails at 110)" : "Z -30..0 (open mezzanine deck at 0)";
  const m = new VertMesh(name, `600x300 cm catwalk; X -300..300, Y -150..150, ${zNote}`);

  // Perimeter longitudinal I-beams along Y = +-142 (flange reaches Y = +-150, Z = -30..0)
  for (const sy of [-1, 1]) {
    m.iBeamX(-300, 300, sy * 142, -30, -2, 16, 4.5, 5, "StructMetal");
  }
  // End header I-beams at X = +-292 (flange reaches X = +-300)
  for (const sx of [-1, 1]) {
    m.iBeamY(sx * 292, -134, 134, -30, -2, 16, 4.5, 5, "StructMetal");
  }
  // Transverse intermediate joists at X = -150, 0, 150
  for (const x of [-150, 0, 150]) {
    m.iBeamY(x, -134, 134, -26, -4, 12, 3.5, 4, "StructMetal");
  }
  // Central longitudinal spine joist
  m.iBeamX(-284, 284, 0, -24, -4, 12, 3.5, 4, "StructMetal");

  // Walkable top grating deck bays flush at Z = 0 (4 bays of 150 cm)
  const bayCenters = [-225, -75, 75, 225];
  for (const bx of bayCenters) {
    m.chamferZ(bx - 71, bx + 71, -136, 136, -4.5, 0, 2, 0.5, "GantrySteel");
    // Recessed industrial grating bar texture ribs flush at Z = -0.2..0
    for (let dx = -56; dx <= 56; dx += 16) {
      m.box(bx + dx - 1.5, bx + dx + 1.5, -130, 130, -0.6, 0, "DeckPlate");
    }
  }
  // Seam divider plates & perimeter edge trim flush at Z = 0
  for (const x of [-150, 0, 150]) {
    m.box(x - 4, x + 4, -138, 138, -4, 0, "StructMetal");
  }
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -300 : 292;
    const x1 = sx < 0 ? -292 : 300;
    m.box(x0, x1, -150, 150, -3, 0, "StructMetal");
  }
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -150 : 136;
    const y1 = sy < 0 ? -136 : 150;
    m.box(-300, 300, y0, y1, -3, 0, "StructMetal");
  }

  // Side safety hazard stripes on outer I-beam edges
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -150 : 148.8;
    const y1 = sy < 0 ? -148.8 : 150;
    m.box(-296, 296, y0, y1, -14, -6, "SafetyTrim");
  }

  if (withGuardrails) {
    for (const sy of [-1, 1]) {
      const curbY0 = sy < 0 ? -150 : 140;
      const curbY1 = sy < 0 ? -140 : 150;
      // Toe-kick safety curb along both sides (Z: 0..14)
      m.box(-300, 300, curbY0, curbY1, 0, 14, "StructMetal");
      const accentY0 = sy < 0 ? -140.8 : 139.2;
      const accentY1 = sy < 0 ? -139.2 : 140.8;
      m.box(-298, 298, accentY0, accentY1, 2, 12, "SafetyTrim");

      // 5 vertical guardrail stanchions per side
      const railY = sy * 145;
      for (const px of [-288, -144, 0, 144, 288]) {
        m.box(px - 3, px + 3, railY - 3, railY + 3, 12, 106, "StructMetal");
        m.box(px - 5, px + 5, railY - 5, railY + 5, 12, 18, "StructMetal");
      }
      // Top safety handrail (exact Z max = 110)
      m.chamferX(-300, 300, railY - 3.2, railY + 3.2, 104, 110, 1.2, 0.4, "StructMetal");
      // Mid safety horizontal rail
      m.chamferX(-300, 300, railY - 2.4, railY + 2.4, 54, 58.5, 0.8, 0.3, "StructMetal");
    }
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 4. SM_ShipScaffolding_300x300x450
// 300 x 300 x 450 cm tubular steel maintenance scaffolding tower with
// cross-bracing, corner stanchions, mid landing, and upper work deck.
// ---------------------------------------------------------------------------
function buildShipScaffolding() {
  const m = new VertMesh(
    "SM_ShipScaffolding_300x300x450",
    "300x300x450 cm tubular steel scaffolding; X/Y -150..150, Z 0..450"
  );

  const cornerPos = 138;
  // 4 corner vertical tubular stanchions with bolted baseplates & top cap collars
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      const cx = sx * cornerPos;
      const cy = sy * cornerPos;
      // Square floor baseplate reaching exact +-150 at Z=0
      m.box(cx - 12, cx + 12, cy - 12, cy + 12, 0, 6, "StructMetal");
      // Vertical steel tube stanchion
      m.strut([cx, cy, 6], [cx, cy, 444], 6, 12, "GantrySteel");
      // Top coupler plate reaching exact +-150 at Z=450
      m.box(cx - 12, cx + 12, cy - 12, cy + 12, 444, 450, "StructMetal");
      // Node coupler rings at Z = 20, 225, 434
      for (const z of [20, 225, 434]) {
        m.box(cx - 8.5, cx + 8.5, cy - 8.5, cy + 8.5, z - 6, z + 6, "StructMetal");
      }
    }
  }

  // Horizontal ledger tubes at Z = 20, 225, 434 on all 4 sides
  for (const z of [20, 225, 434]) {
    for (const sy of [-1, 1]) {
      m.strut([-cornerPos, sy * cornerPos, z], [cornerPos, sy * cornerPos, z], 3.8, 10, "GantrySteel");
    }
    for (const sx of [-1, 1]) {
      m.strut([sx * cornerPos, -cornerPos, z], [sx * cornerPos, cornerPos, z], 3.8, 10, "GantrySteel");
    }
  }

  // Diagonal X cross-bracing on -Y, +Y, and -X faces across both stories (+X stays open for access)
  const bayZs = [
    [20, 225],
    [225, 434],
  ];
  for (const [z0, z1] of bayZs) {
    for (const sy of [-1, 1]) {
      const y = sy * cornerPos;
      m.strut([-cornerPos, y, z0], [cornerPos, y, z1], 2.8, 8, "StructMetal");
      m.strut([cornerPos, y, z0], [-cornerPos, y, z1], 2.8, 8, "StructMetal");
    }
    // Back face (-X) X-bracing
    m.strut([-cornerPos, -cornerPos, z0], [-cornerPos, cornerPos, z1], 2.8, 8, "StructMetal");
    m.strut([-cornerPos, cornerPos, z0], [-cornerPos, -cornerPos, z1], 2.8, 8, "StructMetal");
  }

  // Integrated maintenance access ladder on +X side (Y: 75..125, Z: 6..444)
  for (const ly of [76, 122]) {
    m.strut([cornerPos, ly, 6], [cornerPos, ly, 444], 2.5, 8, "SafetyTrim");
  }
  for (let lz = 35; lz <= 425; lz += 30) {
    m.strut([cornerPos, 76, lz], [cornerPos, 122, lz], 1.8, 8, "StructMetal");
  }

  // Mid-level half-width service staging platform (Y: -136..-6, Z: 220..228)
  m.chamferZ(-136, 136, -136, -6, 220, 228, 2, 0.5, "GantrySteel");
  m.box(-136, 136, -8, -4, 220, 228, "SafetyTrim");
  for (const x of [-90, 0, 90]) {
    m.box(x - 4, x + 4, -134, -8, 214, 220, "StructMetal");
  }

  // Full upper work deck platform (X/Y: -144..144, Z: 438..450)
  m.chamferZ(-144, 144, -144, 144, 438, 450, 3, 0.8, "GantrySteel");
  // Under-deck stiffening joists
  for (const x of [-95, 0, 95]) {
    m.box(x - 4, x + 4, -138, 138, 428, 438, "StructMetal");
  }
  // Safety-amber perimeter warning edge band around upper deck
  for (const sy of [-1, 1]) {
    const y0 = sy < 0 ? -145 : 141;
    const y1 = sy < 0 ? -141 : 145;
    m.box(-136, 136, y0, y1, 440, 448, "SafetyTrim");
  }
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -145 : 141;
    const x1 = sx < 0 ? -141 : 145;
    m.box(x0, x1, -136, 136, 440, 448, "SafetyTrim");
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 5. SM_ShipVentConduit_600x180x160
// 600 x 180 x 160 cm enclosed industrial HVAC / service crawl-conduit tunnel.
// Open at both X ends; solid floor/walls/ceiling with interior ribs and
// exterior flanged collar rings (crouch/prone navigable!).
// ---------------------------------------------------------------------------
function buildShipVentConduit() {
  const m = new VertMesh(
    "SM_ShipVentConduit_600x180x160",
    "600x180x160 cm hollow HVAC crawl-conduit; X -300..300, Y -90..90, Z 0..160; open X ends"
  );

  // Solid outer shell walls (inner clear bore: Y -78..78 [156 cm], Z 10..150 [140 cm])
  m.box(-300, 300, -86, 86, 0, 10, "GantrySteel");    // Floor slab
  m.box(-300, 300, -86, 86, 150, 160, "GantrySteel"); // Ceiling slab
  m.box(-300, 300, -86, -78, 10, 150, "GantrySteel"); // Left wall
  m.box(-300, 300, 78, 86, 10, 150, "GantrySteel");   // Right wall

  // Exterior flanged structural collar rings at ends & 150 cm intervals (reaching Y=+-90, Z=0..160)
  for (const [x0, x1] of [[-300, -290], [-155, -145], [-5, 5], [145, 155], [290, 300]]) {
    m.box(x0, x1, -90, 90, 0, 8, "StructMetal");       // Bottom flange
    m.box(x0, x1, -90, 90, 152, 160, "StructMetal");   // Top flange
    m.box(x0, x1, -90, -84, 8, 152, "StructMetal");    // Left flange
    m.box(x0, x1, 84, 90, 8, 152, "StructMetal");      // Right flange
  }

  // Interior structural C-ribs (3.5 cm deep -> clear corridor 149 x 133 cm)
  for (const rx of [-225, -75, 75, 225]) {
    m.box(rx - 4, rx + 4, -78, -74.5, 10, 150, "StructMetal"); // Left wall rib
    m.box(rx - 4, rx + 4, 74.5, 78, 10, 150, "StructMetal");   // Right wall rib
    m.box(rx - 4, rx + 4, -74.5, 74.5, 146.5, 150, "StructMetal"); // Ceiling rib
  }

  // Interior chamfered floor drainage grating strips (1 cm low-profile along floor)
  for (const y of [-52, -26, 0, 26, 52]) {
    m.box(-296, 296, y - 5, y + 5, 10, 11, "DeckPlate");
  }

  // Safety-amber entry trim collar inside both open ends for FPS readability
  for (const [x0, x1] of [[-298, -288], [288, 298]]) {
    m.box(x0, x1, -78, -75.5, 12, 148, "SafetyTrim");
    m.box(x0, x1, 75.5, 78, 12, 148, "SafetyTrim");
    m.box(x0, x1, -75.5, 75.5, 147.5, 150, "SafetyTrim");
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 6. SM_ShipColumn_100x100x450
// 100 x 100 x 450 cm heavy load-bearing structural deck support pillar
// with flanged base, cruciform steel shaft, splice collar, and capital.
// ---------------------------------------------------------------------------
function buildShipColumn() {
  const m = new VertMesh(
    "SM_ShipColumn_100x100x450",
    "100x100x450 cm heavy load-bearing column; X/Y -50..50, Z 0..450"
  );

  // Heavy bolted flanged base plate (exact X/Y -50..50, Z 0..18)
  m.chamferZ(-50, 50, -50, 50, 0, 18, 6, 1.5, "StructMetal");
  // Stepped base plinth
  m.chamferZ(-43, 43, -43, 43, 18, 42, 6, 1.2, "BulkheadHull");
  // Corner anchor bolts on base flange
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      m.strut([sx * 41, sy * 41, 18], [sx * 41, sy * 41, 24], 3.2, 8, "StructMetal");
    }
  }
  // Safety-amber lower hazard collar band
  m.chamferZ(-39, 39, -39, 39, 42, 58, 5, 0.8, "SafetyTrim");

  // Core chamfered octagonal structural shaft (Z: 58..408)
  m.chamferZ(-34, 34, -34, 34, 58, 408, 8, 1.0, "BulkheadHull");

  // 4 protruding vertical H-flange structural ribs along +-X and +-Y
  m.box(-42, 42, -14, 14, 42, 408, "StructMetal");
  m.box(-14, 14, -42, 42, 42, 408, "StructMetal");

  // 4 corner vertical service conduit pipes nestled in shaft recesses
  for (const sx of [-1, 1]) {
    for (const sy of [-1, 1]) {
      m.strut([sx * 31, sy * 31, 42], [sx * 31, sy * 31, 408], 3.5, 10, "GantrySteel");
    }
  }

  // Mid-height bolted reinforcement splice collar (Z: 215..235)
  m.chamferZ(-44, 44, -44, 44, 215, 235, 6, 1.2, "StructMetal");

  // Flared load-bearing capital plinth & top mounting flange (exact Z max = 450)
  m.chamferZ(-43, 43, -43, 43, 408, 432, 6, 1.2, "BulkheadHull");
  m.chamferZ(-50, 50, -50, 50, 432, 450, 6, 1.5, "StructMetal");

  // 4 structural gusset brackets under top capital flange
  for (const sx of [-1, 1]) {
    const xOuter = sx * 48;
    const xInner = sx * 34;
    m.prismXZ(
      [
        [xInner, 392],
        [xOuter, 432],
        [xInner, 432],
      ],
      -7,
      7,
      "StructMetal"
    );
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 7. SM_ShipDeckSpan_1200x1200
// 1200 x 1200 x 50 cm large-span ribbed structural floor/ceiling plate
// (top walkable deck Z=0, underside coffered ceiling Z=-50; 450 cm story
// jump minus 50 cm slab = 400 cm clear headroom!).
// ---------------------------------------------------------------------------
function buildShipDeckSpan() {
  const m = new VertMesh(
    "SM_ShipDeckSpan_1200x1200",
    "1200x1200x50 cm floor/ceiling slab; X/Y -600..600, Z -50..0"
  );

  // Core structural floor slab (X/Y: -600..600, Z: -36..-2)
  m.box(-600, 600, -600, 600, -36, -2, "BulkheadHull");

  // Top walkable surface (Z: -2..0): 4x4 grid of 300x300 cm chamfered deck plates
  const bayCoords = [-450, -150, 150, 450];
  for (const bx of bayCoords) {
    for (const by of bayCoords) {
      m.chamferZ(bx - 146, bx + 146, by - 146, by + 146, -2.5, 0, 4, 0.5, "DeckPlate");
      // Central bolted service inspection hatch inside each 300 cm tile
      m.chamferZ(bx - 48, bx + 48, by - 48, by + 48, -0.8, 0, 3, 0.2, "GantrySteel");
    }
  }
  // Perimeter seam framing flush at Z=0 so adjacent spans tile with zero seams or z-fighting
  for (const s of [-1, 1]) {
    const a = s < 0 ? -600 : 596;
    const b = s < 0 ? -596 : 600;
    m.box(a, b, -600, 600, -2.5, 0, "StructMetal");
    m.box(-600, 600, a, b, -2.5, 0, "StructMetal");
  }

  // Underside structural ceiling coffer girders (Z: -50..-36)
  // Perimeter border girders reaching exact +-600
  for (const s of [-1, 1]) {
    const a = s < 0 ? -600 : 584;
    const b = s < 0 ? -584 : 600;
    m.box(a, b, -600, 600, -50, -36, "StructMetal");
    m.box(-600, 600, a, b, -50, -36, "StructMetal");
  }
  // Interior 300 cm primary coffer beams at -300, 0, +300
  for (const c of [-300, 0, 300]) {
    m.box(c - 10, c + 10, -584, 584, -50, -36, "StructMetal");
    m.box(-584, 584, c - 10, c + 10, -50, -36, "StructMetal");
  }
  // Subtle recessed ceiling panel ribs inside each 300 cm coffer bay
  for (const bx of bayCoords) {
    for (const by of bayCoords) {
      m.box(bx - 120, bx + 120, by - 4, by + 4, -41, -36, "GantrySteel");
      m.box(bx - 4, bx + 4, by - 120, by + 120, -41, -36, "GantrySteel");
    }
  }

  m.save();
  return m;
}

// Helper: populate one architectural bulkhead bay on both -Y and +Y faces
function addBulkheadBayDetail(m, x0, x1) {
  const pad = 16;
  const bx0 = x0 + pad;
  const bx1 = x1 - pad;
  const width = bx1 - bx0;
  for (const sy of [-1, 1]) {
    const face = (d0, d1) => (sy < 0 ? [-d1, -d0] : [d0, d1]);
    // Lower recessed armor inspection panel (Z: 30..104)
    m.chamferY(bx0, bx1, ...face(19.5, 24.5), 30, 104, 4, 0.8, "StructMetal");
    m.chamferY(bx0 + 8, bx1 - 8, ...face(24.0, 26.0), 38, 96, 3, 0.4, "BulkheadHull");

    // Upper recessed architectural bay (Z: 148..406)
    m.chamferY(bx0, bx1, ...face(19.5, 24.5), 148, 406, 5, 0.8, "StructMetal");
    m.chamferY(bx0 + 8, bx1 - 8, ...face(24.0, 26.2), 156, 398, 4, 0.5, "BulkheadHull");

    // Horizontal intake louver slats in upper third of bay
    if (width >= 160) {
      for (let z = 320; z <= 380; z += 15) {
        m.box(bx0 + 24, bx1 - 24, ...face(25.8, 28.0), z, z + 5, "GantrySteel");
      }
    } else {
      // Narrow bay near doorway: recessed status/access panel
      m.chamferY(bx0 + 14, bx1 - 14, ...face(25.8, 28.2), 195, 285, 3, 0.4, "GantrySteel");
    }
  }
}

// ---------------------------------------------------------------------------
// 8. SM_ShipBulkheadSpan_1200x60x450
// 1200 x 60 x 450 cm reinforced architectural bulkhead wall panel with
// structural ribs, recessed inspection panels, and trim bands on both faces.
// ---------------------------------------------------------------------------
function buildShipBulkheadSpan() {
  const m = new VertMesh(
    "SM_ShipBulkheadSpan_1200x60x450",
    "1200x60x450 cm bulkhead wall; X -600..600, Y -30..30, Z 0..450"
  );

  // Core armored wall slab (X: -600..600, Y: -20..20, Z: 0..450)
  m.box(-600, 600, -20, 20, 0, 450, "BulkheadHull");

  // 5 vertical structural pilaster ribs dividing into four 300 cm bays (reach Y = +-30)
  const pilasters = [
    [-600, -580],
    [-310, -290],
    [-10, 10],
    [290, 310],
    [580, 600],
  ];
  for (const [px0, px1] of pilasters) {
    m.chamferY(px0, px1, -30, 30, 0, 450, 2, 0.8, "StructMetal");
  }

  // Horizontal architectural trim bands on both faces
  for (const sy of [-1, 1]) {
    const face = (d0, d1) => (sy < 0 ? [-d1, -d0] : [d0, d1]);
    // Armored baseboard kickplate (Z: 0..24)
    m.box(-600, 600, ...face(19.5, 28.0), 0, 24, "DeckPlate");
    // Waist dado bumper / conduit rail (Z: 112..132)
    m.box(-600, 600, ...face(19.5, 29.0), 112, 132, "StructMetal");
    // Safety-amber architectural guide stripe (Z: 132..140)
    m.box(-600, 600, ...face(19.5, 27.5), 132, 140, "SafetyTrim");
    // Upper structural cornice beam (Z: 416..450)
    m.box(-600, 600, ...face(19.5, 29.0), 416, 450, "StructMetal");
  }

  // Populate all four 300 cm architectural bays
  for (const [bx0, bx1] of [[-580, -310], [-290, -10], [10, 290], [310, 580]]) {
    addBulkheadBayDetail(m, bx0, bx1);
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// 9. SM_ShipDoorwayWall_1200x60x450
// 1200 x 60 x 450 cm bulkhead wall panel with a clean 300 x 400 cm central
// doorway opening (X in (-150, 150), Z in [0, 400) completely clear!).
// Left/right piers + reinforced header lintel -> zero overlapping geometry!
// ---------------------------------------------------------------------------
function buildShipDoorwayWall() {
  const m = new VertMesh(
    "SM_ShipDoorwayWall_1200x60x450",
    "1200x60x450 cm bulkhead with clear 336x418 cm rough opening for 300x400 door + frame; X -600..600, Y -30..30, Z 0..450"
  );

  // Left and right solid bulkhead piers (strictly |X| >= 168 to clear the 332 cm door frame & 90-deg leaf swing)
  for (const [x0, x1] of [[-600, -168], [168, 600]]) {
    m.box(x0, x1, -20, 20, 0, 450, "BulkheadHull");
    for (const sy of [-1, 1]) {
      const face = (d0, d1) => (sy < 0 ? [-d1, -d0] : [d0, d1]);
      m.box(x0, x1, ...face(19.5, 28.0), 0, 24, "DeckPlate");
      m.box(x0, x1, ...face(19.5, 29.0), 112, 132, "StructMetal");
      m.box(x0, x1, ...face(19.5, 27.5), 132, 140, "SafetyTrim");
      m.box(x0, x1, ...face(19.5, 29.0), 418, 450, "StructMetal");
    }
  }

  // Vertical structural pilasters & heavy doorway jamb columns (strictly |X| >= 168)
  const pierPilasters = [
    [-600, -580],
    [-310, -290],
    [-188, -168], // Left doorway rough-opening jamb
    [168, 188],   // Right doorway rough-opening jamb
    [290, 310],
    [580, 600],
  ];
  for (const [px0, px1] of pierPilasters) {
    m.chamferY(px0, px1, -30, 30, 0, 450, 2, 0.8, "StructMetal");
  }

  // Bay details on left & right piers
  addBulkheadBayDetail(m, -580, -310);
  addBulkheadBayDetail(m, -290, -188);
  addBulkheadBayDetail(m, 188, 290);
  addBulkheadBayDetail(m, 310, 580);

  // Reinforced header lintel above central 336 x 418 rough opening (strictly Z >= 418)
  m.box(-168, 168, -22, 22, 418, 450, "BulkheadHull");
  // Heavy steel soffit flange at Z = 418..424
  m.box(-168, 168, -28, 28, 418, 424, "StructMetal");
  // Safety-amber doorway header clearance band on both faces (Z = 424..432)
  for (const sy of [-1, 1]) {
    const face = (d0, d1) => (sy < 0 ? [-d1, -d0] : [d0, d1]);
    m.box(-168, 168, ...face(21.5, 29.0), 424, 432, "SafetyTrim");
    m.box(-168, 168, ...face(21.5, 29.0), 432, 450, "StructMetal");
  }
  // Lintel vertical stiffener brackets on both sides of doorway header
  for (const sx of [-1, 1]) {
    const x0 = sx < 0 ? -168 : 152;
    const x1 = sx < 0 ? -152 : 168;
    m.box(x0, x1, -30, 30, 418, 450, "StructMetal");
  }

  m.save();
  return m;
}

// ---------------------------------------------------------------------------
// Material Library: VerticalityKit.mtl
// ---------------------------------------------------------------------------
function writeMaterialLibrary() {
  const mtl = `# Hard-sci-fi verticality & large-span kit material swatches.
# Mapped to production PBR UMaterials in /Game/ShipArt/Materials/ during UE import.
newmtl GantrySteel
Kd 0.20 0.22 0.24
Ks 0.35 0.35 0.35
Ns 48
newmtl StructMetal
Kd 0.32 0.35 0.37
Ks 0.40 0.40 0.40
Ns 55
newmtl DeckPlate
Kd 0.16 0.18 0.19
Ks 0.14 0.14 0.14
Ns 24
newmtl BulkheadHull
Kd 0.28 0.31 0.30
Ks 0.18 0.18 0.18
Ns 32
newmtl SafetyTrim
Kd 0.65 0.41 0.11
Ks 0.20 0.20 0.20
Ns 34
`;
  fs.writeFileSync(path.join(outDir, "VerticalityKit.mtl"), mtl);
}

// ---------------------------------------------------------------------------
// Self-Validation: Bounds, Outward Normals, Non-Degenerate Triangles & UVs,
// plus Void-Clearance Checks for Doorway Wall and Crawl-Vent Conduit.
// ---------------------------------------------------------------------------
function validateGeneratedAssets(expectedSpecs) {
  const mtlPath = path.join(outDir, "VerticalityKit.mtl");
  assert(fs.existsSync(mtlPath), "Missing VerticalityKit.mtl");
  const materials = new Set(
    [...fs.readFileSync(mtlPath, "utf8").matchAll(/^newmtl (\S+)/gm)].map((x) => x[1])
  );

  const actualObjs = fs
    .readdirSync(outDir)
    .filter((f) => f.endsWith(".obj"))
    .map((f) => f.slice(0, -4))
    .sort();
  assert.deepEqual(
    actualObjs,
    Object.keys(expectedSpecs).sort(),
    "Generated OBJ file set differs from expected 9 verticality meshes"
  );

  for (const [name, spec] of Object.entries(expectedSpecs)) {
    const lines = fs.readFileSync(path.join(outDir, `${name}.obj`), "utf8").split(/\r?\n/);
    const vertices = [];
    const tex = [];
    const normals = [];
    const used = new Set();
    let triangles = 0;
    let active = null;
    assert(lines.includes("mtllib VerticalityKit.mtl"), `${name}: missing mtllib`);

    for (const line of lines) {
      const [tag, ...values] = line.trim().split(/\s+/);
      if (!tag || tag.startsWith("#") || tag === "mtllib" || tag === "o") continue;
      if (tag === "s") throw Error(`${name}: unexpected smoothing statement`);
      if (tag === "v" || tag === "vt" || tag === "vn") {
        const nums = values.map(Number);
        assert(nums.every(Number.isFinite), `${name}: non-finite number`);
        if (tag === "v") {
          assert.equal(nums.length, 3);
          vertices.push(nums);
        } else if (tag === "vt") {
          assert.equal(nums.length, 2);
          tex.push(nums);
        } else {
          assert.equal(nums.length, 3);
          assert(Math.abs(Math.hypot(...nums) - 1) < 1e-4, `${name}: non-unit normal`);
          normals.push(nums);
        }
      } else if (tag === "usemtl") {
        active = values[0];
        assert(materials.has(active), `${name}: unknown material ${active}`);
        used.add(active);
      } else if (tag === "f") {
        assert(active && values.length === 3, `${name}: non-triangle face`);
        const refs = values.map((v) => v.split("/").map(Number));
        for (const [vi, ti, ni] of refs) {
          assert(vi > 0 && vi <= vertices.length && ti > 0 && ti <= tex.length && ni > 0 && ni <= normals.length);
        }
        const [a, b, c] = refs.map(([i]) => vertices[i - 1]);
        const n = cross(sub(b, a), sub(c, a));
        const area2 = Math.hypot(...n);
        assert(area2 > 1e-7, `${name}: degenerate triangle`);
        assert(dot(n, normals[refs[0][2] - 1]) > 0, `${name}: inverted winding`);
        const [ta, tb, tc] = refs.map(([, i]) => tex[i - 1]);
        const uvArea2 = Math.abs((tb[0] - ta[0]) * (tc[1] - ta[1]) - (tb[1] - ta[1]) * (tc[0] - ta[0]));
        assert(uvArea2 > 1e-10, `${name}: degenerate UV`);
        assert(Math.abs((uvArea2 * 10000) / area2 - 1) < 0.02, `${name}: inconsistent metric UV density`);

        // Optional void-clearance check (ensure triangle AABB never enters open passage interior)
        if (spec.clearVoid) {
          const [vMin, vMax] = spec.clearVoid;
          const triMin = [0, 1, 2].map((k) => Math.min(a[k], b[k], c[k]));
          const triMax = [0, 1, 2].map((k) => Math.max(a[k], b[k], c[k]));
          const overlaps = [0, 1, 2].every((k) => triMax[k] > vMin[k] + 1e-3 && triMin[k] < vMax[k] - 1e-3);
          assert(!overlaps, `${name}: triangle intrudes into clear passage void ${JSON.stringify(spec.clearVoid)}`);
        }
        triangles++;
      }
    }

    assert(triangles >= 60 && used.size >= 2, `${name}: insufficient detail or material slots`);
    const actualMin = [0, 1, 2].map((i) => Math.min(...vertices.map((v) => v[i])));
    const actualMax = [0, 1, 2].map((i) => Math.max(...vertices.map((v) => v[i])));
    for (let i = 0; i < 3; i++) {
      assert(
        Math.abs(actualMin[i] - spec.min[i]) < 1e-3,
        `${name}: min[${i}] got ${actualMin[i]}, expected ${spec.min[i]}`
      );
      assert(
        Math.abs(actualMax[i] - spec.max[i]) < 1e-3,
        `${name}: max[${i}] got ${actualMax[i]}, expected ${spec.max[i]}`
      );
    }
    console.log(
      `  [OK] ${name}.obj: ${triangles} tris, ${used.size} slots, bounds [${actualMin.join(", ")}]..[${actualMax.join(", ")}]`
    );
  }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------
writeMaterialLibrary();
buildShipRamp();
buildShipGantry(true);
buildShipGantry(false);
buildShipScaffolding();
buildShipVentConduit();
buildShipColumn();
buildShipDeckSpan();
buildShipBulkheadSpan();
buildShipDoorwayWall();

const EXPECTED_SPECS = {
  SM_ShipRamp_900x300x450: { min: [0, -150, 0], max: [900, 150, 560] },
  SM_ShipGantry_600x300: { min: [-300, -150, -30], max: [300, 150, 110] },
  SM_ShipGantryOpen_600x300: { min: [-300, -150, -30], max: [300, 150, 0] },
  SM_ShipScaffolding_300x300x450: { min: [-150, -150, 0], max: [150, 150, 450] },
  SM_ShipVentConduit_600x180x160: {
    min: [-300, -90, 0],
    max: [300, 90, 160],
    clearVoid: [[-300, -74, 11.5], [300, 74, 146]],
  },
  SM_ShipColumn_100x100x450: { min: [-50, -50, 0], max: [50, 50, 450] },
  SM_ShipDeckSpan_1200x1200: { min: [-600, -600, -50], max: [600, 600, 0] },
  SM_ShipBulkheadSpan_1200x60x450: { min: [-600, -30, 0], max: [600, 30, 450] },
  SM_ShipDoorwayWall_1200x60x450: {
    min: [-600, -30, 0],
    max: [600, 30, 450],
    clearVoid: [[-168, -30, 0], [168, 30, 418]],
  },
};

console.log(`Generated 9 verticality OBJ meshes + VerticalityKit.mtl in ${outDir}`);
validateGeneratedAssets(EXPECTED_SPECS);
console.log("All 9 verticality meshes passed bounds, normal, UV, and passage-clearance checks.");

"use strict";

// Reproducible generator for the 9 signature Helios Arc hard-sci-fi FPS weapon OBJ meshes.
// Coordinate system: Unreal FPS centimetres (+X forward, +Y right, +Z up), grip near origin.
// Outward unit normals, planar metre-scale UVs (1 UV = 100 cm), strictly triangulated,
// ~800-2,000 triangles per weapon, zero degenerate faces.

const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const OUT_DIR = path.resolve(__dirname, "../../content/ship-art/weapons");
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

class WeaponMesh {
  constructor(name, comment) {
    this.name = name;
    this.lines = [
      `# Helios Arc original 3D weapon mesh: ${name}; units cm; +X forward, +Z up; ${comment}`,
      "mtllib HeliosWeapons.mtl",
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
    const p = [
      [x0, y0, z0], [x1, y0, z0], [x1, y1, z0], [x0, y1, z0],
      [x0, y0, z1], [x1, y0, z1], [x1, y1, z1], [x0, y1, z1],
    ];
    this.face([p[0], p[3], p[2], p[1]], material);
    this.face([p[4], p[5], p[6], p[7]], material);
    this.face([p[0], p[1], p[5], p[4]], material);
    this.face([p[2], p[3], p[7], p[6]], material);
    this.face([p[0], p[4], p[7], p[3]], material);
    this.face([p[1], p[2], p[6], p[5]], material);
  }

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

  // Extrude a convex CCW 2D polygon in XZ along Y in [y0, y1]
  prismXZ(polyXZ, y0, y1, material) {
    // Verify orientation in XZ: signed area > 0 means CCW from +Y -> normal of f0 points -Y
    let area = 0;
    for (let i = 0; i < polyXZ.length; i++) {
      const [x0, z0] = polyXZ[i];
      const [x1, z1] = polyXZ[(i + 1) % polyXZ.length];
      area += x0 * z1 - x1 * z0;
    }
    const pts = area >= 0 ? polyXZ : [...polyXZ].reverse();
    const f0 = pts.map(([x, z]) => [x, y0, z]);
    const f1 = pts.map(([x, z]) => [x, y1, z]);
    this.face(f0, material);
    this.face([...f1].reverse(), material);
    for (let i = 0; i < pts.length; i++) {
      const j = (i + 1) % pts.length;
      this.face([f0[i], f1[i], f1[j], f0[j]], material);
    }
  }

  cylinderX(x0, x1, cy, cz, r0, r1, segments, material) {
    const ring0 = [];
    const ring1 = [];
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

  cylinderZ(z0, z1, cx, cy, r0, r1, segments, material) {
    const ring0 = [];
    const ring1 = [];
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

  cylinderY(y0, y1, cx, cz, r, segments, material) {
    const ring0 = [];
    const ring1 = [];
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

  // Top Picatinny rail teeth from x0 to x1
  picatinnyRail(x0, x1, zBase, halfW, toothCount, material) {
    this.box(x0, x1, -halfW, halfW, zBase, zBase + 0.55, material);
    const span = x1 - x0;
    const step = span / toothCount;
    const w = step * 0.52;
    for (let i = 0; i < toothCount; i++) {
      const tx = x0 + i * step + step * 0.24;
      this.box(tx, tx + w, -halfW - 0.15, halfW + 0.15, zBase + 0.55, zBase + 0.95, material);
    }
  }

  // Ergonomic angled pistol grip + trigger guard
  pistolGrip(xBase, zBase, height, thickness, material) {
    // Swept grip prism
    this.prismXZ(
      [
        [xBase - 2.4, zBase],
        [xBase + 1.8, zBase],
        [xBase - 0.6, zBase - height],
        [xBase - 4.8, zBase - height],
      ],
      -thickness,
      thickness,
      material
    );
    // Grip texture ribs along backstrap
    for (let i = 1; i <= 4; i++) {
      const t = i / 5;
      const gx = xBase - 2.4 - t * 2.4;
      const gz = zBase - t * height;
      this.box(gx - 0.35, gx + 0.45, -thickness - 0.12, thickness + 0.12, gz - 0.35, gz + 0.35, "WeaponMetal");
    }
    // Trigger guard loop + trigger shoe
    this.box(xBase + 1.6, xBase + 7.2, -0.75, 0.75, zBase - 4.2, zBase - 3.5, "WeaponMetal");
    this.box(xBase + 6.5, xBase + 7.2, -0.75, 0.75, zBase - 4.2, zBase + 0.1, "WeaponMetal");
    this.prismXZ(
      [
        [xBase + 3.2, zBase],
        [xBase + 3.9, zBase],
        [xBase + 4.4, zBase - 2.8],
        [xBase + 3.7, zBase - 2.8],
      ],
      -0.32,
      0.32,
      "WeaponMetal"
    );
  }

  // Curved multi-segment magazine extruded in XZ
  curvedMag(xTop, zTop, segs, segLen, widthX, halfY, curveRate, material) {
    let x = xTop;
    let z = zTop;
    let ang = 0.08;
    for (let s = 0; s < segs; s++) {
      const nx = x + Math.sin(ang) * segLen;
      const nz = z - Math.cos(ang) * segLen;
      const dx = Math.cos(ang) * (widthX * 0.5);
      const dz = Math.sin(ang) * (widthX * 0.5);
      this.prismXZ(
        [
          [x - dx, z - dz],
          [x + dx, z + dz],
          [nx + dx, nz + dz],
          [nx - dx, nz - dz],
        ],
        -halfY,
        halfY,
        material
      );
      // Floorplate flange on final segment
      if (s === segs - 1) {
        this.prismXZ(
          [
            [nx - dx * 1.15, nz - dz * 1.15],
            [nx + dx * 1.15, nz + dz * 1.15],
            [nx + dx * 1.15 + Math.sin(ang) * 0.9, nz + dz * 1.15 - Math.cos(ang) * 0.9],
            [nx - dx * 1.15 + Math.sin(ang) * 0.9, nz - dz * 1.15 - Math.cos(ang) * 0.9],
          ],
          -halfY - 0.18,
          halfY + 0.18,
          "WeaponMetal"
        );
      }
      x = nx;
      z = nz;
      ang += curveRate;
    }
  }

  // Magnified rifle scope with mount rings and elevation/windage turrets
  rifleScope(xCenter, zRail, length, tubeR, objR, eyeR, material) {
    const x0 = xCenter - length * 0.5;
    const x1 = xCenter + length * 0.5;
    const zTube = zRail + 3.4;
    // Two mount rings
    for (const rx of [xCenter - length * 0.24, xCenter + length * 0.22]) {
      this.box(rx - 1.0, rx + 1.0, -1.5, 1.5, zRail, zTube - tubeR + 0.3, "WeaponMetal");
      this.cylinderX(rx - 0.9, rx + 0.9, 0, zTube, tubeR + 0.45, tubeR + 0.45, 12, "WeaponMetal");
    }
    // Scope body lathe
    this.latheX(
      [
        [x0, eyeR],
        [x0 + length * 0.2, eyeR],
        [x0 + length * 0.26, tubeR],
        [x1 - length * 0.3, tubeR],
        [x1 - length * 0.22, objR],
        [x1, objR],
      ],
      0,
      zTube,
      14,
      material
    );
    // Turret saddle + top elevation + side windage knobs
    this.box(xCenter - 1.6, xCenter + 1.6, -1.6, 1.6, zTube - 1.6, zTube + 1.6, "WeaponMetal");
    this.cylinderZ(zTube + 1.4, zTube + 3.2, xCenter, 0, 1.05, 1.0, 10, "WeaponAccent");
    this.cylinderY(1.4, 3.0, xCenter, zTube, 0.95, 10, "WeaponAccent");
  }

  // Compact red-dot / reflex optic on riser
  reflexOptic(xCenter, zRail) {
    this.box(xCenter - 2.6, xCenter + 2.6, -1.5, 1.5, zRail, zRail + 1.5, "WeaponMetal");
    this.chamferX(xCenter - 3.2, xCenter + 3.2, -1.9, 1.9, zRail + 1.4, zRail + 4.8, 0.55, 0.25, "WeaponOptic");
    this.cylinderX(xCenter - 3.5, xCenter + 3.5, 0, zRail + 3.1, 1.55, 1.55, 12, "WeaponOptic");
    this.cylinderZ(zRail + 4.7, zRail + 5.4, xCenter, 0, 0.65, 0.6, 8, "WeaponAccent");
  }

  // Vertical foregrip mounted on under-rail
  verticalGrip(xCenter, zRail, len = 8.2) {
    this.box(xCenter - 1.4, xCenter + 1.4, -1.2, 1.2, zRail - 1.0, zRail + 0.1, "WeaponMetal");
    this.cylinderZ(zRail - len, zRail - 0.9, xCenter, 0, 1.35, 1.15, 10, "WeaponPolymer");
    for (let k = 0; k < 3; k++) {
      const z = zRail - 2.6 - k * 1.9;
      this.cylinderZ(z - 0.35, z + 0.35, xCenter, 0, 1.42, 1.42, 10, "WeaponMetal");
    }
  }

  // Folded or deployed twin-leg bipod
  bipod(xMount, zRail, deployed = false) {
    this.box(xMount - 2.0, xMount + 2.0, -1.6, 1.6, zRail - 2.0, zRail + 0.2, "WeaponMetal");
    for (const sy of [-1, 1]) {
      if (deployed) {
        this.prismXZ(
          [
            [xMount - 0.7, zRail - 1.8],
            [xMount + 0.7, zRail - 1.8],
            [xMount + 2.2, zRail - 15.5],
            [xMount + 0.8, zRail - 15.5],
          ],
          sy > 0 ? 1.2 : -2.4,
          sy > 0 ? 2.4 : -1.2,
          "WeaponMetal"
        );
        this.cylinderZ(zRail - 16.5, zRail - 15.3, xMount + 1.5, sy * 1.8, 1.15, 0.9, 8, "WeaponPolymer");
      } else {
        this.cylinderX(xMount - 13.5, xMount + 0.6, sy * 2.2, zRail - 1.6, 0.68, 0.72, 8, "WeaponMetal");
        this.cylinderX(xMount - 14.8, xMount - 13.4, sy * 2.2, zRail - 1.6, 0.98, 0.88, 8, "WeaponPolymer");
      }
    }
  }

  save() {
    const filePath = path.join(OUT_DIR, `${this.name}.obj`);
    fs.writeFileSync(filePath, this.lines.join("\n") + "\n", "utf8");
    return filePath;
  }
}

// ============================================================================
// 1. SM_Weapon_AR7C — AR-7C Assault Rifle (5.56x45mm, ~86 cm)
// ============================================================================
function buildAR7C() {
  const m = new WeaponMesh("SM_Weapon_AR7C", "AR-7C Assault Rifle 5.56x45mm; ~86 cm");
  // Collapsible tactical stock (-26..-4)
  m.cylinderX(-24.0, -3.5, 0, 4.6, 1.55, 1.55, 12, "WeaponMetal");
  m.chamferX(-26.0, -14.5, -2.1, 2.1, -3.8, 6.6, 0.6, 0.25, "WeaponPolymer");
  m.box(-26.5, -25.4, -2.2, 2.2, -4.0, 6.8, "WeaponAccent");
  m.prismXZ([[-16.0, -3.2], [-14.2, -3.2], [-8.5, 3.0], [-10.5, 3.0]], -1.1, 1.1, "WeaponPolymer");

  // Upper + lower AR receiver (-4..18)
  m.chamferX(-4.0, 18.0, -2.4, 2.4, 0.2, 6.8, 0.7, 0.25, "WeaponReceiver");
  m.box(5.5, 16.0, -2.6, 2.6, -2.4, 1.2, "WeaponReceiver"); // magwell
  m.box(1.0, 11.5, 2.3, 2.9, 3.2, 5.1, "WeaponMetal"); // ejection port dust cover
  m.box(-5.4, -3.4, -1.8, 1.8, 5.4, 6.5, "WeaponMetal"); // charging handle T-latch

  // M-LOK free-float handguard (18..43) + cooling vents
  m.chamferX(18.0, 43.0, -2.2, 2.2, 1.6, 6.5, 0.85, 0.2, "WeaponReceiver");
  for (let x = 20.5; x <= 40.5; x += 3.8) {
    m.box(x, x + 2.0, -2.35, 2.35, 3.5, 4.7, "WeaponMetal");
  }
  // Full-length top Picatinny rail
  m.picatinnyRail(-3.5, 42.5, 6.5, 1.1, 16, "WeaponMetal");
  // Short lower rail + stubby vertical foregrip
  m.verticalGrip(30.0, 1.6, 7.6);
  // Top reflex optic
  m.reflexOptic(9.0, 7.45);
  // Barrel + low-profile gas block + baffled suppressor (43..60)
  m.cylinderX(42.5, 48.0, 0, 4.3, 0.95, 0.9, 12, "WeaponMetal");
  m.cylinderX(47.8, 60.5, 0, 4.3, 1.65, 1.65, 14, "WeaponMetal");
  for (const sx of [49.5, 54.0, 58.5]) {
    m.cylinderX(sx, sx + 0.5, 0, 4.3, 1.78, 1.78, 12, "WeaponAccent");
  }
  // Curved 30-rd STANAG magazine + pistol grip
  m.curvedMag(11.0, -2.0, 4, 3.4, 5.8, 1.25, 0.06, "WeaponPolymer");
  m.pistolGrip(0.0, 0.3, 10.5, 1.35, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 2. SM_Weapon_KX9 — KX-9 Submachine Gun (9x19mm, ~58 cm)
// ============================================================================
function buildKX9() {
  const m = new WeaponMesh("SM_Weapon_KX9", "KX-9 Submachine Gun 9x19mm; ~58 cm");
  // Skeleton folding PDW stock (-20..-3)
  m.box(-20.5, -18.4, -1.9, 1.9, -2.8, 6.0, "WeaponPolymer");
  m.box(-19.0, -3.0, -1.3, 1.3, 4.5, 5.9, "WeaponMetal");
  m.prismXZ([[-18.5, -2.0], [-18.5, -0.4], [-3.5, 2.2], [-3.5, 0.6]], -0.95, 0.95, "WeaponMetal");
  m.box(-4.2, -2.5, -2.2, 2.2, 0.5, 6.1, "WeaponMetal"); // folding hinge

  // Compact monolithic SMG receiver (-3..17)
  m.chamferX(-3.0, 17.0, -2.3, 2.3, 0.4, 6.6, 0.65, 0.25, "WeaponReceiver");
  m.box(6.5, 14.2, -2.1, 2.1, -2.2, 0.8, "WeaponReceiver"); // narrow 9mm magwell
  m.box(2.0, 9.5, 2.2, 2.75, 3.4, 5.0, "WeaponMetal"); // ejection port

  // Short railed CQB handguard (17..31)
  m.chamferX(17.0, 31.0, -2.15, 2.15, 1.6, 6.4, 0.75, 0.2, "WeaponReceiver");
  for (let x = 19.0; x <= 28.5; x += 3.2) {
    m.box(x, x + 1.6, -2.3, 2.3, 3.4, 4.6, "WeaponMetal");
  }
  m.picatinnyRail(-2.5, 30.5, 6.4, 1.05, 13, "WeaponMetal");
  // Short barrel + 3-lug ported flash hider (31..38)
  m.cylinderX(30.5, 34.5, 0, 4.2, 0.95, 0.95, 12, "WeaponMetal");
  m.latheX([[34.4, 1.35], [35.2, 1.35], [35.4, 1.15], [37.6, 1.25], [38.0, 1.05]], 0, 4.2, 12, "WeaponMetal");

  // Compact reflex sight + stubby vertical foregrip
  m.reflexOptic(9.0, 7.35);
  m.verticalGrip(24.5, 1.6, 6.8);

  // Curved slender 30-rd 9x19mm stick magazine
  m.curvedMag(10.5, -1.8, 5, 3.4, 3.4, 0.95, 0.055, "WeaponPolymer");
  m.pistolGrip(0.0, 0.4, 10.0, 1.3, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 3. SM_Weapon_BR47 — BR-47 Battle Rifle (7.62x39mm, ~90 cm)
// ============================================================================
function buildBR47() {
  const m = new WeaponMesh("SM_Weapon_BR47", "BR-47 Battle Rifle 7.62x39mm; ~90 cm");
  // Tactical folding polymer stock (-26..-4)
  m.prismXZ(
    [[-26.0, -4.6], [-26.0, 5.4], [-4.0, 6.0], [-4.0, 1.2]],
    -1.8,
    1.8,
    "WeaponPolymer"
  );
  m.box(-26.8, -25.6, -2.0, 2.0, -4.8, 5.6, "WeaponMetal"); // rubber buttpad
  m.box(-17.5, -9.5, -2.0, 2.0, 0.8, 3.6, "WeaponMetal"); // cheek relief recess frame

  // Stamped-style heavy battle rifle receiver (-4..20) + angled dust cover
  m.chamferX(-4.0, 20.0, -2.4, 2.4, 0.0, 5.6, 0.5, 0.2, "WeaponReceiver");
  m.chamferX(-3.2, 19.2, -2.0, 2.0, 5.2, 6.9, 0.55, 0.2, "WeaponReceiver");
  // Iconic right-side charging handle & safety selector
  m.box(5.0, 13.0, 2.3, 3.6, 3.8, 4.8, "WeaponMetal");
  m.box(12.0, 13.5, 2.4, 4.6, 3.9, 4.8, "WeaponMetal");

  // Tactical handguard + upper gas tube (20..44)
  m.chamferX(20.0, 44.0, -2.25, 2.25, 1.4, 5.6, 0.65, 0.2, "WeaponReceiver");
  m.cylinderX(19.5, 43.0, 0, 5.7, 1.15, 1.1, 12, "WeaponMetal"); // upper gas tube
  for (let x = 22.0; x <= 41.0; x += 3.5) {
    m.box(x, x + 1.8, -2.4, 2.4, 2.6, 4.2, "WeaponMetal");
  }
  m.picatinnyRail(0.0, 43.5, 6.6, 1.0, 14, "WeaponMetal");

  // Exposed rifle barrel + front sight gas block + ported muzzle brake (44..64)
  m.cylinderX(43.5, 59.5, 0, 3.8, 0.98, 0.88, 12, "WeaponMetal");
  m.box(46.0, 49.0, -1.2, 1.2, 3.2, 7.6, "WeaponMetal"); // front sight tower
  m.latheX([[59.3, 1.35], [61.2, 1.35], [61.5, 1.15], [63.8, 1.38], [64.2, 1.1]], 0, 3.8, 12, "WeaponMetal");

  // Vertical foregrip + prominent deeply-curved 7.62x39 AK banana magazine
  m.verticalGrip(31.0, 1.4, 7.2);
  m.curvedMag(13.0, 0.2, 5, 3.5, 6.2, 1.3, 0.13, "WeaponPolymer");
  m.pistolGrip(0.0, 0.1, 10.5, 1.35, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 4. SM_Weapon_DM1_762 — DM1-762 Designated Marksman Rifle (7.62x51mm, ~104 cm)
// ============================================================================
function buildDM1_762() {
  const m = new WeaponMesh("SM_Weapon_DM1_762", "DM1-762 DMR 7.62x51mm; ~104 cm");
  // Precision adjustable DMR stock (-29..-4)
  m.box(-29.0, -26.8, -2.2, 2.2, -5.2, 6.8, "WeaponPolymer"); // buttpad
  m.box(-27.0, -4.0, -1.9, 1.9, 3.8, 6.8, "WeaponPolymer"); // top tube + comb
  m.chamferX(-23.5, -11.0, -2.15, 2.15, 6.5, 8.2, 0.45, 0.2, "WeaponPolymer"); // cheek riser
  m.box(-27.0, -13.0, -1.6, 1.6, -4.6, -2.2, "WeaponMetal"); // lower monopod bar
  m.prismXZ([[-14.5, -4.0], [-12.0, -4.0], [-6.5, 3.8], [-9.0, 3.8]], -1.3, 1.3, "WeaponPolymer");

  // Heavy AR-10 / SR-25 billet receiver (-4..20)
  m.chamferX(-4.0, 20.0, -2.6, 2.6, -0.2, 7.2, 0.7, 0.25, "WeaponReceiver");
  m.box(5.0, 17.5, -2.75, 2.75, -3.2, 1.0, "WeaponReceiver"); // larger 7.62 magwell
  m.box(1.5, 13.0, 2.5, 3.1, 3.4, 5.4, "WeaponMetal");

  // Long monolithic precision handguard (20..52)
  m.chamferX(20.0, 52.0, -2.3, 2.3, 1.6, 6.9, 0.85, 0.2, "WeaponReceiver");
  for (let x = 22.5; x <= 49.0; x += 4.2) {
    m.box(x, x + 2.2, -2.45, 2.45, 3.6, 4.9, "WeaponMetal");
  }
  m.picatinnyRail(-3.5, 51.5, 6.9, 1.1, 18, "WeaponMetal");

  // Heavy fluted precision barrel + dual-chamber muzzle brake (52..75)
  m.cylinderX(51.5, 69.5, 0, 4.5, 1.25, 1.1, 14, "WeaponMetal");
  m.box(69.3, 74.8, -1.65, 1.65, 3.1, 5.9, "WeaponMetal");
  for (const bx of [70.6, 72.8]) {
    m.box(bx, bx + 1.0, -1.75, 1.75, 3.6, 5.4, "WeaponAccent");
  }

  // Large magnified marksman scope + folded front bipod
  m.rifleScope(11.0, 7.85, 28.0, 1.5, 2.6, 2.0, "WeaponOptic");
  m.bipod(48.0, 1.6, false);

  // Straight 20-rd SR-25 7.62x51mm box magazine + pistol grip
  m.box(6.5, 15.8, -1.55, 1.55, -13.2, -2.6, "WeaponPolymer");
  m.box(6.2, 16.1, -1.7, 1.7, -14.2, -13.0, "WeaponMetal");
  m.pistolGrip(0.0, 0.0, 10.6, 1.4, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 5. SM_Weapon_MCS12 — MCS-12 Combat Shotgun (12 Gauge, ~84 cm)
// ============================================================================
function buildMCS12() {
  const m = new WeaponMesh("SM_Weapon_MCS12", "MCS-12 Combat Shotgun 12 Gauge; ~84 cm");
  // Heavy tactical stock (-27..-4)
  m.prismXZ(
    [[-27.0, -5.2], [-27.0, 4.8], [-4.0, 5.6], [-4.0, 0.8]],
    -1.9,
    1.9,
    "WeaponPolymer"
  );
  m.box(-27.8, -26.6, -2.05, 2.05, -5.4, 5.0, "WeaponAccent"); // recoil pad

  // Rounded-top shotgun receiver (-4..18)
  m.chamferX(-4.0, 18.0, -2.35, 2.35, 0.2, 6.6, 0.9, 0.3, "WeaponReceiver");
  m.box(3.5, 13.0, 2.2, 2.7, 2.8, 4.9, "WeaponMetal"); // large 12ga ejection port
  m.picatinnyRail(-2.0, 16.5, 6.5, 1.0, 8, "WeaponMetal");

  // Upper 12ga barrel + lower 8-shell magazine tube (18..57)
  m.cylinderX(17.5, 57.0, 0, 5.0, 1.28, 1.22, 14, "WeaponMetal"); // main smoothbore barrel
  m.cylinderX(17.5, 54.0, 0, 2.2, 1.22, 1.22, 14, "WeaponMetal"); // under-barrel 8-rd tube
  m.box(50.0, 52.2, -1.65, 1.65, 0.8, 6.5, "WeaponMetal"); // barrel-to-tube clamp
  m.box(54.8, 56.8, -0.55, 0.55, 6.1, 7.6, "WeaponAccent"); // high-vis front bead/post sight
  // Breacher standoff choke at muzzle
  m.latheX([[56.8, 1.5], [58.5, 1.55], [59.0, 1.3]], 0, 5.0, 12, "WeaponMetal");

  // Signature Helios Arc ribbed pump-action forend with safety-amber inlays (23..43)
  m.chamferX(23.0, 43.0, -2.45, 2.45, 0.6, 4.6, 0.8, 0.25, "WeaponPolymer");
  for (let x = 25.0; x <= 40.5; x += 2.6) {
    m.box(x, x + 1.4, -2.68, 2.68, 1.3, 3.8, "WeaponAccent");
  }

  // Upper ventilated barrel heat shield (19..49) + ghost-ring rear sight
  m.chamferX(19.0, 49.0, -1.65, 1.65, 5.1, 6.65, 0.5, 0.15, "WeaponReceiver");
  for (let x = 21.0; x <= 46.5; x += 3.2) {
    m.box(x, x + 1.5, -1.78, 1.78, 5.55, 6.25, "WeaponMetal");
  }
  m.cylinderX(-1.5, 0.4, 0, 7.65, 0.85, 0.85, 12, "WeaponMetal"); // ghost-ring rear sight
  m.box(-1.6, 0.5, -1.15, -0.85, 6.8, 8.2, "WeaponMetal");
  m.box(-1.6, 0.5, 0.85, 1.15, 6.8, 8.2, "WeaponMetal");

  // Side saddle 6-shell tactical carrier on receiver left (-Y) + brass rims
  m.box(1.5, 16.5, -2.75, -2.35, 2.2, 4.4, "WeaponPolymer");
  for (let i = 0; i < 6; i++) {
    const sx = 2.6 + i * 2.4;
    m.cylinderZ(1.0, 5.8, sx, -3.25, 0.92, 0.92, 10, "WeaponAccent");
    m.cylinderZ(5.6, 6.15, sx, -3.25, 1.0, 1.0, 10, "WeaponMetal");
  }

  m.pistolGrip(0.0, 0.4, 10.6, 1.35, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 6. SM_Weapon_LR9S — LR-9S Precision Rifle (.338 LM, ~114 cm)
// ============================================================================
function buildLR9S() {
  const m = new WeaponMesh("SM_Weapon_LR9S", "LR-9S Precision Rifle .338 LM; ~114 cm");
  // Skeletonized sniper chassis stock (-32..-4) with cheek rest + rear monopod
  m.box(-32.0, -29.6, -2.3, 2.3, -5.8, 7.0, "WeaponPolymer");
  m.box(-30.0, -4.0, -2.0, 2.0, 3.6, 6.8, "WeaponReceiver");
  m.chamferX(-26.0, -13.0, -2.25, 2.25, 6.6, 8.8, 0.5, 0.2, "WeaponPolymer"); // tall cheek rest
  m.box(-30.0, -15.5, -1.7, 1.7, -5.2, -2.6, "WeaponReceiver");
  m.box(-23.0, -20.5, -1.7, 1.7, -2.8, 4.0, "WeaponReceiver"); // thumbhole divider strut
  m.prismXZ([[-16.5, -4.8], [-14.0, -4.8], [-6.5, 3.6], [-9.0, 3.6]], -1.4, 1.4, "WeaponReceiver");

  // Heavy precision bolt-action receiver (-4..22) + bolt handle
  m.chamferX(-4.0, 22.0, -2.7, 2.7, 0.0, 7.4, 0.75, 0.25, "WeaponReceiver");
  m.cylinderY(2.5, 6.2, 2.0, 4.8, 0.65, 8, "WeaponMetal"); // bolt stem
  m.cylinderX(1.1, 3.1, 6.2, 4.8, 1.1, 1.1, 10, "WeaponMetal"); // oversized tactical bolt knob

  // Long precision chassis forend (22..56)
  m.chamferX(22.0, 56.0, -2.4, 2.4, 1.2, 6.4, 0.85, 0.25, "WeaponReceiver");
  for (let x = 25.0; x <= 52.0; x += 4.5) {
    m.box(x, x + 2.4, -2.55, 2.55, 3.0, 4.6, "WeaponMetal");
  }
  m.picatinnyRail(-3.0, 54.0, 7.2, 1.1, 18, "WeaponMetal");

  // Heavy free-floated match barrel + oversized tank muzzle brake (56..82)
  m.cylinderX(55.5, 75.5, 0, 4.8, 1.55, 1.32, 14, "WeaponMetal");
  m.chamferX(75.2, 82.0, -2.2, 2.2, 3.0, 6.6, 0.45, 0.2, "WeaponMetal");
  for (const bx of [76.5, 78.6, 80.5]) {
    m.box(bx, bx + 0.9, -2.35, 2.35, 3.6, 6.0, "WeaponAccent");
  }

  // Long-range precision scope (34 cm) + folded heavy bipod
  m.rifleScope(13.0, 8.15, 34.0, 1.65, 3.0, 2.15, "WeaponOptic");
  m.bipod(52.0, 1.2, false);

  // Detachable 5-round .338 LM precision box magazine
  m.box(6.0, 16.8, -1.65, 1.65, -9.8, 0.4, "WeaponMetal");
  m.box(5.6, 17.2, -1.85, 1.85, -10.8, -9.5, "WeaponPolymer");
  m.pistolGrip(0.0, 0.1, 10.8, 1.45, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 7. SM_Weapon_HMG556 — HMG-556 Light Machine Gun (5.56x45mm, ~98 cm)
// ============================================================================
function buildHMG556() {
  const m = new WeaponMesh("SM_Weapon_HMG556", "HMG-556 Light Machine Gun 5.56x45mm; ~98 cm");
  // Heavy tubular SAW skeleton stock (-27..-5)
  m.box(-27.0, -24.4, -2.4, 2.4, -5.6, 7.2, "WeaponPolymer");
  m.box(-25.0, -5.0, -2.1, 2.1, 4.4, 7.0, "WeaponMetal");
  m.box(-25.0, -5.0, -1.8, 1.8, -4.6, -2.4, "WeaponMetal");
  m.box(-17.0, -14.5, -1.8, 1.8, -2.6, 4.6, "WeaponMetal");

  // Heavy boxy LMG receiver + hinged top feed tray cover (-5..26)
  m.chamferX(-5.0, 26.0, -3.5, 3.5, -0.4, 8.6, 0.7, 0.25, "WeaponReceiver");
  m.chamferX(-1.0, 22.0, -3.1, 3.1, 8.4, 10.2, 0.55, 0.2, "WeaponReceiver"); // top feed cover
  m.picatinnyRail(0.0, 21.0, 10.2, 1.15, 10, "WeaponMetal");
  m.reflexOptic(10.5, 11.15);

  // Heavy ventilated barrel shroud & lower gas cylinder (26..52)
  m.chamferX(26.0, 52.0, -3.0, 3.0, 1.2, 7.8, 0.9, 0.25, "WeaponReceiver");
  for (let x = 28.5; x <= 49.0; x += 3.8) {
    m.box(x, x + 2.0, -3.15, 3.15, 4.4, 6.2, "WeaponMetal");
  }
  // Quick-change heavy barrel + gas regulator + flash hider (52..71)
  m.cylinderX(51.5, 67.0, 0, 5.4, 1.45, 1.3, 14, "WeaponMetal");
  m.cylinderX(51.5, 60.0, 0, 2.5, 1.15, 1.1, 12, "WeaponMetal"); // lower gas piston tube
  m.box(58.0, 61.0, -1.4, 1.4, 2.0, 9.2, "WeaponMetal"); // front sight / gas block tower
  m.latheX([[66.8, 1.7], [68.4, 1.7], [68.8, 1.45], [70.8, 1.65], [71.2, 1.35]], 0, 5.4, 12, "WeaponMetal");

  // 100-round olive/tactical ammo box underneath + linked brass cartridge belt!
  m.chamferX(10.0, 23.0, -5.2, 5.2, -11.5, -0.8, 0.8, 0.3, "WeaponPolymer");
  m.box(11.5, 21.5, -5.4, 5.4, -7.2, -5.6, "WeaponMetal"); // box reinforcement strap
  // Visible brass ammunition belt feeding up into left side of feed tray
  for (let i = 0; i < 6; i++) {
    const bz = -1.2 + i * 1.45;
    m.cylinderX(13.5, 19.5, -4.2, bz, 0.55, 0.45, 8, "WeaponAccent");
  }

  // Deployed sturdy forward bipod + heavy pistol grip
  m.bipod(48.0, 1.2, true);
  m.pistolGrip(0.0, -0.2, 11.0, 1.5, "WeaponPolymer");
  m.save();
  return m;
}

// ============================================================================
// 8. SM_Weapon_CP9 — CP-9 Service Pistol (9x19mm, ~21 cm)
// ============================================================================
function buildCP9() {
  const m = new WeaponMesh("SM_Weapon_CP9", "CP-9 Service Pistol 9x19mm; ~21 cm");
  // Machined upper slide (-4..16.5) with fine front & rear cocking serrations
  m.chamferX(-4.0, 16.5, -1.55, 1.55, 3.0, 6.2, 0.45, 0.2, "WeaponReceiver");
  for (let x = -3.0; x <= 1.6; x += 0.52) {
    m.box(x, x + 0.26, -1.68, 1.68, 3.4, 5.8, "WeaponMetal"); // rear serrations
  }
  for (let x = 10.8; x <= 14.8; x += 0.52) {
    m.box(x, x + 0.26, -1.68, 1.68, 3.4, 5.8, "WeaponMetal"); // front serrations
  }
  // Ejection port + exposed barrel hood + optic-ready cover plate with 2 screws
  m.box(3.5, 8.8, -1.2, 1.65, 4.4, 6.32, "WeaponMetal");
  m.box(-1.6, 2.4, -1.15, 1.15, 6.1, 6.45, "WeaponMetal");
  for (const sx of [-0.7, 1.5]) {
    m.cylinderZ(6.35, 6.62, sx, -0.65, 0.26, 0.26, 8, "WeaponAccent");
    m.cylinderZ(6.35, 6.62, sx, 0.65, 0.26, 0.26, 8, "WeaponAccent");
  }
  // Barrel muzzle + lower recoil guide rod cap
  m.cylinderX(16.2, 17.3, 0, 4.9, 0.78, 0.78, 14, "WeaponMetal");
  m.cylinderX(16.1, 16.8, 0, 3.45, 0.45, 0.45, 10, "WeaponMetal");
  // Rear notch sight + high-vis front post sight
  m.box(-3.3, -1.7, -1.12, -0.35, 6.1, 7.05, "WeaponMetal");
  m.box(-3.3, -1.7, 0.35, 1.12, 6.1, 7.05, "WeaponMetal");
  m.box(14.6, 15.8, -0.35, 0.35, 6.1, 7.18, "WeaponAccent");

  // Polymer lower frame + Picatinny dust-cover accessory rail
  m.chamferX(-3.6, 16.0, -1.48, 1.48, 1.1, 3.1, 0.35, 0.15, "WeaponPolymer");
  for (let x = 9.8; x <= 15.0; x += 1.05) {
    m.box(x, x + 0.55, -1.28, 1.28, 0.58, 1.15, "WeaponMetal");
  }
  // Slide lock, takedown lever, frame pins, mag release button
  m.box(2.0, 5.4, -1.76, -1.4, 2.2, 3.0, "WeaponMetal");
  m.box(2.0, 5.4, 1.4, 1.76, 2.2, 3.0, "WeaponMetal");
  m.box(7.2, 9.2, -1.76, 1.76, 1.9, 2.7, "WeaponMetal");
  m.cylinderY(-1.72, 1.72, 4.0, 1.8, 0.35, 8, "WeaponMetal");
  m.cylinderY(-1.72, 1.72, -1.2, 1.7, 0.32, 8, "WeaponMetal");
  m.box(1.5, 2.7, -1.76, -1.35, -0.8, 0.3, "WeaponAccent");

  // Swept 17-round service grip + textured side panels + front-strap grooves + magwell
  m.prismXZ(
    [[-3.2, 1.4], [2.4, 1.4], [-0.4, -9.8], [-6.0, -9.8]],
    -1.45,
    1.45,
    "WeaponPolymer"
  );
  for (let k = 0; k < 7; k++) {
    const t = (k + 1) / 8;
    const gx = -3.2 - t * 2.8;
    const gz = 1.4 - t * 11.2;
    m.box(gx + 0.5, gx + 4.6, -1.58, 1.58, gz - 0.42, gz + 0.42, "WeaponMetal");
  }
  // Flared tactical magwell funnel + magazine basepad
  m.chamferX(-6.5, 0.1, -1.68, 1.68, -10.2, -9.1, 0.4, 0.15, "WeaponMetal");
  m.prismXZ(
    [[-6.2, -9.9], [-0.1, -9.9], [-0.5, -11.4], [-6.6, -11.4]],
    -1.55,
    1.55,
    "WeaponPolymer"
  );
  // Squared tactical trigger guard + trigger + trigger safety blade
  m.box(2.2, 9.2, -0.7, 0.7, -3.2, -2.4, "WeaponPolymer");
  m.box(8.4, 9.3, -0.7, 0.7, -3.2, 1.2, "WeaponPolymer");
  m.prismXZ([[4.2, 1.2], [4.9, 1.2], [5.4, -1.7], [4.7, -1.7]], -0.3, 0.3, "WeaponMetal");
  m.save();
  return m;
}

// ============================================================================
// 9. SM_Weapon_CP45 — CP-45 Tactical Pistol (.45 ACP, ~23 cm)
// ============================================================================
function buildCP45() {
  const m = new WeaponMesh("SM_Weapon_CP45", "CP-45 Tactical Pistol .45 ACP; ~23 cm");
  // Heavier wide-body .45 ACP slide (-4.5..18.0) with chamfered top flat & fine serrations
  m.chamferX(-4.5, 18.0, -1.75, 1.75, 3.1, 6.6, 0.55, 0.22, "WeaponMetal");
  for (let x = -3.4; x <= 1.6; x += 0.52) {
    m.box(x, x + 0.28, -1.88, 1.88, 3.5, 6.1, "WeaponReceiver");
  }
  for (let x = 11.4; x <= 16.0; x += 0.52) {
    m.box(x, x + 0.28, -1.88, 1.88, 3.5, 6.1, "WeaponReceiver");
  }
  // Ejection port + optic cut cover plate with fasteners + extended threaded tactical barrel
  m.box(3.8, 9.4, -1.3, 1.85, 4.6, 6.72, "WeaponReceiver");
  m.box(-1.8, 2.6, -1.25, 1.25, 6.5, 6.85, "WeaponReceiver");
  for (const sx of [-0.8, 1.6]) {
    m.cylinderZ(6.75, 7.02, sx, -0.7, 0.28, 0.28, 8, "WeaponAccent");
    m.cylinderZ(6.75, 7.02, sx, 0.7, 0.28, 0.28, 8, "WeaponAccent");
  }
  m.latheX([[17.8, 0.96], [19.4, 0.96], [19.6, 1.08], [20.2, 1.02]], 0, 5.1, 14, "WeaponAccent");
  m.cylinderX(17.6, 18.5, 0, 3.6, 0.5, 0.5, 10, "WeaponMetal"); // recoil spring plug
  // External tactical hammer + suppressor-height iron sights
  m.prismXZ([[-5.8, 3.6], [-4.4, 3.4], [-4.4, 5.4], [-6.1, 5.0]], -0.45, 0.45, "WeaponMetal");
  m.box(-3.6, -1.8, -1.2, -0.4, 6.5, 7.6, "WeaponMetal");
  m.box(-3.6, -1.8, 0.4, 1.2, 6.5, 7.6, "WeaponMetal");
  m.box(16.0, 17.3, -0.38, 0.38, 6.5, 7.72, "WeaponAccent");

  // Lower heavy frame with extended beavertail & full under-rail
  m.chamferX(-5.2, 17.4, -1.68, 1.68, 1.0, 3.2, 0.4, 0.16, "WeaponPolymer");
  for (let x = 10.2; x <= 16.2; x += 1.05) {
    m.box(x, x + 0.55, -1.42, 1.42, 0.42, 1.05, "WeaponMetal");
  }
  // Ambidextrous thumb safety, slide stop, frame pins, mag release
  m.box(-3.8, -1.2, -2.08, 2.08, 2.6, 3.5, "WeaponMetal");
  m.box(2.5, 5.8, -1.98, -1.6, 2.1, 3.0, "WeaponMetal");
  m.cylinderY(-1.92, 1.92, 4.2, 1.8, 0.38, 8, "WeaponMetal");
  m.cylinderY(-1.92, 1.92, -1.4, 1.6, 0.34, 8, "WeaponMetal");
  m.box(1.8, 3.0, -1.95, -1.55, -0.9, 0.2, "WeaponAccent");

  // Wider .45 ACP tactical grip + checkering ribs + flared magwell + baseplate
  m.prismXZ(
    [[-3.6, 1.3], [2.6, 1.3], [-0.4, -10.4], [-6.6, -10.4]],
    -1.62,
    1.62,
    "WeaponPolymer"
  );
  for (let k = 0; k < 7; k++) {
    const t = (k + 1) / 8;
    const gx = -3.6 - t * 3.0;
    const gz = 1.3 - t * 11.7;
    m.box(gx + 0.6, gx + 5.0, -1.76, 1.76, gz - 0.45, gz + 0.45, "WeaponReceiver");
  }
  m.chamferX(-7.1, 0.1, -1.88, 1.88, -10.7, -9.5, 0.42, 0.15, "WeaponMetal");
  m.prismXZ(
    [[-6.9, -10.5], [-0.1, -10.5], [-0.5, -12.2], [-7.3, -12.2]],
    -1.78,
    1.78,
    "WeaponPolymer"
  );
  // Trigger guard + skeletonized match trigger
  m.box(2.4, 9.8, -0.78, 0.78, -3.4, -2.5, "WeaponPolymer");
  m.box(9.0, 9.9, -0.78, 0.78, -3.4, 1.1, "WeaponPolymer");
  m.prismXZ([[4.4, 1.1], [5.2, 1.1], [5.6, -1.9], [4.8, -1.9]], -0.35, 0.35, "WeaponAccent");
  m.save();
  return m;
}

// ============================================================================
// Write HeliosWeapons.mtl + Generate & Validate All 9 Weapons
// ============================================================================
const MTL_CONTENT = `# Material library for Helios Arc 3D FPS Weapon Meshes
newmtl WeaponReceiver
Kd 0.16 0.18 0.20
Ks 0.45 0.45 0.45
Ns 64

newmtl WeaponMetal
Kd 0.26 0.29 0.32
Ks 0.75 0.75 0.75
Ns 96

newmtl WeaponPolymer
Kd 0.11 0.12 0.13
Ks 0.18 0.18 0.18
Ns 24

newmtl WeaponAccent
Kd 0.82 0.50 0.14
Ks 0.55 0.45 0.25
Ns 48

newmtl WeaponOptic
Kd 0.08 0.10 0.12
Ks 0.85 0.85 0.90
Ns 128
`;

fs.writeFileSync(path.join(OUT_DIR, "HeliosWeapons.mtl"), MTL_CONTENT, "utf8");

const builders = [
  buildAR7C,
  buildKX9,
  buildBR47,
  buildDM1_762,
  buildMCS12,
  buildLR9S,
  buildHMG556,
  buildCP9,
  buildCP45,
];

const results = [];
for (const build of builders) {
  const mesh = build();
  const dims = [0, 1, 2].map((i) => Number((mesh.max[i] - mesh.min[i]).toFixed(2)));
  assert.equal(mesh.degenerateTris, 0, `${mesh.name} has degenerate triangles`);
  assert.ok(
    mesh.triangles >= 800 && mesh.triangles <= 2000,
    `${mesh.name} triangle count ${mesh.triangles} outside target 800-2000`
  );
  assert.ok(dims[0] > 18 && dims[0] < 130, `${mesh.name} length ${dims[0]}cm out of realistic FPS bounds`);
  results.push({
    name: mesh.name,
    triangles: mesh.triangles,
    degenerate: mesh.degenerateTris,
    dims_cm: dims,
    bounds_min: mesh.min.map((v) => Number(v.toFixed(2))),
    bounds_max: mesh.max.map((v) => Number(v.toFixed(2))),
    materials: [...mesh.usedMaterials],
  });
}

console.log(`Generated ${results.length} Helios Arc 3D weapon OBJ meshes + HeliosWeapons.mtl in ${OUT_DIR}:`);
for (const r of results) {
  console.log(
    `  ${r.name.padEnd(20)} tris=${String(r.triangles).padStart(4)}  degen=${r.degenerate}  size=${r.dims_cm.join("x")} cm`
  );
}

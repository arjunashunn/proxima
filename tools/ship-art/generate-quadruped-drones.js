"use strict";

// Reproducible generator for Helios Arc hard-sci-fi 3D Quadruped Drone OBJ meshes.
// Coordinate contract: +X forward, +Y right, +Z up, Z = 0 feet resting on deck.
// Units: centimetres (1 UV unit = 100 cm). Outward normals, triangulated faces, zero degenerate tris.
const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const outDir = path.resolve(__dirname, "../../content/ship-art/drones");
fs.mkdirSync(outDir, { recursive: true });

const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const scale = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
const cross = (a, b) => [
  a[1] * b[2] - a[2] * b[1],
  a[2] * b[0] - a[0] * b[2],
  a[0] * b[1] - a[1] * b[0]
];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const mag = a => Math.hypot(a[0], a[1], a[2]);
const unit = a => {
  const len = mag(a);
  if (len < 1e-8) throw Error(`Degenerate vector: ${a.join(",")}`);
  return [a[0] / len, a[1] / len, a[2] / len];
};

class DroneMesh {
  constructor(name, comment) {
    this.name = name;
    this.lines = [
      `# Helios Arc hard-sci-fi quadruped drone: ${name}; +X forward, Z=0 deck contact; units cm; ${comment}`,
      "mtllib QuadrupedDrones.mtl",
      `o ${name}`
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
      assert.ok(Number.isFinite(p[i]), `Non-finite vertex coordinate in ${this.name}`);
      if (p[i] < this.min[i]) this.min[i] = p[i];
      if (p[i] > this.max[i]) this.max[i] = p[i];
    }
  }

  face(points, material) {
    assert.ok(points.length >= 3, "Face requires >= 3 vertices");
    const e1 = sub(points[1], points[0]);
    const e2 = sub(points[2], points[0]);
    const nVec = cross(e1, e2);
    const nLen = mag(nVec);
    if (nLen < 1e-6) {
      throw Error(`Degenerate face in ${this.name} (material=${material})`);
    }
    const u = unit(e1);
    const n = scale(nVec, 1 / nLen);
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
      const a = points[0], b = points[i], c = points[i + 1];
      const triArea = 0.5 * mag(cross(sub(b, a), sub(c, a)));
      if (triArea < 1e-5) {
        this.degenerateTris++;
        throw Error(`Degenerate triangle (area=${triArea}) in ${this.name}`);
      }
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
    assert.ok(x1 > x0 && y1 > y0 && z1 > z0, `Invalid box bounds in ${this.name}`);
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

  // Chamfered hard-sci-fi hull extruded along X with octagonal YZ profile & end bevels
  chamferX(x0, x1, y0, y1, z0, z1, corner, bevel, material) {
    const maxBevel = Math.min((x1 - x0) * 0.3, (y1 - y0) * 0.3, (z1 - z0) * 0.3);
    const bv = Math.min(bevel, maxBevel);
    const ring = (x, inset) => {
      const a = y0 + inset, b = y1 - inset, c = z0 + inset, d = z1 - inset;
      const k = Math.min(Math.max(0.15, corner - inset * 0.5), (b - a) * 0.35, (d - c) * 0.35);
      return [
        [x, a + k, c], [x, b - k, c], [x, b, c + k], [x, b, d - k],
        [x, b - k, d], [x, a + k, d], [x, a, d - k], [x, a, c + k]
      ];
    };
    const rings = [ring(x0, bv), ring(x0 + bv, 0), ring(x1 - bv, 0), ring(x1, bv)];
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
  // Note: in XZ plane, (1,0,0) x (0,0,1) = (0,-1,0), so CCW XZ ring faces -Y!
  prismXZ(polyXZ, y0, y1, material) {
    const n = polyXZ.length;
    const f0 = polyXZ.map(([x, z]) => [x, y0, z]);
    const f1 = polyXZ.map(([x, z]) => [x, y1, z]);
    this.face(f0, material);
    this.face([...f1].reverse(), material);
    for (let i = 0; i < n; i++) {
      const j = (i + 1) % n;
      this.face([f0[i], f1[i], f1[j], f0[j]], material);
    }
  }

  // Tapered or straight oriented strut from p0 to p1 with rectangular cross-section
  // halfU = half-width in XZ-perp plane, halfV = half-width along Y
  strut(p0, p1, halfU0, halfV0, halfU1, halfV1, material) {
    const axis = unit(sub(p1, p0));
    let v = [0, 1, 0];
    if (Math.abs(dot(axis, v)) > 0.95) v = [1, 0, 0];
    const u = unit(cross(v, axis));
    const vOrtho = unit(cross(axis, u)); // ensures cross(u, vOrtho) == axis

    const mkRing = (center, hu, hv) => [
      add(center, add(scale(u, -hu), scale(vOrtho, -hv))),
      add(center, add(scale(u, hu), scale(vOrtho, -hv))),
      add(center, add(scale(u, hu), scale(vOrtho, hv))),
      add(center, add(scale(u, -hu), scale(vOrtho, hv)))
    ];
    const r0 = mkRing(p0, halfU0, halfV0);
    const r1 = mkRing(p1, halfU1, halfV1);

    this.face([r0[0], r0[3], r0[2], r0[1]], material); // -axis cap
    this.face([r1[0], r1[1], r1[2], r1[3]], material); // +axis cap
    for (let i = 0; i < 4; i++) {
      const j = (i + 1) % 4;
      this.face([r0[i], r0[j], r1[j], r1[i]], material);
    }
  }

  // Cylinder along X from x0 to x1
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
  cylinderY(y0, y1, cx, cz, r0, r1, segments, material) {
    const ring0 = [], ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cx + r0 * ca, y0, cz + r0 * sa]);
      ring1.push([cx + r1 * ca, y1, cz + r1 * sa]);
    }
    // CCW in XZ faces -Y
    this.face(ring0, material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring1[i], ring1[j], ring0[j]], material);
    }
    this.face([...ring1].reverse(), material);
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

  write(filePath) {
    fs.writeFileSync(filePath, this.lines.join("\n") + "\n", "utf8");
    const size = [
      this.max[0] - this.min[0],
      this.max[1] - this.min[1],
      this.max[2] - this.min[2]
    ];
    return {
      name: this.name,
      file: path.basename(filePath),
      vertices: this.v,
      triangles: this.triangles,
      degenerateTris: this.degenerateTris,
      materials: [...this.usedMaterials].sort(),
      boundsMin: this.min.map(n => Number(n.toFixed(2))),
      boundsMax: this.max.map(n => Number(n.toFixed(2))),
      dimensionsCm: size.map(n => Number(n.toFixed(2)))
    };
  }
}

// Articulated quadruped leg builder: hip servo + upper thigh armor + hydraulic cylinder +
// knee actuator drum + tapered lower shin + ankle clevis + broad foot pad flush at Z = 0.0
function addQuadrupedLeg(m, opts) {
  const {
    hipX, hipY, hipZ,
    kneeX, kneeY, kneeZ,
    ankleX, ankleY, ankleZ,
    sideSign, // -1 left, +1 right
    armorMat, frameMat, jointMat,
    heavy = false
  } = opts;

  const yIn = sideSign > 0 ? hipY - 5.0 : hipY + 5.0;
  const yOut = sideSign > 0 ? hipY + 4.8 : hipY - 4.8;
  const y0 = Math.min(yIn, yOut);
  const y1 = Math.max(yIn, yOut);

  // Hip abduction servo drum & mounting bracket
  const hipR = heavy ? 7.6 : 6.4;
  m.cylinderY(y0, y1, hipX, hipZ, hipR, hipR, 12, jointMat);
  m.cylinderY(
    sideSign > 0 ? y1 : y0 - 1.4,
    sideSign > 0 ? y1 + 1.4 : y0,
    hipX, hipZ, hipR * 0.62, hipR * 0.55, 10, armorMat
  );

  // Upper thigh inner frame + armored outer fairing
  const legY = sideSign > 0 ? hipY + 2.4 : hipY - 2.4;
  const hipPt = [hipX, legY, hipZ];
  const kneePt = [kneeX, kneeY, kneeZ];
  const anklePt = [ankleX, ankleY, ankleZ];

  const thighU0 = heavy ? 5.6 : 4.4;
  const thighU1 = heavy ? 4.4 : 3.4;
  const thighV = heavy ? 3.2 : 2.5;
  m.strut(hipPt, kneePt, thighU0, thighV, thighU1, thighV * 0.85, armorMat);

  // Inner hydraulic damper piston running parallel on inner face
  const pistonY = legY - sideSign * (thighV + 0.9);
  m.strut([hipX + (kneeX > hipX ? -2 : 2), pistonY, hipZ - 3.5], [kneeX, pistonY, kneeZ + 2.5], 1.4, 1.3, 1.1, 1.1, frameMat);

  // Knee servo actuator drum
  const kneeR = heavy ? 5.6 : 4.5;
  const ky0 = kneeY - (heavy ? 3.6 : 3.0);
  const ky1 = kneeY + (heavy ? 3.6 : 3.0);
  m.cylinderY(ky0, ky1, kneeX, kneeZ, kneeR, kneeR, 12, jointMat);
  m.cylinderY(ky0 - 0.8, ky1 + 0.8, kneeX, kneeZ, kneeR * 0.52, kneeR * 0.52, 10, frameMat);

  // Lower shin segment (tapered robotic tibia + outer armor plate)
  const shinU0 = heavy ? 4.0 : 3.1;
  const shinU1 = heavy ? 2.8 : 2.2;
  const shinV = heavy ? 2.5 : 1.9;
  m.strut(kneePt, anklePt, shinU0, shinV, shinU1, shinV * 0.8, frameMat);
  // Outer shin armor shield along upper 65% of shin
  const shinMid = [
    kneeX + (ankleX - kneeX) * 0.65,
    kneeY + sideSign * (shinV + 0.6),
    kneeZ + (ankleZ - kneeZ) * 0.65
  ];
  m.strut([kneeX, kneeY + sideSign * (shinV + 0.6), kneeZ], shinMid, shinU0 * 0.85, 1.1, shinU1 * 0.8, 0.9, armorMat);

  // Ankle ball-clevis + broad deck-contact paw pad flush at Z = 0.0
  const footHalfX = heavy ? 6.2 : 5.0;
  const footHalfY = heavy ? 4.4 : 3.6;
  const padH = heavy ? 4.2 : 3.4;
  m.cylinderY(ankleY - 2.4, ankleY + 2.4, ankleX, ankleZ, 2.8, 2.8, 10, jointMat);
  // Tapered hoof block from Z = 0.0 to Z = padH + 2.5
  m.prismXZ(
    [
      [ankleX - footHalfX, 0.0],
      [ankleX + footHalfX, 0.0],
      [ankleX + footHalfX * 0.72, padH],
      [ankleX + footHalfX * 0.42, ankleZ + 0.5],
      [ankleX - footHalfX * 0.48, ankleZ + 0.5],
      [ankleX - footHalfX * 0.78, padH]
    ],
    ankleY - footHalfY,
    ankleY + footHalfY,
    frameMat
  );
  // Toe bumper cap
  m.box(
    ankleX + footHalfX * 0.55, ankleX + footHalfX * 1.05,
    ankleY - footHalfY * 0.8, ankleY + footHalfY * 0.8,
    0.0, padH * 0.8,
    jointMat
  );
}

// ---------------------------------------------------------------------------
// 1. QD-1 "Watcher" — Matte White/Slate Reconnaissance Quadruped
// ---------------------------------------------------------------------------
function buildQD1Watcher() {
  const m = new DroneMesh("SM_Drone_QD1_Watcher", "Reconnaissance patrol quadruped drone");

  // Inner dark structural spine
  m.chamferX(-40, 40, -14, 14, 46, 62, 3.0, 1.5, "DroneFrame");

  // Matte white sloped dorsal reconnaissance shell
  m.prismXZ(
    [
      [-43, 50],
      [44, 50],
      [49, 57],
      [34, 68],
      [-34, 68],
      [-46, 60]
    ],
    -15.5, 15.5,
    "DroneClean"
  );

  // Side armored flank panels (white matte plates with service recesses)
  for (const s of [-1, 1]) {
    const y0 = s > 0 ? 14.5 : -18.5;
    const y1 = s > 0 ? 18.5 : -14.5;
    m.chamferX(-26, 28, y0, y1, 50, 64, 2.2, 1.2, "DroneClean");
    // Recessed vent louvre ribs
    for (let x = -14; x <= 14; x += 7) {
      m.box(x, x + 3.2, s > 0 ? 18.2 : -19.2, s > 0 ? 19.2 : -18.2, 53, 61, "DroneFrame");
    }
  }

  // Forward nose optical cowling (+X front)
  m.chamferX(42, 54, -10, 10, 50, 63, 2.4, 1.4, "DroneClean");
  m.box(52, 56, -7.5, 7.5, 52.5, 60.5, "DroneFrame");
  // Recessed forward proximity sensor lenses
  m.cylinderX(55.5, 57.5, -3.4, 56.5, 2.2, 2.0, 12, "DroneOptic");
  m.cylinderX(55.5, 57.5, 3.4, 56.5, 2.2, 2.0, 12, "DroneAmber");

  // Rear battery pack & cooling exhaust grille (-X)
  m.chamferX(-51, -41, -11, 11, 50, 62, 2.0, 1.2, "DroneFrame");
  m.box(-52.5, -50.5, -8, 8, 53, 59, "DroneJoint");

  // Dorsal gimbal pedestal + Binocular / LIDAR Optical Sensor Pod (signature Watcher silhouette)
  m.cylinderZ(67.5, 74.0, 6, 0, 7.5, 5.8, 12, "DroneJoint");
  m.box(-4, 16, -6.5, 6.5, 73.0, 76.5, "DroneFrame");
  // Main binocular optical housing
  m.chamferX(-10, 22, -11.5, 11.5, 75.5, 89.5, 2.5, 1.5, "DroneClean");
  // Recessed front face bezel + twin circular optical lenses (cyan LIDAR + amber thermal)
  m.box(20.5, 23.2, -9.2, 9.2, 77.5, 87.5, "DroneFrame");
  m.cylinderX(22.8, 25.0, -4.4, 82.5, 3.4, 3.0, 14, "DroneOptic");
  m.cylinderX(22.8, 25.0, 4.4, 82.5, 3.4, 3.0, 14, "DroneAmber");
  // Top LIDAR rangefinder cap
  m.chamferX(-4, 16, -6.5, 6.5, 89.0, 92.5, 1.2, 0.8, "DroneFrame");

  // Top comms antenna mast (rear dorsal spine -> total height ~94 cm)
  m.cylinderZ(67.5, 73.0, -28, -6, 2.4, 1.8, 10, "DroneJoint");
  m.cylinderZ(73.0, 94.0, -28, -6, 0.85, 0.45, 8, "DroneFrame");
  m.cylinderZ(93.5, 95.5, -28, -6, 1.2, 0.9, 8, "DroneOptic");

  // 4 Articulated Dual-Segment Reconnaissance Legs (Z = 0.0 feet)
  const legSpecs = [
    // Front Left & Right (forward reach, rearward-flexed knee like Boston Dynamics/Helios sheet)
    { hipX: 30, hipY: -18, hipZ: 54, kneeX: 38, kneeY: -22, kneeZ: 30, ankleX: 46, ankleY: -23, ankleZ: 6.5, sideSign: -1 },
    { hipX: 30, hipY: 18,  hipZ: 54, kneeX: 38, kneeY: 22,  kneeZ: 30, ankleX: 46, ankleY: 23,  ankleZ: 6.5, sideSign: 1 },
    // Rear Left & Right
    { hipX: -30, hipY: -18, hipZ: 54, kneeX: -42, kneeY: -22, kneeZ: 30, ankleX: -46, ankleY: -23, ankleZ: 6.5, sideSign: -1 },
    { hipX: -30, hipY: 18,  hipZ: 54, kneeX: -42, kneeY: 22,  kneeZ: 30, ankleX: -46, ankleY: 23,  ankleZ: 6.5, sideSign: 1 }
  ];
  for (const leg of legSpecs) {
    addQuadrupedLeg(m, { ...leg, armorMat: "DroneClean", frameMat: "DroneFrame", jointMat: "DroneJoint", heavy: false });
  }

  return m.write(path.join(outDir, "SM_Drone_QD1_Watcher.obj"));
}

// ---------------------------------------------------------------------------
// 2. QD-2 "Warden" — Dark Armored Tactical Security Quadruped w/ Combat Turret
// ---------------------------------------------------------------------------
function buildQD2Warden() {
  const m = new DroneMesh("SM_Drone_QD2_Warden", "Armored tactical security quadruped drone with dorsal combat turret");

  // Heavy lower ballistic underbelly frame
  m.chamferX(-42, 42, -16, 16, 44, 62, 3.0, 1.8, "DroneFrame");

  // Angular dark armored dorsal carapace
  m.prismXZ(
    [
      [-46, 48],
      [46, 48],
      [51, 56],
      [36, 70],
      [-36, 70],
      [-49, 60]
    ],
    -17.5, 17.5,
    "DroneArmor"
  );

  // Heavy ballistic shoulder cheek plates & side armor skirts
  for (const s of [-1, 1]) {
    const yIn = s > 0 ? 16.5 : -21.5;
    const yOut = s > 0 ? 21.5 : -16.5;
    m.chamferX(-32, 34, yIn, yOut, 48, 66, 2.5, 1.5, "DroneArmor");
    // Recessed reactive plate seam bar
    m.box(-20, 22, s > 0 ? 21.0 : -22.2, s > 0 ? 22.2 : -21.0, 54, 59, "DroneJoint");
  }

  // Armored tactical head/chin guard + glowing AMBER optical sensor bar (+X)
  m.chamferX(43, 55, -13, 13, 49, 65, 2.6, 1.6, "DroneArmor");
  m.box(53, 56.5, -10.5, 10.5, 53.5, 60.5, "DroneFrame");
  // Signature glowing amber sensor visor bar
  m.box(55.5, 57.5, -9.0, 9.0, 55.2, 59.0, "DroneAmber");
  // Chin armor deflectors
  m.box(46, 54, -8, 8, 46.5, 50.0, "DroneJoint");

  // Rear heavy power cell housing (-X)
  m.chamferX(-52, -43, -12, 12, 49, 64, 2.2, 1.2, "DroneArmor");
  m.box(-53.5, -51.5, -8.5, 8.5, 52, 60, "DroneFrame");

  // Dorsal Swiveling Dual-Rail Combat Turret + Ammo Drum
  // Armored turret azimuth ring
  m.cylinderZ(69.5, 76.0, -2, 0, 13.0, 11.2, 16, "DroneJoint");
  // Turret armored receiver cradle
  m.chamferX(-22, 24, -10.5, 10.5, 75.5, 92.5, 2.6, 1.6, "DroneWeapon");
  // Top targeting optic + amber laser sight pod (reaches ~99 cm tall)
  m.chamferX(-6, 16, -6.5, 6.5, 92.0, 99.0, 1.5, 1.0, "DroneArmor");
  m.box(15.5, 17.5, -4.5, 4.5, 93.8, 97.2, "DroneAmber");

  // Twin parallel fluted rail/autocannon barrels pointing +X forward
  for (const by of [-4.2, 4.2]) {
    // Barrel shroud
    m.box(22, 44, by - 2.3, by + 2.3, 81.5, 86.5, "DroneWeapon");
    // Barrel tube extending forward to X = 60 cm
    m.cylinderX(43, 58, by, 84.0, 1.85, 1.65, 12, "DroneFrame");
    // Slotted muzzle brake
    m.cylinderX(57.5, 62.0, by, 84.0, 2.35, 2.15, 10, "DroneWeapon");
  }
  // Under-barrel gas/stabilizer rail
  m.box(22, 48, -1.8, 1.8, 78.2, 81.5, "DroneJoint");

  // Side-mounted cylindrical Ammo Drum (+Y right side) + feed chute
  m.cylinderX(-12, 8, 15.5, 83.0, 7.6, 7.6, 16, "DroneArmor");
  m.cylinderX(-13, 9, 15.5, 83.0, 4.2, 4.2, 12, "DroneJoint");
  m.box(-7, 5, 9.5, 13.5, 80.5, 86.5, "DroneFrame");

  // Left-side counter-electronics / target tracking pod (-Y left side)
  m.chamferX(-14, 8, -17.5, -10.0, 79.0, 89.0, 1.8, 1.0, "DroneArmor");
  m.cylinderX(7.5, 10.0, -13.8, 84.0, 2.5, 2.2, 12, "DroneAmber");

  // 4 Heavy Reinforced Tactical Mechanical Legs (Z = 0.0 feet)
  const legSpecs = [
    { hipX: 31, hipY: -20, hipZ: 54, kneeX: 40, kneeY: -24, kneeZ: 29, ankleX: 46, ankleY: -25, ankleZ: 6.8, sideSign: -1 },
    { hipX: 31, hipY: 20,  hipZ: 54, kneeX: 40, kneeY: 24,  kneeZ: 29, ankleX: 46, ankleY: 25,  ankleZ: 6.8, sideSign: 1 },
    { hipX: -31, hipY: -20, hipZ: 54, kneeX: -43, kneeY: -24, kneeZ: 29, ankleX: -46, ankleY: -25, ankleZ: 6.8, sideSign: -1 },
    { hipX: -31, hipY: 20,  hipZ: 54, kneeX: -43, kneeY: 24,  kneeZ: 29, ankleX: -46, ankleY: 25,  ankleZ: 6.8, sideSign: 1 }
  ];
  for (const leg of legSpecs) {
    addQuadrupedLeg(m, { ...leg, armorMat: "DroneArmor", frameMat: "DroneFrame", jointMat: "DroneJoint", heavy: true });
  }

  return m.write(path.join(outDir, "SM_Drone_QD2_Warden.obj"));
}

// ---------------------------------------------------------------------------
// 3. QD-3 "Carrier" — Industrial Hazard-Yellow Logistics Quadruped w/ Cargo Pod
// ---------------------------------------------------------------------------
function buildQD3Carrier() {
  const m = new DroneMesh("SM_Drone_QD3_Carrier", "Industrial hazard-yellow logistics quadruped drone with modular cargo container");

  // Heavy industrial load-bearing flat-bed chassis frame
  m.chamferX(-46, 46, -18, 18, 44, 62, 2.8, 1.5, "DroneFrame");

  // Hazard-yellow industrial lower cowling & bumper skirts
  m.chamferX(-44, 48, -19.5, 19.5, 48, 64, 2.6, 1.4, "DroneSafety");
  // Flat dorsal load-bed rack platform
  m.box(-42, 42, -20.5, 20.5, 63.5, 67.5, "DroneJoint");

  // Forward industrial roll-cage bumper + Dual Yellow/Amber Headlamps (+X front)
  m.chamferX(46, 54, -15, 15, 50, 63, 2.0, 1.2, "DroneSafety");
  // Bumper guard rails
  m.box(52, 56.5, -16, 16, 49.0, 51.8, "DroneFrame");
  m.box(52, 56.5, -16, 16, 61.0, 63.6, "DroneFrame");
  for (const sy of [-14.5, 14.5]) {
    m.box(52, 56.5, sy - 1.5, sy + 1.5, 49.0, 63.6, "DroneFrame");
  }
  // Dual forward headlamps (recessed housings + glowing yellow/amber lenses)
  for (const hy of [-8.0, 8.0]) {
    m.box(52.5, 55.8, hy - 3.6, hy + 3.6, 53.5, 59.5, "DroneFrame");
    m.cylinderX(55.4, 57.2, hy, 56.5, 2.6, 2.4, 12, "DroneAmber");
  }

  // Rear tow-hitch & industrial warning beacon strip (-X)
  m.box(-52, -45, -12, 12, 50, 61, "DroneFrame");
  m.box(-53.2, -51.5, -8, 8, 55, 58, "DroneAmber");

  // Large Top-Mounted Pressurized Modular Cargo Container (Z = 68..102 cm)
  m.chamferX(-36, 32, -19.5, 19.5, 68.5, 100.5, 3.6, 2.0, "DroneSafety");
  // Dark composite recessed side panels on container
  for (const s of [-1, 1]) {
    m.box(-26, 22, s > 0 ? 19.0 : -20.4, s > 0 ? 20.4 : -19.0, 74, 94, "DroneCargo");
  }
  // Heavy external reinforcing structural ribs wrapping the pressurized cargo pod
  for (const rx of [-28, -10, 8, 24]) {
    m.chamferX(rx - 2.2, rx + 2.2, -21.0, 21.0, 67.5, 102.0, 2.4, 0.8, "DroneFrame");
  }
  // Top pressurized pressure-relief hatch & lifting handles
  m.chamferX(-16, 12, -11, 11, 100.5, 103.8, 1.8, 0.8, "DroneJoint");
  for (const hx of [-22, 18]) {
    m.box(hx - 2, hx + 2, -13, 13, 101.0, 103.5, "DroneFrame");
  }

  // 4 Angled Steel Tie-Down Struts locking the cargo pod to the chassis deck
  for (const [bx, tx] of [[-40, -34], [38, 30]]) {
    for (const s of [-1, 1]) {
      m.strut(
        [bx, s * 19.5, 63.0],
        [tx, s * 19.5, 84.0],
        1.6, 1.4, 1.4, 1.2,
        "DroneJoint"
      );
    }
  }

  // 4 Heavy Load-Bearing Industrial Mechanical Legs (Z = 0.0 feet)
  const legSpecs = [
    { hipX: 33, hipY: -20, hipZ: 53, kneeX: 41, kneeY: -24, kneeZ: 28, ankleX: 47, ankleY: -25, ankleZ: 6.8, sideSign: -1 },
    { hipX: 33, hipY: 20,  hipZ: 53, kneeX: 41, kneeY: 24,  kneeZ: 28, ankleX: 47, ankleY: 25,  ankleZ: 6.8, sideSign: 1 },
    { hipX: -33, hipY: -20, hipZ: 53, kneeX: -43, kneeY: -24, kneeZ: 28, ankleX: -47, ankleY: -25, ankleZ: 6.8, sideSign: -1 },
    { hipX: -33, hipY: 20,  hipZ: 53, kneeX: -43, kneeY: 24,  kneeZ: 28, ankleX: -47, ankleY: 25,  ankleZ: 6.8, sideSign: 1 }
  ];
  for (const leg of legSpecs) {
    addQuadrupedLeg(m, { ...leg, armorMat: "DroneSafety", frameMat: "DroneFrame", jointMat: "DroneJoint", heavy: true });
  }

  return m.write(path.join(outDir, "SM_Drone_QD3_Carrier.obj"));
}

// ---------------------------------------------------------------------------
// Shared Material Library (QuadrupedDrones.mtl)
// ---------------------------------------------------------------------------
function writeMaterialLibrary() {
  const mtl = [
    "# Helios Arc Quadruped Drone Material Library",
    "",
    "newmtl DroneClean",
    "Kd 0.80 0.83 0.85",
    "Ks 0.25 0.26 0.28",
    "Ns 48",
    "d 1.0",
    "",
    "newmtl DroneArmor",
    "Kd 0.16 0.19 0.21",
    "Ks 0.35 0.38 0.40",
    "Ns 64",
    "d 1.0",
    "",
    "newmtl DroneSafety",
    "Kd 0.88 0.68 0.14",
    "Ks 0.24 0.24 0.22",
    "Ns 40",
    "d 1.0",
    "",
    "newmtl DroneFrame",
    "Kd 0.12 0.14 0.16",
    "Ks 0.40 0.42 0.44",
    "Ns 72",
    "d 1.0",
    "",
    "newmtl DroneJoint",
    "Kd 0.24 0.27 0.30",
    "Ks 0.50 0.52 0.54",
    "Ns 96",
    "d 1.0",
    "",
    "newmtl DroneWeapon",
    "Kd 0.14 0.15 0.17",
    "Ks 0.55 0.56 0.58",
    "Ns 110",
    "d 1.0",
    "",
    "newmtl DroneCargo",
    "Kd 0.22 0.24 0.26",
    "Ks 0.18 0.19 0.20",
    "Ns 32",
    "d 1.0",
    "",
    "newmtl DroneOptic",
    "Kd 0.10 0.72 0.88",
    "Ke 0.10 0.65 0.85",
    "Ks 0.80 0.85 0.90",
    "Ns 160",
    "d 1.0",
    "",
    "newmtl DroneAmber",
    "Kd 0.96 0.62 0.12",
    "Ke 0.92 0.54 0.08",
    "Ks 0.75 0.65 0.40",
    "Ns 140",
    "d 1.0"
  ].join("\n") + "\n";

  fs.writeFileSync(path.join(outDir, "QuadrupedDrones.mtl"), mtl, "utf8");
}

function validateDrone(stat) {
  assert.equal(stat.degenerateTris, 0, `${stat.name} must have 0 degenerate triangles`);
  assert.ok(stat.triangles >= 400, `${stat.name} expected >= 400 tris, got ${stat.triangles}`);
  assert.ok(Math.abs(stat.boundsMin[2]) < 1e-4, `${stat.name} feet must rest on Z=0, got minZ=${stat.boundsMin[2]}`);
  const [lenX, widY, hgtZ] = stat.dimensionsCm;
  assert.ok(lenX >= 95 && lenX <= 125, `${stat.name} length X out of range (~110cm): ${lenX}`);
  assert.ok(widY >= 48 && widY <= 68, `${stat.name} width Y out of range (~55cm): ${widY}`);
  assert.ok(hgtZ >= 85 && hgtZ <= 108, `${stat.name} height Z out of range (85-105cm): ${hgtZ}`);
}

writeMaterialLibrary();
const stats = [buildQD1Watcher(), buildQD2Warden(), buildQD3Carrier()];
for (const s of stats) {
  validateDrone(s);
}
console.log(JSON.stringify({ status: "ok", outputDir: path.relative(process.cwd(), outDir), drones: stats }, null, 2));

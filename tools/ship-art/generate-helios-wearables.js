"use strict";

// Reproducible generator for the 7 Helios Arc hard-sci-fi 3D character wearable OBJ+MTL meshes
// matching docs/art/helios_arc_player_equipment_asset_sheet.png and content/ship-art/characters/rig-manifest.json.
//
// Socket-aligned UE 5.8 coordinate contract (SK_Mannequin head & spine_03 bones, relative_rotation = [0, 0, 0]):
//   +X = UP      (cranial / superior — toward crown / sky)
//   +Y = FORWARD (anterior — face / visor / brow / chest front / boom mic tip)
//   +Z = RIGHT   (dexter — character's right side; -Z = character's left side)
//
// Internals author geometry in anatomical space (F = forward, R = right, U = up) and apply the
// proper rigid rotation (F, R, U) -> (X, Y, Z) = (U, F, R) (det = +1, preserves CCW outward normals).
// Units: centimetres, planar metre-scale UVs (1 UV = 100 cm), strictly triangulated, watertight closed solids,
// outward unit normals, zero degenerate faces.

const fs = require("node:fs");
const path = require("node:path");
const assert = require("node:assert/strict");

const OUT_DIR = path.resolve(__dirname, "../../content/ship-art/wearables");
fs.mkdirSync(OUT_DIR, { recursive: true });

// 3D vector helpers
const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const scale = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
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

// Map anatomical (F, R, U) -> SK_Mannequin socket (X=U, Y=F, Z=R) [det = +1 rigid rotation]
const toSocket = ([f, r, u]) => [u, f, r];

const SOCKET_CONTRACTS = {
  head_helmet: {
    bone_name: "head",
    relative_location: [10.5, 0.0, 0.0],
    relative_rotation: [0.0, 0.0, 0.0],
    relative_scale: [1.0, 1.0, 1.0],
  },
  spine_03_armor: {
    bone_name: "spine_03",
    relative_location: [2.0, 0.0, 0.0],
    relative_rotation: [0.0, 0.0, 0.0],
    relative_scale: [1.0, 1.0, 1.0],
  },
  head_headset: {
    bone_name: "head",
    relative_location: [6.2, 0.0, -1.2],
    relative_rotation: [0.0, 0.0, 0.0],
    relative_scale: [1.0, 1.0, 1.0],
  },
};

class WearableMesh {
  constructor(meta) {
    this.meta = meta;
    this.name = meta.name;
    this.lines = [
      `# Helios Arc original 3D wearable mesh: ${meta.name}; units cm; socket=${meta.socket_name} (+X up, +Y fwd, +Z right); ${meta.description}`,
      "mtllib HeliosWearables.mtl",
      `o ${meta.name}`,
    ];
    this.v = 0;
    this.vt = 0;
    this.vn = 0;
    this.triangles = 0;
    this.degenerateTris = 0;
    this.usedMaterials = new Set();
    this.min = [Infinity, Infinity, Infinity];
    this.max = [-Infinity, -Infinity, -Infinity];
    this.signedVolume6 = 0;
    this.edgeCounts = new Map();
  }

  _track(p) {
    for (let i = 0; i < 3; i++) {
      if (!Number.isFinite(p[i])) throw new Error(`Non-finite vertex on ${this.name}`);
      if (p[i] < this.min[i]) this.min[i] = p[i];
      if (p[i] > this.max[i]) this.max[i] = p[i];
    }
  }

  _vKey(p) {
    return `${Math.round(p[0] * 10000)},${Math.round(p[1] * 10000)},${Math.round(p[2] * 10000)}`;
  }

  _recordTriTopology(a, b, c) {
    // Signed volume * 6 = a . (b x c)
    this.signedVolume6 += dot(a, cross(b, c));
    const ka = this._vKey(a);
    const kb = this._vKey(b);
    const kc = this._vKey(c);
    const directed = [
      [ka, kb],
      [kb, kc],
      [kc, ka],
    ];
    for (const [u, v] of directed) {
      const rev = `${v}->${u}`;
      const fwd = `${u}->${v}`;
      const revCount = this.edgeCounts.get(rev) || 0;
      if (revCount > 0) {
        if (revCount === 1) this.edgeCounts.delete(rev);
        else this.edgeCounts.set(rev, revCount - 1);
      } else {
        this.edgeCounts.set(fwd, (this.edgeCounts.get(fwd) || 0) + 1);
      }
    }
  }

  // Emit a planar convex polygon in anatomical (F, R, U) space with outward CCW winding
  face(anatPoints, material) {
    const points = anatPoints.map(toSocket);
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
      if (len3(triCr) < 1e-7) {
        this.degenerateTris++;
        throw new Error(`Degenerate triangulated fan in ${this.name}`);
      }
      if (dot(unit(triCr), n) < 0.999) {
        throw new Error(`Non-convex or non-planar polygon in ${this.name} (normal mismatch on fan tri ${i})`);
      }
      this._recordTriTopology(points[0], points[i], points[i + 1]);
      const tri = [0, i, i + 1].map((k) => `${this.v + k + 1}/${this.vt + k + 1}/${this.vn + 1}`);
      this.lines.push(`f ${tri.join(" ")}`);
      this.triangles++;
    }
    this.v += points.length;
    this.vt += points.length;
    this.vn += 1;
  }

  tri(a, b, c, material) {
    this.face([a, b, c], material);
  }

  quadTris(a, b, c, d, material) {
    this.tri(a, b, c, material);
    this.tri(a, c, d, material);
  }

  // Axis-aligned box in anatomical (F, R, U) space
  box(f0, f1, r0, r1, u0, u1, material) {
    assert(
      f1 > f0 && r1 > r0 && u1 > u0,
      `Invalid box on ${this.name}: F[${f0},${f1}] R[${r0},${r1}] U[${u0},${u1}]`
    );
    const p = [
      [f0, r0, u0], [f1, r0, u0], [f1, r1, u0], [f0, r1, u0],
      [f0, r0, u1], [f1, r0, u1], [f1, r1, u1], [f0, r1, u1],
    ];
    this.face([p[0], p[3], p[2], p[1]], material); // -U
    this.face([p[4], p[5], p[6], p[7]], material); // +U
    this.face([p[0], p[1], p[5], p[4]], material); // -R
    this.face([p[2], p[3], p[7], p[6]], material); // +R
    this.face([p[0], p[4], p[7], p[3]], material); // -F
    this.face([p[1], p[2], p[6], p[5]], material); // +F
  }

  // Beveled chamfered octagonal block extruded along F
  chamferF(f0, f1, r0, r1, u0, u1, corner, bevel, material) {
    assert(f1 - f0 > 2 * bevel + 0.01 && r1 > r0 && u1 > u0, `chamferF invalid on ${this.name}`);
    const ring = (f, inset) => {
      const a = r0 + inset, b = r1 - inset, c = u0 + inset, d = u1 - inset;
      const k = Math.max(0.05, Math.min(corner - inset, (b - a) * 0.42, (d - c) * 0.42));
      return [
        [f, a + k, c], [f, b - k, c], [f, b, c + k], [f, b, d - k],
        [f, b - k, d], [f, a + k, d], [f, a, d - k], [f, a, c + k],
      ];
    };
    const rings = [ring(f0, bevel), ring(f0 + bevel, 0), ring(f1 - bevel, 0), ring(f1, bevel)];
    this.face([...rings[0]].reverse(), material);
    for (let r = 0; r < 3; r++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[r][i], rings[r][j], rings[r + 1][j], rings[r + 1][i]], material);
      }
    }
    this.face(rings[3], material);
  }

  // Beveled chamfered octagonal block extruded along R
  chamferR(f0, f1, r0, r1, u0, u1, corner, bevel, material) {
    assert(r1 - r0 > 2 * bevel + 0.01 && f1 > f0 && u1 > u0, `chamferR invalid on ${this.name}`);
    const ring = (r, inset) => {
      const a = f0 + inset, b = f1 - inset, c = u0 + inset, d = u1 - inset;
      const k = Math.max(0.05, Math.min(corner - inset, (b - a) * 0.42, (d - c) * 0.42));
      return [
        [a + k, r, c], [b - k, r, c], [b, r, c + k], [b, r, d - k],
        [b - k, r, d], [a + k, r, d], [a, r, d - k], [a, r, c + k],
      ];
    };
    const rings = [ring(r0, bevel), ring(r0 + bevel, 0), ring(r1 - bevel, 0), ring(r1, bevel)];
    this.face(rings[0], material);
    for (let s = 0; s < 3; s++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[s][i], rings[s + 1][i], rings[s + 1][j], rings[s][j]], material);
      }
    }
    this.face([...rings[3]].reverse(), material);
  }

  // Beveled chamfered octagonal block extruded along U
  chamferU(f0, f1, r0, r1, u0, u1, corner, bevel, material) {
    assert(u1 - u0 > 2 * bevel + 0.01 && f1 > f0 && r1 > r0, `chamferU invalid on ${this.name}`);
    const ring = (u, inset) => {
      const a = f0 + inset, b = f1 - inset, c = r0 + inset, d = r1 - inset;
      const k = Math.max(0.05, Math.min(corner - inset, (b - a) * 0.42, (d - c) * 0.42));
      return [
        [a + k, c, u], [b - k, c, u], [b, c + k, u], [b, d - k, u],
        [b - k, d, u], [a + k, d, u], [a, d - k, u], [a, c + k, u],
      ];
    };
    const rings = [ring(u0, bevel), ring(u0 + bevel, 0), ring(u1 - bevel, 0), ring(u1, bevel)];
    this.face([...rings[0]].reverse(), material);
    for (let s = 0; s < 3; s++) {
      for (let i = 0; i < 8; i++) {
        const j = (i + 1) % 8;
        this.face([rings[s][i], rings[s][j], rings[s + 1][j], rings[s + 1][i]], material);
      }
    }
    this.face(rings[3], material);
  }

  // Extrude convex 2D polygon in (R, U) along F in [f0, f1] (great for SAPI plates & chest fronts)
  prismRU(polyRU, f0, f1, material) {
    assert(f1 > f0, `prismRU invalid span on ${this.name}`);
    let area = 0;
    for (let i = 0; i < polyRU.length; i++) {
      const [r0, u0] = polyRU[i];
      const [r1, u1] = polyRU[(i + 1) % polyRU.length];
      area += r0 * u1 - r1 * u0;
    }
    const pts = area >= 0 ? polyRU : [...polyRU].reverse();
    const back = pts.map(([r, u]) => [f0, r, u]);
    const front = pts.map(([r, u]) => [f1, r, u]);
    this.face([...back].reverse(), material); // -F
    this.face(front, material); // +F
    for (let i = 0; i < pts.length; i++) {
      const j = (i + 1) % pts.length;
      this.face([back[i], back[j], front[j], front[i]], material);
    }
  }

  // Extrude convex 2D polygon in (F, U) along R in [r0, r1] (side rails, cheek armor, brackets)
  prismFU(polyFU, r0, r1, material) {
    assert(r1 > r0, `prismFU invalid span on ${this.name}`);
    let area = 0;
    for (let i = 0; i < polyFU.length; i++) {
      const [f0, u0] = polyFU[i];
      const [f1, u1] = polyFU[(i + 1) % polyFU.length];
      area += f0 * u1 - f1 * u0;
    }
    const pts = area >= 0 ? polyFU : [...polyFU].reverse();
    const left = pts.map(([f, u]) => [f, r0, u]);
    const right = pts.map(([f, u]) => [f, r1, u]);
    this.face(left, material); // -R
    this.face([...right].reverse(), material); // +R
    for (let i = 0; i < pts.length; i++) {
      const j = (i + 1) % pts.length;
      this.face([left[i], right[i], right[j], left[j]], material);
    }
  }

  // Extrude convex 2D polygon in (F, R) along U in [u0, u1]
  prismFR(polyFR, u0, u1, material) {
    assert(u1 > u0, `prismFR invalid span on ${this.name}`);
    let area = 0;
    for (let i = 0; i < polyFR.length; i++) {
      const [f0, r0] = polyFR[i];
      const [f1, r1] = polyFR[(i + 1) % polyFR.length];
      area += f0 * r1 - f1 * r0;
    }
    const pts = area >= 0 ? polyFR : [...polyFR].reverse();
    const bot = pts.map(([f, r]) => [f, r, u0]);
    const top = pts.map(([f, r]) => [f, r, u1]);
    this.face([...bot].reverse(), material); // -U
    this.face(top, material); // +U
    for (let i = 0; i < pts.length; i++) {
      const j = (i + 1) % pts.length;
      this.face([bot[i], bot[j], top[j], top[i]], material);
    }
  }

  cylinderF(f0, f1, cr, cu, rad0, rad1, segments, material) {
    const ring0 = [];
    const ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([f0, cr + rad0 * ca, cu + rad0 * sa]);
      ring1.push([f1, cr + rad1 * ca, cu + rad1 * sa]);
    }
    this.face([...ring0].reverse(), material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring0[j], ring1[j], ring1[i]], material);
    }
    this.face(ring1, material);
  }

  cylinderR(r0, r1, cf, cu, rad0, rad1, segments, material) {
    const ring0 = [];
    const ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cf + rad0 * ca, r0, cu + rad0 * sa]);
      ring1.push([cf + rad1 * ca, r1, cu + rad1 * sa]);
    }
    this.face(ring0, material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring1[i], ring1[j], ring0[j]], material);
    }
    this.face([...ring1].reverse(), material);
  }

  cylinderU(u0, u1, cf, cr, rad0, rad1, segments, material) {
    const ring0 = [];
    const ring1 = [];
    for (let i = 0; i < segments; i++) {
      const a = (2 * Math.PI * i) / segments;
      const ca = Math.cos(a), sa = Math.sin(a);
      ring0.push([cf + rad0 * ca, cr + rad0 * sa, u0]);
      ring1.push([cf + rad1 * ca, cr + rad1 * sa, u1]);
    }
    this.face([...ring0].reverse(), material);
    for (let i = 0; i < segments; i++) {
      const j = (i + 1) % segments;
      this.face([ring0[i], ring0[j], ring1[j], ring1[i]], material);
    }
    this.face(ring1, material);
  }

  // Watertight swept closed tube from an array of cross-section rings.
  // Each ring[k] must be ordered CCW around the forward sweep tangent T = ring[k+1] - ring[k].
  tubeSweep(rings, material, closedLoop = false) {
    assert(rings.length >= 2, `tubeSweep requires >= 2 rings on ${this.name}`);
    const n = rings[0].length;
    const count = closedLoop ? rings.length : rings.length - 1;
    for (let k = 0; k < count; k++) {
      const r0 = rings[k];
      const r1 = rings[(k + 1) % rings.length];
      for (let i = 0; i < n; i++) {
        const j = (i + 1) % n;
        this.quadTris(r0[i], r0[j], r1[j], r1[i], material);
      }
    }
    if (!closedLoop) {
      // Cap ring[0] facing -T using triangle fan around centroid (handles any non-planarity)
      const c0 = scale(rings[0].reduce((acc, p) => add(acc, p), [0, 0, 0]), 1 / n);
      for (let i = 0; i < n; i++) {
        const j = (i + 1) % n;
        this.tri(c0, rings[0][j], rings[0][i], material);
      }
      // Cap ring[last] facing +T
      const last = rings[rings.length - 1];
      const c1 = scale(last.reduce((acc, p) => add(acc, p), [0, 0, 0]), 1 / n);
      for (let i = 0; i < n; i++) {
        const j = (i + 1) % n;
        this.tri(c1, last[i], last[j], material);
      }
    }
  }

  // Sweep a rectangular or round cross-section smoothly along a 3D centerline in anatomical space.
  // refDir hints the local "normal" (thickness) axis at each point so straps lie flush against body surfaces.
  sweptProfile(samples, material, options = {}) {
    const round = Boolean(options.round);
    const segs = round ? (options.segs || 8) : 4;
    const closedLoop = Boolean(options.closedLoop);
    const rings = [];
    for (let k = 0; k < samples.length; k++) {
      const cur = samples[k];
      const prev = samples[closedLoop ? (k - 1 + samples.length) % samples.length : Math.max(0, k - 1)];
      const next = samples[closedLoop ? (k + 1) % samples.length : Math.min(samples.length - 1, k + 1)];
      const T = unit(sub(next.p, prev.p));
      let hint = cur.n || [0, 0, 1];
      // Orthonormalize N against T
      let N = sub(hint, scale(T, dot(hint, T)));
      if (len3(N) < 1e-4) {
        const alt = Math.abs(T[0]) < 0.8 ? [1, 0, 0] : [0, 1, 0];
        N = sub(alt, scale(T, dot(alt, T)));
      }
      N = unit(N);
      // B = T x N so (N, B, T) is right-handed -> ring going N -> B -> -N -> -B is CCW around +T!
      const B = unit(cross(T, N));
      const ht = cur.ht; // half-thickness along N
      const hw = cur.hw; // half-width along B
      const ring = [];
      if (round) {
        for (let i = 0; i < segs; i++) {
          const a = (2 * Math.PI * i) / segs;
          const pt = add(cur.p, add(scale(N, ht * Math.cos(a)), scale(B, hw * Math.sin(a))));
          ring.push(pt);
        }
      } else {
        // Rectangular cross-section CCW around +T: (+N,-B) -> (+N,+B) -> (-N,+B) -> (-N,-B)
        const corners = [
          [ht, -hw],
          [ht, hw],
          [-ht, hw],
          [-ht, -hw],
        ];
        for (const [cn, cb] of corners) {
          ring.push(add(cur.p, add(scale(N, cn), scale(B, cb))));
        }
      }
      rings.push(ring);
    }
    this.tubeSweep(rings, material, closedLoop);
  }

  // Watertight thick-walled sculpted helmet dome in anatomical (F, R, U) space.
  // Outer shell + inner liner + joined bottom rim = 100% closed solid, zero open edges.
  helmetShell(cfg, outerMat, innerMat) {
    const segs = cfg.segs || 24;
    const elevSteps = cfg.elevSteps || 8;
    const {
      rf,
      rr,
      uCenter,
      uTop,
      thickness,
      rimFn, // (theta) => rim U height
      browFlare = 0.0,
      napeFlare = 0.0,
      crownFlat = 0.16,
    } = cfg;

    const outerRings = [];
    const innerRings = [];

    for (let j = 0; j <= elevSteps; j++) {
      const frac = j / elevSteps; // 0 at bottom rim -> 1 near crown
      // Elevation angle phi from rim (0) up to near-pole (~80 deg)
      const phi = frac * (Math.PI * 0.5 - crownFlat);
      const cp = Math.cos(phi);
      const sp = Math.sin(phi);
      const oRing = [];
      const iRing = [];
      for (let i = 0; i < segs; i++) {
        const theta = (2 * Math.PI * i) / segs;
        const ct = Math.cos(theta); // +1 front, -1 back
        const st = Math.sin(theta); // +1 right, -1 left
        const uRim = rimFn(theta);
        const hSpan = uTop - uRim;
        // Super-ellipsoidal vertical curve for crisp ballistic helmet crown
        const radialScale = Math.pow(Math.max(0.05, cp), 0.88);
        const flare =
          (1 - frac) *
          (browFlare * Math.max(0, ct) + napeFlare * Math.max(0, -ct));
        const oF = (rf + flare) * radialScale * ct;
        const oR = rr * radialScale * st;
        const oU = uRim + hSpan * Math.pow(sp, 0.92);
        oRing.push([oF, oR, oU]);

        // Inner liner inset cleanly from outer dome
        const inScale = Math.max(0.18, radialScale);
        const inRf = Math.max(1.0, rf + flare - thickness);
        const inRr = Math.max(1.0, rr - thickness);
        const iF = inRf * inScale * ct;
        const iR = inRr * inScale * st;
        const iU = uRim + (hSpan - thickness * 0.95) * Math.pow(sp, 0.92);
        iRing.push([iF, iR, iU]);
      }
      outerRings.push(oRing);
      innerRings.push(iRing);
    }

    // Outer shell quads
    for (let j = 0; j < elevSteps; j++) {
      for (let i = 0; i < segs; i++) {
        const i2 = (i + 1) % segs;
        this.quadTris(
          outerRings[j][i],
          outerRings[j][i2],
          outerRings[j + 1][i2],
          outerRings[j + 1][i],
          outerMat
        );
      }
    }
    // Outer crown cap fan
    const outerApex = [0, 0, uTop];
    const oTop = outerRings[elevSteps];
    for (let i = 0; i < segs; i++) {
      const i2 = (i + 1) % segs;
      this.tri(outerApex, oTop[i], oTop[i2], outerMat);
    }

    // Inner liner quads (inward facing)
    for (let j = 0; j < elevSteps; j++) {
      for (let i = 0; i < segs; i++) {
        const i2 = (i + 1) % segs;
        this.quadTris(
          innerRings[j][i],
          innerRings[j + 1][i],
          innerRings[j + 1][i2],
          innerRings[j][i2],
          innerMat
        );
      }
    }
    // Inner crown cap fan (downward facing)
    const innerApex = [0, 0, uTop - thickness * 0.95];
    const iTop = innerRings[elevSteps];
    for (let i = 0; i < segs; i++) {
      const i2 = (i + 1) % segs;
      this.tri(innerApex, iTop[i2], iTop[i], innerMat);
    }

    // Bottom rim connecting outerRings[0] to innerRings[0] (downward facing)
    for (let i = 0; i < segs; i++) {
      const i2 = (i + 1) % segs;
      this.quadTris(
        outerRings[0][i],
        innerRings[0][i],
        innerRings[0][i2],
        outerRings[0][i2],
        innerMat
      );
    }
  }

  // Curved thick armor panel spanning azimuth [a0..a1] around an elliptical cylinder, height [u0..u1]
  // Always closed and watertight!
  curvedPlate(cfg, material) {
    const {
      a0,
      a1,
      segs = 8,
      rfOut,
      rrOut,
      thick,
      u0,
      u1,
      centerF = 0,
      centerR = 0,
      taperTop = 1.0,
      taperBot = 1.0,
    } = cfg;
    const rings = [];
    for (let s = 0; s <= segs; s++) {
      const frac = s / segs;
      const a = a0 + (a1 - a0) * frac;
      const ca = Math.cos(a), sa = Math.sin(a);
      const rfIn = Math.max(0.5, rfOut - thick);
      const rrIn = Math.max(0.5, rrOut - thick);
      const oBot = [centerF + rfOut * taperBot * ca, centerR + rrOut * taperBot * sa, u0];
      const oTop = [centerF + rfOut * taperTop * ca, centerR + rrOut * taperTop * sa, u1];
      const iTop = [centerF + rfIn * taperTop * ca, centerR + rrIn * taperTop * sa, u1];
      const iBot = [centerF + rfIn * taperBot * ca, centerR + rrIn * taperBot * sa, u0];
      // Sweep direction +a: at a=0 (+F), T = +R.
      // Check CCW around +R: oBot(+F,-U) -> oTop(+F,+U) -> iTop(-F,+U) -> iBot(-F,-U)
      // (oTop - oBot) = +U; (T) = +R; (+U) x (+R) = -F (inward!) -> reverse ring!
      // Reversed: oBot(+F,-U) -> iBot(-F,-U) -> iTop(-F,+U) -> oTop(+F,+U):
      // Wait: check (iBot - oBot) = -F, T = +R -> (-F) x (+R) = -U (OUTWARD bottom!)
      // Check (oTop - iTop) = +F, T = +R -> (+F) x (+R) = +U (OUTWARD top!)
      // Check (oBot - oTop) = -U, T = +R -> (-U) x (+R) = +F (OUTWARD outer!)
      rings.push(a1 >= a0 ? [oBot, iBot, iTop, oTop] : [oBot, oTop, iTop, iBot]);
    }
    this.tubeSweep(rings, material, false);
  }

  // Reusable tactical chinstrap for helmets (watertight Y-straps + chin cup)
  helmetChinstrap(uAttach, rAttach, uChin, fChin, material, buckleMat) {
    for (const sr of [-1, 1]) {
      // Front strap leg
      this.sweptProfile(
        [
          { p: [2.5, sr * rAttach, uAttach], n: [0, sr, 0], hw: 0.9, ht: 0.28 },
          { p: [4.8, sr * (rAttach - 1.2), (uAttach + uChin) * 0.5], n: [0.3, sr * 0.9, -0.2], hw: 0.85, ht: 0.28 },
          { p: [fChin, sr * 3.0, uChin], n: [0.4, sr * 0.5, -0.75], hw: 0.85, ht: 0.28 },
        ],
        material
      );
      // Rear nape leg
      this.sweptProfile(
        [
          { p: [-4.5, sr * rAttach, uAttach - 0.5], n: [-0.2, sr, 0], hw: 0.85, ht: 0.28 },
          { p: [1.5, sr * (rAttach - 1.5), (uAttach + uChin) * 0.55], n: [0.2, sr * 0.9, -0.2], hw: 0.8, ht: 0.28 },
          { p: [fChin - 0.5, sr * 3.4, uChin + 0.5], n: [0.4, sr * 0.5, -0.75], hw: 0.8, ht: 0.28 },
        ],
        material
      );
    }
    // Chin cup joining left & right straps + quick-release buckle
    this.sweptProfile(
      [
        { p: [fChin, -3.4, uChin + 0.4], n: [0.5, -0.4, -0.75], hw: 1.1, ht: 0.35 },
        { p: [fChin + 0.9, 0.0, uChin - 0.2], n: [0.6, 0.0, -0.8], hw: 1.25, ht: 0.38 },
        { p: [fChin, 3.4, uChin + 0.4], n: [0.5, 0.4, -0.75], hw: 1.1, ht: 0.35 },
      ],
      material
    );
    this.box(fChin - 0.6, fChin + 1.1, -4.6, -2.5, uChin - 0.5, uChin + 1.3, buckleMat);
  }

  // Reusable tactical rifle magazine pouch (watertight pouch + exposed mag top + accent pull tab)
  magPouch(fBack, rCenter, uBot, width, height, depth, fabricMat, metalMat, accentMat) {
    const hw = width * 0.5;
    // Main Cordura pouch body
    this.chamferF(
      fBack,
      fBack + depth,
      rCenter - hw,
      rCenter + hw,
      uBot,
      uBot + height,
      0.55,
      0.22,
      fabricMat
    );
    // Horizontal MOLLE retention band across pouch face
    this.box(
      fBack + depth - 0.15,
      fBack + depth + 0.35,
      rCenter - hw + 0.2,
      rCenter + hw - 0.2,
      uBot + height * 0.32,
      uBot + height * 0.52,
      metalMat
    );
    // Protruding rifle magazine top
    this.chamferF(
      fBack + 0.45,
      fBack + depth - 0.45,
      rCenter - hw + 0.6,
      rCenter + hw - 0.6,
      uBot + height - 0.3,
      uBot + height + 3.4,
      0.35,
      0.15,
      metalMat
    );
    // Elastic bungee pull tab accent on top
    this.box(
      fBack + depth * 0.35,
      fBack + depth + 0.4,
      rCenter - 0.75,
      rCenter + 0.75,
      uBot + height + 2.8,
      uBot + height + 3.9,
      accentMat
    );
  }

  save() {
    const filePath = path.join(OUT_DIR, `${this.name}.obj`);
    fs.writeFileSync(filePath, this.lines.join("\n") + "\n", "utf8");
    return filePath;
  }

  report() {
    const dims = [0, 1, 2].map((i) => Number((this.max[i] - this.min[i]).toFixed(2)));
    const openEdges = [...this.edgeCounts.values()].reduce((a, b) => a + b, 0);
    return {
      name: this.name,
      asset_id: this.meta.asset_id,
      category: this.meta.category,
      socket_name: this.meta.socket_name,
      bone_name: SOCKET_CONTRACTS[this.meta.socket_name].bone_name,
      socket_relative_location: SOCKET_CONTRACTS[this.meta.socket_name].relative_location,
      socket_relative_rotation: SOCKET_CONTRACTS[this.meta.socket_name].relative_rotation,
      source_file: `content/ship-art/wearables/${this.name}.obj`,
      ue_package: `/Game/ShipArt/Wearables/${this.name}`,
      collision: "none",
      primary_material: this.meta.primary_material,
      vertices: this.v,
      triangles: this.triangles,
      degenerate_triangles: this.degenerateTris,
      open_boundary_edges: openEdges,
      watertight: openEdges === 0 && this.degenerateTris === 0 && this.signedVolume6 > 0,
      signed_volume_cm3: Number((this.signedVolume6 / 6).toFixed(2)),
      dims_cm: dims,
      max_dim_cm: Number(Math.max(...dims).toFixed(2)),
      bounds_min_cm: this.min.map((x) => Number(x.toFixed(2))),
      bounds_max_cm: this.max.map((x) => Number(x.toFixed(2))),
      materials: [...this.usedMaterials],
    };
  }
}

// ============================================================================
// 1. SM_Helmet_Base — Base Bump Helmet (Rails & Vents, ~24–26 cm)
// ============================================================================
function buildHelmetBase() {
  const m = new WearableMesh({
    name: "SM_Helmet_Base",
    asset_id: "helios.helmet.base",
    category: "headgear",
    socket_name: "head_helmet",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Base bump helmet with top ventilation slots, slim side rails & NVG pad",
  });

  // Low-profile high-cut bump dome (U: -5.8..+11.0, F: -12.4..+12.2, R: -10.8..+10.8)
  m.helmetShell(
    {
      segs: 24,
      elevSteps: 7,
      rf: 12.1,
      rr: 10.6,
      uTop: 11.0,
      thickness: 1.25,
      browFlare: 0.4,
      napeFlare: 0.6,
      rimFn: (theta) => {
        const ct = Math.cos(theta);
        const st = Math.abs(Math.sin(theta));
        // High-cut ear arch (+1.8 cm higher at ears), dropped occipital nape (-2.5 cm)
        return -3.2 + 2.1 * Math.pow(st, 1.8) - 2.6 * Math.pow(Math.max(0, -ct), 1.4) + 0.6 * Math.max(0, ct);
      },
    },
    "WearableShell",
    "WearableFabric"
  );

  // Subtle rubber brow edge trim & rear nape retention dial bracket
  m.curvedPlate(
    { a0: -0.75, a1: 0.75, segs: 8, rfOut: 12.55, rrOut: 10.9, thick: 0.55, u0: -3.0, u1: -1.7 },
    "WearableHardware"
  );
  m.chamferF(-13.1, -11.4, -3.6, 3.6, -6.2, -3.0, 0.5, 0.2, "WearableHardware");
  m.cylinderF(-13.45, -12.6, 0.0, -4.6, 1.35, 1.25, 10, "WearableHardware"); // Occ-Dial knob

  // Top ventilation channels & 6 angled vent louvers across crown
  for (const sr of [-1, 1]) {
    const r0 = Math.min(sr * 2.0, sr * 4.4);
    const r1 = Math.max(sr * 2.0, sr * 4.4);
    for (const vf of [-4.2, 0.2, 4.4]) {
      const vu = 10.2 - Math.abs(vf) * 0.24;
      m.chamferU(vf - 1.35, vf + 1.35, r0, r1, vu - 0.5, vu + 0.45, 0.35, 0.12, "WearableHardware");
    }
  }
  // Center crown velcro strip
  m.chamferU(-5.5, 4.5, -1.6, 1.6, 10.5, 11.2, 0.35, 0.12, "WearableFabric");

  // Low-profile molded front NVG shroud pad + 3 mounting bolts
  m.chamferF(11.3, 12.95, -2.5, 2.5, -1.2, 4.2, 0.65, 0.22, "WearableHardware");
  m.box(12.6, 13.1, -1.3, 1.3, 0.2, 2.8, "WearableShell");
  m.box(12.75, 13.15, -0.65, 0.65, 1.0, 2.0, "WearableAccent");

  // Slim left & right bump accessory rails with screw bosses
  for (const sr of [-1, 1]) {
    const rIn = sr > 0 ? 9.7 : -11.75;
    const rOut = sr > 0 ? 11.75 : -9.7;
    m.prismFU(
      [
        [-5.8, -1.2],
        [5.8, -0.4],
        [6.8, 1.4],
        [4.8, 2.6],
        [-4.8, 2.1],
        [-6.6, 0.4],
      ],
      rIn,
      rOut,
      "WearableHardware"
    );
    // Rail track slot bar + 2 mounting screws
    const rTrack0 = sr > 0 ? 11.45 : -12.1;
    const rTrack1 = sr > 0 ? 12.1 : -11.45;
    m.box(-4.2, 4.5, rTrack0, rTrack1, 0.25, 1.35, "WearableHardware");
    for (const bf of [-3.6, 3.6]) {
      m.cylinderR(rTrack0 - 0.1, rTrack1 + 0.1, bf, 0.8, 0.42, 0.42, 8, "WearableAccent");
    }
  }

  // Chinstrap webbing & quick-release buckle reaching U = -12.8 cm
  m.helmetChinstrap(-2.4, 9.8, -12.5, 7.6, "WearableFabric", "WearableHardware");

  m.save();
  return m;
}

// ============================================================================
// 2. SM_Helmet_Tactical — Ballistic High-Cut FAST Helmet (NVG Shroud & ARC Rails, ~25–28 cm)
// ============================================================================
function buildHelmetTactical() {
  const m = new WearableMesh({
    name: "SM_Helmet_Tactical",
    asset_id: "helios.helmet.tactical",
    category: "headgear",
    socket_name: "head_helmet",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Tactical ballistic high-cut helmet with 3-hole NVG shroud, ARC rails & counterweight",
  });

  // Thicker ballistic FAST high-cut shell (clears headset ear cups cleanly)
  m.helmetShell(
    {
      segs: 24,
      elevSteps: 8,
      rf: 12.6,
      rr: 11.2,
      uTop: 11.6,
      thickness: 1.55,
      browFlare: 0.45,
      napeFlare: 0.85,
      rimFn: (theta) => {
        const ct = Math.cos(theta);
        const st = Math.abs(Math.sin(theta));
        // Aggressive high-cut ear clearance for comms headset + deep ballistic occipital guard
        return -3.6 + 3.0 * Math.pow(st, 1.7) - 3.4 * Math.pow(Math.max(0, -ct), 1.35) + 0.5 * Math.max(0, ct);
      },
    },
    "WearableShell",
    "WearableFabric"
  );

  // Heavy 3-hole armored front NVG shroud + Wilcox-style bayonet recess + bungee hooks
  m.chamferF(11.4, 13.55, -3.1, 3.1, -1.6, 4.9, 0.75, 0.25, "WearableHardware");
  m.box(13.0, 13.85, -1.9, 1.9, 0.1, 3.5, "WearableHardware");
  m.box(13.45, 13.95, -1.2, 1.2, 0.8, 2.6, "WearableShell");
  for (const sr of [-1, 1]) {
    m.cylinderF(13.1, 13.75, sr * 2.1, -0.5, 0.42, 0.42, 8, "WearableAccent"); // lower mounting bolts
    // Bungee retention clip
    m.box(10.8, 12.6, Math.min(sr * 3.1, sr * 4.2), Math.max(sr * 3.1, sr * 4.2), 2.2, 3.2, "WearableHardware");
  }
  m.cylinderF(13.1, 13.75, 0.0, 4.1, 0.42, 0.42, 8, "WearableAccent"); // top bolt

  // Pronounced left & right ARC accessory rails with Picatinny side teeth + rail mounts
  for (const sr of [-1, 1]) {
    const rIn = sr > 0 ? 10.1 : -12.35;
    const rOut = sr > 0 ? 12.35 : -10.1;
    // Main contoured ARC rail spine wrapping around high-cut ear arch (strictly convex profile)
    m.prismFU(
      [
        [-7.2, -1.6],
        [6.8, -0.5],
        [7.6, 1.8],
        [5.0, 3.4],
        [-5.6, 3.0],
        [-8.0, 0.6],
      ],
      rIn,
      rOut,
      "WearableHardware"
    );
    // Raised upper & lower dovetail channel rails
    const rLip0 = sr > 0 ? 12.0 : -12.95;
    const rLip1 = sr > 0 ? 12.95 : -12.0;
    m.box(-5.5, 5.8, rLip0, rLip1, 1.8, 2.7, "WearableHardware");
    m.box(-5.2, 5.6, rLip0, rLip1, -0.1, 0.7, "WearableHardware");
    // 4-slot side Picatinny adapter section
    for (let k = 0; k < 4; k++) {
      const pf = -2.6 + k * 1.65;
      m.box(pf, pf + 0.9, rLip0, rLip1 + (sr > 0 ? 0.3 : -0.3), 0.7, 1.8, "WearableHardware");
    }
    // Side velcro loop panel above rail
    const rv0 = sr > 0 ? 9.6 : -11.3;
    const rv1 = sr > 0 ? 11.3 : -9.6;
    m.chamferR(-4.2, 4.2, rv0, rv1, 4.0, 7.2, 0.5, 0.18, "WearableFabric");
  }

  // Crown tactical IR strobe beacon + top velcro loop panel
  m.chamferU(-6.0, 5.5, -2.6, 2.6, 10.7, 11.7, 0.55, 0.18, "WearableFabric");
  m.chamferU(-3.6, 1.8, -1.8, 1.8, 11.3, 12.5, 0.45, 0.18, "WearableHardware");
  m.box(-2.2, 0.4, -0.85, 0.85, 12.2, 12.7, "WearableAccent"); // IR/amber strobe lens

  // Rear ballistic counterweight battery pouch + Occ-Dial retention housing
  m.chamferF(-13.6, -11.4, -4.6, 4.6, -4.2, 2.4, 0.65, 0.25, "WearableFabric");
  m.box(-13.8, -13.2, -3.4, 3.4, -1.4, -0.3, "WearableAccent"); // rear IFF reflective bar
  m.chamferF(-13.2, -11.4, -3.4, 3.4, -7.2, -4.0, 0.5, 0.18, "WearableHardware");

  // Tactical H-nape chinstrap & quick-release buckle
  m.helmetChinstrap(-2.6, 10.4, -13.0, 7.8, "WearableFabric", "WearableHardware");

  m.save();
  return m;
}

// ============================================================================
// 3. SM_Helmet_Heavy — Heavy Enforcer Helmet (Ballistic Visor & Cheek Armor, ~26–28 cm)
// ============================================================================
function buildHelmetHeavy() {
  const m = new WearableMesh({
    name: "SM_Helmet_Heavy",
    asset_id: "helios.helmet.heavy",
    category: "headgear",
    socket_name: "head_helmet",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Heavy enforcer ballistic helmet with recessed visor, cheek armor & integrated comms pods",
  });

  // Heavy full-coverage ballistic dome shell (U: -7.5..+12.0, F: -13.4..+13.0, R: -12.0..+12.0)
  m.helmetShell(
    {
      segs: 24,
      elevSteps: 8,
      rf: 13.0,
      rr: 11.8,
      uTop: 12.0,
      thickness: 1.85,
      browFlare: 0.75,
      napeFlare: 1.1,
      rimFn: (theta) => {
        const ct = Math.cos(theta);
        const st = Math.abs(Math.sin(theta));
        // Full ear/temple coverage + deep armored neck/occipital skirt; raised slightly over visor port
        return -5.8 - 2.6 * Math.pow(Math.max(0, -ct), 1.3) + 3.4 * Math.pow(Math.max(0, ct), 2.2) - 0.8 * st;
      },
    },
    "WearableShell",
    "WearableFabric"
  );

  // Armored central crown spine crest & heavy brow overhang shield
  m.chamferU(-8.5, 9.2, -3.2, 3.2, 10.5, 12.7, 0.85, 0.3, "WearableShell");
  m.box(-7.5, 8.2, -1.2, 1.2, 12.3, 12.95, "WearableHardware"); // top center armor ridge
  m.curvedPlate(
    { a0: -0.92, a1: 0.92, segs: 10, rfOut: 13.75, rrOut: 12.3, thick: 1.4, u0: 1.6, u1: 4.8, taperTop: 0.95 },
    "WearableShell"
  );
  // Brow NVG armor plate + twin amber tactical status bars
  m.chamferF(12.0, 13.85, -3.4, 3.4, 2.2, 6.2, 0.65, 0.25, "WearableHardware");
  for (const sr of [-1, 1]) {
    m.box(12.9, 13.9, Math.min(sr * 4.2, sr * 6.0), Math.max(sr * 4.2, sr * 6.0), 2.8, 3.7, "WearableAccent");
  }

  // Recessed curved wrap-around ballistic visor / face shield (WearableVisor)
  m.curvedPlate(
    { a0: -0.82, a1: 0.82, segs: 12, rfOut: 13.45, rrOut: 11.9, thick: 0.95, u0: -6.2, u1: 2.2, taperTop: 1.0, taperBot: 0.94 },
    "WearableVisor"
  );
  // Upper & lower armored visor bezel frame strips
  m.curvedPlate(
    { a0: -0.88, a1: 0.88, segs: 10, rfOut: 13.85, rrOut: 12.2, thick: 1.05, u0: 1.5, u1: 2.6 },
    "WearableHardware"
  );
  m.curvedPlate(
    { a0: -0.78, a1: 0.78, segs: 10, rfOut: 13.55, rrOut: 11.8, thick: 1.0, u0: -6.8, u1: -5.5, taperTop: 0.96, taperBot: 0.94 },
    "WearableHardware"
  );

  // Heavy angled cheek / mandible ballistic armor wrapping lower jaw (U: -14.6..-5.2)
  m.curvedPlate(
    { a0: -1.18, a1: 1.18, segs: 14, rfOut: 13.7, rrOut: 12.1, thick: 1.6, u0: -13.8, u1: -5.4, taperTop: 0.97, taperBot: 0.84 },
    "WearableShell"
  );
  // Front armored respirator / mandible filter block + breather vents
  m.chamferF(10.8, 13.6, -4.4, 4.4, -14.6, -6.8, 0.95, 0.35, "WearableHardware");
  for (let k = 0; k < 4; k++) {
    const vz = -13.2 + k * 1.35;
    m.box(13.25, 13.85, -2.8, 2.8, vz, vz + 0.55, "WearableShell");
  }
  // Cheek plate beveled reinforcement wings
  for (const sr of [-1, 1]) {
    const r0 = sr > 0 ? 8.2 : -12.6;
    const r1 = sr > 0 ? 12.6 : -8.2;
    m.prismFU(
      [
        [-2.0, -11.8],
        [9.8, -12.4],
        [11.4, -6.8],
        [4.2, -5.2],
        [-3.0, -6.2],
      ],
      r0,
      r1,
      "WearableShell"
    );
  }

  // Integrated left & right heavy comms / visor-hinge pods with circular amber rings
  for (const sr of [-1, 1]) {
    const rBase = sr > 0 ? 10.6 : -13.1;
    const rOuter = sr > 0 ? 13.1 : -10.6;
    m.cylinderR(rBase, rOuter, -0.5, -4.2, 3.6, 3.1, 14, "WearableHardware");
    const rRing0 = sr > 0 ? 12.75 : -13.4;
    const rRing1 = sr > 0 ? 13.4 : -12.75;
    m.cylinderR(rRing0, rRing1, -0.5, -4.2, 2.45, 2.25, 14, "WearableAccent");
    const rCap0 = sr > 0 ? 13.15 : -13.6;
    const rCap1 = sr > 0 ? 13.6 : -13.15;
    m.cylinderR(rCap0, rCap1, -0.5, -4.2, 1.55, 1.4, 12, "WearableShell");
    // Side accessory rail bar above comms pod
    m.box(-5.5, 4.5, sr > 0 ? 11.4 : -12.8, sr > 0 ? 12.8 : -11.4, 0.5, 2.6, "WearableHardware");
  }

  // Rear armored occipital / neck ballistic collar guard
  m.curvedPlate(
    { a0: Math.PI - 0.95, a1: Math.PI + 0.95, segs: 10, rfOut: 13.65, rrOut: 12.1, thick: 1.55, u0: -11.4, u1: -4.2, taperBot: 1.02 },
    "WearableShell"
  );

  m.save();
  return m;
}

// ============================================================================
// 4. SM_Armor_LightRig — Light Chest Rig (Mag Pouches & Harness Straps, ~42 cm)
// ============================================================================
function buildArmorLightRig() {
  const m = new WearableMesh({
    name: "SM_Armor_LightRig",
    asset_id: "helios.armor.light_rig",
    category: "body_armor",
    socket_name: "spine_03_armor",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Light tactical chest rig with 4 front mag pouches, side utility pouches & H-harness straps",
  });

  // Curved wrap-around lower-chest rig chassis / placard (U: -11.5..+7.0)
  m.curvedPlate(
    { a0: -1.18, a1: 1.18, segs: 14, rfOut: 13.6, rrOut: 19.2, thick: 2.0, u0: -11.2, u1: 6.8 },
    "WearableFabric"
  );
  // Front reinforced placard backing + upper bib tab
  m.prismRU(
    [
      [-13.5, -11.5],
      [13.5, -11.5],
      [14.2, 6.2],
      [9.5, 10.2],
      [-9.5, 10.2],
      [-14.2, 6.2],
    ],
    11.4,
    13.8,
    "WearableShell"
  );
  // Upper mini admin velcro strip + amber logo tab
  m.chamferF(13.5, 14.6, -6.2, 6.2, 6.5, 9.6, 0.35, 0.14, "WearableFabric");
  m.box(14.35, 14.85, -1.8, 1.8, 7.5, 8.7, "WearableAccent");

  // 4 front rifle magazine pouches across chest placard
  for (const rc of [-10.8, -3.6, 3.6, 10.8]) {
    m.magPouch(13.4, rc, -10.8, 6.0, 12.6, 3.2, "WearableFabric", "WearableHardware", "WearableAccent");
  }

  // Left & right flank utility / radio pouches
  for (const sr of [-1, 1]) {
    const r0 = sr > 0 ? 15.8 : -20.0;
    const r1 = sr > 0 ? 20.0 : -15.8;
    m.chamferR(2.8, 11.0, r0, r1, -10.2, 4.8, 0.75, 0.25, "WearableFabric");
    // Flap lid & retention buckle
    m.chamferR(3.2, 10.6, sr > 0 ? 18.8 : -20.4, sr > 0 ? 20.4 : -18.8, 1.2, 5.2, 0.45, 0.15, "WearableShell");
    m.box(6.0, 7.8, sr > 0 ? 19.8 : -20.6, sr > 0 ? 20.6 : -19.8, -1.8, 1.4, "WearableHardware");
  }

  // Left & right padded H-harness shoulder straps arching smoothly over clavicles (U up to +30.5 cm)
  for (const sr of [-1, 1]) {
    // Quick-release front chest buckle
    m.chamferF(12.2, 14.2, sr * 8.4 - 1.6, sr * 8.4 + 1.6, 8.2, 11.8, 0.3, 0.12, "WearableHardware");
    m.sweptProfile(
      [
        { p: [12.4, sr * 8.4, 10.8], n: [1, 0, 0], hw: 2.6, ht: 0.7 },
        { p: [11.8, sr * 9.8, 19.5], n: [0.92, sr * 0.2, 0.35], hw: 3.1, ht: 0.85 },
        { p: [7.5, sr * 11.2, 27.6], n: [0.55, sr * 0.2, 0.8], hw: 3.3, ht: 0.9 },
        { p: [0.0, sr * 11.6, 30.2], n: [0.0, sr * 0.15, 1.0], hw: 3.3, ht: 0.9 },
        { p: [-7.8, sr * 11.0, 27.2], n: [-0.55, sr * 0.2, 0.8], hw: 3.2, ht: 0.85 },
        { p: [-12.2, sr * 9.6, 18.0], n: [-0.95, sr * 0.15, 0.25], hw: 2.9, ht: 0.75 },
        { p: [-12.6, sr * 8.8, 6.0], n: [-1, 0, 0], hw: 2.5, ht: 0.65 },
        { p: [-12.6, sr * 8.8, -5.8], n: [-1, 0, 0], hw: 2.4, ht: 0.65 },
      ],
      "WearableFabric"
    );
    // Shoulder routing loop / comms guide on front strap
    m.box(11.6, 13.4, sr * 9.8 - 2.6, sr * 9.8 + 2.6, 18.0, 19.6, "WearableHardware");
  }

  // Rear H-harness cross-bridge panel + lower waist retention belt wrapping around back
  m.chamferF(-13.6, -11.6, -10.5, 10.5, 13.5, 20.5, 0.55, 0.2, "WearableFabric");
  m.box(-13.85, -13.3, -4.5, 4.5, 16.4, 17.6, "WearableAccent");
  m.curvedPlate(
    { a0: Math.PI - 1.38, a1: Math.PI + 1.38, segs: 14, rfOut: 13.4, rrOut: 18.8, thick: 1.2, u0: -7.8, u1: -3.2 },
    "WearableFabric"
  );
  // Side waist adjustment buckles
  for (const sr of [-1, 1]) {
    m.box(-4.2, -0.4, sr > 0 ? 18.0 : -19.6, sr > 0 ? 19.6 : -18.0, -7.6, -3.4, "WearableHardware");
  }

  m.save();
  return m;
}

// ============================================================================
// 5. SM_Armor_MediumCarrier — Medium Ballistic Plate Carrier (~44.5 cm)
// ============================================================================
function buildArmorMediumCarrier() {
  const m = new WearableMesh({
    name: "SM_Armor_MediumCarrier",
    asset_id: "helios.armor.medium_carrier",
    category: "body_armor",
    socket_name: "spine_03_armor",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Medium ballistic plate carrier with shooter-cut SAPI plates, cummerbund & pouches",
  });

  // Front shooter's-cut SAPI ballistic plate bag (U: -12.0..+24.5, R: -13.6..+13.6, F: +10.0..+14.0)
  const sapiPoly = [
    [-13.4, -12.0],
    [13.4, -12.0],
    [13.4, 14.5],
    [8.2, 24.4],
    [-8.2, 24.4],
    [-13.4, 14.5],
  ];
  m.prismRU(sapiPoly, 10.0, 14.0, "WearableShell");
  // Inner comfort spacer mesh pad behind front plate
  m.prismRU(
    [
      [-12.2, -10.8],
      [12.2, -10.8],
      [12.2, 13.8],
      [7.4, 23.2],
      [-7.4, 23.2],
      [-12.2, 13.8],
    ],
    9.1,
    10.2,
    "WearableFabric"
  );

  // Rear shooter's-cut SAPI ballistic plate bag (F: -14.8..-10.8)
  m.prismRU(sapiPoly, -14.8, -10.8, "WearableShell");
  m.prismRU(
    [
      [-12.2, -10.8],
      [12.2, -10.8],
      [12.2, 13.8],
      [7.4, 23.2],
      [-7.4, 23.2],
      [-12.2, 13.8],
    ],
    -11.0,
    -9.9,
    "WearableFabric"
  );

  // Horizontal PALS/MOLLE webbing strips across front & back upper chest
  for (const zu of [8.0, 11.4, 14.8, 18.2]) {
    const hw = zu > 14.5 ? 13.0 - (zu - 14.5) * 0.52 : 12.6;
    m.box(13.8, 14.45, -hw, hw, zu, zu + 1.5, "WearableFabric");
    m.box(-15.25, -14.6, -hw, hw, zu, zu + 1.5, "WearableFabric");
  }
  // Upper front admin pouch + Helios Arc amber ID bar
  m.chamferF(13.8, 15.8, -7.8, 7.8, 11.5, 19.2, 0.5, 0.18, "WearableFabric");
  m.box(15.5, 16.05, -2.6, 2.6, 15.2, 16.8, "WearableAccent");

  // Rear reinforced casualty drag handle + low-profile rear pack panel
  m.chamferF(-16.0, -14.5, -5.2, 5.2, 19.5, 22.8, 0.4, 0.15, "WearableHardware");
  m.chamferF(-16.2, -14.5, -9.2, 9.2, -9.5, 9.5, 0.8, 0.25, "WearableFabric");

  // Padded armored shoulder straps arching smoothly over clavicles (U up to +32.0 cm)
  for (const sr of [-1, 1]) {
    m.sweptProfile(
      [
        { p: [11.6, sr * 8.6, 21.8], n: [0.95, 0, 0.3], hw: 3.4, ht: 1.1 },
        { p: [8.8, sr * 10.6, 28.6], n: [0.55, sr * 0.2, 0.8], hw: 3.8, ht: 1.25 },
        { p: [0.0, sr * 11.4, 31.1], n: [0.0, sr * 0.15, 1.0], hw: 3.9, ht: 1.3 },
        { p: [-9.2, sr * 10.6, 28.4], n: [-0.55, sr * 0.2, 0.8], hw: 3.8, ht: 1.25 },
        { p: [-12.4, sr * 8.6, 21.8], n: [-0.95, 0, 0.3], hw: 3.4, ht: 1.1 },
      ],
      "WearableFabric"
    );
    // Quick-release shoulder buckles & comms loops
    m.chamferF(12.2, 14.6, sr * 8.6 - 2.4, sr * 8.6 + 2.4, 20.5, 24.0, 0.35, 0.14, "WearableHardware");
    m.box(5.0, 10.5, sr * 10.6 - 3.6, sr * 10.6 + 3.6, 27.6, 30.2, "WearableShell");
  }

  // Wrap-around ballistic cummerbund connecting front & rear plates (R: +-19.5..+-21.5)
  for (const sr of [-1, 1]) {
    const aStart = sr > 0 ? 0.52 : -Math.PI + 0.52;
    const aEnd = sr > 0 ? Math.PI - 0.52 : -0.52;
    m.curvedPlate(
      { a0: aStart, a1: aEnd, segs: 10, rfOut: 14.2, rrOut: 19.8, thick: 2.2, u0: -10.4, u1: 5.2 },
      "WearableShell"
    );
    // Side MOLLE webbing ribs + side utility/IFAK pouch
    const r0 = sr > 0 ? 18.4 : -21.6;
    const r1 = sr > 0 ? 21.6 : -18.4;
    m.chamferR(-5.8, 5.2, r0, r1, -9.2, 3.8, 0.75, 0.25, "WearableFabric");
    m.box(-3.8, 3.2, sr > 0 ? 21.2 : -22.0, sr > 0 ? 22.0 : -21.2, -3.5, -1.8, "WearableHardware");
  }

  // Front placard panel + 3 rifle magazine pouches (F out to +17.5 cm)
  m.chamferF(13.6, 14.6, -12.8, 12.8, -11.5, 6.2, 0.5, 0.18, "WearableFabric");
  for (const rc of [-8.0, 0.0, 8.0]) {
    m.magPouch(14.0, rc, -11.2, 6.6, 13.0, 3.4, "WearableFabric", "WearableHardware", "WearableAccent");
  }

  m.save();
  return m;
}

// ============================================================================
// 6. SM_Armor_HeavyCarrier — Heavy Assault Carrier (Pauldrons, Collar & Groin Armor, ~50 cm)
// ============================================================================
function buildArmorHeavyCarrier() {
  const m = new WearableMesh({
    name: "SM_Armor_HeavyCarrier",
    asset_id: "helios.armor.heavy_carrier",
    category: "body_armor",
    socket_name: "spine_03_armor",
    primary_material: "/Game/Characters/ShipCrew/MI_Crew_Player",
    description: "Heavy assault plate carrier with shoulder pauldrons, armored collar guard & abdominal flap",
  });

  // Heavy multi-layered front ballistic carapace (U: -8.5..+25.5, R: -15.2..+15.2, F: +10.0..+15.0)
  const heavyPlatePoly = [
    [-14.8, -8.5],
    [14.8, -8.5],
    [15.4, 15.2],
    [9.4, 25.4],
    [-9.4, 25.4],
    [-15.4, 15.2],
  ];
  m.prismRU(heavyPlatePoly, 10.0, 14.6, "WearableShell");
  // Upper sloped reactive chest armor plate overlay
  m.prismRU(
    [
      [-13.4, 8.0],
      [13.4, 8.0],
      [13.8, 16.5],
      [8.4, 24.4],
      [-8.4, 24.4],
      [-13.8, 16.5],
    ],
    14.2,
    16.2,
    "WearableShell"
  );
  // Chest emblem plaque + amber identification bars
  m.chamferF(15.8, 16.8, -5.8, 5.8, 13.5, 20.5, 0.55, 0.2, "WearableHardware");
  m.box(16.5, 17.05, -4.4, 4.4, 18.4, 19.5, "WearableAccent");
  for (const sr of [-1, 1]) {
    m.cylinderF(15.8, 16.75, sr * 10.6, 15.2, 0.55, 0.55, 8, "WearableHardware");
    m.cylinderF(15.8, 16.75, sr * 10.6, 10.2, 0.55, 0.55, 8, "WearableHardware");
  }

  // Heavy rear ballistic carapace + spine armor housing + comms battery pack (F: -16.4..-11.0)
  m.prismRU(heavyPlatePoly, -15.4, -11.0, "WearableShell");
  m.chamferF(-17.0, -14.8, -10.5, 10.5, -5.5, 19.5, 0.95, 0.35, "WearableShell");
  m.chamferF(-17.5, -16.4, -6.0, 6.0, 17.5, 23.2, 0.45, 0.18, "WearableHardware"); // heavy drag handle
  m.box(-17.35, -16.8, -5.2, 5.2, 6.5, 8.0, "WearableAccent");

  // Armored ballistic collar / throat & occipital neck guard (U: +24.8..+34.8)
  // Front armored throat yoke
  m.curvedPlate(
    { a0: -0.95, a1: 0.95, segs: 10, rfOut: 13.2, rrOut: 11.4, thick: 2.0, u0: 24.4, u1: 30.8, taperTop: 0.92 },
    "WearableShell"
  );
  // High armored side & rear neck/occipital collar guard
  m.curvedPlate(
    { a0: 0.95, a1: 2 * Math.PI - 0.95, segs: 14, rfOut: 13.6, rrOut: 12.0, thick: 2.2, u0: 24.6, u1: 34.4, taperTop: 0.96 },
    "WearableShell"
  );
  m.curvedPlate(
    { a0: 1.05, a1: 2 * Math.PI - 1.05, segs: 12, rfOut: 14.0, rrOut: 12.3, thick: 0.7, u0: 33.0, u1: 34.4, taperTop: 0.96 },
    "WearableHardware"
  );

  // Heavy armored shoulder bridges + 3-tier segmented curved shoulder pauldrons (R out to +-25.0 cm)
  for (const sr of [-1, 1]) {
    // Thick armored clavicle bridge
    m.sweptProfile(
      [
        { p: [12.0, sr * 10.2, 23.2], n: [0.92, 0, 0.35], hw: 4.4, ht: 1.6 },
        { p: [9.0, sr * 12.8, 29.8], n: [0.55, sr * 0.25, 0.8], hw: 4.8, ht: 1.8 },
        { p: [0.0, sr * 13.8, 32.4], n: [0.0, sr * 0.2, 1.0], hw: 5.0, ht: 1.9 },
        { p: [-9.2, sr * 12.8, 29.6], n: [-0.55, sr * 0.25, 0.8], hw: 4.8, ht: 1.8 },
        { p: [-12.6, sr * 10.2, 23.2], n: [-0.92, 0, 0.35], hw: 4.4, ht: 1.6 },
      ],
      "WearableShell"
    );

    // 3 overlapping segmented curved deltoid armor pauldrons curving down outer shoulder
    const tiers = [
      { uTop: 31.8, uBot: 23.8, rTop: 15.6, rBot: 23.4, fHalf: 9.8, thick: 2.0 },
      { uTop: 24.4, uBot: 16.8, rTop: 21.6, rBot: 24.4, fHalf: 9.2, thick: 1.85 },
      { uTop: 17.4, uBot: 10.8, rTop: 22.5, rBot: 24.2, fHalf: 8.2, thick: 1.75 },
    ];
    for (let t = 0; t < tiers.length; t++) {
      const tr = tiers[t];
      const fVals = [-tr.fHalf, -tr.fHalf * 0.55, 0, tr.fHalf * 0.55, tr.fHalf];
      const rings = fVals.map((fv) => {
        const curveInset = (fv * fv) / (tr.fHalf * tr.fHalf) * 2.4;
        const rT = sr * (tr.rTop - curveInset * 0.35);
        const rB = sr * (tr.rBot - curveInset * 0.55);
        const rTi = rT - sr * tr.thick;
        const rBi = rB - sr * tr.thick;
        // Sweep direction along +F: check outward normal on outer (+sr*R) face!
        // At sr=+1: outer face has normal +R. Sweep T = +F.
        // We need e1 x T = +R => e1 = -U (from top to bottom)!
        // Wait: (-U) x (+F) = (0,0,-1) x (1,0,0) = (0,-1,0) = -R!
        // So (+U) x (+F) = +R! Thus outer edge must go bottom -> top for sr=+1!
        return sr > 0
          ? [[fv, rB, tr.uBot], [fv, rT, tr.uTop], [fv, rTi, tr.uTop], [fv, rBi, tr.uBot]]
          : [[fv, rB, tr.uBot], [fv, rBi, tr.uBot], [fv, rTi, tr.uTop], [fv, rT, tr.uTop]];
      });
      m.tubeSweep(rings, "WearableShell", false);
      // High-vis amber accent bar along middle pauldron rim
      if (t === 1) {
        const rAcc0 = sr > 0 ? tr.rBot - 0.8 : -tr.rBot - 0.4;
        const rAcc1 = sr > 0 ? tr.rBot + 0.4 : -tr.rBot + 0.8;
        m.box(-4.2, 4.2, rAcc0, rAcc1, tr.uBot + 1.2, tr.uBot + 2.4, "WearableAccent");
      }
    }
  }

  // Heavy reinforced cummerbund + side ESAPI plate pods (R: +-19.5..+-23.0)
  for (const sr of [-1, 1]) {
    const aStart = sr > 0 ? 0.48 : -Math.PI + 0.48;
    const aEnd = sr > 0 ? Math.PI - 0.48 : -0.48;
    m.curvedPlate(
      { a0: aStart, a1: aEnd, segs: 10, rfOut: 15.0, rrOut: 20.6, thick: 2.6, u0: -8.6, u1: 7.4 },
      "WearableShell"
    );
    const r0 = sr > 0 ? 19.2 : -22.8;
    const r1 = sr > 0 ? 22.8 : -19.2;
    m.chamferR(-6.8, 6.2, r0, r1, -7.8, 6.4, 0.85, 0.3, "WearableShell");
    m.chamferR(-4.2, 3.8, sr > 0 ? 22.0 : -23.4, sr > 0 ? 23.4 : -22.0, -5.2, 3.6, 0.5, 0.18, "WearableFabric");
  }

  // Hanging lower abdominal / groin ballistic armor flap (U: -15.0..-7.8)
  m.prismRU(
    [
      [-11.8, -8.0],
      [11.8, -8.0],
      [9.6, -13.2],
      [5.2, -15.0],
      [-5.2, -15.0],
      [-9.6, -13.2],
    ],
    11.4,
    14.8,
    "WearableShell"
  );
  m.box(14.5, 15.2, -7.8, 7.8, -11.4, -10.0, "WearableHardware");

  // 4 heavy front rifle magazine pouches across lower chest (F out to +18.2 cm)
  for (const rc of [-10.8, -3.6, 3.6, 10.8]) {
    m.magPouch(14.4, rc, -8.2, 6.2, 13.4, 3.6, "WearableFabric", "WearableHardware", "WearableAccent");
  }

  m.save();
  return m;
}

// ============================================================================
// 7. SM_Headset_Comms — Tactical Active Comms Headset (Ear Cups, Headband & Boom Mic, ~20 cm)
// ============================================================================
function buildHeadsetComms() {
  const m = new WearableMesh({
    name: "SM_Headset_Comms",
    asset_id: "helios.hearing.comms_headset",
    category: "hearing_protection",
    socket_name: "head_headset",
    primary_material: "/Game/ShipArt/Materials/M_ShipWeapon",
    description: "Active tactical comms headset with acoustic ear cups, curved headband & articulated boom mic",
  });

  // Left & Right contoured low-profile acoustic ear cups (R: +-6.6..+-10.2, U: -4.8..+4.2)
  for (const sr of [-1, 1]) {
    const rPadIn = sr > 0 ? 6.6 : -7.9;
    const rPadOut = sr > 0 ? 7.9 : -6.6;
    const rCupIn = sr > 0 ? 7.7 : -10.1;
    const rCupOut = sr > 0 ? 10.1 : -7.7;

    // Soft ergonomic gel ear-seal cushion (inner face against ear)
    m.chamferR(-4.2, 3.4, rPadIn, rPadOut, -4.6, 4.0, 1.85, 0.35, "WearableFabric");
    // Hard beveled polymer outer acoustic ear-cup shell (tapered upper half to clear high-cut helmet rails)
    m.chamferR(-3.8, 3.0, rCupIn, rCupOut, -4.3, 3.6, 1.75, 0.55, "WearableShell");
    // Recessed outer acoustic face cap + battery lid
    const rFace0 = sr > 0 ? 9.8 : -10.45;
    const rFace1 = sr > 0 ? 10.45 : -9.8;
    m.chamferR(-2.8, 2.0, rFace0, rFace1, -3.2, 2.4, 1.25, 0.2, "WearableHardware");

    // Forward-facing ambient stereo microphone pod with amber accent ring
    m.cylinderF(2.4, 3.85, sr * 8.9, -0.4, 0.85, 0.72, 10, "WearableHardware");
    m.cylinderF(3.75, 4.05, sr * 8.9, -0.4, 0.78, 0.74, 10, "WearableAccent");

    // Volume +/- tactile control buttons on outer cup face
    for (const du of [-1.4, 0.4]) {
      m.box(-1.2, 0.4, sr > 0 ? 10.2 : -10.7, sr > 0 ? 10.7 : -10.2, du, du + 0.9, "WearableAccent");
    }

    // Yoke pivot bosses + twin spring-steel adjustment yoke arms connecting ear cup to headband sliders
    for (const df of [-1.8, 1.2]) {
      m.cylinderR(sr > 0 ? 9.6 : -10.6, sr > 0 ? 10.6 : -9.6, df, 1.2, 0.42, 0.42, 8, "WearableHardware");
      m.sweptProfile(
        [
          { p: [df, sr * 10.1, 1.2], n: [1, 0, 0], hw: 0.24, ht: 0.24 },
          { p: [df * 0.85, sr * 10.35, 3.8], n: [1, 0, 0], hw: 0.24, ht: 0.24 },
          { p: [df * 0.65, sr * 9.8, 6.2], n: [1, 0, 0], hw: 0.24, ht: 0.24 },
        ],
        "WearableHardware",
        { round: true, segs: 8 }
      );
    }
    // Headband slider clamp block
    m.chamferR(-1.6, 1.0, sr > 0 ? 8.8 : -10.4, sr > 0 ? 10.4 : -8.8, 5.4, 7.6, 0.35, 0.12, "WearableHardware");
  }

  // Smooth curved padded headband arch across crown (U up to +13.0 cm, clears skull & fits under Tactical helmet)
  const archSamples = [];
  const archSteps = 14;
  for (let i = 0; i <= archSteps; i++) {
    const t = i / archSteps;
    const ang = -Math.PI * 0.42 + t * Math.PI * 0.84; // left (-R) over top (+U) to right (+R)
    const rr = 9.7 * Math.sin(ang);
    const uu = 4.6 + 8.1 * Math.cos(ang);
    const nr = Math.sin(ang);
    const nu = Math.cos(ang);
    archSamples.push({
      p: [-0.35, rr, uu],
      n: [0, nr, nu],
      hw: 1.65, // half-width along F (3.3 cm wide padded headband)
      ht: 0.62, // half-thickness (1.24 cm padded band)
    });
  }
  m.sweptProfile(archSamples, "WearableFabric");
  // Subtle reinforcement spring-steel spine along top of headband
  const spineSamples = archSamples.slice(2, -2).map((s) => ({
    p: add(s.p, scale(s.n, 0.58)),
    n: s.n,
    hw: 0.95,
    ht: 0.18,
  }));
  m.sweptProfile(spineSamples, "WearableHardware");

  // Articulated flexible gooseneck boom microphone from LEFT ear cup (-R / -Z) forward toward mouth (+F)
  // Swivel mount turret on left ear cup
  m.cylinderR(-10.85, -9.6, 1.6, -2.0, 0.95, 0.85, 10, "WearableHardware");
  // Curved gooseneck boom arm
  m.sweptProfile(
    [
      { p: [1.8, -10.5, -2.0], n: [0, -1, 0], hw: 0.34, ht: 0.34 },
      { p: [5.4, -10.1, -3.0], n: [0, -1, 0], hw: 0.32, ht: 0.32 },
      { p: [9.2, -8.2, -4.1], n: [0.3, -0.95, 0], hw: 0.3, ht: 0.3 },
      { p: [11.6, -4.8, -4.7], n: [0.65, -0.75, 0], hw: 0.28, ht: 0.28 },
      { p: [12.3, -1.8, -4.8], n: [0.9, -0.4, 0], hw: 0.3, ht: 0.3 },
    ],
    "WearableHardware",
    { round: true, segs: 8 }
  );
  // Sculpted foam microphone windscreen capsule at boom tip (F up to +13.2 cm)
  m.sweptProfile(
    [
      { p: [12.1, -2.3, -4.8], n: [0.9, -0.4, 0], hw: 0.45, ht: 0.45 },
      { p: [12.6, -1.1, -4.8], n: [0.95, -0.25, 0], hw: 0.82, ht: 0.82 },
      { p: [12.9, 0.3, -4.8], n: [1.0, 0.0, 0], hw: 0.78, ht: 0.78 },
      { p: [12.85, 1.1, -4.8], n: [1.0, 0.0, 0], hw: 0.42, ht: 0.42 },
    ],
    "WearableFabric",
    { round: true, segs: 10 }
  );

  // Short tactical comms downlead strain-relief & PTT cable stub below left ear cup (U down to -7.2 cm)
  m.cylinderU(-7.0, -4.1, -1.2, -9.1, 0.45, 0.55, 8, "WearableHardware");
  m.cylinderU(-7.4, -6.8, -1.2, -9.1, 0.38, 0.38, 8, "WearableAccent");

  m.save();
  return m;
}

// ============================================================================
// Write HeliosWearables.mtl, Generate All 7 Meshes, Validate & Emit Manifest
// ============================================================================
const MTL_CONTENT = `# Material library for Helios Arc 3D Character Wearable Meshes
# Socket-aligned to SK_Mannequin (head_helmet, spine_03_armor, head_headset)
newmtl WearableShell
Kd 0.14 0.16 0.17
Ks 0.40 0.40 0.40
Ns 48

newmtl WearableFabric
Kd 0.18 0.19 0.16
Ks 0.12 0.12 0.12
Ns 16

newmtl WearableHardware
Kd 0.24 0.27 0.30
Ks 0.72 0.72 0.72
Ns 96

newmtl WearableVisor
Kd 0.06 0.09 0.11
Ks 0.90 0.90 0.95
Ns 144

newmtl WearableAccent
Kd 0.85 0.54 0.16
Ks 0.55 0.45 0.25
Ns 48
`;

fs.writeFileSync(path.join(OUT_DIR, "HeliosWearables.mtl"), MTL_CONTENT, "utf8");

const builders = [
  { fn: buildHelmetBase, minDim: 23.0, maxDim: 28.5 },
  { fn: buildHelmetTactical, minDim: 24.0, maxDim: 29.0 },
  { fn: buildHelmetHeavy, minDim: 25.0, maxDim: 29.5 },
  { fn: buildArmorLightRig, minDim: 40.0, maxDim: 45.0 },
  { fn: buildArmorMediumCarrier, minDim: 42.0, maxDim: 47.0 },
  { fn: buildArmorHeavyCarrier, minDim: 47.0, maxDim: 52.0 },
  { fn: buildHeadsetComms, minDim: 18.0, maxDim: 22.5 },
];

const results = [];
for (const { fn, minDim, maxDim } of builders) {
  const mesh = fn();
  const r = mesh.report();
  assert.equal(r.degenerate_triangles, 0, `${r.name} has degenerate triangles`);
  assert.equal(r.open_boundary_edges, 0, `${r.name} has ${r.open_boundary_edges} open boundary edges (not watertight)`);
  assert.ok(r.signed_volume_cm3 > 0, `${r.name} has non-positive signed volume ${r.signed_volume_cm3}`);
  assert.ok(
    r.max_dim_cm >= minDim && r.max_dim_cm <= maxDim,
    `${r.name} max dim ${r.max_dim_cm}cm outside expected [${minDim}, ${maxDim}] cm`
  );
  results.push(r);
}

const manifest = {
  schema_version: 1,
  manifest_id: "helios_arc.wearables_manifest",
  manifest_version: "1.0.0",
  engine_target: "UE 5.8",
  reference_sheet: "docs/art/helios_arc_player_equipment_asset_sheet.png",
  rig_manifest: "content/ship-art/characters/rig-manifest.json",
  mtl_file: "content/ship-art/wearables/HeliosWearables.mtl",
  coordinate_system: {
    units: "centimetres",
    socket_up_axis: "+X",
    socket_forward_axis: "+Y",
    socket_right_axis: "+Z",
    uv_scale: "1 UV unit = 100 cm",
    handedness_note:
      "Authored as right-handed OBJ matching SK_Mannequin bone local space (+X up, +Y forward, +Z right); import_helios_wearables.py stages through prepare_ue_obj.mirror_obj() for exact UE 5.8 FbxFactory import.",
  },
  sockets: SOCKET_CONTRACTS,
  items: results,
};

const manifestPath = path.join(OUT_DIR, "wearables-manifest.json");
fs.writeFileSync(manifestPath, JSON.stringify(manifest, null, 2) + "\n", "utf8");

console.log(`Generated ${results.length} Helios Arc 3D wearable OBJ meshes + HeliosWearables.mtl + wearables-manifest.json in ${OUT_DIR}:`);
for (const r of results) {
  console.log(
    `  ${r.name.padEnd(24)} verts=${String(r.vertices).padStart(5)}  tris=${String(r.triangles).padStart(4)}  openEdges=${r.open_boundary_edges}  vol=${String(r.signed_volume_cm3).padStart(8)} cm3  size=${r.dims_cm.join("x")} cm`
  );
}

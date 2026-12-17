"use strict";

/**
 * Deterministic zero-dependency PNG generator for the Proxima "Helios Arc"
 * Raid Selection UI asset suite (34 RGBA PNG textures).
 *
 * Outputs into content/game/ui/helios-arc/:
 *   - T_UI_HeliosArc_HeroBanner.png      (1920 x 540)
 *   - T_UI_HeliosArc_ShipSchematic.png   (1600 x 760)
 *   - T_UI_HeliosArc_Emblem.png          (128 x 128, transparent RGBA)
 *   - 12 x T_UI_Preview_ship_*.png       (640 x 360, decoded & graded from Blender PNGs)
 *   - 19 x T_UI_Icon_*.png               (64 x 64, transparent RGBA SDF vector icons)
 */

const fs = require("node:fs");
const path = require("node:path");
const zlib = require("node:zlib");

const REPO_ROOT = path.resolve(__dirname, "..", "..");
const OUT_DIR = path.join(REPO_ROOT, "content", "game", "ui", "helios-arc");
const FPS_DIR = path.join(REPO_ROOT, "content", "ship-art", "fps-direction-studies");
const ENV_DIR = path.join(REPO_ROOT, "content", "ship-art", "environment-studies");

// ---------------------------------------------------------------------------
// Deterministic PRNG & Math Helpers
// ---------------------------------------------------------------------------
function makeRng(seed) {
  let s = seed >>> 0;
  return () => {
    s = (s + 0x6d2b79f5) >>> 0;
    let t = Math.imul(s ^ (s >>> 15), 1 | s);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function clamp(v, lo, hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

function clampByte(v) {
  const n = Math.round(v);
  return n < 0 ? 0 : n > 255 ? 255 : n;
}

function lerp(a, b, t) {
  return a + (b - a) * t;
}

function smoothstep(e0, e1, x) {
  const t = clamp((x - e0) / (e1 - e0), 0, 1);
  return t * t * (3 - 2 * t);
}

function hash2(ix, iy, seed) {
  let h = Math.imul(ix, 374761393) ^ Math.imul(iy, 668265263) ^ Math.imul(seed, 1442695041);
  h = Math.imul(h ^ (h >>> 13), 1274126177);
  return ((h ^ (h >>> 16)) >>> 0) / 4294967295;
}

function valueNoise2D(x, y, seed) {
  const ix = Math.floor(x);
  const iy = Math.floor(y);
  const fx = x - ix;
  const fy = y - iy;
  const ux = fx * fx * (3 - 2 * fx);
  const uy = fy * fy * (3 - 2 * fy);
  const a = hash2(ix, iy, seed);
  const b = hash2(ix + 1, iy, seed);
  const c = hash2(ix, iy + 1, seed);
  const d = hash2(ix + 1, iy + 1, seed);
  return lerp(lerp(a, b, ux), lerp(c, d, ux), uy);
}

function fbm2D(x, y, seed, octaves = 4) {
  let sum = 0;
  let amp = 0.5;
  let freq = 1;
  let norm = 0;
  for (let i = 0; i < octaves; i++) {
    sum += amp * valueNoise2D(x * freq, y * freq, seed + i * 97);
    norm += amp;
    amp *= 0.5;
    freq *= 2.02;
  }
  return sum / norm;
}

// ---------------------------------------------------------------------------
// Zero-Dependency PNG Codec (RGBA Encode + Full-Filter RGB/RGBA Decode)
// ---------------------------------------------------------------------------
const PNG_SIG = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
const CRC_TABLE = new Uint32Array(256);
for (let i = 0; i < 256; i++) {
  let c = i;
  for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
  CRC_TABLE[i] = c >>> 0;
}

function crc32(buf) {
  let c = 0xffffffff;
  for (let i = 0; i < buf.length; i++) {
    c = CRC_TABLE[(c ^ buf[i]) & 0xff] ^ (c >>> 8);
  }
  return (c ^ 0xffffffff) >>> 0;
}

function pngChunk(type, data) {
  const tag = Buffer.from(type, "ascii");
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length, 0);
  const body = Buffer.concat([tag, data]);
  const check = Buffer.alloc(4);
  check.writeUInt32BE(crc32(body), 0);
  return Buffer.concat([len, body, check]);
}

function encodePngRGBA(width, height, rgba) {
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; // bit depth
  ihdr[9] = 6; // color type RGBA
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;

  const stride = width * 4;
  const raw = Buffer.alloc((stride + 1) * height);
  for (let y = 0; y < height; y++) {
    const rowOut = y * (stride + 1);
    const rowIn = y * stride;
    raw[rowOut] = 1; // Sub filter for clean compression
    for (let x = 0; x < stride; x++) {
      const left = x >= 4 ? rgba[rowIn + x - 4] : 0;
      raw[rowOut + 1 + x] = (rgba[rowIn + x] - left) & 0xff;
    }
  }

  const compressed = zlib.deflateSync(raw, { level: 6 });
  return Buffer.concat([
    PNG_SIG,
    pngChunk("IHDR", ihdr),
    pngChunk("IDAT", compressed),
    pngChunk("IEND", Buffer.alloc(0)),
  ]);
}

function paethPredictor(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

function decodePng(filePath) {
  const buf = fs.readFileSync(filePath);
  if (buf.length < 33 || !buf.subarray(0, 8).equals(PNG_SIG)) {
    throw new Error(`Invalid PNG signature: ${filePath}`);
  }
  let offset = 8;
  let width = 0;
  let height = 0;
  let bitDepth = 0;
  let colorType = 0;
  let interlace = 0;
  const idats = [];

  while (offset + 8 <= buf.length) {
    const length = buf.readUInt32BE(offset);
    const type = buf.toString("ascii", offset + 4, offset + 8);
    const dataStart = offset + 8;
    const dataEnd = dataStart + length;
    if (type === "IHDR") {
      width = buf.readUInt32BE(dataStart);
      height = buf.readUInt32BE(dataStart + 4);
      bitDepth = buf[dataStart + 8];
      colorType = buf[dataStart + 9];
      interlace = buf[dataStart + 12];
    } else if (type === "IDAT") {
      idats.push(buf.subarray(dataStart, dataEnd));
    } else if (type === "IEND") {
      break;
    }
    offset = dataEnd + 4;
  }

  if (bitDepth !== 8 || interlace !== 0 || (colorType !== 2 && colorType !== 6)) {
    throw new Error(`Unsupported PNG format (${width}x${height} bd=${bitDepth} ct=${colorType} il=${interlace}): ${filePath}`);
  }

  const bpp = colorType === 6 ? 4 : 3;
  const stride = width * bpp;
  const inflated = zlib.inflateSync(Buffer.concat(idats));
  const rawPixels = new Uint8Array(height * stride);

  for (let y = 0; y < height; y++) {
    const inRow = y * (stride + 1);
    const outRow = y * stride;
    const prevRow = (y - 1) * stride;
    const filter = inflated[inRow];
    for (let x = 0; x < stride; x++) {
      const val = inflated[inRow + 1 + x];
      const left = x >= bpp ? rawPixels[outRow + x - bpp] : 0;
      const up = y > 0 ? rawPixels[prevRow + x] : 0;
      const upLeft = y > 0 && x >= bpp ? rawPixels[prevRow + x - bpp] : 0;
      let recon = val;
      if (filter === 1) recon = (val + left) & 0xff;
      else if (filter === 2) recon = (val + up) & 0xff;
      else if (filter === 3) recon = (val + ((left + up) >>> 1)) & 0xff;
      else if (filter === 4) recon = (val + paethPredictor(left, up, upLeft)) & 0xff;
      rawPixels[outRow + x] = recon;
    }
  }

  if (bpp === 4) {
    return { width, height, data: rawPixels };
  }
  const rgba = new Uint8Array(width * height * 4);
  for (let i = 0, j = 0; i < rawPixels.length; i += 3, j += 4) {
    rgba[j] = rawPixels[i];
    rgba[j + 1] = rawPixels[i + 1];
    rgba[j + 2] = rawPixels[i + 2];
    rgba[j + 3] = 255;
  }
  return { width, height, data: rgba };
}

function writePng(filename, width, height, rgba) {
  fs.mkdirSync(OUT_DIR, { recursive: true });
  const outPath = path.join(OUT_DIR, filename);
  const bytes = encodePngRGBA(width, height, rgba);
  fs.writeFileSync(outPath, bytes);
  return { filename, width, height, bytes: bytes.length, outPath };
}

// ---------------------------------------------------------------------------
// Antialiased RGBA Software Canvas
// ---------------------------------------------------------------------------
class Canvas {
  constructor(width, height, bg = null) {
    this.w = width;
    this.h = height;
    this.data = new Uint8ClampedArray(width * height * 4);
    if (bg) {
      const [r, g, b, a = 255] = bg;
      for (let i = 0; i < this.data.length; i += 4) {
        this.data[i] = r;
        this.data[i + 1] = g;
        this.data[i + 2] = b;
        this.data[i + 3] = a;
      }
    }
  }

  blend(x, y, r, g, b, a) {
    if (x < 0 || y < 0 || x >= this.w || y >= this.h || a <= 0) return;
    const idx = (y * this.w + x) * 4;
    const sa = a > 1 ? 1 : a;
    if (sa >= 0.999) {
      this.data[idx] = r;
      this.data[idx + 1] = g;
      this.data[idx + 2] = b;
      this.data[idx + 3] = 255;
      return;
    }
    const da = this.data[idx + 3] / 255;
    const outA = sa + da * (1 - sa);
    if (outA <= 0) return;
    const inv = 1 / outA;
    this.data[idx] = (r * sa + this.data[idx] * da * (1 - sa)) * inv;
    this.data[idx + 1] = (g * sa + this.data[idx + 1] * da * (1 - sa)) * inv;
    this.data[idx + 2] = (b * sa + this.data[idx + 2] * da * (1 - sa)) * inv;
    this.data[idx + 3] = outA * 255;
  }

  add(x, y, r, g, b, a) {
    if (x < 0 || y < 0 || x >= this.w || y >= this.h || a <= 0) return;
    const idx = (y * this.w + x) * 4;
    this.data[idx] = Math.min(255, this.data[idx] + r * a);
    this.data[idx + 1] = Math.min(255, this.data[idx + 1] + g * a);
    this.data[idx + 2] = Math.min(255, this.data[idx + 2] + b * a);
    if (this.data[idx + 3] < 255) {
      this.data[idx + 3] = Math.min(255, this.data[idx + 3] + a * 255);
    }
  }

  fillRect(x, y, w, h, col, alpha = 1) {
    const x0 = Math.max(0, Math.floor(x));
    const y0 = Math.max(0, Math.floor(y));
    const x1 = Math.min(this.w - 1, Math.ceil(x + w));
    const y1 = Math.min(this.h - 1, Math.ceil(y + h));
    for (let py = y0; py <= y1; py++) {
      const cy = clamp(Math.min(py + 1 - y, y + h - py), 0, 1);
      if (cy <= 0) continue;
      for (let px = x0; px <= x1; px++) {
        const cx = clamp(Math.min(px + 1 - x, x + w - px), 0, 1);
        const cov = cx * cy * alpha;
        if (cov > 0.002) this.blend(px, py, col[0], col[1], col[2], cov);
      }
    }
  }

  fillRoundedRect(x, y, w, h, radius, col, alpha = 1) {
    const r = Math.min(radius, w * 0.5, h * 0.5);
    const cx = x + w * 0.5;
    const cy = y + h * 0.5;
    const hw = w * 0.5 - r;
    const hh = h * 0.5 - r;
    const x0 = Math.max(0, Math.floor(x - 1));
    const y0 = Math.max(0, Math.floor(y - 1));
    const x1 = Math.min(this.w - 1, Math.ceil(x + w + 1));
    const y1 = Math.min(this.h - 1, Math.ceil(y + h + 1));
    for (let py = y0; py <= y1; py++) {
      const dy = Math.abs(py + 0.5 - cy) - hh;
      for (let px = x0; px <= x1; px++) {
        const dx = Math.abs(px + 0.5 - cx) - hw;
        const d = Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
        const cov = clamp(0.5 - d, 0, 1) * alpha;
        if (cov > 0.002) this.blend(px, py, col[0], col[1], col[2], cov);
      }
    }
  }

  strokeRoundedRect(x, y, w, h, radius, thickness, col, alpha = 1, additive = false) {
    const r = Math.min(radius, w * 0.5, h * 0.5);
    const cx = x + w * 0.5;
    const cy = y + h * 0.5;
    const hw = w * 0.5 - r;
    const hh = h * 0.5 - r;
    const pad = thickness + 2;
    const x0 = Math.max(0, Math.floor(x - pad));
    const y0 = Math.max(0, Math.floor(y - pad));
    const x1 = Math.min(this.w - 1, Math.ceil(x + w + pad));
    const y1 = Math.min(this.h - 1, Math.ceil(y + h + pad));
    const halfT = thickness * 0.5;
    for (let py = y0; py <= y1; py++) {
      const dy = Math.abs(py + 0.5 - cy) - hh;
      for (let px = x0; px <= x1; px++) {
        const dx = Math.abs(px + 0.5 - cx) - hw;
        const d = Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
        const cov = clamp(halfT + 0.5 - Math.abs(d), 0, 1) * alpha;
        if (cov > 0.002) {
          if (additive) this.add(px, py, col[0], col[1], col[2], cov);
          else this.blend(px, py, col[0], col[1], col[2], cov);
        }
      }
    }
  }

  fillCircle(cx, cy, radius, col, alpha = 1, additive = false) {
    const x0 = Math.max(0, Math.floor(cx - radius - 2));
    const y0 = Math.max(0, Math.floor(cy - radius - 2));
    const x1 = Math.min(this.w - 1, Math.ceil(cx + radius + 2));
    const y1 = Math.min(this.h - 1, Math.ceil(cy + radius + 2));
    for (let py = y0; py <= y1; py++) {
      const dy = py + 0.5 - cy;
      for (let px = x0; px <= x1; px++) {
        const dx = px + 0.5 - cx;
        const d = Math.hypot(dx, dy) - radius;
        const cov = clamp(0.5 - d, 0, 1) * alpha;
        if (cov > 0.002) {
          if (additive) this.add(px, py, col[0], col[1], col[2], cov);
          else this.blend(px, py, col[0], col[1], col[2], cov);
        }
      }
    }
  }

  strokeCircle(cx, cy, radius, thickness, col, alpha = 1, additive = false) {
    const halfT = thickness * 0.5;
    const outer = radius + halfT + 2;
    const x0 = Math.max(0, Math.floor(cx - outer));
    const y0 = Math.max(0, Math.floor(cy - outer));
    const x1 = Math.min(this.w - 1, Math.ceil(cx + outer));
    const y1 = Math.min(this.h - 1, Math.ceil(cy + outer));
    for (let py = y0; py <= y1; py++) {
      const dy = py + 0.5 - cy;
      for (let px = x0; px <= x1; px++) {
        const dx = px + 0.5 - cx;
        const d = Math.abs(Math.hypot(dx, dy) - radius) - halfT;
        const cov = clamp(0.5 - d, 0, 1) * alpha;
        if (cov > 0.002) {
          if (additive) this.add(px, py, col[0], col[1], col[2], cov);
          else this.blend(px, py, col[0], col[1], col[2], cov);
        }
      }
    }
  }

  drawRadialGlow(cx, cy, radius, col, intensity = 1, power = 2.0) {
    const x0 = Math.max(0, Math.floor(cx - radius));
    const y0 = Math.max(0, Math.floor(cy - radius));
    const x1 = Math.min(this.w - 1, Math.ceil(cx + radius));
    const y1 = Math.min(this.h - 1, Math.ceil(cy + radius));
    const invR = 1 / radius;
    for (let py = y0; py <= y1; py++) {
      const dy = py + 0.5 - cy;
      for (let px = x0; px <= x1; px++) {
        const dx = px + 0.5 - cx;
        const t = Math.hypot(dx, dy) * invR;
        if (t >= 1) continue;
        const w = Math.pow(1 - t, power) * intensity;
        if (w > 0.002) this.add(px, py, col[0], col[1], col[2], w);
      }
    }
  }

  drawEllipticalGlow(cx, cy, rx, ry, col, intensity = 1, power = 2.0) {
    const x0 = Math.max(0, Math.floor(cx - rx));
    const y0 = Math.max(0, Math.floor(cy - ry));
    const x1 = Math.min(this.w - 1, Math.ceil(cx + rx));
    const y1 = Math.min(this.h - 1, Math.ceil(cy + ry));
    for (let py = y0; py <= y1; py++) {
      const dy = (py + 0.5 - cy) / ry;
      for (let px = x0; px <= x1; px++) {
        const dx = (px + 0.5 - cx) / rx;
        const t = Math.hypot(dx, dy);
        if (t >= 1) continue;
        const w = Math.pow(1 - t, power) * intensity;
        if (w > 0.002) this.add(px, py, col[0], col[1], col[2], w);
      }
    }
  }

  drawLine(x1, y1, x2, y2, thickness, col, alpha = 1, additive = false) {
    const halfT = thickness * 0.5;
    const pad = halfT + 2;
    const minX = Math.max(0, Math.floor(Math.min(x1, x2) - pad));
    const maxX = Math.min(this.w - 1, Math.ceil(Math.max(x1, x2) + pad));
    const minY = Math.max(0, Math.floor(Math.min(y1, y2) - pad));
    const maxY = Math.min(this.h - 1, Math.ceil(Math.max(y1, y2) + pad));
    const vx = x2 - x1;
    const vy = y2 - y1;
    const len2 = vx * vx + vy * vy || 1e-6;
    for (let py = minY; py <= maxY; py++) {
      const wy = py + 0.5 - y1;
      for (let px = minX; px <= maxX; px++) {
        const wx = px + 0.5 - x1;
        const t = clamp((wx * vx + wy * vy) / len2, 0, 1);
        const dx = wx - vx * t;
        const dy = wy - vy * t;
        const d = Math.hypot(dx, dy) - halfT;
        const cov = clamp(0.5 - d, 0, 1) * alpha;
        if (cov > 0.002) {
          if (additive) this.add(px, py, col[0], col[1], col[2], cov);
          else this.blend(px, py, col[0], col[1], col[2], cov);
        }
      }
    }
  }

  fillPolygon(pts, colFn, alpha = 1, additive = false) {
    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
    for (const [x, y] of pts) {
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
    const x0 = Math.max(0, Math.floor(minX - 1));
    const x1 = Math.min(this.w - 1, Math.ceil(maxX + 1));
    const y0 = Math.max(0, Math.floor(minY - 1));
    const y1 = Math.min(this.h - 1, Math.ceil(maxY + 1));
    const isFn = typeof colFn === "function";
    const n = pts.length;
    for (let py = y0; py <= y1; py++) {
      const y = py + 0.5;
      for (let px = x0; px <= x1; px++) {
        const x = px + 0.5;
        let inside = false;
        let minDist2 = Infinity;
        for (let i = 0, j = n - 1; i < n; j = i++) {
          const xi = pts[i][0], yi = pts[i][1];
          const xj = pts[j][0], yj = pts[j][1];
          if (((yi > y) !== (yj > y)) && (x < ((xj - xi) * (y - yi)) / (yj - yi) + xi)) {
            inside = !inside;
          }
          const ex = xj - xi, ey = yj - yi;
          const el2 = ex * ex + ey * ey || 1e-6;
          const t = clamp(((x - xi) * ex + (y - yi) * ey) / el2, 0, 1);
          const dx = x - (xi + ex * t);
          const dy = y - (yi + ey * t);
          const d2 = dx * dx + dy * dy;
          if (d2 < minDist2) minDist2 = d2;
        }
        const sd = inside ? -Math.sqrt(minDist2) : Math.sqrt(minDist2);
        const cov = clamp(0.5 - sd, 0, 1) * alpha;
        if (cov > 0.002) {
          const col = isFn ? colFn(x, y) : colFn;
          if (additive) this.add(px, py, col[0], col[1], col[2], cov);
          else this.blend(px, py, col[0], col[1], col[2], cov);
        }
      }
    }
  }

  strokePolygon(pts, thickness, col, alpha = 1, closed = true, additive = false) {
    const count = closed ? pts.length : pts.length - 1;
    for (let i = 0; i < count; i++) {
      const a = pts[i];
      const b = pts[(i + 1) % pts.length];
      this.drawLine(a[0], a[1], b[0], b[1], thickness, col, alpha, additive);
    }
  }
}

// ---------------------------------------------------------------------------
// 1. HERO BANNER: T_UI_HeliosArc_HeroBanner.png (1920 x 540)
// ---------------------------------------------------------------------------
function generateHeroBanner() {
  const W = 1920;
  const H = 540;
  const c = new Canvas(W, H, [5, 11, 18, 255]);
  const rng = makeRng(20261216);

  // Deep space gradient + subtle cosmic teal/blue nebula dust
  for (let y = 0; y < H; y++) {
    const ty = y / H;
    for (let x = 0; x < W; x++) {
      const tx = x / W;
      const neb1 = fbm2D(tx * 4.2 + 1.3, ty * 2.1 + 0.7, 101, 4);
      const neb2 = fbm2D(tx * 8.5 + 4.1, ty * 4.5 + 2.2, 211, 3);
      const dust = Math.pow(clamp((neb1 - 0.38) * 1.9, 0, 1), 1.6);
      const wisp = Math.pow(clamp((neb2 - 0.45) * 1.8, 0, 1), 2.0);
      const r = 4 + ty * 7 + dust * 10 + wisp * 8;
      const g = 9 + ty * 16 + dust * 26 + wisp * 18;
      const b = 17 + ty * 26 + dust * 42 + wisp * 28;
      const idx = (y * W + x) * 4;
      c.data[idx] = r;
      c.data[idx + 1] = g;
      c.data[idx + 2] = b;
      c.data[idx + 3] = 255;
    }
  }

  // Soft distant nebula glows
  c.drawEllipticalGlow(520, 210, 460, 210, [24, 96, 110], 0.14, 2.2);
  c.drawEllipticalGlow(1380, 165, 520, 200, [30, 74, 130], 0.18, 2.2);
  c.drawEllipticalGlow(1640, 320, 360, 180, [110, 56, 42], 0.09, 2.4);

  // Crisp multi-layered starfield
  for (let i = 0; i < 950; i++) {
    const sx = rng() * W;
    const sy = rng() * H * 0.92;
    const mag = rng();
    const bright = 0.22 + Math.pow(mag, 3.2) * 0.78;
    const tintPick = rng();
    let col = [210, 232, 255];
    if (tintPick < 0.22) col = [165, 220, 255];
    else if (tintPick < 0.36) col = [255, 238, 205];
    else if (tintPick < 0.45) col = [160, 245, 225];
    const rad = mag > 0.965 ? 1.55 : mag > 0.88 ? 1.0 : 0.58;
    c.fillCircle(sx, sy, rad, col, bright, true);
    if (mag > 0.972) {
      c.drawRadialGlow(sx, sy, 8 + mag * 10, col, 0.28, 2.4);
    }
  }

  // Curved planetary horizon limb across lower-center to lower-right
  const pCx = 1140;
  const pCy = 2310;
  const pR = 1915;
  for (let y = 260; y < H; y++) {
    const dy = y + 0.5 - pCy;
    for (let x = 0; x < W; x++) {
      const dx = x + 0.5 - pCx;
      const dist = Math.hypot(dx, dy);
      const delta = dist - pR; // > 0 above horizon, < 0 on planet body
      const idx = (y * W + x) * 4;
      const sunAngle = clamp(1 - Math.abs(x - 1340) / 860, 0.15, 1.0);
      if (delta < 0) {
        // Dark planet nightside with subtle atmospheric limb & cloud banding
        const depth = clamp(-delta / 130, 0, 1);
        const cloud = fbm2D(x * 0.008, y * 0.018, 709, 4);
        const limbLight = Math.exp(delta / 22) * sunAngle;
        const baseR = 4 + limbLight * 42 + cloud * 5 * (1 - depth);
        const baseG = 11 + limbLight * 108 + cloud * 12 * (1 - depth);
        const baseB = 22 + limbLight * 162 + cloud * 22 * (1 - depth);
        c.data[idx] = clampByte(baseR);
        c.data[idx + 1] = clampByte(baseG);
        c.data[idx + 2] = clampByte(baseB);
      } else if (delta < 130) {
        // Atmospheric scattering glow halo above horizon
        const thinRim = Math.exp(-Math.pow(delta / 4.2, 1.45)) * sunAngle;
        const midGlow = Math.exp(-delta / 24) * (0.45 + 0.55 * sunAngle);
        const farHaze = Math.exp(-delta / 75) * 0.32 * sunAngle;
        const addR = thinRim * 150 + midGlow * 30 + farHaze * 10;
        const addG = thinRim * 235 + midGlow * 125 + farHaze * 55;
        const addB = thinRim * 255 + midGlow * 195 + farHaze * 105;
        c.data[idx] = clampByte(c.data[idx] + addR);
        c.data[idx + 1] = clampByte(c.data[idx + 1] + addG);
        c.data[idx + 2] = clampByte(c.data[idx + 2] + addB);
      }
    }
  }
  // Orbital sunrise glint along the upper-right planetary limb
  c.drawEllipticalGlow(1360, 395, 290, 42, [120, 225, 255], 0.35, 2.2);
  c.drawEllipticalGlow(1390, 398, 120, 16, [225, 250, 255], 0.45, 2.0);

  // -------------------------------------------------------------------------
  // HELIOS ARC GENERATION COLONY SHIP (3/4 dramatic silhouette & hull detail)
  // Ship axis gently angles upward left->right: yAxis(x) = 286 - (x - 900) * 0.032
  // -------------------------------------------------------------------------
  const yAxis = (x) => 286 - (x - 900) * 0.032;

  // Helper to draw back or front half of the huge rotating Hydroponics Centrifuge Ring
  const ringCx = 560;
  const ringCy = yAxis(ringCx) - 4;
  const ringRx = 112;
  const ringRy = 202;
  const ringTilt = -0.19; // radians
  const cosT = Math.cos(ringTilt);
  const sinT = Math.sin(ringTilt);

  function ringPoint(theta, radScale = 1.0, axialShift = 0) {
    const lx = Math.cos(theta) * ringRx * radScale;
    const ly = Math.sin(theta) * ringRy * radScale;
    const rx = lx * cosT - ly * sinT + ringCx + axialShift;
    const ry = lx * sinT + ly * cosT + ringCy - axialShift * 0.032;
    return [rx, ry];
  }

  function drawCentrifugeHalf(isFront) {
    // theta in [-PI/2, PI/2] -> cos(theta) >= 0 (right/aft-facing side); let's make LEFT half in front!
    // In 3/4 view looking slightly from bow-starboard, the front-closest arc is theta in [PI/2, 3PI/2] (left side)
    // Wait: making the LEFT/NEAR arc overlap in front of the forward spine looks super dramatic!
    const steps = 160;
    const tStart = isFront ? Math.PI * 0.52 : -Math.PI * 0.48;
    const tEnd = isFront ? Math.PI * 1.48 : Math.PI * 0.52;

    // Spokes connecting hub to ring
    const spokeAngles = isFront
      ? [Math.PI * 0.68, Math.PI * 1.0, Math.PI * 1.32]
      : [-Math.PI * 0.32, 0.0, Math.PI * 0.32];
    for (const ang of spokeAngles) {
      const pIn = ringPoint(ang, 0.16, 0);
      const pOut = ringPoint(ang, 0.87, 0);
      // Dark spoke structural beam
      c.drawLine(pIn[0], pIn[1], pOut[0], pOut[1], isFront ? 13 : 9, isFront ? [24, 38, 52] : [14, 24, 35], 1.0);
      // Specular top bevel
      c.drawLine(pIn[0], pIn[1] - 3, pOut[0], pOut[1] - 3, 2.2, isFront ? [95, 148, 185] : [48, 84, 110], 0.85);
      // Subtle emerald transit strip along spoke
      c.drawLine(pIn[0], pIn[1] + 1, pOut[0], pOut[1] + 1, 1.8, [52, 211, 153], isFront ? 0.55 : 0.35, true);
    }

    // Ring cylindrical drum thickness & faceted armor band
    for (let i = 0; i < steps; i++) {
      const a0 = lerp(tStart, tEnd, i / steps);
      const a1 = lerp(tStart, tEnd, (i + 1) / steps);
      const aMid = (a0 + a1) * 0.5;
      const topLight = clamp(0.45 - Math.sin(aMid) * 0.55, 0.08, 1.0);
      const frontShade = isFront ? 1.0 : 0.58;

      // Outer structural shell band
      const p0o = ringPoint(a0, 1.05, -14);
      const p1o = ringPoint(a1, 1.05, -14);
      const p1i = ringPoint(a1, 0.83, 18);
      const p0i = ringPoint(a0, 0.83, 18);

      const baseR = (18 + topLight * 34) * frontShade;
      const baseG = (30 + topLight * 52) * frontShade;
      const baseB = (44 + topLight * 66) * frontShade;
      c.fillPolygon([p0o, p1o, p1i, p0i], [baseR, baseG, baseB], 1.0);

      // Emerald conservatory viewport band recessed along the ring circumference
      const segPhase = Math.sin(aMid * 18);
      if (segPhase > -0.45) {
        const w0o = ringPoint(a0, 0.99, -5);
        const w1o = ringPoint(a1, 0.99, -5);
        const w1i = ringPoint(a1, 0.89, 8);
        const w0i = ringPoint(a0, 0.89, 8);
        const glowAmt = (0.55 + 0.45 * topLight) * (isFront ? 1.0 : 0.65);
        // Bioluminescent emerald greenery interior
        c.fillPolygon(
          [w0o, w1o, w1i, w0i],
          [35 * glowAmt, 195 * glowAmt + 35, 138 * glowAmt + 25],
          isFront ? 0.92 : 0.72
        );
        // Bright botanical canopy core streak
        const m0 = ringPoint(a0, 0.94, 1);
        const m1 = ringPoint(a1, 0.94, 1);
        c.drawLine(m0[0], m0[1], m1[0], m1[1], isFront ? 3.2 : 2.0, [145, 255, 212], isFront ? 0.55 : 0.3, true);
      }

      // Armored rib dividers every 10 segments
      if (i % 9 === 0) {
        const r0 = ringPoint(a0, 1.06, -15);
        const r1 = ringPoint(a0, 0.82, 19);
        c.drawLine(r0[0], r0[1], r1[0], r1[1], isFront ? 3.0 : 2.0, [15, 24, 34], 0.95);
      }
    }

    // Crisp rim highlight along outer and inner lips of the ring
    const outerPts = [];
    const innerPts = [];
    for (let i = 0; i <= 60; i++) {
      const a = lerp(tStart, tEnd, i / 60);
      outerPts.push(ringPoint(a, 1.055, -14));
      innerPts.push(ringPoint(a, 0.83, 18));
    }
    c.strokePolygon(outerPts, isFront ? 2.4 : 1.5, isFront ? [130, 195, 230] : [55, 95, 125], 0.8, false);
    c.strokePolygon(innerPts, isFront ? 1.8 : 1.2, [52, 211, 153], isFront ? 0.55 : 0.25, false, true);
  }

  // 1) Draw BACK half of the centrifuge ring first
  drawCentrifugeHalf(false);
  c.drawEllipticalGlow(ringCx + 35, ringCy, 145, 215, [40, 200, 145], 0.14, 2.2);

  // 2) Forward Bow Prow & Sensor Array (left of the ring: X=215..520)
  {
    const bx0 = 230, bx1 = 525;
    const by0 = yAxis(bx0), by1 = yAxis(bx1);
    // Long forward antenna/sensor needle
    c.drawLine(175, by0 + 2, 280, by0 + 2, 2.2, [110, 152, 185], 0.9);
    c.drawLine(205, by0 - 12, 295, by0 - 8, 1.5, [85, 128, 160], 0.75);
    c.fillCircle(175, by0 + 2, 2.5, [56, 189, 248], 0.95, true);
    c.drawRadialGlow(175, by0 + 2, 14, [56, 189, 248], 0.45, 2.2);

    // Chamfered forward prow hull
    const prowHull = [
      [255, by0 - 12],
      [345, by0 - 26],
      [525, by1 - 32],
      [525, by1 + 30],
      [345, by0 + 25],
      [255, by0 + 13],
    ];
    c.fillPolygon(prowHull, (x, y) => {
      const cy = yAxis(x);
      const t = clamp((y - (cy - 30)) / 60, 0, 1);
      const panel = (Math.floor(x / 28) % 2) * 8;
      return [
        lerp(66, 16, t) + panel,
        lerp(96, 26, t) + panel,
        lerp(124, 38, t) + panel,
      ];
    });
    c.strokePolygon(prowHull, 1.5, [110, 165, 205], 0.65);

    // Forward docking bay slit & emerald navigation beacons
    c.fillRect(360, by0 - 6, 130, 8, [12, 22, 32], 0.95);
    for (let x = 372; x < 485; x += 18) {
      c.fillRect(x, by0 - 4, 8, 3, [52, 211, 153], 0.85);
    }
  }

  // 3) Main Armored Central Spine & Industrial Trusses (X=515..1340)
  {
    const xL = 515, xR = 1330;
    const yL = yAxis(xL), yR = yAxis(xR);

    // Dorsal & Ventral structural radiator fins behind spine
    for (const fx of [720, 810, 900, 1140, 1220]) {
      const fy = yAxis(fx);
      const topFin = [[fx - 18, fy - 42], [fx + 14, fy - 86], [fx + 32, fy - 84], [fx + 12, fy - 40]];
      c.fillPolygon(topFin, [24, 38, 54], 0.95);
      c.strokePolygon(topFin, 1.2, [82, 130, 168], 0.55);
      const botFin = [[fx - 16, fy + 40], [fx + 8, fy + 76], [fx + 24, fy + 74], [fx + 10, fy + 38]];
      c.fillPolygon(botFin, [14, 24, 36], 0.95);
    }

    // Core dark hull fuselage
    const spinePoly = [
      [xL, yL - 36],
      [760, yAxis(760) - 42],
      [940, yAxis(940) - 52],
      [1210, yAxis(1210) - 54],
      [xR, yR - 46],
      [xR, yR + 46],
      [1210, yAxis(1210) + 52],
      [940, yAxis(940) + 46],
      [760, yAxis(760) + 40],
      [xL, yL + 36],
    ];
    c.fillPolygon(spinePoly, (x, y) => {
      const cy = yAxis(x);
      const t = clamp((y - (cy - 52)) / 104, 0, 1);
      const sec = Math.floor(x / 54);
      const plate = ((sec * 17) % 13) - 6;
      // Subtle shift from emerald-slate forward -> steel-blue midship -> crimson-steel aft
      const aftMix = smoothstep(1060, 1320, x);
      const midMix = smoothstep(780, 1020, x) * (1 - aftMix);
      const topR = 72 + midMix * 16 + aftMix * 36 + plate;
      const topG = 104 + midMix * 14 - aftMix * 24 + plate;
      const topB = 132 + midMix * 34 - aftMix * 22 + plate;
      const botR = 14 + aftMix * 14;
      const botG = 22 - aftMix * 4;
      const botB = 34 - aftMix * 6;
      return [lerp(topR, botR, Math.pow(t, 0.85)), lerp(topG, botG, Math.pow(t, 0.85)), lerp(topB, botB, Math.pow(t, 0.85))];
    });

    // Recessed exposed structural truss bay (X=640..910)
    for (let tx = 655; tx <= 890; tx += 36) {
      const ty = yAxis(tx);
      c.fillRect(tx, ty - 18, 28, 36, [9, 17, 26], 0.95);
      c.drawLine(tx, ty - 18, tx + 28, ty + 18, 2.0, [48, 76, 100], 0.85);
      c.drawLine(tx + 28, ty - 18, tx, ty + 18, 2.0, [34, 56, 76], 0.85);
      c.strokeRoundedRect(tx, ty - 18, 28, 36, 2, 1.3, [76, 118, 152], 0.65);
    }

    // Panel ribs & heavy bulkhead collars along the spine
    for (let bx = 560; bx <= 1310; bx += 62) {
      const by = yAxis(bx);
      const hh = bx > 930 ? 50 : 40;
      c.drawLine(bx, by - hh, bx, by + hh, 3.0, [12, 20, 30], 0.8);
      c.drawLine(bx + 2, by - hh, bx + 2, by + hh * 0.4, 1.4, [118, 172, 212], 0.55);
    }

    // Midship Citadel / Command Terrace Superstructure (X=935..1245)
    const citadelTop = [
      [950, yAxis(950) - 48],
      [1015, yAxis(1015) - 78],
      [1185, yAxis(1185) - 82],
      [1245, yAxis(1245) - 52],
    ];
    c.fillPolygon(citadelTop, (x, y) => {
      const cy = yAxis(x);
      const t = clamp((y - (cy - 82)) / 36, 0, 1);
      return [lerp(88, 38, t), lerp(124, 62, t), lerp(164, 92, t)];
    });
    c.strokePolygon(citadelTop, 1.6, [152, 212, 248], 0.7);

    // Command mast & sensor tower atop citadel
    const mastX = 1135, mastY = yAxis(1135) - 82;
    c.drawLine(mastX, mastY, mastX + 4, mastY - 38, 3.2, [68, 102, 134], 0.95);
    c.drawLine(mastX - 16, mastY - 22, mastX + 22, mastY - 22, 1.8, [105, 152, 188], 0.85);
    c.fillCircle(mastX + 4, mastY - 39, 2.5, [255, 138, 61], 1.0, true);
    c.drawRadialGlow(mastX + 4, mastY - 39, 14, [255, 110, 60], 0.5, 2.2);

    // Illuminated hab & deck viewport strips (tiny crisp sci-fi lights!)
    for (let x = 955; x <= 1225; x += 11) {
      const y = yAxis(x);
      if ((x % 33) !== 0) {
        c.fillRect(x, y - 62, 6, 2.5, [150, 224, 255], 0.88);
      }
      if ((x % 22) !== 0) {
        c.fillRect(x, y - 22, 5, 2.2, [195, 236, 255], 0.72);
        c.fillRect(x, y + 12, 5, 2.0, [110, 190, 235], 0.55);
      }
    }
    // Forward green spine running lights
    for (let x = 665; x <= 905; x += 24) {
      const y = yAxis(x);
      c.fillRect(x, y - 31, 9, 2.4, [52, 211, 153], 0.82);
    }

    // Top specular rim along entire hull dorsal ridge
    c.drawLine(xL, yL - 36, 760, yAxis(760) - 42, 2.0, [145, 210, 245], 0.75, true);
    c.drawLine(760, yAxis(760) - 42, 950, yAxis(950) - 52, 2.0, [150, 215, 250], 0.75, true);
    c.drawLine(1015, yAxis(1015) - 78, 1185, yAxis(1185) - 82, 2.4, [185, 235, 255], 0.85, true);
  }

  // 4) Aft Reactor Core & Propulsion Modules (X=1295..1645)
  {
    const rxStart = 1295;
    const rxEnd = 1565;
    const ryMid = yAxis(1430);

    // Armored crimson-steel aft containment shrouds (upper & lower nacelles + central reactor drum)
    const upperNacelle = [
      [1300, yAxis(1300) - 56],
      [1495, yAxis(1495) - 62],
      [1555, yAxis(1555) - 48],
      [1555, yAxis(1555) - 22],
      [1300, yAxis(1300) - 22],
    ];
    const lowerNacelle = [
      [1300, yAxis(1300) + 22],
      [1555, yAxis(1555) + 22],
      [1555, yAxis(1555) + 48],
      [1495, yAxis(1495) + 60],
      [1300, yAxis(1300) + 54],
    ];
    const shadeAft = (x, y) => {
      const cy = yAxis(x);
      const t = clamp((y - (cy - 62)) / 124, 0, 1);
      const band = (Math.floor(x / 32) % 2) * 8;
      return [
        lerp(104, 28, t) + band,
        lerp(48, 14, t) + band * 0.4,
        lerp(56, 20, t) + band * 0.5,
      ];
    };
    c.fillPolygon(upperNacelle, shadeAft);
    c.fillPolygon(lowerNacelle, shadeAft);
    c.strokePolygon(upperNacelle, 1.5, [224, 98, 98], 0.55);
    c.strokePolygon(lowerNacelle, 1.3, [140, 56, 62], 0.45);

    // Central cylindrical fusion reactor core housing
    c.fillRoundedRect(rxStart, ryMid - 28, 250, 56, 10, [34, 20, 26], 1.0);

    // Glowing amber-orange fusion containment rings (the iconic Helios Arc aft reactor glow!)
    const ringXs = [1342, 1384, 1426, 1468, 1510];
    for (const gx of ringXs) {
      const gy = yAxis(gx);
      c.drawEllipticalGlow(gx, gy, 34, 42, [255, 118, 42], 0.48, 2.1);
      c.fillRoundedRect(gx - 7, gy - 23, 14, 46, 5, [255, 148, 56], 0.95);
      c.fillRoundedRect(gx - 3, gy - 19, 6, 38, 3, [255, 232, 175], 0.95);
    }
    // Overall warm reactor aura bathing the aft hull
    c.drawEllipticalGlow(1430, ryMid, 165, 88, [255, 116, 48], 0.32, 2.2);

    // Aft main drive engine bells & ionized plasma plumes
    const nozzles = [
      [1558, yAxis(1558) - 34, 16],
      [1568, yAxis(1568), 22],
      [1558, yAxis(1558) + 34, 16],
    ];
    for (const [nx, ny, nr] of nozzles) {
      const bell = [
        [nx - 14, ny - nr * 0.75],
        [nx + 18, ny - nr],
        [nx + 18, ny + nr],
        [nx - 14, ny + nr * 0.75],
      ];
      c.fillPolygon(bell, [28, 36, 48], 1.0);
      c.strokePolygon(bell, 1.3, [120, 155, 185], 0.6);
      // Thruster plasma plume extending right
      c.drawEllipticalGlow(nx + 42, ny, 78, nr * 1.15, [64, 192, 255], 0.45, 2.0);
      c.drawEllipticalGlow(nx + 24, ny, 28, nr * 0.72, [255, 185, 110], 0.55, 1.8);
      c.fillCircle(nx + 17, ny, nr * 0.52, [235, 250, 255], 0.9, true);
    }
  }

  // 5) Draw FRONT half of the centrifuge ring overlapping the central spine!
  drawCentrifugeHalf(true);
  // Central rotating hub collar
  c.fillCircle(ringCx, ringCy, 32, [26, 42, 58], 1.0);
  c.strokeCircle(ringCx, ringCy, 32, 2.4, [118, 178, 214], 0.85);
  c.strokeCircle(ringCx, ringCy, 20, 2.2, [52, 211, 153], 0.7, true);
  c.fillCircle(ringCx, ringCy, 11, [14, 24, 36], 1.0);
  // Emerald ambient spill from the front centrifuge ring
  c.drawEllipticalGlow(ringCx - 55, ringCy, 145, 215, [52, 211, 153], 0.16, 2.3);

  // 6) Atmospheric Edge Vignette (left, right, bottom & top thin edge) so HUD text pops
  for (let y = 0; y < H; y++) {
    const topFade = smoothstep(0, 55, y);
    const botFade = 1 - smoothstep(H - 135, H, y) * 0.86;
    for (let x = 0; x < W; x++) {
      const leftFade = 0.22 + 0.78 * smoothstep(0, 320, x);
      const rightFade = 0.28 + 0.72 * (1 - smoothstep(W - 280, W, x));
      const mult = (0.35 + 0.65 * topFade) * botFade * leftFade * rightFade;
      const idx = (y * W + x) * 4;
      // Blend smoothly toward #050B12 (5, 11, 18)
      c.data[idx] = lerp(5, c.data[idx], mult);
      c.data[idx + 1] = lerp(11, c.data[idx + 1], mult);
      c.data[idx + 2] = lerp(18, c.data[idx + 2], mult);
    }
  }

  return writePng("T_UI_HeliosArc_HeroBanner.png", W, H, c.data);
}

// ---------------------------------------------------------------------------
// 2. SHIP SCHEMATIC: T_UI_HeliosArc_ShipSchematic.png (1600 x 760)
// Exact 1-to-1 alignment with the 12 normalized node coordinates
// ---------------------------------------------------------------------------
function generateShipSchematic() {
  const W = 1600;
  const H = 760;
  const c = new Canvas(W, H, [6, 13, 22, 255]);

  // Normalized sector nodes (shared 1-to-1 with C++ ui-helios-arc-cpp)
  const NODES = {
    agronomy:     { nx: 0.11, ny: 0.50, col: [86, 136, 199] },
    hydroponics:  { nx: 0.22, ny: 0.24, col: [52, 211, 153] },
    maintenance:  { nx: 0.42, ny: 0.23, col: [52, 211, 153] },
    transit:      { nx: 0.40, ny: 0.49, col: [52, 211, 153] },
    reclamation:  { nx: 0.42, ny: 0.74, col: [52, 211, 153] },
    hab:          { nx: 0.59, ny: 0.26, col: [86, 136, 199] },
    medbay:       { nx: 0.59, ny: 0.49, col: [56, 189, 248] },
    cargo:        { nx: 0.59, ny: 0.73, col: [86, 136, 199] },
    security:     { nx: 0.74, ny: 0.21, col: [224, 82, 82] },
    command:      { nx: 0.88, ny: 0.24, col: [224, 82, 82] },
    reactor:      { nx: 0.86, ny: 0.49, col: [255, 138, 61] },
    cryo:         { nx: 0.86, ny: 0.74, col: [56, 189, 248] },
  };
  const pt = (key) => [NODES[key].nx * W, NODES[key].ny * H];

  // Background deep navy-teal radial gradient
  for (let y = 0; y < H; y++) {
    const dy = (y - H * 0.49) / (H * 0.65);
    for (let x = 0; x < W; x++) {
      const dx = (x - W * 0.50) / (W * 0.62);
      const r2 = Math.min(1, dx * dx + dy * dy);
      const idx = (y * W + x) * 4;
      c.data[idx] = lerp(13, 5, r2);
      c.data[idx + 1] = lerp(27, 11, r2);
      c.data[idx + 2] = lerp(42, 18, r2);
      c.data[idx + 3] = 255;
    }
  }

  // Subtle technical blueprint grid
  for (let x = 0; x < W; x += 20) {
    const major = x % 80 === 0;
    const alpha = major ? 0.09 : 0.032;
    for (let y = 0; y < H; y++) {
      c.add(x, y, 56, 150, 210, alpha);
    }
  }
  for (let y = 0; y < H; y += 20) {
    const major = y % 80 === 0;
    const alpha = major ? 0.09 : 0.032;
    for (let x = 0; x < W; x++) {
      c.add(x, y, 56, 150, 210, alpha);
    }
  }
  // Subtle blueprint registration crosshairs at major intersections
  for (let x = 80; x < W; x += 160) {
    for (let y = 80; y < H; y += 160) {
      c.drawLine(x - 4, y, x + 4, y, 1.0, [90, 180, 230], 0.14, true);
      c.drawLine(x, y - 4, x, y + 4, 1.0, [90, 180, 230], 0.14, true);
    }
  }

  // Zone atmospheric under-glows
  const hubX = 0.20 * W; // 320
  const hubY = 0.48 * H; // 364.8
  const rOuter = 0.39 * H; // 296.4
  const rInner = 0.16 * H; // 121.6
  c.drawRadialGlow(hubX + 20, hubY - 40, 310, [34, 195, 145], 0.12, 2.0);
  c.drawRadialGlow(hubX - 110, hubY + 10, 200, [56, 136, 210], 0.12, 2.0);
  c.drawEllipticalGlow(0.42 * W, 0.49 * H, 220, 260, [42, 190, 140], 0.10, 2.2);
  c.drawEllipticalGlow(0.59 * W, 0.49 * H, 190, 260, [64, 136, 215], 0.11, 2.2);
  c.drawEllipticalGlow(0.82 * W, 0.49 * H, 260, 290, [220, 74, 74], 0.12, 2.2);

  // -------------------------------------------------------------------------
  // SECTION 1: LEFT ROTATING CENTRIFUGE RING (hub at (0.20, 0.48), R = 0.39*H)
  // -------------------------------------------------------------------------
  // Outer protective structural ring shadow & silhouette
  c.fillCircle(hubX, hubY, rOuter + 6, [10, 22, 34], 0.92);
  c.strokeCircle(hubX, hubY, rOuter + 5, 2.2, [68, 122, 160], 0.55);

  // Render ring cutaway bays pixel-precisely around the annulus
  const ringMinX = Math.max(0, Math.floor(hubX - rOuter - 2));
  const ringMaxX = Math.min(W - 1, Math.ceil(hubX + rOuter + 2));
  const ringMinY = Math.max(0, Math.floor(hubY - rOuter - 2));
  const ringMaxY = Math.min(H - 1, Math.ceil(hubY + rOuter + 2));

  for (let py = ringMinY; py <= ringMaxY; py++) {
    const dy = py + 0.5 - hubY;
    for (let px = ringMinX; px <= ringMaxX; px++) {
      const dx = px + 0.5 - hubX;
      const dist = Math.hypot(dx, dy);
      if (dist < rInner - 2 || dist > rOuter + 2) continue;

      const outerCov = clamp(rOuter - dist + 0.5, 0, 1);
      const innerCov = clamp(dist - rInner + 0.5, 0, 1);
      const cov = outerCov * innerCov;
      if (cov <= 0.002) continue;

      // Angle: 0 = right (+X), -PI/2 = top (-Y), PI = left (-X)
      const ang = Math.atan2(dy, dx);
      // Left arc (Agronomy Vault): |ang| > 2.02 rad (~116 deg .. 244 deg)
      const isLeftVault = Math.abs(ang) > 2.02;
      // Cutout where ring joins forward spine on right side (|ang| < 0.36)
      const isSpineJunction = Math.abs(ang) < 0.36 && dist > rOuter - 38;

      const tRad = (dist - rInner) / (rOuter - rInner); // 0 inner .. 1 outer
      const wallOuter = dist > rOuter - 12 || dist < rInner + 11;
      const midCorridor = Math.abs(tRad - 0.48) < 0.075;

      // Radial bulkhead ribs every 15 degrees (PI / 12)
      const sectorStep = Math.PI / 12;
      const sectorFrac = Math.abs((((ang + Math.PI * 2) % sectorStep) / sectorStep) - 0.5);
      const isRib = sectorFrac > 0.455 && !midCorridor;

      // Concentric hydroponics tray grooves or vault cell lines
      const trayBand = Math.sin(tRad * Math.PI * 10) > 0.25 && !wallOuter && !midCorridor && !isRib;

      let r, g, b;
      if (wallOuter || isRib) {
        if (isLeftVault) {
          r = 34; g = 60; b = 90;
        } else {
          r = 28; g = 66; b = 58;
        }
      } else if (midCorridor) {
        // Luminous circular transit ring walkway
        if (isLeftVault) {
          r = 44; g = 92; b = 140;
        } else {
          r = 36; g = 112; b = 88;
        }
      } else if (isLeftVault) {
        // Steel-blue cryo/seed Agronomy Vault cutaway bays
        r = trayBand ? 28 : 19;
        g = trayBand ? 56 : 38;
        b = trayBand ? 88 : 64;
      } else {
        // Lush emerald Hydroponics agricultural bays
        const topBoost = smoothstep(0.6, -1.0, Math.sin(ang));
        r = trayBand ? (26 + topBoost * 16) : 16;
        g = trayBand ? (108 + topBoost * 58) : (48 + topBoost * 18);
        b = trayBand ? (78 + topBoost * 34) : (42 + topBoost * 14);
      }

      if (isSpineJunction) {
        r = lerp(r, 32, 0.5);
        g = lerp(g, 82, 0.5);
        b = lerp(b, 68, 0.5);
      }

      c.blend(px, py, r, g, b, cov * 0.96);
    }
  }

  // Crisp glowing ring border outlines & spoke struts
  c.strokeCircle(hubX, hubY, rOuter, 2.6, [82, 185, 165], 0.72);
  c.strokeCircle(hubX, hubY, rInner, 2.2, [76, 155, 175], 0.65);
  c.strokeCircle(hubX, hubY, (rOuter + rInner) * 0.5, 1.3, [100, 225, 195], 0.35, true);

  // 6 heavy radial spokes connecting central hub to the ring
  for (let k = 0; k < 6; k++) {
    const ang = (k * Math.PI) / 3;
    const x1 = hubX + Math.cos(ang) * 46;
    const y1 = hubY + Math.sin(ang) * 46;
    const x2 = hubX + Math.cos(ang) * (rInner + 6);
    const y2 = hubY + Math.sin(ang) * (rInner + 6);
    c.drawLine(x1, y1, x2, y2, 16, [18, 34, 48], 0.98);
    c.drawLine(x1, y1, x2, y2, 12, [28, 52, 70], 0.95);
    c.drawLine(x1, y1, x2, y2, 2.0, [52, 211, 153], 0.45, true);
  }
  // Central rotating hub docking core
  c.fillCircle(hubX, hubY, 52, [18, 34, 50], 1.0);
  c.strokeCircle(hubX, hubY, 52, 2.4, [95, 165, 200], 0.8);
  c.strokeCircle(hubX, hubY, 34, 1.8, [52, 211, 153], 0.65, true);
  c.fillCircle(hubX, hubY, 18, [10, 20, 32], 1.0);
  c.strokeCircle(hubX, hubY, 18, 1.6, [56, 189, 248], 0.75, true);

  // -------------------------------------------------------------------------
  // SECTION 2: FORWARD GREEN SPINE HULL (X ≈ 33%..53% -> 510..850)
  // Houses Maintenance Bay (0.42, 0.23), Transit Concourse (0.40, 0.49), Reclamation (0.42, 0.74)
  // -------------------------------------------------------------------------
  // Docking collar bridge connecting ring hub to forward spine
  const ringBridge = [
    [hubX + 46, hubY - 46],
    [548, 315],
    [548, 430],
    [hubX + 46, hubY + 46],
  ];
  c.fillPolygon(ringBridge, [18, 44, 46], 0.96);
  c.strokePolygon(ringBridge, 2.0, [52, 211, 153], 0.55);

  const forwardOuter = [
    [530, 188],
    [592, 114],
    [844, 114],
    [844, 636],
    [592, 636],
    [530, 560],
    [546, 440],
    [546, 310],
  ];
  c.fillPolygon(forwardOuter, (x, y) => {
    const t = Math.abs(y - 375) / 260;
    return [lerp(18, 13, t), lerp(52, 34, t), lerp(48, 36, t)];
  });
  c.strokePolygon(forwardOuter, 2.8, [52, 211, 153], 0.78);

  // Cutaway interior rooms inside forward green spine
  const fwdBays = [
    // Maintenance Bay (upper, around 672, 175)
    { x: 598, y: 128, w: 230, h: 122, fill: [18, 62, 54], border: [52, 211, 153] },
    // Transit Concourse (center, around 640, 372)
    { x: 558, y: 294, w: 272, h: 156, fill: [20, 68, 62], border: [64, 224, 170] },
    // Reclamation Plant (lower, around 672, 562)
    { x: 598, y: 500, w: 230, h: 122, fill: [18, 58, 50], border: [52, 211, 153] },
  ];
  for (const bay of fwdBays) {
    c.fillRoundedRect(bay.x, bay.y, bay.w, bay.h, 8, bay.fill, 0.94);
    c.strokeRoundedRect(bay.x, bay.y, bay.w, bay.h, 8, 1.8, bay.border, 0.65);
    // Internal architectural bulkhead ribbing & machinery racks
    for (let rx = bay.x + 22; rx < bay.x + bay.w - 16; rx += 26) {
      c.drawLine(rx, bay.y + 8, rx, bay.y + 24, 2.2, bay.border, 0.28);
      c.drawLine(rx, bay.y + bay.h - 24, rx, bay.y + bay.h - 8, 2.2, bay.border, 0.28);
    }
    c.fillRect(bay.x + 14, bay.y + bay.h * 0.5 - 12, bay.w - 28, 24, [13, 38, 36], 0.72);
  }
  // Vertical airlock shafts joining the three forward bays
  c.fillRect(654, 250, 36, 44, [24, 78, 68], 0.9);
  c.fillRect(654, 450, 36, 50, [24, 78, 68], 0.9);

  // -------------------------------------------------------------------------
  // SECTION 3: MIDSHIP BLUE-STEEL SUPERSTRUCTURE (X ≈ 53%..70% -> 844..1116)
  // Houses Hab Terrace (0.59, 0.26), Medbay Quarantine (0.59, 0.49), Cargo Spine (0.59, 0.73)
  // -------------------------------------------------------------------------
  const midOuter = [
    [844, 118],
    [892, 98],
    [1078, 98],
    [1116, 128],
    [1116, 622],
    [1078, 650],
    [892, 650],
    [844, 630],
  ];
  c.fillPolygon(midOuter, (x, y) => {
    const t = Math.abs(y - 375) / 275;
    return [lerp(22, 14, t), lerp(44, 28, t), lerp(70, 48, t)];
  });
  c.strokePolygon(midOuter, 2.8, [86, 136, 199], 0.85);

  const midBays = [
    // Hab Terrace (around 944, 198)
    { x: 862, y: 122, w: 234, h: 144, fill: [24, 52, 82], border: [96, 158, 224] },
    // Medbay Quarantine (around 944, 372)
    { x: 862, y: 294, w: 234, h: 156, fill: [20, 56, 88], border: [56, 189, 248] },
    // Cargo Spine (around 944, 555)
    { x: 862, y: 478, w: 234, h: 148, fill: [22, 46, 74], border: [86, 136, 199] },
  ];
  for (const bay of midBays) {
    c.fillRoundedRect(bay.x, bay.y, bay.w, bay.h, 8, bay.fill, 0.94);
    c.strokeRoundedRect(bay.x, bay.y, bay.w, bay.h, 8, 1.8, bay.border, 0.7);
    // Internal partition grid (hab rooms / med pods / cargo stacks)
    for (let rx = bay.x + 28; rx < bay.x + bay.w - 20; rx += 38) {
      c.fillRoundedRect(rx, bay.y + 12, 24, 26, 3, [15, 32, 54], 0.8);
      c.fillRoundedRect(rx, bay.y + bay.h - 38, 24, 26, 3, [15, 32, 54], 0.8);
      c.strokeRoundedRect(rx, bay.y + 12, 24, 26, 3, 1.0, bay.border, 0.32);
      c.strokeRoundedRect(rx, bay.y + bay.h - 38, 24, 26, 3, 1.0, bay.border, 0.32);
    }
  }

  // -------------------------------------------------------------------------
  // SECTION 4: AFT CRIMSON-ARMORED STERN & REACTOR CORE (X ≈ 70%..95% -> 1116..1535)
  // Reactor Core at (0.76, 0.49) -> (1216, 372)
  // Security Citadel (0.74, 0.21), Command Deck (0.88, 0.24),
  // Reactor (0.86, 0.49), Cryo Vaults (0.86, 0.74)
  // -------------------------------------------------------------------------
  const aftOuter = [
    [1116, 118],
    [1165, 86],
    [1440, 96],
    [1520, 152],
    [1536, 264],
    [1510, 318],
    [1510, 428],
    [1536, 482],
    [1520, 598],
    [1440, 654],
    [1165, 658],
    [1116, 626],
  ];
  c.fillPolygon(aftOuter, (x, y) => {
    const t = Math.abs(y - 372) / 285;
    // Slight cool cryo shift in lower-right stern quadrant
    const cryoMix = smoothstep(1250, 1420, x) * smoothstep(460, 580, y);
    const r = lerp(lerp(66, 38, t), 22, cryoMix);
    const g = lerp(lerp(28, 18, t), 46, cryoMix);
    const b = lerp(lerp(36, 26, t), 76, cryoMix);
    return [r, g, b];
  });
  c.strokePolygon(aftOuter, 2.8, [224, 82, 82], 0.85);

  // Heavy aft engine exhaust cowlings protruding right at stern (X=1508..1564)
  const aftBells = [
    [1518, 224, 42],
    [1512, 372, 58],
    [1518, 520, 42],
  ];
  for (const [bx, by, bh] of aftBells) {
    const bell = [
      [bx, by - bh * 0.65],
      [bx + 42, by - bh * 0.85],
      [bx + 42, by + bh * 0.85],
      [bx, by + bh * 0.65],
    ];
    c.fillPolygon(bell, [34, 24, 32], 0.98);
    c.strokePolygon(bell, 1.8, [224, 100, 96], 0.65);
    c.drawEllipticalGlow(bx + 48, by, 34, bh * 0.8, [255, 138, 61], 0.32, 2.0);
  }

  // Aft interior cutaway sectors
  // Security Citadel (upper-left aft around 1184, 160)
  c.fillRoundedRect(1132, 108, 152, 138, 8, [62, 24, 32], 0.95);
  c.strokeRoundedRect(1132, 108, 152, 138, 8, 1.8, [224, 82, 82], 0.78);
  // Command Deck (upper-right aft around 1408, 182)
  c.fillRoundedRect(1306, 118, 186, 148, 8, [66, 26, 36], 0.95);
  c.strokeRoundedRect(1306, 118, 186, 148, 8, 1.8, [238, 104, 104], 0.8);
  // Reactor Annulus bay (middle-right around 1376, 372)
  c.fillRoundedRect(1288, 294, 206, 156, 10, [64, 30, 22], 0.95);
  c.strokeRoundedRect(1288, 294, 206, 156, 10, 2.0, [255, 138, 61], 0.82);
  // Cryo Vaults (lower-right around 1376, 562)
  c.fillRoundedRect(1288, 480, 206, 152, 8, [18, 44, 72], 0.95);
  c.strokeRoundedRect(1288, 480, 206, 152, 8, 1.8, [56, 189, 248], 0.8);
  // Cryo stasis pod rows inside Cryo Vaults
  for (let px = 1308; px <= 1468; px += 28) {
    c.fillRoundedRect(px, 496, 16, 36, 4, [30, 92, 138], 0.75);
    c.fillRoundedRect(px, 580, 16, 36, 4, [30, 92, 138], 0.75);
  }
  // Security & Command bulkhead ribs
  for (let rx = 1148; rx <= 1268; rx += 24) {
    c.drawLine(rx, 118, rx, 138, 2.0, [224, 82, 82], 0.35);
  }
  for (let rx = 1326; rx <= 1474; rx += 28) {
    c.drawLine(rx, 128, rx, 150, 2.0, [240, 118, 118], 0.35);
  }
  // Lower-left aft armored service chamber (balances stern silhouette visually)
  c.fillRoundedRect(1132, 498, 136, 134, 8, [46, 22, 30], 0.9);
  c.strokeRoundedRect(1132, 498, 136, 134, 8, 1.5, [175, 68, 72], 0.55);

  // BLAZING ORANGE-GOLD REACTOR CORE CHAMBER at (0.76, 0.49) -> (1216, 372)
  const coreX = 0.76 * W; // 1216
  const coreY = 0.49 * H; // 372.4
  // Plasma feed conduits from core into Reactor bay (1376, 372)
  c.drawLine(coreX + 42, coreY - 20, 1485, coreY - 20, 7.0, [145, 58, 24], 0.9);
  c.drawLine(coreX + 42, coreY + 20, 1485, coreY + 20, 7.0, [145, 58, 24], 0.9);
  c.drawLine(coreX + 42, coreY - 20, 1485, coreY - 20, 2.4, [255, 195, 105], 0.85, true);
  c.drawLine(coreX + 42, coreY + 20, 1485, coreY + 20, 2.4, [255, 195, 105], 0.85, true);

  // Multi-layered reactor glow & containment rings
  c.drawRadialGlow(coreX, coreY, 155, [255, 112, 38], 0.48, 2.1);
  c.fillCircle(coreX, coreY, 62, [44, 18, 16], 0.98);
  c.strokeCircle(coreX, coreY, 62, 3.2, [235, 96, 68], 0.88);
  c.strokeCircle(coreX, coreY, 48, 3.8, [255, 142, 52], 0.95, true);
  c.strokeCircle(coreX, coreY, 34, 2.6, [255, 204, 112], 0.95, true);
  c.fillCircle(coreX, coreY, 24, [255, 154, 58], 0.96, true);
  c.fillCircle(coreX, coreY, 13, [255, 242, 205], 0.98, true);
  c.drawRadialGlow(coreX, coreY, 72, [255, 200, 110], 0.55, 1.8);

  // -------------------------------------------------------------------------
  // LUMINOUS TRANSIT CONDUITS CONNECTING ADJACENT SECTORS
  // -------------------------------------------------------------------------
  const LINKS = [
    ["agronomy", "hydroponics"],
    ["agronomy", "transit"],
    ["hydroponics", "maintenance"],
    ["hydroponics", "transit"],
    ["maintenance", "transit"],
    ["transit", "reclamation"],
    ["maintenance", "hab"],
    ["transit", "medbay"],
    ["reclamation", "cargo"],
    ["hab", "medbay"],
    ["medbay", "cargo"],
    ["hab", "security"],
    ["medbay", "reactor"],
    ["cargo", "cryo"],
    ["security", "command"],
    ["security", "reactor"],
    ["command", "reactor"],
    ["reactor", "cryo"],
  ];

  for (const [aKey, bKey] of LINKS) {
    const a = pt(aKey);
    const b = pt(bKey);
    const colA = NODES[aKey].col;
    const colB = NODES[bKey].col;
    const midCol = [
      (colA[0] + colB[0]) * 0.5,
      (colA[1] + colB[1]) * 0.5,
      (colA[2] + colB[2]) * 0.5,
    ];
    // Clean subtle glow conduit
    c.drawLine(a[0], a[1], b[0], b[1], 4.2, midCol, 0.14, true);
    c.drawLine(a[0], a[1], b[0], b[1], 1.4, midCol, 0.52, true);
  }

  // Subtle geometric node anchor reticles at each of the 12 exact normalized positions
  // (No text — C++ draws interactive badges/labels cleanly on top!)
  for (const [key, node] of Object.entries(NODES)) {
    const [nx, ny] = pt(key);
    c.drawRadialGlow(nx, ny, 34, node.col, 0.28, 2.0);
    c.strokeCircle(nx, ny, 16, 1.3, node.col, 0.55, true);
    c.strokeCircle(nx, ny, 8, 1.5, [225, 245, 255], 0.5, true);
  }

  // Subtle outer frame vignette so schematic melts cleanly into dark glass UI panel
  for (let y = 0; y < H; y++) {
    const vy = Math.min(smoothstep(0, 42, y), smoothstep(0, 42, H - 1 - y));
    for (let x = 0; x < W; x++) {
      const vx = Math.min(smoothstep(0, 42, x), smoothstep(0, 42, W - 1 - x));
      const m = 0.55 + 0.45 * (vx * vy);
      const idx = (y * W + x) * 4;
      c.data[idx] = lerp(5, c.data[idx], m);
      c.data[idx + 1] = lerp(11, c.data[idx + 1], m);
      c.data[idx + 2] = lerp(18, c.data[idx + 2], m);
    }
  }

  return writePng("T_UI_HeliosArc_ShipSchematic.png", W, H, c.data);
}

// ---------------------------------------------------------------------------
// 3. FACTION / SHIP EMBLEM: T_UI_HeliosArc_Emblem.png (128 x 128, transparent)
// ---------------------------------------------------------------------------
function generateEmblem() {
  const S = 128;
  const c = new Canvas(S, S);
  const cx = S * 0.5;
  const cy = S * 0.5;

  // Soft cyan outer emblem rim glow
  c.drawRadialGlow(cx, cy, 60, [56, 189, 248], 0.22, 2.4);

  // Outer angular octagonal shield chevron frame
  const outerOct = [];
  const innerOct = [];
  const R1 = 54, R2 = 46;
  const angles = [-90, -35, 35, 90, 145, -145].map((d) => (d * Math.PI) / 180);
  for (const a of angles) {
    outerOct.push([cx + Math.cos(a) * R1, cy + Math.sin(a) * R1]);
    innerOct.push([cx + Math.cos(a) * R2, cy + Math.sin(a) * R2]);
  }

  // Cyan outer hairline glow around shield
  c.strokePolygon(outerOct, 4.2, [56, 189, 248], 0.36, true, true);
  // Brushed silver outer metallic ring (draw thick polygon border)
  c.strokePolygon(outerOct, 3.2, [232, 244, 255], 0.96, true);
  c.strokePolygon(innerOct, 1.6, [130, 185, 220], 0.72, true);

  // Stylized Helios Centrifuge Arc (open 250-degree glowing silver-cyan arc)
  for (let y = 0; y < S; y++) {
    const dy = y + 0.5 - (cy + 3);
    for (let x = 0; x < S; x++) {
      const dx = x + 0.5 - cx;
      const r = Math.hypot(dx, dy);
      const ang = Math.atan2(dy, dx); // -PI/2 is top
      // Leave crisp notch at top (-PI/2 +- 0.52) for the central spine spear
      const dTop = Math.abs(Math.atan2(Math.sin(ang + Math.PI * 0.5), Math.cos(ang + Math.PI * 0.5)));
      if (dTop < 0.48) continue;
      const edgeFade = smoothstep(0.48, 0.58, dTop);
      const d = Math.abs(r - 27) - 3.6;
      const cov = clamp(0.5 - d, 0, 1) * edgeFade;
      if (cov > 0.002) {
        const grad = clamp(1 - (y / S) * 0.45, 0.55, 1.0);
        c.blend(x, y, 225 * grad + 25, 238 * grad + 15, 250 * grad + 5, cov);
      }
    }
  }

  // Angular forward Helios delta-spear spine piercing through center
  const spear = [
    [cx, cy - 41],
    [cx + 12, cy + 16],
    [cx + 4, cy + 9],
    [cx, cy + 34],
    [cx - 4, cy + 9],
    [cx - 12, cy + 16],
  ];
  c.fillPolygon(spear, (x, y) => {
    const side = x >= cx ? 0.92 : 1.0;
    const vert = lerp(1.0, 0.72, clamp((y - 20) / 80, 0, 1));
    return [242 * side * vert, 249 * side * vert, 255 * side * vert];
  });
  c.strokePolygon(spear, 1.2, [56, 189, 248], 0.55, true, true);

  // Horizontal wing fins crossing the arc
  const leftWing = [[cx - 38, cy + 2], [cx - 13, cy - 4], [cx - 16, cy + 6]];
  const rightWing = [[cx + 38, cy + 2], [cx + 13, cy - 4], [cx + 16, cy + 6]];
  c.fillPolygon(leftWing, [215, 235, 250], 0.95);
  c.fillPolygon(rightWing, [195, 222, 244], 0.95);

  // Radiant star/sun core at center of the Helios Arc
  c.drawRadialGlow(cx, cy - 2, 16, [56, 189, 248], 0.55, 2.0);
  c.fillCircle(cx, cy - 2, 4.5, [255, 255, 255], 0.98);

  return writePng("T_UI_HeliosArc_Emblem.png", S, S, c.data);
}

// ---------------------------------------------------------------------------
// 4. 12 PHOTOREALISTIC SECTOR INTERIOR PREVIEWS (640 x 360)
// Decoded & box-downscaled from REAL Blender PNG renders with bespoke grading
// ---------------------------------------------------------------------------
function downscaleBoxCrop(src, dstW, dstH, mode = "cover", yBias = 0.5) {
  const out = new Uint8ClampedArray(dstW * dstH * 4);
  const srcAspect = src.width / src.height;
  const dstAspect = dstW / dstH;

  let cropX = 0, cropY = 0, cropW = src.width, cropH = src.height;
  if (mode === "cover") {
    if (srcAspect > dstAspect) {
      cropW = src.height * dstAspect;
      cropX = (src.width - cropW) * 0.5;
    } else if (srcAspect < dstAspect) {
      cropH = src.width / dstAspect;
      cropY = (src.height - cropH) * yBias;
    }
  } else if (mode === "contain_pad") {
    // Letterbox-fit full overview sheet onto dark canvas (handled below)
    const scale = Math.min(dstW / src.width, dstH / src.height) * 0.94;
    const drawW = Math.round(src.width * scale);
    const drawH = Math.round(src.height * scale);
    const offX = Math.floor((dstW - drawW) * 0.5);
    const offY = Math.floor((dstH - drawH) * 0.5);
    for (let dy = 0; dy < drawH; dy++) {
      const sy0 = (dy / drawH) * src.height;
      const sy1 = ((dy + 1) / drawH) * src.height;
      const iy0 = Math.max(0, Math.floor(sy0));
      const iy1 = Math.min(src.height - 1, Math.ceil(sy1) - 1);
      for (let dx = 0; dx < drawW; dx++) {
        const sx0 = (dx / drawW) * src.width;
        const sx1 = ((dx + 1) / drawW) * src.width;
        const ix0 = Math.max(0, Math.floor(sx0));
        const ix1 = Math.min(src.width - 1, Math.ceil(sx1) - 1);
        let sr = 0, sg = 0, sb = 0, count = 0;
        for (let py = iy0; py <= iy1; py++) {
          const rowOff = py * src.width * 4;
          for (let px = ix0; px <= ix1; px++) {
            const i = rowOff + px * 4;
            sr += src.data[i];
            sg += src.data[i + 1];
            sb += src.data[i + 2];
            count++;
          }
        }
        const inv = 1 / (count || 1);
        const oIdx = ((offY + dy) * dstW + (offX + dx)) * 4;
        out[oIdx] = sr * inv;
        out[oIdx + 1] = sg * inv;
        out[oIdx + 2] = sb * inv;
        out[oIdx + 3] = 255;
      }
    }
    return out;
  }

  for (let dy = 0; dy < dstH; dy++) {
    const sy0 = cropY + (dy / dstH) * cropH;
    const sy1 = cropY + ((dy + 1) / dstH) * cropH;
    const iy0 = Math.max(0, Math.floor(sy0));
    const iy1 = Math.min(src.height - 1, Math.max(iy0, Math.ceil(sy1) - 1));
    for (let dx = 0; dx < dstW; dx++) {
      const sx0 = cropX + (dx / dstW) * cropW;
      const sx1 = cropX + ((dx + 1) / dstW) * cropW;
      const ix0 = Math.max(0, Math.floor(sx0));
      const ix1 = Math.min(src.width - 1, Math.max(ix0, Math.ceil(sx1) - 1));
      let sr = 0, sg = 0, sb = 0, count = 0;
      for (let py = iy0; py <= iy1; py++) {
        const rowOff = py * src.width * 4;
        for (let px = ix0; px <= ix1; px++) {
          const i = rowOff + px * 4;
          sr += src.data[i];
          sg += src.data[i + 1];
          sb += src.data[i + 2];
          count++;
        }
      }
      const inv = 1 / (count || 1);
      const oIdx = (dy * dstW + dx) * 4;
      out[oIdx] = sr * inv;
      out[oIdx + 1] = sg * inv;
      out[oIdx + 2] = sb * inv;
      out[oIdx + 3] = 255;
    }
  }
  return out;
}

function gradePreview(rgba, W, H, spec) {
  const {
    mult = [1, 1, 1],
    lift = [0, 0, 0],
    contrast = 1.04,
    sat = 1.0,
    vignette = 0.28,
    bgReplace = null,
    gridColor = null,
    accentGlow = null,
  } = spec;

  for (let y = 0; y < H; y++) {
    const ny = (y / H - 0.5) * 2;
    for (let x = 0; x < W; x++) {
      const nx = (x / W - 0.5) * 2;
      const idx = (y * W + x) * 4;
      let r = rgba[idx];
      let g = rgba[idx + 1];
      let b = rgba[idx + 2];

      // For overview sheets with pure-black backgrounds, lift near-black into deep dark-navy tactical backdrop
      if (bgReplace) {
        const lum0 = 0.299 * r + 0.587 * g + 0.114 * b;
        const bgMask = 1 - smoothstep(4, 20, lum0);
        if (bgMask > 0.01) {
          let br = bgReplace[0];
          let bg = bgReplace[1];
          let bb = bgReplace[2];
          if (gridColor && (x % 32 === 0 || y % 32 === 0)) {
            br += gridColor[0] * 0.12;
            bg += gridColor[1] * 0.12;
            bb += gridColor[2] * 0.12;
          }
          r = lerp(r, br, bgMask);
          g = lerp(g, bg, bgMask);
          b = lerp(b, bb, bgMask);
        }
      }

      // Contrast around mid-tone
      r = (r - 128) * contrast + 128;
      g = (g - 128) * contrast + 128;
      b = (b - 128) * contrast + 128;

      // Saturation adjustment
      if (sat !== 1.0) {
        const l = 0.299 * r + 0.587 * g + 0.114 * b;
        r = lerp(l, r, sat);
        g = lerp(l, g, sat);
        b = lerp(l, b, sat);
      }

      // Color grade multiplier & shadow lift
      r = r * mult[0] + lift[0];
      g = g * mult[1] + lift[1];
      b = b * mult[2] + lift[2];

      // Subtle atmospheric directional glow if configured
      if (accentGlow) {
        const gx = x / W - accentGlow.x;
        const gy = y / H - accentGlow.y;
        const gd = Math.hypot(gx * 1.4, gy);
        const gw = Math.pow(clamp(1 - gd / accentGlow.r, 0, 1), 2.2) * accentGlow.intensity;
        r += accentGlow.col[0] * gw;
        g += accentGlow.col[1] * gw;
        b += accentGlow.col[2] * gw;
      }

      // Clean cinematic vignette (keeps edges sleek inside dark UI glass card)
      const dist2 = nx * nx * 0.72 + ny * ny * 0.92;
      const vig = 1 - clamp(dist2 * vignette, 0, 0.62);
      // Slight bottom dark gradient so any overlaid sector badge stays ultra-legible
      const botDark = 1 - smoothstep(0.76, 1.0, y / H) * 0.28;
      const m = vig * botDark;

      rgba[idx] = clampByte(r * m);
      rgba[idx + 1] = clampByte(g * m);
      rgba[idx + 2] = clampByte(b * m);
      rgba[idx + 3] = 255;
    }
  }
}

const SECTOR_PREVIEW_SPECS = [
  {
    out: "T_UI_Preview_ship_maintenance_bay.png",
    src: path.join(FPS_DIR, "industrial-v02.png"),
    mode: "cover",
    grade: { mult: [0.98, 1.05, 1.02], lift: [2, 5, 6], contrast: 1.06, sat: 1.08, vignette: 0.24 },
  },
  {
    out: "T_UI_Preview_ship_transit_concourse.png",
    src: path.join(FPS_DIR, "clean-v02.png"),
    mode: "cover",
    yBias: 0.56,
    grade: { mult: [0.92, 1.03, 1.07], lift: [0, 4, 8], contrast: 1.05, sat: 1.06, vignette: 0.22 },
  },
  {
    out: "T_UI_Preview_ship_reclamation_plant.png",
    src: path.join(FPS_DIR, "industrial-refined.png"),
    mode: "cover",
    grade: { mult: [0.90, 1.07, 0.98], lift: [2, 7, 5], contrast: 1.08, sat: 1.12, vignette: 0.26 },
  },
  {
    out: "T_UI_Preview_ship_hydroponics_ring.png",
    src: path.join(FPS_DIR, "organic-refined.png"),
    mode: "cover",
    grade: {
      mult: [0.88, 1.10, 0.96],
      lift: [0, 8, 4],
      contrast: 1.07,
      sat: 1.24,
      vignette: 0.22,
      accentGlow: { x: 0.5, y: 0.35, r: 0.65, col: [40, 185, 125], intensity: 0.10 },
    },
  },
  {
    out: "T_UI_Preview_ship_cargo_spine.png",
    src: path.join(ENV_DIR, "industrial", "industrial-overview.png"),
    mode: "contain_pad",
    grade: {
      mult: [0.96, 1.02, 1.08],
      lift: [4, 8, 14],
      contrast: 1.08,
      sat: 1.05,
      vignette: 0.25,
      bgReplace: [10, 20, 32],
      gridColor: [72, 138, 198],
    },
  },
  {
    out: "T_UI_Preview_ship_hab_terrace.png",
    src: path.join(FPS_DIR, "clean-v02-upper.png"),
    mode: "cover",
    yBias: 0.5,
    grade: { mult: [0.95, 1.01, 1.09], lift: [2, 5, 10], contrast: 1.06, sat: 1.05, vignette: 0.22 },
  },
  {
    out: "T_UI_Preview_ship_medbay_quarantine.png",
    src: path.join(FPS_DIR, "clean-refined.png"),
    mode: "cover",
    grade: {
      mult: [0.88, 1.04, 1.12],
      lift: [0, 6, 12],
      contrast: 1.06,
      sat: 1.10,
      vignette: 0.22,
      accentGlow: { x: 0.5, y: 0.25, r: 0.7, col: [56, 189, 248], intensity: 0.12 },
    },
  },
  {
    out: "T_UI_Preview_ship_agronomy_vault.png",
    src: path.join(FPS_DIR, "organic-fps.png"),
    mode: "cover",
    grade: { mult: [0.86, 1.03, 1.10], lift: [2, 7, 12], contrast: 1.08, sat: 1.12, vignette: 0.25 },
  },
  {
    out: "T_UI_Preview_ship_reactor_annulus.png",
    src: path.join(FPS_DIR, "industrial-v02-detail.png"),
    mode: "cover",
    yBias: 0.5,
    grade: {
      mult: [1.32, 0.88, 0.68],
      lift: [18, 5, 2],
      contrast: 1.14,
      sat: 1.26,
      vignette: 0.30,
      accentGlow: { x: 0.72, y: 0.48, r: 0.68, col: [255, 118, 38], intensity: 0.28 },
    },
  },
  {
    out: "T_UI_Preview_ship_security_citadel.png",
    src: path.join(FPS_DIR, "clean-fps.png"),
    mode: "cover",
    grade: {
      mult: [0.92, 0.66, 0.72],
      lift: [10, 4, 8],
      contrast: 1.18,
      sat: 0.68,
      vignette: 0.34,
      accentGlow: { x: 0.5, y: 0.32, r: 0.75, col: [224, 68, 72], intensity: 0.22 },
    },
  },
  {
    out: "T_UI_Preview_ship_cryo_vaults.png",
    src: path.join(ENV_DIR, "organic", "organic-overview.png"),
    mode: "contain_pad",
    grade: {
      mult: [0.72, 0.98, 1.28],
      lift: [2, 10, 22],
      contrast: 1.10,
      sat: 1.15,
      vignette: 0.28,
      bgReplace: [6, 17, 34],
      gridColor: [56, 189, 248],
      accentGlow: { x: 0.5, y: 0.5, r: 0.8, col: [56, 189, 248], intensity: 0.14 },
    },
  },
  {
    out: "T_UI_Preview_ship_command_deck.png",
    src: path.join(ENV_DIR, "clean", "clean-overview.png"),
    mode: "contain_pad",
    grade: {
      mult: [1.06, 0.96, 1.04],
      lift: [6, 8, 14],
      contrast: 1.22,
      sat: 1.08,
      vignette: 0.26,
      bgReplace: [10, 16, 28],
      gridColor: [215, 110, 115],
      accentGlow: { x: 0.5, y: 0.25, r: 0.75, col: [110, 175, 245], intensity: 0.12 },
    },
  },
];

function generateSectorPreviews() {
  const W = 640;
  const H = 360;
  const results = [];
  for (const spec of SECTOR_PREVIEW_SPECS) {
    const decoded = decodePng(spec.src);
    const scaled = downscaleBoxCrop(decoded, W, H, spec.mode, spec.yBias ?? 0.5);
    gradePreview(scaled, W, H, spec.grade);
    results.push(writePng(spec.out, W, H, scaled));
  }
  return results;
}

// ---------------------------------------------------------------------------
// 5. 19 CRISP 64 x 64 TRANSPARENT RGBA UI ICONS (4x4 Supersampled SDF)
// Bright neutral ice-white (#F4F9FF -> #DCEBF8) for clean UE DrawTexture tinting
// ---------------------------------------------------------------------------
function sdSegment(px, py, ax, ay, bx, by) {
  const pax = px - ax, pay = py - ay;
  const bax = bx - ax, bay = by - ay;
  const h = clamp((pax * bax + pay * bay) / (bax * bax + bay * bay || 1e-6), 0, 1);
  return Math.hypot(pax - bax * h, pay - bay * h);
}

function sdBox(px, py, cx, cy, hw, hh, r = 0) {
  const dx = Math.abs(px - cx) - (hw - r);
  const dy = Math.abs(py - cy) - (hh - r);
  return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
}

function sdCircle(px, py, cx, cy, r) {
  return Math.hypot(px - cx, py - cy) - r;
}

function sdRing(px, py, cx, cy, r, halfT) {
  return Math.abs(Math.hypot(px - cx, py - cy) - r) - halfT;
}

function sdPolygon(px, py, pts) {
  let inside = false;
  let minD2 = Infinity;
  const n = pts.length;
  for (let i = 0, j = n - 1; i < n; j = i++) {
    const xi = pts[i][0], yi = pts[i][1];
    const xj = pts[j][0], yj = pts[j][1];
    if (((yi > py) !== (yj > py)) && (px < ((xj - xi) * (py - yi)) / (yj - yi) + xi)) {
      inside = !inside;
    }
    const ex = xj - xi, ey = yj - yi;
    const t = clamp(((px - xi) * ex + (py - yi) * ey) / (ex * ex + ey * ey || 1e-6), 0, 1);
    const dx = px - (xi + ex * t);
    const dy = py - (yi + ey * t);
    const d2 = dx * dx + dy * dy;
    if (d2 < minD2) minD2 = d2;
  }
  return inside ? -Math.sqrt(minD2) : Math.sqrt(minD2);
}

function rotPt(px, py, cx, cy, rad) {
  const dx = px - cx, dy = py - cy;
  const cs = Math.cos(rad), sn = Math.sin(rad);
  return [cx + dx * cs - dy * sn, cy + dx * sn + dy * cs];
}

function renderSdfIcon(filename, sdfFn) {
  const S = 64;
  const rgba = new Uint8ClampedArray(S * S * 4);
  const sub = 4;
  const invSub = 1 / sub;
  const invSamples = 1 / (sub * sub);

  for (let y = 0; y < S; y++) {
    for (let x = 0; x < S; x++) {
      let accA = 0;
      let accShade = 0;
      for (let sy = 0; sy < sub; sy++) {
        const py = y + (sy + 0.5) * invSub;
        for (let sx = 0; sx < sub; sx++) {
          const px = x + (sx + 0.5) * invSub;
          const d = sdfFn(px, py);
          const a = clamp(0.5 - d * 1.4, 0, 1);
          if (a > 0) {
            accA += a;
            // Subtle crisp vertical specular shading so icons feel tactile yet tint cleanly
            const shade = lerp(1.0, 0.87, clamp((py - 8) / 48, 0, 1));
            accShade += a * shade;
          }
        }
      }
      const alpha = accA * invSamples;
      if (alpha > 0.002) {
        const shade = accShade / accA;
        const idx = (y * S + x) * 4;
        rgba[idx] = clampByte(242 * shade);
        rgba[idx + 1] = clampByte(248 * shade);
        rgba[idx + 2] = clampByte(255 * shade);
        rgba[idx + 3] = clampByte(alpha * 255);
      }
    }
  }
  return writePng(filename, S, S, rgba);
}

const ICON_SDFS = {
  "T_UI_Icon_Lock.png": (x, y) => {
    // Shackle arch (top half of ring + straight legs)
    const arch = Math.max(sdRing(x, y, 32, 24, 11.5, 2.8), y - 24);
    const legL = sdBox(x, y, 20.5, 28, 2.8, 5, 0.5);
    const legR = sdBox(x, y, 43.5, 28, 2.8, 5, 0.5);
    const body = sdBox(x, y, 32, 42.5, 18.5, 13.5, 3.8);
    // Cutout keyhole inside body
    const keyTop = sdCircle(x, y, 32, 39.5, 3.4);
    const keyStem = sdBox(x, y, 32, 45.0, 1.8, 4.2, 0.6);
    const keyhole = Math.min(keyTop, keyStem);
    const solidBody = Math.max(body, -keyhole);
    return Math.min(arch, legL, legR, solidBody);
  },

  "T_UI_Icon_Check.png": (x, y) => {
    const d1 = sdSegment(x, y, 13, 33, 26.5, 46.5) - 4.4;
    const d2 = sdSegment(x, y, 26.5, 46.5, 51.5, 18.5) - 4.4;
    return Math.min(d1, d2);
  },

  "T_UI_Icon_Nav_Raid.png": (x, y) => {
    // Tactical crosshair target reticle
    const outer = sdRing(x, y, 32, 32, 20, 2.3);
    const gap = Math.min(Math.abs(x - 32), Math.abs(y - 32)) - 4.2;
    const brokenRing = Math.max(outer, -gap);
    const tickT = sdSegment(x, y, 32, 7, 32, 18) - 2.2;
    const tickB = sdSegment(x, y, 32, 46, 32, 57) - 2.2;
    const tickL = sdSegment(x, y, 7, 32, 18, 32) - 2.2;
    const tickR = sdSegment(x, y, 46, 32, 57, 32) - 2.2;
    const diamond = sdPolygon(x, y, [[32, 24], [40, 32], [32, 40], [24, 32]]);
    return Math.min(brokenRing, tickT, tickB, tickL, tickR, diamond);
  },

  "T_UI_Icon_Nav_Loadout.png": (x, y) => {
    // Tactical armored chest rig / loadout vest
    const vest = sdPolygon(x, y, [
      [18, 10], [26, 10], [28, 17], [36, 17], [38, 10], [46, 10],
      [50, 22], [46, 26], [49, 53], [15, 53], [18, 26], [14, 22],
    ]);
    // Chest plate slot cutouts for crisp silhouette detail
    const slotTop = sdBox(x, y, 32, 27, 9.5, 2.2, 0.8);
    const pouchL = sdBox(x, y, 24, 41, 4.2, 6.2, 1.0);
    const pouchM = sdBox(x, y, 32, 41, 2.8, 6.2, 0.8);
    const pouchR = sdBox(x, y, 40, 41, 4.2, 6.2, 1.0);
    const seamL = sdBox(x, y, 28, 41, 0.9, 7.0, 0);
    const seamR = sdBox(x, y, 36, 41, 0.9, 7.0, 0);
    const hSeam = sdBox(x, y, 32, 33.5, 13, 1.0, 0);
    return Math.max(vest, -Math.min(slotTop, hSeam, seamL, seamR, Math.min(pouchL, pouchM, pouchR) + 1.8));
  },

  "T_UI_Icon_Nav_Stash.png": (x, y) => {
    // Armored sci-fi supply footlocker / crate
    const lid = sdBox(x, y, 32, 19.5, 23, 6.2, 2.5);
    const base = sdBox(x, y, 32, 39.5, 21, 13.5, 2.8);
    const latchL = sdBox(x, y, 21, 27.5, 2.6, 5.2, 0.8);
    const latchR = sdBox(x, y, 43, 27.5, 2.6, 5.2, 0.8);
    const handle = sdBox(x, y, 32, 39.5, 7.5, 2.4, 1.0);
    const baseHollow = Math.max(base, -handle);
    return Math.min(lid, baseHollow, latchL, latchR);
  },

  "T_UI_Icon_Nav_Vendor.png": (x, y) => {
    // Hexagonal credit / exchange emblem
    const hexPts = [];
    for (let i = 0; i < 6; i++) {
      const a = (i * Math.PI) / 3 - Math.PI / 6;
      hexPts.push([32 + Math.cos(a) * 24, 32 + Math.sin(a) * 24]);
    }
    const outerHex = sdPolygon(x, y, hexPts);
    const ringHex = Math.abs(outerHex + 1.8) - 2.3;
    // Two opposing trade arrows inside
    const a1 = sdSegment(x, y, 21, 26, 42, 26) - 2.2;
    const h1a = sdSegment(x, y, 36, 20.5, 42.5, 26) - 2.0;
    const h1b = sdSegment(x, y, 36, 31.5, 42.5, 26) - 2.0;
    const a2 = sdSegment(x, y, 22, 38, 43, 38) - 2.2;
    const h2a = sdSegment(x, y, 28, 32.5, 21.5, 38) - 2.0;
    const h2b = sdSegment(x, y, 28, 43.5, 21.5, 38) - 2.0;
    return Math.min(ringHex, a1, h1a, h1b, a2, h2a, h2b);
  },

  "T_UI_Icon_Nav_Contracts.png": (x, y) => {
    // Mission datapad / contract dossier
    const board = sdBox(x, y, 32, 34, 18.5, 22, 3.0);
    const inner = sdBox(x, y, 32, 34, 14.5, 18, 1.5);
    const frame = Math.max(board, -inner);
    const clip = sdBox(x, y, 32, 12.5, 9, 4.2, 2.0);
    const l1 = sdSegment(x, y, 22, 26, 42, 26) - 2.0;
    const l2 = sdSegment(x, y, 22, 34, 42, 34) - 2.0;
    const l3 = sdSegment(x, y, 22, 42, 35, 42) - 2.0;
    return Math.min(frame, clip, l1, l2, l3);
  },

  "T_UI_Icon_Sector_Leaf.png": (x, y) => {
    // Stylized botanical hydroponics leaf with central stem & vein cutout
    const [rx, ry] = rotPt(x, y, 32, 32, -Math.PI * 0.25);
    const c1 = sdCircle(rx, ry, 32, 44, 24);
    const c2 = sdCircle(rx, ry, 32, 20, 24);
    const leaf = Math.max(c1, c2);
    const vein = sdSegment(rx, ry, 14, 32, 46, 32) - 1.5;
    const v1 = sdSegment(rx, ry, 25, 32, 33, 24) - 1.1;
    const v2 = sdSegment(rx, ry, 25, 32, 33, 40) - 1.1;
    const v3 = sdSegment(rx, ry, 35, 32, 42, 25) - 1.1;
    const v4 = sdSegment(rx, ry, 35, 32, 42, 39) - 1.1;
    const stem = sdSegment(x, y, 12, 52, 23, 41) - 2.3;
    return Math.min(Math.max(leaf, -Math.min(vein, v1, v2, v3, v4)), stem);
  },

  "T_UI_Icon_Sector_Wrench.png": (x, y) => {
    // Industrial open-end mechanic wrench at 45 degrees
    const [rx, ry] = rotPt(x, y, 32, 32, -Math.PI * 0.25);
    const shaft = sdBox(rx, ry, 28, 32, 18, 4.2, 3.0);
    const headOuter = sdCircle(rx, ry, 47, 32, 10.5);
    const jawCut = sdBox(rx, ry, 54, 32, 8.5, 4.8, 1.0);
    const head = Math.max(headOuter, -jawCut);
    const tailRing = sdCircle(rx, ry, 12, 32, 6.2);
    const tailHole = sdCircle(rx, ry, 12, 32, 2.4);
    return Math.max(Math.min(shaft, head, tailRing), -tailHole);
  },

  "T_UI_Icon_Sector_Transit.png": (x, y) => {
    // Monorail / transit train front silhouette on rails
    const body = sdBox(x, y, 32, 28, 14.5, 17, 5.5);
    const windshield = sdBox(x, y, 32, 22, 10, 6.2, 2.0);
    const hlL = sdCircle(x, y, 23.5, 36.5, 2.4);
    const hlR = sdCircle(x, y, 40.5, 36.5, 2.4);
    const car = Math.max(body, -Math.min(windshield, hlL, hlR));
    const railL = sdSegment(x, y, 16, 55, 23, 45) - 2.2;
    const railR = sdSegment(x, y, 48, 55, 41, 45) - 2.2;
    const tie = sdSegment(x, y, 17, 51, 47, 51) - 1.8;
    return Math.min(car, railL, railR, tie);
  },

  "T_UI_Icon_Sector_Recycle.png": (x, y) => {
    // 3-segment triangular reclamation / recycle loop with crisp arrowheads
    let d = 1e6;
    const R = 20;
    for (let k = 0; k < 3; k++) {
      const a0 = (k * 2 * Math.PI) / 3 - Math.PI / 2;
      const a1 = ((k + 1) * 2 * Math.PI) / 3 - Math.PI / 2;
      const p0x = 32 + Math.cos(a0) * R, p0y = 33 + Math.sin(a0) * R;
      const p1x = 32 + Math.cos(a1) * R, p1y = 33 + Math.sin(a1) * R;
      const sx = lerp(p0x, p1x, 0.16), sy = lerp(p0y, p1y, 0.16);
      const ex = lerp(p0x, p1x, 0.80), ey = lerp(p0y, p1y, 0.80);
      d = Math.min(d, sdSegment(x, y, sx, sy, ex, ey) - 2.8);
      // Arrowhead near end
      const dx = p1x - p0x, dy = p1y - p0y;
      const len = Math.hypot(dx, dy);
      const ux = dx / len, uy = dy / len;
      const nx = -uy, ny = ux;
      const tipX = ex + ux * 3.5, tipY = ey + uy * 3.5;
      const w1 = [tipX - ux * 8.5 + nx * 6.0, tipY - uy * 8.5 + ny * 6.0];
      const w2 = [tipX - ux * 8.5 - nx * 6.0, tipY - uy * 8.5 - ny * 6.0];
      d = Math.min(d, sdPolygon(x, y, [[tipX, tipY], w1, w2]));
    }
    return d;
  },

  "T_UI_Icon_Sector_Vault.png": (x, y) => {
    // Pressurized circular agronomy/seed vault door with 4-spoke lock wheel
    const outer = sdRing(x, y, 32, 32, 22, 3.0);
    const inner = sdRing(x, y, 32, 32, 11.5, 2.2);
    const hub = sdCircle(x, y, 32, 32, 4.2);
    let spokes = 1e6;
    for (let k = 0; k < 4; k++) {
      const a = (k * Math.PI) / 2 + Math.PI / 4;
      spokes = Math.min(
        spokes,
        sdSegment(x, y, 32 + Math.cos(a) * 4, 32 + Math.sin(a) * 4, 32 + Math.cos(a) * 19, 32 + Math.sin(a) * 19) - 2.1
      );
    }
    const hinge = sdBox(x, y, 10, 32, 3.2, 6.5, 1.0);
    return Math.min(outer, inner, hub, spokes, hinge);
  },

  "T_UI_Icon_Sector_Hab.png": (x, y) => {
    // Terraced sci-fi habitat dome & entry bay
    const dome = Math.max(sdCircle(x, y, 32, 38, 22), y - 38);
    const base = sdBox(x, y, 32, 45.5, 22, 7.5, 2.0);
    const hab = Math.min(dome, base);
    const door = sdBox(x, y, 32, 47, 5.2, 7.5, 2.2);
    const winL = sdBox(x, y, 21, 35, 3.5, 3.5, 1.0);
    const winR = sdBox(x, y, 43, 35, 3.5, 3.5, 1.0);
    const winT = sdBox(x, y, 32, 25, 6.5, 2.6, 1.0);
    return Math.max(hab, -Math.min(door, winL, winR, winT));
  },

  "T_UI_Icon_Sector_Med.png": (x, y) => {
    // Bold medical cross inside chamfered octagon frame
    const oct = [];
    for (let i = 0; i < 8; i++) {
      const a = (i * Math.PI) / 4 + Math.PI / 8;
      oct.push([32 + Math.cos(a) * 24, 32 + Math.sin(a) * 24]);
    }
    const frame = Math.abs(sdPolygon(x, y, oct) + 1.5) - 2.2;
    const crossH = sdBox(x, y, 32, 32, 13.5, 4.6, 1.2);
    const crossV = sdBox(x, y, 32, 32, 4.6, 13.5, 1.2);
    return Math.min(frame, crossH, crossV);
  },

  "T_UI_Icon_Sector_Cargo.png": (x, y) => {
    // Isometric 3D cargo container cube with clean internal edge channels
    const topFace = sdPolygon(x, y, [[32, 9], [53, 20.5], [32, 32], [11, 20.5]]);
    const leftFace = sdPolygon(x, y, [[11, 20.5], [32, 32], [32, 55], [11, 43.5]]);
    const rightFace = sdPolygon(x, y, [[32, 32], [53, 20.5], [53, 43.5], [32, 55]]);
    const cube = Math.min(topFace, leftFace, rightFace);
    const seam1 = sdSegment(x, y, 11, 20.5, 32, 32) - 1.5;
    const seam2 = sdSegment(x, y, 53, 20.5, 32, 32) - 1.5;
    const seam3 = sdSegment(x, y, 32, 32, 32, 55) - 1.5;
    const strap = sdSegment(x, y, 21.5, 14.8, 42.5, 26.2) - 1.2;
    return Math.max(cube, -Math.min(seam1, seam2, seam3, strap));
  },

  "T_UI_Icon_Sector_Shield.png": (x, y) => {
    // Sharp angular tactical security shield with inner chevron
    const outer = sdPolygon(x, y, [
      [32, 8], [52, 15], [50, 35], [32, 56], [14, 35], [12, 15],
    ]);
    const inner = sdPolygon(x, y, [
      [32, 14], [46, 19], [44.5, 33], [32, 49], [19.5, 33], [18, 19],
    ]);
    const rim = Math.max(outer, -inner);
    const chevL = sdSegment(x, y, 23, 30, 32, 39) - 2.6;
    const chevR = sdSegment(x, y, 32, 39, 41, 30) - 2.6;
    const bar = sdSegment(x, y, 25, 23, 39, 23) - 2.3;
    return Math.min(rim, chevL, chevR, bar);
  },

  "T_UI_Icon_Sector_Command.png": (x, y) => {
    // Command bridge star + dual rank chevrons
    const starPts = [];
    for (let i = 0; i < 10; i++) {
      const a = (i * Math.PI) / 5 - Math.PI / 2;
      const r = i % 2 === 0 ? 13 : 5.6;
      starPts.push([32 + Math.cos(a) * r, 21 + Math.sin(a) * r]);
    }
    const star = sdPolygon(x, y, starPts);
    const c1L = sdSegment(x, y, 13, 37, 32, 46.5) - 2.8;
    const c1R = sdSegment(x, y, 32, 46.5, 51, 37) - 2.8;
    const c2L = sdSegment(x, y, 15, 47, 32, 55.5) - 2.6;
    const c2R = sdSegment(x, y, 32, 55.5, 49, 47) - 2.6;
    return Math.min(star, c1L, c1R, c2L, c2R);
  },

  "T_UI_Icon_Sector_Reactor.png": (x, y) => {
    // Fusion reactor core + 3 interlocking orbital containment rings
    const core = sdCircle(x, y, 32, 32, 6.2);
    let orbits = 1e6;
    for (let k = 0; k < 3; k++) {
      const [rx, ry] = rotPt(x, y, 32, 32, (k * Math.PI) / 3);
      // Approximate elliptical ring SDF (rx scale 1.0, ry scale 2.35)
      const ex = (rx - 32) / 23.0;
      const ey = (ry - 32) / 9.8;
      const rNorm = Math.hypot(ex, ey);
      const gradMag = Math.hypot(ex / 23.0, ey / 9.8) || 1e-4;
      const ellDist = Math.abs(rNorm - 1.0) / gradMag - 2.0;
      orbits = Math.min(orbits, ellDist);
    }
    return Math.min(core, orbits);
  },

  "T_UI_Icon_Sector_Cryo.png": (x, y) => {
    // Crisp 6-point geometric cryo snowflake crystal
    let d = sdRing(x, y, 32, 32, 7.5, 2.0);
    for (let k = 0; k < 6; k++) {
      const a = (k * Math.PI) / 3 - Math.PI / 2;
      const ux = Math.cos(a), uy = Math.sin(a);
      const nx = -uy, ny = ux;
      const tipX = 32 + ux * 24, tipY = 32 + uy * 24;
      d = Math.min(d, sdSegment(x, y, 32 + ux * 7, 32 + uy * 7, tipX, tipY) - 2.0);
      // Barbs along each crystal arm
      const bX = 32 + ux * 16.5, bY = 32 + uy * 16.5;
      d = Math.min(d, sdSegment(x, y, bX, bY, bX + (ux * 0.65 + nx * 0.76) * 7.5, bY + (uy * 0.65 + ny * 0.76) * 7.5) - 1.7);
      d = Math.min(d, sdSegment(x, y, bX, bY, bX + (ux * 0.65 - nx * 0.76) * 7.5, bY + (uy * 0.65 - ny * 0.76) * 7.5) - 1.7);
    }
    return d;
  },
};

function generateIcons() {
  const results = [];
  for (const [filename, fn] of Object.entries(ICON_SDFS)) {
    results.push(renderSdfIcon(filename, fn));
  }
  return results;
}

// ---------------------------------------------------------------------------
// Main Runner
// ---------------------------------------------------------------------------
function main() {
  const t0 = Date.now();
  const generated = [];

  generated.push(generateHeroBanner());
  generated.push(generateShipSchematic());
  generated.push(generateEmblem());
  generated.push(...generateSectorPreviews());
  generated.push(...generateIcons());

  const elapsedMs = Date.now() - t0;
  console.log(`Generated ${generated.length} Helios Arc UI PNGs in ${elapsedMs}ms -> ${OUT_DIR}`);
  for (const g of generated) {
    console.log(`  ${g.filename.padEnd(44)} ${String(g.width).padStart(4)}x${String(g.height).padEnd(4)} ${String(g.bytes).padStart(8)} bytes`);
  }
}

if (require.main === module) {
  main();
}

module.exports = { main, OUT_DIR };

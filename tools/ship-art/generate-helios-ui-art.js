#!/usr/bin/env node
/**
 * Proxima — Helios Arc High-Resolution UI Art Generator
 *
 * Renders 15 crisp AAA hard-sci-fi UI PNG textures into content/game/ui/ using
 * headless Microsoft Edge / Chrome (zero npm dependencies):
 *   - T_UI_HeliosArc_HeroBanner.png   (1920 x 480)
 *   - T_UI_HeliosArc_CutawayMap.png   (1600 x 720)
 *   - T_UI_HeliosArc_Emblem.png       (256 x 256 RGBA transparent)
 *   - 12 x T_UI_Sector_<map_id>.png   (800 x 420 each, composited & graded from
 *                                      real Blender renders in content/ship-art/)
 *
 * Usage:
 *   node tools/ship-art/generate-helios-ui-art.js
 */
"use strict";

const fs = require("fs");
const path = require("path");
const { spawn, execFileSync } = require("child_process");

const PROJECT_ROOT = path.resolve(__dirname, "..", "..");
const OUTPUT_DIR = path.join(PROJECT_ROOT, "content", "game", "ui");
const SHIP_ART_DIR = path.join(PROJECT_ROOT, "content", "ship-art");
const TMP_DIR = path.join(OUTPUT_DIR, "_tmp_render");

const BROWSER_CANDIDATES = [
  process.env.PROXIMA_HEADLESS_BROWSER,
  "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
  "C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe",
  "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
  "C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
].filter(Boolean);

function findBrowser() {
  for (const candidate of BROWSER_CANDIDATES) {
    if (fs.existsSync(candidate)) {
      return candidate;
    }
  }
  throw new Error(
    "Could not locate headless Microsoft Edge or Google Chrome. Set PROXIMA_HEADLESS_BROWSER to a valid browser executable."
  );
}

function pngInfo(filePath) {
  const buf = fs.readFileSync(filePath);
  if (buf.length < 32 || buf.toString("hex", 0, 8) !== "89504e470d0a1a0a") {
    throw new Error(`Invalid PNG file: ${filePath}`);
  }
  return {
    width: buf.readUInt32BE(16),
    height: buf.readUInt32BE(20),
    bitDepth: buf[24],
    colorType: buf[25],
    bytes: buf.length,
  };
}

function fileToUrl(filePath) {
  return `file:///${path.resolve(filePath).replace(/\\/g, "/")}`;
}

const PNG_IEND_HEX = "49454e44ae426082";

function isCompletePng(filePath) {
  try {
    const stat = fs.statSync(filePath);
    if (stat.size < 64) return false;
    const fd = fs.openSync(filePath, "r");
    try {
      const head = Buffer.alloc(8);
      const tail = Buffer.alloc(8);
      fs.readSync(fd, head, 0, 8, 0);
      fs.readSync(fd, tail, 0, 8, stat.size - 8);
      return (
        head.toString("hex") === "89504e470d0a1a0a" &&
        tail.toString("hex") === PNG_IEND_HEX
      );
    } finally {
      fs.closeSync(fd);
    }
  } catch {
    return false;
  }
}

function validateInlineScripts(name, html) {
  const regex = /<script>([\s\S]*?)<\/script>/g;
  let match;
  while ((match = regex.exec(html)) !== null) {
    try {
      // Syntax-check inline JS before invoking headless browser
      new Function(match[1]);
    } catch (err) {
      throw new Error(`Inline JS syntax error in ${name}: ${err.message}`);
    }
  }
}

function terminateChildTree(child) {
  if (!child || !child.pid || child.exitCode !== null) return;
  try {
    if (process.platform === "win32") {
      execFileSync("taskkill", ["/PID", String(child.pid), "/T", "/F"], { stdio: "ignore" });
    } else {
      child.kill("SIGKILL");
    }
  } catch {
    // process already exited
  }
}

function renderHtmlToPng(browserPath, { name, html, width, height, transparent = false }) {
  validateInlineScripts(name, html);
  return new Promise((resolve, reject) => {
    const htmlPath = path.join(TMP_DIR, `${name}.html`);
    const outPath = path.join(OUTPUT_DIR, `${name}.png`);
    fs.rmSync(outPath, { force: true });
    fs.writeFileSync(htmlPath, html, "utf8");

    const fileUrl = `file:///${htmlPath.replace(/\\/g, "/")}`;
    const args = [
      "--headless=new",
      "--disable-gpu",
      "--allow-file-access-from-files",
      "--no-first-run",
      "--no-default-browser-check",
      "--disable-extensions",
      "--disable-background-networking",
      "--disable-sync",
      "--disable-crash-reporter",
      "--hide-scrollbars",
      "--force-device-scale-factor=1",
      `--window-size=${width},${height}`,
      `--screenshot=${outPath}`,
    ];
    if (transparent) {
      args.splice(args.length - 2, 0, "--default-background-color=00000000");
    }
    args.push(fileUrl);

    const child = spawn(browserPath, args, { stdio: "ignore", windowsHide: true });
    let settled = false;
    let pngReadyAt = 0;

    function finish(err) {
      if (settled) return;
      settled = true;
      clearInterval(poll);
      clearTimeout(hardTimeout);
      terminateChildTree(child);
      if (err) return reject(err);
      try {
        const info = pngInfo(outPath);
        if (info.width !== width || info.height !== height) {
          return reject(
            new Error(`Dimension mismatch for ${name}: expected ${width}x${height}, got ${info.width}x${info.height}`)
          );
        }
        if (transparent && info.colorType !== 6) {
          return reject(new Error(`Expected RGBA (colorType 6) for ${name}, got colorType ${info.colorType}`));
        }
        resolve({ name, outPath, ...info });
      } catch (verifyErr) {
        reject(verifyErr);
      }
    }

    const poll = setInterval(() => {
      if (isCompletePng(outPath)) {
        if (!pngReadyAt) {
          pngReadyAt = Date.now();
        } else if (Date.now() - pngReadyAt >= 500) {
          finish(null);
        }
      }
    }, 150);

    const hardTimeout = setTimeout(() => {
      if (isCompletePng(outPath)) {
        finish(null);
      } else {
        finish(new Error(`Timed out waiting for headless browser screenshot for ${name}`));
      }
    }, 25000);

    child.on("error", (err) => finish(new Error(`Failed launching browser for ${name}: ${err.message}`)));
    child.on("exit", (code) => {
      if (isCompletePng(outPath)) {
        finish(null);
      } else if (!settled) {
        finish(new Error(`Browser exited (code ${code}) without producing valid PNG for ${name}`));
      }
    });
  });
}

// ============================================================================
// 1. HERO BANNER: T_UI_HeliosArc_HeroBanner.png (1920 x 480)
// ============================================================================
function buildHeroBannerHtml() {
  return `<!doctype html>
<html>
<head><meta charset="utf-8"><style>
  html, body { margin: 0; padding: 0; width: 1920px; height: 480px; overflow: hidden; background: #050C13; }
  canvas { display: block; width: 1920px; height: 480px; }
</style></head>
<body>
<canvas id="c" width="1920" height="480"></canvas>
<script>
(() => {
  const W = 1920, H = 480;
  const canvas = document.getElementById("c");
  const ctx = canvas.getContext("2d");

  // Deterministic PRNG
  function mulberry32(a) {
    return function() {
      a |= 0; a = a + 0x6D2B79F5 | 0;
      let t = Math.imul(a ^ a >>> 15, 1 | a);
      t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
      return ((t ^ t >>> 14) >>> 0) / 4294967296;
    };
  }
  const rng = mulberry32(20840917);

  // 1. Deep cosmic space gradient (#050C13 -> #0A1D29)
  const bg = ctx.createLinearGradient(0, 0, W, H);
  bg.addColorStop(0.0, "#040A10");
  bg.addColorStop(0.35, "#06111B");
  bg.addColorStop(0.70, "#091B26");
  bg.addColorStop(1.0, "#0B202D");
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, W, H);

  // 2. Subtle dark teal / slate nebula dust clouds
  ctx.save();
  const nebulae = [
    [620, 120, 420, "18, 86, 108", 0.16],
    [980, 190, 520, "14, 72, 92", 0.14],
    [1380, 140, 380, "25, 65, 86", 0.13],
    [760, 260, 300, "24, 130, 96", 0.10],
    [1460, 250, 280, "160, 78, 28", 0.08],
    [420, 310, 340, "12, 54, 78", 0.12],
  ];
  for (const [nx, ny, nr, rgb, a] of nebulae) {
    const g = ctx.createRadialGradient(nx, ny, 0, nx, ny, nr);
    g.addColorStop(0, "rgba(" + rgb + ", " + a + ")");
    g.addColorStop(0.55, "rgba(" + rgb + ", 0.04)");
    g.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = g;
    ctx.fillRect(nx - nr, ny - nr, nr * 2, nr * 2);
  }
  // Fine diagonal dust streaks
  ctx.globalCompositeOperation = "lighter";
  for (let i = 0; i < 42; i++) {
    const sx = rng() * W;
    const sy = rng() * H;
    const rx = 80 + rng() * 240;
    const ry = 18 + rng() * 48;
    ctx.save();
    ctx.translate(sx, sy);
    ctx.rotate(-0.22 + (rng() - 0.5) * 0.25);
    const g = ctx.createRadialGradient(0, 0, 0, 0, 0, rx);
    g.addColorStop(0, "rgba(42, 138, 168, 0.025)");
    g.addColorStop(1, "rgba(0,0,0,0)");
    ctx.scale(1, ry / rx);
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(0, 0, rx, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }
  ctx.restore();

  // 3. Multi-layer crisp starfield
  for (let i = 0; i < 950; i++) {
    const x = rng() * W;
    const y = rng() * H;
    const tier = rng();
    const r = tier > 0.96 ? 1.55 : tier > 0.80 ? 1.0 : 0.58;
    const alpha = tier > 0.96 ? 0.88 : tier > 0.80 ? 0.45 + rng() * 0.35 : 0.16 + rng() * 0.28;
    const tint = rng();
    let rgb = "218, 236, 248";
    if (tint < 0.24) rgb = "158, 224, 255";
    else if (tint > 0.84) rgb = "255, 228, 196";
    ctx.fillStyle = \`rgba(\${rgb}, \${alpha.toFixed(3)})\`;
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
    if (tier > 0.988) {
      // Subtle 4-point diffraction glint
      ctx.strokeStyle = \`rgba(\${rgb}, 0.28)\`;
      ctx.lineWidth = 0.75;
      ctx.beginPath();
      ctx.moveTo(x - 6, y); ctx.lineTo(x + 6, y);
      ctx.moveTo(x, y - 6); ctx.lineTo(x, y + 6);
      ctx.stroke();
    }
  }

  // 4. Curving atmospheric planet limb glowing softly in steel-blue/cyan (bottom-right horizon)
  ctx.save();
  const px = 1690, py = 1230, pr = 900;
  // Outer atmospheric Rayleigh glow
  const atmoOuter = ctx.createRadialGradient(px - 180, py - 210, pr * 0.82, px, py, pr + 135);
  atmoOuter.addColorStop(0.0, "rgba(0,0,0,0)");
  atmoOuter.addColorStop(0.55, "rgba(42, 168, 218, 0.22)");
  atmoOuter.addColorStop(0.70, "rgba(96, 218, 255, 0.34)");
  atmoOuter.addColorStop(0.80, "rgba(38, 134, 186, 0.16)");
  atmoOuter.addColorStop(1.0, "rgba(0,0,0,0)");
  ctx.fillStyle = atmoOuter;
  ctx.beginPath();
  ctx.arc(px, py, pr + 135, 0, Math.PI * 2);
  ctx.fill();

  // Planet body dark sphere
  ctx.beginPath();
  ctx.arc(px, py, pr, 0, Math.PI * 2);
  const planetFill = ctx.createRadialGradient(px - 320, py - 580, 90, px, py, pr);
  planetFill.addColorStop(0.0, "#1A5170");
  planetFill.addColorStop(0.28, "#0C2B40");
  planetFill.addColorStop(0.65, "#061522");
  planetFill.addColorStop(1.0, "#030910");
  ctx.fillStyle = planetFill;
  ctx.fill();

  // Subtle curved atmospheric cloud bands clipped inside planet
  ctx.save();
  ctx.clip();
  for (let b = 0; b < 9; b++) {
    ctx.strokeStyle = \`rgba(128, 212, 245, \${0.045 + (b % 3) * 0.02})\`;
    ctx.lineWidth = 8 + b * 2;
    ctx.beginPath();
    ctx.arc(px + 90, py + 40, pr - 28 - b * 22, Math.PI * 1.12, Math.PI * 1.56);
    ctx.stroke();
  }
  ctx.restore();

  // Crisp luminous atmospheric limb rim arc
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  const rimGrad = ctx.createLinearGradient(960, 480, 1920, 290);
  rimGrad.addColorStop(0.0, "rgba(80, 200, 245, 0.0)");
  rimGrad.addColorStop(0.32, "rgba(110, 224, 255, 0.65)");
  rimGrad.addColorStop(0.68, "rgba(182, 244, 255, 0.85)");
  rimGrad.addColorStop(1.0, "rgba(84, 188, 232, 0.35)");
  ctx.strokeStyle = rimGrad;
  ctx.lineWidth = 4.5;
  ctx.shadowColor = "#55D6FF";
  ctx.shadowBlur = 18;
  ctx.beginPath();
  ctx.arc(px, py, pr + 1.5, Math.PI * 1.12, Math.PI * 1.66);
  ctx.stroke();
  ctx.restore();
  ctx.restore();

  // ==========================================================================
  // 5. HELIOS ARC 14.2 KM GENERATION COLONY SHIP (3/4 Orbital Perspective)
  // ==========================================================================
  // Ship coordinate frame: slightly angled majestic orbital cruise
  ctx.save();
  ctx.translate(960, 238);
  ctx.rotate(-0.024); // subtle 1.4-deg dynamic orbital pitch

  // Helper: draw shaded beveled hull polygon
  function drawHullPlate(pts, topCol, midCol, botCol, strokeCol = "rgba(185,220,240,0.22)") {
    let minY = Infinity, maxY = -Infinity;
    for (const [, y] of pts) { if (y < minY) minY = y; if (y > maxY) maxY = y; }
    const g = ctx.createLinearGradient(0, minY, 0, maxY);
    g.addColorStop(0, topCol);
    g.addColorStop(0.48, midCol);
    g.addColorStop(1, botCol);
    ctx.fillStyle = g;
    ctx.beginPath();
    pts.forEach(([x, y], idx) => idx === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y));
    ctx.closePath();
    ctx.fill();
    if (strokeCol) {
      ctx.strokeStyle = strokeCol;
      ctx.lineWidth = 1;
      ctx.stroke();
    }
  }

  function glowDot(x, y, r, coreCol, haloRgb, haloAlpha) {
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    const g = ctx.createRadialGradient(x, y, 0, x, y, r * 4.5);
    g.addColorStop(0, "rgba(" + haloRgb + ", " + haloAlpha + ")");
    g.addColorStop(0.35, "rgba(" + haloRgb + ", 0.35)");
    g.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.arc(x, y, r * 4.5, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = coreCol;
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }

  // Ring geometry parameters (centered at x = -195, y = 0 in ship coords)
  const ringCX = -195, ringCY = 0;
  const ringRX = 88, ringRY = 194; // 3/4 foreshortened tilted torus
  const ringInnerRX = 64, ringInnerRY = 148;
  const ringDepthX = 28; // visible thickness of torus barrel

  // Helper to draw either back half (cos(a) < 0) or front half (cos(a) >= 0) of the Hydroponics Ring
  function drawHydroponicsRingHalf(isFront) {
    // Angle range: back half is PI/2 .. 3*PI/2 (left/behind spine), front half is -PI/2 .. PI/2 (right/in front)
    const startA = isFront ? -Math.PI / 2 : Math.PI / 2;
    const endA = isFront ? Math.PI / 2 : Math.PI * 1.5;
    const steps = 48;

    // Draw structural radial spokes for this half
    const spokeCount = 8;
    for (let s = 0; s < spokeCount; s++) {
      const a = (s / spokeCount) * Math.PI * 2 + 0.18;
      const cosA = Math.cos(a);
      if (isFront ? cosA < 0 : cosA >= 0) continue;
      const sinA = Math.sin(a);
      const x1 = ringCX + Math.cos(a) * 14;
      const y1 = ringCY + sinA * 22;
      const x2 = ringCX + cosA * ringInnerRX;
      const y2 = ringCY + sinA * ringInnerRY;

      // Double-truss spoke pair
      ctx.save();
      ctx.strokeStyle = isFront ? "#5E7B8C" : "#2D4250";
      ctx.lineWidth = isFront ? 5.5 : 4.2;
      ctx.beginPath();
      ctx.moveTo(x1 - 5, y1); ctx.lineTo(x2 - 6, y2);
      ctx.stroke();

      ctx.strokeStyle = isFront ? "#93B4C7" : "#445E6E";
      ctx.lineWidth = isFront ? 2.2 : 1.6;
      ctx.beginPath();
      ctx.moveTo(x1 + 5, y1); ctx.lineTo(x2 + 6, y2);
      ctx.stroke();

      // Cross-brace ticks along spoke
      ctx.strokeStyle = isFront ? "rgba(180,224,240,0.45)" : "rgba(110,155,175,0.28)";
      ctx.lineWidth = 1;
      for (let t = 0.2; t <= 0.85; t += 0.16) {
        const mx = x1 + (x2 - x1) * t;
        const my = y1 + (y2 - y1) * t;
        ctx.beginPath();
        ctx.moveTo(mx - 6, my - 2); ctx.lineTo(mx + 6, my + 2);
        ctx.stroke();
      }
      ctx.restore();
    }

    // Draw segmented curved torus barrel + glowing sunlit emerald biosphere domes
    for (let i = 0; i < steps; i++) {
      const a0 = startA + (i / steps) * (endA - startA);
      const a1 = startA + ((i + 1) / steps) * (endA - startA);
      const aMid = (a0 + a1) * 0.5;
      const sunFactor = Math.max(0, -Math.sin(aMid) * 0.75 + (isFront ? 0.35 : -0.1));

      const ox0 = ringCX + Math.cos(a0) * ringRX, oy0 = ringCY + Math.sin(a0) * ringRY;
      const ox1 = ringCX + Math.cos(a1) * ringRX, oy1 = ringCY + Math.sin(a1) * ringRY;
      const ix0 = ringCX + Math.cos(a0) * ringInnerRX, iy0 = ringCY + Math.sin(a0) * ringInnerRY;
      const ix1 = ringCX + Math.cos(a1) * ringInnerRX, iy1 = ringCY + Math.sin(a1) * ringInnerRY;

      // Extruded hull barrel side (adds 3D torus depth)
      const shiftX = isFront ? -ringDepthX : ringDepthX;
      ctx.fillStyle = isFront
        ? \`rgb(\${Math.round(34 + sunFactor * 52)}, \${Math.round(52 + sunFactor * 64)}, \${Math.round(64 + sunFactor * 72)})\`
        : \`rgb(\${Math.round(18 + sunFactor * 26)}, \${Math.round(30 + sunFactor * 34)}, \${Math.round(40 + sunFactor * 42)})\`;
      ctx.beginPath();
      ctx.moveTo(ox0, oy0);
      ctx.lineTo(ox1, oy1);
      ctx.lineTo(ox1 + shiftX, oy1);
      ctx.lineTo(ox0 + shiftX, oy0);
      ctx.closePath();
      ctx.fill();

      // Main ring face armor band
      ctx.fillStyle = isFront
        ? \`rgb(\${Math.round(48 + sunFactor * 76)}, \${Math.round(70 + sunFactor * 86)}, \${Math.round(84 + sunFactor * 92)})\`
        : \`rgb(\${Math.round(24 + sunFactor * 38)}, \${Math.round(40 + sunFactor * 48)}, \${Math.round(52 + sunFactor * 54)})\`;
      ctx.beginPath();
      ctx.moveTo(ox0, oy0);
      ctx.lineTo(ox1, oy1);
      ctx.lineTo(ix1, iy1);
      ctx.lineTo(ix0, iy0);
      ctx.closePath();
      ctx.fill();

      // Curved glowing emerald biosphere glass dome viewport (recessed band inside ring face)
      const vOut = 0.86, vIn = 0.20;
      const vx0o = ix0 + (ox0 - ix0) * vOut, vy0o = iy0 + (oy0 - iy0) * vOut;
      const vx1o = ix1 + (ox1 - ix1) * vOut, vy1o = iy1 + (oy1 - iy1) * vOut;
      const vx0i = ix0 + (ox0 - ix0) * vIn,  vy0i = iy0 + (oy0 - iy0) * vIn;
      const vx1i = ix1 + (ox1 - ix1) * vIn,  vy1i = iy1 + (oy1 - iy1) * vIn;

      // Skip every 4th small rib for geodesic bay separation
      const bayIdx = i % 3;
      const bioBright = (isFront ? 0.95 : 0.62) * (0.72 + sunFactor * 0.38);
      const rG = Math.round((bayIdx === 1 ? 68 : 34) * bioBright);
      const gG = Math.round((bayIdx === 1 ? 242 : 196) * bioBright);
      const bG = Math.round((bayIdx === 1 ? 156 : 122) * bioBright);
      ctx.fillStyle = \`rgba(\${rG}, \${gG}, \${bG}, \${isFront ? 0.94 : 0.72})\`;
      ctx.beginPath();
      ctx.moveTo(vx0o, vy0o);
      ctx.lineTo(vx1o, vy1o);
      ctx.lineTo(vx1i, vy1i);
      ctx.lineTo(vx0i, vy0i);
      ctx.closePath();
      ctx.fill();

      // Bright sunlit foliage core strip inside dome
      if (isFront || i % 2 === 0) {
        ctx.strokeStyle = \`rgba(182, 255, 214, \${(isFront ? 0.68 : 0.32) * (0.6 + sunFactor * 0.5)})\`;
        ctx.lineWidth = isFront ? 2.4 : 1.4;
        ctx.beginPath();
        ctx.moveTo((vx0o + vx0i) * 0.5, (vy0o + vy0i) * 0.5);
        ctx.lineTo((vx1o + vx1i) * 0.5, (vy1o + vy1i) * 0.5);
        ctx.stroke();
      }

      // Metallic geodesic rib divider
      if (i % 2 === 0) {
        ctx.strokeStyle = isFront ? "rgba(14, 28, 36, 0.85)" : "rgba(10, 20, 28, 0.75)";
        ctx.lineWidth = 2.0;
        ctx.beginPath();
        ctx.moveTo(ox0, oy0);
        ctx.lineTo(ix0, iy0);
        ctx.stroke();
      }
    }

    // Outer & inner metallic ring bevel highlight arcs
    ctx.strokeStyle = isFront ? "rgba(210, 240, 255, 0.75)" : "rgba(120, 175, 200, 0.35)";
    ctx.lineWidth = isFront ? 2.2 : 1.4;
    ctx.beginPath();
    ctx.ellipse(ringCX, ringCY, ringRX, ringRY, 0, startA, endA);
    ctx.stroke();

    ctx.strokeStyle = isFront ? "rgba(145, 235, 200, 0.55)" : "rgba(65, 145, 120, 0.3)";
    ctx.lineWidth = 1.4;
    ctx.beginPath();
    ctx.ellipse(ringCX, ringCY, ringInnerRX, ringInnerRY, 0, startA, endA);
    ctx.stroke();

    // Soft emerald biosphere bloom aura
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    for (let k = 0; k < 6; k++) {
      const ka = startA + ((k + 0.5) / 6) * (endA - startA);
      const gx = ringCX + Math.cos(ka) * ((ringRX + ringInnerRX) * 0.5);
      const gy = ringCY + Math.sin(ka) * ((ringRY + ringInnerRY) * 0.5);
      const gr = isFront ? 58 : 42;
      const g = ctx.createRadialGradient(gx, gy, 0, gx, gy, gr);
      g.addColorStop(0, isFront ? "rgba(56, 245, 154, 0.24)" : "rgba(42, 205, 130, 0.14)");
      g.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.arc(gx, gy, gr, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.restore();
  }

  // --- PASS A: Back half of Hydroponics Ring (behind central spine) ---
  drawHydroponicsRingHalf(false);

  // --- PASS B: Aft Ion/Fusion Thruster Exhaust Plume (soft amber-white glow) ---
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  const exhaustOffsets = [[625, 0, 260, 42, 0.65], [610, -30, 175, 20, 0.42], [610, 30, 175, 20, 0.42]];
  for (const [ex, ey, len, rad, op] of exhaustOffsets) {
    const eg = ctx.createLinearGradient(ex, ey, ex + len, ey);
    eg.addColorStop(0.0, \`rgba(255, 238, 195, \${op})\`);
    eg.addColorStop(0.22, \`rgba(255, 152, 48, \${op * 0.78})\`);
    eg.addColorStop(0.55, \`rgba(220, 76, 18, \${op * 0.34})\`);
    eg.addColorStop(1.0, "rgba(0, 0, 0, 0)");
    ctx.fillStyle = eg;
    ctx.beginPath();
    ctx.moveTo(ex, ey - rad * 0.55);
    ctx.quadraticCurveTo(ex + len * 0.4, ey - rad, ex + len, ey);
    ctx.quadraticCurveTo(ex + len * 0.4, ey + rad, ex, ey + rad * 0.55);
    ctx.closePath();
    ctx.fill();
  }
  ctx.restore();

  // --- PASS C: Dorsal & Ventral Radiator / Solar Fin Arrays (behind/flanking spine) ---
  function drawRadiatorFin(x0, y0, x1, y1, x2, y2, x3, y3, isUpper) {
    drawHullPlate(
      [[x0, y0], [x1, y1], [x2, y2], [x3, y3]],
      isUpper ? "#496373" : "#1C2D3A",
      isUpper ? "#2A3E4C" : "#14222D",
      isUpper ? "#182630" : "#0D1821",
      "rgba(155, 202, 224, 0.25)"
    );
    // Thermal copper-slate louver ribs
    ctx.strokeStyle = isUpper ? "rgba(186, 146, 102, 0.38)" : "rgba(92, 148, 178, 0.22)";
    ctx.lineWidth = 1.1;
    for (let t = 0.1; t <= 0.9; t += 0.08) {
      const ax = x0 + (x1 - x0) * t, ay = y0 + (y1 - y0) * t;
      const bx = x3 + (x2 - x3) * t, by = y3 + (y2 - y3) * t;
      ctx.beginPath();
      ctx.moveTo(ax, ay); ctx.lineTo(bx, by);
      ctx.stroke();
    }
  }
  // Upper aft & mid radiator wings
  drawRadiatorFin(105, -36, 330, -34, 300, -118, 140, -104, true);
  drawRadiatorFin(345, -38, 435, -38, 415, -96, 360, -88, true);
  // Lower ventral radiator wings
  drawRadiatorFin(110, 38, 335, 36, 298, 114, 145, 98, false);
  drawRadiatorFin(350, 38, 435, 38, 412, 92, 365, 86, false);

  // --- PASS D: Forward Docking Truss & Prow Sensor Mast (x = -675 .. -360) ---
  // Forward sensor spear
  ctx.strokeStyle = "#8EB2C7";
  ctx.lineWidth = 2.2;
  ctx.beginPath();
  ctx.moveTo(-675, 0); ctx.lineTo(-550, 0);
  ctx.stroke();
  // Cross sensor vanes
  ctx.strokeStyle = "#628296";
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  ctx.moveTo(-638, -14); ctx.lineTo(-638, 14);
  ctx.moveTo(-610, -22); ctx.lineTo(-610, 22);
  ctx.moveTo(-582, -11); ctx.lineTo(-582, 11);
  ctx.stroke();

  // Forward docking truss lattice
  ctx.strokeStyle = "#486475";
  ctx.lineWidth = 2.4;
  ctx.beginPath();
  ctx.moveTo(-560, -13); ctx.lineTo(-360, -22);
  ctx.moveTo(-560, 13); ctx.lineTo(-360, 22);
  ctx.stroke();
  ctx.strokeStyle = "rgba(154, 194, 216, 0.5)";
  ctx.lineWidth = 1.2;
  for (let tx = -555; tx < -365; tx += 18) {
    const ty = 13 + ((tx + 560) / 200) * 9;
    ctx.beginPath();
    ctx.moveTo(tx, -ty); ctx.lineTo(tx + 18, ty);
    ctx.moveTo(tx, ty); ctx.lineTo(tx + 18, -ty);
    ctx.moveTo(tx, -ty); ctx.lineTo(tx, ty);
    ctx.stroke();
  }
  // Forward prow docking collar & observation bridge pod
  drawHullPlate([[-565, -18], [-530, -22], [-530, 22], [-565, 18]], "#7D9CAE", "#425A6B", "#1A2935");
  drawHullPlate([[-480, -26], [-390, -32], [-375, -16], [-375, 18], [-390, 28], [-480, 24]], "#88A8BA", "#466070", "#182733");
  // Dorsal comm dish on prow
  ctx.strokeStyle = "#9AC0D4";
  ctx.lineWidth = 1.8;
  ctx.beginPath();
  ctx.moveTo(-452, -26); ctx.lineTo(-452, -46);
  ctx.stroke();
  ctx.beginPath();
  ctx.arc(-452, -52, 11, Math.PI * 0.15, Math.PI * 0.85);
  ctx.stroke();

  // --- PASS E: Heavy Modular Central Industrial Spine (x = -385 .. +385) ---
  // Main structural spine hull
  drawHullPlate(
    [[-385, -34], [-250, -40], [-140, -44], [140, -46], [365, -42], [385, -30], [385, 32], [365, 44], [140, 48], [-140, 44], [-250, 40], [-385, 34]],
    "#8EADC0", "#455E6F", "#15232E", "rgba(195, 232, 250, 0.32)"
  );

  // Bio-ring central rotation hub & heavy bearing races (at x = -230 .. -156)
  drawHullPlate([[-232, -52], [-156, -52], [-150, -44], [-150, 44], [-156, 52], [-232, 52], [-238, 44], [-238, -44]],
    "#A6C4D6", "#536E80", "#1D2E3B", "rgba(215, 244, 255, 0.45)"
  );
  // Bearing ring grooves
  for (const bx of [-220, -206, -182, -168]) {
    ctx.strokeStyle = "rgba(12, 24, 32, 0.8)";
    ctx.lineWidth = 2.5;
    ctx.beginPath(); ctx.moveTo(bx, -51); ctx.lineTo(bx, 51); ctx.stroke();
    ctx.strokeStyle = "rgba(180, 224, 245, 0.35)";
    ctx.lineWidth = 1;
    ctx.beginPath(); ctx.moveTo(bx + 2, -50); ctx.lineTo(bx + 2, 50); ctx.stroke();
  }

  // Stepped mid-ship Habitat / Medbay / Command superstructure decks (x = -110 .. +330)
  drawHullPlate([[-110, -56], [40, -58], [60, -44], [-125, -44]], "#9CB9CA", "#5B7788", "#2B3F4E");
  drawHullPlate([[72, -64], [248, -64], [268, -46], [56, -46]], "#A8C5D6", "#607C8E", "#2C4150");
  // Dorsal bridge tower / security citadel crest
  drawHullPlate([[152, -80], [232, -80], [244, -64], [140, -64]], "#B4CFE0", "#6B889A", "#324959");

  // Ventral modular Cargo Spine freight pods (x = -105 .. +315)
  for (let i = 0; i < 6; i++) {
    const cx = -96 + i * 68;
    drawHullPlate(
      [[cx, 38], [cx + 56, 38], [cx + 52, 62], [cx + 4, 62]],
      "#526B7C", "#293C4A", "#101C26", "rgba(130, 184, 212, 0.25)"
    );
    // Pod rib seam
    ctx.strokeStyle = "rgba(10, 18, 26, 0.7)";
    ctx.lineWidth = 1.5;
    ctx.beginPath(); ctx.moveTo(cx + 28, 39); ctx.lineTo(cx + 28, 61); ctx.stroke();
  }

  // Armored bulkhead ribs & panel lines across central spine
  for (let rx = -350; rx <= 355; rx += 34) {
    if (rx > -238 && rx < -150) continue;
    ctx.strokeStyle = "rgba(10, 20, 28, 0.65)";
    ctx.lineWidth = 1.8;
    ctx.beginPath(); ctx.moveTo(rx, -42); ctx.lineTo(rx, 42); ctx.stroke();
    ctx.strokeStyle = "rgba(195, 232, 250, 0.22)";
    ctx.lineWidth = 0.9;
    ctx.beginPath(); ctx.moveTo(rx + 2, -41); ctx.lineTo(rx + 2, 41); ctx.stroke();
  }
  // Horizontal spine deck armor seam & sunlit top highlight
  ctx.strokeStyle = "rgba(225, 245, 255, 0.52)";
  ctx.lineWidth = 1.6;
  ctx.beginPath(); ctx.moveTo(-380, -34); ctx.lineTo(365, -42); ctx.stroke();
  // Cool planetshine cyan bounce light along underside keel
  ctx.strokeStyle = "rgba(88, 210, 250, 0.42)";
  ctx.lineWidth = 1.8;
  ctx.beginPath(); ctx.moveTo(-375, 34); ctx.lineTo(360, 44); ctx.stroke();

  // Illuminated Habitat / Medbay / Spine viewport strips (tiny crisp sci-fi window arrays)
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  for (let wx = -100; wx <= 310; wx += 11) {
    if (wx > 38 && wx < 76) continue;
    const isCyan = (wx > 80 && wx < 185);
    ctx.fillStyle = isCyan ? "rgba(110, 236, 255, 0.85)" : "rgba(255, 230, 178, 0.78)";
    ctx.fillRect(wx, -52, 6, 2.2);
    if (wx % 22 === 0) ctx.fillRect(wx, -16, 8, 2);
    if (wx > -85 && wx < 280) {
      ctx.fillStyle = "rgba(100, 224, 248, 0.55)";
      ctx.fillRect(wx, 10, 5, 1.8);
    }
  }
  // Command bridge glowing cyan viewport strip
  ctx.fillStyle = "rgba(140, 242, 255, 0.95)";
  ctx.fillRect(162, -73, 58, 3.2);
  ctx.restore();

  // --- PASS F: Massive Aft Glowing Amber-Orange Fusion Reactor Cylinder & Engine Bell Array ---
  // Reactor armored containment drum (x = 375 .. 548)
  drawHullPlate(
    [[375, -52], [545, -54], [556, -42], [556, 42], [545, 54], [375, 52], [368, 40], [368, -40]],
    "#6B7E8C", "#334452", "#141F28", "rgba(255, 184, 120, 0.35)"
  );

  // Glowing molten amber-orange plasma core slots visible between heavy dark containment rings!
  const plasmaSlots = [398, 424, 450, 476, 502, 524];
  ctx.save();
  // Ambient amber wash on reactor casing
  ctx.globalCompositeOperation = "lighter";
  const rGlow = ctx.createRadialGradient(462, 0, 12, 462, 0, 118);
  rGlow.addColorStop(0.0, "rgba(255, 160, 52, 0.55)");
  rGlow.addColorStop(0.45, "rgba(245, 96, 22, 0.28)");
  rGlow.addColorStop(1.0, "rgba(0, 0, 0, 0)");
  ctx.fillStyle = rGlow;
  ctx.beginPath();
  ctx.arc(462, 0, 118, 0, Math.PI * 2);
  ctx.fill();
  ctx.restore();

  for (const sx of plasmaSlots) {
    // Recessed plasma slot glow
    const pg = ctx.createLinearGradient(sx, -44, sx, 44);
    pg.addColorStop(0.0, "#A83208");
    pg.addColorStop(0.22, "#FF7A1A");
    pg.addColorStop(0.50, "#FFF2C6");
    pg.addColorStop(0.78, "#FF7A1A");
    pg.addColorStop(1.0, "#8A2404");
    ctx.fillStyle = pg;
    ctx.fillRect(sx, -41, 13, 82);

    // Dark radiation baffle bars crossing slot
    ctx.fillStyle = "#19232C";
    ctx.fillRect(sx - 3, -46, 5, 92);
    ctx.fillRect(sx + 11, -46, 5, 92);
    ctx.fillRect(sx, -16, 13, 4);
    ctx.fillRect(sx, 12, 13, 4);
  }
  // Reactor upper/lower armored cap beams
  drawHullPlate([[376, -56], [546, -56], [546, -42], [376, -42]], "#8FA4B2", "#4C5E6B", "#26333D", "rgba(255,210,165,0.35)");
  drawHullPlate([[376, 42], [546, 42], [546, 56], [376, 56]], "#4A5965", "#24313B", "#101820", "rgba(255,150,80,0.25)");

  // Engine Bell Array (x = 554 .. 632)
  function drawEngineBell(bx, by, len, rStart, rEnd) {
    drawHullPlate(
      [[bx, by - rStart], [bx + len, by - rEnd], [bx + len, by + rEnd], [bx, by + rStart]],
      "#7E8E9B", "#3A4956", "#162029", "rgba(255, 198, 138, 0.42)"
    );
    // Incandescent inner nozzle plasma ring
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    const ng = ctx.createRadialGradient(bx + len, by, 1, bx + len, by, rEnd * 1.15);
    ng.addColorStop(0.0, "rgba(255, 250, 232, 0.98)");
    ng.addColorStop(0.45, "rgba(255, 158, 54, 0.85)");
    ng.addColorStop(0.85, "rgba(235, 76, 18, 0.35)");
    ng.addColorStop(1.0, "rgba(0,0,0,0)");
    ctx.fillStyle = ng;
    ctx.beginPath();
    ctx.ellipse(bx + len, by, rEnd * 0.42, rEnd * 0.95, 0, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }
  drawEngineBell(552, -32, 58, 13, 21);
  drawEngineBell(552, 32, 58, 13, 21);
  drawEngineBell(554, 0, 74, 21, 33);

  // --- PASS G: Front half of Hydroponics Ring (occludes central spine for true 3D depth!) ---
  drawHydroponicsRingHalf(true);

  // Subtle emerald spill glow from ring onto adjacent spine plating
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  const spill = ctx.createRadialGradient(-145, 0, 10, -145, 0, 130);
  spill.addColorStop(0, "rgba(62, 235, 152, 0.16)");
  spill.addColorStop(1, "rgba(0,0,0,0)");
  ctx.fillStyle = spill;
  ctx.fillRect(-275, -130, 260, 260);
  ctx.restore();

  // --- PASS H: Crisp Navigation Beacons & Specular Glints ---
  glowDot(-672, 0, 2.3, "#E6FBFF", "68, 224, 255", 0.9);
  glowDot(-552, -21, 2.0, "#FFF0D0", "255, 178, 72", 0.85);
  glowDot(-452, -52, 1.9, "#D8FAFF", "68, 224, 255", 0.85);
  glowDot(-195, -194, 2.1, "#D8FFE8", "86, 255, 168", 0.85);
  glowDot(-195, 194, 2.1, "#D8FFE8", "86, 255, 168", 0.85);
  glowDot(192, -80, 2.0, "#E0FBFF", "72, 226, 255", 0.85);
  glowDot(300, -118, 1.9, "#FFD8B8", "255, 118, 64", 0.85);
  glowDot(298, 114, 1.9, "#FFD8B8", "255, 118, 64", 0.85);
  glowDot(548, -54, 2.2, "#FFE5B8", "255, 150, 56", 0.9);

  ctx.restore(); // end ship transform

  // 6. Clean dark gradient vignettes on far-left & far-right edges for 100% UI text legibility
  const leftVig = ctx.createLinearGradient(0, 0, 440, 0);
  leftVig.addColorStop(0.0, "rgba(4, 9, 14, 0.94)");
  leftVig.addColorStop(0.42, "rgba(4, 10, 16, 0.68)");
  leftVig.addColorStop(0.75, "rgba(5, 12, 19, 0.22)");
  leftVig.addColorStop(1.0, "rgba(5, 12, 19, 0.0)");
  ctx.fillStyle = leftVig;
  ctx.fillRect(0, 0, 440, H);

  const rightVig = ctx.createLinearGradient(W, 0, W - 430, 0);
  rightVig.addColorStop(0.0, "rgba(4, 9, 14, 0.94)");
  rightVig.addColorStop(0.40, "rgba(4, 10, 16, 0.64)");
  rightVig.addColorStop(0.74, "rgba(5, 12, 19, 0.20)");
  rightVig.addColorStop(1.0, "rgba(5, 12, 19, 0.0)");
  ctx.fillStyle = rightVig;
  ctx.fillRect(W - 430, 0, 430, H);

  // Subtle top/bottom framing vignette
  const vertVig = ctx.createLinearGradient(0, 0, 0, H);
  vertVig.addColorStop(0.0, "rgba(3, 8, 13, 0.42)");
  vertVig.addColorStop(0.16, "rgba(3, 8, 13, 0.0)");
  vertVig.addColorStop(0.82, "rgba(3, 8, 13, 0.0)");
  vertVig.addColorStop(1.0, "rgba(3, 8, 13, 0.52)");
  ctx.fillStyle = vertVig;
  ctx.fillRect(0, 0, W, H);
})();
</script>
</body>
</html>`;
}

// ============================================================================
// 2. CUTAWAY MAP: T_UI_HeliosArc_CutawayMap.png (1600 x 720) — NO TEXT LABELS!
// ============================================================================
function buildCutawayMapHtml() {
  return `<!doctype html>
<html>
<head><meta charset="utf-8"><style>
  html, body { margin: 0; padding: 0; width: 1600px; height: 720px; overflow: hidden; background: #07111A; }
  canvas { display: block; width: 1600px; height: 720px; }
</style></head>
<body>
<canvas id="c" width="1600" height="720"></canvas>
<script>
(() => {
  const W = 1600, H = 720;
  const canvas = document.getElementById("c");
  const ctx = canvas.getContext("2d");

  const U = (u) => u * W;
  const V = (v) => v * H;

  // 1. Dark tactical blueprint backdrop (#07111A + subtle radial hull glow + space shadow)
  const bg = ctx.createRadialGradient(U(0.50), V(0.50), 80, U(0.50), V(0.50), 880);
  bg.addColorStop(0.0, "#0C1E2D");
  bg.addColorStop(0.55, "#07121C");
  bg.addColorStop(1.0, "#040A10");
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, W, H);

  // Ultra-subtle architectural blueprint gridlines
  ctx.strokeStyle = "rgba(76, 178, 214, 0.045)";
  ctx.lineWidth = 1;
  for (let x = 0; x <= W; x += 40) {
    ctx.beginPath(); ctx.moveTo(x + 0.5, 0); ctx.lineTo(x + 0.5, H); ctx.stroke();
  }
  for (let y = 0; y <= H; y += 40) {
    ctx.beginPath(); ctx.moveTo(0, y + 0.5); ctx.lineTo(W, y + 0.5); ctx.stroke();
  }
  ctx.strokeStyle = "rgba(88, 198, 232, 0.085)";
  for (let x = 0; x <= W; x += 160) {
    ctx.beginPath(); ctx.moveTo(x + 0.5, 0); ctx.lineTo(x + 0.5, H); ctx.stroke();
  }
  for (let y = 0; y <= H; y += 160) {
    ctx.beginPath(); ctx.moveTo(0, y + 0.5); ctx.lineTo(W, y + 0.5); ctx.stroke();
  }

  // Faint blueprint centerlines & calibration ticks (no text!)
  ctx.strokeStyle = "rgba(96, 206, 240, 0.11)";
  ctx.setLineDash([8, 8]);
  ctx.beginPath();
  ctx.moveTo(24, V(0.52)); ctx.lineTo(W - 24, V(0.52));
  ctx.stroke();
  ctx.setLineDash([]);

  // Outer blueprint frame corner brackets & ruler ticks
  ctx.strokeStyle = "rgba(96, 206, 240, 0.20)";
  ctx.lineWidth = 1.5;
  for (let x = 80; x <= W - 80; x += 80) {
    ctx.beginPath();
    ctx.moveTo(x, 12); ctx.lineTo(x, 20);
    ctx.moveTo(x, H - 12); ctx.lineTo(x, H - 20);
    ctx.stroke();
  }

  // Helper: rounded chamfered polygon path
  function poly(pts) {
    ctx.beginPath();
    pts.forEach(([x, y], i) => i === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y));
    ctx.closePath();
  }

  // Soft cast drop-shadow beneath entire ship cutaway
  ctx.save();
  ctx.shadowColor = "rgba(0, 0, 0, 0.85)";
  ctx.shadowBlur = 34;
  ctx.shadowOffsetY = 10;

  // --------------------------------------------------------------------------
  // 2. OUTER HULL SILHOUETTE (Forward/Mid Spine + Aft High-Security Citadel)
  // --------------------------------------------------------------------------
  // Mid/Forward Spine hull (u=0.33..0.67, v=0.16..0.86) + neck into Bio-Ring hub
  const spineOuter = [
    [U(0.28), V(0.41)],
    [U(0.33), V(0.35)],
    [U(0.35), V(0.18)],
    [U(0.38), V(0.15)],
    [U(0.66), V(0.15)],
    [U(0.68), V(0.17)],
    [U(0.68), V(0.85)],
    [U(0.66), V(0.87)],
    [U(0.38), V(0.87)],
    [U(0.35), V(0.84)],
    [U(0.33), V(0.67)],
    [U(0.28), V(0.61)],
  ];
  poly(spineOuter);
  const spineGrad = ctx.createLinearGradient(U(0.33), V(0.15), U(0.68), V(0.87));
  spineGrad.addColorStop(0.0, "#1D3140");
  spineGrad.addColorStop(0.45, "#152532");
  spineGrad.addColorStop(1.0, "#0F1C27");
  ctx.fillStyle = spineGrad;
  ctx.fill();

  // Aft High-Security & Reactor Section hull (u=0.67..0.96, v=0.14..0.86)
  const aftOuter = [
    [U(0.67), V(0.16)],
    [U(0.70), V(0.13)],
    [U(0.89), V(0.13)],
    [U(0.935), V(0.20)],
    [U(0.955), V(0.36)],
    [U(0.955), V(0.68)],
    [U(0.930), V(0.82)],
    [U(0.88), V(0.87)],
    [U(0.70), V(0.87)],
    [U(0.67), V(0.84)],
  ];
  poly(aftOuter);
  const aftGrad = ctx.createLinearGradient(U(0.67), V(0.13), U(0.96), V(0.87));
  aftGrad.addColorStop(0.0, "#2B1B24");
  aftGrad.addColorStop(0.50, "#1F161E");
  aftGrad.addColorStop(1.0, "#151D29");
  ctx.fillStyle = aftGrad;
  ctx.fill();
  ctx.restore(); // end outer cast shadow

  // Aft fusion engine nozzle bells protruding cleanly at u=0.955..0.985
  function drawTopDownBell(yNorm, halfH) {
    const x0 = U(0.948), x1 = U(0.982), y = V(yNorm);
    poly([[x0, y - halfH * 0.72], [x1, y - halfH], [x1, y + halfH], [x0, y + halfH * 0.72]]);
    const g = ctx.createLinearGradient(x0, y - halfH, x0, y + halfH);
    g.addColorStop(0, "#46383E");
    g.addColorStop(0.5, "#261E24");
    g.addColorStop(1, "#141016");
    ctx.fillStyle = g;
    ctx.fill();
    ctx.strokeStyle = "rgba(255, 168, 96, 0.45)";
    ctx.lineWidth = 1.5;
    ctx.stroke();

    // Soft exhaust glow
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    const eg = ctx.createRadialGradient(x1, y, 2, x1 + 14, y, halfH * 1.4);
    eg.addColorStop(0, "rgba(255, 190, 96, 0.55)");
    eg.addColorStop(0.5, "rgba(240, 88, 28, 0.20)");
    eg.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = eg;
    ctx.beginPath();
    ctx.arc(x1 + 6, y, halfH * 1.4, 0, Math.PI * 2);
    ctx.fill();
    ctx.restore();
  }
  drawTopDownBell(0.39, 26);
  drawTopDownBell(0.52, 36);
  drawTopDownBell(0.65, 26);

  // Hull armor outer trim strokes
  poly(spineOuter);
  ctx.strokeStyle = "rgba(116, 192, 224, 0.42)";
  ctx.lineWidth = 2.4;
  ctx.stroke();

  poly(aftOuter);
  ctx.strokeStyle = "rgba(218, 92, 108, 0.48)";
  ctx.lineWidth = 2.4;
  ctx.stroke();

  // Dorsal & ventral exterior armor fins / docking sponsons
  const sponsons = [
    [[U(0.41), V(0.15)], [U(0.51), V(0.115)], [U(0.61), V(0.115)], [U(0.64), V(0.15)]],
    [[U(0.41), V(0.87)], [U(0.51), V(0.905)], [U(0.61), V(0.905)], [U(0.64), V(0.87)]],
    [[U(0.73), V(0.13)], [U(0.78), V(0.095)], [U(0.85), V(0.095)], [U(0.88), V(0.13)]],
    [[U(0.73), V(0.87)], [U(0.78), V(0.905)], [U(0.85), V(0.905)], [U(0.88), V(0.87)]],
  ];
  for (const pts of sponsons) {
    poly(pts);
    ctx.fillStyle = "#162430";
    ctx.fill();
    ctx.strokeStyle = "rgba(112, 178, 206, 0.34)";
    ctx.lineWidth = 1.4;
    ctx.stroke();
  }

  // --------------------------------------------------------------------------
  // 3. INTERNAL ARCHITECTURAL COMPARTMENTS (Forward/Mid Spine + Aft Section)
  // --------------------------------------------------------------------------
  function drawBay(x0, y0, w, h, fillTop, fillBot, borderCol, accentCol) {
    const g = ctx.createLinearGradient(x0, y0, x0, y0 + h);
    g.addColorStop(0, fillTop);
    g.addColorStop(1, fillBot);
    ctx.fillStyle = g;
    ctx.fillRect(x0, y0, w, h);

    // Subtle interior deck grating / rib lines
    ctx.strokeStyle = "rgba(255, 255, 255, 0.04)";
    ctx.lineWidth = 1;
    for (let gx = x0 + 18; gx < x0 + w; gx += 18) {
      ctx.beginPath(); ctx.moveTo(gx, y0 + 2); ctx.lineTo(gx, y0 + h - 2); ctx.stroke();
    }
    for (let gy = y0 + 18; gy < y0 + h; gy += 18) {
      ctx.beginPath(); ctx.moveTo(x0 + 2, gy); ctx.lineTo(x0 + w - 2, gy); ctx.stroke();
    }

    // Thick structural bulkhead frame
    ctx.strokeStyle = borderCol;
    ctx.lineWidth = 2.2;
    ctx.strokeRect(x0, y0, w, h);

    // Inner ambient accent glow strip
    if (accentCol) {
      ctx.strokeStyle = accentCol;
      ctx.lineWidth = 1.2;
      ctx.strokeRect(x0 + 5, y0 + 5, w - 10, h - 10);
    }
  }

  // --- Forward Spine Bays (u = 0.355 .. 0.495) ---
  // Maintenance Bay around (0.42, 0.26) -> (672, 187)
  drawBay(U(0.365), V(0.18), U(0.13), V(0.19), "#192A34", "#101D26", "#466B7D", "rgba(242, 182, 82, 0.28)");
  // Machinery pads & gantry rails inside Maintenance Bay
  ctx.fillStyle = "#263B48";
  ctx.fillRect(U(0.382), V(0.205), U(0.036), V(0.05));
  ctx.fillRect(U(0.438), V(0.205), U(0.042), V(0.05));
  ctx.strokeStyle = "rgba(245, 190, 92, 0.42)";
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.moveTo(U(0.375), V(0.275)); ctx.lineTo(U(0.485), V(0.275));
  ctx.moveTo(U(0.375), V(0.335)); ctx.lineTo(U(0.485), V(0.335));
  ctx.stroke();

  // Transit Concourse around (0.38, 0.52) -> (608, 374)
  drawBay(U(0.338), V(0.425), U(0.157), V(0.19), "#122B36", "#0B1E28", "#3D7E94", "rgba(56, 224, 210, 0.35)");

  // Reclamation Plant around (0.42, 0.78) -> (672, 562)
  drawBay(U(0.365), V(0.665), U(0.13), V(0.18), "#132928", "#0C1C1C", "#396D68", "rgba(62, 216, 152, 0.30)");
  // Circular filtration vats inside Reclamation Plant
  for (const vx of [0.392, 0.425, 0.460]) {
    ctx.beginPath();
    ctx.arc(U(vx), V(0.755), 18, 0, Math.PI * 2);
    ctx.fillStyle = "#183935";
    ctx.fill();
    ctx.strokeStyle = "rgba(74, 226, 162, 0.48)";
    ctx.lineWidth = 1.8;
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(U(vx), V(0.755), 8, 0, Math.PI * 2);
    ctx.fillStyle = "rgba(64, 228, 160, 0.35)";
    ctx.fill();
  }

  // --- Mid-Ship Pressurized Blue-Tinted Decks (u = 0.510 .. 0.655) ---
  // Hab Terrace around (0.58, 0.26) -> (928, 187)
  drawBay(U(0.512), V(0.18), U(0.145), V(0.19), "#162C42", "#0E1E30", "#4A80AD", "rgba(96, 188, 255, 0.34)");
  // Symmetrical residential quad pods
  for (let r = 0; r < 2; r++) {
    for (let c = 0; c < 4; c++) {
      ctx.fillStyle = "rgba(78, 158, 224, 0.16)";
      ctx.fillRect(U(0.524 + c * 0.031), V(0.20 + r * 0.075), U(0.025), V(0.055));
      ctx.strokeStyle = "rgba(116, 200, 255, 0.34)";
      ctx.lineWidth = 1;
      ctx.strokeRect(U(0.524 + c * 0.031), V(0.20 + r * 0.075), U(0.025), V(0.055));
    }
  }

  // Medbay Quarantine around (0.58, 0.52) -> (928, 374)
  drawBay(U(0.512), V(0.425), U(0.145), V(0.19), "#133046", "#0B2032", "#4890BF", "rgba(92, 220, 255, 0.42)");
  // Quarantine isolation bays & central triage ring
  ctx.strokeStyle = "rgba(108, 228, 255, 0.48)";
  ctx.lineWidth = 1.6;
  ctx.beginPath();
  ctx.arc(U(0.584), V(0.52), 26, 0, Math.PI * 2);
  ctx.stroke();
  for (const qx of [0.526, 0.620]) {
    ctx.fillStyle = "rgba(84, 212, 248, 0.15)";
    ctx.fillRect(U(qx), V(0.45), U(0.024), V(0.14));
  }

  // Cargo Spine around (0.58, 0.78) -> (928, 562)
  drawBay(U(0.512), V(0.665), U(0.145), V(0.18), "#152638", "#0E1A28", "#486E8C", "rgba(118, 178, 224, 0.30)");
  // Armored freight container rows
  for (let r = 0; r < 2; r++) {
    for (let c = 0; c < 4; c++) {
      ctx.fillStyle = "#1E3448";
      ctx.fillRect(U(0.524 + c * 0.031), V(0.686 + r * 0.072), U(0.024), V(0.052));
      ctx.strokeStyle = "rgba(148, 198, 232, 0.32)";
      ctx.lineWidth = 1;
      ctx.strokeRect(U(0.524 + c * 0.031), V(0.686 + r * 0.072), U(0.024), V(0.052));
    }
  }

  // --- Aft High-Security Citadel, Reactor Core, Command Deck & Cryo Vaults ---
  // Security Citadel around (0.73, 0.22) -> (1168, 158)
  drawBay(U(0.685), V(0.155), U(0.115), V(0.185), "#331924", "#211018", "#9E3B4C", "rgba(244, 82, 102, 0.38)");
  // Reinforced citadel bastion bulkheads
  ctx.strokeStyle = "rgba(248, 92, 112, 0.44)";
  ctx.lineWidth = 1.6;
  ctx.strokeRect(U(0.702), V(0.185), U(0.08), V(0.125));

  // Command Deck around (0.87, 0.28) -> (1392, 202)
  drawBay(U(0.815), V(0.165), U(0.105), V(0.205), "#2F1C28", "#1D121B", "#9A4558", "rgba(242, 112, 128, 0.40)");
  // Command bridge angled tactical deck geometry
  poly([[U(0.832), V(0.20)], [U(0.896), V(0.22)], [U(0.906), V(0.28)], [U(0.896), V(0.34)], [U(0.832), V(0.34)]]);
  ctx.fillStyle = "rgba(232, 92, 112, 0.14)";
  ctx.fill();
  ctx.strokeStyle = "rgba(255, 134, 146, 0.45)";
  ctx.lineWidth = 1.5;
  ctx.stroke();

  // Cryo Vaults around (0.84, 0.79) -> (1344, 569) — frosted-steel icy cyan lower bay!
  drawBay(U(0.725), V(0.685), U(0.188), V(0.16), "#152D3F", "#0D1E2E", "#5A9EBD", "rgba(136, 232, 255, 0.44)");
  // Frosted cryo stasis pod grid
  for (let r = 0; r < 2; r++) {
    for (let c = 0; c < 8; c++) {
      const px = U(0.740 + c * 0.0205);
      const py = V(0.710 + r * 0.064);
      ctx.fillStyle = "rgba(156, 238, 255, 0.24)";
      ctx.fillRect(px, py, U(0.013), V(0.044));
      ctx.strokeStyle = "rgba(196, 246, 255, 0.60)";
      ctx.lineWidth = 1;
      ctx.strokeRect(px, py, U(0.013), V(0.044));
    }
  }

  // --------------------------------------------------------------------------
  // 4. GLOWING GREEN/CYAN CORRIDOR CONDUITS CONNECTING ALL DECKS
  // --------------------------------------------------------------------------
  ctx.save();
  ctx.globalCompositeOperation = "lighter";

  function conduitLine(x1, y1, x2, y2, col, width = 3.2) {
    ctx.strokeStyle = col;
    ctx.lineWidth = width + 4;
    ctx.globalAlpha = 0.22;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
    ctx.lineWidth = width;
    ctx.globalAlpha = 0.85;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
  }

  // Main central Transit Concourse mag-rail corridor (Bio-Ring Hub -> Medbay -> Reactor)
  conduitLine(U(0.24), V(0.51), U(0.73), V(0.51), "#36E4C8", 3.0);
  conduitLine(U(0.24), V(0.53), U(0.73), V(0.53), "#38C8F2", 2.6);

  // Vertical deck connectors (Forward Spine & Mid Spine)
  conduitLine(U(0.425), V(0.28), U(0.425), V(0.75), "#3CE0B8", 2.6);
  conduitLine(U(0.584), V(0.28), U(0.584), V(0.75), "#52B8FF", 2.6);

  // Cross-deck horizontal corridors (upper & lower decks)
  conduitLine(U(0.43), V(0.265), U(0.73), V(0.265), "#48C8D8", 2.0);
  conduitLine(U(0.43), V(0.755), U(0.74), V(0.755), "#48C8D8", 2.0);

  // Aft security/command/cryo conduits
  conduitLine(U(0.74), V(0.26), U(0.86), V(0.26), "#F26478", 2.2);
  conduitLine(U(0.84), V(0.32), U(0.84), V(0.72), "#78D8FF", 2.0);
  ctx.restore();

  // --------------------------------------------------------------------------
  // 5. MOLTEN-ORANGE PLASMA REACTOR CORE (u=0.76..0.83, v=0.52) & ANNULUS (0.84, 0.53)
  // --------------------------------------------------------------------------
  const rcx = U(0.795), rcy = V(0.52);
  // Reactor Annulus armored chamber wrapping around core toward (0.84, 0.53)
  drawBay(U(0.715), V(0.395), U(0.215), V(0.25), "#2E1A18", "#1C1112", "#B85430", "rgba(255, 138, 52, 0.42)");

  // Concentric annulus walkway ring extending around (0.795, 0.52) to (0.84, 0.53)
  ctx.save();
  ctx.strokeStyle = "#5C3528";
  ctx.lineWidth = 18;
  ctx.beginPath();
  ctx.arc(rcx, rcy, 74, 0, Math.PI * 2);
  ctx.stroke();
  ctx.strokeStyle = "rgba(255, 152, 66, 0.55)";
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.arc(rcx, rcy, 83, 0, Math.PI * 2);
  ctx.arc(rcx, rcy, 65, 0, Math.PI * 2);
  ctx.stroke();

  // Outer ambient plasma bloom
  ctx.globalCompositeOperation = "lighter";
  const pAura = ctx.createRadialGradient(rcx, rcy, 6, rcx, rcy, 128);
  pAura.addColorStop(0.0, "rgba(255, 246, 206, 0.96)");
  pAura.addColorStop(0.22, "rgba(255, 156, 46, 0.85)");
  pAura.addColorStop(0.48, "rgba(235, 76, 18, 0.42)");
  pAura.addColorStop(0.78, "rgba(180, 38, 12, 0.14)");
  pAura.addColorStop(1.0, "rgba(0,0,0,0)");
  ctx.fillStyle = pAura;
  ctx.beginPath();
  ctx.arc(rcx, rcy, 128, 0, Math.PI * 2);
  ctx.fill();
  ctx.restore();

  // Reactor magnetic containment coils & hot molten plasma sphere
  ctx.beginPath();
  ctx.arc(rcx, rcy, 54, 0, Math.PI * 2);
  ctx.fillStyle = "#2A1512";
  ctx.fill();
  ctx.strokeStyle = "#FF9238";
  ctx.lineWidth = 3;
  ctx.stroke();

  const coreGrad = ctx.createRadialGradient(rcx, rcy, 4, rcx, rcy, 44);
  coreGrad.addColorStop(0.0, "#FFFCE8");
  coreGrad.addColorStop(0.35, "#FFC952");
  coreGrad.addColorStop(0.72, "#F26419");
  coreGrad.addColorStop(1.0, "#8C1E08");
  ctx.fillStyle = coreGrad;
  ctx.beginPath();
  ctx.arc(rcx, rcy, 44, 0, Math.PI * 2);
  ctx.fill();

  // Containment spokes & plasma feeder conduits to aft engines
  for (let i = 0; i < 8; i++) {
    const a = (i / 8) * Math.PI * 2;
    ctx.strokeStyle = "#231414";
    ctx.lineWidth = 5;
    ctx.beginPath();
    ctx.moveTo(rcx + Math.cos(a) * 24, rcy + Math.sin(a) * 24);
    ctx.lineTo(rcx + Math.cos(a) * 58, rcy + Math.sin(a) * 58);
    ctx.stroke();
  }
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  ctx.strokeStyle = "rgba(255, 148, 48, 0.72)";
  ctx.lineWidth = 3.5;
  ctx.beginPath();
  ctx.moveTo(rcx + 54, rcy); ctx.lineTo(U(0.95), V(0.52));
  ctx.moveTo(rcx + 42, rcy - 34); ctx.lineTo(U(0.95), V(0.39));
  ctx.moveTo(rcx + 42, rcy + 34); ctx.lineTo(U(0.95), V(0.65));
  ctx.stroke();
  ctx.restore();

  // --------------------------------------------------------------------------
  // 6. LEFT BIO-RING (center u=0.20, v=0.50; outer rx=0.17, ry=0.41)
  //    + Hydroponics Ring (0.20, 0.24) + Agronomy Vault (0.09, 0.56)
  // --------------------------------------------------------------------------
  const bcx = U(0.20), bcy = V(0.50);
  const brx = U(0.17), bry = V(0.41); // 272 x 295 px
  const irx = brx * 0.55, iry = bry * 0.55; // inner torus edge ~ 150 x 162 px

  // Bio-ring cast shadow
  ctx.save();
  ctx.shadowColor = "rgba(0, 0, 0, 0.85)";
  ctx.shadowBlur = 30;
  ctx.shadowOffsetY = 8;

  // 8 structural radial spokes connecting hub to outer ring
  for (let s = 0; s < 8; s++) {
    const a = (s / 8) * Math.PI * 2;
    const x1 = bcx + Math.cos(a) * 48, y1 = bcy + Math.sin(a) * 48;
    const x2 = bcx + Math.cos(a) * (irx + 12), y2 = bcy + Math.sin(a) * (iry + 12);
    ctx.strokeStyle = "#243B4A";
    ctx.lineWidth = 14;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
    ctx.strokeStyle = "#487086";
    ctx.lineWidth = 3;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
    // Glowing green-cyan radial transit line inside spoke
    ctx.strokeStyle = "rgba(64, 232, 168, 0.58)";
    ctx.lineWidth = 1.6;
    ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke();
  }

  // Outer Bio-Ring metallic hull annulus (even-odd fill)
  ctx.beginPath();
  ctx.ellipse(bcx, bcy, brx, bry, 0, 0, Math.PI * 2);
  ctx.ellipse(bcx, bcy, irx, iry, 0, 0, Math.PI * 2, true);
  const ringHull = ctx.createRadialGradient(bcx, bcy, irx, bcx, bcy, brx);
  ringHull.addColorStop(0.0, "#1D3642");
  ringHull.addColorStop(0.20, "#122926");
  ringHull.addColorStop(0.82, "#15322C");
  ringHull.addColorStop(1.0, "#294654");
  ctx.fillStyle = ringHull;
  ctx.fill("evenodd");
  ctx.restore();

  // Lush glowing emerald hydroponic terraces inside the ring band
  const segs = 36;
  for (let i = 0; i < segs; i++) {
    const a0 = (i / segs) * Math.PI * 2 + 0.018;
    const a1 = ((i + 1) / segs) * Math.PI * 2 - 0.018;
    const aMid = (a0 + a1) * 0.5;
    // Slightly emphasize sunlit emerald glow around upper/outer/lower arcs (Hydroponics Ring at top!)
    const isPortVaultZone = Math.cos(aMid) < -0.78 && Math.sin(aMid) > -0.15 && Math.sin(aMid) < 0.65;
    const rO = 0.90, rI = 0.64;

    ctx.beginPath();
    ctx.ellipse(bcx, bcy, brx * rO, bry * rO, 0, a0, a1);
    ctx.ellipse(bcx, bcy, brx * rI, bry * rI, 0, a1, a0, true);
    ctx.closePath();

    if (isPortVaultZone) {
      ctx.fillStyle = "rgba(42, 134, 108, 0.45)";
    } else {
      const topBoost = Math.sin(aMid) < 0 ? 1.18 : 0.92;
      const gVal = Math.min(255, Math.round((155 + (i % 2) * 32) * topBoost));
      ctx.fillStyle = \`rgba(32, \${gVal}, 106, 0.62)\`;
    }
    ctx.fill();

    // Inner lush terrace concentric contour line
    ctx.strokeStyle = isPortVaultZone ? "rgba(130, 224, 194, 0.35)" : "rgba(138, 255, 190, 0.55)";
    ctx.lineWidth = 1.4;
    ctx.beginPath();
    ctx.ellipse(bcx, bcy, brx * 0.77, bry * 0.77, 0, a0, a1);
    ctx.stroke();

    // Radial curved glass dome bulkhead rib
    ctx.strokeStyle = "rgba(16, 36, 44, 0.90)";
    ctx.lineWidth = 2.6;
    ctx.beginPath();
    ctx.moveTo(bcx + Math.cos(a0) * irx, bcy + Math.sin(a0) * iry);
    ctx.lineTo(bcx + Math.cos(a0) * brx, bcy + Math.sin(a0) * bry);
    ctx.stroke();
  }

  // Soft sunlit emerald glow aura around Hydroponics Ring (0.20, 0.24) & outer arcs
  ctx.save();
  ctx.globalCompositeOperation = "lighter";
  for (let k = 0; k < 12; k++) {
    const a = (k / 12) * Math.PI * 2;
    const gx = bcx + Math.cos(a) * (brx * 0.77);
    const gy = bcy + Math.sin(a) * (bry * 0.77);
    const g = ctx.createRadialGradient(gx, gy, 0, gx, gy, 62);
    g.addColorStop(0, "rgba(62, 245, 152, 0.20)");
    g.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = g;
    ctx.beginPath(); ctx.arc(gx, gy, 62, 0, Math.PI * 2); ctx.fill();
  }
  ctx.restore();

  // Crisp outer & inner ring structural rim strokes
  ctx.strokeStyle = "rgba(120, 212, 224, 0.62)";
  ctx.lineWidth = 2.8;
  ctx.beginPath(); ctx.ellipse(bcx, bcy, brx, bry, 0, 0, Math.PI * 2); ctx.stroke();
  ctx.strokeStyle = "rgba(88, 224, 178, 0.55)";
  ctx.lineWidth = 2.0;
  ctx.beginPath(); ctx.ellipse(bcx, bcy, irx, iry, 0, 0, Math.PI * 2); ctx.stroke();

  // Heavy Armored Outer Port Vault right at Agronomy Vault (u=0.09, v=0.56 -> 144, 403)
  const avx = U(0.09), avy = V(0.56);
  const vaultPts = [
    [avx - 66, avy - 52],
    [avx + 34, avy - 60],
    [avx + 54, avy - 36],
    [avx + 54, avy + 38],
    [avx + 34, avy + 60],
    [avx - 66, avy + 52],
    [avx - 82, avy + 28],
    [avx - 82, avy - 28],
  ];
  poly(vaultPts);
  const vaultGrad = ctx.createLinearGradient(avx - 82, avy - 60, avx + 54, avy + 60);
  vaultGrad.addColorStop(0, "#243F46");
  vaultGrad.addColorStop(0.5, "#162A30");
  vaultGrad.addColorStop(1, "#0E1C22");
  ctx.fillStyle = vaultGrad;
  ctx.fill();
  ctx.strokeStyle = "rgba(116, 228, 194, 0.72)";
  ctx.lineWidth = 2.6;
  ctx.stroke();

  // Armored seed-vault containment chambers inside Agronomy Vault
  for (let r = -1; r <= 1; r++) {
    ctx.fillStyle = "rgba(56, 212, 148, 0.24)";
    ctx.fillRect(avx - 48, avy + r * 26 - 9, 76, 18);
    ctx.strokeStyle = "rgba(116, 242, 188, 0.55)";
    ctx.lineWidth = 1.2;
    ctx.strokeRect(avx - 48, avy + r * 26 - 9, 76, 18);
  }

  // Central Bio-Ring Hub Turbine (bcx, bcy)
  ctx.beginPath();
  ctx.arc(bcx, bcy, 62, 0, Math.PI * 2);
  const hubGrad = ctx.createRadialGradient(bcx, bcy, 6, bcx, bcy, 62);
  hubGrad.addColorStop(0, "#2A586E");
  hubGrad.addColorStop(0.55, "#173242");
  hubGrad.addColorStop(1, "#0F212C");
  ctx.fillStyle = hubGrad;
  ctx.fill();
  ctx.strokeStyle = "rgba(118, 214, 240, 0.68)";
  ctx.lineWidth = 2.5;
  ctx.stroke();

  ctx.beginPath();
  ctx.arc(bcx, bcy, 34, 0, Math.PI * 2);
  ctx.strokeStyle = "rgba(74, 232, 198, 0.65)";
  ctx.lineWidth = 2;
  ctx.stroke();

  ctx.beginPath();
  ctx.arc(bcx, bcy, 12, 0, Math.PI * 2);
  ctx.fillStyle = "#5AF2DC";
  ctx.fill();

  // 7. Subtle peripheral vignette so ship silhouette pops cleanly
  const vig = ctx.createRadialGradient(W * 0.5, H * 0.5, H * 0.42, W * 0.5, H * 0.5, W * 0.62);
  vig.addColorStop(0, "rgba(0,0,0,0)");
  vig.addColorStop(1, "rgba(2, 6, 11, 0.58)");
  ctx.fillStyle = vig;
  ctx.fillRect(0, 0, W, H);
})();
</script>
</body>
</html>`;
}

// ============================================================================
// 3. EMBLEM: T_UI_HeliosArc_Emblem.png (256 x 256 RGBA transparent)
// ============================================================================
function buildEmblemHtml() {
  return `<!doctype html>
<html>
<head><meta charset="utf-8"><style>
  html, body { margin: 0; padding: 0; width: 256px; height: 256px; overflow: hidden; background: transparent; }
  svg { display: block; width: 256px; height: 256px; }
</style></head>
<body>
<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">
  <defs>
    <linearGradient id="metalLight" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#F2FAFF"/>
      <stop offset="32%" stop-color="#BDD4E2"/>
      <stop offset="68%" stop-color="#6A879A"/>
      <stop offset="100%" stop-color="#B0C9D9"/>
    </linearGradient>
    <linearGradient id="metalDark" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#587487"/>
      <stop offset="50%" stop-color="#283C4B"/>
      <stop offset="100%" stop-color="#14212C"/>
    </linearGradient>
    <linearGradient id="silverSplitL" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#FFFFFF"/>
      <stop offset="55%" stop-color="#C6DCE9"/>
      <stop offset="100%" stop-color="#7E9EB2"/>
    </linearGradient>
    <linearGradient id="silverSplitR" x1="0%" y1="0%" x2="100%" y2="100%">
      <stop offset="0%" stop-color="#89A8BC"/>
      <stop offset="55%" stop-color="#4A677A"/>
      <stop offset="100%" stop-color="#2A4050"/>
    </linearGradient>
    <linearGradient id="cyanGlow" x1="0%" y1="0%" x2="0%" y2="100%">
      <stop offset="0%" stop-color="#B8FAFF"/>
      <stop offset="45%" stop-color="#38E2FF"/>
      <stop offset="100%" stop-color="#128CB8"/>
    </linearGradient>
    <radialGradient id="coreHalo" cx="50%" cy="50%" r="50%">
      <stop offset="0%" stop-color="#68F2FF" stop-opacity="0.55"/>
      <stop offset="55%" stop-color="#1EC8E8" stop-opacity="0.18"/>
      <stop offset="100%" stop-color="#000000" stop-opacity="0"/>
    </radialGradient>
    <filter id="softGlow" x="-25%" y="-25%" width="150%" height="150%">
      <feGaussianBlur stdDeviation="3.2" result="blur"/>
      <feMerge>
        <feMergeNode in="blur"/>
        <feMergeNode in="SourceGraphic"/>
      </feMerge>
    </filter>
  </defs>

  <!-- Subtle central cyan halo (strictly within bounds) -->
  <circle cx="128" cy="128" r="88" fill="url(#coreHalo)"/>

  <!-- Outer chamfered metallic hard-sci-fi crest shield -->
  <polygon points="128,16 218,64 218,164 128,240 38,164 38,64"
           fill="url(#metalDark)" stroke="url(#metalLight)" stroke-width="5" stroke-linejoin="miter"/>

  <!-- Recessed inner bevel shield outline -->
  <polygon points="128,28 206,70 206,158 128,226 50,158 50,70"
           fill="none" stroke="#38D8FF" stroke-opacity="0.45" stroke-width="1.6"/>

  <!-- Symmetrical Bio-Ring orbital arcs (left & right cyan-silver rings) -->
  <path d="M 76,84 A 64,64 0 0,0 76,172" fill="none" stroke="url(#cyanGlow)" stroke-width="5" stroke-linecap="butt" filter="url(#softGlow)"/>
  <path d="M 180,84 A 64,64 0 0,1 180,172" fill="none" stroke="url(#cyanGlow)" stroke-width="5" stroke-linecap="butt" filter="url(#softGlow)"/>
  <circle cx="128" cy="128" r="52" fill="none" stroke="url(#metalLight)" stroke-width="2" stroke-dasharray="14 8" stroke-opacity="0.65"/>

  <!-- Symmetrical horizontal tactical wing chevrons -->
  <polygon points="30,118 82,118 94,128 82,138 30,138 42,128" fill="url(#silverSplitL)" stroke="#162633" stroke-width="1.5"/>
  <polygon points="226,118 174,118 162,128 174,138 226,138 214,128" fill="url(#silverSplitR)" stroke="#162633" stroke-width="1.5"/>
  <line x1="46" y1="128" x2="84" y2="128" stroke="#62ECFF" stroke-width="2"/>
  <line x1="172" y1="128" x2="210" y2="128" stroke="#62ECFF" stroke-width="2"/>

  <!-- Ascending lower twin chevron -->
  <polygon points="128,158 176,192 162,202 128,176 94,202 80,192" fill="url(#metalLight)" stroke="#162633" stroke-width="1.5"/>

  <!-- Central Helios Arc spearhead spire (split-shaded left/right metallic bevel) -->
  <polygon points="128,36 96,138 118,152 128,128" fill="url(#silverSplitL)" stroke="#162633" stroke-width="1.2"/>
  <polygon points="128,36 160,138 138,152 128,128" fill="url(#silverSplitR)" stroke="#162633" stroke-width="1.2"/>
  <!-- Upper inner spire needle -->
  <polygon points="128,54 118,118 128,110 138,118" fill="#E8F9FF" fill-opacity="0.72"/>

  <!-- Luminous cyan reactor diamond core -->
  <polygon points="128,108 144,128 128,148 112,128" fill="url(#cyanGlow)" stroke="#E6FDFF" stroke-width="2" filter="url(#softGlow)"/>
  <polygon points="128,118 135,128 128,138 121,128" fill="#FFFFFF"/>

  <!-- Top & bottom precision telemetry notch ticks -->
  <rect x="125" y="10" width="6" height="10" fill="#68F0FF"/>
  <rect x="125" y="236" width="6" height="10" fill="#68F0FF"/>
  <polygon points="74,40 86,46 82,52 70,46" fill="#9AC4D9"/>
  <polygon points="182,40 170,46 174,52 186,46" fill="#9AC4D9"/>
</svg>
</body>
</html>`;
}

// ============================================================================
// 4. 12 SECTOR PREVIEW IMAGES (800 x 420 each) — Composited from REAL Blender Renders
// ============================================================================
const SECTOR_SPECS = [
  {
    name: "T_UI_Sector_ship_maintenance_bay",
    source: "fps-direction-studies/industrial-v02.png",
    mode: "scene",
    // Warm industrial tungsten steel bay
    crop: { sx: 0.0, sy: 0.03, sw: 1.0, sh: 0.92 },
    filter: "contrast(1.12) saturate(1.16) brightness(0.98)",
    tintGradient: ["rgba(255, 168, 72, 0.16)", "rgba(18, 36, 52, 0.22)"],
    blooms: [
      { x: 0.50, y: 0.16, r: 0.42, color: "rgba(255, 188, 98, 0.22)" },
      { x: 0.24, y: 0.62, r: 0.28, color: "rgba(255, 146, 54, 0.14)" },
    ],
    accentRim: "rgba(255, 180, 92, 0.25)",
  },
  {
    name: "T_UI_Sector_ship_transit_concourse",
    source: "fps-direction-studies/clean-v02.png",
    mode: "scene",
    // Crisp cyan-lit concourse corridor
    crop: { sx: 0.0, sy: 0.16, sw: 1.0, sh: 0.70 },
    filter: "contrast(1.10) saturate(1.15) brightness(0.95)",
    tintGradient: ["rgba(38, 198, 240, 0.18)", "rgba(8, 36, 56, 0.28)"],
    blooms: [
      { x: 0.50, y: 0.14, r: 0.45, color: "rgba(116, 232, 255, 0.24)" },
      { x: 0.50, y: 0.72, r: 0.36, color: "rgba(42, 186, 224, 0.14)" },
    ],
    accentRim: "rgba(88, 226, 255, 0.28)",
  },
  {
    name: "T_UI_Sector_ship_reclamation_plant",
    source: "fps-direction-studies/industrial-refined.png",
    mode: "scene",
    // Moody copper/emerald reclamation bay
    crop: { sx: 0.02, sy: 0.04, sw: 0.90, sh: 0.90 },
    filter: "contrast(1.14) saturate(1.18) brightness(0.94)",
    tintGradient: ["rgba(36, 178, 134, 0.18)", "rgba(178, 92, 38, 0.18)"],
    blooms: [
      { x: 0.46, y: 0.52, r: 0.38, color: "rgba(48, 212, 152, 0.18)" },
      { x: 0.72, y: 0.42, r: 0.30, color: "rgba(228, 126, 56, 0.16)" },
    ],
    accentRim: "rgba(72, 214, 156, 0.24)",
  },
  {
    name: "T_UI_Sector_ship_hydroponics_ring",
    source: "fps-direction-studies/organic-refined.png",
    mode: "scene",
    // Sunlit lush green hydroponics dome
    crop: { sx: 0.0, sy: 0.03, sw: 1.0, sh: 0.93 },
    filter: "contrast(1.09) saturate(1.28) brightness(1.02)",
    tintGradient: ["rgba(72, 228, 132, 0.16)", "rgba(14, 52, 36, 0.22)"],
    blooms: [
      { x: 0.50, y: 0.18, r: 0.48, color: "rgba(180, 255, 198, 0.24)" },
      { x: 0.28, y: 0.65, r: 0.34, color: "rgba(62, 224, 126, 0.16)" },
      { x: 0.76, y: 0.62, r: 0.32, color: "rgba(88, 236, 140, 0.14)" },
    ],
    accentRim: "rgba(96, 245, 158, 0.30)",
  },
  {
    name: "T_UI_Sector_ship_cargo_spine",
    source: "environment-studies/industrial/industrial-overview.png",
    mode: "cargo_bay_composite",
    // Massive cargo bay/spine composited from real Blender industrial modules
    accentRim: "rgba(235, 168, 82, 0.28)",
  },
  {
    name: "T_UI_Sector_ship_hab_terrace",
    source: "fps-direction-studies/clean-refined.png",
    mode: "scene",
    // Multi-level clean habitat terrace
    crop: { sx: 0.0, sy: 0.04, sw: 1.0, sh: 0.92 },
    filter: "contrast(1.08) saturate(1.12) brightness(0.96)",
    tintGradient: ["rgba(116, 196, 242, 0.16)", "rgba(28, 56, 86, 0.24)"],
    blooms: [
      { x: 0.50, y: 0.15, r: 0.44, color: "rgba(218, 242, 255, 0.22)" },
      { x: 0.50, y: 0.55, r: 0.34, color: "rgba(92, 188, 236, 0.14)" },
    ],
    accentRim: "rgba(128, 206, 255, 0.26)",
  },
  {
    name: "T_UI_Sector_ship_medbay_quarantine",
    source: "fps-direction-studies/clean-fps.png",
    mode: "scene",
    // Clinical blue-white quarantine corridor
    crop: { sx: 0.02, sy: 0.04, sw: 0.96, sh: 0.90 },
    filter: "contrast(1.12) saturate(1.18) brightness(0.95) hue-rotate(-6deg)",
    tintGradient: ["rgba(56, 186, 248, 0.22)", "rgba(12, 42, 74, 0.28)"],
    blooms: [
      { x: 0.50, y: 0.22, r: 0.46, color: "rgba(164, 238, 255, 0.28)" },
      { x: 0.35, y: 0.56, r: 0.25, color: "rgba(42, 212, 255, 0.18)" },
      { x: 0.65, y: 0.56, r: 0.25, color: "rgba(42, 212, 255, 0.18)" },
    ],
    accentRim: "rgba(104, 228, 255, 0.30)",
  },
  {
    name: "T_UI_Sector_ship_agronomy_vault",
    source: "fps-direction-studies/organic-fps.png",
    mode: "scene",
    // Dense botanical vault
    crop: { sx: 0.0, sy: 0.04, sw: 1.0, sh: 0.92 },
    filter: "contrast(1.12) saturate(1.36) brightness(0.94)",
    tintGradient: ["rgba(38, 196, 118, 0.20)", "rgba(10, 44, 34, 0.32)"],
    blooms: [
      { x: 0.50, y: 0.26, r: 0.42, color: "rgba(148, 255, 196, 0.22)" },
      { x: 0.18, y: 0.58, r: 0.32, color: "rgba(46, 216, 128, 0.18)" },
      { x: 0.82, y: 0.58, r: 0.32, color: "rgba(46, 216, 128, 0.18)" },
    ],
    accentRim: "rgba(76, 232, 152, 0.28)",
  },
  {
    name: "T_UI_Sector_ship_reactor_annulus",
    source: "fps-direction-studies/industrial-v02-detail.png",
    mode: "scene",
    // Glowing hot orange-red reactor machinery
    crop: { sx: 0.0, sy: 0.08, sw: 1.0, sh: 0.84 },
    filter: "contrast(1.18) saturate(1.32) brightness(0.96)",
    tintGradient: ["rgba(255, 108, 28, 0.28)", "rgba(116, 22, 12, 0.32)"],
    blooms: [
      { x: 0.62, y: 0.48, r: 0.46, color: "rgba(255, 126, 36, 0.34)" },
      { x: 0.34, y: 0.24, r: 0.32, color: "rgba(255, 174, 76, 0.24)" },
      { x: 0.84, y: 0.66, r: 0.30, color: "rgba(242, 68, 22, 0.26)" },
    ],
    accentRim: "rgba(255, 132, 52, 0.34)",
  },
  {
    name: "T_UI_Sector_ship_security_citadel",
    source: "bulkhead-studies/bulkhead-studies.png",
    mode: "scene",
    // Heavy crimson-lit armored citadel bulkheads
    crop: { sx: 0.04, sy: 0.10, sw: 0.92, sh: 0.68 },
    filter: "contrast(1.22) saturate(1.15) brightness(0.86)",
    tintGradient: ["rgba(220, 38, 56, 0.30)", "rgba(42, 10, 18, 0.42)"],
    blooms: [
      { x: 0.30, y: 0.22, r: 0.42, color: "rgba(255, 58, 76, 0.28)" },
      { x: 0.76, y: 0.35, r: 0.38, color: "rgba(235, 42, 68, 0.24)" },
      { x: 0.50, y: 0.82, r: 0.34, color: "rgba(180, 26, 44, 0.20)" },
    ],
    accentRim: "rgba(248, 78, 96, 0.34)",
  },
  {
    name: "T_UI_Sector_ship_cryo_vaults",
    source: "environment-studies/organic/organic-overview.png",
    mode: "cryo_vault_composite",
    // Cold cyan-frosted cryo pods/vaults composited from real Blender organic cylindrical modules
    accentRim: "rgba(128, 234, 255, 0.32)",
  },
  {
    name: "T_UI_Sector_ship_command_deck",
    source: "fps-direction-studies/clean-v02-upper.png",
    mode: "scene",
    // Sleek elevated command bridge
    crop: { sx: 0.0, sy: 0.12, sw: 1.0, sh: 0.72 },
    filter: "contrast(1.14) saturate(1.18) brightness(0.92)",
    tintGradient: ["rgba(56, 168, 242, 0.22)", "rgba(10, 28, 52, 0.34)"],
    blooms: [
      { x: 0.74, y: 0.42, r: 0.44, color: "rgba(88, 206, 255, 0.26)" },
      { x: 0.26, y: 0.20, r: 0.32, color: "rgba(180, 236, 255, 0.18)" },
    ],
    accentRim: "rgba(116, 214, 255, 0.30)",
  },
];

function buildSectorPreviewHtml(spec, sourceDataUri) {
  return `<!doctype html>
<html>
<head><meta charset="utf-8"><style>
  html, body { margin: 0; padding: 0; width: 800px; height: 420px; overflow: hidden; background: #060D14; }
  canvas { display: block; width: 800px; height: 420px; }
</style></head>
<body>
<img id="srcImg" src=${JSON.stringify(sourceDataUri)} style="display:none" />
<canvas id="c" width="800" height="420"></canvas>
<script>
(() => {
  const W = 800, H = 420;
  const spec = ${JSON.stringify(spec)};
  const canvas = document.getElementById("c");
  const ctx = canvas.getContext("2d");
  const img = document.getElementById("srcImg");

  let drawn = false;
  function drawAll() {
    if (drawn || !img.naturalWidth) return;
    drawn = true;
    if (spec.mode === "scene") {
      renderScene(img);
    } else if (spec.mode === "cargo_bay_composite") {
      renderCargoSpineComposite(img);
    } else if (spec.mode === "cryo_vault_composite") {
      renderCryoVaultComposite(img);
    }
    applyFinishingVignette();
  }

  if (img.complete && img.naturalWidth > 0) {
    drawAll();
  } else {
    img.addEventListener("load", drawAll);
    window.addEventListener("load", drawAll);
  }

  function renderScene(srcImg) {
    const sw = srcImg.naturalWidth * spec.crop.sw;
    const sh = srcImg.naturalHeight * spec.crop.sh;
    const sx = srcImg.naturalWidth * spec.crop.sx;
    const sy = srcImg.naturalHeight * spec.crop.sy;

    // Cover-fit crop without distortion
    const targetAspect = W / H;
    const cropAspect = sw / sh;
    let fx = sx, fy = sy, fw = sw, fh = sh;
    if (cropAspect > targetAspect) {
      fw = sh * targetAspect;
      fx = sx + (sw - fw) * 0.5;
    } else {
      fh = sw / targetAspect;
      fy = sy + (sh - fh) * 0.5;
    }

    ctx.save();
    ctx.filter = spec.filter || "none";
    ctx.drawImage(srcImg, fx, fy, fw, fh, 0, 0, W, H);
    ctx.restore();

    // Atmospheric color grade overlay
    if (spec.tintGradient) {
      ctx.save();
      ctx.globalCompositeOperation = "color";
      const tg = ctx.createLinearGradient(0, 0, W, H);
      tg.addColorStop(0, spec.tintGradient[0]);
      tg.addColorStop(1, spec.tintGradient[1]);
      ctx.fillStyle = tg;
      ctx.fillRect(0, 0, W, H);
      ctx.restore();

      ctx.save();
      ctx.globalCompositeOperation = "multiply";
      const mg = ctx.createLinearGradient(0, 0, 0, H);
      mg.addColorStop(0, "rgba(255,255,255,0.96)");
      mg.addColorStop(0.55, "rgba(235,244,252,0.95)");
      mg.addColorStop(1, "rgba(182,196,210,0.88)");
      ctx.fillStyle = mg;
      ctx.fillRect(0, 0, W, H);
      ctx.restore();
    }

    // Subtle atmospheric lighting blooms
    if (spec.blooms) {
      ctx.save();
      ctx.globalCompositeOperation = "lighter";
      for (const b of spec.blooms) {
        const bx = b.x * W, by = b.y * H, br = b.r * W;
        const g = ctx.createRadialGradient(bx, by, 0, bx, by, br);
        g.addColorStop(0, b.color);
        g.addColorStop(1, "rgba(0,0,0,0)");
        ctx.fillStyle = g;
        ctx.fillRect(0, 0, W, H);
      }
      ctx.restore();
    }
  }

  // Helper: extract a clean 3D module cutout from a black-background Blender overview sheet
  function extractModuleCanvas(srcImg, bx0, by0, bx1, by1, gradeMode) {
    const mw = bx1 - bx0, mh = by1 - by0;
    const oc = document.createElement("canvas");
    oc.width = mw; oc.height = mh;
    const octx = oc.getContext("2d");
    octx.drawImage(srcImg, bx0, by0, mw, mh, 0, 0, mw, mh);
    const id = octx.getImageData(0, 0, mw, mh);
    const d = id.data;
    for (let i = 0; i < d.length; i += 4) {
      let r = d[i], g = d[i + 1], b = d[i + 2];
      const lum = Math.max(r, g, b);
      if (lum <= 10) {
        d[i + 3] = 0;
        continue;
      }
      if (lum < 26) {
        d[i + 3] = Math.round(((lum - 10) / 16) * 255);
      }
      if (gradeMode === "warm") {
        // Warm industrial tungsten contrast lift
        r = Math.min(255, Math.max(0, (r - 128) * 1.12 + 132));
        g = Math.min(255, Math.max(0, (g - 128) * 1.10 + 126));
        b = Math.min(255, Math.max(0, (b - 128) * 1.06 + 118));
      } else if (gradeMode === "cryo") {
        // Cold frosted cyan-steel cryogenic grading
        const gray = 0.299 * r + 0.587 * g + 0.114 * b;
        const c = (gray - 120) * 1.16 + 128;
        r = Math.min(255, Math.max(0, c * 0.72));
        g = Math.min(255, Math.max(0, c * 0.98 + 10));
        b = Math.min(255, Math.max(0, c * 1.14 + 22));
      }
      d[i] = r; d[i + 1] = g; d[i + 2] = b;
    }
    octx.putImageData(id, 0, 0);
    return oc;
  }

  // Cargo Spine: cavernous industrial freight bay compositing real Blender industrial modules
  function renderCargoSpineComposite(srcImg) {
    // Architectural perspective cargo bay backdrop
    const bg = ctx.createLinearGradient(0, 0, 0, H);
    bg.addColorStop(0.0, "#0A1016");
    bg.addColorStop(0.45, "#15212C");
    bg.addColorStop(0.62, "#1A2630");
    bg.addColorStop(1.0, "#0B1117");
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    // Perspective steel ceiling girders & bay walls converging to vanishing point (400, 178)
    const vx = 400, vy = 178;
    ctx.strokeStyle = "rgba(120, 152, 178, 0.16)";
    ctx.lineWidth = 2;
    for (const [x, y] of [[0,0],[160,0],[640,0],[800,0],[0,420],[180,420],[620,420],[800,420],[0,140],[800,140]]) {
      ctx.beginPath(); ctx.moveTo(x, y); ctx.lineTo(vx, vy); ctx.stroke();
    }
    // Recessed industrial bay ribs
    for (const depth of [0.22, 0.42, 0.65, 0.86]) {
      const rw = W * depth, rh = H * depth;
      const rx = vx - rw * 0.5, ry = vy - rh * 0.44;
      ctx.strokeStyle = \`rgba(86, 118, 140, \${0.16 + depth * 0.16})\`;
      ctx.lineWidth = 4 + depth * 8;
      ctx.strokeRect(rx, ry, rw, rh * 0.88);
    }

    // Reflective cargo deck floor with amber safety lane markings
    const floorGrad = ctx.createLinearGradient(0, 240, 0, H);
    floorGrad.addColorStop(0.0, "#121C24");
    floorGrad.addColorStop(0.35, "#1B2832");
    floorGrad.addColorStop(1.0, "#0C1319");
    ctx.fillStyle = floorGrad;
    ctx.fillRect(0, 242, W, H - 242);

    ctx.strokeStyle = "rgba(245, 178, 72, 0.34)";
    ctx.lineWidth = 3;
    ctx.beginPath();
    ctx.moveTo(310, 242); ctx.lineTo(130, H);
    ctx.moveTo(490, 242); ctx.lineTo(670, H);
    ctx.stroke();

    // Overhead amber bay floodlights & volumetric shafts
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    for (const lx of [220, 400, 580]) {
      const sg = ctx.createRadialGradient(lx, 56, 8, lx, 165, 220);
      sg.addColorStop(0, "rgba(255, 206, 128, 0.34)");
      sg.addColorStop(0.45, "rgba(232, 144, 58, 0.12)");
      sg.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = sg;
      ctx.fillRect(0, 0, W, H);
      ctx.fillStyle = "#FFE6B8";
      ctx.fillRect(lx - 32, 24, 64, 6);
    }
    ctx.restore();

    // Extract REAL Blender 3D industrial modules from industrial-overview.png
    const wallMod = extractModuleCanvas(srcImg, 1858, 120, 2178, 536, "warm");      // Bulkhead/Wall
    const crateA  = extractModuleCanvas(srcImg, 766, 610, 1090, 1136, "warm");      // Heavy BulkCrate
    const vessel  = extractModuleCanvas(srcImg, 1308, 566, 1636, 1002, "warm");     // PressureVessel
    const engine  = extractModuleCanvas(srcImg, 1866, 558, 2174, 1136, "warm");     // EngineModule
    const bench   = extractModuleCanvas(srcImg, 224, 1126, 542, 1464, "warm");      // MachineBench
    const chest   = extractModuleCanvas(srcImg, 768, 248, 1090, 536, "warm");       // Industrial deck/crate

    // Place background wall modules along rear bay
    ctx.save();
    ctx.globalAlpha = 0.72;
    ctx.drawImage(wallMod, 235, 118, 145, 148);
    ctx.drawImage(wallMod, 420, 118, 145, 148);
    ctx.restore();

    // Ground contact shadows helper
    function drawGrounded(mod, dx, dy, dw, dh, flip = false) {
      ctx.save();
      const sg = ctx.createRadialGradient(dx + dw * 0.5, dy + dh * 0.92, 8, dx + dw * 0.5, dy + dh * 0.92, dw * 0.56);
      sg.addColorStop(0, "rgba(0,0,0,0.72)");
      sg.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = sg;
      ctx.beginPath();
      ctx.ellipse(dx + dw * 0.5, dy + dh * 0.93, dw * 0.54, dh * 0.14, 0, 0, Math.PI * 2);
      ctx.fill();
      if (flip) {
        ctx.translate(dx + dw, dy);
        ctx.scale(-1, 1);
        ctx.drawImage(mod, 0, 0, dw, dh);
      } else {
        ctx.drawImage(mod, dx, dy, dw, dh);
      }
      ctx.restore();
    }

    // Mid-ground industrial cargo arrays
    drawGrounded(vessel, 265, 140, 130, 175, false);
    drawGrounded(engine, 425, 128, 140, 200, true);
    drawGrounded(chest, 336, 212, 132, 112, false);

    // Foreground heavy cargo stacks flanking central spine aisle
    drawGrounded(crateA, 32, 142, 224, 274, false);
    drawGrounded(bench, 152, 244, 186, 156, false);
    drawGrounded(crateA, 548, 146, 226, 272, true);
    drawGrounded(vessel, 488, 220, 136, 186, true);

    // Warm tungsten industrial rim & atmospheric depth haze
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    const haze = ctx.createRadialGradient(400, 198, 20, 400, 210, 360);
    haze.addColorStop(0, "rgba(255, 176, 86, 0.18)");
    haze.addColorStop(0.55, "rgba(62, 118, 148, 0.08)");
    haze.addColorStop(1, "rgba(0,0,0,0)");
    ctx.fillStyle = haze;
    ctx.fillRect(0, 0, W, H);
    ctx.restore();
  }

  // Cryo Vaults: cold frosted cryogenic chamber compositing real Blender organic cylinder/pod modules
  function renderCryoVaultComposite(srcImg) {
    // Deep icy blue-slate cryogenic vault chamber
    const bg = ctx.createLinearGradient(0, 0, 0, H);
    bg.addColorStop(0.0, "#05111E");
    bg.addColorStop(0.45, "#0B2438");
    bg.addColorStop(0.62, "#0E2D44");
    bg.addColorStop(1.0, "#05101B");
    ctx.fillStyle = bg;
    ctx.fillRect(0, 0, W, H);

    // Perspective cryo-vault ceiling arches & frost ribs
    const vx = 400, vy = 172;
    for (const depth of [0.24, 0.44, 0.66, 0.88]) {
      const rw = W * depth, rh = H * depth;
      const rx = vx - rw * 0.5, ry = vy - rh * 0.46;
      ctx.strokeStyle = \`rgba(128, 224, 255, \${0.14 + depth * 0.18})\`;
      ctx.lineWidth = 3 + depth * 6;
      ctx.strokeRect(rx, ry, rw, rh * 0.90);
    }

    // Icy reflective steel vault floor
    const floor = ctx.createLinearGradient(0, 240, 0, H);
    floor.addColorStop(0.0, "#0D2A3F");
    floor.addColorStop(0.40, "#123852");
    floor.addColorStop(1.0, "#061522");
    ctx.fillStyle = floor;
    ctx.fillRect(0, 240, W, H - 240);

    // Cold cyan stasis floor light strips
    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    ctx.strokeStyle = "rgba(126, 236, 255, 0.55)";
    ctx.lineWidth = 3;
    ctx.beginPath();
    ctx.moveTo(335, 240); ctx.lineTo(175, H);
    ctx.moveTo(465, 240); ctx.lineTo(625, H);
    ctx.stroke();

    // Overhead cryogenic frost-white light strips & backlit alcoves
    for (const lx of [170, 400, 630]) {
      const g = ctx.createRadialGradient(lx, 80, 12, lx, 180, 235);
      g.addColorStop(0, "rgba(168, 244, 255, 0.36)");
      g.addColorStop(0.5, "rgba(48, 178, 235, 0.16)");
      g.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = g;
      ctx.fillRect(0, 0, W, H);
      ctx.fillStyle = "#E0FBFF";
      ctx.fillRect(lx - 38, 22, 76, 5);
    }
    ctx.restore();

    // Extract REAL Blender 3D cylindrical pods/tanks/vault modules from organic-overview.png
    // Re-grade them cool icy cyan-frosted metallic!
    const podTallA = extractModuleCanvas(srcImg, 288, 566, 476, 1136, "cryo");
    const podTallB = extractModuleCanvas(srcImg, 1336, 614, 1608, 1136, "cryo");
    const podTank  = extractModuleCanvas(srcImg, 796, 128, 1056, 536, "cryo");
    const podWide  = extractModuleCanvas(srcImg, 1860, 634, 2176, 1002, "cryo");
    const podCore  = extractModuleCanvas(srcImg, 768, 1126, 1088, 1464, "cryo");

    function drawCryoPod(mod, dx, dy, dw, dh, flip = false) {
      ctx.save();
      // Backlit cyan stasis aura behind pod
      ctx.globalCompositeOperation = "lighter";
      const ag = ctx.createRadialGradient(dx + dw * 0.5, dy + dh * 0.52, 6, dx + dw * 0.5, dy + dh * 0.52, dw * 0.72);
      ag.addColorStop(0, "rgba(116, 236, 255, 0.34)");
      ag.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = ag;
      ctx.beginPath();
      ctx.arc(dx + dw * 0.5, dy + dh * 0.52, dw * 0.72, 0, Math.PI * 2);
      ctx.fill();
      ctx.globalCompositeOperation = "source-over";

      // Soft reflection on icy deck
      ctx.save();
      ctx.globalAlpha = 0.22;
      ctx.translate(dx, dy + dh * 1.88);
      ctx.scale(1, -0.45);
      ctx.drawImage(mod, 0, 0, dw, dh);
      ctx.restore();

      // Main 3D pod
      if (flip) {
        ctx.translate(dx + dw, dy);
        ctx.scale(-1, 1);
        ctx.drawImage(mod, 0, 0, dw, dh);
      } else {
        ctx.drawImage(mod, dx, dy, dw, dh);
      }
      ctx.restore();
    }

    // Symmetrical rows of frosted cryo stasis vaults receding in perspective
    drawCryoPod(podTank, 275, 118, 96, 152, false);
    drawCryoPod(podTank, 430, 118, 96, 152, true);
    drawCryoPod(podCore, 336, 168, 128, 134, false);

    drawCryoPod(podTallB, 148, 102, 132, 232, false);
    drawCryoPod(podTallB, 520, 102, 132, 232, true);

    drawCryoPod(podTallA, 22, 74, 136, 308, false);
    drawCryoPod(podTallA, 642, 74, 136, 308, true);
    drawCryoPod(podWide, 102, 246, 154, 148, false);
    drawCryoPod(podWide, 544, 246, 154, 148, true);

    // Cold cyan color-wash & low-lying cryogenic frost mist
    ctx.save();
    ctx.globalCompositeOperation = "color";
    ctx.fillStyle = "rgba(88, 214, 255, 0.36)";
    ctx.fillRect(0, 0, W, H);
    ctx.restore();

    ctx.save();
    ctx.globalCompositeOperation = "lighter";
    const mist = ctx.createLinearGradient(0, 260, 0, H);
    mist.addColorStop(0.0, "rgba(138, 236, 255, 0.0)");
    mist.addColorStop(0.55, "rgba(138, 236, 255, 0.16)");
    mist.addColorStop(1.0, "rgba(180, 246, 255, 0.24)");
    ctx.fillStyle = mist;
    ctx.fillRect(0, 260, W, H - 260);
    ctx.restore();
  }

  function applyFinishingVignette() {
    // Crisp dark edge vignette for UI card framing (NO text overlays!)
    const vig = ctx.createRadialGradient(W * 0.5, H * 0.48, H * 0.36, W * 0.5, H * 0.5, W * 0.62);
    vig.addColorStop(0.0, "rgba(0, 0, 0, 0.0)");
    vig.addColorStop(0.68, "rgba(4, 10, 16, 0.22)");
    vig.addColorStop(1.0, "rgba(2, 6, 11, 0.72)");
    ctx.fillStyle = vig;
    ctx.fillRect(0, 0, W, H);

    // Subtle bottom shadow gradient + 1px inner sci-fi frame rim
    const bot = ctx.createLinearGradient(0, H - 96, 0, H);
    bot.addColorStop(0, "rgba(3, 8, 13, 0.0)");
    bot.addColorStop(1, "rgba(3, 8, 13, 0.55)");
    ctx.fillStyle = bot;
    ctx.fillRect(0, H - 96, W, 96);

    ctx.strokeStyle = spec.accentRim || "rgba(128, 212, 240, 0.25)";
    ctx.lineWidth = 2;
    ctx.strokeRect(1, 1, W - 2, H - 2);
  }
})();
</script>
</body>
</html>`;
}

async function renderWithRetry(browserPath, job, maxAttempts = 3) {
  let lastErr;
  for (let attempt = 1; attempt <= maxAttempts; attempt++) {
    try {
      return await renderHtmlToPng(browserPath, job);
    } catch (err) {
      lastErr = err;
      if (attempt < maxAttempts) {
        await new Promise((r) => setTimeout(r, 600));
      }
    }
  }
  throw lastErr;
}

async function runPool(items, concurrency, worker) {
  const results = new Array(items.length);
  let nextIdx = 0;
  async function loop(workerIndex) {
    while (nextIdx < items.length) {
      const idx = nextIdx++;
      results[idx] = await worker(items[idx], workerIndex);
    }
  }
  const workers = [];
  for (let i = 0; i < Math.min(concurrency, items.length); i++) {
    workers.push(loop(i));
  }
  await Promise.all(workers);
  return results;
}

async function main() {
  const browserPath = findBrowser();
  fs.mkdirSync(OUTPUT_DIR, { recursive: true });
  fs.rmSync(TMP_DIR, { recursive: true, force: true });
  fs.mkdirSync(TMP_DIR, { recursive: true });

  console.log(`Using headless browser: ${browserPath}`);
  console.log(`Output directory: ${OUTPUT_DIR}`);

  const jobs = [
    {
      name: "T_UI_HeliosArc_HeroBanner",
      width: 1920,
      height: 480,
      transparent: false,
      html: buildHeroBannerHtml(),
    },
    {
      name: "T_UI_HeliosArc_CutawayMap",
      width: 1600,
      height: 720,
      transparent: false,
      html: buildCutawayMapHtml(),
    },
    {
      name: "T_UI_HeliosArc_Emblem",
      width: 256,
      height: 256,
      transparent: true,
      html: buildEmblemHtml(),
    },
  ];

  for (const spec of SECTOR_SPECS) {
    const srcPath = path.join(SHIP_ART_DIR, spec.source);
    if (!fs.existsSync(srcPath)) {
      throw new Error(`Missing required Blender render source for ${spec.name}: ${srcPath}`);
    }
    jobs.push({
      name: spec.name,
      width: 800,
      height: 420,
      transparent: false,
      html: buildSectorPreviewHtml(spec, fileToUrl(srcPath)),
    });
  }

  let results;
  try {
    let completed = 0;
    results = await runPool(jobs, 1, async (job) => {
      const r = await renderWithRetry(browserPath, job);
      completed += 1;
      const kb = (r.bytes / 1024).toFixed(1).padStart(7);
      const fmt = r.colorType === 6 ? "RGBA" : "RGB ";
      console.log(`  [${String(completed).padStart(2)}/${jobs.length}] ${r.name}.png  ${String(r.width).padStart(4)}x${String(r.height).padEnd(4)}  ${fmt}  ${kb} KB`);
      await new Promise((res) => setTimeout(res, 200));
      return r;
    });
  } finally {
    fs.rmSync(TMP_DIR, { recursive: true, force: true });
  }

  console.log(`\nSuccessfully generated and verified all ${results.length} Helios Arc UI PNG textures.`);
  process.exit(0);
}

main().catch((err) => {
  console.error(err);
  process.exit(1);
});

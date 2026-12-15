'use strict';

// Original deterministic synthesis; no external inputs.
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const RATE = 48000;
// Event, route, category, duration, tonal endpoints, noise amount, seed.
const SPECS = [
  ['UiConfirm', 'Local2D', 'UI', 0.16, [660, 990], 0.01, 1],
  ['UiCancel', 'Local2D', 'UI', 0.18, [520, 360], 0.01, 2],
  ['WeaponFireConfirmed', 'World3D', 'World', 0.34, [85, 125], 0.75, 3],
  ['WeaponDryFire', 'World3D', 'World', 0.10, [1100, 1700], 0.35, 4],
  ['Footstep', 'World3D', 'World', 0.16, [100, 160], 0.45, 5],
  ['DoorOpened', 'World3D', 'World', 0.60, [130, 195], 0.25, 6],
  ['ExtractionHoldStart', 'Local2D', 'UI', 0.27, [440, 660], 0.01, 7],
  ['ExtractionHoldCancelled', 'Local2D', 'UI', 0.31, [400, 250], 0.02, 8],
  ['ExtractionCompleted', 'Local2D', 'UI', 0.55, [523, 784], 0.01, 9],
  ['DoorClosed', 'World3D', 'World', 0.32, [195, 80], 0.38, 10],
  ['WeaponReloadStarted', 'World3D', 'World', 0.22, [850, 430], 0.27, 11],
  ['WeaponReloadCompleted', 'World3D', 'World', 0.16, [400, 1200], 0.30, 12],
];

function synthesize(spec) {
  const [, , , duration, frequencies, noise, seed] = spec;
  const count = Math.round(RATE * duration);
  const data = Buffer.alloc(44 + count * 2);
  data.write('RIFF', 0); data.writeUInt32LE(data.length - 8, 4); data.write('WAVE', 8);
  data.write('fmt ', 12); data.writeUInt32LE(16, 16); data.writeUInt16LE(1, 20);
  data.writeUInt16LE(1, 22); data.writeUInt32LE(RATE, 24); data.writeUInt32LE(RATE * 2, 28);
  data.writeUInt16LE(2, 32); data.writeUInt16LE(16, 34);
  data.write('data', 36); data.writeUInt32LE(count * 2, 40);
  let state = seed;
  for (let i = 0; i < count; i++) {
    const t = i / RATE;
    const attack = Math.min(1, i / (RATE * 0.006));
    const release = Math.min(1, (count - 1 - i) / (RATE * 0.035));
    const envelope = Math.sin(attack * Math.PI / 2) * Math.sin(release * Math.PI / 2) *
      Math.exp(-3.3 * t / duration);
    const phase = 2 * Math.PI * (frequencies[0] * t +
      (frequencies[1] - frequencies[0]) * t * t / (2 * duration));
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
    const random = state / 0xffffffff * 2 - 1;
    const sample = 0.55 * envelope * ((1 - noise) * Math.sin(phase) + noise * random);
    data.writeInt16LE(Math.round(sample * 32767), 44 + i * 2);
  }
  return data;
}

function generate() {
  const assets = SPECS.map(spec => {
    const [event, route, category] = spec;
    const file = `${event}.wav`;
    const data = synthesize(spec);
    fs.writeFileSync(path.join(__dirname, file), data);
    return {
      event, file, route, category,
      unreal_object: `/Game/game/audio/Imported/${event}.${event}`,
      sha256: crypto.createHash('sha256').update(data).digest('hex'),
    };
  });
  const manifest = {
    schema: 1,
    provenance: 'Original procedural synthesis by generate.js; no external samples.',
    format: 'mono PCM signed 16-bit 48000 Hz',
    assets,
  };
  fs.writeFileSync(path.join(__dirname, 'manifest.json'), JSON.stringify(manifest, null, 2) + '\n');
}

if (require.main === module) generate();
module.exports = { RATE, SPECS, synthesize };

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { inspectTransitIconAlpha, validateIconManifest } from '../src/icon-manifest-validator.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const catalogPath = join(root, 'content', 'game', 'shipboard-catalog.json');
const manifestPath = join(root, 'content', 'game', 'icons', 'icon-manifest.json');
const load = (path) => JSON.parse(readFileSync(path, 'utf8'));
const rules = (result) => result.errors.map((error) => error.rule);
const validate = (manifest = load(manifestPath), catalog = load(catalogPath)) =>
  validateIconManifest(manifest, catalog, { projectRoot: root });

test('source icon manifest maps real catalog items to valid transparent RGBA PNGs', () => {
  const manifest = load(manifestPath);
  const catalog = load(catalogPath);
  const result = validate();
  assert.deepEqual(result.errors, []);
  assert.equal(manifest.assets.length, catalog.items.length);
  assert.equal(manifest.assets.length, 27);
  assert.equal(manifest.contract.width_px, 256);
  assert.equal(manifest.contract.height_px, 256);
  assert.equal(manifest.artifact_status, 'source_only_not_imported');
});

test('transit icon alpha check detects clipped padding and pale matte without rejecting a dark edge', () => {
  const width = 32;
  const height = 32;
  const pixels = Array.from({ length: width * height }, () => [0, 0, 0, 0]);
  const image = { width, height, rgbaAt: (x, y) => pixels[y * width + x] };
  pixels[16 * width + 16] = [35, 40, 45, 255];
  pixels[16 * width + 15] = [40, 45, 50, 128];
  assert.deepEqual(inspectTransitIconAlpha(image), { paddingClipped: false, paleFringePixels: 0 });
  pixels[5 * width + 16] = [45, 45, 45, 1];
  for (let x = 10; x < 23; x += 1) pixels[14 * width + x] = [200, 202, 205, 100];
  assert.deepEqual(inspectTransitIconAlpha(image), { paddingClipped: true, paleFringePixels: 13 });
});

test('icon hashes and source manifest versions fail closed on drift', () => {
  const manifest = load(manifestPath);
  manifest.assets[0].sha256 = '0'.repeat(64);
  const hashResult = validate(manifest);
  assert.ok(rules(hashResult).includes('icon.hash_mismatch'));

  manifest.assets[0].sha256 = load(manifestPath).assets[0].sha256;
  manifest.catalog_version = '1.0.1';
  assert.ok(rules(validate(manifest)).includes('icon.catalog_binding'));
});

test('icon manifest revision is required independently of catalog revision', () => {
  const manifest = load(manifestPath);
  delete manifest.manifest_version;
  assert.ok(validate(manifest).errors.some((error) =>
    error.rule === 'schema.required' && error.path === '$.manifest_version'));
  manifest.manifest_version = 'latest';
  assert.ok(validate(manifest).errors.some((error) =>
    error.rule === 'schema.pattern' && error.path === '$.manifest_version'));
});

test('icon keys are unique and tied to the exact catalog definition token', () => {
  const manifest = load(manifestPath);
  manifest.assets[1].icon_key = manifest.assets[0].icon_key;
  const result = validate(manifest);
  assert.ok(rules(result).includes('icon.key_duplicate'));
  assert.ok(rules(result).includes('icon.key_definition_mismatch'));
});

test('every catalog item has either a source icon key or an explicit text fallback', () => {
  const manifest = load(manifestPath);
  manifest.assets.pop();
  assert.ok(rules(validate(manifest)).includes('icon.coverage_missing'));

  manifest.iconless_definition_ids.push(manifest.assets[0].definition_id);
  assert.ok(rules(validate(manifest)).includes('icon.coverage_conflict'));
});

test('catalog keys cannot contradict source mappings or explicit text fallbacks', () => {
  const manifest = load(manifestPath);
  const catalog = load(catalogPath);
  const iconlessAsset = manifest.assets.pop();
  manifest.iconless_definition_ids.push(iconlessAsset.definition_id);
  catalog.items.find((item) => item.definition_id === manifest.assets[0].definition_id).icon_key =
    'icon.shipboard.other.v1';
  catalog.items.find((item) => item.definition_id === iconlessAsset.definition_id).icon_key = iconlessAsset.icon_key;
  assert.equal(validate(manifest, catalog).errors.filter((error) =>
    error.rule === 'icon.catalog_key_mismatch').length, 2);
});

test('icon sources cannot resolve outside the owned icon source directory', () => {
  const manifest = load(manifestPath);
  manifest.assets[0].source_path = 'content/game/icons/shipboard/../../../../outside.png';
  const result = validate(manifest);
  assert.ok(rules(result).includes('schema.pattern'));
  assert.ok(rules(result).includes('icon.source_path'));
});

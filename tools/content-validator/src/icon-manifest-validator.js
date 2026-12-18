import { createHash } from 'node:crypto';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { inflateSync } from 'node:zlib';
import { SchemaSet } from './schema-validator.js';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const SCHEMA_PATH = join(ROOT, 'tools', 'content-validator', 'schemas', 'icon-manifest.schema.json');
const ICON_KEY = /^icon\.shipboard\.([a-z0-9][a-z0-9_]*)\.v1$/;
const PNG_SIGNATURE = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);

function isRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function finding(path, rule, message) {
  return { severity: 'error', rule, file: 'icon-manifest.json', path, message };
}

function parsePng(bytes) {
  if (bytes.length < 33 || !bytes.subarray(0, 8).equals(PNG_SIGNATURE)) {
    throw new Error('not a PNG stream');
  }
  let width;
  let height;
  let bitDepth;
  let colorType;
  let compression;
  let filterMethod;
  let interlace;
  const imageData = [];
  let offset = 8;
  let ended = false;
  while (offset + 12 <= bytes.length) {
    const length = bytes.readUInt32BE(offset);
    const type = bytes.toString('ascii', offset + 4, offset + 8);
    const end = offset + 12 + length;
    if (end > bytes.length) throw new Error('truncated PNG chunk');
    const data = bytes.subarray(offset + 8, offset + 8 + length);
    if (type === 'IHDR') {
      if (length !== 13) throw new Error('invalid PNG header');
      width = data.readUInt32BE(0);
      height = data.readUInt32BE(4);
      bitDepth = data[8];
      colorType = data[9];
      compression = data[10];
      filterMethod = data[11];
      interlace = data[12];
    } else if (type === 'IDAT') {
      imageData.push(data);
    } else if (type === 'IEND') {
      ended = true;
      break;
    }
    offset = end;
  }
  if (!ended || !width || !height || imageData.length === 0) throw new Error('incomplete PNG stream');
  if (bitDepth !== 8 || colorType !== 6 || compression !== 0 || filterMethod !== 0 || interlace !== 0) {
    throw new Error('icon must use non-interlaced 8-bit RGBA PNG encoding');
  }

  const stride = width * 4;
  const compressed = inflateSync(Buffer.concat(imageData));
  if (compressed.length !== height * (stride + 1)) throw new Error('unexpected PNG scanline size');
  const pixels = Buffer.alloc(height * stride);
  let sourceOffset = 0;
  for (let y = 0; y < height; y += 1) {
    const filter = compressed[sourceOffset++];
    const rowOffset = y * stride;
    for (let x = 0; x < stride; x += 1) {
      const raw = compressed[sourceOffset++];
      const left = x >= 4 ? pixels[rowOffset + x - 4] : 0;
      const up = y > 0 ? pixels[rowOffset - stride + x] : 0;
      const upperLeft = y > 0 && x >= 4 ? pixels[rowOffset - stride + x - 4] : 0;
      let predictor = 0;
      if (filter === 1) predictor = left;
      else if (filter === 2) predictor = up;
      else if (filter === 3) predictor = Math.floor((left + up) / 2);
      else if (filter === 4) {
        const base = left + up - upperLeft;
        const leftDistance = Math.abs(base - left);
        const upDistance = Math.abs(base - up);
        const upperLeftDistance = Math.abs(base - upperLeft);
        predictor = leftDistance <= upDistance && leftDistance <= upperLeftDistance
          ? left : upDistance <= upperLeftDistance ? up : upperLeft;
      } else if (filter !== 0) {
        throw new Error(`unsupported PNG filter ${filter}`);
      }
      pixels[rowOffset + x] = (raw + predictor) & 0xff;
    }
  }
  const alphaAt = (x, y) => pixels[(y * width + x) * 4 + 3];
  const rgbaAt = (x, y) => {
    const offset = (y * width + x) * 4;
    return [pixels[offset], pixels[offset + 1], pixels[offset + 2], pixels[offset + 3]];
  };
  return {
    width,
    height,
    colorType,
    cornerAlpha: [alphaAt(0, 0), alphaAt(width - 1, 0), alphaAt(0, height - 1), alphaAt(width - 1, height - 1)],
    alphaAt,
    rgbaAt,
  };
}

export function inspectTransitIconAlpha({ width, height, rgbaAt }) {
  let paddingClipped = false;
  let paleFringePixels = 0;
  for (let y = 0; y < height; y += 1) {
    for (let x = 0; x < width; x += 1) {
      const [r, g, b, a] = rgbaAt(x, y);
      if (a > 0 && (x < 10 || y < 10 || x >= width - 10 || y >= height - 10)) paddingClipped = true;
      if (a >= 8 && a <= 240 && Math.min(r, g, b) >= 140 && Math.max(r, g, b) - Math.min(r, g, b) <= 25) {
        paleFringePixels += 1;
      }
    }
  }
  return { paddingClipped, paleFringePixels };
}

export function validateIconManifest(manifest, catalog, { projectRoot = ROOT } = {}) {
  const errors = [];
  const add = (path, rule, message) => errors.push(finding(path, rule, message));
  if (!isRecord(manifest) || !isRecord(catalog)) {
    return { errors: [finding('$', 'type', 'manifest and catalog must be objects')] };
  }

  const schema = JSON.parse(readFileSync(SCHEMA_PATH, 'utf8'));
  const schemaErrors = new SchemaSet({ 'icon-manifest.schema.json': schema })
    .validate(manifest, schema, 'icon-manifest.schema.json').errors;
  schemaErrors.forEach((error) => add(error.path, `schema.${error.rule}`, error.message));

  if (manifest.catalog_id !== catalog.catalog_id || manifest.catalog_version !== catalog.catalog_version) {
    add('$', 'icon.catalog_binding', 'icon manifest must match the canonical catalog ID and version');
  }

  const catalogItems = new Map((catalog.items ?? []).map((item) => [item?.definition_id, item]));
  const mappedItems = new Set();
  const keys = new Set();
  const sources = new Set();
  const packages = new Set();
  const root = resolve(projectRoot);
  const iconSourceRoot = resolve(root, 'content', 'game', 'icons', 'shipboard');

  for (const [index, asset] of (manifest.assets ?? []).entries()) {
    if (!isRecord(asset)) continue;
    const path = `$.assets[${index}]`;
    const item = catalogItems.get(asset.definition_id);
    if (!item) {
      add(`${path}.definition_id`, 'icon.item_unresolved', `unknown catalog item ${asset.definition_id}`);
    } else if (item.icon_key !== undefined && item.icon_key !== asset.icon_key) {
      add(`${path}.icon_key`, 'icon.catalog_key_mismatch', `catalog item declares ${item.icon_key}, manifest declares ${asset.icon_key}`);
    }
    if (mappedItems.has(asset.definition_id)) add(`${path}.definition_id`, 'icon.item_duplicate', `duplicate icon assignment for ${asset.definition_id}`);
    mappedItems.add(asset.definition_id);
    if (keys.has(asset.icon_key)) add(`${path}.icon_key`, 'icon.key_duplicate', `duplicate icon key ${asset.icon_key}`);
    keys.add(asset.icon_key);
    if (sources.has(asset.source_path)) add(`${path}.source_path`, 'icon.source_duplicate', `duplicate source path ${asset.source_path}`);
    sources.add(asset.source_path);
    if (packages.has(asset.proposed_unreal_package)) {
      add(`${path}.proposed_unreal_package`, 'icon.package_duplicate', `duplicate proposed package ${asset.proposed_unreal_package}`);
    }
    packages.add(asset.proposed_unreal_package);

    const keyMatch = ICON_KEY.exec(asset.icon_key ?? '');
    const definitionToken = String(asset.definition_id ?? '').split('.').at(-1);
    if (!keyMatch || keyMatch[1] !== definitionToken) {
      add(`${path}.icon_key`, 'icon.key_definition_mismatch', 'icon key token must match the final catalog definition ID token');
    }

    const sourcePath = asset.source_path ?? '';
    const resolvedSource = resolve(root, sourcePath);
    if (!sourcePath.startsWith('content/game/icons/shipboard/')
      || !resolvedSource.startsWith(`${iconSourceRoot}${sep}`)) {
      add(`${path}.source_path`, 'icon.source_path', 'source must be inside content/game/icons/shipboard');
      continue;
    }
    if (!existsSync(resolvedSource)) {
      add(`${path}.source_path`, 'icon.source_missing', `source file does not exist: ${sourcePath}`);
      continue;
    }
    const bytes = readFileSync(resolvedSource);
    const actualHash = createHash('sha256').update(bytes).digest('hex');
    if (actualHash !== asset.sha256) add(`${path}.sha256`, 'icon.hash_mismatch', 'source SHA-256 does not match manifest');
    try {
      const png = parsePng(bytes);
      if (png.width !== manifest.contract?.width_px || png.height !== manifest.contract?.height_px) {
        add(`${path}.source_path`, 'icon.dimensions', `expected ${manifest.contract?.width_px}x${manifest.contract?.height_px}, got ${png.width}x${png.height}`);
      }
      if (png.cornerAlpha.some((alpha) => alpha > 3) || png.alphaAt(Math.floor(png.width / 2), Math.floor(png.height / 2)) === 0) {
        add(`${path}.source_path`, 'icon.alpha', 'image needs transparent corners and a visible center subject');
      }
      if (asset.definition_id === 'shipboard.mission.transit_manifest') {
        const inspection = inspectTransitIconAlpha(png);
        if (inspection.paddingClipped) {
          add(`${path}.source_path`, 'icon.transit_padding', 'transit manifest needs ten fully transparent pixels around every edge');
        }
        if (inspection.paleFringePixels > 12) {
          add(`${path}.source_path`, 'icon.transit_matte', 'transit manifest has excessive pale semi-transparent fringe pixels');
        }
      }
    } catch (error) {
      add(`${path}.source_path`, 'icon.png_invalid', error.message);
    }
  }

  const iconless = new Set();
  for (const [index, definitionId] of (manifest.iconless_definition_ids ?? []).entries()) {
    if (!catalogItems.has(definitionId)) {
      add(`$.iconless_definition_ids[${index}]`, 'icon.item_unresolved', `unknown catalog item ${definitionId}`);
    }
    if (catalogItems.get(definitionId)?.icon_key != null) {
      add(`$.iconless_definition_ids[${index}]`, 'icon.catalog_key_mismatch', 'iconless item must not declare a catalog icon key');
    }
    if (iconless.has(definitionId)) add(`$.iconless_definition_ids[${index}]`, 'icon.item_duplicate', `duplicate iconless item ${definitionId}`);
    if (mappedItems.has(definitionId)) add(`$.iconless_definition_ids[${index}]`, 'icon.coverage_conflict', 'item cannot be both keyed and iconless');
    iconless.add(definitionId);
  }
  for (const definitionId of catalogItems.keys()) {
    if (!mappedItems.has(definitionId) && !iconless.has(definitionId)) {
      add('$.assets', 'icon.coverage_missing', `catalog item has neither an icon nor an explicit text fallback: ${definitionId}`);
    }
  }

  return { errors };
}

export function validateIconManifestFile(filename, catalog, options = {}) {
  try {
    const manifest = JSON.parse(readFileSync(filename, 'utf8'));
    return validateIconManifest(manifest, catalog, options);
  } catch (error) {
    return { errors: [finding('$', 'file.parse', `could not read icon manifest: ${error.message}`)] };
  }
}

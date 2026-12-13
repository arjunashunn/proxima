import { readFileSync } from 'node:fs';
import { validateIconManifest } from '../../../tools/content-validator/src/icon-manifest-validator.js';

const DEFAULT_MANIFEST = new URL('../../../content/game/icons/icon-manifest.json', import.meta.url);

export function loadIconProjection(catalog, filename = DEFAULT_MANIFEST) {
  if (!catalog?.document || !filename) return null;
  try {
    const manifest = JSON.parse(readFileSync(filename, 'utf8'));
    if (validateIconManifest(manifest, catalog.document).errors.length) return null;
    return {
      id: manifest.manifest_id,
      version: manifest.manifest_version,
      keys: new Map(manifest.assets.map((asset) => [asset.definition_id, asset.icon_key])),
    };
  } catch {
    return null;
  }
}

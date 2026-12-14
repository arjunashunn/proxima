import { readFileSync } from 'node:fs';
import { validateShipboardCatalogFile } from '../../../tools/content-validator/src/shipboard-catalog-validator.js';

const DEFAULT_CATALOG_FILE = new URL('../../../content/game/shipboard-catalog.json', import.meta.url);

function isRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

export function loadShipboardCatalog(filename = DEFAULT_CATALOG_FILE) {
  const validation = validateShipboardCatalogFile(filename);
  if (validation.errors.length) {
    const details = validation.errors
      .map(({ path, rule }) => `${path} (${rule})`)
      .join(', ');
    throw new TypeError(`source-controlled shipboard catalog is invalid: ${details}`);
  }

  let document;
  try {
    document = JSON.parse(readFileSync(filename, 'utf8'));
  } catch {
    throw new Error('source-controlled shipboard catalog could not be read');
  }
  if (!isRecord(document) || document.schema_version !== 1
    || typeof document.catalog_id !== 'string'
    || typeof document.catalog_version !== 'string'
    || !Number.isSafeInteger(document.stash_capacity_slots)
    || !Array.isArray(document.items) || !Array.isArray(document.equipment_slots)
    || !isRecord(document.starter_grant) || !Array.isArray(document.encounters)
    || !Array.isArray(document.missions)) {
    throw new TypeError('source-controlled shipboard catalog is incomplete');
  }

  const items = new Map(document.items.map((item) => [item.definition_id, Object.freeze({ ...item })]));
  const equipmentSlots = document.equipment_slots.map((slot) => Object.freeze({
    slot_id: slot.slot_id,
    display_name: slot.display_name,
    allowed_definition_ids: Object.freeze([...slot.allowed_definition_ids]),
  }));
  const encounterEquipmentDefinitions = new Set();
  for (const encounter of document.encounters) {
    encounterEquipmentDefinitions.add(encounter.weapon_definition_id);
    for (const item of encounter.additional_equipment) {
      encounterEquipmentDefinitions.add(item.definition_id);
    }
  }

  const lootSources = new Map(document.loot_sources.map((source) => [source.loot_id, Object.freeze({
    loot_id: source.loot_id,
    map_id: source.map_id,
    marker_id: source.marker_id,
    items: Object.freeze(source.items.map((item) => Object.freeze({ ...item }))),
  })]));
  const raidConfigs = new Map();
  for (const mission of document.missions) {
    raidConfigs.set(mission.map_id, Object.freeze({
      raid_id: mission.map_id,
      map_id: mission.map_id,
      map_package: mission.map_package,
    }));
  }

  return Object.freeze({
    catalogId: document.catalog_id,
    catalogVersion: document.catalog_version,
    stashCapacitySlots: document.stash_capacity_slots,
    items,
    equipmentSlots: Object.freeze(equipmentSlots),
    starterGrant: Object.freeze(structuredClone(document.starter_grant)),
    encounterEquipmentDefinitions,
    lootSources,
    raidConfigs,
    document: structuredClone(document),
  });
}

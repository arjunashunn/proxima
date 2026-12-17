import { existsSync, readFileSync } from 'node:fs';
import { validateShipboardCatalogFile } from '../../../tools/content-validator/src/shipboard-catalog-validator.js';

const DEFAULT_CATALOG_FILE = new URL('../../../content/game/shipboard-catalog.json', import.meta.url);
const DEFAULT_RAIDS_CONFIG_FILE = new URL('../../../Config/local-raids.json', import.meta.url);
const DEFAULT_MAPS_DB_FILE = new URL('../../../content/game/database/maps.json', import.meta.url);

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MAP_PACKAGE = /^\/Game\/(?:[A-Za-z0-9_]+\/)*[A-Za-z0-9_]+$/;

const DEFAULT_SHIPBOARD_MAP_METADATA = Object.freeze({
  ship_maintenance_bay: {
    display_name: 'Maintenance Bay',
    tier: 'Beginning',
    recommended_level: 1,
    size_km: 0.29,
    stories: 3,
    boss_count: 1,
  },
  ship_transit_concourse: {
    display_name: 'Transit Concourse',
    tier: 'Beginning',
    recommended_level: 3,
    size_km: 0.31,
    stories: 3,
    boss_count: 1,
  },
  ship_reclamation_plant: {
    display_name: 'Reclamation Plant',
    tier: 'Beginning',
    recommended_level: 5,
    size_km: 0.30,
    stories: 3,
    boss_count: 1,
  },
  ship_hydroponics_ring: {
    display_name: 'Hydroponics Ring',
    tier: 'Beginning',
    recommended_level: 8,
    size_km: 0.30,
    stories: 3,
    boss_count: 1,
  },
  ship_cargo_spine: {
    display_name: 'Cargo Spine',
    tier: 'Mid Game',
    recommended_level: 14,
    size_km: 0.42,
    stories: 4,
    boss_count: 2,
  },
  ship_hab_terrace: {
    display_name: 'Habitat Terrace',
    tier: 'Mid Game',
    recommended_level: 18,
    size_km: 0.34,
    stories: 4,
    boss_count: 2,
  },
  ship_medbay_quarantine: {
    display_name: 'Medbay Quarantine',
    tier: 'Mid Game',
    recommended_level: 22,
    size_km: 0.28,
    stories: 3,
    boss_count: 2,
  },
  ship_agronomy_vault: {
    display_name: 'Agronomy Vault',
    tier: 'Mid Game',
    recommended_level: 26,
    size_km: 0.36,
    stories: 3,
    boss_count: 2,
  },
  ship_reactor_annulus: {
    display_name: 'Reactor Annulus',
    tier: 'End Game',
    recommended_level: 34,
    size_km: 0.40,
    stories: 4,
    boss_count: 2,
  },
  ship_security_citadel: {
    display_name: 'Security Citadel',
    tier: 'End Game',
    recommended_level: 40,
    size_km: 0.36,
    stories: 4,
    boss_count: 2,
  },
  ship_cryo_vaults: {
    display_name: 'Cryo Vaults',
    tier: 'End Game',
    recommended_level: 46,
    size_km: 0.37,
    stories: 3,
    boss_count: 2,
  },
  ship_command_deck: {
    display_name: 'Command Deck',
    tier: 'End Game',
    recommended_level: 52,
    size_km: 0.43,
    stories: 4,
    boss_count: 2,
  },
});

function isRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function titleFromMapId(mapId) {
  return String(mapId)
    .replace(/^ship_/, '')
    .split('_')
    .filter(Boolean)
    .map((part) => part.charAt(0).toUpperCase() + part.slice(1))
    .join(' ');
}

function readOptionalJson(fileOrUrl) {
  if (!fileOrUrl) return null;
  try {
    if (!existsSync(fileOrUrl)) return null;
    return JSON.parse(readFileSync(fileOrUrl, 'utf8'));
  } catch {
    return null;
  }
}

const CORE_LAYOUT_PATHS = new Set([
  'layouts.ship_maintenance_bay',
  'layouts.ship_transit_concourse',
  'layouts.ship_reclamation_plant',
]);

export function loadShipboardCatalog(filename = DEFAULT_CATALOG_FILE, {
  raidsConfigPath = DEFAULT_RAIDS_CONFIG_FILE,
  mapsDatabasePath = DEFAULT_MAPS_DB_FILE,
} = {}) {
  const validation = validateShipboardCatalogFile(filename);
  const fatalErrors = validation.errors.filter(({ path, rule }) => !(
    typeof path === 'string'
    && path.startsWith('layouts.')
    && !CORE_LAYOUT_PATHS.has(path)
    && (rule === 'layout.guard_binding_coverage' || rule === 'layout.loot_binding_coverage')
  ));
  if (fatalErrors.length) {
    const details = fatalErrors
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

  const mapsDb = readOptionalJson(mapsDatabasePath);
  const mapsDbEntries = Array.isArray(mapsDb)
    ? mapsDb
    : Array.isArray(mapsDb?.maps) ? mapsDb.maps : [];
  const mapsDbById = new Map(
    mapsDbEntries
      .filter((entry) => isRecord(entry) && ID.test(entry.map_id ?? ''))
      .map((entry) => [entry.map_id, entry]),
  );

  const missionByMapId = new Map(document.missions.map((mission) => [mission.map_id, mission]));
  const raidConfigs = new Map();
  const raidMapsById = new Map();

  const registerMap = (mapId, mapPackage, rawMeta = {}) => {
    if (!ID.test(mapId ?? '') || !MAP_PACKAGE.test(mapPackage ?? '')) return;
    if (!raidConfigs.has(mapId)) {
      raidConfigs.set(mapId, Object.freeze({
        raid_id: mapId,
        map_id: mapId,
        map_package: mapPackage,
      }));
    }
    const defaults = DEFAULT_SHIPBOARD_MAP_METADATA[mapId] ?? {};
    const dbMeta = mapsDbById.get(mapId) ?? {};
    const missionMeta = missionByMapId.get(mapId) ?? {};
    const displayName = rawMeta.display_name ?? dbMeta.display_name ?? dbMeta.name
      ?? defaults.display_name ?? missionMeta.title ?? titleFromMapId(mapId);
    const tier = rawMeta.tier ?? dbMeta.tier ?? defaults.tier ?? 'Beginning';
    const recommendedLevel = Number(rawMeta.recommended_level ?? dbMeta.recommended_level ?? defaults.recommended_level ?? 1);
    const sizeKm = Number(rawMeta.size_km ?? dbMeta.size_km ?? defaults.size_km ?? 1.5);
    const stories = Number(rawMeta.stories ?? dbMeta.stories ?? defaults.stories ?? 3);
    const bossCount = Number(rawMeta.boss_count ?? dbMeta.boss_count ?? defaults.boss_count ?? 1);
    raidMapsById.set(mapId, Object.freeze({
      map_id: mapId,
      display_name: String(displayName),
      tier: String(tier),
      recommended_level: Number.isFinite(recommendedLevel) ? Math.max(1, Math.round(recommendedLevel)) : 1,
      size_km: Number.isFinite(sizeKm) && sizeKm > 0 ? Number(sizeKm.toFixed(2)) : 1.5,
      stories: Number.isFinite(stories) && stories > 0 ? Math.round(stories) : 3,
      boss_count: Number.isFinite(bossCount) && bossCount >= 0 ? Math.round(bossCount) : 1,
    }));
  };

  for (const mission of document.missions) {
    registerMap(mission.map_id, mission.map_package, mission);
  }

  const localRaidsDoc = readOptionalJson(raidsConfigPath);
  if (isRecord(localRaidsDoc) && Array.isArray(localRaidsDoc.raids)) {
    for (const raid of localRaidsDoc.raids) {
      if (isRecord(raid) && ID.test(raid.map_id ?? '') && MAP_PACKAGE.test(raid.map_package ?? '')) {
        registerMap(raid.map_id, raid.map_package, raid);
      }
    }
  }

  for (const entry of mapsDbEntries) {
    if (isRecord(entry) && ID.test(entry.map_id ?? '') && !raidMapsById.has(entry.map_id)) {
      const pkg = MAP_PACKAGE.test(entry.map_package ?? '')
        ? entry.map_package
        : `/Game/ShipLayouts/Maps/L_${titleFromMapId(entry.map_id).replaceAll(' ', '')}Raid`;
      registerMap(entry.map_id, pkg, entry);
    }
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
    raidMaps: Object.freeze([...raidMapsById.values()]),
    document: structuredClone(document),
  });
}

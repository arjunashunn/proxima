import { existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { SchemaSet } from './schema-validator.js';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const SCHEMA_PATH = join(ROOT, 'tools', 'content-validator', 'schemas', 'shipboard-catalog.schema.json');
const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MESH_ASSET_PATH = /^\/Game\/((?:[A-Za-z0-9_]+\/)*([A-Za-z0-9_]+))(?:\.\2)?$/;
const ANIM_CLASS_PATH = /^\/Game\/((?:[A-Za-z0-9_]+\/)*([A-Za-z0-9_]+))(?:\.\2_C)?$/;

function loadSchema() {
  return JSON.parse(readFileSync(SCHEMA_PATH, 'utf8'));
}

function isRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function resolvePresentationAssetFile(key, asset, projectRoot) {
  const pattern = key === 'animation_class' ? ANIM_CLASS_PATH : MESH_ASSET_PATH;
  const match = typeof asset === 'string' ? pattern.exec(asset) : null;
  if (!match) return null;
  return join(projectRoot, 'Content', `${match[1]}.uasset`);
}

function validatePresentation(presentation, enabled, path, projectRoot, add) {
  const packagedRuntime = existsSync(join(projectRoot, 'manifest.json'))
    && !existsSync(join(projectRoot, 'proxima.uproject'));
  for (const key of ['character_mesh_asset', 'animation_class']) {
    const asset = presentation?.[key];
    if (asset !== null && typeof asset !== 'string') {
      add(`${path}.${key}`, 'presentation.reference', 'must be null or a source asset path');
      continue;
    }
    if (!enabled) continue;
    const assetFile = resolvePresentationAssetFile(key, asset, projectRoot);
    if (!assetFile) {
      add(`${path}.${key}`, 'presentation.required', 'spawn-enabled NPCs require an approved /Game asset reference');
      continue;
    }
    if (!packagedRuntime && !existsSync(assetFile)) {
      add(`${path}.${key}`, 'presentation.asset_missing', `referenced source asset does not exist: ${asset}`);
    }
  }
}

export const CANONICAL_SHIP_MAPS = Object.freeze([
  { areaId: 'ship_maintenance_bay', filename: 'ship_maintenance_bay.json', mapPackage: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid', displayName: 'Maintenance Bay', phase: 'beginning', coreLayout: true },
  { areaId: 'ship_transit_concourse', filename: 'ship_transit_concourse.json', mapPackage: '/Game/ShipLayouts/Maps/L_TransitConcourseRaid', displayName: 'Transit Concourse', phase: 'beginning', coreLayout: true },
  { areaId: 'ship_reclamation_plant', filename: 'ship_reclamation_plant.json', mapPackage: '/Game/ShipLayouts/Maps/L_ReclamationPlantRaid', displayName: 'Reclamation Plant', phase: 'beginning', coreLayout: true },
  { areaId: 'ship_hydroponics_ring', filename: 'ship_hydroponics_ring.json', mapPackage: '/Game/ShipLayouts/Maps/L_HydroponicsRingRaid', displayName: 'Hydroponics Ring', phase: 'beginning', coreLayout: false },
  { areaId: 'ship_cargo_spine', filename: 'ship_cargo_spine.json', mapPackage: '/Game/ShipLayouts/Maps/L_CargoSpineRaid', displayName: 'Cargo Spine', phase: 'mid_game', coreLayout: false },
  { areaId: 'ship_hab_terrace', filename: 'ship_hab_terrace.json', mapPackage: '/Game/ShipLayouts/Maps/L_HabTerraceRaid', displayName: 'Habitat Terrace', phase: 'mid_game', coreLayout: false },
  { areaId: 'ship_medbay_quarantine', filename: 'ship_medbay_quarantine.json', mapPackage: '/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid', displayName: 'Medbay Quarantine', phase: 'mid_game', coreLayout: false },
  { areaId: 'ship_agronomy_vault', filename: 'ship_agronomy_vault.json', mapPackage: '/Game/ShipLayouts/Maps/L_AgronomyVaultRaid', displayName: 'Agronomy Vault', phase: 'mid_game', coreLayout: false },
  { areaId: 'ship_reactor_annulus', filename: 'ship_reactor_annulus.json', mapPackage: '/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid', displayName: 'Reactor Annulus', phase: 'end_game', coreLayout: false },
  { areaId: 'ship_security_citadel', filename: 'ship_security_citadel.json', mapPackage: '/Game/ShipLayouts/Maps/L_SecurityCitadelRaid', displayName: 'Security Citadel', phase: 'end_game', coreLayout: false },
  { areaId: 'ship_cryo_vaults', filename: 'ship_cryo_vaults.json', mapPackage: '/Game/ShipLayouts/Maps/L_CryoVaultsRaid', displayName: 'Cryo Vaults', phase: 'end_game', coreLayout: false },
  { areaId: 'ship_command_deck', filename: 'ship_command_deck.json', mapPackage: '/Game/ShipLayouts/Maps/L_CommandDeckRaid', displayName: 'Command Deck', phase: 'end_game', coreLayout: false },
]);

const CANONICAL_MAP_BY_ID = new Map(CANONICAL_SHIP_MAPS.map((entry) => [entry.areaId, entry]));

function loadLayouts(layoutsDir, add) {
  const layouts = new Map();
  for (const { areaId, filename, mapPackage, coreLayout } of CANONICAL_SHIP_MAPS) {
    const filePath = join(layoutsDir, filename);
    if (!coreLayout && !existsSync(filePath)) {
      continue;
    }
    try {
      const layout = JSON.parse(readFileSync(filePath, 'utf8'));
      if (layout.schema_version !== 1 || layout.area_id !== areaId || !Array.isArray(layout.markers)) {
        add(`layouts.${filename}`, 'layout.invalid', 'ship layout schema, area id, or markers are invalid');
        continue;
      }
      if (layout.map !== mapPackage) {
        add(`layouts.${filename}`, 'layout.map_allowlist', 'layout package must match the exact canonical ship map allowlist');
      }
      layouts.set(areaId, layout);
    } catch (error) {
      add(`layouts.${filename}`, 'layout.unavailable', `could not load required layout: ${error.message}`);
    }
  }
  return layouts;
}

function addUniqueIds(entries, path, key, add) {
  const seen = new Set();
  entries.forEach((entry, index) => {
    const id = entry?.[key];
    if (typeof id !== 'string') return;
    if (seen.has(id)) add(`${path}[${index}].${key}`, 'id.duplicate', `duplicate ${key}: ${id}`);
    seen.add(id);
  });
}

function sameBindings(actual, expected) {
  if (!isRecord(actual) || Object.keys(actual).length !== Object.keys(expected).length) return false;
  return Object.entries(expected).every(([key, value]) => actual[key] === value);
}

export function validateShipboardCatalog(document, {
  projectRoot = ROOT,
  layoutsDir = join(projectRoot, 'content', 'ship-layouts'),
} = {}) {
  const errors = [];
  const add = (path, rule, message) => errors.push({ severity: 'error', rule, file: 'shipboard-catalog.json', path, message });
  if (!isRecord(document)) {
    return { errors: [{ severity: 'error', rule: 'type', file: 'shipboard-catalog.json', path: '$', message: 'catalog must be an object' }] };
  }

  const schemaSet = new SchemaSet({ 'shipboard-catalog.schema.json': loadSchema() });
  const structural = schemaSet.validate(document, schemaSet.schemas['shipboard-catalog.schema.json'], 'shipboard-catalog.schema.json');
  structural.errors.forEach((error) => add(error.path, `schema.${error.rule}`, error.message));

  addUniqueIds(document.items ?? [], '$.items', 'definition_id', add);
  addUniqueIds(document.equipment_slots ?? [], '$.equipment_slots', 'slot_id', add);
  addUniqueIds(document.starter_grant?.items ?? [], '$.starter_grant.items', 'slot_id', add);
  addUniqueIds(document.loot_sources ?? [], '$.loot_sources', 'loot_id', add);
  addUniqueIds(document.encounters ?? [], '$.encounters', 'encounter_id', add);
  addUniqueIds(document.encounters ?? [], '$.encounters', 'npc_entity_seed', add);
  addUniqueIds(document.npc_providers ?? [], '$.npc_providers', 'npc_provider_id', add);
  addUniqueIds(document.missions ?? [], '$.missions', 'mission_id', add);
  addUniqueIds(document.missions ?? [], '$.missions', 'map_id', add);
  addUniqueIds(document.missions ?? [], '$.missions', 'goal_id', add);
  addUniqueIds(document.goals ?? [], '$.goals', 'goal_id', add);
  addUniqueIds(document.extractions ?? [], '$.extractions', 'endpoint_id', add);

  const itemById = new Map((document.items ?? []).map((item) => [item?.definition_id, item]));
  const slotById = new Map((document.equipment_slots ?? []).map((slot) => [slot?.slot_id, slot]));
  const providerById = new Map((document.npc_providers ?? []).map((provider) => [provider?.npc_provider_id, provider]));
  const missionById = new Map((document.missions ?? []).map((mission) => [mission?.mission_id, mission]));
  const goalById = new Map((document.goals ?? []).map((goal) => [goal?.goal_id, goal]));
  const layouts = loadLayouts(layoutsDir, add);

  for (const canonicalMap of CANONICAL_SHIP_MAPS) {
    const areaId = canonicalMap.areaId;
    if (!(document.missions ?? []).some((mission) => mission?.map_id === areaId)) {
      add(`maps.${areaId}`, 'mission.coverage_missing', 'each canonical ship area must have an offered safe-return mission');
    }
    if ((document.loot_sources ?? []).filter((source) => source?.map_id === areaId).length < 2) {
      add(`maps.${areaId}`, 'loot.coverage_missing', 'each canonical ship area must define at least two loot sources');
    }
    if (!(document.encounters ?? []).some((encounter) => encounter?.map_id === areaId)) {
      add(`maps.${areaId}`, 'encounter.coverage_missing', 'each canonical ship area must define at least one guard encounter');
    }
    if ((document.extractions ?? []).filter((entry) => entry?.map_id === areaId).length !== 2) {
      add(`maps.${areaId}`, 'extraction.map_coverage', 'each canonical ship area must define exactly two extraction endpoints');
    }
  }

  for (const [areaId, layout] of layouts) {
    const file = `layouts.${areaId}`;
    if (layout.catalog_reference?.path !== 'content/game/shipboard-catalog.json'
      || layout.catalog_reference?.catalog_id !== document.catalog_id
      || layout.catalog_reference?.catalog_version !== document.catalog_version) {
      add(file, 'layout.catalog_reference', 'layout must pin the exact canonical catalog path, ID, and version');
    }

    const extractionMarkers = layout.markers.filter((marker) => marker?.kind === 'extraction');
    const endpointBindings = layout.runtime_contracts?.extraction_endpoint_ids;
    if (!isRecord(endpointBindings)) {
      add(file, 'extraction.layout_bindings', 'layout must bind extraction marker names to endpoint IDs');
    } else {
      for (const marker of extractionMarkers) {
        const matchingMarkers = layout.markers.filter((candidate) => candidate?.name === marker.name);
        const matchingEndpoints = (document.extractions ?? []).filter((entry) =>
          entry?.map_id === areaId && entry.marker_id === marker.name
          && entry.endpoint_id === endpointBindings[marker.name]);
        if (typeof marker.name !== 'string' || matchingMarkers.length !== 1
          || typeof endpointBindings[marker.name] !== 'string' || matchingEndpoints.length !== 1) {
          add(file, 'extraction.layout_bindings', 'each extraction marker must have a unique name and exactly one catalog endpoint');
        }
      }
      for (const markerName of Object.keys(endpointBindings)) {
        if (extractionMarkers.filter((marker) => marker.name === markerName).length !== 1) {
          add(file, 'extraction.layout_bindings', `endpoint binding ${markerName} must name exactly one extraction marker`);
        }
      }
    }

    const guardBindings = Object.fromEntries((document.encounters ?? [])
      .filter((encounter) => encounter.map_id === areaId)
      .map((encounter) => [encounter.post_marker, encounter.encounter_id]));
    const layoutGuardMarkers = layout.markers.filter((marker) => marker.kind === 'guard');
    const layoutGuardBindings = layout.catalog_bindings?.guard_encounters;
    if (layoutGuardMarkers.length !== Object.keys(guardBindings).length
      || !sameBindings(layoutGuardBindings, guardBindings)
      || layoutGuardMarkers.some((marker) => !Object.hasOwn(guardBindings, marker.name))) {
      add(file, 'layout.guard_binding_coverage', 'every authored guard marker must map to exactly one catalog encounter');
    }

    const lootBindings = Object.fromEntries((document.loot_sources ?? [])
      .filter((source) => source.map_id === areaId)
      .map((source) => [source.marker_id, source.loot_id]));
    const layoutLootMarkers = layout.markers.filter((marker) => marker.kind === 'loot');
    const layoutLootBindings = layout.catalog_bindings?.loot_sources;
    if (layoutLootMarkers.length !== Object.keys(lootBindings).length
      || !sameBindings(layoutLootBindings, lootBindings)
      || layoutLootMarkers.some((marker) => !Object.hasOwn(lootBindings, marker.name))) {
      add(file, 'layout.loot_binding_coverage', 'every authored loot marker must map to exactly one canonical loot source');
    }

    const providerBindings = Object.fromEntries((document.npc_providers ?? [])
      .filter((provider) => provider.area_id === areaId)
      .map((provider) => [provider.post_anchor_marker, provider.npc_provider_id]));
    if (!sameBindings(layout.catalog_bindings?.npc_providers, providerBindings)) {
      add(file, 'layout.provider_binding_coverage', 'layout NPC provider bindings must exactly match catalog providers');
    }
  }

  if (!slotById.has(document.selected_weapon_slot_id)) {
    add('$.selected_weapon_slot_id', 'ref.unresolved', `unknown selected weapon slot ${document.selected_weapon_slot_id}`);
  } else {
    const selectedStarterWeapon = (document.starter_grant?.items ?? []).find((entry) =>
      entry?.slot_id === document.selected_weapon_slot_id && itemById.get(entry.definition_id)?.weapon);
    if (!selectedStarterWeapon) {
      add('$.starter_grant.items', 'starter.selected_weapon', 'starter grant must provide a weapon in the selected weapon slot');
    } else {
      const weapon = itemById.get(selectedStarterWeapon.definition_id)?.weapon;
      if (!(document.starter_grant?.items ?? []).some((entry) =>
        entry?.definition_id === weapon.ammo_definition_id && entry.quantity > 0)) {
        add('$.starter_grant.items', 'starter.reserve_ammo',
          'starter grant must supply compatible reserve ammunition for its selected weapon');
      }
    }
    if ((slotById.get(document.selected_weapon_slot_id)?.allowed_definition_ids ?? [])
      .some((id) => !isRecord(itemById.get(id)?.weapon))) {
      add('$.selected_weapon_slot_id', 'slot.weapon_only',
        'the selected weapon slot must allow only weapon definitions');
    }
  }

  if ((document.starter_grant?.items ?? []).length > document.stash_capacity_slots) {
    add('$.starter_grant.items', 'starter.stash_capacity',
      'starter item instances cannot exceed the account stash capacity');
  }

  for (const [index, item] of (document.items ?? []).entries()) {
    if (!isRecord(item)) continue;
    if (item.weapon !== null && !isRecord(item.weapon)) {
      add(`$.items[${index}].weapon`, 'weapon.type', 'weapon must be an object or null');
    }
    if (item.category === 'weapon' && !isRecord(item.weapon)) {
      add(`$.items[${index}].weapon`, 'weapon.identity', 'weapon category requires a weapon definition');
    }
    if (item.equipment_slot_id && !slotById.has(item.equipment_slot_id)) {
      add(`$.items[${index}].equipment_slot_id`, 'ref.unresolved', `unknown equipment slot ${item.equipment_slot_id}`);
    }
    if (isRecord(item.weapon)) {
      if (item.max_stack_quantity !== 1 || item.category !== 'weapon') {
        add(`$.items[${index}]`, 'weapon.identity', 'weapon definitions must have weapon category and stack size one');
      }
      const ammo = itemById.get(item.weapon.ammo_definition_id);
      if (!ammo || ammo.category !== 'ammunition') {
        add(`$.items[${index}].weapon.ammo_definition_id`, 'ref.unresolved', 'weapon ammunition must resolve to an ammunition item');
      }
      if (item.weapon.initial_ammo > item.weapon.capacity) {
        add(`$.items[${index}].weapon.initial_ammo`, 'weapon.capacity', 'initial ammo cannot exceed magazine capacity');
      }
      if (item.weapon.max_shot_transactions < item.weapon.initial_ammo) {
        add(`$.items[${index}].weapon.max_shot_transactions`, 'weapon.transactions', 'shot transaction limit must cover the initial magazine');
      }
    }
  }

  for (const [index, slot] of (document.equipment_slots ?? []).entries()) {
    if (!isRecord(slot)) continue;
    const seenDefinitions = new Set();
    for (const [definitionIndex, definitionId] of (slot.allowed_definition_ids ?? []).entries()) {
      if (seenDefinitions.has(definitionId)) {
        add(`$.equipment_slots[${index}].allowed_definition_ids[${definitionIndex}]`, 'slot.duplicate_definition',
          `duplicate allowed item ${definitionId}`);
      }
      seenDefinitions.add(definitionId);
      const item = itemById.get(definitionId);
      if (!item) {
        add(`$.equipment_slots[${index}].allowed_definition_ids[${definitionIndex}]`, 'ref.unresolved', `unknown item ${definitionId}`);
      } else if (item.equipment_slot_id !== slot.slot_id) {
        add(`$.equipment_slots[${index}].allowed_definition_ids[${definitionIndex}]`, 'slot.mismatch', `${definitionId} does not declare slot ${slot.slot_id}`);
      }
    }
  }

  for (const [index, grantItem] of (document.starter_grant?.items ?? []).entries()) {
    const item = itemById.get(grantItem?.definition_id);
    const slot = slotById.get(grantItem?.slot_id);
    if (!item) add(`$.starter_grant.items[${index}].definition_id`, 'ref.unresolved', `unknown item ${grantItem?.definition_id}`);
    if (!slot) add(`$.starter_grant.items[${index}].slot_id`, 'ref.unresolved', `unknown slot ${grantItem?.slot_id}`);
    if (item && slot && !slot.allowed_definition_ids?.includes(item.definition_id)) {
      add(`$.starter_grant.items[${index}]`, 'starter.slot_mismatch', 'starter item is not allowed in its assigned slot');
    }
    if (item && grantItem.quantity > item.max_stack_quantity) {
      add(`$.starter_grant.items[${index}].quantity`, 'quantity.exceeds_stack', 'starter quantity exceeds the item stack limit');
    }
  }

  for (const [index, source] of (document.loot_sources ?? []).entries()) {
    const canonicalMap = CANONICAL_MAP_BY_ID.get(source?.map_id);
    const layout = layouts.get(source?.map_id);
    const marker = layout?.markers?.find((candidate) => candidate.name === source?.marker_id);
    if (!canonicalMap) add(`$.loot_sources[${index}].map_id`, 'ref.unresolved', `unknown authored map ${source?.map_id}`);
    else if (layout && marker?.kind !== 'loot') add(`$.loot_sources[${index}].marker_id`, 'marker.invalid', 'loot source must bind to an authored loot marker');
    for (const [itemIndex, lootItem] of (source?.items ?? []).entries()) {
      const item = itemById.get(lootItem?.definition_id);
      if (!item) add(`$.loot_sources[${index}].items[${itemIndex}].definition_id`, 'ref.unresolved', `unknown item ${lootItem?.definition_id}`);
      else if (lootItem.quantity > item.max_stack_quantity) {
        add(`$.loot_sources[${index}].items[${itemIndex}].quantity`, 'quantity.exceeds_stack', `${item.definition_id} exceeds its stack limit`);
      }
    }
  }

  for (const [index, encounter] of (document.encounters ?? []).entries()) {
    if (!isRecord(encounter)) continue;
    const canonicalMap = CANONICAL_MAP_BY_ID.get(encounter.map_id);
    const layout = layouts.get(encounter.map_id);
    const markers = new Map((layout?.markers ?? []).map((marker) => [marker.name, marker]));
    if (!canonicalMap) add(`$.encounters[${index}].map_id`, 'ref.unresolved', `unknown authored map ${encounter.map_id}`);
    if (layout && markers.get(encounter.post_marker)?.kind !== 'guard') {
      add(`$.encounters[${index}].post_marker`, 'marker.invalid', 'guard post must bind to an authored guard marker');
    }
    for (const [waypointIndex, markerId] of (encounter.waypoint_markers ?? []).entries()) {
      if (layout && markers.get(markerId)?.kind !== 'patrol') {
        add(`$.encounters[${index}].waypoint_markers[${waypointIndex}]`, 'marker.invalid', 'guard waypoint must bind to an authored patrol marker');
      }
    }
    const weapon = itemById.get(encounter.weapon_definition_id);
    if (!weapon?.weapon) add(`$.encounters[${index}].weapon_definition_id`, 'ref.weapon', 'guard weapon must resolve to a weapon item');
    else if (weapon.weapon.ammo_definition_id !== encounter.ammo_definition_id) {
      add(`$.encounters[${index}].ammo_definition_id`, 'weapon.ammo_mismatch', 'guard ammo must match the referenced weapon definition');
    }
    for (const [equipmentIndex, gear] of (encounter.additional_equipment ?? []).entries()) {
      const item = itemById.get(gear?.definition_id);
      if (!item) add(`$.encounters[${index}].additional_equipment[${equipmentIndex}].definition_id`, 'ref.unresolved', `unknown item ${gear?.definition_id}`);
      else if (gear.quantity > item.max_stack_quantity) {
        add(`$.encounters[${index}].additional_equipment[${equipmentIndex}].quantity`, 'quantity.exceeds_stack', `${item.definition_id} exceeds its stack limit`);
      }
    }
    if (encounter.behavior?.attack_range_cm > encounter.behavior?.sight_range_cm) {
      add(`$.encounters[${index}].behavior.attack_range_cm`, 'behavior.range', 'attack range cannot exceed sight range');
    }
    if (weapon?.weapon && encounter.behavior?.attack_range_cm > weapon.weapon.range) {
      add(`$.encounters[${index}].behavior.attack_range_cm`, 'behavior.weapon_range', 'guard attack range cannot exceed weapon range');
    }
    validatePresentation(encounter.presentation, encounter.spawn_enabled, `$.encounters[${index}].presentation`, projectRoot, add);
  }

  for (const [index, provider] of (document.npc_providers ?? []).entries()) {
    if (!isRecord(provider)) continue;
    const layout = layouts.get(provider.area_id);
    const markers = new Map((layout?.markers ?? []).map((marker) => [marker.name, marker]));
    if (!layout) add(`$.npc_providers[${index}].area_id`, 'ref.unresolved', `unknown authored area ${provider.area_id}`);
    if (markers.get(provider.post_anchor_marker)?.kind !== 'civilian_post_anchor') {
      add(`$.npc_providers[${index}].post_anchor_marker`, 'marker.invalid', 'provider anchor must resolve to a civilian post anchor');
    }
    const route = layout?.civilian_route_proposal;
    if (route?.post_anchor !== provider.post_anchor_marker
      || route?.actor_post_marker !== provider.actor_post_marker
      || JSON.stringify(route?.waypoints) !== JSON.stringify(provider.waypoint_markers)) {
      add(`$.npc_providers[${index}]`, 'provider.route_mismatch', 'provider anchor, actor post tag, and ordered route must exactly match the authored proposal');
    }
    for (const [waypointIndex, markerId] of (provider.waypoint_markers ?? []).entries()) {
      if (markers.get(markerId)?.kind !== 'civilian_waypoint') {
        add(`$.npc_providers[${index}].waypoint_markers[${waypointIndex}]`, 'marker.invalid', 'provider route must use authored civilian waypoint markers');
      }
    }
    const anchorPosition = markers.get(provider.post_anchor_marker)?.position;
    const routePositions = (provider.waypoint_markers ?? []).map((markerId) => markers.get(markerId)?.position);
    const acceptanceRadius = provider.routine?.acceptance_radius_cm;
    const points = [anchorPosition, ...routePositions, anchorPosition];
    if (!Array.isArray(anchorPosition) || routePositions.length < 2
      || routePositions.some((position) => !Array.isArray(position) || position.length !== 3)
      || points.some((position) => !Array.isArray(position) || position.length !== 3
        || position.some((coordinate) => !Number.isFinite(coordinate)))
      || points.slice(1).some((position, pointIndex) => {
        const previous = points[pointIndex];
        const distanceSquared = position.reduce((sum, coordinate, axis) =>
          sum + (coordinate - previous[axis]) ** 2, 0);
        return distanceSquared <= acceptanceRadius ** 2;
      })) {
      add(`$.npc_providers[${index}].routine.acceptance_radius_cm`, 'provider.routine_geometry', 'routine route legs and return leg must exceed the acceptance radius');
    }
    validatePresentation(provider.presentation, provider.spawn_enabled, `$.npc_providers[${index}].presentation`, projectRoot, add);
    for (const [missionIndex, missionId] of (provider.mission_ids ?? []).entries()) {
      const mission = missionById.get(missionId);
      if (!mission || mission.npc_provider_id !== provider.npc_provider_id) {
        add(`$.npc_providers[${index}].mission_ids[${missionIndex}]`, 'ref.unresolved', `mission ${missionId} is not linked to this provider`);
      }
    }
  }

  const extractionIds = new Set();
  for (const [index, extraction] of (document.extractions ?? []).entries()) {
    const canonicalMap = CANONICAL_MAP_BY_ID.get(extraction?.map_id);
    const layout = layouts.get(extraction?.map_id);
    const marker = layout?.markers?.find((candidate) => candidate.name === extraction?.marker_id);
    const expectedId = layout?.runtime_contracts?.extraction_endpoint_ids?.[extraction?.marker_id];
    if (!canonicalMap) add(`$.extractions[${index}].map_id`, 'ref.unresolved', `unknown authored map ${extraction?.map_id}`);
    else if (layout && (marker?.kind !== 'extraction' || expectedId !== extraction.endpoint_id)) {
      add(`$.extractions[${index}]`, 'extraction.marker_binding', 'endpoint id and marker must match the source ship layout');
    }
    const expectedRadius = layout?.runtime_contracts?.extraction_radius_cm ?? 250;
    const expectedHold = layout?.runtime_contracts?.extraction_hold_seconds ?? 8;
    if (extraction?.radius_cm !== expectedRadius || extraction?.hold_seconds !== expectedHold) {
      add(`$.extractions[${index}]`, 'extraction.tuning_mismatch', 'endpoint tuning must match the source ship layout');
    }
    extractionIds.add(extraction?.endpoint_id);
  }
  if (extractionIds.size !== CANONICAL_SHIP_MAPS.length * 2) {
    add('$.extractions', 'extraction.count', `the ${CANONICAL_SHIP_MAPS.length} canonical maps must provide ${CANONICAL_SHIP_MAPS.length * 2} unique extraction endpoints`);
  }

  for (const [index, mission] of (document.missions ?? []).entries()) {
    if (!isRecord(mission)) continue;
    const goal = goalById.get(mission.goal_id);
    const provider = providerById.get(mission.npc_provider_id);
    const canonicalMap = CANONICAL_MAP_BY_ID.get(mission.area_id);
    const layout = layouts.get(mission.area_id);
    if (!goal || goal.objective_id !== mission.objective_id || goal.event_type !== mission.event_type) {
      add(`$.missions[${index}].goal_id`, 'mission.goal_binding', 'mission objective and event must match a source-controlled quest goal');
    }
    if (!provider || provider.provider_id !== document.provider_id || !provider.mission_ids?.includes(mission.mission_id)) {
      add(`$.missions[${index}].npc_provider_id`, 'mission.provider_binding', 'mission must be offered by its authored NPC provider');
    }
    if (!canonicalMap || mission.map_id !== mission.area_id
      || (layout ? mission.map_package !== layout.map : mission.map_package !== canonicalMap.mapPackage)) {
      add(`$.missions[${index}].map_package`, 'mission.map_binding', 'mission must match an authored ship layout and package');
    }
    const expectedEvent = typeof mission.map_id === 'string' && mission.map_id.startsWith('ship_')
      ? `shipboard.extraction.${mission.map_id.slice('ship_'.length)}` : null;
    if (!expectedEvent || mission.event_type !== expectedEvent) {
      add(`$.missions[${index}].event_type`, 'mission.event',
        'extraction event must identify the same authored map as the mission');
    }
    if (!(document.extractions ?? []).some((endpoint) => endpoint.map_id === mission.map_id)) {
      add(`$.missions[${index}].map_id`, 'mission.extraction_missing', 'mission map must have at least one authored extraction endpoint');
    }
  }

  for (const [index, goalIdGroup] of (document.project?.required_goal_groups ?? []).entries()) {
    for (const [goalIndex, goalId] of goalIdGroup.entries()) {
      if (!goalById.has(goalId)) add(`$.project.required_goal_groups[${index}][${goalIndex}]`, 'ref.unresolved', `unknown quest goal ${goalId}`);
    }
  }

  for (const [index, goal] of (document.goals ?? []).entries()) {
    if (!isRecord(goal)) continue;
    if (goal.required_count !== 1) {
      add(`$.goals[${index}].required_count`, 'mission.required_count',
        'the first-playable safe-return objective requires exactly one committed extraction');
    }
    if (!(document.missions ?? []).some((mission) => mission?.goal_id === goal.goal_id)) {
      add(`$.goals[${index}].goal_id`, 'mission.goal_unoffered',
        'each quest goal must be offered by a mission with a source map');
    }
    for (const [prerequisiteIndex, prerequisiteId] of (goal.prerequisite_goal_ids ?? []).entries()) {
      if (!goalById.has(prerequisiteId)) add(`$.goals[${index}].prerequisite_goal_ids[${prerequisiteIndex}]`, 'ref.unresolved', `unknown quest goal ${prerequisiteId}`);
    }
  }

  const visiting = new Set();
  const visited = new Set();
  function visitGoal(goalId) {
    if (visiting.has(goalId)) return true;
    if (visited.has(goalId)) return false;
    const goal = goalById.get(goalId);
    if (!isRecord(goal)) return false;
    visiting.add(goalId);
    const cyclic = Array.isArray(goal.prerequisite_goal_ids) && goal.prerequisite_goal_ids.some(visitGoal);
    visiting.delete(goalId);
    visited.add(goalId);
    return cyclic;
  }
  if ([...goalById.keys()].some(visitGoal)) {
    add('$.goals', 'mission.prerequisite_cycle', 'quest goal prerequisites must not contain a cycle');
  }
  if ((document.project?.prerequisite_project_ids ?? []).length > 0) {
    add('$.project.prerequisite_project_ids', 'mission.project_prerequisite',
      'the local mission catalog contains only this project and cannot resolve prerequisite projects');
  }

  return { errors };
}

export function validateShipboardCatalogFile(filename, options = {}) {
  let document;
  try {
    document = JSON.parse(readFileSync(filename, 'utf8'));
  } catch (error) {
    return {
      errors: [{
        severity: 'error',
        rule: 'file.parse',
        file: String(filename),
        path: '$',
        message: `could not read JSON catalog: ${error.message}`,
      }],
    };
  }
  return validateShipboardCatalog(document, options);
}


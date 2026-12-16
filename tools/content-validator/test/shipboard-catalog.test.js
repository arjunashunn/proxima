import { test } from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { randomUUID } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { validateShipboardCatalog } from '../src/shipboard-catalog-validator.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const catalogPath = join(root, 'content', 'game', 'shipboard-catalog.json');
const sourceCatalog = () => JSON.parse(readFileSync(catalogPath, 'utf8'));
const rules = (result) => result.errors.map((error) => error.rule);

test('authored first-playable catalog is schema-valid and cross-linked to ship layouts', () => {
  const result = validateShipboardCatalog(sourceCatalog(), { projectRoot: root });
  assert.deepEqual(result.errors, []);
});

test('starter grant and map loot must resolve to canonical items within stack limits', () => {
  const catalog = sourceCatalog();
  catalog.starter_grant.items[0].definition_id = 'shipboard.weapon.missing';
  catalog.loot_sources[0].items[0].quantity = 99;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('ref.unresolved'));
  assert.ok(rules(result).includes('quantity.exceeds_stack'));
});

test('starter grant must fit the stash and use unique slots with compatible reserve ammunition', () => {
  const catalog = sourceCatalog();
  catalog.starter_grant.items = catalog.starter_grant.items.filter((item) => item.slot_id !== 'ammo_reserve');
  catalog.starter_grant.items.push({ ...catalog.starter_grant.items[0] });
  catalog.stash_capacity_slots = 1;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(result.errors.some((error) => error.rule === 'id.duplicate' && error.path.startsWith('$.starter_grant')));
  assert.ok(rules(result).includes('starter.reserve_ammo'));
  assert.ok(rules(result).includes('starter.stash_capacity'));
});

test('weapon definitions and slot contents meet native runtime catalog constraints', () => {
  const catalog = sourceCatalog();
  const weapon = catalog.items.find((item) => item.definition_id === 'shipboard.weapon.pressure_rivet_carbine');
  weapon.max_stack_quantity = 2;
  weapon.category = 'utility';
  const primary = catalog.equipment_slots.find((slot) => slot.slot_id === catalog.selected_weapon_slot_id);
  primary.allowed_definition_ids.push(primary.allowed_definition_ids[0], 'shipboard.equipment.handlamp');
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('weapon.identity'));
  assert.ok(rules(result).includes('slot.duplicate_definition'));
  assert.ok(rules(result).includes('slot.weapon_only'));
});

test('loot items cannot use unsupported categories or weapon categories without a weapon definition', () => {
  const catalog = sourceCatalog();
  const unrecognized = catalog.items.find((item) => item.definition_id === 'shipboard.salvage.filter_cartridge');
  const incompleteWeapon = catalog.items.find((item) => item.definition_id === 'shipboard.salvage.ceramic_rivet_cache');
  unrecognized.category = 'unregistered_category';
  incompleteWeapon.category = 'weapon';
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(result.errors.some((error) =>
    error.rule === 'schema.enum' && error.path.endsWith('.category')));
  assert.ok(result.errors.some((error) =>
    error.rule === 'weapon.identity' && error.path.endsWith('.weapon')));
});

test('guard markers, weapon-ammo pairing, and gameplay ranges must remain consistent', () => {
  const catalog = sourceCatalog();
  catalog.encounters[0].post_marker = 'MissingPost';
  catalog.encounters[0].ammo_definition_id = 'shipboard.ammo.wrong_round';
  catalog.encounters[0].behavior.attack_range_cm = 9999;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('marker.invalid'));
  assert.ok(rules(result).includes('weapon.ammo_mismatch'));
  assert.ok(rules(result).includes('behavior.range'));
  assert.ok(rules(result).includes('behavior.weapon_range'));
});

test('extractions must exactly match all six authored marker IDs and tuning', () => {
  const catalog = sourceCatalog();
  catalog.extractions[0].endpoint_id = 'ship_maintenance_bay.fake_return';
  catalog.extractions[1].hold_seconds = 9;
  catalog.extractions.pop();
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('extraction.marker_binding'));
  assert.ok(rules(result).includes('extraction.tuning_mismatch'));
  assert.ok(rules(result).includes('extraction.count'));
});

test('every extraction marker must have a unique name and exactly one catalog endpoint', () => {
  const layoutsDir = join(root, 'tools', 'content-validator', 'test', `.layout-contract-${randomUUID()}`);
  const areas = ['ship_maintenance_bay', 'ship_transit_concourse', 'ship_reclamation_plant'];
  try {
    mkdirSync(layoutsDir);
    for (const area of areas) {
      const layout = JSON.parse(readFileSync(join(root, 'content', 'ship-layouts', `${area}.json`), 'utf8'));
      if (area === 'ship_transit_concourse') {
        layout.markers.push({ name: 'UnboundReturn', kind: 'extraction', position: [500, 500, 100] });
        layout.markers.push({ name: 'ConcourseReturn', kind: 'route', position: [600, 500, 100] });
        layout.runtime_contracts.extraction_endpoint_ids.GhostReturn = 'ship_transit_concourse.ghost_return';
      }
      writeFileSync(join(layoutsDir, `${area}.json`), JSON.stringify(layout));
    }
    const errors = validateShipboardCatalog(sourceCatalog(), { projectRoot: root, layoutsDir }).errors
      .filter((error) => error.rule === 'extraction.layout_bindings');
    assert.equal(errors.length, 3);
    assert.ok(errors.every((error) => error.path === 'layouts.ship_transit_concourse'));
  } finally {
    rmSync(layoutsDir, { recursive: true, force: true });
  }
});

test('a mission and layout cannot jointly redirect a ship map to an unapproved package', () => {
  const layoutsDir = join(root, 'tools', 'content-validator', 'test', `.layout-contract-${randomUUID()}`);
  const catalog = sourceCatalog();
  const areas = ['ship_maintenance_bay', 'ship_transit_concourse', 'ship_reclamation_plant'];
  try {
    mkdirSync(layoutsDir);
    for (const area of areas) {
      const layout = JSON.parse(readFileSync(join(root, 'content', 'ship-layouts', `${area}.json`), 'utf8'));
      if (area === 'ship_maintenance_bay') {
        layout.map = '/Game/ShipLayouts/Maps/Planet/L_MaintenanceBayRaid';
        catalog.missions.find((mission) => mission.map_id === area).map_package = layout.map;
      }
      writeFileSync(join(layoutsDir, `${area}.json`), JSON.stringify(layout));
    }
    const result = validateShipboardCatalog(catalog, { projectRoot: root, layoutsDir });
    assert.ok(rules(result).includes('layout.map_allowlist'));
    assert.ok(!rules(result).includes('mission.map_binding'));
  } finally {
    rmSync(layoutsDir, { recursive: true, force: true });
  }
});

test('spawn-enabled NPC requires real, existing mounted mesh and animation assets', () => {
  const catalog = sourceCatalog();
  assert.ok(catalog.encounters.every((encounter) => encounter.spawn_enabled === true));
  assert.ok(catalog.npc_providers.every((provider) => provider.spawn_enabled === true));
  catalog.encounters[0].presentation.character_mesh_asset = null;
  catalog.encounters[0].presentation.animation_class = null;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('presentation.required'));
  catalog.encounters[0].presentation.character_mesh_asset = '/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple_C';
  catalog.encounters[0].presentation.animation_class = '/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.Wrong_C';
  assert.ok(rules(validateShipboardCatalog(catalog, { projectRoot: root })).includes('presentation.required'));
  catalog.encounters[0].presentation.character_mesh_asset = '/Game/Characters/UnapprovedCandidate';
  catalog.encounters[0].presentation.animation_class = '/Game/Animation/UnapprovedCandidate';
  assert.ok(rules(validateShipboardCatalog(catalog, { projectRoot: root })).includes('presentation.asset_missing'));
});

test('mission quest goal and NPC provider linkage are validated', () => {
  const catalog = sourceCatalog();
  catalog.missions[0].event_type = 'shipboard.damage.guard';
  catalog.npc_providers[0].mission_ids.pop();
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('mission.goal_binding'));
  assert.ok(rules(result).includes('mission.event'));
  assert.ok(rules(result).includes('mission.provider_binding'));
});

test('a matching goal cannot assign a different map extraction event to the mission', () => {
  const catalog = sourceCatalog();
  catalog.missions[0].event_type = catalog.missions[1].event_type;
  catalog.goals[0].event_type = catalog.missions[1].event_type;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('mission.event'));
  assert.ok(!rules(result).includes('mission.goal_binding'));
});

test('safe-return missions cannot share a map or goal or require multiple extractions', () => {
  const catalog = sourceCatalog();
  catalog.missions[1].map_id = catalog.missions[0].map_id;
  catalog.missions[1].goal_id = catalog.missions[0].goal_id;
  catalog.goals[0].required_count = 2;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(result.errors.some((error) => error.rule === 'id.duplicate' && error.path.endsWith('.map_id')));
  assert.ok(result.errors.some((error) => error.rule === 'id.duplicate' && error.path.endsWith('.goal_id')));
  assert.ok(rules(result).includes('mission.required_count'));
  assert.ok(rules(result).includes('mission.goal_unoffered'));
});

test('quest dependencies must be resolvable and acyclic in the local service catalog', () => {
  const catalog = sourceCatalog();
  catalog.goals[0].prerequisite_goal_ids = [catalog.goals[1].goal_id];
  catalog.goals[1].prerequisite_goal_ids = [catalog.goals[0].goal_id];
  catalog.project.prerequisite_project_ids = ['shipboard-other-project'];
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('mission.prerequisite_cycle'));
  assert.ok(rules(result).includes('mission.project_prerequisite'));
});

test('removing a complete mission chain cannot silently omit a ship area', () => {
  const catalog = sourceCatalog();
  const removed = catalog.missions.pop();
  catalog.goals = catalog.goals.filter((goal) => goal.goal_id !== removed.goal_id);
  catalog.project.required_goal_groups = catalog.project.required_goal_groups
    .filter((group) => !group.includes(removed.goal_id));
  catalog.npc_providers[0].mission_ids = catalog.npc_providers[0].mission_ids
    .filter((id) => id !== removed.mission_id);
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('mission.coverage_missing'));
});

test('NPC provider route must preserve the layout waypoint order and full route', () => {
  const catalog = sourceCatalog();
  catalog.npc_providers[0].waypoint_markers.reverse();
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('provider.route_mismatch'));
});

test('layout loot markers must all bind to canonical catalog loot sources', () => {
  const catalog = sourceCatalog();
  const idx = catalog.loot_sources.findIndex((source) => source.map_id === 'ship_reclamation_plant');
  catalog.loot_sources.splice(idx, 1);
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('layout.loot_binding_coverage'));
});

test('layouts must pin the canonical catalog ID and revision', () => {
  const catalog = sourceCatalog();
  catalog.catalog_version = '1.0.1';
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(result.errors.filter((error) => error.rule === 'layout.catalog_reference').length >= 3);
});

test('NPC provider requires authored actor and civilian routine tuning', () => {
  const catalog = sourceCatalog();
  catalog.npc_providers[0].actor.initial_health = 0;
  catalog.npc_providers[0].routine.acceptance_radius_cm = 10000;
  const result = validateShipboardCatalog(catalog, { projectRoot: root });
  assert.ok(rules(result).includes('schema.minimum'));
  assert.ok(rules(result).includes('provider.routine_geometry'));
});

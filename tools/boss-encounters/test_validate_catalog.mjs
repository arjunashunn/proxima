import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';
import { validateCatalog } from './validate_catalog.mjs';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const catalogPath = resolve(root, 'content', 'game', 'bosses', 'shipboard-boss-roster.json');
const sourceCatalog = async () => JSON.parse(await readFile(catalogPath, 'utf8'));

test('authored roster has twenty fully referenced three-phase encounters', async () => {
  assert.deepEqual(validateCatalog(await sourceCatalog()), []);
});

test('duplicate boss identity and missing profile are rejected', async () => {
  const catalog = await sourceCatalog();
  catalog.bosses[1].boss_id = catalog.bosses[0].boss_id;
  catalog.bosses[1].phases[0].ability_profile_ids[0] = 'shipboard.boss_profile.missing';
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('boss_id is duplicated')));
  assert.ok(errors.some((error) => error.includes('unknown ability profile')));
});

test('phase thresholds must descend without skipping authored phases', async () => {
  const catalog = await sourceCatalog();
  catalog.bosses[0].phases[2].health_threshold = 0.66;
  assert.ok(validateCatalog(catalog).some((error) =>
    error.includes('must start at 1.0 and decrease strictly')));
});

test('phase IDs and schedules must remain distinct across the roster', async () => {
  const catalog = await sourceCatalog();
  catalog.bosses[0].phases[1].phase_id = 'opening';
  catalog.bosses[1].phases = structuredClone(catalog.bosses[0].phases);
  catalog.bosses[1].role = catalog.bosses[0].role;
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('phase_id is duplicated')));
  assert.ok(errors.some((error) => error.includes('duplicates another boss phase schedule')));
  assert.ok(errors.some((error) => error.includes('duplicates another encounter role')));
});

test('unintegrated spawns and assets cannot be enabled in roster data', async () => {
  const catalog = await sourceCatalog();
  catalog.bosses[0].spawn_enabled = true;
  catalog.bosses[0].presentation = { character_mesh_asset: '/Game/Unapproved' };
  assert.ok(validateCatalog(catalog).some((error) =>
    error.includes('must not enable an unintegrated spawn')));
});

test('unsupported action kinds and non-finite numeric profiles are rejected', async () => {
  const catalog = await sourceCatalog();
  catalog.ability_profiles[0].action_kind = 'client_damage';
  catalog.ability_profiles[1].telegraph_seconds = Number.NaN;
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('action_kind is unsupported')));
  assert.ok(errors.some((error) => error.includes('telegraph_seconds must be finite')));
});

test('attack profiles must require a current server-visible target', async () => {
  const catalog = await sourceCatalog();
  catalog.ability_profiles[0].target_policy = 'none';
  catalog.ability_profiles[0].minimum_range_cm = 0;
  catalog.ability_profiles[0].maximum_range_cm = 0;
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('attacks must require a current server-visible target')));
});

test('catalog must preserve generation-ship scope and proposed status', async () => {
  const catalog = await sourceCatalog();
  catalog.setting_scope = 'planetary_surface';
  catalog.content_status = 'approved';
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('setting_scope must remain generation_ship')));
  assert.ok(errors.some((error) => error.includes('content_status must remain proposed')));
});

test('roster count is exact and every shared profile must be used', async () => {
  const catalog = await sourceCatalog();
  catalog.bosses.pop();
  catalog.ability_profiles.push({
    ability_id: 'shipboard.boss_profile.unused',
    action_kind: 'single_target_attack',
    target_policy: 'required',
    minimum_range_cm: 100,
    maximum_range_cm: 1000,
    telegraph_seconds: 1,
    recovery_seconds: 1,
    cooldown_seconds: 2,
  });
  const errors = validateCatalog(catalog);
  assert.ok(errors.some((error) => error.includes('exactly 20 authored definitions')));
  assert.ok(errors.some((error) => error.includes('ability profiles are unused')));
});

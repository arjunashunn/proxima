import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { validatePlayerHealthPolicy, validatePlayerHealthPolicyFile } from '../src/player-health-policy-validator.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const load = (name) => JSON.parse(readFileSync(join(root, 'content', 'game', name), 'utf8'));
const catalog = load('shipboard-catalog.json');
const validate = (policy) => validatePlayerHealthPolicy(policy, catalog).errors;

test('provisional local health policy is versioned and catalog-bound', () => {
  assert.deepEqual(validate(load('player-health-policy.json')), []);
});

test('policy rejects invalid values, resume resets, unknown fields, and catalog drift', () => {
  const policy = load('player-health-policy.json');
  policy.initial_health = 0;
  policy.max_health = -1;
  policy.max_accepted_damage = 0;
  policy.initialization = 'every_possession';
  policy.persistence = 'durable_profile';
  policy.catalog_version = '1.0.1';
  policy.healing = true;
  const errors = validate(policy);
  for (const field of ['initial_health', 'max_health', 'max_accepted_damage', 'initialization', 'persistence', 'healing']) {
    assert.ok(errors.some((e) => e.path === `$.${field}`), `expected rejection for ${field}`);
  }
  assert.ok(errors.some((e) => e.rule === 'policy.catalog_binding'));
});

test('missing policy file fails closed', () => {
  const result = validatePlayerHealthPolicyFile(join(root, 'content', 'game', 'missing-player-health-policy.json'), catalog);
  assert.ok(result.errors.some((e) => e.rule === 'file.parse'));
});

test('policy revision cannot be rebound to a different matching catalog', () => {
  const policy = load('player-health-policy.json');
  const changedCatalog = structuredClone(catalog);
  policy.catalog_id = changedCatalog.catalog_id = 'proxima.shipboard.other';
  policy.catalog_version = changedCatalog.catalog_version = '1.0.1';
  const errors = validatePlayerHealthPolicy(policy, changedCatalog).errors;
  assert.ok(errors.some((e) => e.rule === 'schema.const' && e.path === '$.catalog_id'));
  assert.ok(errors.some((e) => e.rule === 'schema.const' && e.path === '$.catalog_version'));
});

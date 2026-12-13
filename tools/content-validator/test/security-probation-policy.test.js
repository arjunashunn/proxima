import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { validateSecurityProbationPolicy, validateSecurityProbationPolicyFile } from '../src/security-probation-policy-validator.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const load = (name) => JSON.parse(readFileSync(join(root, 'content', 'game', name), 'utf8'));
const validate = (policy) => validateSecurityProbationPolicy(policy, load('shipboard-catalog.json')).errors;

test('authored local probation policy is valid and catalog-bound', () => {
  assert.deepEqual(validate(load('security-probation-policy.json')), []);
});

test('probation policy rejects changed recovery, blocked extraction, and catalog drift', () => {
  const policy = load('security-probation-policy.json');
  policy.recovery_raid_requirement = 'same_raid';
  policy.extraction = 'blocked';
  policy.catalog_version = '1.0.1';
  const errors = validate(policy);
  assert.ok(errors.some((e) => e.path === '$.recovery_raid_requirement'));
  assert.ok(errors.some((e) => e.path === '$.extraction'));
  assert.ok(errors.some((e) => e.rule === 'policy.catalog_binding'));
});

test('probation revision cannot be rebound to a different matching catalog', () => {
  const policy = load('security-probation-policy.json');
  const catalog = load('shipboard-catalog.json');
  policy.catalog_id = catalog.catalog_id = 'proxima.shipboard.other';
  policy.catalog_version = catalog.catalog_version = '1.0.1';
  const errors = validateSecurityProbationPolicy(policy, catalog).errors;
  assert.ok(errors.some((e) => e.rule === 'schema.const' && e.path === '$.catalog_id'));
  assert.ok(errors.some((e) => e.rule === 'schema.const' && e.path === '$.catalog_version'));
});

test('missing probation policy file fails closed', () => {
  const result = validateSecurityProbationPolicyFile(join(root, 'content', 'game', 'missing-probation-policy.json'),
    load('shipboard-catalog.json'));
  assert.ok(result.errors.some((e) => e.rule === 'file.parse'));
});

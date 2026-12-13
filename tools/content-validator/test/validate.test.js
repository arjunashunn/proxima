import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { SchemaSet } from '../src/schema-validator.js';
import { validateRecords, validateDirectory, parseStableId } from '../src/validate.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const validDir = join(root, 'content', '_fixtures', 'valid');
const invalidDir = join(root, 'content', '_fixtures', 'invalid');
const cli = join(root, 'tools', 'content-validator', 'bin', 'validate.js');
const fixtures = () => JSON.parse(readFileSync(join(validDir, 'set.json'), 'utf8'));
const run = (records) => validateRecords(records.map((record) => ({ file: 't.json', record })));
const rules = (r) => r.errors.map((e) => e.rule);

test('schema validator keywords', () => {
  const s = new SchemaSet({});
  const schema = {
    type: 'object', required: ['a'], additionalProperties: false,
    properties: {
      a: { type: 'integer', minimum: 1, maximum: 3 },
      b: { enum: ['x'] },
      c: { type: 'array', minItems: 1, items: { type: 'string', pattern: '^z' } },
    },
  };
  assert.deepEqual(s.validate({ a: 2, b: 'x', c: ['zz'] }, schema).errors, []);
  const got = s.validate({ a: 1.5, b: 'y', c: ['q'], d: 1 }, schema).errors.map((e) => `${e.path}:${e.rule}`);
  assert.deepEqual(got.sort(), ['$.a:type', '$.b:enum', '$.c[0]:pattern', '$.d:additionalProperties'].sort());
  assert.equal(s.validate({}, schema).errors[0].rule, 'required');
  assert.ok(s.validate({ toString: 'not a declared property' }, {
    type: 'object', properties: { known: { type: 'string' } }, additionalProperties: false,
  }).errors.some((e) => e.path === '$.toString' && e.rule === 'additionalProperties'));
});

test('stable ID parsing', () => {
  assert.deepEqual(parseStableId('proxima.item.ns.key_1'), { family: 'item', namespace: 'ns', key: 'key_1' });
  assert.equal(parseStableId('proxima.item.NS.key'), null);
  assert.equal(parseStableId('item.ns.key'), null);
});

test('valid fixture set passes cleanly', () => {
  const r = validateDirectory(validDir);
  assert.deepEqual(r.errors, []);
  assert.deepEqual(r.warnings, []);
  assert.equal(r.recordCount, 9);
});

test('unknown schema version fails closed and skips further checks', () => {
  const recs = fixtures();
  recs[0].schema_version = '2.0';
  recs[0].bogus = true;
  const r = run(recs);
  assert.ok(rules(r).includes('schema_version.unsupported'));
  assert.ok(!rules(r).includes('schema.additionalProperties'));
  recs[0].schema_version = undefined;
  assert.ok(rules(run(recs)).includes('schema_version.unsupported'));
});

test('unknown family rejected', () => {
  const recs = fixtures();
  recs[0].family = 'quest';
  assert.ok(rules(run(recs)).includes('family.unknown'));
});

test('duplicate IDs reported for every occurrence', () => {
  const recs = fixtures();
  recs.push(structuredClone(recs[0]));
  assert.equal(run(recs).errors.filter((e) => e.rule === 'id.duplicate').length, 2);
});

test('dangling and wrong-family references', () => {
  const recs = fixtures();
  recs.find((r) => r.family === 'weapon').ammo_refs = ['proxima.ammo.testfixture.nope'];
  recs.find((r) => r.family === 'ammo').item_ref = 'proxima.weapon.testfixture.sample_rifle';
  const r = rules(run(recs));
  assert.ok(r.includes('ref.unresolved'));
  assert.ok(r.includes('ref.family_mismatch'));
});

test('references reject IDs whose record declares a different family', () => {
  const recs = fixtures();
  const mismatchedTarget = recs.find((r) => r.family === 'item');
  mismatchedTarget.stable_id = 'proxima.ammo.testfixture.identity_mismatch';
  recs.find((r) => r.family === 'weapon').ammo_refs = [mismatchedTarget.stable_id];
  const r = run(recs);
  assert.ok(r.errors.some((e) => e.rule === 'ref.family_mismatch' && e.message.includes('defined as item')));
});

test('retired target is an error, deprecated is a warning', () => {
  const recs = fixtures();
  const ammoItem = recs.find((r) => r.stable_id.endsWith('sample_ammo_item'));
  ammoItem.lifecycle_state = 'deprecated';
  assert.ok(run(recs).warnings.some((w) => w.rule === 'ref.deprecated_target'));
  ammoItem.lifecycle_state = 'retired';
  assert.ok(rules(run(recs)).includes('ref.dead_target'));
});

test('approved record cannot reference unapproved target', () => {
  const recs = fixtures();
  recs.find((r) => r.family === 'ammo').lifecycle_state = 'approved';
  assert.ok(rules(run(recs)).includes('ref.unapproved_target'));
});

test('test-only namespace and leak rules', () => {
  const recs = fixtures();
  recs[0].provenance.test_only = false;
  const r = rules(run(recs));
  assert.ok(r.includes('id.test_namespace'));
  assert.ok(r.includes('ref.test_only_leak'));
});

test('ID family must match record family', () => {
  const recs = fixtures();
  recs[0].stable_id = 'proxima.weapon.testfixture.sample_rifle_item';
  assert.ok(rules(run(recs)).includes('id.family_mismatch'));
});

test('attachment slot must be declared by compatible weapon', () => {
  const recs = fixtures();
  recs.find((r) => r.family === 'attachment').slot = 'muzzle';
  assert.ok(rules(run(recs)).includes('attachment.slot_unsupported'));
});

test('malformed weapon slots report a schema error without crashing reference checks', () => {
  const recs = fixtures();
  recs.find((r) => r.family === 'weapon').attachment_slots = 42;
  const result = run(recs);
  assert.ok(result.errors.some((e) => e.rule === 'schema.type' && e.path === '$.attachment_slots'));
});

test('missing required envelope fields reported, none defaulted', () => {
  const recs = fixtures();
  delete recs[0].revision;
  const e = run(recs).errors.find((x) => x.rule === 'schema.required');
  assert.equal(e.path, '$.revision');
});

test('CLI exit codes', () => {
  const ok = spawnSync(process.execPath, [cli, validDir], { encoding: 'utf8' });
  assert.equal(ok.status, 0, ok.stdout + ok.stderr);
  const bad = spawnSync(process.execPath, [cli, invalidDir], { encoding: 'utf8' });
  assert.equal(bad.status, 1);
  for (const rule of ['id.duplicate', 'ref.unresolved', 'schema_version.unsupported']) assert.match(bad.stdout, new RegExp(rule.replace('.', '\\.')));
  assert.equal(spawnSync(process.execPath, [cli], { encoding: 'utf8' }).status, 2);
  assert.equal(spawnSync(process.execPath, [cli, join(root, 'nonexistent')], { encoding: 'utf8' }).status, 2);
  assert.equal(spawnSync(process.execPath, [cli, validDir, '--strcit'], { encoding: 'utf8' }).status, 2);
  assert.equal(spawnSync(process.execPath, [cli, '--unknown', validDir], { encoding: 'utf8' }).status, 2);
  assert.equal(spawnSync(process.execPath, [cli, validDir, '--json', '--json'], { encoding: 'utf8' }).status, 2);
});

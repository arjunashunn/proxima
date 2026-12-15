import test from 'node:test';
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { rmSync } from 'node:fs';
import { createServer } from 'node:http';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { LocalEncounterRegistry } from '../src/local-encounter-registry.js';
import { createLocalEncounterSnapshotHandler, encounterSnapshotDigest } from '../src/local-encounter-http.js';
import { issueLocalSessionLease } from '../src/local-session-issuer.js';

const raid = '11111111111111111111111111111111';
const catalog = 'a'.repeat(64);
const credential = 'first-owner-credential-at-least-32-characters';
const credential2 = 'second-owner-credential-at-least-32-characters';
const event = '22222222222222222222222222222222';
const manifest = () => ({
  schema_version: 1, raid_instance_id: raid, catalog_digest: catalog,
  manifest_id: 'manifest-1', issuance_key: 'b'.repeat(64),
  encounters: [
    { encounter_key: 'ship.guard', role: 'GUARD', equipment: [
      { definition_id: 'weapon.test', quantity: 1, weapon: true },
      { definition_id: 'tool.test', quantity: 2, weapon: false },
    ] },
    { encounter_key: 'ship.civilian', role: 'CIVILIAN', equipment: [] },
  ],
});

function fixture(t) {
  const filename = resolve(dirname(fileURLToPath(import.meta.url)),
    `.encounter-test-${randomBytes(8).toString('hex')}.sqlite`);
  const epoch = issueLocalSessionLease({ filename, credential });
  const db = new DatabaseSync(filename);
  db.prepare(`INSERT INTO local_admissions
    (raid_instance_id, participant_id, raid_id, idempotency_key, account_id, character_id,
     admission_id, map_id, map_package, loadout_items_json, state, created_at)
    VALUES (?, 'participant', 'raid', 'op', 'account', 'character', 'admission',
      'map', '/Game/Test', '[]', 'ADMITTED', '2026-01-01')`).run(raid);
  const open = (source = { resolveEncounterManifest: async () => manifest() }, session = { epoch, credential }) =>
    new LocalEncounterRegistry(filename, { session, manifestSource: source });
  const stores = [];
  const registry = open();
  stores.push(registry);
  t.after(() => {
    for (const store of stores) store.close();
    db.close();
    for (const suffix of ['', '-wal', '-shm'])
      rmSync(relative(process.cwd(), `${filename}${suffix}`), { force: true });
  });
  return { filename, db, epoch, registry, open: (...args) => {
    const store = open(...args);
    stores.push(store);
    return store;
  } };
}

const init = (registry, minimumRevision = 0) =>
  registry.initialize({ raidInstanceId: raid, catalogDigest: catalog, minimumRevision });
const get = (registry, minimumRevision = 0) => registry.getSnapshot({ raidInstanceId: raid, minimumRevision });
const guard = (snapshot) => snapshot.encounters.find((entry) => entry.role === 'GUARD');

test('issues a complete stable encounter set, rejects conflicting manifests and stale high water', async (t) => {
  const { registry, open, db } = fixture(t);
  assert.equal((await init(registry, 1)).code, 'ENCOUNTER_REVISION_ROLLBACK');
  const first = (await init(registry)).snapshot;
  assert.equal(first.revision, 1);
  assert.equal(first.encounters.length, 2);
  assert.match(guard(first).npc_entity_id, /^[0-9a-f]{32}$/);
  assert.equal(guard(first).original_equipment.length, 2);
  assert.equal(first.encounters[0].original_equipment.length, 0);
  assert.deepEqual((await init(registry)).snapshot, first);
  assert.deepEqual(get(open(), 1).snapshot, first);
  const reordered = manifest();
  reordered.encounters.reverse();
  reordered.encounters[1].equipment.reverse();
  assert.deepEqual((await init(open({ resolveEncounterManifest: async () => reordered }))).snapshot, first);
  const changed = manifest();
  changed.encounters[0].equipment[1].quantity++;
  const conflicting = open({ resolveEncounterManifest: async () => changed });
  assert.equal((await init(conflicting)).code, 'ENCOUNTER_MANIFEST_CONFLICT');
  const rekeyed = manifest();
  rekeyed.issuance_key = 'c'.repeat(64);
  assert.equal((await init(open({ resolveEncounterManifest: async () => rekeyed }))).code,
    'ENCOUNTER_MANIFEST_CONFLICT');
  assert.equal(get(registry, 2).code, 'ENCOUNTER_REVISION_ROLLBACK');
  const invalid = manifest();
  invalid.encounters.push(invalid.encounters[0]);
  const bad = open({ resolveEncounterManifest: async () => invalid });
  assert.equal((await init(bad)).code, 'ENCOUNTER_MANIFEST_UNVERIFIED');
  db.prepare("DELETE FROM local_encounter_identities WHERE encounter_key = 'ship.guard'").run();
  assert.throws(() => get(registry), /integrity failure/);
});

test('the same trusted issuance key reconstructs IDs but high water prevents lost-state initialization', async (t) => {
  const a = fixture(t);
  const b = fixture(t);
  const original = (await init(a.registry)).snapshot;
  assert.equal((await init(b.registry, original.revision)).code, 'ENCOUNTER_REVISION_ROLLBACK');
  const reconstructed = (await init(b.registry)).snapshot;
  assert.deepEqual(reconstructed.encounters, original.encounters);
});

test('lease fencing covers writes, reads, and an asynchronous manifest lookup', async (t) => {
  const { registry, filename, open } = fixture(t);
  let release;
  const delayed = open({ resolveEncounterManifest: () => new Promise((resolveManifest) => { release = resolveManifest; }) });
  const pending = init(delayed);
  const nextEpoch = issueLocalSessionLease({ filename, credential: credential2 });
  release(manifest());
  await assert.rejects(pending, { code: 'LOCAL_LEASE_FENCED' });
  assert.throws(() => get(registry), { code: 'LOCAL_LEASE_FENCED' });
  const next = open(undefined, { epoch: nextEpoch, credential: credential2 });
  assert.equal((await init(next)).snapshot.lease_epoch, nextEpoch);
});

test('stages only an exact combat outbox death once; never claims custody', async (t) => {
  const { registry, db } = fixture(t);
  const first = (await init(registry)).snapshot;
  const targetId = guard(first).npc_entity_id;
  const stage = (deathEventId = event, expectedRevision = 1) =>
    registry.recordCombatDeath({ raidInstanceId: raid, targetId, deathEventId, expectedRevision });
  assert.equal(stage().code, 'COMBAT_DEATH_UNAVAILABLE');
  db.exec(`CREATE TABLE local_combat_deaths (
    operation_id TEXT PRIMARY KEY, raid_instance_id TEXT NOT NULL, target_id TEXT NOT NULL,
    death_json TEXT NOT NULL
  ) STRICT`);
  const death = { target_id: targetId, death: true, resulting_health: 0,
    death_event_id: event, effect_id: event, entity_kind: 'GUARD' };
  db.prepare('INSERT INTO local_combat_deaths VALUES (?, ?, ?, ?)')
    .run('operation', raid, targetId, JSON.stringify({ ...death, entity_kind: 'CIVILIAN' }));
  assert.equal(stage().code, 'COMBAT_DEATH_CONFLICT');
  db.prepare('UPDATE local_combat_deaths SET death_json = ?').run(JSON.stringify(death));
  assert.equal(stage(event, 2).code, 'ENCOUNTER_REVISION_CONFLICT');
  const committed = stage().snapshot;
  assert.equal(committed.revision, 2);
  assert.equal(guard(committed).lifecycle, 'DEATH_PENDING');
  assert.equal(guard(committed).death_event_id, event);
  assert.equal(Object.hasOwn(guard(committed), 'loot_custody_id'), false);
  assert.deepEqual(stage().snapshot, committed);
  assert.equal(stage('33333333333333333333333333333333').code, 'DEATH_IDENTITY_CONFLICT');
  assert.equal(get(registry, 3).code, 'ENCOUNTER_REVISION_ROLLBACK');
});

test('loopback HTTP reads require owner bearer and independent matching high-water', async (t) => {
  const { registry, epoch, db } = fixture(t);
  const expected = (await init(registry)).snapshot;
  let anchor = { schema_version: 1, raid_instance_id: raid, catalog_digest: catalog,
    manifest_id: 'manifest-1', revision: 1, snapshot_digest: encounterSnapshotDigest(expected), lease_epoch: epoch };
  let lookups = 0;
  const handler = createLocalEncounterSnapshotHandler({ registry, leaseEpoch: epoch,
    highWaterSource: { getRaidHighWater: async () => { lookups++; return anchor; } } });
  let deniedStatus;
  await handler({ socket: { remoteAddress: '192.0.2.1' }, headers: { 'x-forwarded-for': '127.0.0.1' } },
    { writeHead: (status) => { deniedStatus = status; }, end: () => {} });
  assert.equal(deniedStatus, 403);
  const server = createServer(handler);
  await new Promise((resolveListen) => server.listen(0, '127.0.0.1', resolveListen));
  t.after(() => new Promise((resolveClose) => server.close(resolveClose)));
  const url = `http://127.0.0.1:${server.address().port}/v1/encounters/${raid}/snapshot`;
  const headers = { Authorization: `Bearer ${credential}` };
  assert.equal((await fetch(url)).status, 401);
  assert.equal((await fetch(url, { headers: { Authorization: `Bearer ${credential2}` } })).status, 401);
  assert.equal(lookups, 0);
  assert.equal((await fetch(`${url}?minimum_revision=0`, { headers })).status, 404);
  const response = await fetch(url, { headers });
  assert.equal(response.status, 200);
  assert.equal(response.headers.get('cache-control'), 'no-store');
  assert.deepEqual((await response.json()).snapshot, expected);
  anchor = { ...anchor, revision: 2 };
  assert.equal((await fetch(url, { headers })).status, 409);
  anchor = { ...anchor, revision: 1, catalog_digest: 'c'.repeat(64) };
  assert.equal((await fetch(url, { headers })).status, 409);
  anchor = { ...anchor, catalog_digest: catalog, snapshot_digest: 'c'.repeat(64) };
  assert.equal((await fetch(url, { headers })).status, 409);
  anchor = { ...anchor, snapshot_digest: encounterSnapshotDigest(expected), revision: 0 };
  assert.equal((await fetch(url, { headers })).status, 503);
  anchor = { ...anchor, revision: 1 };
  const targetId = guard(expected).npc_entity_id;
  db.exec(`CREATE TABLE local_combat_deaths (
    operation_id TEXT PRIMARY KEY, raid_instance_id TEXT NOT NULL, target_id TEXT NOT NULL, death_json TEXT NOT NULL
  ) STRICT`);
  db.prepare('INSERT INTO local_combat_deaths VALUES (?, ?, ?, ?)').run('operation', raid, targetId,
    JSON.stringify({ target_id: targetId, death: true, resulting_health: 0,
      death_event_id: event, effect_id: event, entity_kind: 'GUARD' }));
  const updated = registry.recordCombatDeath({ raidInstanceId: raid, targetId, deathEventId: event,
    expectedRevision: 1 }).snapshot;
  assert.equal((await fetch(url, { headers })).status, 409);
  anchor = { ...anchor, revision: updated.revision, snapshot_digest: encounterSnapshotDigest(updated) };
  assert.deepEqual((await (await fetch(url, { headers })).json()).snapshot, updated);
  anchor = null;
  assert.equal((await fetch(url, { headers })).status, 503);
});

test('HTTP rechecks lease after asynchronous high-water lookup', async (t) => {
  const { registry, epoch, filename } = fixture(t);
  const snapshot = (await init(registry)).snapshot;
  let begin;
  let release;
  const started = new Promise((resolveStarted) => { begin = resolveStarted; });
  const handler = createLocalEncounterSnapshotHandler({ registry, leaseEpoch: epoch,
    highWaterSource: { getRaidHighWater: async () => {
      begin();
      await new Promise((resolveRelease) => { release = resolveRelease; });
      return { schema_version: 1, raid_instance_id: raid, catalog_digest: catalog,
        manifest_id: 'manifest-1', revision: 1, snapshot_digest: encounterSnapshotDigest(snapshot), lease_epoch: epoch };
    } } });
  const server = createServer(handler);
  await new Promise((resolveListen) => server.listen(0, '127.0.0.1', resolveListen));
  t.after(() => new Promise((resolveClose) => server.close(resolveClose)));
  const url = `http://127.0.0.1:${server.address().port}/v1/encounters/${raid}/snapshot`;
  const pending = fetch(url, { headers: { Authorization: `Bearer ${credential}` } });
  await started;
  issueLocalSessionLease({ filename, credential: credential2 });
  release();
  assert.equal((await pending).status, 503);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createHash } from 'node:crypto';
import { createGameApiServer, createLocalBearerAuthenticator, createLocalPlayerStore, loadShipboardCatalog } from '../src/index.js';
import { issueLocalSessionLease } from '../src/local-session-issuer.js';
import { LocalCombatLedger } from '../src/local-combat-ledger.js';
import { LocalEncounterRegistry } from '../src/local-encounter-registry.js';

const HERE = dirname(fileURLToPath(import.meta.url));
const TOKEN = 'combat-ledger-server-token-000000000000000000';
const RAID = '00000000000000000000000000000001';
const OPERATION = '00000000000000000000000000000002';
const EFFECT = '00000000000000000000000000000003';
const TARGET = '00000000000000000000000000000004';
const PRINCIPAL = { kind: 'local_listen_server', accountId: 'account', characterId: 'character' };
const IDENTITY = { raidId: 'raid', raidInstanceId: RAID, participantId: 'participant', operationId: OPERATION };

function setup(t) {
  const directory = mkdtempSync(join(HERE, '.game-api-combat-'));
  const filename = join(directory, 'player.sqlite');
  createLocalPlayerStore(filename).close();
  const epoch = issueLocalSessionLease({ filename, credential: TOKEN });
  const original = loadShipboardCatalog();
  const items = new Map(original.items);
  const weapon = items.get('shipboard.weapon.pressure_rivet_carbine');
  items.set(weapon.definition_id, { ...weapon, weapon: { ...weapon.weapon, initial_ammo: 2 } });
  const catalog = { ...original, items };
  const store = createLocalPlayerStore(filename, { catalog, session: { epoch, credential: TOKEN } });
  const grant = store.ensureStarterGrant('account');
  const weaponItem = grant.items.find((item) => item.slot_id === 'weapon_primary');
  assert.equal(store.saveLoadout('account', store.getProfile('account').revision, []).ok, true);
  assert.equal(store.recordAdmission({
    raid_id: 'raid', raid_instance_id: RAID, participant_id: 'participant', idempotency_key: 'admission-key',
    account_id: 'account', character_id: 'character', admission_id: 'admission',
    map_id: 'map', map_package: '/Game/Maps/Test', catalog_id: catalog.catalogId, catalog_version: catalog.catalogVersion,
  }).ok, true);
  const db = new DatabaseSync(filename);
  db.prepare("UPDATE local_inventory SET location_kind = 'raid', custody_raid_instance_id = ? WHERE instance_id = ?")
    .run(RAID, weaponItem.instance_id);
  db.close();
  const snapshot = store.getFencedAmmoSnapshot({
    principal: PRINCIPAL, raidId: 'raid', raidInstanceId: RAID, participantId: 'participant',
  }).snapshot;
  const result = store.submitAmmoOperation({ principal: PRINCIPAL, raidId: 'raid', request: {
    schema_version: 1, operation_id: OPERATION, raid_instance_id: RAID, participant_id: 'participant',
    weapon_instance_id: weaponItem.instance_id, lease_epoch: epoch, expected_custody_revision: snapshot.custody_revision,
    expected_magazine_revision: snapshot.magazines[0].revision,
    kind: 'FIRE', rounds: 1, debits: [], effect: { effect_id: EFFECT, payload: { shot: 'test' } },
  } });
  assert.equal(result.status, 'COMMITTED');
  t.after(() => { store.close(); rmSync(directory, { recursive: true, force: true }); });
  return { filename, epoch, store, catalog };
}

function baseline({ raid_instance_id, target_id }) {
  return { schema_version: 1, raid_instance_id, target_id, entity_kind: 'GUARD', initial_health: 10,
    max_health: 10, baseline_id: 'baseline', baseline_digest: 'a'.repeat(64) };
}

test('validated miss is durable and never modifies a target', async (t) => {
  const f = setup(t);
  let calls = 0;
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => {
      calls++;
      return { schema_version: 1, binding, outcome: 'MISS', target_id: null, damage: 0,
        evidence_id: 'miss-evidence', evidence_digest: 'b'.repeat(64) };
    },
  };
  let ledger = new LocalCombatLedger(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source });
  await ledger.registerTarget({ raidInstanceId: RAID, targetId: TARGET });
  const result = await ledger.applyShot(IDENTITY);
  assert.equal(result.outcome, 'MISS');
  assert.equal(result.resulting_health, null);
  assert.equal(result.death_event_id, null);
  assert.equal(ledger.getTarget({ raidInstanceId: RAID, targetId: TARGET }).target.health, 10);
  ledger.close();
  ledger = new LocalCombatLedger(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source });
  assert.equal((await ledger.applyShot(IDENTITY)).replayed, true);
  assert.equal(calls, 1);
  assert.equal(ledger.getShot({ operationId: OPERATION }).death, null);
  ledger.close();
});

test('partial combat schema is rejected without creating missing tables', (t) => {
  const f = setup(t);
  const db = new DatabaseSync(f.filename);
  db.exec('CREATE TABLE local_combat_schema (singleton INTEGER PRIMARY KEY, version INTEGER)');
  db.close();
  const source = { resolveTargetBaseline: async (request) => baseline(request), getValidatedShot: async () => null };
  assert.throws(() => new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source,
  }), /incomplete or unsupported combat ledger schema/);
  const verify = new DatabaseSync(f.filename);
  assert.equal(verify.prepare("SELECT count(*) AS count FROM sqlite_master WHERE name = 'local_combat_effects'").get().count, 0);
  verify.close();
});

test('lease rotation during trusted hit lookup fences the old owner before health commit', async (t) => {
  const f = setup(t);
  let begin;
  let release;
  const started = new Promise((resolve) => { begin = resolve; });
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => {
      begin();
      await new Promise((resolve) => { release = resolve; });
      return { schema_version: 1, binding, outcome: 'HIT', target_id: TARGET, damage: 4,
        evidence_id: 'hit-evidence', evidence_digest: 'c'.repeat(64) };
    },
  };
  const old = new LocalCombatLedger(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source });
  await old.registerTarget({ raidInstanceId: RAID, targetId: TARGET });
  const pending = old.applyShot(IDENTITY);
  await started;
  const newToken = 'new-combat-ledger-token-000000000000000000000';
  const newEpoch = issueLocalSessionLease({ filename: f.filename, credential: newToken });
  release();
  await assert.rejects(pending, { code: 'LOCAL_LEASE_FENCED' });
  old.close();
  const current = new LocalCombatLedger(f.filename, { session: { epoch: newEpoch, credential: newToken }, evidenceSource: source });
  assert.equal(current.getTarget({ raidInstanceId: RAID, targetId: TARGET }).target.health, 10);
  assert.equal(current.getShot({ operationId: OPERATION }).code, 'SHOT_NOT_FOUND');
  current.close();
});

test('a shot already completed by another authority cannot be applied later', async (t) => {
  const f = setup(t);
  const operation = f.store.getAmmoOperations({
    principal: PRINCIPAL, raidId: 'raid', raidInstanceId: RAID, participantId: 'participant', operationId: OPERATION,
  });
  const receiver = { verifyCommittedEffect: async ({ binding }) => ({
    schema_version: 1, status: 'COMMITTED', binding, commit_id: 'other-commit', commit_digest: 'f'.repeat(64),
  }) };
  const completingStore = createLocalPlayerStore(f.filename, {
    catalog: f.catalog, session: { epoch: f.epoch, credential: TOKEN }, combatReceiver: receiver,
  });
  const completed = await completingStore.completeShotEffect({ principal: PRINCIPAL, raidId: 'raid', request: {
    schema_version: 1, operation_id: OPERATION, effect_id: EFFECT, raid_instance_id: RAID,
    participant_id: 'participant', lease_epoch: f.epoch, payload_digest: operation.receipt.payload_digest,
  } });
  assert.equal(completed.status, 'COMPLETED');
  completingStore.close();
  let called = false;
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async () => { called = true; throw new Error('must not query'); },
  };
  const ledger = new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source,
  });
  assert.equal((await ledger.applyShot(IDENTITY)).code, 'SHOT_ALREADY_COMPLETED');
  assert.equal(called, false);
  assert.equal(ledger.getShot({ operationId: OPERATION }).code, 'SHOT_NOT_FOUND');
  ledger.close();
});

test('a fabricated local projection proof cannot complete without a matching durable receipt', async (t) => {
  const f = setup(t);
  const operation = f.store.getAmmoOperations({
    principal: PRINCIPAL, raidId: 'raid', raidInstanceId: RAID, participantId: 'participant', operationId: OPERATION,
  });
  const receiver = { verifyCommittedEffect: async ({ binding }) => ({
    schema_version: 2, status: 'COMMITTED', binding, commit_id: EFFECT, commit_digest: 'f'.repeat(64),
    local_projection: { schema_version: 1, lease_epoch: f.epoch, projection_id: 'invented', recovery_digest: 'e'.repeat(64) },
  }) };
  const store = createLocalPlayerStore(f.filename, {
    catalog: f.catalog, session: { epoch: f.epoch, credential: TOKEN }, combatReceiver: receiver,
  });
  const result = await store.completeShotEffect({ principal: PRINCIPAL, raidId: 'raid', request: {
    schema_version: 1, operation_id: OPERATION, effect_id: EFFECT, raid_instance_id: RAID,
    participant_id: 'participant', lease_epoch: f.epoch, payload_digest: operation.receipt.payload_digest,
  } });
  assert.equal(result.code, 'COMBAT_RECEIPT_UNVERIFIED');
  assert.equal(store.getPendingShotEffects({ principal: PRINCIPAL }).effects.length, 1);
  store.close();
});

test('completion requires independently verified, exact durable projection and survives replay', async (t) => {
  const f = setup(t);
  let mode = 'invalid';
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => ({
      schema_version: 1, binding, outcome: 'HIT', target_id: TARGET, damage: 4,
      evidence_id: 'verified-hit', evidence_digest: 'c'.repeat(64),
    }),
  };
  const projectionSource = {
    async verifyDurableProjection({ recovery, recovery_digest, shot_digest, recovery_lease_epoch }) {
      if (mode === 'throw') throw new Error('projection owner failure');
      if (mode === 'mutate') {
        const db = new DatabaseSync(f.filename);
        db.prepare('UPDATE local_combat_targets SET health = 5 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
        db.close();
      }
      return {
        schema_version: 1, status: 'COMMITTED', operation_id: OPERATION,
        effect_id: mode === 'invalid' ? TARGET : EFFECT, raid_instance_id: RAID,
        shot_digest, recovery_digest, lease_epoch: recovery_lease_epoch,
        projection_id: 'durable-projection', projection_digest: 'f'.repeat(64), high_water_revision: 3,
      };
    },
  };
  const ledger = new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source, projectionSource,
  });
  await ledger.registerTarget({ raidInstanceId: RAID, targetId: TARGET });
  await ledger.applyShot(IDENTITY);
  const withoutProjection = new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source,
  });
  const recovery = withoutProjection.getRecoveryRecord({ operationId: OPERATION });
  assert.equal(await withoutProjection.verifyCommittedEffect({
    binding: recovery.recovery.binding, operation: recovery.recovery.operation, recovery_lease_epoch: f.epoch,
  }), null);
  withoutProjection.close();
  const receiver = {
    async verifyCommittedEffect(input) {
      const proof = await ledger.verifyCommittedEffect(input);
      if (mode === 'after-proof') {
        const db = new DatabaseSync(f.filename);
        db.prepare('UPDATE local_combat_targets SET health = 5 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
        db.close();
      }
      return proof;
    },
  };
  const store = createLocalPlayerStore(f.filename, {
    catalog: f.catalog, session: { epoch: f.epoch, credential: TOKEN }, combatReceiver: receiver,
  });
  const receipt = f.store.getAmmoOperations({
    principal: PRINCIPAL, raidId: 'raid', raidInstanceId: RAID, participantId: 'participant', operationId: OPERATION,
  }).receipt;
  const request = { schema_version: 1, operation_id: OPERATION, effect_id: EFFECT,
    raid_instance_id: RAID, participant_id: 'participant', lease_epoch: f.epoch, payload_digest: receipt.payload_digest };
  const complete = () => store.completeShotEffect({ principal: PRINCIPAL, raidId: 'raid', request });
  assert.equal((await complete()).code, 'COMBAT_RECEIPT_UNVERIFIED');
  mode = 'throw';
  await assert.rejects(complete(), /projection owner failure/);
  mode = 'mutate';
  assert.equal((await complete()).code, 'COMBAT_RECEIPT_UNVERIFIED');
  const db = new DatabaseSync(f.filename);
  assert.equal(db.prepare('SELECT count(*) AS count FROM local_combat_projection_receipts').get().count, 0);
  db.prepare('UPDATE local_combat_targets SET health = 6 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
  db.close();
  assert.equal(f.store.getPendingShotEffects({ principal: PRINCIPAL }).effects.length, 1);
  mode = 'after-proof';
  assert.equal((await complete()).code, 'COMBAT_RECEIPT_UNVERIFIED');
  const raced = new DatabaseSync(f.filename);
  assert.equal(raced.prepare('SELECT count(*) AS count FROM local_combat_projection_receipts').get().count, 1);
  raced.prepare('UPDATE local_combat_targets SET health = 6 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
  raced.close();
  assert.equal(f.store.getPendingShotEffects({ principal: PRINCIPAL }).effects.length, 1);
  mode = 'valid';
  const completed = await complete();
  assert.equal(completed.status, 'COMPLETED');
  assert.equal((await complete()).replayed, true);
  const persisted = new DatabaseSync(f.filename);
  const projection = persisted.prepare('SELECT receipt_json FROM local_combat_projection_receipts').get();
  assert.equal(JSON.parse(projection.receipt_json).projection_id, 'durable-projection');
  persisted.close();
  store.close();
  ledger.close();
  const reopened = createLocalPlayerStore(f.filename, { catalog: f.catalog, session: { epoch: f.epoch, credential: TOKEN } });
  assert.equal((await reopened.completeShotEffect({ principal: PRINCIPAL, raidId: 'raid', request })).replayed, true);
  reopened.close();
});

test('lease rotation during projection verification leaves effect pending', async (t) => {
  const f = setup(t);
  let markStarted;
  let resume;
  const started = new Promise((resolve) => { markStarted = resolve; });
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => ({
      schema_version: 1, binding, outcome: 'MISS', target_id: null, damage: 0,
      evidence_id: 'fenced-projection-shot', evidence_digest: 'c'.repeat(64),
    }),
  };
  const projectionSource = { async verifyDurableProjection({ recovery_digest, shot_digest, recovery_lease_epoch }) {
    markStarted();
    await new Promise((resolve) => { resume = resolve; });
    return {
      schema_version: 1, status: 'COMMITTED', operation_id: OPERATION, effect_id: EFFECT,
      raid_instance_id: RAID, shot_digest, recovery_digest, lease_epoch: recovery_lease_epoch,
      projection_id: 'fenced-projection', projection_digest: 'f'.repeat(64), high_water_revision: 1,
    };
  } };
  const ledger = new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source, projectionSource,
  });
  await ledger.applyShot(IDENTITY);
  const store = createLocalPlayerStore(f.filename, {
    catalog: f.catalog, session: { epoch: f.epoch, credential: TOKEN }, combatReceiver: ledger,
  });
  const receipt = f.store.getAmmoOperations({
    principal: PRINCIPAL, raidId: 'raid', raidInstanceId: RAID, participantId: 'participant', operationId: OPERATION,
  }).receipt;
  const request = { schema_version: 1, operation_id: OPERATION, effect_id: EFFECT, raid_instance_id: RAID,
    participant_id: 'participant', lease_epoch: f.epoch, payload_digest: receipt.payload_digest };
  const inflight = store.completeShotEffect({ principal: PRINCIPAL, raidId: 'raid', request });
  await started;
  const newToken = 'new-projection-owner-token-000000000000000000';
  const epoch = issueLocalSessionLease({ filename: f.filename, credential: newToken });
  resume();
  await assert.rejects(inflight, { code: 'LOCAL_LEASE_FENCED' });
  store.close();
  ledger.close();
  const recovered = createLocalPlayerStore(f.filename, { catalog: f.catalog, session: { epoch, credential: newToken } });
  assert.equal(recovered.getPendingShotEffects({ principal: PRINCIPAL }).effects[0].effect_id, EFFECT);
  const db = new DatabaseSync(f.filename);
  assert.equal(db.prepare('SELECT count(*) AS count FROM local_combat_projection_receipts').get().count, 0);
  db.close();
  recovered.close();
});

test('combat recovery HTTP requires server owner and independent exact high-water anchor', async (t) => {
  const f = setup(t);
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => ({
      schema_version: 1, binding, outcome: 'HIT', target_id: TARGET, damage: 4,
      evidence_id: 'http-hit', evidence_digest: 'c'.repeat(64),
    }),
  };
  const ledger = new LocalCombatLedger(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source });
  await ledger.registerTarget({ raidInstanceId: RAID, targetId: TARGET });
  await ledger.applyShot(IDENTITY);
  let anchorMode = 'valid';
  let markStarted;
  let resumeAnchor;
  const anchorStarted = new Promise((resolve) => { markStarted = resolve; });
  const combatRecoveryAnchor = { async verifyRecovery(binding) {
    if (anchorMode === 'throw') throw new Error('anchor lookup failed');
    if (anchorMode === 'mutate') {
      const db = new DatabaseSync(f.filename);
      db.prepare('UPDATE local_combat_targets SET health = 5 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
      db.close();
    }
    if (anchorMode === 'wait') {
      markStarted();
      await new Promise((resolve) => { resumeAnchor = resolve; });
    }
    return {
      schema_version: 1, ...binding, recovery_digest: anchorMode === 'invalid' ? '0'.repeat(64) : binding.recovery_digest,
      high_water_revision: anchorMode === 'zero' ? 0 : 7,
    };
  } };
  const playerToken = 'combat-ledger-player-token-000000000000000000';
  const authenticator = createLocalBearerAuthenticator({ playerToken, serverToken: TOKEN, accountId: 'account', characterId: 'character' });
  const logged = [];
  const unavailableServer = createGameApiServer({ mode: 'local-listen-server', store: f.store, authenticator, combatLedger: ledger });
  await new Promise((resolve) => unavailableServer.listen(0, '127.0.0.1', resolve));
  try {
    const url = `http://127.0.0.1:${unavailableServer.address().port}/v1/raids/raid/participants/participant`
      + `/ammo-operations/${OPERATION}/combat-recovery?raid_instance_id=${RAID}`;
    assert.equal((await fetch(url, { headers: { Authorization: `Bearer ${TOKEN}` } })).status, 503);
  } finally {
    await new Promise((resolve) => unavailableServer.close(resolve));
  }
  const otherToken = 'different-combat-server-token-000000000000000';
  const wrongAuthenticator = createLocalBearerAuthenticator({ playerToken, serverToken: otherToken,
    accountId: 'account', characterId: 'character' });
  const wrongServer = createGameApiServer({ mode: 'local-listen-server', store: f.store, authenticator: wrongAuthenticator,
    combatLedger: ledger, combatRecoveryAnchor });
  await new Promise((resolve) => wrongServer.listen(0, '127.0.0.1', resolve));
  try {
    const url = `http://127.0.0.1:${wrongServer.address().port}/v1/raids/raid/participants/participant`
      + `/ammo-operations/${OPERATION}/combat-recovery?raid_instance_id=${RAID}`;
    assert.equal((await fetch(url, { headers: { Authorization: `Bearer ${otherToken}` } })).status, 403);
  } finally {
    await new Promise((resolve) => wrongServer.close(resolve));
  }
  const server = createGameApiServer({ mode: 'local-listen-server', store: f.store, authenticator,
    combatLedger: ledger, combatRecoveryAnchor, reportShotCompletionError: (error) => logged.push(error) });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const base = `http://127.0.0.1:${server.address().port}/v1/raids/raid/participants/participant`
    + `/ammo-operations/${OPERATION}/combat-recovery`;
  const get = (url, token = TOKEN) => fetch(url, { headers: { Authorization: `Bearer ${token}` } });
  try {
    assert.equal((await get(`${base}?raid_instance_id=${RAID}`, playerToken)).status, 403);
    assert.equal((await get(`${base}?raid_instance_id=${RAID}&raid_instance_id=${RAID}`)).status, 400);
    assert.equal((await get(`${base.replace(OPERATION, '0'.repeat(32))}?raid_instance_id=${RAID}`)).status, 400);
    anchorMode = 'invalid';
    assert.equal((await get(`${base}?raid_instance_id=${RAID}`)).status, 503);
    anchorMode = 'zero';
    assert.equal((await get(`${base}?raid_instance_id=${RAID}`)).status, 503);
    anchorMode = 'throw';
    assert.equal((await get(`${base}?raid_instance_id=${RAID}`)).status, 503);
    assert.equal(logged[0].message, 'anchor lookup failed');
    anchorMode = 'mutate';
    assert.equal((await get(`${base}?raid_instance_id=${RAID}`)).status, 503);
    const restored = new DatabaseSync(f.filename);
    restored.prepare('UPDATE local_combat_targets SET health = 6 WHERE raid_instance_id = ? AND target_id = ?').run(RAID, TARGET);
    restored.close();
    anchorMode = 'valid';
    const response = await get(`${base}?raid_instance_id=${RAID}`);
    assert.equal(response.status, 200);
    const recovery = await response.json();
    assert.equal(recovery.recovery.binding.effect_id, EFFECT);
    assert.equal(recovery.recovery.target.health, 6);
    assert.equal(recovery.high_water_revision, 7);
    assert.deepEqual(JSON.parse(recovery.recovery_canonical), recovery.recovery);
    assert.equal(createHash('sha256').update(recovery.recovery_canonical, 'utf8').digest('hex'),
      recovery.recovery_digest);
    assert.equal((await get(`${base.replace('/participants/participant/', '/participants/other/')}?raid_instance_id=${RAID}`)).status, 404);
    anchorMode = 'wait';
    const inflight = get(`${base}?raid_instance_id=${RAID}`);
    await anchorStarted;
    issueLocalSessionLease({ filename: f.filename, credential: 'replacement-combat-owner-token-0000000000000000000' });
    resumeAnchor();
    const fenced = await inflight;
    assert.equal(fenced.status, 503);
    assert.equal((await fenced.json()).error.code, 'LOCAL_LEASE_FENCED');
  } finally {
    await new Promise((resolve) => server.close(resolve));
    ledger.close();
  }
});

test('real lethal ledger outbox stages the matching durable encounter death without completing the effect', async (t) => {
  const f = setup(t);
  const catalogDigest = 'd'.repeat(64);
  const manifestSource = {
    resolveEncounterManifest: async () => ({
      schema_version: 1, raid_instance_id: RAID, catalog_digest: catalogDigest,
      manifest_id: 'test-manifest', issuance_key: 'e'.repeat(64),
      encounters: [{ encounter_key: 'guard', role: 'GUARD',
        equipment: [{ definition_id: 'guard.weapon', quantity: 1, weapon: true }] }],
    }),
  };
  let registry = new LocalEncounterRegistry(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, manifestSource,
  });
  const issued = await registry.initialize({ raidInstanceId: RAID, catalogDigest, minimumRevision: 0 });
  const targetId = issued.snapshot.encounters[0].npc_entity_id;
  const source = {
    resolveTargetBaseline: async (request) => baseline(request),
    getValidatedShot: async ({ binding }) => ({
      schema_version: 1, binding, outcome: 'HIT', target_id: targetId, damage: 10,
      evidence_id: 'lethal-evidence', evidence_digest: 'f'.repeat(64),
    }),
  };
  let ledger = new LocalCombatLedger(f.filename, {
    session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source,
  });
  assert.equal((await ledger.registerTarget({ raidInstanceId: RAID, targetId })).ok, true);
  assert.equal((await ledger.applyShot(IDENTITY)).death_event_id, EFFECT);
  assert.equal(registry.recordCombatDeath({
    raidInstanceId: RAID, targetId, deathEventId: TARGET, expectedRevision: 1,
  }).code, 'COMBAT_DEATH_CONFLICT');
  const death = registry.recordCombatDeath({
    raidInstanceId: RAID, targetId, deathEventId: EFFECT, expectedRevision: 1,
  });
  assert.equal(death.snapshot.revision, 2);
  assert.equal(death.snapshot.encounters[0].lifecycle, 'DEATH_PENDING');
  assert.equal(death.snapshot.encounters[0].death_event_id, EFFECT);
  assert.equal(registry.recordCombatDeath({
    raidInstanceId: RAID, targetId, deathEventId: EFFECT, expectedRevision: 1,
  }).snapshot.revision, 2);
  registry.close();
  ledger.close();
  registry = new LocalEncounterRegistry(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, manifestSource });
  ledger = new LocalCombatLedger(f.filename, { session: { epoch: f.epoch, credential: TOKEN }, evidenceSource: source });
  assert.equal(registry.getSnapshot({ raidInstanceId: RAID, minimumRevision: 2 }).snapshot.encounters[0].death_event_id, EFFECT);
  assert.equal(ledger.getTarget({ raidInstanceId: RAID, targetId }).target.health, 0);
  assert.equal(f.store.getPendingShotEffects({ principal: PRINCIPAL }).effects[0].effect_id, EFFECT);
  ledger.close();
  registry.close();
});

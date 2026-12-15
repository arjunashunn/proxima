import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash, generateKeyPairSync, randomUUID, sign, verify } from 'node:crypto';
import { readFileSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createLocalSharedRaidStore, raidCoreResultDigest, raidCoreSnapshotDigest } from '../src/index.js';
import { createTransactionalMatchmaking, createHmacSigner, ManualClock, uuidIds } from '../../matchmaking/src/index.js';
import { setup, TEST_CONFIG } from '../../matchmaking/test/helpers.js';
import { buildRaidResult, createInventoryItem } from '../../../libs/raid-core/src/index.js';

function fixture(t) {
  const filename = join(fileURLToPath(new URL('..', import.meta.url)), `.server-credentials-${randomUUID()}.db`);
  const stores = [];
  t.after(() => {
    for (const store of stores.reverse()) store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const clock = new ManualClock(1000);
  const signer = createHmacSigner('test-only-signing-key');
  const identity = { validateParticipant: ({ accountId, sessionId }) => ({
    ok: sessionId === `s-${accountId}`, identityRevision: 1,
  }) };
  const serverAuth = { verify: ({ credential }) => credential === 'good-cred' };
  const matchmakingPorts = { clock, signer, identity, serverAuth, ids: uuidIds };
  let authenticate = (credential) => credential === 'test-lifecycle' ? { id: 'launcher', role: 'operator' } : null;
  let authorize = ({ principal, action }) => principal.role === 'operator'
    && ['raid.binding.create', 'raid.participant.bind', 'raid.server_credential.issue', 'raid.server_credential.revoke'].includes(action);
  const lifecycleAuthority = {
    authenticate: (credential) => authenticate(credential),
    authorize: (request) => authorize(request),
  };
  const keys = generateKeyPairSync('ed25519');
  const attest = (result, evidenceId = `ev_${raidCoreResultDigest(result)}`, overrides = {}, snapshot = coreSnapshot()) => {
    const body = JSON.stringify({ sourceId: 'test-source', evidenceId, resultDigest: raidCoreResultDigest(result),
      raidInstanceId: result.raidInstanceId, participantId: result.participantId, outcome: result.outcome,
      snapshotDigest: raidCoreSnapshotDigest(snapshot), snapshotVersion: snapshot?.snapshotVersion ?? null, ...overrides });
    return { body, signature: sign(null, Buffer.from(body), keys.privateKey).toString('base64url') };
  };
  const verifySigned = (evidence) => {
    if (!evidence || typeof evidence.body !== 'string' || typeof evidence.signature !== 'string'
      || !verify(null, Buffer.from(evidence.body), keys.publicKey, Buffer.from(evidence.signature, 'base64url'))) return null;
    return { ...JSON.parse(evidence.body), verified: true };
  };
  let verifier = verifySigned;
  const resultAttestor = { verify: (evidence) => verifier(evidence) };
  const open = ({ noAttestor = false } = {}) => {
    const store = createLocalSharedRaidStore({ filename, config: TEST_CONFIG, busyTimeoutMs: 0,
      lifecycleAuthority, matchmakingPorts, ...(noAttestor ? {} : { resultAttestor }) });
    stores.push(store);
    const mm = setup({}, matchmakingPorts, ({ events, ...ports }) => createTransactionalMatchmaking({ ...ports, store: store.matchmaking }));
    return { store, ...mm };
  };
  return { filename, clock, open, attest, verifySigned, setVerifier: (fn) => { verifier = fn; },
    setAuthenticate: (fn) => { authenticate = fn; }, setAuthorize: (fn) => { authorize = fn; } };
}

function prepared(t, party = false) {
  const f = fixture(t);
  const first = f.open();
  const server = first.readyServer('s1');
  const request = party ? first.ticketReq(1, { roster: [first.member(1), first.member(2)], partyId: 'party', partyLeaderAccountId: 'a1' }) : first.ticketReq();
  const allocation = first.alloc(first.mm.queue.createTicket(request).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  for (const accountId of party ? ['a1', 'a2'] : ['a1']) {
    const sessionId = `s-${accountId}`;
    const grant = first.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId, sessionId });
    assert.equal(server.admit({ token: grant.token, sessionId }).ok, true);
  }
  assert.equal(first.store.raidBindings.create('test-lifecycle',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).ok, true);
  return { ...f, first, server, allocation };
}

const proposal = (changes = {}) => ({
  schema_version: '1', raid_id: 'raid', raid_instance_id: 'instance', account_id: 'a1', character_id: 'c1',
  server_id: 's1', server_sequence: 1, outcome: 'EXTRACTED', idempotency_key: 'key',
  loot: [{ item_id: 'item', definition_id: 'definition', quantity: 1 }], ...changes,
});
const issue = (store, expiresAt = 1040) =>
  store.serverCredentials.issue('test-lifecycle', { raidInstanceId: 'instance', expiresAt });

test('issuance requires authenticated and authorized lifecycle approval and explicit expiry', (t) => {
  const f = prepared(t);
  const request = { raidInstanceId: 'instance', expiresAt: 1040 };
  assert.equal(f.first.store.serverCredentials.issue('wrong', request).code, 'LIFECYCLE_UNAUTHENTICATED');
  f.setAuthorize(({ action }) => action === 'raid.binding.create');
  assert.equal(issue(f.first.store).code, 'LIFECYCLE_FORBIDDEN');
  f.setAuthorize(() => Promise.reject(new Error('offline')));
  assert.equal(issue(f.first.store).code, 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE');
  f.setAuthorize(() => true);
  assert.equal(issue(f.first.store, 1000).code, 'INVALID_EXPIRY');
  assert.equal(f.first.store.serverCredentials.issue('test-lifecycle', { ...request, serverId: 's1' }).code, 'INVALID_CREDENTIAL_REQUEST');
  assert.throws(() => f.first.store.transaction(() => issue(f.first.store)), /outermost transaction/);
  const db = new DatabaseSync(f.filename);
  try { assert.equal(db.prepare('SELECT COUNT(*) AS count FROM raid_server_credentials').get().count, 0); }
  finally { db.close(); }
});

test('issued secret is hashed, scoped, survives restart and settlement replay, then rotates and revokes', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  assert.equal(issued.ok, true);
  assert.match(issued.credential, /^rsc1\.cred_[a-f0-9-]+\.[A-Za-z0-9_-]{43}$/);
  const secret = issued.credential.split('.')[2];
  const db = new DatabaseSync(f.filename);
  try {
    const row = db.prepare('SELECT * FROM raid_server_credentials').get();
    assert.equal(row.secret_hash, createHash('sha256').update(secret).digest('hex'));
    assert.equal(row.issued_by, 'launcher');
    assert.equal(row.allocation_id, f.allocation.allocationId);
    assert.equal(row.lease_version, f.server.leaseVersion);
    assert.throws(() => db.exec("UPDATE raid_server_credentials SET server_id = 's2'"), /only be revoked/);
    assert.throws(() => db.exec('DELETE FROM raid_server_credentials'), /immutable/);
  } finally { db.close(); }
  assert.equal(readFileSync(f.filename).includes(Buffer.from(secret)), false);
  assert.equal(f.first.store.settleRaidResult(issued.credential, proposal(), 'key').code, 'ATTESTATION_REQUIRED');
  assert.equal(submitCore(f, f.first.store, 'bad').code, 'UNAUTHENTICATED');
  const tampered = `${issued.credential.slice(0, -1)}${issued.credential.endsWith('A') ? 'B' : 'A'}`;
  assert.equal(submitCore(f, f.first.store, tampered).code, 'UNAUTHENTICATED');
  const receipt = submitCore(f, f.first.store, issued.credential);
  assert.equal(receipt.state, 'COMMITTED');
  assert.equal(JSON.stringify(f.first.store.settlement.read().listAudit()).includes(secret), false);
  f.first.store.close();
  const reopened = f.open();
  assert.equal(submitCore(f, reopened.store, issued.credential).settlement_id, receipt.settlement_id);
  assert.equal(submitCore(f, reopened.store, issued.credential).replayed, true);
  const rotated = issue(reopened.store);
  assert.equal(rotated.ok, true);
  assert.notEqual(rotated.credential, issued.credential);
  assert.equal(submitCore(f, reopened.store, issued.credential).code, 'UNAUTHENTICATED');
  assert.equal(submitCore(f, reopened.store, rotated.credential).replayed, true);
  assert.equal(reopened.store.serverCredentials.revoke('wrong', { credentialId: rotated.credentialId }).code, 'LIFECYCLE_UNAUTHENTICATED');
  f.setAuthorize(({ action }) => action !== 'raid.server_credential.revoke');
  assert.equal(reopened.store.serverCredentials.revoke('test-lifecycle', { credentialId: rotated.credentialId }).code, 'LIFECYCLE_FORBIDDEN');
  assert.equal(submitCore(f, reopened.store, rotated.credential).replayed, true);
  f.setAuthorize(() => true);
  assert.deepEqual(reopened.store.serverCredentials.revoke('test-lifecycle', { credentialId: rotated.credentialId }), { ok: true, replayed: false });
  assert.deepEqual(reopened.store.serverCredentials.revoke('test-lifecycle', { credentialId: rotated.credentialId }), { ok: true, replayed: true });
  assert.equal(submitCore(f, reopened.store, rotated.credential).code, 'UNAUTHENTICATED');
});

test('coordinator without a lifecycle authority never issues or accepts a credential', (t) => {
  const f = prepared(t);
  const issued = issue(f.first.store);
  const unconfigured = createLocalSharedRaidStore({ filename: f.filename, config: TEST_CONFIG, busyTimeoutMs: 0 });
  try {
    assert.equal(unconfigured.serverCredentials.issue('test-lifecycle', { raidInstanceId: 'instance', expiresAt: 1040 }).code, 'LIFECYCLE_AUTHORITY_ABSENT');
    assert.equal(unconfigured.settleRaidResult(issued.credential, proposal(), 'key').code, 'LIFECYCLE_AUTHORITY_ABSENT');
    assert.equal(unconfigured.raidParticipants.create('test-lifecycle', { raidInstanceId: 'instance', participantId: 'p1', accountId: 'a1' }).code, 'LIFECYCLE_AUTHORITY_ABSENT');
    assert.equal(unconfigured.settleRaidCoreResult(issued.credential, {}, {}).code, 'LIFECYCLE_AUTHORITY_ABSENT');
  } finally { unconfigured.close(); }
});

test('process exit and lease rotation revoke live admission and deny old credential settlement', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  assert.equal(f.first.store.serverAuthenticator.authenticate(issued.credential)?.serverLeaseVersion, 1);

  f.server.crash();
  f.clock.advance(51);
  assert.deepEqual(f.first.mm.tick().unhealthyServers, ['s1']);
  assert.equal(f.first.mm.allocations.getAllocation(f.allocation.allocationId).state, 'RELEASED');
  assert.ok(['UNAUTHENTICATED', 'BINDING_DENIED'].includes(
    submitCore(f, f.first.store, issued.credential).code));

  f.server.start();
  const afterRotation = f.first.store.serverAuthenticator.authenticate(issued.credential);
  assert.ok(afterRotation === null || afterRotation?.serverLeaseVersion === 1);
  assert.ok(['UNAUTHENTICATED', 'BINDING_DENIED'].includes(
    submitCore(f, f.first.store, issued.credential).code));
  assert.equal(issue(f.first.store).code, 'ALLOCATION_NOT_ACTIVE');

  assert.deepEqual(f.first.store.serverCredentials.revoke('test-lifecycle', { credentialId: issued.credentialId }),
    { ok: true, replayed: false });
  assert.equal(f.first.store.serverAuthenticator.authenticate(issued.credential), null);
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'UNAUTHENTICATED');
});

test('expiry and live assignment loss deny settlement and issuance', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const now = f.clock.now.bind(f.clock);
  f.clock.now = () => 999;
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'UNAUTHENTICATED');
  f.clock.now = now;
  f.clock.advance(40);
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'UNAUTHENTICATED');
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  const replacement = issue(f.first.store, 1045);
  assert.equal(replacement.ok, true);
  f.first.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' });
  assert.equal(submitCore(f, f.first.store, replacement.credential).code, 'BINDING_DENIED');
  assert.equal(issue(f.first.store, 1045).code, 'ALLOCATION_NOT_ACTIVE');
});

test('real shared transaction fences cross-connection revocation, release and lease rotation', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const second = f.open();
  const before = f.first.mm.pendingEvents();
  assert.throws(() => f.first.store.transaction(() => {
    assert.throws(() => f.first.store.settleRaidResult(issued.credential, proposal(), 'key'), /outermost transaction/);
    f.first.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' });
    throw new Error('rollback');
  }), /rollback/);
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  assert.deepEqual(f.first.mm.pendingEvents(), before);
  const now = f.clock.now.bind(f.clock);
  let calls = 0;
  f.clock.now = () => {
    if (++calls === 2) {
      assert.throws(() => second.store.serverCredentials.revoke('test-lifecycle', { credentialId: issued.credentialId }), /busy|locked/i);
      assert.throws(() => second.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' }), /busy|locked/i);
      assert.throws(() => second.server('s1').start(), /busy|locked/i);
    }
    return now();
  };
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  assert.ok(calls >= 2);
  f.clock.now = now;
  second.server('s1').start();
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'BINDING_DENIED');
  assert.equal(issue(second.store).code, 'ALLOCATION_NOT_ACTIVE');
});

test('expiry during transaction-bound revalidation rolls back settlement and inventory', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const now = f.clock.now.bind(f.clock);
  const pending = f.first.mm.pendingEvents();
  let calls = 0;
  f.clock.now = () => ++calls === 6 ? issued.expiresAt : now();
  assert.throws(() => submitCore(f, f.first.store, issued.credential), /rollback-only/);
  f.clock.now = now;
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  assert.equal(f.first.store.settlement.read().getInventory('a1').length, 0);
  assert.deepEqual(f.first.mm.pendingEvents(), pending);
});

const participantRequest = { raidInstanceId: 'instance', participantId: 'p1', accountId: 'a1' };
const coreInput = {
  raidInstanceId: 'instance', participantId: 'p1', outcome: 'Extracted',
  reason: 'complete', lootSnapshotRef: 'snapshot', finalizedSequence: 4, idempotencyKey: 'core-key',
};
const coreResult = (changes = {}) => buildRaidResult({}, { ...coreInput, ...changes }).result;
const coreSnapshot = (changes = {}) => ({
  schemaVersion: 1, snapshotVersion: 1, reference: 'snapshot', raidInstanceId: 'instance', participantId: 'p1', finalizedSequence: 4,
  items: [createInventoryItem({ instanceId: 'core-item', definitionId: 'definition', quantity: 2,
    provenance: { source: 'world', raidInstanceId: 'instance' } })], ...changes,
});
const bindParticipant = (store, changes = {}) =>
  store.raidParticipants.create('test-lifecycle', { ...participantRequest, ...changes });
const submitCore = (f, store, credential, result = coreResult(), snapshot = coreSnapshot(), attestation = f.attest(result, undefined, {}, snapshot)) =>
  store.settleRaidCoreResult(credential, result, { snapshot, attestation });

test('participant mapping requires lifecycle authority and derives an immutable admitted character', (t) => {
  const f = prepared(t);
  const registry = f.first.store.raidParticipants;
  assert.equal(registry.create('bad', participantRequest).code, 'LIFECYCLE_UNAUTHENTICATED');
  f.setAuthorize(({ phase }) => phase !== 'ASSIGNMENT');
  assert.equal(bindParticipant(f.first.store).code, 'LIFECYCLE_FORBIDDEN');
  f.setAuthorize(() => Promise.reject(new Error('offline')));
  assert.equal(bindParticipant(f.first.store).code, 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE');
  f.setAuthorize(() => true);
  assert.equal(bindParticipant(f.first.store, { characterId: 'c1' }).code, 'INVALID_PARTICIPANT_BINDING');
  assert.equal(bindParticipant(f.first.store, { accountId: 'not-admitted' }).code, 'PARTICIPANT_NOT_ADMITTED');
  const created = bindParticipant(f.first.store);
  assert.equal(created.ok, true);
  assert.equal(created.binding.characterId, 'c1');
  assert.equal(created.binding.serverId, 's1');
  assert.equal(bindParticipant(f.first.store).replayed, true);
  assert.equal(bindParticipant(f.first.store, { participantId: 'p2' }).code, 'PARTICIPANT_BINDING_CONFLICT');
  assert.deepEqual(registry.check({ raidInstanceId: 'instance', participantId: 'p1' }),
    { allowed: true, accountId: 'a1', characterId: 'c1' });
  const db = new DatabaseSync(f.filename);
  try {
    assert.equal(db.prepare('SELECT created_by FROM raid_participant_bindings').get().created_by, 'launcher');
    assert.throws(() => db.exec("UPDATE raid_participant_bindings SET character_id = 'c2'"), /immutable/);
    assert.throws(() => db.exec('DELETE FROM raid_participant_bindings'), /immutable/);
  } finally { db.close(); }
  f.first.store.close();
  const second = f.open();
  assert.equal(second.store.raidParticipants.check(participantRequest).characterId, 'c1');
  second.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' });
  assert.equal(bindParticipant(second.store).code, 'PARTICIPANT_NOT_ADMITTED');
});

test('participant mapping fences concurrent release and lease rotation', (t) => {
  const f = prepared(t);
  const second = f.open();
  let checked = false;
  f.setAuthorize(({ phase }) => {
    if (phase === 'ASSIGNMENT') {
      checked = true;
      assert.throws(() => second.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' }), /busy|locked/i);
      assert.throws(() => second.server('s1').start(), /busy|locked/i);
    }
    return true;
  });
  assert.equal(bindParticipant(f.first.store).ok, true);
  assert.equal(checked, true);
  f.setAuthorize(() => true);
  second.server('s1').start();
  assert.equal(bindParticipant(f.first.store).code, 'PARTICIPANT_NOT_ADMITTED');
});

test('raid-core settlement derives identity, checks snapshot scope, survives restart and rejects replay changes', (t) => {
  const f = prepared(t);
  assert.equal(bindParticipant(f.first.store).ok, true);
  const issued = issue(f.first.store);
  const submit = (result = coreResult(), snapshot = coreSnapshot(), credential = issued.credential) =>
    submitCore(f, f.first.store, credential, result, snapshot);
  assert.equal(submit(coreResult(), coreSnapshot(), 'bad').code, 'UNAUTHENTICATED');
  assert.equal(submitCore(f, f.first.store, issued.credential, { ...coreResult(), accountId: 'forged' }, coreSnapshot(), f.attest(coreResult())).code, 'INVALID_RESULT');
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, coreResult(), { snapshot: coreSnapshot(), characterId: 'forged', attestation: f.attest(coreResult()) }).code, 'INVALID_RESULT');
  assert.equal(submit({ ...coreResult(), participantId: 'missing' }, coreSnapshot({ participantId: 'missing' })).code, 'BINDING_DENIED');
  assert.equal(submit({ ...coreResult(), raidInstanceId: 'other' }, coreSnapshot({ raidInstanceId: 'other' })).code, 'BINDING_DENIED');
  assert.equal(submit(coreResult(), coreSnapshot({ participantId: 'other' })).code, 'INVALID_RESULT');
  assert.equal(submit(coreResult(), coreSnapshot({ finalizedSequence: 5 })).code, 'INVALID_RESULT');
  assert.equal(submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot({ accountId: 'forged' }), f.attest(coreResult())).code, 'INVALID_RESULT');
  const receipt = submit();
  assert.equal(receipt.state, 'COMMITTED');
  const stored = f.first.store.settlement.read().getSettlement(receipt.settlement_id);
  assert.equal(stored.account_id, 'a1');
  assert.equal(stored.character_id, 'c1');
  assert.equal(stored.raid_core.participant_id, 'p1');
  assert.equal(f.first.store.settlement.read().getInventory('a1')[0].quantity, 2);
  assert.equal(submit({ ...coreResult(), reason: 'changed' }).code, 'CONFLICTING_RESULT');
  f.first.store.close();
  const reopened = f.open();
  const retry = submitCore(f, reopened.store, issued.credential);
  assert.equal(retry.replayed, true);
  assert.equal(retry.settlement_id, receipt.settlement_id);
  const rotated = issue(reopened.store);
  assert.equal(submitCore(f, reopened.store, issued.credential).code, 'UNAUTHENTICATED');
  assert.equal(submitCore(f, reopened.store, rotated.credential).replayed, true);
  assert.equal(reopened.store.serverCredentials.revoke('test-lifecycle', { credentialId: rotated.credentialId }).ok, true);
  assert.equal(submitCore(f, reopened.store, rotated.credential).code, 'UNAUTHENTICATED');
});

test('raid-core settlement fences release and lease rotation on a second SQLite connection', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const second = f.open();
  const now = f.clock.now.bind(f.clock);
  let calls = 0;
  f.clock.now = () => {
    if (++calls === 2) {
      assert.throws(() => second.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' }), /busy|locked/i);
      assert.throws(() => second.server('s1').start(), /busy|locked/i);
      assert.throws(() => second.store.serverCredentials.revoke('test-lifecycle', { credentialId: issued.credentialId }), /busy|locked/i);
    }
    return now();
  };
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  assert.ok(calls >= 2);
  f.clock.now = now;
  second.server('s1').start();
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'BINDING_DENIED');
});

test('attestation rejects a valid-participant substitution, altered result and reused evidence', (t) => {
  const f = prepared(t, true);
  assert.equal(bindParticipant(f.first.store).ok, true);
  assert.equal(bindParticipant(f.first.store, { participantId: 'p2', accountId: 'a2' }).ok, true);
  assert.equal(bindParticipant(f.first.store, { participantId: 'p1', accountId: 'a2' }).code, 'PARTICIPANT_BINDING_CONFLICT');
  const issued = issue(f.first.store);
  const p1Evidence = f.attest(coreResult(), 'fixed-evidence');
  assert.equal(submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot(), p1Evidence).state, 'COMMITTED');
  const p2 = coreResult({ participantId: 'p2' });
  assert.equal(submitCore(f, f.first.store, issued.credential, p2, coreSnapshot()).code, 'INVALID_RESULT');
  const p2Snapshot = coreSnapshot({ participantId: 'p2', items: [] });
  const newKey = coreResult({ participantId: 'p2', idempotencyKey: 'p2-key' });
  assert.equal(submitCore(f, f.first.store, issued.credential, newKey, p2Snapshot, p1Evidence).code, 'ATTESTATION_DENIED');
  assert.equal(submitCore(f, f.first.store, issued.credential, { ...coreResult(), reason: 'altered' }, coreSnapshot(), p1Evidence).code, 'ATTESTATION_DENIED');
  assert.equal(submitCore(f, f.first.store, issued.credential, newKey, p2Snapshot, f.attest(newKey, 'fixed-evidence', {}, p2Snapshot)).code, 'ATTESTATION_REPLAYED');
  assert.equal(submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot(), p1Evidence).replayed, true);
  assert.equal(submitCore(f, f.first.store, issued.credential, newKey, p2Snapshot).state, 'COMMITTED');
});

test('snapshot proof binds every item and provenance field, including changes under the same reference', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const source = coreResult();
  const snapshot = coreSnapshot();
  const evidence = f.attest(source, 'snapshot-evidence', {}, snapshot);
  const variants = [
    (s) => { s.items[0].instanceId = 'different'; },
    (s) => { s.items[0].definitionId = 'different'; },
    (s) => { s.items[0].quantity = 9; },
    (s) => { s.items[0].provenance.source = 'different'; },
    (s) => { s.items[0].provenance.history.push({ action: 'different' }); },
    (s) => { s.items[0].provenance.raidInstanceId = 'other'; },
    (s) => { s.items.push({ ...s.items[0], instanceId: 'extra' }); },
  ];
  for (const change of variants) {
    const changed = structuredClone(snapshot);
    change(changed);
    assert.equal(submitCore(f, f.first.store, issued.credential, source, changed, evidence).code, 'ATTESTATION_DENIED');
  }
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  const receipt = submitCore(f, f.first.store, issued.credential, source, snapshot, evidence);
  assert.equal(receipt.state, 'COMMITTED');
  const changed = structuredClone(snapshot);
  changed.items[0].provenance.source = 'different';
  assert.equal(submitCore(f, f.first.store, issued.credential, source, changed, evidence).code, 'ATTESTATION_DENIED');
  const conflicting = f.attest(source, 'snapshot-evidence', {}, changed);
  assert.equal(submitCore(f, f.first.store, issued.credential, source, changed, conflicting).code, 'ATTESTATION_REPLAYED');
  const newEvidence = f.attest(source, 'other-evidence', {}, changed);
  assert.equal(submitCore(f, f.first.store, issued.credential, source, changed, newEvidence).code, 'ATTESTATION_UNBOUND_REPLAY');
  f.first.store.close();
  const reopened = f.open();
  assert.equal(submitCore(f, reopened.store, issued.credential, source, snapshot, evidence).settlement_id, receipt.settlement_id);
  assert.equal(submitCore(f, reopened.store, issued.credential, source, changed, evidence).code, 'ATTESTATION_DENIED');
});

test('missing, duplicate, extra and noncanonical snapshot evidence is rejected', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const source = coreResult();
  const snapshot = coreSnapshot();
  const evidence = f.attest(source, undefined, {}, snapshot);
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, source, { attestation: evidence }).code, 'INVALID_RESULT');
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, source, { snapshot, attestation: [evidence, evidence] }).code, 'INVALID_RESULT');
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, source, { snapshot, attestation: evidence, extraEvidence: evidence }).code, 'INVALID_RESULT');
  for (const overrides of [{ snapshotDigest: undefined }, { snapshotDigest: 'a'.repeat(64) }, { snapshotVersion: null },
    { snapshotVersion: 2 }, { extraEvidence: 'unexpected' }]) {
    assert.equal(submitCore(f, f.first.store, issued.credential, source, snapshot, f.attest(source, 'bad-claim', overrides, snapshot)).code, 'ATTESTATION_DENIED');
  }
  const invalid = [
    { ...snapshot, snapshotVersion: 2 },
    { ...snapshot, schemaVersion: 2 },
    { ...snapshot, extra: true },
    { ...snapshot, items: [{ ...snapshot.items[0], quantity: NaN }] },
    { ...snapshot, items: [{ ...snapshot.items[0], provenance: new Map() }] },
    { ...snapshot, items: [{ ...snapshot.items[0], provenance: { ...snapshot.items[0].provenance, invalid: undefined } }] },
    { ...snapshot, items: Array(1) },
  ];
  for (const bad of invalid) {
    assert.throws(() => raidCoreSnapshotDigest(bad));
    assert.equal(submitCore(f, f.first.store, issued.credential, source, bad, evidence).code, 'INVALID_RESULT');
  }
  const getterSnapshot = structuredClone(snapshot);
  let getterCalled = false;
  Object.defineProperty(getterSnapshot.items[0].provenance, 'untrusted', { enumerable: true, get() { getterCalled = true; return 'x'; } });
  assert.equal(submitCore(f, f.first.store, issued.credential, source, getterSnapshot, evidence).code, 'INVALID_RESULT');
  assert.equal(getterCalled, false);
  const duplicates = coreSnapshot({ items: [snapshot.items[0], snapshot.items[0]] });
  assert.equal(submitCore(f, f.first.store, issued.credential, source, duplicates).code, 'INVALID_RESULT');
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
});

test('snapshot digest uses exact recursive canonical JSON and an explicit null marker', () => {
  const snapshot = { schemaVersion: 1, snapshotVersion: 1, reference: 'r', raidInstanceId: 'i',
    participantId: 'p', finalizedSequence: 0, items: [{ z: 2, a: ['x', { y: true, b: null }] }] };
  const canonical = '{"finalizedSequence":0,"items":[{"a":["x",{"b":null,"y":true}],"z":2}],"participantId":"p","raidInstanceId":"i","reference":"r","schemaVersion":1,"snapshotVersion":1}';
  assert.equal(raidCoreSnapshotDigest(snapshot), createHash('sha256').update(canonical, 'utf8').digest('hex'));
  assert.equal(raidCoreSnapshotDigest(null), createHash('sha256').update('null', 'utf8').digest('hex'));
  assert.throws(() => raidCoreSnapshotDigest(undefined));
});

test('killed results require an independently attested explicit absence of snapshot', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const result = coreResult({ outcome: 'Killed', lootSnapshotRef: null });
  const evidence = f.attest(result, 'killed', {}, null);
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, result, { attestation: evidence }).code, 'INVALID_RESULT');
  assert.equal(submitCore(f, f.first.store, issued.credential, result, coreSnapshot(), evidence).code, 'INVALID_RESULT');
  assert.equal(submitCore(f, f.first.store, issued.credential, result, null,
    f.attest(result, 'killed', { snapshotVersion: 1 }, null)).code, 'ATTESTATION_DENIED');
  assert.equal(submitCore(f, f.first.store, issued.credential, result, null,
    f.attest(result, 'killed', { snapshotDigest: undefined }, null)).code, 'ATTESTATION_DENIED');
  const receipt = submitCore(f, f.first.store, issued.credential, result, null, evidence);
  assert.equal(receipt.state, 'COMMITTED');
  assert.equal(f.first.store.settlement.read().getInventory('a1').length, 0);
  const db = new DatabaseSync(f.filename);
  try {
    const row = db.prepare('SELECT snapshot_digest, snapshot_version FROM raid_snapshot_attestations').get();
    assert.equal(row.snapshot_digest, raidCoreSnapshotDigest(null));
    assert.equal(row.snapshot_version, null);
  } finally { db.close(); }
  f.first.store.close();
  assert.equal(submitCore(f, f.open().store, issued.credential, result, null, evidence).replayed, true);
});

test('missing, forged, asynchronous and unavailable attestors fail closed, including on replay', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const missing = f.open({ noAttestor: true });
  assert.equal(submitCore(f, missing.store, issued.credential).code, 'ATTESTOR_ABSENT');
  assert.equal(f.first.store.settleRaidCoreResult(issued.credential, coreResult(), { snapshot: coreSnapshot() }).code, 'ATTESTATION_REQUIRED');
  const evidence = f.attest(coreResult());
  assert.equal(submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot(), { ...evidence, body: `${evidence.body} ` }).code, 'ATTESTATION_DENIED');
  for (const claims of [{ raidInstanceId: 'other' }, { participantId: 'other' }, { outcome: 'Killed' },
    { resultDigest: 'a'.repeat(64) }, { sourceId: '' }, { evidenceId: '' }]) {
    assert.equal(submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot(), f.attest(coreResult(), 'claim-test', claims)).code, 'ATTESTATION_DENIED');
  }
  f.setVerifier(() => ({ verified: true }));
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'ATTESTATION_DENIED');
  f.setVerifier(() => Promise.reject(new Error('offline')));
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'ATTESTATION_DENIED');
  f.setVerifier(() => { throw new Error('offline'); });
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'ATTESTATION_DENIED');
  f.setVerifier(f.verifySigned);
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  assert.equal(JSON.stringify(f.first.store.settlement.read().listAudit()).includes(evidence.signature), false);
  f.setVerifier(() => null);
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'ATTESTATION_DENIED');
  f.setVerifier(f.verifySigned);
  assert.equal(submitCore(f, f.first.store, issued.credential).replayed, true);
});

test('failed post-write attestation verification rolls back evidence, settlement, inventory and outbox', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const before = f.first.mm.pendingEvents();
  let calls = 0;
  f.setVerifier((evidence) => {
    const claims = f.verifySigned(evidence);
    return ++calls === 3 ? { ...claims, snapshotDigest: 'a'.repeat(64) } : claims;
  });
  assert.throws(() => submitCore(f, f.first.store, issued.credential), /rollback-only/);
  assert.equal(calls, 3);
  f.setVerifier(f.verifySigned);
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  assert.equal(f.first.store.settlement.read().getInventory('a1').length, 0);
  assert.deepEqual(f.first.mm.pendingEvents(), before);
  const db = new DatabaseSync(f.filename);
  try {
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM raid_result_attestations').get().n, 0);
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM raid_snapshot_attestations').get().n, 0);
  }
  finally { db.close(); }
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
});

test('evidence consumption is serialized across connections and persists after restart', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const second = f.open();
  const evidence = f.attest(coreResult(), 'single-use');
  let calls = 0;
  let concurrentError;
  f.setVerifier((candidate) => {
    if (++calls === 2) {
      try { submitCore(f, second.store, issued.credential, coreResult(), coreSnapshot(), evidence); }
      catch (error) { concurrentError = error; }
    }
    return f.verifySigned(candidate);
  });
  const receipt = submitCore(f, f.first.store, issued.credential, coreResult(), coreSnapshot(), evidence);
  assert.equal(receipt.state, 'COMMITTED');
  assert.match(concurrentError?.message ?? '', /busy|locked/i);
  f.setVerifier(f.verifySigned);
  assert.equal(submitCore(f, second.store, issued.credential, coreResult(), coreSnapshot(), evidence).replayed, true);
  f.first.store.close();
  second.store.close();
  const reopened = f.open();
  const retry = submitCore(f, reopened.store, issued.credential, coreResult(), coreSnapshot(), evidence);
  assert.equal(retry.settlement_id, receipt.settlement_id);
  assert.equal(retry.replayed, true);
  const replayAudits = reopened.store.settlement.read().listAudit().filter((entry) => entry.event === 'SETTLEMENT_REPLAYED').length;
  assert.equal(submitCore(f, reopened.store, issued.credential, coreResult(), coreSnapshot(), f.attest(coreResult(), 'different')).code, 'ATTESTATION_UNBOUND_REPLAY');
  assert.equal(reopened.store.settlement.read().listAudit().filter((entry) => entry.event === 'SETTLEMENT_REPLAYED').length, replayAudits);
  const db = new DatabaseSync(f.filename);
  try {
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM raid_result_attestations').get().n, 1);
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM raid_snapshot_attestations').get().n, 1);
    assert.throws(() => db.exec("UPDATE raid_result_attestations SET evidence_id = 'other'"), /immutable/);
    assert.throws(() => db.exec('DELETE FROM raid_result_attestations'), /immutable/);
    assert.throws(() => db.exec("UPDATE raid_snapshot_attestations SET snapshot_digest = 'bad'"), /immutable/);
    assert.throws(() => db.exec('DELETE FROM raid_snapshot_attestations'), /immutable/);
  } finally { db.close(); }
});

test('release on a second connection fences subsequent raid-core submissions and retries', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const second = f.open();
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  second.mm.allocations.releaseAllocation({ allocationId: f.allocation.allocationId, idempotencyKey: 'release' });
  assert.equal(submitCore(f, f.first.store, issued.credential).code, 'BINDING_DENIED');
  assert.equal(f.first.store.settlement.read().listSettlements().length, 1);
});

test('raid-core revalidation failure rolls back settlement, inventory and outbox', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const before = f.first.mm.pendingEvents();
  const now = f.clock.now.bind(f.clock);
  let calls = 0;
  f.clock.now = () => ++calls === 6 ? issued.expiresAt : now();
  assert.throws(() => submitCore(f, f.first.store, issued.credential), /rollback-only/);
  f.clock.now = now;
  assert.equal(f.first.store.settlement.read().listSettlements().length, 0);
  assert.equal(f.first.store.settlement.read().getInventory('a1').length, 0);
  assert.deepEqual(f.first.mm.pendingEvents(), before);
});

function downgradeToV3(filename) {
  const db = new DatabaseSync(filename);
  try {
    db.exec(`DROP TRIGGER raid_snapshot_attestation_no_update; DROP TRIGGER raid_snapshot_attestation_no_delete;
      DROP TABLE raid_snapshot_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_snapshot_attestation';
      DROP TRIGGER raid_attestation_no_update; DROP TRIGGER raid_attestation_no_delete;
      DROP TABLE raid_result_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_attestation';
      DROP TRIGGER raid_participant_no_update; DROP TRIGGER raid_participant_no_delete;
      DROP TABLE raid_participant_bindings; DELETE FROM shared_raid_versions WHERE service = 'raid_participant';
      PRAGMA user_version = 3`);
  } finally { db.close(); }
}

test('v3 migration preserves credentials, mappings, settlement, inventory and outbox across reopen', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const receipt = submitCore(f, f.first.store, issued.credential);
  const pending = f.first.mm.pendingEvents();
  f.first.store.close();
  downgradeToV3(f.filename);
  const reopened = f.open();
  assert.equal(reopened.store.settlement.read().getSettlement(receipt.settlement_id).state, 'COMMITTED');
  assert.equal(reopened.store.settlement.read().getInventory('a1').length, 1);
  assert.deepEqual(reopened.mm.pendingEvents(), pending);
  assert.equal(bindParticipant(reopened.store).binding.characterId, 'c1');
  assert.equal(submitCore(f, reopened.store, issued.credential).code, 'ATTESTATION_UNBOUND_REPLAY');
  reopened.store.close();
  const again = f.open();
  assert.equal(again.store.raidParticipants.check(participantRequest).characterId, 'c1');
  const db = new DatabaseSync(f.filename);
  try { assert.equal(db.prepare('PRAGMA user_version').get().user_version, 6); }
  finally { db.close(); }
});

test('v3 migration rejects corrupt state and lock contention without changing schema or version', (t) => {
  const f = prepared(t);
  issue(f.first.store);
  f.first.store.close();
  downgradeToV3(f.filename);
  const db = new DatabaseSync(f.filename);
  try {
    db.exec('BEGIN IMMEDIATE');
    assert.throws(() => f.open(), /busy|locked/i);
    assert.equal(db.prepare('PRAGMA user_version').get().user_version, 3);
    db.exec('ROLLBACK');
    const trigger = db.prepare("SELECT sql FROM sqlite_schema WHERE name = 'raid_credential_revoke_only'").get().sql;
    db.exec("DROP TRIGGER raid_credential_revoke_only; UPDATE raid_server_credentials SET secret_hash = 'invalid'");
    db.exec(trigger);
    assert.throws(() => f.open(), /invalid shared raid credential/);
    assert.equal(db.prepare('PRAGMA user_version').get().user_version, 3);
    assert.equal(db.prepare("SELECT COUNT(*) AS n FROM sqlite_schema WHERE name = 'raid_participant_bindings'").get().n, 0);
    assert.equal(db.prepare('SELECT secret_hash FROM raid_server_credentials').get().secret_hash, 'invalid');
  } finally { db.close(); }
});

test('v4 migration preserves state but cannot retroactively attest old settlements', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const receipt = submitCore(f, f.first.store, issued.credential);
  f.first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    db.exec(`DROP TRIGGER raid_snapshot_attestation_no_update; DROP TRIGGER raid_snapshot_attestation_no_delete;
      DROP TABLE raid_snapshot_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_snapshot_attestation';
      DROP TRIGGER raid_attestation_no_update; DROP TRIGGER raid_attestation_no_delete;
      DROP TABLE raid_result_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_attestation';
      PRAGMA user_version = 4`);
  } finally { db.close(); }
  const reopened = f.open();
  assert.equal(reopened.store.raidParticipants.check(participantRequest).characterId, 'c1');
  assert.equal(reopened.store.settlement.read().getSettlement(receipt.settlement_id).state, 'COMMITTED');
  assert.equal(submitCore(f, reopened.store, issued.credential).code, 'ATTESTATION_UNBOUND_REPLAY');
});

test('v5 migration preserves old evidence but refuses replay without a snapshot binding', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  const receipt = submitCore(f, f.first.store, issued.credential);
  f.first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    db.exec(`DROP TRIGGER raid_snapshot_attestation_no_update; DROP TRIGGER raid_snapshot_attestation_no_delete;
      DROP TABLE raid_snapshot_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_snapshot_attestation';
      PRAGMA user_version = 5`);
  } finally { db.close(); }
  const reopened = f.open();
  assert.equal(reopened.store.settlement.read().getSettlement(receipt.settlement_id).state, 'COMMITTED');
  assert.equal(reopened.store.settlement.read().getInventory('a1')[0].quantity, 2);
  assert.equal(submitCore(f, reopened.store, issued.credential).code, 'ATTESTATION_UNBOUND_REPLAY');
  const check = new DatabaseSync(f.filename);
  try {
    assert.equal(check.prepare('PRAGMA user_version').get().user_version, 6);
    assert.equal(check.prepare('SELECT COUNT(*) AS n FROM raid_result_attestations').get().n, 1);
    assert.equal(check.prepare('SELECT COUNT(*) AS n FROM raid_snapshot_attestations').get().n, 0);
  } finally { check.close(); }
});

test('v5 migration rolls back on corrupt schema without altering evidence', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  f.first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    db.exec(`DROP TRIGGER raid_snapshot_attestation_no_update; DROP TRIGGER raid_snapshot_attestation_no_delete;
      DROP TABLE raid_snapshot_attestations; DELETE FROM shared_raid_versions WHERE service = 'raid_snapshot_attestation';
      PRAGMA user_version = 5; CREATE TABLE unexpected (id INTEGER)`);
    assert.throws(() => f.open(), /invalid shared raid schema/);
    assert.equal(db.prepare('PRAGMA user_version').get().user_version, 5);
    assert.equal(db.prepare('SELECT COUNT(*) AS n FROM raid_result_attestations').get().n, 1);
    assert.equal(db.prepare("SELECT COUNT(*) AS n FROM sqlite_schema WHERE name = 'raid_snapshot_attestations'").get().n, 0);
  } finally { db.close(); }
});

test('corrupt persisted snapshot digest is rejected on reopen', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  f.first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    const trigger = db.prepare("SELECT sql FROM sqlite_schema WHERE name = 'raid_snapshot_attestation_no_update'").get().sql;
    db.exec("DROP TRIGGER raid_snapshot_attestation_no_update; UPDATE raid_snapshot_attestations SET snapshot_digest = 'bad'");
    db.exec(trigger);
    assert.throws(() => f.open(), /invalid shared raid snapshot attestation/);
  } finally { db.close(); }
});

test('corrupt persisted evidence is rejected on reopen', (t) => {
  const f = prepared(t);
  bindParticipant(f.first.store);
  const issued = issue(f.first.store);
  assert.equal(submitCore(f, f.first.store, issued.credential).state, 'COMMITTED');
  f.first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    const trigger = db.prepare("SELECT sql FROM sqlite_schema WHERE name = 'raid_attestation_no_update'").get().sql;
    db.exec("DROP TRIGGER raid_attestation_no_update; UPDATE raid_result_attestations SET result_digest = 'bad'");
    db.exec(trigger);
    assert.throws(() => f.open(), /invalid shared raid attestation/);
  } finally { db.close(); }
});

test('v3 migration rejects an unexpected schema without modifying it', (t) => {
  const f = prepared(t);
  f.first.store.close();
  downgradeToV3(f.filename);
  const db = new DatabaseSync(f.filename);
  try {
    db.exec('CREATE TABLE unexpected (id INTEGER)');
    assert.throws(() => f.open(), /invalid shared raid schema/);
    assert.equal(db.prepare('PRAGMA user_version').get().user_version, 3);
    assert.equal(db.prepare("SELECT COUNT(*) AS n FROM sqlite_schema WHERE name = 'raid_participant_bindings'").get().n, 0);
    assert.equal(db.prepare("SELECT COUNT(*) AS n FROM sqlite_schema WHERE name = 'unexpected'").get().n, 1);
  } finally { db.close(); }
});

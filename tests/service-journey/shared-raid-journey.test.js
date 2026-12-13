import test from 'node:test';
import assert from 'node:assert/strict';
import { generateKeyPairSync, randomUUID, sign, verify } from 'node:crypto';
import { rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { createSessionIdentity } from '../../services/identity/src/index.js';
import { InMemoryTestSessions } from '../../services/identity/src/testing/inMemorySessions.js';
import {
  createHmacSigner, createTransactionalMatchmaking, ManualClock, MockGameServer, SCHEMA_VERSION, uuidIds,
} from '../../services/matchmaking/src/index.js';
import {
  createLocalSharedRaidStore, raidCoreResultDigest, raidCoreSnapshotDigest,
} from '../../services/settlement/src/index.js';
import { buildRaidResult, createInventoryItem } from '../../libs/raid-core/src/index.js';

const config = {
  supportedSchemaVersions: [1], supportedRaidConfigVersions: ['rc1'], supportedPolicyVersions: ['p1'],
  minPartySize: 1, maxPartySize: 2, queueTicketTtlMs: 10000, reservationTtlMs: 5000,
  admissionTtlMs: 5000, activeLeaseTtlMs: null, grantTtlMs: 4000,
  heartbeatTimeoutMs: 10000, drainDeadlineMs: 10000,
};
const lifecycleCredential = 'journey-test-lifecycle';
const raidInstanceId = 'raid-instance-1';
const participant = (n) => ({
  accountId: `account_${n}`, characterId: `character_${n}`, sessionId: `session_${n}`, readiness: 'READY',
});

function fixture(t) {
  const filename = join(dirname(fileURLToPath(import.meta.url)), `.shared-journey-${randomUUID()}.sqlite`);
  const opened = [];
  t.after(() => {
    for (const store of opened) store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const clock = new ManualClock(1000);
  const sessions = new InMemoryTestSessions();
  for (const n of [1, 2]) {
    const { accountId, characterId, sessionId } = participant(n);
    sessions.setSession({ schemaVersion: 1, sessionId, accountId, characterId, partyId: 'party_1',
      sessionState: 'ACTIVE', accountState: 'ACTIVE', expiresAt: 20000, identityRevision: 7,
      permissions: ['raid:admit'], roles: [] });
  }
  const identity = createSessionIdentity({
    provider: { verify: () => ({ ok: false }) }, sessions, clock,
    ids: { validate: (kind, value) => typeof value === 'string' && value.startsWith(`${kind}_`) },
  });
  const ports = {
    clock, identity, ids: uuidIds, signer: createHmacSigner('journey-test-signing-key-only'),
    serverAuth: { verify: ({ serverId, credential }) => serverId === 'server-1' && credential === 'test-server-auth' },
  };
  const lifecycleAuthority = {
    authenticate: (credential) => credential === lifecycleCredential ? { id: 'test-launcher' } : null,
    authorize: ({ principal, action }) => principal.id === 'test-launcher' && [
      'raid.binding.create', 'raid.participant.bind', 'raid.server_credential.issue', 'raid.server_credential.revoke',
    ].includes(action),
  };
  const keys = generateKeyPairSync('ed25519');
  const resultAttestor = {
    verify(evidence) {
      if (!evidence || typeof evidence.body !== 'string' || typeof evidence.signature !== 'string'
        || !verify(null, Buffer.from(evidence.body), keys.publicKey, Buffer.from(evidence.signature, 'base64url'))) return null;
      return { ...JSON.parse(evidence.body), verified: true };
    },
  };
  const attest = (result, snapshot, evidenceId = 'journey-evidence-1') => {
    const body = JSON.stringify({ sourceId: 'journey-test-attestor', evidenceId,
      resultDigest: raidCoreResultDigest(result), raidInstanceId: result.raidInstanceId,
      participantId: result.participantId, outcome: result.outcome,
      snapshotDigest: raidCoreSnapshotDigest(snapshot), snapshotVersion: snapshot?.snapshotVersion ?? null });
    return { body, signature: sign(null, Buffer.from(body), keys.privateKey).toString('base64url') };
  };
  function open({ withAttestor = true } = {}) {
    const store = createLocalSharedRaidStore({ filename, config, lifecycleAuthority, matchmakingPorts: ports,
      ...(withAttestor ? { resultAttestor } : {}) });
    opened.push(store);
    const mm = createTransactionalMatchmaking({ ...ports, config, store: store.matchmaking });
    const server = () => new MockGameServer({ matchmaking: mm, serverId: 'server-1', credential: 'test-server-auth',
      raidConfigVersions: ['rc1'], policyVersions: ['p1'] });
    return { store, mm, server };
  }
  return { open, attest, sessions, identity, clock };
}

function admitAndBind(f) {
  const current = f.open();
  const { mm, store } = current;
  const server = current.server();
  server.start();
  server.reportReady();
  const request = { schemaVersion: SCHEMA_VERSION, requesterAccountId: 'account_1',
    requesterCharacterId: 'character_1', partyId: 'party_1', partyLeaderAccountId: 'account_1',
    roster: [participant(1), participant(2)], raidConfigVersion: 'rc1', idempotencyKey: 'queue-1' };
  const ticket = mm.queue.createTicket(request);
  const allocation = mm.allocations.allocate({ schemaVersion: SCHEMA_VERSION, queueTicketId: ticket.queueTicketId,
    matchmakingPolicyVersion: 'p1', idempotencyKey: 'allocate-1' });
  server.acceptAllocation(allocation.allocationId);
  for (const n of [1, 2]) {
    const { accountId, sessionId } = participant(n);
    const grant = mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId, sessionId });
    assert.equal(server.admit({ token: grant.token, sessionId }).ok, true);
  }
  const mapped = store.raidBindings.create(lifecycleCredential,
    { raidId: 'raid-1', raidInstanceId, allocationId: allocation.allocationId });
  assert.equal(mapped.ok, true);
  assert.equal(mapped.binding.leaseVersion, server.leaseVersion);
  for (const n of [1, 2]) {
    const bound = store.raidParticipants.create(lifecycleCredential,
      { raidInstanceId, participantId: `participant-${n}`, accountId: `account_${n}` });
    assert.equal(bound.ok, true);
    assert.equal(bound.binding.characterId, `character_${n}`);
  }
  const issue = () => store.serverCredentials.issue(lifecycleCredential, { raidInstanceId, expiresAt: 9000 });
  const credential = issue();
  assert.equal(credential.ok, true);
  return { ...current, server, allocation, credential, issue };
}

function extraction() {
  const result = buildRaidResult({}, { raidInstanceId, participantId: 'participant-1', outcome: 'Extracted',
    reason: 'complete', lootSnapshotRef: 'snapshot-1', finalizedSequence: 4, idempotencyKey: 'result-1' }).result;
  const snapshot = { schemaVersion: 1, snapshotVersion: 1, reference: 'snapshot-1', raidInstanceId,
    participantId: result.participantId, finalizedSequence: result.finalizedSequence,
    items: [createInventoryItem({ instanceId: 'item-1', definitionId: 'definition-1', quantity: 2,
      provenance: { source: 'world', raidInstanceId } })] };
  return { result, snapshot };
}

test('real identity admission and attested shared SQLite settlement survive reopen', (t) => {
  const f = fixture(t);
  const { store, credential } = admitAndBind(f);
  const { result, snapshot } = extraction();
  const attestation = f.attest(result, snapshot);
  const submit = (target, source = result, loot = snapshot, proof = attestation, token = credential.credential) =>
    target.settleRaidCoreResult(token, source, { snapshot: loot, attestation: proof });

  assert.equal(store.settleRaidCoreResult(credential.credential, result, { snapshot }).code, 'ATTESTATION_REQUIRED');
  const unavailable = f.open({ withAttestor: false });
  assert.equal(submit(unavailable.store).code, 'ATTESTOR_ABSENT');
  assert.equal(store.settleRaidResult(credential.credential, {}, 'result-1').code, 'ATTESTATION_REQUIRED');
  const changedSnapshot = structuredClone(snapshot);
  changedSnapshot.items[0].quantity = 9;
  assert.equal(submit(store, result, changedSnapshot).code, 'ATTESTATION_DENIED');
  const changedResult = { ...result, reason: 'altered' };
  assert.equal(submit(store, changedResult).code, 'ATTESTATION_DENIED');
  const otherResult = { ...result, participantId: 'participant-2', idempotencyKey: 'result-2' };
  const otherSnapshot = { ...snapshot, participantId: 'participant-2', items: [] };
  assert.equal(submit(store, otherResult, otherSnapshot).code, 'ATTESTATION_DENIED');
  const unknownResult = { ...result, participantId: 'participant-unknown' };
  const unknownSnapshot = { ...snapshot, participantId: 'participant-unknown', items: [] };
  assert.equal(submit(store, unknownResult, unknownSnapshot, f.attest(unknownResult, unknownSnapshot)).code, 'BINDING_DENIED');
  assert.equal(store.settlement.read().listSettlements().length, 0);
  assert.deepEqual(store.settlement.read().getInventory('account_1'), []);
  assert.deepEqual(store.settlement.read().getInventory('account_2'), []);

  const receipt = submit(store);
  assert.equal(receipt.state, 'COMMITTED');
  const stored = store.settlement.read().getSettlement(receipt.settlement_id);
  assert.equal(stored.account_id, 'account_1');
  assert.equal(stored.character_id, 'character_1');
  assert.equal(stored.raid_core.participant_id, 'participant-1');
  assert.equal(store.settlement.read().getInventory('account_1')[0].quantity, 2);
  assert.equal(submit(store).replayed, true);
  unavailable.store.close();
  store.close();
  const reopened = f.open();
  const retry = submit(reopened.store);
  assert.equal(retry.replayed, true);
  assert.equal(retry.settlement_id, receipt.settlement_id);
  assert.equal(reopened.store.settlement.read().getInventory('account_1').length, 1);
  assert.equal(submit(reopened.store, result, changedSnapshot).code, 'ATTESTATION_DENIED');
  assert.equal(submit(reopened.store, result, snapshot, f.attest(result, snapshot, 'different-evidence')).code,
    'ATTESTATION_UNBOUND_REPLAY');
});

test('credential rotation and revocation fence settlement retries', (t) => {
  const f = fixture(t);
  const { store, credential, issue } = admitAndBind(f);
  const { result, snapshot } = extraction();
  const attestation = f.attest(result, snapshot);
  const submit = (token) => store.settleRaidCoreResult(token, result, { snapshot, attestation });
  const rotated = issue();
  assert.equal(rotated.ok, true);
  assert.equal(submit(credential.credential).code, 'UNAUTHENTICATED');
  assert.equal(submit(rotated.credential).state, 'COMMITTED');
  assert.equal(store.serverCredentials.revoke(lifecycleCredential, { credentialId: rotated.credentialId }).ok, true);
  assert.equal(submit(rotated.credential).code, 'UNAUTHENTICATED');
  assert.equal(store.settlement.read().getInventory('account_1').length, 1);
  store.close();
  const reopened = f.open();
  assert.equal(reopened.store.settleRaidCoreResult(rotated.credential, result, { snapshot, attestation }).code, 'UNAUTHENTICATED');
  assert.equal(reopened.store.settlement.read().getInventory('account_1').length, 1);
});

for (const fence of ['release', 'lease rotation']) {
  test(`${fence} fences the mapped raid and its server credential`, (t) => {
    const f = fixture(t);
    const { store, mm, server, allocation, credential } = admitAndBind(f);
    const { result, snapshot } = extraction();
    const attestation = f.attest(result, snapshot);
    if (fence === 'release') mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release-1' });
    else assert.equal(f.open().server().start().leaseVersion, server.leaseVersion + 1);
    assert.equal(store.settleRaidCoreResult(credential.credential, result, { snapshot, attestation }).code, 'BINDING_DENIED');
    assert.equal(store.settlement.read().listSettlements().length, 0);
    assert.deepEqual(store.settlement.read().getInventory('account_1'), []);
  });
}

test('revoked Identity session cannot enter a matchmaking allocation', (t) => {
  const f = fixture(t);
  const { mm, server } = f.open();
  const gameServer = server();
  gameServer.start();
  gameServer.reportReady();
  f.sessions.revokeSession('session_1');
  assert.equal(f.identity.validateParticipant({ ...participant(1), partyId: 'party_1' }).reason, 'SESSION_REVOKED');
  assert.throws(() => mm.queue.createTicket({ schemaVersion: SCHEMA_VERSION, requesterAccountId: 'account_1',
    requesterCharacterId: 'character_1', partyId: 'party_1', partyLeaderAccountId: 'account_1',
    roster: [participant(1)], raidConfigVersion: 'rc1', idempotencyKey: 'revoked-queue' }),
  (error) => error.code === 'IDENTITY_INVALID');
});

test('revocation after grant issuance blocks actual admission', (t) => {
  const f = fixture(t);
  const { mm, server } = f.open();
  const gameServer = server();
  gameServer.start();
  gameServer.reportReady();
  const ticket = mm.queue.createTicket({ schemaVersion: SCHEMA_VERSION, requesterAccountId: 'account_1',
    requesterCharacterId: 'character_1', partyId: 'party_1', partyLeaderAccountId: 'account_1',
    roster: [participant(1)], raidConfigVersion: 'rc1', idempotencyKey: 'queue-revoke-after-grant' });
  const allocation = mm.allocations.allocate({ schemaVersion: SCHEMA_VERSION, queueTicketId: ticket.queueTicketId,
    matchmakingPolicyVersion: 'p1', idempotencyKey: 'allocate-revoke-after-grant' });
  gameServer.acceptAllocation(allocation.allocationId);
  const grant = mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId,
    accountId: 'account_1', sessionId: 'session_1' });
  f.sessions.revokeSession('session_1');
  const decision = gameServer.admit({ token: grant.token, sessionId: 'session_1' });
  assert.equal(decision.ok, false);
  assert.equal(decision.reason, 'IDENTITY_INVALID');
  assert.equal(gameServer.admitted.size, 0);
});

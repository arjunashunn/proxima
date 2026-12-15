import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createMissionRuntimeGate } from '../src/mission-runtime-gate.js';
import { createLocalMissionProvider, loadShipboardMissionCatalog } from '../src/local-missions.js';
import { createQuestCatalog } from '../../../libs/quest-progression/src/index.js';

const HERE = dirname(fileURLToPath(import.meta.url));
const PLAYER = 'player-token-that-is-random-and-long-enough-001';
const SERVER = 'server-token-that-is-random-and-long-enough-002';
const principal = { id: 'account', trusted: true, kind: 'local_player', accountId: 'account', characterId: 'character' };
const serverPrincipal = { id: 'server', trusted: true, kind: 'local_listen_server', accountId: 'account', characterId: 'character' };

function authorities() {
  const state = { ready: false, trusted: true, evidence: true, alter: (value) => value };
  const readinessAuthority = {
    withReadiness(binding, action) {
      if (!state.ready) return null;
      const time = Date.now();
      return action(state.alter({
        schema_version: 1, binding, issued_at_ms: time, expires_at_ms: time + 1000,
        lease_id: 'runtime-lease', proof: 'trusted-proof',
      }));
    },
    verifyReadiness: () => state.trusted,
  };
  const missionEvidenceAuthority = { verifyEvidence: () => state.evidence };
  return { state, readinessAuthority, missionEvidenceAuthority };
}

test('runtime gate rejects missing authorities, stale or mismatched assertions and bad proof', () => {
  assert.throws(() => createMissionRuntimeGate(), /authorities/);
  const ports = authorities();
  const gate = createMissionRuntimeGate({
    readinessAuthority: ports.readinessAuthority, evidenceAuthority: ports.missionEvidenceAuthority,
  });
  const binding = { mission_id: 'mission', catalog_version: '1.0.0' };
  let calls = 0;
  const action = () => { calls++; return 'ready'; };
  assert.equal(gate.withReady(binding, action), null);
  ports.state.ready = true;
  assert.equal(gate.withReady(binding, action), 'ready');
  for (const alter of [
    (a) => ({ ...a, expires_at_ms: Date.now() - 1 }),
    (a) => ({ ...a, issued_at_ms: Date.now() + 10000 }),
    (a) => ({ ...a, binding: { ...a.binding, catalog_version: '2.0.0' } }),
    (a) => ({ ...a, expires_at_ms: a.issued_at_ms + 30001 }),
    (a) => ({ ...a, extra: true }),
  ]) {
    ports.state.alter = alter;
    assert.equal(gate.withReady(binding, action), null);
  }
  ports.state.alter = (a) => a;
  ports.state.trusted = false;
  assert.equal(gate.withReady(binding, action), null);
  let delayed;
  const asyncGate = createMissionRuntimeGate({
    readinessAuthority: {
      withReadiness(_binding, callback) { delayed = callback; return Promise.resolve(null); },
      verifyReadiness: () => true,
    },
    evidenceAuthority: ports.missionEvidenceAuthority,
  });
  assert.equal(asyncGate.withReady(binding, action), null);
  const time = Date.now();
  assert.equal(delayed({
    schema_version: 1, binding, issued_at_ms: time, expires_at_ms: time + 1000,
    lease_id: 'runtime-lease', proof: 'trusted-proof',
  }), null);
  let clock = 100;
  const expiringGate = createMissionRuntimeGate({
    readinessAuthority: {
      withReadiness(value, callback) {
        return callback({
          schema_version: 1, binding: value, issued_at_ms: 100, expires_at_ms: 200,
          lease_id: 'runtime-lease', proof: 'trusted-proof',
        });
      },
      verifyReadiness: () => true,
    },
    evidenceAuthority: ports.missionEvidenceAuthority,
    now: () => clock,
  });
  assert.equal(expiringGate.withReady(binding, (leaseIsCurrent) => {
    assert.equal(leaseIsCurrent(), true);
    clock = 200;
    return leaseIsCurrent();
  }), false);
  assert.equal(calls, 1);
});

test('mission readiness and independently verified evidence control acceptance and progress', async (t) => {
  const directory = mkdtempSync(join(HERE, '.mission-runtime-'));
  const sourceCatalog = loadShipboardMissionCatalog();
  const catalog = {
    ...sourceCatalog,
    questCatalog: createQuestCatalog({
      schemaVersion: 1,
      projects: Object.values(sourceCatalog.questCatalog.projects),
      goals: Object.values(sourceCatalog.questCatalog.goals).map((goal) =>
        goal.goalId === 'mission-maintenance-bay-return'
          ? { ...goal, entitlementRefs: ['test-approved-reward'] } : goal),
    }),
  };
  const mission = catalog.missions.get('shipboard-maintenance-bay-return');
  const ports = authorities();
  const ledger = new Map();
  let verifyReceipt = true;
  const rewardReceiptAuthority = {
    getReceipt: (ref) => ledger.get(ref) ?? null,
    verifyReceipt: (receipt) => verifyReceipt && ledger.has(receipt.receiptRef),
  };
  let locked = false;
  let resolver;
  const pending = [];
  const store = {
    getPendingMissionEvents: () => pending,
    acknowledgeMissionEvent(eventId) {
      const index = pending.findIndex((event) => event.event_id === eventId);
      if (index < 0) return false;
      pending.splice(index, 1);
      return true;
    },
    bindMissionEligibilityResolver(value) { resolver = value; return () => { resolver = null; }; },
    withMissionProgressLock(action) {
      assert.equal(locked, false);
      locked = true;
      try { return action(); } finally { locked = false; }
    },
    isMissionProgressLocked: () => locked,
  };
  const authenticator = {
    authenticate: (credential) => credential === PLAYER ? principal : credential === SERVER ? serverPrincipal : null,
  };
  const forcedCatalog = {
    ...catalog,
    missions: new Map([...catalog.missions].map(([id, entry]) => [id, { ...entry, available: true }])),
  };
  const withoutRuntime = createLocalMissionProvider({
    playerStore: store, progressionDatabasePath: join(directory, 'progress.sqlite'),
    localAuthenticator: authenticator, playerToken: PLAYER, serverToken: SERVER, catalog: forcedCatalog,
  });
  assert.equal((await withoutRuntime.getProviderViews({ accountId: 'account', principal }))
    .missions.find((entry) => entry.mission_id === mission.mission_id).available, false);
  assert.equal(store.withMissionProgressLock(() => withoutRuntime.acceptMission({
    missionId: mission.mission_id, idempotencyKey: 'not-authorized', principal,
  })).code, 'MISSION_NOT_AVAILABLE');
  withoutRuntime.close();
  const withoutRewardAuthority = createLocalMissionProvider({
    playerStore: store, progressionDatabasePath: join(directory, 'progress.sqlite'),
    localAuthenticator: authenticator, playerToken: PLAYER, serverToken: SERVER, catalog,
    readinessAuthority: ports.readinessAuthority, missionEvidenceAuthority: ports.missionEvidenceAuthority,
  });
  assert.equal(withoutRewardAuthority.rewardProgression.getPendingEntitlementIntents(SERVER).code, 'FORBIDDEN');
  withoutRewardAuthority.close();
  const provider = createLocalMissionProvider({
    playerStore: store, progressionDatabasePath: join(directory, 'progress.sqlite'),
    localAuthenticator: authenticator, playerToken: PLAYER, serverToken: SERVER, catalog,
    readinessAuthority: ports.readinessAuthority, missionEvidenceAuthority: ports.missionEvidenceAuthority,
    rewardReceiptAuthority,
  });
  t.after(() => { provider.close(); rmSync(directory, { recursive: true, force: true }); });
  const view = async () => (await provider.getProviderViews({ accountId: 'account', principal }))
    .missions.find((entry) => entry.mission_id === mission.mission_id);
  const accept = () => store.withMissionProgressLock(() => provider.acceptMission({
    missionId: mission.mission_id, idempotencyKey: 'accept-mission', principal,
  }));
  assert.equal((await view()).available, false);
  assert.equal(accept().code, 'MISSION_NOT_AVAILABLE');
  ports.state.ready = true;
  assert.equal((await view()).available, true);
  assert.equal(accept().receipt.accepted, true);
  const eligibility = resolver({ account_id: 'account', character_id: 'character', map_id: mission.map_id });
  pending.push({
    event_id: 'event-1', account_id: 'account', character_id: 'character',
    raid_id: 'raid-1', raid_instance_id: '00000000000000000000000000000001',
    participant_id: 'participant-1', admission_id: 'admission-1', map_id: mission.map_id,
    event_type: 'shipboard.raid.extracted', server_sequence: 1,
    eligibility_state: eligibility.state, goal_id: eligibility.goal_id,
    goal_version: eligibility.goal_version, acceptance_id: eligibility.acceptance_id,
    objective_id: eligibility.objective_id, eligibility_event_type: eligibility.event_type,
  });
  ports.state.evidence = false;
  assert.equal((await view()).status, 'Active');
  assert.equal(pending.length, 1);
  ports.state.evidence = true;
  pending[0].goal_version++;
  assert.equal((await view()).status, 'Active');
  assert.equal(pending.length, 1);
  pending[0].goal_version--;
  pending[0].event_type = 'client.claimed';
  assert.equal((await view()).status, 'Active');
  assert.equal(pending.length, 1);
  pending[0].event_type = 'shipboard.raid.extracted';
  ports.state.alter = (a) => ({ ...a, expires_at_ms: Date.now() - 1 });
  assert.equal((await view()).available, false);
  assert.equal(pending.length, 1);
  ports.state.alter = (a) => a;
  assert.equal((await view()).status, 'Completed');
  assert.equal(pending.length, 0);
  ports.state.ready = false;
  const unavailable = await view();
  assert.equal(unavailable.available, false);
  assert.equal(unavailable.status, 'Completed');
  assert.equal(unavailable.objectives[0].committed_count, 1);
  const rewardPort = provider.rewardProgression;
  assert.equal(rewardPort.getPendingEntitlementIntents(PLAYER).code, 'FORBIDDEN');
  const pendingRewards = rewardPort.getPendingEntitlementIntents(SERVER);
  assert.equal(pendingRewards.ok, true);
  assert.equal(pendingRewards.intents.length, 1);
  const intent = pendingRewards.intents[0];
  const receipt = {
    accepted: true,
    entitlementId: intent.entitlementId,
    receiptRef: 'owner-receipt',
    subjectId: intent.subjectId,
    scopeId: intent.scopeId,
    goalId: intent.goalId,
    completionId: intent.completionId,
    reference: intent.reference,
    idempotencyKey: intent.idempotencyKey,
    rewardCatalogId: 'test-catalog',
  };
  const apply = (value, key, credential = SERVER) => rewardPort.applyEntitlementReceipt(credential, {
    goalId: intent.goalId, entitlementReceipt: value, idempotencyKey: key,
  });
  assert.equal(apply(receipt, 'missing-owner-receipt').receipt.accepted, false);
  ledger.set(receipt.receiptRef, structuredClone(receipt));
  verifyReceipt = false;
  assert.equal(apply(receipt, 'unverified-owner-receipt').receipt.accepted, false);
  verifyReceipt = true;
  assert.equal(apply({ ...receipt, reference: 'different-reward' }, 'forged-receipt').receipt.accepted, false);
  assert.equal(apply(receipt, 'player-receipt', PLAYER).code, 'FORBIDDEN');
  const wrongGoal = { ...receipt, goalId: 'different-goal' };
  assert.equal(apply(wrongGoal, 'wrong-goal').code, 'INVALID_REQUEST');
  const wrongSubject = { ...receipt, subjectId: 'different-account' };
  ledger.set(receipt.receiptRef, structuredClone(wrongSubject));
  assert.equal(apply(wrongSubject, 'wrong-subject').receipt.accepted, false);
  assert.equal(rewardPort.getPendingEntitlementIntents(SERVER).intents.length, 1);
  ledger.set(receipt.receiptRef, structuredClone(receipt));
  assert.equal(apply(receipt, 'verified-receipt').receipt.accepted, true);
  assert.equal(rewardPort.getPendingEntitlementIntents(SERVER).intents.length, 0);
  assert.equal(apply(receipt, 'verified-receipt').replayed, true);
});

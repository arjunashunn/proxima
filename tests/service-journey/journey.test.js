import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import {
  ManualClock,
  MockGameServer,
  RecordingEvents,
  SCHEMA_VERSION,
  SequentialIds,
  createHmacSigner,
  createMatchmaking,
  createSqliteMatchmakingStore,
  createTransactionalMatchmaking
} from '../../services/matchmaking/src/index.js';
import { createSessionIdentity } from '../../services/identity/src/index.js';
import { LocalDevelopmentSqliteSessions } from '../../services/identity/src/local-development/sqliteSessions.js';
import { InMemoryTestSessions } from '../../services/identity/src/testing/inMemorySessions.js';
import {
  createLocalSqliteStore,
  createInMemoryStore,
  createSettlementService,
  fixedClock,
  raidCoreResultToSettlement,
  sequentialIds,
  staticAuthenticator,
  SUBMIT_PERMISSION
} from '../../services/settlement/src/index.js';
import { createInMemoryTelemetryIngest } from '../../services/telemetry/src/index.js';
import { buildRaidResult, createInventoryItem } from '../../libs/raid-core/src/index.js';

const config = {
  supportedSchemaVersions: [1],
  supportedRaidConfigVersions: ['raid-config-v1'],
  supportedPolicyVersions: ['policy-v1'],
  minPartySize: 1,
  maxPartySize: 2,
  queueTicketTtlMs: 10_000,
  reservationTtlMs: 5_000,
  admissionTtlMs: 5_000,
  activeLeaseTtlMs: null,
  grantTtlMs: 4_000,
  heartbeatTimeoutMs: 10_000,
  drainDeadlineMs: 10_000
};

function createIdentityParticipantPort(sessions, clock) {
  return createSessionIdentity({
    provider: { verify: () => ({ ok: false }) },
    sessions,
    clock,
    ids: {
      validate: (kind, value) => typeof value === 'string' && value.startsWith(`${kind}_`)
    }
  });
}

function createJourneySettlementService(store) {
  return createSettlementService({
    store,
    clock: fixedClock(),
    ids: sequentialIds(),
    allowUnboundLocalPrototype: true,
    authenticator: staticAuthenticator({
      'test-server-submitter': {
        id: 'server-1',
        kind: 'dedicated_server',
        trusted: true,
        permissions: [SUBMIT_PERMISSION]
      },
      'client-submitter': {
        id: 'client-1',
        kind: 'game_client',
        trusted: true,
        permissions: [SUBMIT_PERMISSION]
      },
      'untrusted-server-submitter': {
        id: 'server-1',
        kind: 'dedicated_server',
        trusted: false,
        permissions: [SUBMIT_PERMISSION]
      }
    })
  });
}

function createJourney({
  sessionTtlMs = 5_000,
  config: configOverrides = {},
  clock: providedClock,
  sessions: providedSessions,
  settlementStore: providedSettlementStore,
  matchmakingStore: providedMatchmakingStore
} = {}) {
  const matchmakingEvents = new RecordingEvents();
  const clock = providedClock ?? new ManualClock(Date.UTC(2026, 11, 10));
  const sessions = providedSessions ?? new InMemoryTestSessions();
  const sessionExpiresAt = clock.now() + sessionTtlMs;
  for (const [n, accountId, characterId, sessionId] of [
    [1, 'account_1', 'character_1', 'session_1'],
    [2, 'account_2', 'character_2', 'session_2']
  ]) {
    if (!sessions.resolve(sessionId)) sessions.setSession({
      schemaVersion: 1,
      sessionId,
      accountId,
      characterId,
      partyId: 'party_1',
      sessionState: 'ACTIVE',
      accountState: 'ACTIVE',
      expiresAt: sessionExpiresAt,
      identityRevision: 7,
      permissions: ['raid:admit'],
      roles: [`member_${n}`]
    });
  }
  const identityService = createIdentityParticipantPort(sessions, clock);
  const identity = { validateParticipant: identityService.validateParticipant };
  const serverAuth = { verify: ({ serverId, credential }) => serverId === 'server-1' && credential === 'test-server-credential' };
  const matchmakingConfig = { ...config, ...configOverrides };
  const matchmakingOptions = {
    config: matchmakingConfig,
    clock,
    ids: new SequentialIds(),
    signer: createHmacSigner('local-test-signing-key-only'),
    identity,
    serverAuth
  };
  const matchmaking = providedMatchmakingStore
    ? createTransactionalMatchmaking({ ...matchmakingOptions, store: providedMatchmakingStore })
    : createMatchmaking({ ...matchmakingOptions, events: matchmakingEvents });
  const gameServer = new MockGameServer({
    matchmaking,
    serverId: 'server-1',
    credential: 'test-server-credential',
    raidConfigVersions: ['raid-config-v1'],
    policyVersions: ['policy-v1']
  });
  const ticketRequest = {
    schemaVersion: SCHEMA_VERSION,
    requesterAccountId: 'account_1',
    requesterCharacterId: 'character_1',
    partyId: 'party_1',
    partyLeaderAccountId: 'account_1',
    roster: [
      { accountId: 'account_1', characterId: 'character_1', sessionId: 'session_1', readiness: 'READY' },
      { accountId: 'account_2', characterId: 'character_2', sessionId: 'session_2', readiness: 'READY' }
    ],
    raidConfigVersion: 'raid-config-v1',
    idempotencyKey: 'queue-request-1'
  };
  const settlementStore = providedSettlementStore ?? createInMemoryStore();
  const settlementService = createJourneySettlementService(settlementStore);
  return {
    matchmaking, matchmakingEvents, clock, gameServer, ticketRequest, settlementService,
    identityService, sessions, settlementStore, matchmakingStore: providedMatchmakingStore, sessionExpiresAt
  };
}

function createLocalSqliteFiles(t, clock, matchmakingConfig) {
  const directory = join(dirname(fileURLToPath(import.meta.url)), `.sqlite-restart-${randomUUID()}`);
  mkdirSync(directory);
  const opened = [];
  const closed = new WeakSet();
  const close = (store) => {
    if (closed.has(store)) return;
    store.close();
    closed.add(store);
  };
  t.after(() => {
    try {
      for (const store of opened) close(store);
    } finally {
      rmSync(directory, { recursive: true, force: true });
    }
  });
  return {
    close,
    openIdentity() {
      const store = new LocalDevelopmentSqliteSessions({
        filename: join(directory, 'identity.sqlite'),
        clock
      });
      opened.push(store);
      return store;
    },
    openSettlement() {
      const store = createLocalSqliteStore(join(directory, 'settlement.sqlite'));
      opened.push(store);
      return store;
    },
    openMatchmaking() {
      const store = createSqliteMatchmakingStore({
        filename: join(directory, 'matchmaking.sqlite'),
        config: matchmakingConfig
      });
      opened.push(store);
      return store;
    }
  };
}

function makeRaidProposal() {
  const resultInput = {
    raidInstanceId: 'raid-instance-1',
    participantId: 'raid-participant-1',
    outcome: 'Extracted',
    reason: 'extracted',
    lootSnapshotRef: 'snapshot-1',
    finalizedSequence: 11,
    idempotencyKey: 'raid-result-1'
  };
  const { result } = buildRaidResult({}, resultInput);
  const item = createInventoryItem({
    instanceId: 'loot-item-1',
    definitionId: 'item-definition-1',
    quantity: 2,
    provenance: { source: 'raid', raidInstanceId: resultInput.raidInstanceId }
  });
  const context = {
    raidId: 'raid-1',
    participantId: resultInput.participantId,
    accountId: 'account_1',
    characterId: 'character_1',
    serverId: 'server-1',
    snapshot: {
      reference: resultInput.lootSnapshotRef,
      raidInstanceId: resultInput.raidInstanceId,
      participantId: resultInput.participantId,
      finalizedSequence: resultInput.finalizedSequence,
      items: [item]
    }
  };
  return { result, context, proposal: raidCoreResultToSettlement(result, context) };
}

function telemetryEvent(eventId, eventName, ids, payload) {
  return {
    event_id: eventId,
    event_name: eventName,
    envelope_version: 1,
    event_version: 1,
    event_time: '2026-12-10T00:00:00.000Z',
    emitted_by: 'service-journey-test',
    correlation_ids: ids,
    ...(ids.find((id) => id.startsWith('raid-instance-')) ? { raid_instance_id: ids.find((id) => id.startsWith('raid-instance-')) } : {}),
    ...(ids.find((id) => id.startsWith('al_')) ? { allocation_id: ids.find((id) => id.startsWith('al_')) } : {}),
    ...(ids.find((id) => id.startsWith('stl_')) ? { settlement_id: ids.find((id) => id.startsWith('stl_')) } : {}),
    server_id: 'server-1',
    privacy_class: 'operational',
    payload
  };
}

const telemetryLimits = {
  maxEventBytes: 4096,
  maxPayloadBytes: 1024,
  maxStringLength: 256,
  maxDepth: 6,
  maxProperties: 32,
  maxArrayLength: 8,
  maxBatchEvents: 10,
  maxBatchBytes: 8192,
  maxDedupeEntries: 100
};

test('in-memory journey: queue, server admission, raid result, settlement and telemetry', () => {
  const f = createJourney();
  assert.deepEqual(f.identityService.validateParticipant({
    accountId: 'account_1', characterId: 'character_1', sessionId: 'session_1'
  }), { ok: true, identityRevision: 7 });
  assert.deepEqual(f.identityService.validateParticipant({
    accountId: 'account_2', characterId: 'character_2', sessionId: 'session_2'
  }), { ok: true, identityRevision: 7 });
  assert.throws(() => f.matchmaking.servers.register({
    schemaVersion: SCHEMA_VERSION,
    serverId: 'server-1',
    credential: 'wrong-credential',
    buildId: 'test-build',
    endpoint: 'mock://server-1',
    capabilities: { raidConfigVersions: ['raid-config-v1'], policyVersions: ['policy-v1'] }
  }), (error) => error.code === 'UNAUTHORIZED');

  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  const queueRetry = f.matchmaking.queue.createTicket(f.ticketRequest);
  assert.equal(queueRetry.queueTicketId, ticket.queueTicketId);
  assert.throws(() => f.matchmaking.queue.createTicket({
    ...f.ticketRequest,
    raidConfigVersion: 'raid-config-v1',
    roster: [{ ...f.ticketRequest.roster[0], readiness: 'NOT_READY' }]
  }), (error) => error.code === 'IDEMPOTENCY_CONFLICT');

  const allocation = f.matchmaking.matchNext({ schemaVersion: SCHEMA_VERSION, matchmakingPolicyVersion: 'policy-v1' });
  assert.equal(allocation.state, 'RESERVED');
  assert.equal(f.matchmaking.allocations.allocate({
    schemaVersion: SCHEMA_VERSION,
    queueTicketId: ticket.queueTicketId,
    matchmakingPolicyVersion: 'policy-v1',
    idempotencyKey: `auto:${ticket.queueTicketId}`
  }).allocationId, allocation.allocationId);
  assert.equal(f.gameServer.acceptAllocation(allocation.allocationId).state, 'ADMISSION_PENDING');

  const grant = f.matchmaking.allocations.issueAdmissionGrant({
    allocationId: allocation.allocationId,
    accountId: 'account_1',
    sessionId: 'session_1'
  });
  assert.equal(f.matchmaking.allocations.validateAdmission({
    token: grant.token,
    serverId: 'server-1',
    credential: 'wrong-credential',
    leaseVersion: f.gameServer.leaseVersion,
    allocationId: allocation.allocationId,
    sessionId: 'session_1'
  }).reason, 'UNAUTHORIZED');
  assert.equal(f.gameServer.admit({ token: grant.token, sessionId: 'wrong-session' }).reason, 'SESSION_MISMATCH');
  assert.equal(f.gameServer.admit({ token: grant.token, sessionId: 'session_1' }).allocationState, 'ADMISSION_PENDING');
  assert.equal(f.gameServer.admit({ token: grant.token, sessionId: 'session_1' }).reason, 'GRANT_REPLAYED');
  const secondGrant = f.matchmaking.allocations.issueAdmissionGrant({
    allocationId: allocation.allocationId,
    accountId: 'account_2',
    sessionId: 'session_2'
  });
  assert.equal(f.gameServer.admit({ token: secondGrant.token, sessionId: 'session_2' }).allocationState, 'ACTIVE');

  const { result, context, proposal } = makeRaidProposal();
  assert.equal(result.outcome, 'Extracted');
  assert.equal(f.settlementService.settleRaidResult('client-submitter', proposal, proposal.idempotency_key).code, 'FORBIDDEN');
  assert.equal(f.settlementService.settleRaidResult('untrusted-server-submitter', proposal, proposal.idempotency_key).code, 'FORBIDDEN');

  const receipt = f.settlementService.settleRaidResult('test-server-submitter', proposal, proposal.idempotency_key);
  assert.equal(receipt.state, 'COMMITTED');
  assert.equal(receipt.replayed, false);
  assert.equal(f.settlementService.getInventory('account_1').length, 1);
  const retry = f.settlementService.settleRaidResult('test-server-submitter', proposal, proposal.idempotency_key);
  assert.equal(retry.replayed, true);
  assert.equal(retry.settlement_id, receipt.settlement_id);

  const conflictingResult = buildRaidResult({}, { ...result, reason: 'different-reason' }).result;
  const conflictingProposal = raidCoreResultToSettlement(conflictingResult, context);
  assert.equal(f.settlementService.settleRaidResult('test-server-submitter', conflictingProposal, proposal.idempotency_key).code, 'CONFLICTING_RESULT');
  const duplicateParticipantProposal = raidCoreResultToSettlement(
    buildRaidResult({}, { ...result, idempotencyKey: 'raid-result-2' }).result,
    context
  );
  assert.equal(f.settlementService.settleRaidResult('test-server-submitter', duplicateParticipantProposal, 'raid-result-2').code, 'DUPLICATE_RESULT');
  assert.equal(f.settlementService.getInventory('account_1').length, 1);
  assert.equal(f.settlementService.verifyAuditChain(), true);
  assert.equal(f.settlementService.reconcile().consistent, true);

  const ingest = createInMemoryTelemetryIngest({ limits: telemetryLimits });
  const events = [
    telemetryEvent('event-queue-1', 'queue.ticket_created', [ticket.queueTicketId], { state: 'queued' }),
    telemetryEvent('event-allocation-1', 'matchmaking.allocation_created', [ticket.queueTicketId, allocation.allocationId], { state: 'reserved' }),
    telemetryEvent('event-raid-result-1', 'raid.terminal_result_created', ['raid-instance-1', allocation.allocationId], { state: 'complete', result_class: 'extracted' }),
    telemetryEvent('event-settlement-1', 'settlement.committed', ['raid-instance-1', allocation.allocationId, receipt.settlement_id], { state: 'committed', result_class: 'success' })
  ];
  assert.deepEqual(ingest.ingestBatch(events), { accepted: 4, duplicates: 0, totalStored: 4 });
  assert.deepEqual(ingest.ingestBatch(events), { accepted: 0, duplicates: 4, totalStored: 4 });
  assert.throws(() => ingest.ingestBatch([
    telemetryEvent('event-queue-1', 'queue.ticket_created', [ticket.queueTicketId], { state: 'changed' })
  ]), (error) => error.code === 'event_id_conflict');
  assert.equal(ingest.readEvents().length, 4);
});

test('settlement rejects a result attributed to another server, then recovers on the admitted server', () => {
  const f = createJourney();
  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  const allocation = f.matchmaking.matchNext({ schemaVersion: SCHEMA_VERSION, matchmakingPolicyVersion: 'policy-v1' });
  f.gameServer.acceptAllocation(allocation.allocationId);
  for (const [accountId, sessionId] of [['account_1', 'session_1'], ['account_2', 'session_2']]) {
    const grant = f.matchmaking.allocations.issueAdmissionGrant({
      allocationId: allocation.allocationId,
      accountId,
      sessionId
    });
    assert.equal(f.gameServer.admit({ token: grant.token, sessionId }).ok, true);
  }
  assert.equal(f.matchmaking.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.equal(f.matchmaking.servers.getServer('server-1').allocationId, allocation.allocationId);

  const { proposal } = makeRaidProposal();
  const mismatchedServerResult = { ...proposal, server_id: 'server-2' };
  assert.deepEqual(
    f.settlementService.settleRaidResult('test-server-submitter', mismatchedServerResult, proposal.idempotency_key),
    { ok: false, code: 'IDENTITY_MISMATCH', detail: 'result server_id differs from authenticated submitter' }
  );
  assert.deepEqual(f.settlementService.getInventory('account_1'), []);
  assert.equal(f.settlementService.reconcile().totals.settlements, 0);

  const receipt = f.settlementService.settleRaidResult(
    'test-server-submitter', proposal, proposal.idempotency_key
  );
  assert.equal(receipt.state, 'COMMITTED');
  const retry = f.settlementService.settleRaidResult(
    'test-server-submitter', proposal, proposal.idempotency_key
  );
  assert.equal(retry.replayed, true);
  assert.equal(retry.settlement_id, receipt.settlement_id);
  assert.equal(f.settlementService.getInventory('account_1').length, 1);
  assert.equal(f.matchmaking.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.equal(f.matchmaking.queue.getTicket(ticket.queueTicketId).state, 'MATCHED');
});

test('Identity, Matchmaking and Settlement SQLite state survives local service reopen', (t) => {
  const clock = new ManualClock(Date.UTC(2026, 11, 10));
  const files = createLocalSqliteFiles(t, clock, config);
  const identityStore = files.openIdentity();
  const settlementStore = files.openSettlement();
  const matchmakingStore = files.openMatchmaking();
  const f = createJourney({ clock, sessions: identityStore, settlementStore, matchmakingStore });

  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  const allocation = f.matchmaking.matchNext({ schemaVersion: SCHEMA_VERSION, matchmakingPolicyVersion: 'policy-v1' });
  f.gameServer.acceptAllocation(allocation.allocationId);
  const admissionRequests = [];
  for (const [accountId, sessionId] of [['account_1', 'session_1'], ['account_2', 'session_2']]) {
    const grant = f.matchmaking.allocations.issueAdmissionGrant({
      allocationId: allocation.allocationId,
      accountId,
      sessionId
    });
    admissionRequests.push({
      token: grant.token,
      serverId: 'server-1',
      credential: 'test-server-credential',
      leaseVersion: f.gameServer.leaseVersion,
      allocationId: allocation.allocationId,
      sessionId
    });
    assert.equal(f.gameServer.admit({ token: grant.token, sessionId }).ok, true);
  }
  assert.equal(f.matchmaking.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.equal(f.matchmaking.allocations.validateAdmission(admissionRequests[0]).reason, 'GRANT_REPLAYED');
  assert.equal(f.matchmaking.allocations.allocate({
    schemaVersion: SCHEMA_VERSION,
    queueTicketId: ticket.queueTicketId,
    matchmakingPolicyVersion: 'policy-v1',
    idempotencyKey: `auto:${ticket.queueTicketId}`
  }).allocationId, allocation.allocationId);

  const { proposal } = makeRaidProposal();
  const firstReceipt = f.settlementService.settleRaidResult(
    'test-server-submitter', proposal, proposal.idempotency_key
  );
  assert.equal(firstReceipt.state, 'COMMITTED');
  assert.equal(firstReceipt.replayed, false);
  assert.equal(f.settlementService.getInventory('account_1').length, 1);
  assert.equal(identityStore.revokeSession('session_1'), true);

  const pendingBeforeRestart = f.matchmaking.pendingEvents();
  files.close(settlementStore);
  files.close(identityStore);
  files.close(matchmakingStore);
  const reopenedIdentityStore = files.openIdentity();
  const reopenedSettlementStore = files.openSettlement();
  const reopenedMatchmakingStore = files.openMatchmaking();
  const reopened = createJourney({
    clock,
    sessions: reopenedIdentityStore,
    settlementStore: reopenedSettlementStore,
    matchmakingStore: reopenedMatchmakingStore
  });
  const reopenedEvents = reopened.matchmaking.pendingEvents();
  assert.deepEqual(reopenedEvents, pendingBeforeRestart);
  assert.equal(reopened.matchmaking.servers.getServer('server-1').leaseVersion, 1);
  assert.equal(reopened.matchmaking.queue.createTicket(f.ticketRequest).queueTicketId, ticket.queueTicketId);
  assert.equal(reopened.matchmaking.allocations.allocate({
    schemaVersion: SCHEMA_VERSION,
    queueTicketId: ticket.queueTicketId,
    matchmakingPolicyVersion: 'policy-v1',
    idempotencyKey: `auto:${ticket.queueTicketId}`
  }).allocationId, allocation.allocationId);

  assert.deepEqual(reopened.identityService.validateParticipant({
    accountId: 'account_1',
    characterId: 'character_1',
    sessionId: 'session_1'
  }), { ok: false, reason: 'SESSION_REVOKED' });
  assert.equal(reopened.identityService.validateParticipant({
    accountId: 'account_2',
    characterId: 'character_2',
    sessionId: 'session_2'
  }).ok, true);

  const replay = reopened.settlementService.settleRaidResult(
    'test-server-submitter', proposal, proposal.idempotency_key
  );
  assert.equal(replay.ok, true);
  assert.equal(replay.replayed, true);
  assert.equal(replay.settlement_id, firstReceipt.settlement_id);
  assert.equal(reopened.settlementService.getInventory('account_1').length, 1);
  assert.equal(reopened.settlementService.verifyAuditChain(), true);
  assert.equal(reopened.settlementService.reconcile().consistent, true);

  assert.equal(reopened.matchmaking.allocations.validateAdmission(admissionRequests[0]).reason, 'GRANT_REPLAYED');
  const replacementServer = reopened.gameServer.start();
  assert.equal(replacementServer.leaseVersion, 2);
  assert.equal(reopened.matchmaking.allocations.validateAdmission(admissionRequests[0]).reason, 'LEASE_FENCED');
  assert.equal(reopened.matchmaking.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.deepEqual(
    reopened.matchmaking.pendingEvents().slice(0, reopenedEvents.length),
    reopenedEvents
  );

});

test('server lease renewal fences the prior process and releases its old allocation', () => {
  const f = createJourney();
  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  const allocation = f.matchmaking.matchNext({ schemaVersion: SCHEMA_VERSION, matchmakingPolicyVersion: 'policy-v1' });
  f.gameServer.acceptAllocation(allocation.allocationId);
  const grant = f.matchmaking.allocations.issueAdmissionGrant({
    allocationId: allocation.allocationId,
    accountId: 'account_1',
    sessionId: 'session_1'
  });
  const staleLease = f.gameServer.leaseVersion;

  f.gameServer.start();
  assert.equal(f.gameServer.leaseVersion, staleLease + 1);
  assert.equal(f.matchmaking.allocations.validateAdmission({
    token: grant.token,
    serverId: 'server-1',
    credential: 'test-server-credential',
    leaseVersion: staleLease,
    allocationId: allocation.allocationId,
    sessionId: 'session_1'
  }).reason, 'LEASE_FENCED');
  assert.equal(f.matchmaking.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.equal(f.matchmaking.queue.getTicket(ticket.queueTicketId).state, 'MATCHED');
});

test('revoked and expired identity sessions fail allocation without consuming the server', () => {
  const f = createJourney();
  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  f.sessions.revokeSession('session_1');
  assert.deepEqual(f.identityService.validateParticipant({
    accountId: 'account_1', characterId: 'character_1', sessionId: 'session_1'
  }), { ok: false, reason: 'SESSION_REVOKED' });
  assert.equal(f.matchmaking.matchNext({
    schemaVersion: SCHEMA_VERSION,
    matchmakingPolicyVersion: 'policy-v1'
  }), null);
  assert.equal(f.matchmaking.queue.getTicket(ticket.queueTicketId).state, 'FAILED');
  assert.equal(f.matchmaking.servers.getServer('server-1').state, 'READY');

  const expired = createJourney();
  expired.gameServer.start();
  expired.gameServer.reportReady();
  const expiredTicket = expired.matchmaking.queue.createTicket(expired.ticketRequest);
  expired.clock.advance(expired.sessionExpiresAt - expired.clock.now());
  assert.deepEqual(expired.identityService.validateParticipant({
    accountId: 'account_1', characterId: 'character_1', sessionId: 'session_1'
  }), { ok: false, reason: 'SESSION_EXPIRED' });
  assert.equal(expired.matchmaking.matchNext({
    schemaVersion: SCHEMA_VERSION,
    matchmakingPolicyVersion: 'policy-v1'
  }), null);
  assert.equal(expired.matchmaking.queue.getTicket(expiredTicket.queueTicketId).state, 'FAILED');
  assert.equal(expired.matchmaking.servers.getServer('server-1').state, 'READY');
});

function pendingJourney(options) {
  const f = createJourney(options);
  f.gameServer.start();
  f.gameServer.reportReady();
  const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
  const allocation = f.matchmaking.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'policy-v1' });
  f.gameServer.acceptAllocation(allocation.allocationId);
  const issue = () => f.matchmaking.allocations.issueAdmissionGrant({
    allocationId: allocation.allocationId, accountId: 'account_1', sessionId: 'session_1'
  });
  const grant = issue();
  const request = {
    allocationId: allocation.allocationId, serverId: 'server-1', credential: 'test-server-credential',
    leaseVersion: f.gameServer.leaseVersion, token: grant.token, sessionId: 'session_1'
  };
  const confirm = (changes = {}) => f.matchmaking.allocations.confirmAdmission({
    ...request, accountId: 'account_1', result: 'ACCEPTED', idempotencyKey: 'journey-confirm', ...changes
  });
  return { ...f, ticket, allocation, issue, grant, request, confirm };
}

test('integrated Identity has no grant issuer or verifier; matchmaking alone owns replay state', () => {
  const f = pendingJourney();
  assert.deepEqual(Object.keys(f.identityService).sort(), ['validateParticipant', 'validateProviderIdentity']);
  f.sessions.registerGrant = () => { throw Error('Identity grant registry must not be used'); };
  f.sessions.consumeGrant = () => { throw Error('Identity grant registry must not be used'); };
  assert.equal(f.gameServer.admit({ token: f.grant.token, sessionId: 'session_1' }).ok, true);
  assert.equal(f.gameServer.admit({ token: f.grant.token, sessionId: 'session_1' }).reason, 'GRANT_REPLAYED');
  assert.throws(f.issue, (e) => e.code === 'ADMISSION_ALREADY_DECIDED');
});

test('current Identity revocation, ownership, party and revision invalidate matchmaking-issued grants', () => {
  for (const change of [
    { sessionState: 'REVOKED' }, { identityRevision: 8 }, { characterId: 'character_other' },
    { partyId: 'party_other' }, { schemaVersion: 2 }, { permissions: [] }
  ]) {
    const f = pendingJourney();
    f.sessions.setSession({ ...f.sessions.resolve('session_1'), ...change });
    assert.throws(f.issue, (e) => e.code === 'IDENTITY_INVALID');
    assert.equal(f.matchmaking.allocations.validateAdmission(f.request).reason, 'IDENTITY_INVALID');
    assert.equal(f.matchmaking.allocations.getAllocation(f.allocation.allocationId).participantRoster[0].admission, 'PENDING');
    assert.equal(f.gameServer.admitted.size, 0);
  }
});

test('identity revisions and party membership are rechecked between queue and allocation', () => {
  for (const change of [{ identityRevision: 8 }, { partyId: 'party_other' }]) {
    const f = createJourney();
    f.gameServer.start();
    f.gameServer.reportReady();
    const ticket = f.matchmaking.queue.createTicket(f.ticketRequest);
    f.sessions.setSession({ ...f.sessions.resolve('session_1'), ...change });
    assert.equal(f.matchmaking.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'policy-v1' }), null);
    assert.equal(f.matchmaking.queue.getTicket(ticket.queueTicketId).state, 'FAILED');
    assert.equal(f.matchmaking.servers.getServer('server-1').state, 'READY');
  }
  const f = createJourney();
  f.sessions.setSession({ ...f.sessions.resolve('session_1'), partyId: 'party_other' });
  assert.throws(() => f.matchmaking.queue.createTicket(f.ticketRequest), (e) => e.code === 'IDENTITY_INVALID');
});

test('grant expiry and independent session expiry fail redemption without spawning', () => {
  const grantExpired = pendingJourney({ config: { grantTtlMs: 200 } });
  grantExpired.clock.advance(200);
  assert.equal(grantExpired.gameServer.admit({ token: grantExpired.grant.token, sessionId: 'session_1' }).reason, 'GRANT_EXPIRED');
  assert.equal(grantExpired.gameServer.admitted.size, 0);
  const sessionExpired = pendingJourney({ sessionTtlMs: 200 });
  sessionExpired.clock.advance(200);
  assert.deepEqual(sessionExpired.identityService.validateParticipant({
    accountId: 'account_1', characterId: 'character_1', sessionId: 'session_1'
  }), { ok: false, reason: 'SESSION_EXPIRED' });
  assert.equal(sessionExpired.gameServer.admit({ token: sessionExpired.grant.token, sessionId: 'session_1' }).reason, 'IDENTITY_INVALID');
  assert.equal(sessionExpired.gameServer.admitted.size, 0);
});

test('consumed matchmaking grants cannot be confirmed after revocation, revision or expiry', () => {
  for (const [options, invalidate, code] of [
    [{}, (f) => f.sessions.revokeSession('session_1'), 'IDENTITY_INVALID'],
    [{}, (f) => f.sessions.setSession({ ...f.sessions.resolve('session_1'), identityRevision: 8 }), 'IDENTITY_INVALID'],
    [{ sessionTtlMs: 200 }, (f) => f.clock.advance(200), 'IDENTITY_INVALID'],
    [{ config: { grantTtlMs: 200 } }, (f) => f.clock.advance(200), 'GRANT_EXPIRED']
  ]) {
    const f = pendingJourney(options);
    assert.equal(f.matchmaking.allocations.validateAdmission(f.request).ok, true);
    invalidate(f);
    assert.throws(f.confirm, (e) => e.code === code);
    assert.equal(f.matchmaking.allocations.getAllocation(f.allocation.allocationId).participantRoster[0].admission, 'PENDING');
    assert.throws(f.issue, (e) => e.code === 'ADMISSION_ALREADY_VALIDATED');
  }
});

test('current server lease fences consumption and previously consumed confirmation', () => {
  const f = pendingJourney();
  assert.equal(f.matchmaking.allocations.validateAdmission(f.request).ok, true);
  f.gameServer.start();
  assert.equal(f.matchmaking.allocations.validateAdmission(f.request).reason, 'LEASE_FENCED');
  assert.throws(f.confirm, (e) => e.code === 'LEASE_FENCED');
  assert.throws(() => f.confirm({ leaseVersion: f.gameServer.leaseVersion }), (e) => e.code === 'SERVER_MISMATCH');
  assert.equal(f.matchmaking.allocations.getAllocation(f.allocation.allocationId).state, 'RELEASED');
  assert.equal(f.gameServer.admitted.size, 0);
});

test('missing server authentication fails closed; consumed grant only supports confirmation retries', () => {
  const f = pendingJourney();
  assert.equal(f.matchmaking.allocations.validateAdmission({ ...f.request, credential: undefined }).reason, 'UNAUTHORIZED');
  assert.equal(f.matchmaking.allocations.validateAdmission(f.request).ok, true);
  assert.equal(f.matchmaking.allocations.validateAdmission(f.request).reason, 'GRANT_REPLAYED');
  const confirmed = f.confirm();
  assert.equal(confirmed.participantRoster[0].admission, 'ACCEPTED');
  assert.deepEqual(f.confirm(), confirmed);
  assert.equal(f.matchmaking.allocations.validateAdmission(f.request).reason, 'GRANT_REPLAYED');
});

test('a different valid session cannot replace the queued session at grant issuance', () => {
  const f = pendingJourney();
  f.sessions.setSession({ ...f.sessions.resolve('session_1'), sessionId: 'session_alternate' });
  assert.deepEqual(f.identityService.validateParticipant({
    accountId: 'account_1', characterId: 'character_1', sessionId: 'session_alternate', partyId: 'party_1'
  }), { ok: true, identityRevision: 7 });
  assert.throws(() => f.matchmaking.allocations.issueAdmissionGrant({
    allocationId: f.allocation.allocationId, accountId: 'account_1', sessionId: 'session_alternate'
  }), (e) => e.code === 'SESSION_MISMATCH');
  assert.equal(f.matchmaking.allocations.validateAdmission({ ...f.request, sessionId: 'session_alternate' }).reason, 'SESSION_MISMATCH');
  assert.equal(f.gameServer.admit({ token: f.grant.token, sessionId: 'session_1' }).ok, true);
});

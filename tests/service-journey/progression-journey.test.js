import assert from 'node:assert/strict';
import test from 'node:test';
import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { createSessionIdentity } from '../../services/identity/src/index.js';
import { LocalDevelopmentSqliteSessions } from '../../services/identity/src/local-development/sqliteSessions.js';
import { createProgressionService } from '../../services/progression/src/index.js';
import { createLocalSqliteStore } from '../../services/progression/src/local-development/sqliteStore.js';
import { createQuestCatalog } from '../../libs/quest-progression/src/index.js';

const QUEST_PERMISSION = 'quest:progress';
const RAID_PERMISSION = 'raid:admit';
const directoryFor = () => join(dirname(fileURLToPath(import.meta.url)), `.progression-journey-${randomUUID()}`);

const catalog = createQuestCatalog({
  projects: [{
    projectId: 'journey-project',
    version: 1,
    prerequisiteProjectIds: [],
    requiredGoalGroups: [['journey-goal']],
  }],
  goals: [{
    goalId: 'journey-goal',
    projectId: 'journey-project',
    version: 1,
    prerequisiteGoalIds: [],
    objectives: [{
      objectiveId: 'journey-objective',
      requiredCount: 1,
      eventTypes: ['journey.test.event'],
      uniqueBy: 'sourceEventId',
      persistenceRule: 'immediate',
    }],
    completionGroups: [['journey-objective']],
    entitlementRefs: [],
  }],
});

function seedSession(sessions, { sessionId, accountId, characterId, expiresAt, permissions }) {
  const result = sessions.setSession({
    schemaVersion: 1,
    sessionId,
    accountId,
    characterId,
    partyId: null,
    sessionState: 'ACTIVE',
    accountState: 'ACTIVE',
    expiresAt,
    identityRevision: 1,
    permissions,
    roles: ['journey-test-member'],
  });
  assert.deepEqual(result, { ok: true, version: 1 });
}

function createJourneyIdentity(sessions, clock) {
  return createSessionIdentity({
    provider: { verify: () => ({ ok: false }) },
    sessions,
    clock,
    ids: {
      validate(kind, value) {
        return typeof value === 'string' && value.startsWith(`${kind}_`);
      },
    },
  });
}

function createProgressionFacade({ store, identity, sessions, credentials }) {
  return createProgressionService({
    store,
    catalog,
    authenticator: {
      authenticate(credential) {
        const binding = credentials[credential];
        if (!binding) return null;
        const validation = identity.validateParticipant(binding);
        if (!validation.ok) return null;
        const session = sessions.resolve(binding.sessionId);
        if (!session) return null;
        return {
          trusted: true,
          id: session.accountId,
          kind: 'identity-session',
          subjectId: session.accountId,
          scopeId: session.characterId,
          permissions: [...session.permissions],
        };
      },
    },
    policy: {
      authorize: ({ principal }) =>
        principal?.trusted === true && principal.permissions.includes(QUEST_PERMISSION),
      // Test-only verifier: there is no production event bridge in this journey.
      verifyServerEvidence: ({ evidence, subjectId, scopeId }) =>
        evidence?.testFixture === true &&
        evidence.subjectId === subjectId &&
        evidence.scopeId === scopeId,
      // The exercised flow does not submit raid results, receipts or reconciliation decisions.
      verifyRaidResult: () => false,
      verifyEntitlementReceipt: () => false,
      verifyReconciliationDecision: () => false,
    },
  });
}

function createStores(t) {
  const directory = directoryFor();
  mkdirSync(directory);
  const identityFilename = join(directory, 'identity.sqlite');
  const progressionFilename = join(directory, 'progression.sqlite');
  const opened = new Set();
  const open = (factory) => {
    const store = factory();
    opened.add(store);
    return store;
  };
  t.after(() => {
    for (const store of opened) {
      try { store.close(); } catch {}
    }
    rmSync(directory, { recursive: true, force: true });
  });
  return {
    identityFilename,
    progressionFilename,
    openIdentity(clock) {
      return open(() => new LocalDevelopmentSqliteSessions({ filename: identityFilename, clock }));
    },
    openProgression() {
      return open(() => createLocalSqliteStore(progressionFilename));
    },
    close(store) {
      if (opened.delete(store)) store.close();
    },
  };
}

function credentials() {
  return {
    'journey-player': {
      accountId: 'account_journey',
      characterId: 'character_journey',
      sessionId: 'session_journey',
    },
    'permission-limited-player': {
      accountId: 'account_limited',
      characterId: 'character_limited',
      sessionId: 'session_limited',
    },
    'expired-player': {
      accountId: 'account_expired',
      characterId: 'character_expired',
      sessionId: 'session_expired',
    },
  };
}

const acceptRequest = () => ({
  goalId: 'journey-goal',
  goalVersion: 1,
  acceptanceId: 'journey-acceptance',
  idempotencyKey: 'journey-accept',
});

const evidenceRequest = () => ({
  goalId: 'journey-goal',
  evidence: {
    testFixture: true,
    subjectId: 'account_journey',
    scopeId: 'character_journey',
    sourceEventId: 'journey-event-1',
    contributionId: 'journey-contribution-1',
    raidInstanceId: 'journey-raid-1',
    participantId: 'journey-participant-1',
    eventType: 'journey.test.event',
    serverSequence: 1,
  },
  idempotencyKey: 'journey-evidence',
});

test('Identity SQLite sessions authorize quest transitions and progression survives reopen', (t) => {
  let now = 2_000_000;
  const clock = { now: () => now };
  const files = createStores(t);
  let sessions = files.openIdentity(clock);
  seedSession(sessions, {
    sessionId: 'session_journey',
    accountId: 'account_journey',
    characterId: 'character_journey',
    expiresAt: now + 60_000,
    permissions: [RAID_PERMISSION, QUEST_PERMISSION],
  });
  seedSession(sessions, {
    sessionId: 'session_limited',
    accountId: 'account_limited',
    characterId: 'character_limited',
    expiresAt: now + 60_000,
    permissions: [RAID_PERMISSION],
  });
  seedSession(sessions, {
    sessionId: 'session_expired',
    accountId: 'account_expired',
    characterId: 'character_expired',
    expiresAt: now + 100,
    permissions: [RAID_PERMISSION, QUEST_PERMISSION],
  });
  let identity = createJourneyIdentity(sessions, clock);
  let store = files.openProgression();
  let progression = createProgressionFacade({ store, identity, sessions, credentials: credentials() });

  assert.deepEqual(identity.validateParticipant(credentials()['journey-player']), {
    ok: true,
    identityRevision: 1,
  });
  const accepted = progression.acceptGoal('journey-player', acceptRequest());
  assert.equal(accepted.ok, true);
  assert.equal(accepted.replayed, false);
  const acceptRetry = progression.acceptGoal('journey-player', acceptRequest());
  assert.equal(acceptRetry.ok, true);
  assert.equal(acceptRetry.replayed, true);
  assert.deepEqual(acceptRetry.receipt, accepted.receipt);

  const applied = progression.recordEvidence('journey-player', evidenceRequest());
  assert.equal(applied.ok, true);
  assert.equal(applied.replayed, false);
  assert.equal(applied.receipt.accepted, true);
  assert.equal(applied.progress.goals['journey-goal'].status, 'Completed');
  const evidenceRetry = progression.recordEvidence('journey-player', evidenceRequest());
  assert.equal(evidenceRetry.ok, true);
  assert.equal(evidenceRetry.replayed, true);
  assert.deepEqual(evidenceRetry.receipt, applied.receipt);
  assert.equal(applied.progress.revision, 2);

  const denied = progression.acceptGoal('permission-limited-player', {
    ...acceptRequest(),
    acceptanceId: 'limited-acceptance',
    idempotencyKey: 'limited-accept',
  });
  assert.equal(denied.code, 'FORBIDDEN');
  assert.equal(store.read().getState('account_limited', 'character_limited'), undefined);

  files.close(store);
  files.close(sessions);
  sessions = files.openIdentity(clock);
  identity = createJourneyIdentity(sessions, clock);
  store = files.openProgression();
  progression = createProgressionFacade({ store, identity, sessions, credentials: credentials() });
  const recovered = progression.getProgress('journey-player');
  assert.equal(recovered.ok, true);
  assert.equal(recovered.progress.revision, 2);
  assert.equal(recovered.progress.goals['journey-goal'].status, 'Completed');
  assert.equal(progression.acceptGoal('journey-player', acceptRequest()).replayed, true);

  assert.equal(sessions.revokeSession('session_journey'), true);
  assert.deepEqual(identity.validateParticipant(credentials()['journey-player']), {
    ok: false,
    reason: 'SESSION_REVOKED',
  });
  assert.deepEqual(progression.getProgress('journey-player'), {
    ok: false,
    code: 'UNAUTHENTICATED',
  });
  assert.deepEqual(progression.acceptGoal('journey-player', {
    ...acceptRequest(),
    acceptanceId: 'revoked-acceptance',
    idempotencyKey: 'revoked-accept',
  }), { ok: false, code: 'UNAUTHENTICATED' });
  assert.equal(store.read().getState('account_journey', 'character_journey').revision, 2);

  now += 100;
  assert.deepEqual(identity.validateParticipant(credentials()['expired-player']), {
    ok: false,
    reason: 'SESSION_EXPIRED',
  });
  assert.deepEqual(progression.getProgress('expired-player'), {
    ok: false,
    code: 'UNAUTHENTICATED',
  });
  assert.equal(store.read().getState('account_expired', 'character_expired'), undefined);
});

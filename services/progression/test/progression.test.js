import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { Worker } from 'node:worker_threads';
import { afterEach, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { createProgressionService } from '../src/index.js';
import { createLocalSqliteStore } from '../src/local-development/sqliteStore.js';
import {
  acceptedGoalRequest,
  authenticator,
  catalog,
  makePolicy,
  principal,
  verifiedEvidence,
} from '../src/testing/fixtures.js';

const files = new Set();
function openStore() {
  const filename = fileURLToPath(new URL(`./progression-${randomUUID()}.db`, import.meta.url));
  const store = createLocalSqliteStore(filename);
  files.add(filename);
  return { filename, store };
}

afterEach(() => {
  for (const filename of files) {
    for (const suffix of ['', '-journal', '-wal', '-shm']) {
      try { rmSync(`${filename}${suffix}`, { force: true }); } catch {}
    }
  }
  files.clear();
});

function serviceFor(store, options = {}) {
  return createProgressionService({
    store,
    authenticator,
    policy: makePolicy(options),
    catalog,
  });
}

test('requires explicit trust, policy and persistence boundaries', () => {
  const { store } = openStore();
  assert.throws(() => createProgressionService({ authenticator, policy: makePolicy(), catalog }),
    /transactional store/);
  assert.deepEqual(serviceFor(store).getProgress('unknown'), { ok: false, code: 'UNAUTHENTICATED' });
  assert.deepEqual(serviceFor(store, { verifyEvent: false })
    .recordEvidence('trusted-fixture', {
      goalId: 'fixture-goal',
      evidence: verifiedEvidence(),
      idempotencyKey: 'untrusted-evidence',
    }), { ok: false, code: 'FORBIDDEN', receipt: {
      accepted: false,
      reason: 'UntrustedEvidence',
      idempotencyKey: 'untrusted-evidence',
    } });
  assert.equal(store.read().getState(principal.subjectId, principal.scopeId), undefined);
  store.close();
});

test('serializes idempotent goal acceptance and preserves it after reopening', () => {
  const { filename, store } = openStore();
  const service = serviceFor(store);
  const first = service.acceptGoal('trusted-fixture', acceptedGoalRequest());
  const retry = service.acceptGoal('trusted-fixture', acceptedGoalRequest());
  assert.equal(first.ok, true);
  assert.equal(first.replayed, false);
  assert.equal(retry.ok, true);
  assert.equal(retry.replayed, true);
  assert.deepEqual(retry.receipt, first.receipt);
  assert.equal(retry.progress.revision, 1);
  const conflict = service.acceptGoal('trusted-fixture', {
    ...acceptedGoalRequest(),
    goalVersion: 2,
  });
  assert.equal(conflict.code, 'IDEMPOTENCY_KEY_CONFLICT');
  store.close();

  const reopened = createLocalSqliteStore(filename);
  const recovered = serviceFor(reopened).getProgress('trusted-fixture');
  assert.equal(recovered.ok, true);
  assert.equal(recovered.progress.revision, 1);
  assert.equal(recovered.progress.goals['fixture-goal'].status, 'Active');
  reopened.close();
});

test('concurrent identical commands on separate SQLite connections commit once', async () => {
  const { filename, store } = openStore();
  store.close();
  const barrier = new SharedArrayBuffer(Int32Array.BYTES_PER_ELEMENT);
  const workers = Array.from({ length: 2 }, () => new Worker(
    new URL('../src/testing/sqlite-concurrent-worker.js', import.meta.url),
    { workerData: { filename, barrier } },
  ));
  const results = await Promise.all(workers.map((worker) => new Promise((resolve, reject) => {
    let message;
    worker.once('message', (result) => { message = result; });
    worker.once('error', reject);
    worker.once('exit', (code) => {
      if (code !== 0) reject(new Error(`concurrency worker exited with ${code}`));
      else resolve(message);
    });
  })));
  assert.equal(results.every((result) => result.ok), true);
  assert.deepEqual(results.map((result) => result.replayed).sort(), [false, true]);
  const reopened = createLocalSqliteStore(filename);
  assert.equal(reopened.read().getState(principal.subjectId, principal.scopeId).revision, 1);
  reopened.close();
});

test('verified upstream evidence writes an entitlement outbox and verified receipt closes it', () => {
  const { store } = openStore();
  const service = serviceFor(store);
  assert.equal(service.acceptGoal('trusted-fixture', acceptedGoalRequest()).ok, true);
  const evidenceResult = service.recordEvidence('trusted-fixture', {
    goalId: 'fixture-goal',
    evidence: verifiedEvidence(),
    idempotencyKey: 'event-application-1',
  });
  assert.equal(evidenceResult.ok, true);
  assert.equal(evidenceResult.receipt.accepted, true);
  assert.equal(evidenceResult.receipt.entitlementIntents.length, 1);
  assert.equal(service.getPendingEntitlementIntents('trusted-fixture').intents.length, 1);

  const [intent] = service.getPendingEntitlementIntents('trusted-fixture').intents;
  assert.equal(intent.goalId, 'fixture-goal');
  assert.equal(intent.completionId, evidenceResult.receipt.completionId);
  const receipt = {
    entitlementId: intent.entitlementId,
    receiptRef: 'owner-receipt',
    accepted: true,
    subjectId: principal.subjectId,
    scopeId: principal.scopeId,
    completionId: intent.completionId,
    reference: intent.reference,
    idempotencyKey: intent.idempotencyKey,
  };
  const beforeReceipt = service.getProgress('trusted-fixture').progress.revision;
  const unverified = serviceFor(store, { verifyReceipt: false }).applyEntitlementReceipt('trusted-fixture', {
    goalId: intent.goalId,
    entitlementReceipt: receipt,
    idempotencyKey: 'unverified-owner-receipt',
  });
  assert.equal(unverified.code, 'FORBIDDEN');
  assert.equal(service.getProgress('trusted-fixture').progress.revision, beforeReceipt);
  assert.equal(service.getPendingEntitlementIntents('trusted-fixture').intents.length, 1);
  assert.equal(service.applyEntitlementReceipt('trusted-fixture', {
    goalId: intent.goalId,
    entitlementReceipt: receipt,
    idempotencyKey: 'owner-receipt-application',
  }).ok, true);
  assert.deepEqual(service.getPendingEntitlementIntents('trusted-fixture').intents, []);
  store.close();
});

test('durably reconciles an owner receipt after restart and safely replays it', () => {
  const { filename, store: openedStore } = openStore();
  let store = openedStore;
  try {
    let service = serviceFor(store);
    assert.equal(service.acceptGoal('trusted-fixture', acceptedGoalRequest()).ok, true);
    const completion = service.recordEvidence('trusted-fixture', {
      goalId: 'fixture-goal',
      evidence: verifiedEvidence(),
      idempotencyKey: 'durable-reward-evidence',
    });
    assert.equal(completion.ok, true);
    const [intent] = service.getPendingEntitlementIntents('trusted-fixture').intents;
    const request = {
      goalId: intent.goalId,
      entitlementReceipt: {
        accepted: true,
        entitlementId: intent.entitlementId,
        receiptRef: 'owner-receipt',
        subjectId: principal.subjectId,
        scopeId: principal.scopeId,
        completionId: intent.completionId,
        reference: intent.reference,
        idempotencyKey: intent.idempotencyKey,
      },
      idempotencyKey: 'durable-owner-receipt-application',
    };

    store.close();
    store = createLocalSqliteStore(filename);
    service = serviceFor(store, { verifyReceipt: false });
    const denied = service.applyEntitlementReceipt('trusted-fixture', request);
    assert.equal(denied.code, 'FORBIDDEN');
    assert.equal(service.getPendingEntitlementIntents('trusted-fixture').intents.length, 1);
    assert.equal(service.getProgress('trusted-fixture').progress.revision, 2);

    const failingStore = {
      read: () => store.read(),
      transaction: (callback) => store.transaction((tx) => callback({
        ...tx,
        markOutboxDelivered() { throw new Error('injected receipt/outbox commit failure'); },
      })),
    };
    const uncommittable = serviceFor(failingStore).applyEntitlementReceipt('trusted-fixture', request);
    assert.deepEqual(uncommittable, { ok: false, code: 'PERSISTENCE_UNAVAILABLE' });
    assert.equal(service.getPendingEntitlementIntents('trusted-fixture').intents.length, 1);
    assert.equal(service.getProgress('trusted-fixture').progress.revision, 2);

    service = serviceFor(store);
    const applied = service.applyEntitlementReceipt('trusted-fixture', request);
    assert.equal(applied.ok, true);
    assert.equal(applied.replayed, false);
    assert.equal(applied.progress.goals['fixture-goal'].entitlements[intent.entitlementId].status, 'Delivered');
    assert.deepEqual(service.getPendingEntitlementIntents('trusted-fixture').intents, []);

    store.close();
    store = createLocalSqliteStore(filename);
    service = serviceFor(store);
    const recovered = service.getProgress('trusted-fixture');
    assert.equal(recovered.progress.goals['fixture-goal'].entitlements[intent.entitlementId].receiptRef, 'owner-receipt');
    assert.deepEqual(service.getPendingEntitlementIntents('trusted-fixture').intents, []);
    const replay = service.applyEntitlementReceipt('trusted-fixture', request);
    assert.equal(replay.ok, true);
    assert.equal(replay.replayed, true);
  } finally {
    store.close();
  }
});

test('enriches legacy pending intents from their uniquely owning goal and completion', () => {
  const { store } = openStore();
  const writer = serviceFor(store);
  assert.equal(writer.acceptGoal('trusted-fixture', acceptedGoalRequest()).ok, true);
  const completion = writer.recordEvidence('trusted-fixture', {
    goalId: 'fixture-goal',
    evidence: verifiedEvidence(),
    idempotencyKey: 'legacy-binding-evidence',
  });
  assert.equal(completion.ok, true);

  const legacyStore = {
    transaction: (callback) => store.transaction(callback),
    read() {
      const snapshot = store.read();
      return {
        getState(subjectId, scopeId) {
          const current = snapshot.getState(subjectId, scopeId);
          if (!current) return current;
          const legacy = structuredClone(current);
          for (const goal of Object.values(legacy.goals)) {
            for (const entitlement of Object.values(goal.entitlements ?? {})) {
              delete entitlement.goalId;
              delete entitlement.completionId;
            }
          }
          return legacy;
        },
        listPendingOutbox(subjectId, scopeId) {
          return snapshot.listPendingOutbox(subjectId, scopeId)
            .map(({ goalId, completionId, ...intent }) => intent);
        },
      };
    },
  };
  const legacyPending = serviceFor(legacyStore).getPendingEntitlementIntents('trusted-fixture');
  assert.equal(legacyPending.ok, true);
  assert.equal(legacyPending.intents.length, 1);
  assert.equal(legacyPending.intents[0].goalId, 'fixture-goal');
  assert.equal(legacyPending.intents[0].completionId, completion.receipt.completionId);

  const conflictingStore = {
    ...legacyStore,
    read() {
      const snapshot = legacyStore.read();
      return {
        getState: (...args) => snapshot.getState(...args),
        listPendingOutbox: (...args) => snapshot.listPendingOutbox(...args)
          .map((intent) => ({ ...intent, completionId: 'unrelated-completion' })),
      };
    },
  };
  assert.deepEqual(serviceFor(conflictingStore).getPendingEntitlementIntents('trusted-fixture'), {
    ok: false,
    code: 'PERSISTENCE_UNAVAILABLE',
  });
  store.close();
});

test('unverified raid result never commits domain state', () => {
  const { store } = openStore();
  const service = serviceFor(store, { verifyRaid: false });
  assert.equal(service.acceptGoal('trusted-fixture', acceptedGoalRequest()).ok, true);
  const before = service.getProgress('trusted-fixture').progress.revision;
  const result = service.applyRaidResult('trusted-fixture', {
    raidResult: {
      resultId: 'verified-result',
      raidInstanceId: 'fixture-raid-instance',
      participantId: 'fixture-participant',
      outcome: 'Extracted',
      finalizedSequence: 2,
      subjectId: principal.subjectId,
      scopeId: principal.scopeId,
    },
    idempotencyKey: 'unverified-result',
  });
  assert.equal(result.code, 'FORBIDDEN');
  assert.equal(service.getProgress('trusted-fixture').progress.revision, before);
  store.close();
});

test('extraction-gated evidence commits only after a verified raid result', () => {
  const { store } = openStore();
  const service = serviceFor(store);
  assert.equal(service.acceptGoal('trusted-fixture', {
    goalId: 'extract-goal',
    goalVersion: 1,
    acceptanceId: 'extract-acceptance',
    idempotencyKey: 'accept-extract-goal',
  }).ok, true);
  const evidence = service.recordEvidence('trusted-fixture', {
    goalId: 'extract-goal',
    evidence: verifiedEvidence(),
    idempotencyKey: 'extract-evidence',
  });
  assert.equal(evidence.ok, true);
  assert.equal(evidence.receipt.provisional, true);
  assert.equal(evidence.progress.goals['extract-goal'].objectives['extract-objective'].committedCount, 0);

  const raidResult = {
    resultId: 'verified-result',
    raidInstanceId: 'fixture-raid-instance',
    participantId: 'fixture-participant',
    outcome: 'Extracted',
    finalizedSequence: 2,
    subjectId: principal.subjectId,
    scopeId: principal.scopeId,
  };
  const committed = service.applyRaidResult('trusted-fixture', {
    raidResult,
    idempotencyKey: 'apply-verified-raid-result',
  });
  assert.equal(committed.ok, true);
  assert.equal(committed.receipt.accepted, true);
  assert.equal(committed.receipt.reason, null);
  assert.equal(committed.progress.goals['extract-goal'].status, 'Completed');
  assert.equal(committed.progress.goals['extract-goal'].objectives['extract-objective'].committedCount, 1);
  assert.equal(service.applyRaidResult('trusted-fixture', {
    raidResult,
    idempotencyKey: 'apply-verified-raid-result',
  }).replayed, true);
  store.close();
});

test('SQLite rollback leaves no partial progress or outbox intent', () => {
  const { filename, store } = openStore();
  const wrapped = {
    read: () => store.read(),
    transaction: (callback) => store.transaction((tx) => callback({
      ...tx,
      putOutbox() { throw new Error('injected outbox failure'); },
    })),
  };
  const service = serviceFor(wrapped);
  service.acceptGoal('trusted-fixture', acceptedGoalRequest());
  const result = service.recordEvidence('trusted-fixture', {
    goalId: 'fixture-goal',
    evidence: verifiedEvidence(),
    idempotencyKey: 'event-application-rollback',
  });
  assert.deepEqual(result, { ok: false, code: 'PERSISTENCE_UNAVAILABLE' });
  store.close();

  const reopened = createLocalSqliteStore(filename);
  const state = reopened.read().getState(principal.subjectId, principal.scopeId);
  assert.equal(state.revision, 1);
  assert.equal(state.goals['fixture-goal'].objectives['fixture-objective']?.committedCount ?? 0, 0);
  assert.deepEqual(reopened.read().listPendingOutbox(principal.subjectId, principal.scopeId), []);
  reopened.close();
});

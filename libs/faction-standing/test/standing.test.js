import test from 'node:test';
import assert from 'node:assert/strict';
import {
  SCHEMA_VERSION,
  IdempotencyConflictError,
  UnsupportedSchemaVersionError,
  applyStandingFact,
  createStandingState,
  deriveStandingSnapshot,
  evaluateStandingAccess,
  validateStandingRule,
  validateStandingTarget,
} from '../src/index.js';

const target = Object.freeze({
  schemaVersion: SCHEMA_VERSION,
  targetId: 'target:approved-01',
  identityRef: 'identity:approved-01',
  scopeRef: 'scope:approved-01',
  approvalStatus: 'approved',
  contentVersion: 4,
  status: 'active',
});

const rule = Object.freeze({
  schemaVersion: SCHEMA_VERSION,
  ruleId: 'rule:delivery-credit',
  ruleVersion: 3,
  targetId: target.targetId,
  targetContentVersion: target.contentVersion,
  sourceType: 'quest.objective',
  effectId: 'effect:delivery-credit',
  eligibleOutcomes: ['completed'],
  delta: 7,
  settlementRequirement: 'none',
  reason: 'You completed an approved delivery objective.',
});

function fact(overrides = {}) {
  return {
    schemaVersion: SCHEMA_VERSION,
    producerNamespace: 'quests',
    sourceEventId: 'objective:001',
    sourceVersion: 1,
    sourceType: 'quest.objective',
    subjectId: 'subject:001',
    targetId: target.targetId,
    outcome: 'completed',
    evidenceRef: 'quest-result:001',
    occurredAt: '2026-12-01T10:00:00Z',
    finalized: true,
    ...overrides,
  };
}

function state(overrides = {}) {
  return createStandingState({
    subjectId: 'subject:001',
    target,
    minStanding: -20,
    maxStanding: 30,
    initialStanding: 0,
    ...overrides,
  });
}

test('requires approved target references and version-matched, explicit rule definitions', () => {
  assert.deepEqual(validateStandingTarget(target), target);
  assert.throws(() => validateStandingTarget({ ...target, approvalStatus: 'candidate' }), /approved/);
  assert.throws(() => validateStandingRule({ ...rule, targetContentVersion: 3 }, target), /targetContentVersion/);
  assert.throws(() => validateStandingRule({ ...rule, eligibleOutcomes: ['completed', 'completed'] }, target), /duplicates/);
  assert.throws(() => validateStandingRule({ ...rule, delta: 0 }, target), /delta/);
  assert.throws(() => validateStandingRule(rule, { ...target, status: 'retired' }), /active/);
});

test('applies finalized eligible effects as bounded, immutable, sequenced ledger entries', () => {
  const initial = state({ initialStanding: 27 });
  const result = applyStandingFact(initial, fact(), rule, { target });
  assert.equal(result.receipt.status, 'committed');
  assert.equal(result.receipt.before, 27);
  assert.equal(result.receipt.change, 3);
  assert.equal(result.receipt.after, 30);
  assert.equal(result.state.revision, 1);
  assert.equal(result.state.entries[0].sequence, 1);
  assert.ok(Object.isFrozen(result.state));
  assert.ok(Object.isFrozen(result.state.entries[0]));
  assert.equal(initial.standing, 27);
});

test('preserves target identity and scope anchors and clamps negative effects at the configured floor', () => {
  const negativeRule = { ...rule, effectId: 'effect:loss', delta: -7 };
  const initial = state({ initialStanding: -18 });
  const result = applyStandingFact(initial, fact(), negativeRule, { target });
  assert.equal(result.receipt.change, -2);
  assert.equal(result.state.standing, -20);
  assert.throws(
    () => applyStandingFact(initial, fact(), negativeRule, {
      target: { ...target, identityRef: 'identity:replacement' },
    }),
    /identity and scope/,
  );
  assert.throws(
    () => deriveStandingSnapshot(initial, { ...target, scopeRef: 'scope:replacement' }),
    /identity and scope/,
  );
});

test('deduplicates retries and rejects reused effect keys with changed source or rule payload', () => {
  const first = applyStandingFact(state(), fact(), rule, { target });
  const retry = applyStandingFact(first.state, fact(), rule, { target });
  assert.equal(retry.state, first.state);
  assert.equal(retry.receipt, first.receipt);
  assert.throws(
    () => applyStandingFact(first.state, fact({ outcome: 'different' }), rule, { target }),
    IdempotencyConflictError,
  );
  assert.throws(
    () => applyStandingFact(first.state, fact(), { ...rule, delta: 8 }, { target }),
    IdempotencyConflictError,
  );
});

test('records finalized but ineligible outcomes without changing standing', () => {
  const result = applyStandingFact(state(), fact({ outcome: 'failed' }), rule, { target });
  assert.equal(result.receipt.status, 'rejected');
  assert.equal(result.receipt.reason, 'ineligible_outcome');
  assert.equal(result.state.standing, 0);
  assert.equal(result.state.revision, 0);
  assert.equal(result.state.entries.length, 0);
  assert.equal(applyStandingFact(result.state, fact({ outcome: 'failed' }), rule, { target }).receipt, result.receipt);
});

test('keeps raid-dependent effects pending until terminal settlement is confirmed', () => {
  const raidRule = { ...rule, settlementRequirement: 'terminal_raid' };
  const pending = applyStandingFact(state(), fact(), raidRule, { target, settlement: { status: 'pending' } });
  assert.equal(pending.receipt.status, 'pending');
  assert.equal(pending.state.standing, 0);
  assert.equal(pending.state.revision, 0);

  const committed = applyStandingFact(pending.state, fact(), raidRule, {
    target,
    settlement: { status: 'settled', settlementRef: 'raid-settlement:001' },
  });
  assert.equal(committed.receipt.status, 'committed');
  assert.equal(committed.receipt.settlementRef, 'raid-settlement:001');
  assert.equal(committed.state.standing, 7);
  assert.equal(committed.state.entries[0].settlementRef, 'raid-settlement:001');
  assert.equal(applyStandingFact(committed.state, fact(), raidRule, {
    target,
    settlement: { status: 'pending' },
  }).receipt, committed.receipt);
  assert.throws(() => applyStandingFact(committed.state, fact(), raidRule, {
    target,
    settlement: { status: 'settled', settlementRef: 'raid-settlement:other' },
  }), IdempotencyConflictError);

  const rejected = applyStandingFact(state(), fact(), raidRule, { target, settlement: { status: 'rejected' } });
  assert.equal(rejected.receipt.status, 'rejected');
  assert.equal(rejected.state.standing, 0);
});

test('rejects unfinalized facts, source-rule mismatch, and settlement-policy ambiguity', () => {
  assert.throws(() => applyStandingFact(state(), fact({ finalized: false }), rule, { target }), /finalized/);
  assert.throws(() => applyStandingFact(state(), fact({ sourceType: 'client.claim' }), rule, { target }), /sourceType/);
  assert.throws(() => applyStandingFact(state(), fact(), { ...rule, settlementRequirement: 'terminal_raid' }, { target }), /explicit settlement/);
  assert.throws(() => applyStandingFact(state(), fact(), rule, {
    target,
    settlement: { status: 'settled', settlementRef: 'settlement:001' },
  }), /does not accept/);
});

test('derives committed snapshots and evaluates only the standing predicate for access', () => {
  const committed = applyStandingFact(state(), fact(), rule, { target }).state;
  const snapshot = deriveStandingSnapshot(committed, target);
  assert.equal(snapshot.standing, 7);
  assert.equal(snapshot.revision, 1);
  assert.equal(snapshot.latestEntry.sequence, 1);

  const requirement = {
    schemaVersion: SCHEMA_VERSION,
    ruleId: 'access:contact',
    ruleVersion: 2,
    targetId: target.targetId,
    targetContentVersion: target.contentVersion,
    actionId: 'contact:repair',
    minStanding: 5,
    reason: 'Improve standing to at least 5 to use this optional contact.',
  };
  assert.equal(evaluateStandingAccess(committed, requirement, target).decision, 'allow');
  const denied = evaluateStandingAccess(state(), requirement, target);
  assert.equal(denied.decision, 'deny');
  assert.equal(denied.reason, requirement.reason);
  assert.equal(denied.currentStanding, 0);

  const retired = evaluateStandingAccess(committed, requirement, { ...target, status: 'retired' });
  assert.equal(retired.decision, 'unavailable');
  assert.equal(retired.revision, committed.revision);
});

test('fails closed on unknown schemas, invalid bounds, and access definitions without thresholds', () => {
  assert.throws(() => validateStandingTarget({ ...target, schemaVersion: 2 }), UnsupportedSchemaVersionError);
  assert.throws(() => state({ minStanding: 5, maxStanding: -5 }), /not exceed/);
  assert.throws(() => state({ initialStanding: 31 }), /within/);
  assert.throws(() => evaluateStandingAccess(state(), {
    schemaVersion: SCHEMA_VERSION,
    ruleId: 'access:invalid',
    ruleVersion: 1,
    targetId: target.targetId,
    targetContentVersion: target.contentVersion,
    actionId: 'optional:thing',
    reason: 'A readable reason.',
  }, target), /specify minStanding or maxStanding/);
});

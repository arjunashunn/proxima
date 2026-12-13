import test from 'node:test';
import assert from 'node:assert/strict';
import { HideoutValidationError, applyFacilityProgression, prepareFacilityProgression } from '../src/index.js';
import {
  authority,
  createState,
  definition,
  evidence,
  limits,
  request,
  transaction,
} from '../support/fixtures.js';

test('applies transitions as candidates and requires exact transaction participants', () => {
  const initial = createState();
  const openAction = request('open-return-point');
  const openPlan = prepareFacilityProgression({
    state: initial, definition, request: openAction, authority,
    dependencyEvidence: evidence, prior: null, limits,
  });
  const opened = applyFacilityProgression({
    state: initial, definition, request: openAction, authority,
    dependencyEvidence: evidence, prior: null, plan: openPlan.plan,
    transactionReceipt: transaction(['hideout']), limits,
  });
  assert.equal(opened.status, 'Proposed');
  assert.equal(opened.nextState.revision, 1);
  assert.equal(opened.nextState.facilities[0].stageId, 'open');
  assert.equal(initial.facilities[0].stageId, 'closed');
  assert.equal(opened.receipt.status, 'Committed');
  assert.equal(opened.receipt.stateRevision, 1);

  const expandAction = request('expand-locker', {
    expectedRevision: 1,
    idempotencyKey: 'action-expand-locker',
  });
  const expandPlan = prepareFacilityProgression({
    state: opened.nextState, definition, request: expandAction, authority,
    dependencyEvidence: evidence, prior: null, limits,
  });
  assert.equal(expandPlan.status, 'Prepared');
  assert.throws(() => applyFacilityProgression({
    state: opened.nextState, definition, request: expandAction, authority,
    dependencyEvidence: evidence, prior: null, plan: expandPlan.plan,
    transactionReceipt: transaction(['hideout']), limits,
  }), HideoutValidationError);
  const expanded = applyFacilityProgression({
    state: opened.nextState, definition, request: expandAction, authority,
    dependencyEvidence: evidence, prior: null, plan: expandPlan.plan,
    transactionReceipt: transaction(), limits,
  });
  assert.equal(expanded.nextState.facilities[1].stageId, 'expanded');
  assert.deepEqual(expanded.receipt.participantReceipts.map(item => item.participantId), ['hideout', 'inventory']);
});

test('replays durable outcomes before current definition, state, and evidence checks', () => {
  const action = request('open-return-point');
  const prepared = prepareFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, limits,
  });
  const result = applyFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, plan: prepared.plan,
    transactionReceipt: transaction(['hideout']), limits,
  });
  const prior = {
    payloadFingerprint: result.receipt.payloadFingerprint,
    status: 'Committed',
    receipt: result.receipt,
  };
  const replay = prepareFacilityProgression({
    state: null, definition: null, request: action, authority,
    dependencyEvidence: null, prior, limits,
  });
  assert.equal(replay.status, 'Replay');
  assert.deepEqual(replay.receipt, result.receipt);
  assert.notEqual(replay.receipt, result.receipt);
  assert.equal(prepareFacilityProgression({
    state: null,
    definition: null,
    request: request('open-return-point', { expectedRevision: 1 }),
    authority,
    dependencyEvidence: null,
    prior,
    limits,
  }).reason, 'IdempotencyPayloadMismatch');
  assert.equal(prepareFacilityProgression({
    state: null, definition: null, request: action, authority,
    dependencyEvidence: null, prior: { ...prior, status: 'Pending', receipt: null }, limits,
  }).status, 'Pending');
});

test('a stale or modified plan cannot advance progression', () => {
  const action = request('open-return-point');
  const prepared = prepareFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, limits,
  });
  const forged = { ...prepared.plan, toStageId: 'closed' };
  assert.equal(applyFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, plan: forged,
    transactionReceipt: transaction(['hideout']), limits,
  }).reason, 'PreparedPlanMismatch');
  assert.throws(() => applyFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, plan: prepared.plan,
    transactionReceipt: { ...transaction(['hideout']), extra: true }, limits,
  }), HideoutValidationError);
});

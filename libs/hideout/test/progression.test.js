import test from 'node:test';
import assert from 'node:assert/strict';
import {
  HideoutValidationError,
  listFacilityUpgradeOptions,
  prepareFacilityProgression,
} from '../src/index.js';
import { authority, createState, definition, evidence, limits, request } from '../support/fixtures.js';

test('prepares progression only with current state and satisfied owned dependencies', () => {
  const current = createState();
  const result = prepareFacilityProgression({
    state: current,
    definition,
    request: request(),
    authority,
    dependencyEvidence: evidence,
    prior: null,
    limits,
  });
  assert.equal(result.status, 'Rejected');
  assert.equal(result.receipt.reason, 'PrerequisitesNotMet');
  assert.equal(result.receipt.stateRevision, 0);
  assert.equal(current.facilities[1].stageId, 'standard');

  const openAction = request('open-return-point', { idempotencyKey: 'action-open-return' });
  const prepared = prepareFacilityProgression({
    state: current,
    definition,
    request: openAction,
    authority,
    dependencyEvidence: evidence,
    prior: null,
    limits,
  });
  assert.equal(prepared.status, 'Prepared');
  assert.equal(prepared.plan.toStageId, 'open');
  assert.equal(current.revision, 0);
  assert.equal(current.facilities[0].stageId, 'closed');
  assert.ok(Object.isFrozen(prepared.plan));
});

test('lists upgrade requirements from authorized snapshots without changing hideout state', () => {
  const current = createState();
  const result = listFacilityUpgradeOptions({
    state: current, definition, authority, dependencyEvidence: evidence, limits,
  });

  assert.equal(result.status, 'Snapshot');
  assert.equal(result.stateRevision, 0);
  assert.equal(result.definitionRevision, definition.revision);
  assert.equal(result.evidenceVersion, evidence.version);
  assert.deepEqual(result.upgrades.map(({ upgradeId, status, reasons }) => ({
    upgradeId, status, reasons,
  })), [
    { upgradeId: 'open-return-point', status: 'Upgradeable', reasons: [] },
    {
      upgradeId: 'expand-locker',
      status: 'Restricted',
      reasons: ['PrerequisiteFacilityStageUnavailable'],
    },
  ]);
  assert.deepEqual(result.upgrades[1].missingFacilityStages, [{
    facilityId: 'return-point', requiredStageId: 'open', currentStageId: 'closed',
  }]);
  assert.ok(Object.isFrozen(result.upgrades[0].reasons));
  assert.equal(current.revision, 0);
  assert.equal(current.facilities[0].stageId, 'closed');

  const delegated = listFacilityUpgradeOptions({
    state: current,
    definition,
    authority: { ...authority, authenticatedActorId: 'delegated-actor' },
    dependencyEvidence: evidence,
    limits,
  });
  assert.equal(delegated.status, 'Snapshot');
});

test('explains missing owned grants and commitments after facility prerequisites are met', () => {
  const current = createState();
  const state = {
    ...current,
    revision: 1,
    facilities: [
      { facilityId: 'return-point', stageId: 'open' },
      { facilityId: 'locker', stageId: 'standard' },
    ],
  };
  const result = listFacilityUpgradeOptions({
    state,
    definition,
    authority,
    dependencyEvidence: { ...evidence, grantRefs: [], commitmentRefs: [] },
    limits,
  });
  const locker = result.upgrades.find(item => item.upgradeId === 'expand-locker');
  assert.equal(locker.status, 'Restricted');
  assert.deepEqual(locker.reasons, ['GrantUnavailable', 'CommitmentUnavailable']);
  assert.deepEqual(locker.missingGrantRefs, ['grant-record']);
  assert.deepEqual(locker.missingCommitmentRefs, ['inventory-commitment']);

  const satisfied = listFacilityUpgradeOptions({
    state,
    definition,
    authority,
    dependencyEvidence: evidence,
    limits,
  });
  assert.equal(satisfied.upgrades.find(item => item.upgradeId === 'expand-locker').status, 'Upgradeable');
});

test('does not disclose upgrade options without authority and rejects malformed evidence', () => {
  const unauthorized = listFacilityUpgradeOptions({
    state: null,
    definition: null,
    authority: { ...authority, canManage: false },
    dependencyEvidence: null,
    limits,
  });
  assert.deepEqual(unauthorized, { status: 'Rejected', reason: 'Unauthorized' });

  const outOfScope = listFacilityUpgradeOptions({
    state: createState(),
    definition,
    authority: { ...authority, hideoutId: 'other-hideout' },
    dependencyEvidence: evidence,
    limits,
  });
  assert.deepEqual(outOfScope, { status: 'Rejected', reason: 'Unauthorized' });

  assert.throws(() => listFacilityUpgradeOptions({
    state: createState(),
    definition,
    authority,
    dependencyEvidence: { ...evidence, grantRefs: ['duplicate', 'duplicate'] },
    limits,
  }), HideoutValidationError);
  assert.throws(() => listFacilityUpgradeOptions({
    state: createState(),
    definition,
    authority,
    dependencyEvidence: evidence,
    limits,
    mutate: true,
  }), HideoutValidationError);
});

test('fails closed for unauthorized, stale, changed, and malformed inputs', () => {
  const action = request();
  const args = {
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, limits,
  };
  assert.equal(prepareFacilityProgression({
    ...args, authority: { ...authority, authenticatedActorId: 'intruder' },
  }).reason, 'Unauthorized');
  assert.equal(prepareFacilityProgression({
    ...args, request: { ...action, expectedRevision: 1 },
  }).receipt.reason, 'StateVersionChanged');
  assert.equal(prepareFacilityProgression({
    ...args, request: { ...action, authorizationVersion: 3 },
  }).reason, 'Unauthorized');
  assert.equal(prepareFacilityProgression({
    ...args, dependencyEvidence: { ...evidence, version: 8 },
  }).receipt.reason, 'DependencyEvidenceChanged');

  for (const mutate of [
    value => { value.request.untrusted = true; },
    value => { value.request.idempotencyKey = ' '; },
    value => { value.request.schemaVersion = 2; },
    value => { value.dependencyEvidence.grantRefs = ['grant-record', 'grant-record']; },
    value => { value.state.facilities[0].stageId = 'forged'; },
    value => { value.prior = undefined; },
  ]) {
    const invalid = structuredClone(args);
    mutate(invalid);
    assert.throws(() => prepareFacilityProgression(invalid), HideoutValidationError);
  }
  const sparseRequest = request();
  sparseRequest.grantRefs = [];
  sparseRequest.grantRefs.length = 1;
  assert.throws(() => prepareFacilityProgression({
    state: createState(), definition, request: sparseRequest, authority,
    dependencyEvidence: evidence, prior: null, limits,
  }), HideoutValidationError);
});

test('operation lookup validates durable receipts and rejects mismatched payloads', () => {
  const action = request('open-return-point');
  const plan = prepareFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, limits,
  }).plan;
  assert.throws(() => prepareFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence,
    prior: { payloadFingerprint: plan.payloadFingerprint, status: 'Rejected', receipt: {} },
    limits,
  }), HideoutValidationError);
  assert.equal(prepareFacilityProgression({
    state: null,
    definition: null,
    request: request('open-return-point', { expectedRevision: 1 }),
    authority,
    dependencyEvidence: null,
    prior: { payloadFingerprint: plan.payloadFingerprint, status: 'Pending', receipt: null },
    limits,
  }).reason, 'IdempotencyPayloadMismatch');
});

test('records and replays a rejected progression decision without changing state', () => {
  const action = request();
  const result = prepareFacilityProgression({
    state: createState(), definition, request: action, authority,
    dependencyEvidence: evidence, prior: null, limits,
  });
  assert.equal(result.status, 'Rejected');
  assert.equal(result.receipt.reason, 'PrerequisitesNotMet');
  assert.equal(result.receipt.stateRevision, 0);
  const replay = prepareFacilityProgression({
    state: null,
    definition: null,
    request: action,
    authority,
    dependencyEvidence: null,
    prior: {
      payloadFingerprint: result.receipt.payloadFingerprint,
      status: 'Rejected',
      receipt: result.receipt,
    },
    limits,
  });
  assert.equal(replay.status, 'Replay');
  assert.deepEqual(replay.receipt, result.receipt);
});

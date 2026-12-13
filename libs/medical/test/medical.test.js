import test from 'node:test';
import assert from 'node:assert/strict';
import {
  MEDICAL_SCHEMA_VERSION,
  MedicalValidationError,
  UnsupportedMedicalSchemaVersionError,
  completeTreatment,
  createMedicalState,
  finalizeMedicalState,
  getMedicalView,
  interruptTreatment,
  recordCombatResult,
  startTreatment,
} from '../src/index.js';

const injuryDefinitions = {
  'test-injury': {
    definitionId: 'test-injury',
    version: 'test-v1',
    presentationKey: 'medical.test.injury',
  },
};

const treatmentDefinitions = {
  'test-treatment': {
    treatmentId: 'test-treatment',
    version: 'test-v1',
    durationMs: 500,
    eligibleInjuryDefinitionIds: ['test-injury'],
    completionEffect: 'ResolveInjury',
    resourceMode: 'InventoryReservation',
  },
  'test-no-inventory-treatment': {
    treatmentId: 'test-no-inventory-treatment',
    version: 'test-v1',
    durationMs: 0,
    eligibleInjuryDefinitionIds: ['test-injury'],
    completionEffect: 'ResolveInjury',
    resourceMode: 'NoInventory',
  },
};

const policies = {
  version: 'test-policy-v1',
  classifyCombatResult: () => 'test-injury',
  canStartTreatment: () => true,
  verifyInventoryReservation: ({ receipt }) => receipt.verified === true,
  verifyInventoryCommit: ({ receipt, reservation }) =>
    receipt.verified === true && receipt.reservationId === reservation.reservationId,
  authorizeNoInventoryTreatment: () => true,
  canCompleteTreatment: () => true,
};

const config = { injuryDefinitions, treatmentDefinitions, policies };

function state() {
  return createMedicalState({ raidInstanceId: 'raid-test', participantId: 'player-test' });
}

function activeContext(serverSequence, overrides = {}) {
  return {
    serverAuthorized: true,
    raidInstanceId: 'raid-test',
    participantId: 'player-test',
    raidStatus: 'Active',
    participantStatus: 'InRaid',
    combatStatus: 'Active',
    serverSequence,
    ...overrides,
  };
}

function combatResult(overrides = {}) {
  return {
    accepted: true,
    transactionId: 'combat-tx-1',
    actionId: 'action-1',
    attackerId: 'guard-test',
    targetId: 'player-test',
    damage: 2,
    priorHealth: 10,
    resultingHealth: 8,
    eliminated: false,
    sequence: 1,
    schemaVersion: 1,
    ...overrides,
  };
}

function addInjury(current = state(), overrides = {}) {
  return recordCombatResult(current, {
    operationId: 'combat:combat-tx-1',
    expectedRevision: current.revision,
    policyVersion: policies.version,
    combatResult: combatResult(),
    ...overrides,
  }, activeContext(current.lastServerSequence + 1), config);
}

function beginTreatment(current, treatmentId = 'test-treatment') {
  const injuryId = Object.keys(current.injuries)[0];
  return startTreatment(current, {
    operationId: 'medical-start-1',
    actionId: 'medical-action-1',
    injuryId,
    treatmentId,
    treatmentVersion: 'test-v1',
    expectedRevision: current.revision,
    now: 100,
    inventoryReservation: treatmentId === 'test-treatment'
      ? { reservationId: 'reservation-1', verified: true }
      : null,
  }, activeContext(current.lastServerSequence + 1), config);
}

test('requires a supported schema version and keeps state scoped to a raid participant', () => {
  assert.throws(() => createMedicalState({
    raidInstanceId: 'raid-test',
    participantId: 'player-test',
    schemaVersion: 7,
  }), UnsupportedMedicalSchemaVersionError);
  const medical = state();
  assert.equal(medical.schemaVersion, MEDICAL_SCHEMA_VERSION);
  assert.equal(medical.terminalStatus, null);
  assert.deepEqual(medical.injuries, {});
});

test('records only classified accepted nonlethal Combat events, immutably and idempotently', () => {
  const initial = state();
  const request = {
    operationId: 'combat:combat-tx-1',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult(),
  };
  const first = recordCombatResult(initial, request, activeContext(1), config);
  const retry = recordCombatResult(first.state, request, activeContext(1), config);

  assert.equal(first.result.accepted, true);
  assert.equal(first.result.event.eventType, 'InjuryRecorded');
  assert.equal(first.result, retry.result);
  assert.equal(first.state.revision, 1);
  assert.equal(Object.values(first.state.injuries)[0].status, 'Injured');
  assert.equal('health' in first.state, false);
  assert.equal('health' in Object.values(first.state.injuries)[0], false);
  assert.ok(Object.isFrozen(first.state));
  assert.ok(Object.isFrozen(first.state.injuries));
});

test('fails closed for unauthorized, mismatched, lethal, and unclassified hit claims', () => {
  const initial = state();
  const unauthorized = recordCombatResult(initial, {
    operationId: 'unauthorized-hit',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult(),
  }, activeContext(1, { serverAuthorized: false }), config);
  assert.equal(unauthorized.result.reason, 'Unauthorized');
  assert.equal(unauthorized.state, initial);

  const lethal = recordCombatResult(initial, {
    operationId: 'lethal-hit',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult({ resultingHealth: 0, eliminated: true, sequence: 2 }),
  }, activeContext(2), config);
  assert.equal(lethal.result.reason, 'CombatTerminal');
  assert.equal(lethal.state, initial);

  const noInjuryConfig = {
    ...config,
    policies: { ...policies, classifyCombatResult: () => null },
  };
  const noInjury = recordCombatResult(initial, {
    operationId: 'non-injury-hit',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult({ transactionId: 'combat-tx-2' }),
  }, activeContext(1), noInjuryConfig);
  assert.equal(noInjury.result.event.outcome, 'NoInjury');
  assert.equal(Object.keys(noInjury.state.injuries).length, 0);
});

test('rejects duplicate source events, stale revisions, and idempotency payload conflicts', () => {
  const first = addInjury();
  const duplicateSource = recordCombatResult(first.state, {
    operationId: 'second-operation-for-same-hit',
    expectedRevision: first.state.revision,
    policyVersion: policies.version,
    combatResult: combatResult(),
  }, activeContext(2), config);
  assert.equal(duplicateSource.result.reason, 'CombatEventAlreadyProcessed');
  assert.equal(duplicateSource.state, first.state);

  const stale = recordCombatResult(first.state, {
    operationId: 'stale-operation',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult({ transactionId: 'combat-tx-2', sequence: 2 }),
  }, activeContext(2), config);
  assert.equal(stale.result.reason, 'RevisionMismatch');

  const staleServerSequence = recordCombatResult(first.state, {
    operationId: 'stale-server-sequence',
    expectedRevision: first.state.revision,
    policyVersion: policies.version,
    combatResult: combatResult({ transactionId: 'combat-tx-2', sequence: 2 }),
  }, activeContext(first.state.lastServerSequence), config);
  assert.equal(staleServerSequence.result.reason, 'StaleServerSequence');
  assert.equal(staleServerSequence.state, first.state);

  const conflict = recordCombatResult(first.state, {
    operationId: 'combat:combat-tx-1',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult({ damage: 3 }),
  }, activeContext(1), config);
  assert.equal(conflict.result.reason, 'IdempotencyPayloadMismatch');
});

test('requires a catalogued injury and an explicitly configured treatment definition', () => {
  const initial = state();
  const missingDefinition = recordCombatResult(initial, {
    operationId: 'unknown-definition-hit',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: combatResult({ transactionId: 'combat-tx-3' }),
  }, activeContext(1), {
    ...config,
    injuryDefinitions: {},
  });
  assert.equal(missingDefinition.result.reason, 'InjuryDefinitionUnavailable');
  assert.equal(missingDefinition.state, initial);

  const injured = addInjury().state;
  const start = startTreatment(injured, {
    operationId: 'unknown-treatment',
    actionId: 'unknown-action',
    injuryId: Object.keys(injured.injuries)[0],
    treatmentId: 'unconfigured-treatment',
    treatmentVersion: 'test-v1',
    expectedRevision: injured.revision,
    now: 100,
    inventoryReservation: {},
  }, activeContext(2), config);
  assert.equal(start.result.reason, 'TreatmentDefinitionUnavailable');
  assert.equal(start.state, injured);
});

test('requires inventory reservation and commit verification before resolving an injury', () => {
  const injured = addInjury().state;
  const started = beginTreatment(injured);
  assert.equal(started.result.accepted, true);
  assert.equal(started.result.event.eventType, 'TreatmentStarted');
  const startRetry = startTreatment(started.state, {
    operationId: 'medical-start-1',
    actionId: 'medical-action-1',
    injuryId: Object.keys(injured.injuries)[0],
    treatmentId: 'test-treatment',
    treatmentVersion: 'test-v1',
    expectedRevision: injured.revision,
    now: 100,
    inventoryReservation: { reservationId: 'reservation-1', verified: true },
  }, activeContext(2), config);
  assert.equal(startRetry.result, started.result);

  const notReady = completeTreatment(started.state, {
    operationId: 'medical-complete-1',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 599,
    inventoryCommit: { reservationId: 'reservation-1', verified: true },
  }, activeContext(3), config);
  assert.equal(notReady.result.reason, 'TreatmentNotReady');
  assert.equal(notReady.state, started.state);

  const invalidReceipt = completeTreatment(started.state, {
    operationId: 'medical-complete-1',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 600,
    inventoryCommit: { reservationId: 'other-reservation', verified: true },
  }, activeContext(3), config);
  assert.equal(invalidReceipt.result.reason, 'ResourceAuthorizationFailed');
  assert.equal(invalidReceipt.state, started.state);

  const completed = completeTreatment(started.state, {
    operationId: 'medical-complete-1',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 600,
    inventoryCommit: { reservationId: 'reservation-1', verified: true },
  }, activeContext(3), config);
  assert.equal(completed.result.event.eventType, 'TreatmentCompleted');
  assert.equal(completed.state.injuries[Object.keys(injured.injuries)[0]].status, 'Resolved');
  assert.equal(completed.state.treatments['medical-action-1'].status, 'Completed');
  assert.equal(completed.state.treatments['medical-action-1'].completedAt, 600);
  const completionRetry = completeTreatment(completed.state, {
    operationId: 'medical-complete-1',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 600,
    inventoryCommit: { reservationId: 'reservation-1', verified: true },
  }, activeContext(3), config);
  assert.equal(completionRetry.result, completed.result);
});

test('requires explicit authorization for treatments configured without inventory', () => {
  const injured = addInjury().state;
  const started = beginTreatment(injured, 'test-no-inventory-treatment');
  assert.equal(started.result.accepted, true);
  assert.equal(started.state.treatments['medical-action-1'].resourceMode, 'NoInventory');

  const noAuthorization = completeTreatment(started.state, {
    operationId: 'medical-complete-no-cost',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 100,
    inventoryCommit: null,
  }, activeContext(3), {
    ...config,
    policies: {
      ...policies,
      authorizeNoInventoryTreatment: () => false,
    },
  });
  assert.equal(noAuthorization.result.reason, 'ResourceAuthorizationFailed');
  assert.equal(noAuthorization.state, started.state);

  const completed = completeTreatment(started.state, {
    operationId: 'medical-complete-no-cost',
    actionId: 'medical-action-1',
    expectedRevision: started.state.revision,
    now: 100,
    inventoryCommit: null,
  }, activeContext(3), config);
  assert.equal(completed.result.accepted, true);
  assert.equal(completed.state.injuries[Object.keys(injured.injuries)[0]].status, 'Resolved');
});

test('supports explicit interruption without changing injury state', () => {
  const started = beginTreatment(addInjury().state);
  const interrupted = interruptTreatment(started.state, {
    operationId: 'medical-interrupt-1',
    actionId: 'medical-action-1',
    causeEventId: 'movement-event-1',
    reasonCode: 'Movement',
    expectedRevision: started.state.revision,
  }, activeContext(3));
  assert.equal(interrupted.result.event.eventType, 'TreatmentInterrupted');
  assert.equal(interrupted.state.treatments['medical-action-1'].status, 'Interrupted');
  assert.equal(interrupted.state.injuries[Object.keys(started.state.injuries)[0]].status, 'Injured');
});

test('raid terminal state interrupts active treatment and cannot be reversed', () => {
  const started = beginTreatment(addInjury().state);
  const finalized = finalizeMedicalState(started.state, {
    operationId: 'raid-terminal-1',
    terminalStatus: 'Eliminated',
    expectedRevision: started.state.revision,
  }, {
    serverAuthorized: true,
    raidInstanceId: 'raid-test',
    participantId: 'player-test',
    serverSequence: 3,
  });
  assert.equal(finalized.state.terminalStatus, 'Eliminated');
  assert.equal(finalized.state.treatments['medical-action-1'].status, 'Interrupted');
  assert.equal(finalized.state.injuries[Object.keys(started.state.injuries)[0]].status, 'Injured');

  const later = startTreatment(finalized.state, {
    operationId: 'medical-start-after-terminal',
    actionId: 'medical-action-after-terminal',
    injuryId: Object.keys(finalized.state.injuries)[0],
    treatmentId: 'test-treatment',
    treatmentVersion: 'test-v1',
    expectedRevision: finalized.state.revision,
    now: 700,
    inventoryReservation: { reservationId: 'reservation-after-terminal', verified: true },
  }, activeContext(finalized.state.lastServerSequence + 1), config);
  assert.equal(later.result.reason, 'MedicalStateTerminal');
  assert.equal(later.state, finalized.state);
});

test('medical view is a presentation projection and malformed records are rejected', () => {
  const injured = addInjury().state;
  const view = getMedicalView(injured);
  assert.equal(view.injuries.length, 1);
  assert.equal('sourceCombatTransactionId' in view.injuries[0], false);
  assert.equal('operations' in view, false);
  assert.ok(Object.isFrozen(view));

  assert.throws(() => recordCombatResult(state(), {
    operationId: 'bad-request',
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: { ...combatResult(), clientHealth: 1 },
  }, activeContext(1), config), MedicalValidationError);
});

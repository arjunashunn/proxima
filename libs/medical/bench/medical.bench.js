import { performance } from 'node:perf_hooks';
import { createMedicalState, recordCombatResult } from '../src/index.js';

const iterations = Number(process.env.MEDICAL_BENCH_ITERATIONS ?? 10000);
if (!Number.isSafeInteger(iterations) || iterations < 1) {
  throw new RangeError('MEDICAL_BENCH_ITERATIONS must be a positive safe integer');
}

const policies = {
  version: 'benchmark-fixture-v1',
  classifyCombatResult: () => 'benchmark-injury',
};
const config = {
  injuryDefinitions: {
    'benchmark-injury': {
      definitionId: 'benchmark-injury',
      version: 'benchmark-v1',
      presentationKey: 'medical.benchmark.injury',
    },
  },
  policies,
};
const startedAt = performance.now();

for (let index = 0; index < iterations; index += 1) {
  const state = createMedicalState({ raidInstanceId: 'benchmark-raid', participantId: `participant-${index}` });
  recordCombatResult(state, {
    operationId: `combat:transaction-${index}`,
    expectedRevision: 0,
    policyVersion: policies.version,
    combatResult: {
      accepted: true,
      transactionId: `transaction-${index}`,
      actionId: `action-${index}`,
      attackerId: 'benchmark-attacker',
      targetId: `participant-${index}`,
      damage: 1,
      priorHealth: 10,
      resultingHealth: 9,
      eliminated: false,
      sequence: 1,
      schemaVersion: 1,
    },
  }, {
    serverAuthorized: true,
    raidInstanceId: 'benchmark-raid',
    participantId: `participant-${index}`,
    raidStatus: 'Active',
    participantStatus: 'InRaid',
    combatStatus: 'Active',
    serverSequence: 1,
  }, config);
}

const durationMs = performance.now() - startedAt;
console.log(JSON.stringify({
  benchmark: 'recordCombatResult',
  fixture: true,
  iterations,
  durationMs,
  operationsPerSecond: Math.round(iterations / (durationMs / 1000)),
}));

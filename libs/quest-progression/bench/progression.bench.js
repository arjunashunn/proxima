import { performance } from 'node:perf_hooks';
import {
  acceptQuestGoal,
  createQuestCatalog,
  createQuestProgressState,
  getQuestProgressView,
  recordQuestEvidence,
} from '../src/index.js';

const iterations = Number(process.env.QUEST_BENCH_ITERATIONS ?? 10000);
if (!Number.isSafeInteger(iterations) || iterations <= 0) {
  throw new RangeError('QUEST_BENCH_ITERATIONS must be a positive safe integer');
}

const catalog = createQuestCatalog({
  projects: [{
    projectId: 'bench-project',
    version: 1,
    prerequisiteProjectIds: [],
    requiredGoalGroups: [['bench-goal']],
  }],
  goals: [{
    goalId: 'bench-goal',
    projectId: 'bench-project',
    version: 1,
    prerequisiteGoalIds: [],
    objectives: [{
      objectiveId: 'bench-objective',
      eventTypes: ['BenchEvidence'],
      requiredCount: iterations + 1,
      persistenceRule: 'immediate',
      uniqueBy: 'sourceEventId',
    }],
    completionGroups: [['bench-objective']],
  }],
});
const policy = {
  authorize: () => true,
  verifyServerEvidence: () => true,
  verifyRaidResult: () => true,
  verifyEntitlementReceipt: () => true,
};
const accepted = acceptQuestGoal(
  createQuestProgressState({ subjectId: 'bench-subject', scopeId: 'bench-scope' }),
  { goalId: 'bench-goal', goalVersion: 1, acceptanceId: 'bench-acceptance', idempotencyKey: 'bench-accept' },
  catalog,
  policy,
);
const startedAt = performance.now();
for (let index = 0; index < iterations; index += 1) {
  const state = recordQuestEvidence(accepted.state, {
    goalId: 'bench-goal',
    idempotencyKey: `bench-event-${index}`,
    evidence: {
      sourceEventId: `bench-event-${index}`,
      contributionId: `bench-contribution-${index}`,
      raidInstanceId: 'bench-raid',
      participantId: 'bench-subject',
      subjectId: 'bench-subject',
      scopeId: 'bench-scope',
      eventType: 'BenchEvidence',
      serverSequence: index + 1,
    },
  }, catalog, policy).state;
  getQuestProgressView(state, catalog);
}
const elapsedMs = performance.now() - startedAt;
console.log(JSON.stringify({
  benchmark: 'in-memory evidence transition and progress view',
  iterations,
  elapsedMs: Number(elapsedMs.toFixed(2)),
  operationsPerSecond: Math.round(iterations * 1000 / elapsedMs),
  note: 'Local microbenchmark only; not a production capacity or latency claim.',
}));

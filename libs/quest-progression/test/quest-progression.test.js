import test from 'node:test';
import assert from 'node:assert/strict';
import {
  UnsupportedQuestSchemaVersionError,
  acceptQuestGoal,
  abandonQuestGoal,
  applyQuestEntitlementReceipt,
  applyQuestRaidResult,
  createQuestCatalog,
  createQuestProgressState,
  getQuestProgressView,
  recordQuestEvidence,
  resolveQuestReconciliation,
} from '../src/index.js';

const policy = Object.freeze({
  authorize: () => true,
  verifyServerEvidence: () => true,
  verifyRaidResult: () => true,
  verifyEntitlementReceipt: () => true,
});

function catalog({
  objective = {},
  goal = {},
  project = {},
  goals = null,
  projects = null,
} = {}) {
  const defaultGoal = {
    goalId: 'goal-survey',
    projectId: 'project-fieldwork',
    version: 1,
    prerequisiteGoalIds: [],
    objectives: [{
      objectiveId: 'survey',
      eventTypes: ['SurveyConfirmed'],
      requiredCount: 1,
      persistenceRule: 'immediate',
      uniqueBy: 'sourceEventId',
      ...objective,
    }],
    completionGroups: [['survey']],
    entitlementRefs: [],
    ...goal,
  };
  const defaultProject = {
    projectId: 'project-fieldwork',
    version: 1,
    prerequisiteProjectIds: [],
    requiredGoalGroups: [['goal-survey']],
    ...project,
  };
  return createQuestCatalog({
    projects: projects ?? [defaultProject],
    goals: goals ?? [defaultGoal],
  });
}

function initialState() {
  return createQuestProgressState({ subjectId: 'player-1', scopeId: 'character-1' });
}

function accept(state, questCatalog, id = 'accept-1') {
  return acceptQuestGoal(state, {
    goalId: 'goal-survey',
    goalVersion: 1,
    acceptanceId: id,
    idempotencyKey: `key-${id}`,
    context: { actor: 'trusted-adapter' },
  }, questCatalog, policy);
}

function evidence(sourceEventId, overrides = {}) {
  return {
    sourceEventId,
    contributionId: `contribution-${sourceEventId}`,
    raidInstanceId: 'raid-1',
    participantId: 'player-1',
    subjectId: 'player-1',
    scopeId: 'character-1',
    eventType: 'SurveyConfirmed',
    serverSequence: 1,
    ...overrides,
  };
}

test('catalog rejects unsupported schemas, unbounded structures and cyclic prerequisites', () => {
  assert.throws(() => createQuestCatalog({ schemaVersion: 2, projects: [], goals: [] }), UnsupportedQuestSchemaVersionError);
  assert.throws(() => catalog({ objective: { requiredCount: 0 } }), /positive safe integer/);
  assert.throws(() => catalog({ goals: [{
    goalId: 'goal-survey',
    projectId: 'project-fieldwork',
    version: 1,
    prerequisiteGoalIds: ['goal-survey'],
    objectives: [{ objectiveId: 'survey', eventTypes: ['SurveyConfirmed'], requiredCount: 1, persistenceRule: 'immediate', uniqueBy: 'sourceEventId' }],
    completionGroups: [['survey']],
  }] }), /cannot depend on itself/);
  assert.throws(() => catalog({ goal: { goalId: '__proto__' } }), /reserved identifier/);
});

test('acceptance is authorized, version-pinned, idempotent and immutable', () => {
  const questCatalog = catalog();
  const state = initialState();
  assert.throws(() => acceptQuestGoal(state, {
    goalId: 'goal-survey', goalVersion: 1, acceptanceId: 'a', idempotencyKey: 'k',
  }, questCatalog, {}), /authorize/);

  const denied = acceptQuestGoal(state, {
    goalId: 'goal-survey', goalVersion: 1, acceptanceId: 'a', idempotencyKey: 'denied', context: {},
  }, questCatalog, { ...policy, authorize: () => false });
  assert.equal(denied.receipt.reason, 'Unauthorized');
  assert.equal(denied.state, state);

  const accepted = accept(state, questCatalog);
  const retry = accept(accepted.state, questCatalog);
  assert.equal(accepted.receipt.accepted, true);
  assert.equal(retry.receipt, accepted.receipt);
  const conflictingRetry = acceptQuestGoal(accepted.state, {
    goalId: 'goal-survey', goalVersion: 1, acceptanceId: 'different',
    idempotencyKey: 'key-accept-1', context: { actor: 'trusted-adapter' },
  }, questCatalog, policy);
  assert.equal(conflictingRetry.receipt.reason, 'IdempotencyPayloadMismatch');
  assert.ok(Object.isFrozen(accepted.state));
  assert.equal(accepted.state.idempotency['key-accept-1'].payload, undefined);
  assert.equal(accepted.state.idempotency['key-accept-1'].payloadFingerprint.length, 64);
  assert.equal(JSON.stringify(accepted.state).includes('trusted-adapter'), false);
  assert.equal(acceptQuestGoal(accepted.state, {
    goalId: 'goal-survey', goalVersion: 2, acceptanceId: 'new', idempotencyKey: 'version',
  }, questCatalog, policy).receipt.reason, 'DefinitionVersionMismatch');
  assert.equal(acceptQuestGoal(accepted.state, {
    goalId: 'goal-survey', goalVersion: 1, acceptanceId: 'other', idempotencyKey: 'changed',
  }, questCatalog, policy).receipt.reason, 'AlreadyActive');
});

test('server-verified immediate evidence completes once and creates entitlement intent, not a grant', () => {
  const questCatalog = catalog({ goal: { entitlementRefs: ['approved-reward-definition'] } });
  const accepted = accept(initialState(), questCatalog);
  const request = {
    goalId: 'goal-survey',
    evidence: evidence('event-1'),
    idempotencyKey: 'evidence-1',
    context: { service: 'raid' },
  };
  const first = recordQuestEvidence(accepted.state, request, questCatalog, policy);
  const retry = recordQuestEvidence(first.state, request, questCatalog, policy);
  assert.equal(first.receipt, retry.receipt);
  assert.equal(first.receipt.provisional, false);
  assert.equal(first.receipt.accepted, true);
  assert.equal(first.receipt.entitlementIntents.length, 1);
  assert.equal(first.receipt.entitlementIntents[0].status, 'Pending');
  assert.equal(first.receipt.entitlementIntents[0].goalId, 'goal-survey');
  assert.equal(first.receipt.entitlementIntents[0].completionId, first.receipt.completionId);
  assert.equal(getQuestProgressView(first.state, questCatalog).projects['project-fieldwork'], true);

  const duplicate = recordQuestEvidence(first.state, {
    ...request, idempotencyKey: 'evidence-duplicate',
  }, questCatalog, policy);
  assert.equal(duplicate.receipt.reason, 'GoalNotActiveOrDefinitionChanged');
  assert.equal(duplicate.state.goals['goal-survey'].objectives.survey.committedCount, 1);

  const intent = first.receipt.entitlementIntents[0];
  const validReceipt = {
    accepted: true,
    entitlementId: intent.entitlementId,
    receiptRef: 'owning-service-receipt',
    subjectId: 'player-1',
    scopeId: 'character-1',
    completionId: first.receipt.completionId,
    reference: intent.reference,
    idempotencyKey: intent.idempotencyKey,
  };
  const delivered = applyQuestEntitlementReceipt(first.state, {
    goalId: 'goal-survey',
    entitlementReceipt: validReceipt,
    idempotencyKey: 'reward-receipt-1',
  }, questCatalog, policy);
  assert.equal(delivered.receipt.accepted, true);
  assert.equal(delivered.state.goals['goal-survey'].entitlements[intent.entitlementId].status, 'Delivered');

  const mismatched = applyQuestEntitlementReceipt(first.state, {
    goalId: 'goal-survey',
    entitlementReceipt: { ...validReceipt, subjectId: 'another-player' },
    idempotencyKey: 'reward-receipt-2',
  }, questCatalog, policy);
  assert.equal(mismatched.receipt.reason, 'EntitlementReceiptMismatch');
});

test('alternative outcome groups and objective thresholds remain finite', () => {
  const questCatalog = catalog({
    goal: {
      objectives: [
        { objectiveId: 'survey', eventTypes: ['SurveyConfirmed'], requiredCount: 1, persistenceRule: 'immediate', uniqueBy: 'sourceEventId' },
        { objectiveId: 'alternate', eventTypes: ['AlternateConfirmed'], requiredCount: 1, persistenceRule: 'immediate', uniqueBy: 'sourceEventId' },
        { objectiveId: 'final', eventTypes: ['FinalConfirmed'], requiredCount: 1, persistenceRule: 'immediate', uniqueBy: 'sourceEventId' },
      ],
      completionGroups: [['survey', 'alternate'], ['final']],
    },
  });
  const accepted = accept(initialState(), questCatalog);
  const firstRoute = recordQuestEvidence(accepted.state, {
    goalId: 'goal-survey', evidence: evidence('route-1'), idempotencyKey: 'route-1-key',
  }, questCatalog, policy);
  assert.equal(firstRoute.receipt.completionId, null);
  assert.equal(firstRoute.state.goals['goal-survey'].objectives.survey.committedCount, 1);
  const excess = recordQuestEvidence(firstRoute.state, {
    goalId: 'goal-survey', evidence: evidence('route-2'), idempotencyKey: 'route-2-key',
  }, questCatalog, policy);
  assert.equal(excess.receipt.reason, 'ObjectiveAlreadySatisfied');

  const alternative = recordQuestEvidence(firstRoute.state, {
    goalId: 'goal-survey',
    evidence: evidence('alternate-1', { eventType: 'AlternateConfirmed' }),
    idempotencyKey: 'alternate-key',
  }, questCatalog, policy);
  const completed = recordQuestEvidence(alternative.state, {
    goalId: 'goal-survey',
    evidence: evidence('final-1', { eventType: 'FinalConfirmed' }),
    idempotencyKey: 'final-key',
  }, questCatalog, policy);
  assert.ok(completed.receipt.completionId);
});

test('one verified event cannot progress multiple goals without explicit shared-group authorship', () => {
  function sharedCatalog(sharingGroup) {
    return createQuestCatalog({
      projects: [{
        projectId: 'project-fieldwork',
        version: 1,
        prerequisiteProjectIds: [],
        requiredGoalGroups: [['goal-one', 'goal-two']],
      }],
      goals: ['goal-one', 'goal-two'].map(goalId => ({
        goalId,
        projectId: 'project-fieldwork',
        version: 1,
        prerequisiteGoalIds: [],
        objectives: [{
          objectiveId: 'survey',
          eventTypes: ['SurveyConfirmed'],
          requiredCount: 1,
          persistenceRule: 'immediate',
          uniqueBy: 'sourceEventId',
          ...(sharingGroup ? { evidenceSharingGroup: sharingGroup } : {}),
        }],
        completionGroups: [['survey']],
      })),
    });
  }

  function run(questCatalog) {
    let state = initialState();
    for (const [goalId, acceptanceId] of [['goal-one', 'accept-one'], ['goal-two', 'accept-two']]) {
      state = acceptQuestGoal(state, {
        goalId, goalVersion: 1, acceptanceId, idempotencyKey: acceptanceId, context: {},
      }, questCatalog, policy).state;
    }
    const first = recordQuestEvidence(state, {
      goalId: 'goal-one', evidence: evidence('shared-event'), idempotencyKey: 'shared-one',
    }, questCatalog, policy);
    const second = recordQuestEvidence(first.state, {
      goalId: 'goal-two', evidence: evidence('shared-event'), idempotencyKey: 'shared-two',
    }, questCatalog, policy);
    return second;
  }

  assert.equal(run(sharedCatalog(undefined)).receipt.reason, 'EvidenceReuseNotAllowed');
  assert.equal(run(sharedCatalog('authored-shared-outcome')).receipt.accepted, true);
});

test('extract-gated evidence stays provisional until a verified matching extraction result', () => {
  const questCatalog = catalog({ objective: { persistenceRule: 'extract' } });
  const accepted = accept(initialState(), questCatalog);
  const observed = recordQuestEvidence(accepted.state, {
    goalId: 'goal-survey', evidence: evidence('event-extract'), idempotencyKey: 'event-key',
  }, questCatalog, policy);
  assert.equal(observed.receipt.provisional, true);
  assert.equal(observed.receipt.completionId, null);
  assert.equal(observed.state.goals['goal-survey'].objectives.survey.committedCount, 0);

  const raidResult = {
    resultId: 'result-1',
    raidInstanceId: 'raid-1',
    participantId: 'player-1',
    subjectId: 'player-1',
    scopeId: 'character-1',
    outcome: 'Extracted',
    finalizedSequence: 9,
  };
  const committed = applyQuestRaidResult(observed.state, {
    raidResult, idempotencyKey: 'raid-result-key',
  }, questCatalog, policy);
  const retry = applyQuestRaidResult(committed.state, {
    raidResult, idempotencyKey: 'raid-result-key',
  }, questCatalog, policy);
  assert.equal(committed.receipt.completionIds.length, 1);
  assert.equal(retry.receipt, committed.receipt);
  assert.equal(committed.state.goals['goal-survey'].status, 'Completed');
  assert.equal(committed.state.goals['goal-survey'].objectives.survey.committedCount, 1);

  const conflicting = applyQuestRaidResult(committed.state, {
    raidResult: { ...raidResult, resultId: 'different' },
    idempotencyKey: 'conflicting-result-key',
  }, questCatalog, policy);
  assert.equal(conflicting.receipt.reason, 'RaidResultConflict');
});

test('non-extracted outcomes retain evidence for reconciliation without granting progress', () => {
  const questCatalog = catalog({ objective: { persistenceRule: 'extract' } });
  const accepted = accept(initialState(), questCatalog);
  const observed = recordQuestEvidence(accepted.state, {
    goalId: 'goal-survey', evidence: evidence('event-lost'), idempotencyKey: 'event-lost-key',
  }, questCatalog, policy);
  const result = applyQuestRaidResult(observed.state, {
    raidResult: {
      resultId: 'result-lost', raidInstanceId: 'raid-1', participantId: 'player-1',
      subjectId: 'player-1', scopeId: 'character-1', outcome: 'Eliminated', finalizedSequence: 10,
    },
    idempotencyKey: 'result-lost-key',
  }, questCatalog, policy);
  const record = result.state.goals['goal-survey'];
  assert.equal(result.receipt.reason, 'PendingReconciliation');
  assert.equal(record.objectives.survey.committedCount, 0);
  assert.equal(record.reconciliationEvidence.length, 1);
  assert.equal(record.status, 'Active');

  const decision = {
    decisionId: 'owner-resolution-1',
    disposition: 'commit',
    evidenceEventIds: ['event-lost'],
  };
  const untrusted = resolveQuestReconciliation(result.state, {
    goalId: 'goal-survey', decision, idempotencyKey: 'untrusted-resolution',
  }, questCatalog, { ...policy, verifyReconciliationDecision: () => false });
  assert.equal(untrusted.receipt.reason, 'UntrustedReconciliationDecision');
  assert.equal(untrusted.state, result.state);

  const resolved = resolveQuestReconciliation(result.state, {
    goalId: 'goal-survey', decision, idempotencyKey: 'trusted-resolution',
  }, questCatalog, { ...policy, verifyReconciliationDecision: () => true });
  assert.equal(resolved.receipt.accepted, true);
  assert.equal(resolved.state.goals['goal-survey'].status, 'Completed');
  assert.equal(resolved.state.goals['goal-survey'].reconciliationEvidence.length, 0);
});

test('abandon stops new evaluation but preserves committed partial progress for reactivation', () => {
  const questCatalog = catalog({ objective: { requiredCount: 2 } });
  const accepted = accept(initialState(), questCatalog);
  const partial = recordQuestEvidence(accepted.state, {
    goalId: 'goal-survey', evidence: evidence('event-partial'), idempotencyKey: 'partial',
  }, questCatalog, policy);
  const abandoned = abandonQuestGoal(partial.state, {
    goalId: 'goal-survey', idempotencyKey: 'abandon',
  }, questCatalog, policy);
  assert.equal(abandoned.receipt.accepted, true);
  assert.equal(abandoned.state.goals['goal-survey'].objectives.survey.committedCount, 1);
  assert.equal(recordQuestEvidence(abandoned.state, {
    goalId: 'goal-survey', evidence: evidence('event-ignored'), idempotencyKey: 'ignored',
  }, questCatalog, policy).receipt.reason, 'GoalNotActiveOrDefinitionChanged');

  const reactivated = accept(abandoned.state, questCatalog, 'accept-2');
  const completed = recordQuestEvidence(reactivated.state, {
    goalId: 'goal-survey', evidence: evidence('event-second'), idempotencyKey: 'second',
  }, questCatalog, policy);
  assert.ok(completed.receipt.completionId);
  assert.equal(completed.state.goals['goal-survey'].objectives.survey.committedCount, 2);
});

test('unverified evidence and raid outcomes fail closed without mutating state', () => {
  const questCatalog = catalog({ objective: { persistenceRule: 'extract' } });
  const accepted = accept(initialState(), questCatalog);
  const rejected = recordQuestEvidence(accepted.state, {
    goalId: 'goal-survey', evidence: evidence('forged'), idempotencyKey: 'forged',
  }, questCatalog, { ...policy, verifyServerEvidence: () => false });
  assert.equal(rejected.receipt.reason, 'UntrustedEvidence');
  assert.equal(rejected.state, accepted.state);
  const untrustedResult = applyQuestRaidResult(accepted.state, {
    raidResult: {
      resultId: 'forged-result', raidInstanceId: 'raid-1', participantId: 'player-1',
      subjectId: 'player-1', scopeId: 'character-1', outcome: 'Extracted', finalizedSequence: 9,
    },
    idempotencyKey: 'forged-result-key',
  }, questCatalog, { ...policy, verifyRaidResult: () => false });
  assert.equal(untrustedResult.receipt.reason, 'UntrustedRaidResult');
  assert.equal(untrustedResult.state, accepted.state);
});

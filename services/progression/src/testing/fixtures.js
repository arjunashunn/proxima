import { createQuestCatalog } from '../../../../libs/quest-progression/src/index.js';

export const catalog = createQuestCatalog({
  projects: [{
    projectId: 'fixture-project',
    version: 1,
    prerequisiteProjectIds: [],
    requiredGoalGroups: [['fixture-goal'], ['extract-goal']],
  }],
  goals: [
    {
      goalId: 'fixture-goal',
      projectId: 'fixture-project',
      version: 1,
      prerequisiteGoalIds: [],
      objectives: [{
        objectiveId: 'fixture-objective',
        requiredCount: 1,
        eventTypes: ['fixture.event'],
        uniqueBy: 'sourceEventId',
        persistenceRule: 'immediate',
      }],
      completionGroups: [['fixture-objective']],
      entitlementRefs: ['fixture-owner-reference'],
    },
    {
      goalId: 'extract-goal',
      projectId: 'fixture-project',
      version: 1,
      prerequisiteGoalIds: [],
      objectives: [{
        objectiveId: 'extract-objective',
        requiredCount: 1,
        eventTypes: ['fixture.event'],
        uniqueBy: 'sourceEventId',
        persistenceRule: 'extract',
      }],
      completionGroups: [['extract-objective']],
    },
  ],
});

export const principal = Object.freeze({
  id: 'fixture-principal',
  kind: 'fixture-user',
  trusted: true,
  subjectId: 'fixture-subject',
  scopeId: 'fixture-scope',
  permissions: ['quest.progress'],
});

export const authenticator = {
  authenticate(credential) {
    return credential === 'trusted-fixture' ? principal : null;
  },
};

export function makePolicy({ verifyEvent = true, verifyRaid = true, verifyReceipt = true } = {}) {
  return {
    authorize: ({ principal: actor }) => actor?.trusted === true,
    verifyServerEvidence: ({ evidence, principal: actor }) =>
      actor?.trusted === true && verifyEvent && evidence?.sourceEventId === 'verified-event',
    verifyRaidResult: ({ raidResult, principal: actor }) =>
      actor?.trusted === true && verifyRaid && raidResult?.resultId === 'verified-result',
    verifyEntitlementReceipt: ({ receipt, principal: actor }) =>
      actor?.trusted === true && verifyReceipt && receipt?.receiptRef === 'owner-receipt',
    verifyReconciliationDecision: ({ principal: actor }) => actor?.trusted === true,
  };
}

export const acceptedGoalRequest = () => ({
  goalId: 'fixture-goal',
  goalVersion: 1,
  acceptanceId: 'fixture-acceptance',
  idempotencyKey: 'accept-goal-1',
});

export const verifiedEvidence = () => ({
  subjectId: principal.subjectId,
  scopeId: principal.scopeId,
  sourceEventId: 'verified-event',
  contributionId: 'verified-contribution',
  raidInstanceId: 'fixture-raid-instance',
  participantId: 'fixture-participant',
  eventType: 'fixture.event',
  serverSequence: 1,
});

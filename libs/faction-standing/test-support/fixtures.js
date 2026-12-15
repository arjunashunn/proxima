export const target = {
  targetId: 'target:test', identityRef: 'identity:test', scopeRef: 'scope:test',
  approvalStatus: 'approved', contentVersion: 1, status: 'active',
};

export const initial = {
  subjectId: 'subject:test', target, minStanding: -100, maxStanding: 100, initialStanding: 0,
};

export function verified(eventId, overrides = {}) {
  return {
    fact: {
      producerNamespace: 'producer:test', sourceEventId: eventId, sourceVersion: 1,
      sourceType: 'source:test', subjectId: initial.subjectId, targetId: target.targetId,
      outcome: 'success', evidenceRef: `evidence:${eventId}`, occurredAt: '2026-01-01T00:00:00Z',
      finalized: true,
      ...overrides.fact,
    },
    rule: {
      ruleId: 'rule:test', ruleVersion: 1, targetId: target.targetId, targetContentVersion: 1,
      sourceType: 'source:test', effectId: 'effect:test', eligibleOutcomes: ['success'],
      delta: 1, settlementRequirement: 'none', reason: 'Test effect',
      ...overrides.rule,
    },
    target,
    settlement: overrides.settlement ?? { status: 'not_required' },
  };
}

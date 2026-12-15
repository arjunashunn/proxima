import {
  QUEST_SCHEMA_VERSION,
  assertQuestId,
  assertQuestSchemaVersion,
  canonical,
  clone,
  deepFreeze,
  payloadFingerprint,
  recordIdempotency,
  requireQuestPolicy,
} from './common.js';

function authorize(policy, action, state, context) {
  requireQuestPolicy(policy, 'authorize');
  return policy.authorize({ action, subjectId: state.subjectId, scopeId: state.scopeId, context }) === true;
}

function validateState(state) {
  if (!state || state.schemaVersion !== QUEST_SCHEMA_VERSION || !state.subjectId || !state.scopeId
    || !Number.isSafeInteger(state.revision) || state.revision < 0
    || !state.goals || !state.idempotency || !state.appliedRaidResults || !state.evidenceUses) {
    throw new TypeError('Invalid quest progress state');
  }
}

function goalRecord(state, goalId) {
  return state.goals[goalId] ?? {
    status: 'Available',
    goalVersion: null,
    acceptanceId: null,
    objectives: {},
    provisionalEvidence: [],
    reconciliationEvidence: [],
    completionId: null,
    entitlements: {},
  };
}

function isGoalComplete(record, definition) {
  return definition.completionGroups.every(group =>
    group.some(objectiveId => (record.objectives[objectiveId]?.committedCount ?? 0)
      >= definition.objectives.find(objective => objective.objectiveId === objectiveId).requiredCount));
}

function isProjectComplete(state, catalog, projectId) {
  const project = catalog.projects[projectId];
  if (!project) return false;
  return project.prerequisiteProjectIds.every(id => isProjectComplete(state, catalog, id))
    && project.requiredGoalGroups.every(group => group.some(goalId => state.goals[goalId]?.status === 'Completed'));
}

function isGoalAvailable(state, catalog, goal) {
  const record = goalRecord(state, goal.goalId);
  return goal.prerequisiteGoalIds.every(id => state.goals[id]?.status === 'Completed')
    && catalog.projects[goal.projectId].prerequisiteProjectIds.every(id => isProjectComplete(state, catalog, id))
    && record.status !== 'Completed';
}

function transition(state, receipt, payload, key) {
  if (!Number.isSafeInteger(state.revision) || state.revision >= Number.MAX_SAFE_INTEGER) {
    throw new RangeError('Quest progress revision is exhausted');
  }
  const updated = clone(state);
  updated.revision += 1;
  const recorded = recordIdempotency(updated, key, payload, receipt);
  return { state: recorded.state, receipt: recorded.receipt };
}

function replayOrConflict(state, key, payload) {
  const prior = state.idempotency[key];
  if (!prior) return null;
  if (prior.payloadFingerprint !== payloadFingerprint(payload)) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', idempotencyKey: key }) };
  }
  return { state, receipt: prior.receipt };
}

function checkKeyAndPayload(state, request) {
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  return replayOrConflict(state, request.idempotencyKey, request);
}

function appendEntitlementIntents(record, goal, subjectId, scopeId, completionId) {
  const intents = [];
  for (const reference of goal.entitlementRefs ?? []) {
    const entitlementId = canonical([subjectId, scopeId, completionId, reference]);
    record.entitlements[entitlementId] = {
      entitlementId,
      goalId: goal.goalId,
      completionId,
      reference,
      idempotencyKey: canonical(['quest-entitlement', entitlementId]),
      status: 'Pending',
      receiptRef: null,
    };
    intents.push(clone(record.entitlements[entitlementId]));
  }
  return intents;
}

function maybeComplete(record, goal, subjectId, scopeId, revision) {
  if (record.status === 'Completed' || !isGoalComplete(record, goal)) return { completion: null, entitlementIntents: [] };
  record.status = 'Completed';
  record.completionId = canonical([subjectId, scopeId, goal.goalId, goal.version, revision]);
  const entitlementIntents = appendEntitlementIntents(record, goal, subjectId, scopeId, record.completionId);
  return { completion: record.completionId, entitlementIntents };
}

function objectiveProgress(record, objectiveId) {
  return record.objectives[objectiveId] ??= {
    committedCount: 0,
    committedKeys: [],
    provisionalKeys: [],
    seenKeys: [],
  };
}

function addCommittedEvidence(record, objective, evidence) {
  const progress = objectiveProgress(record, objective.objectiveId);
  const uniqueKey = evidence[objective.uniqueBy];
  if (progress.committedKeys.includes(uniqueKey) || progress.committedCount >= objective.requiredCount) return false;
  progress.committedKeys.push(uniqueKey);
  if (!progress.seenKeys.includes(uniqueKey)) progress.seenKeys.push(uniqueKey);
  progress.committedCount += 1;
  return true;
}

export function createQuestProgressState({ subjectId, scopeId, schemaVersion = QUEST_SCHEMA_VERSION } = {}) {
  assertQuestSchemaVersion(schemaVersion);
  assertQuestId(subjectId, 'subjectId');
  assertQuestId(scopeId, 'scopeId');
  return deepFreeze({
    schemaVersion,
    subjectId,
    scopeId,
    revision: 0,
    goals: {},
    idempotency: {},
    appliedRaidResults: {},
    evidenceUses: {},
  });
}

export function getQuestProgressView(state, catalog) {
  validateState(state);
  const goals = {};
  for (const goal of Object.values(catalog.goals)) {
    const record = goalRecord(state, goal.goalId);
    goals[goal.goalId] = deepFreeze({
      status: record.status === 'Available' && !isGoalAvailable(state, catalog, goal) ? 'Locked' : record.status,
      goalVersion: record.goalVersion,
      objectives: clone(record.objectives),
      provisionalEvidenceCount: record.provisionalEvidence.length,
      reconciliationEvidenceCount: record.reconciliationEvidence.length,
      completionId: record.completionId,
      entitlements: clone(record.entitlements),
    });
  }
  const projects = Object.fromEntries(Object.keys(catalog.projects).map(id => [id, isProjectComplete(state, catalog, id)]));
  return deepFreeze({ subjectId: state.subjectId, scopeId: state.scopeId, revision: state.revision, goals, projects });
}

export function acceptQuestGoal(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  const goal = catalog.goals[request.goalId];
  assertQuestId(request.goalId, 'goalId');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  assertQuestId(request.acceptanceId, 'acceptanceId');
  if (!authorize(policy, 'AcceptGoal', state, request.context)) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'Unauthorized', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  if (!goal) return transition(state, { accepted: false, reason: 'UnknownGoal' }, request, request.idempotencyKey);
  if (request.goalVersion !== goal.version) {
    return transition(state, { accepted: false, reason: 'DefinitionVersionMismatch' }, request, request.idempotencyKey);
  }
  if (!isGoalAvailable(state, catalog, goal)) {
    return transition(state, { accepted: false, reason: 'PrerequisitesNotMet' }, request, request.idempotencyKey);
  }
  const current = goalRecord(state, goal.goalId);
  if (current.status === 'Active') {
    return transition(state, { accepted: false, reason: 'AlreadyActive' }, request, request.idempotencyKey);
  }
  const next = clone(state);
  const record = goalRecord(next, goal.goalId);
  record.status = 'Active';
  record.goalVersion = goal.version;
  record.acceptanceId = request.acceptanceId;
  next.goals[goal.goalId] = record;
  return transition(next, { accepted: true, reason: null, goalId: goal.goalId, goalVersion: goal.version }, request, request.idempotencyKey);
}

export function abandonQuestGoal(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  assertQuestId(request.goalId, 'goalId');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  if (!authorize(policy, 'AbandonGoal', state, request.context)) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'Unauthorized', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  const goal = catalog.goals[request.goalId];
  const current = state.goals[request.goalId];
  if (!goal || !current || current.status !== 'Active') {
    return transition(state, { accepted: false, reason: 'GoalNotActive' }, request, request.idempotencyKey);
  }
  const next = clone(state);
  const record = next.goals[request.goalId];
  record.status = 'Available';
  record.acceptanceId = null;
  for (const item of record.provisionalEvidence) {
    const progress = objectiveProgress(record, item.objectiveId);
    progress.provisionalKeys = progress.provisionalKeys.filter(key => key !== item.uniqueKey);
    record.reconciliationEvidence.push({ ...item, reason: 'AbandonedBeforeRaidResult' });
  }
  record.provisionalEvidence = [];
  return transition(next, { accepted: true, reason: null, goalId: request.goalId }, request, request.idempotencyKey);
}

export function recordQuestEvidence(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  requireQuestPolicy(policy, 'verifyServerEvidence');
  const { goalId, evidence } = request;
  assertQuestId(goalId, 'goalId');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  if (!authorize(policy, 'RecordEvidence', state, request.context)
    || policy.verifyServerEvidence({ evidence, subjectId: state.subjectId, scopeId: state.scopeId, context: request.context }) !== true) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'UntrustedEvidence', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  const goal = catalog.goals[goalId];
  const current = state.goals[goalId];
  if (!goal || !current || current.status !== 'Active' || current.goalVersion !== goal.version) {
    return transition(state, { accepted: false, reason: 'GoalNotActiveOrDefinitionChanged' }, request, request.idempotencyKey);
  }
  if (!evidence || evidence.subjectId !== state.subjectId || evidence.scopeId !== state.scopeId) {
    return transition(state, { accepted: false, reason: 'EvidenceSubjectMismatch' }, request, request.idempotencyKey);
  }
  for (const field of ['sourceEventId', 'contributionId', 'raidInstanceId', 'participantId', 'eventType']) {
    assertQuestId(evidence[field], `evidence.${field}`);
  }
  if (!Number.isSafeInteger(evidence.serverSequence) || evidence.serverSequence <= 0) {
    return transition(state, { accepted: false, reason: 'InvalidEvidenceSequence' }, request, request.idempotencyKey);
  }
  const objective = goal.objectives.find(candidate =>
    candidate.eventTypes.includes(evidence.eventType) && (request.objectiveId === undefined || candidate.objectiveId === request.objectiveId));
  if (!objective) return transition(state, { accepted: false, reason: 'EvidenceNotEligible' }, request, request.idempotencyKey);
  const sourceUses = state.evidenceUses[evidence.sourceEventId] ?? [];
  if (sourceUses.some(use => use.goalId === goalId)) {
    return transition(state, { accepted: false, reason: 'DuplicateEvidence' }, request, request.idempotencyKey);
  }
  if (sourceUses.length > 0 && (!objective.evidenceSharingGroup
    || sourceUses.some(use => use.eventType !== evidence.eventType
      || use.evidenceSharingGroup !== objective.evidenceSharingGroup))) {
    return transition(state, { accepted: false, reason: 'EvidenceReuseNotAllowed' }, request, request.idempotencyKey);
  }

  const next = clone(state);
  const record = next.goals[goalId];
  const progress = objectiveProgress(record, objective.objectiveId);
  const uniqueKey = evidence[objective.uniqueBy];
  if (progress.seenKeys.includes(uniqueKey)) {
    return transition(state, { accepted: false, reason: 'DuplicateEvidence' }, request, request.idempotencyKey);
  }
  if (progress.committedCount + progress.provisionalKeys.length >= objective.requiredCount) {
    return transition(state, { accepted: false, reason: 'ObjectiveAlreadySatisfied' }, request, request.idempotencyKey);
  }
  let completed = null;
  let entitlementIntents = [];
  if (objective.persistenceRule === 'extract') {
    progress.seenKeys.push(uniqueKey);
    progress.provisionalKeys.push(uniqueKey);
    record.provisionalEvidence.push({
      evidence: clone(evidence),
      objectiveId: objective.objectiveId,
      uniqueKey,
      acceptanceId: record.acceptanceId,
      sourceIdempotencyKey: request.idempotencyKey,
    });
  } else {
    addCommittedEvidence(record, objective, evidence);
    ({ completion: completed, entitlementIntents } = maybeComplete(record, goal, state.subjectId, state.scopeId, state.revision + 1));
  }
  const receipt = {
    accepted: true,
    reason: null,
    provisional: objective.persistenceRule === 'extract',
    goalId,
    objectiveId: objective.objectiveId,
    completionId: completed,
    entitlementIntents,
  };
  const evidenceUses = next.evidenceUses[evidence.sourceEventId] ??= [];
  evidenceUses.push({
    goalId,
    objectiveId: objective.objectiveId,
    eventType: evidence.eventType,
    evidenceSharingGroup: objective.evidenceSharingGroup ?? null,
  });
  next.goals[goalId] = record;
  return transition(next, receipt, request, request.idempotencyKey);
}

export function applyQuestRaidResult(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  requireQuestPolicy(policy, 'verifyRaidResult');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  const raidResult = request.raidResult;
  if (!authorize(policy, 'ApplyRaidResult', state, request.context)
    || policy.verifyRaidResult({ raidResult, subjectId: state.subjectId, scopeId: state.scopeId, context: request.context }) !== true) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'UntrustedRaidResult', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  if (!raidResult || raidResult.subjectId !== state.subjectId || raidResult.scopeId !== state.scopeId) {
    return transition(state, { accepted: false, reason: 'RaidResultSubjectMismatch' }, request, request.idempotencyKey);
  }
  assertQuestId(raidResult.raidInstanceId, 'raidResult.raidInstanceId');
  assertQuestId(raidResult.participantId, 'raidResult.participantId');
  assertQuestId(raidResult.resultId, 'raidResult.resultId');
  assertQuestId(raidResult.outcome, 'raidResult.outcome');
  if (!Number.isSafeInteger(raidResult.finalizedSequence) || raidResult.finalizedSequence <= 0) {
    return transition(state, { accepted: false, reason: 'InvalidRaidResultSequence' }, request, request.idempotencyKey);
  }
  const raidKey = canonical([raidResult.raidInstanceId, raidResult.participantId]);
  const normalizedResult = {
    resultId: raidResult.resultId,
    raidInstanceId: raidResult.raidInstanceId,
    participantId: raidResult.participantId,
    outcome: raidResult.outcome,
    finalizedSequence: raidResult.finalizedSequence,
    subjectId: raidResult.subjectId,
    scopeId: raidResult.scopeId,
  };
  const priorResult = state.appliedRaidResults[raidKey];
  if (priorResult) {
    if (canonical(priorResult) !== canonical(normalizedResult)) {
      return transition(state, { accepted: false, reason: 'RaidResultConflict' }, request, request.idempotencyKey);
    }
    return transition(state, { accepted: true, reason: 'DuplicateRaidResult', completionIds: [] }, request, request.idempotencyKey);
  }
  const next = clone(state);
  const completionIds = [];
  const entitlementIntents = [];
  let unresolvedEvidence = false;
  for (const [goalId, record] of Object.entries(next.goals)) {
    const goal = catalog.goals[goalId];
    if (!goal || record.status !== 'Active' || record.goalVersion !== goal.version) continue;
    const forRaid = record.provisionalEvidence.filter(item =>
      item.evidence.raidInstanceId === raidResult.raidInstanceId
      && item.evidence.participantId === raidResult.participantId
      && item.acceptanceId === record.acceptanceId);
    if (forRaid.length === 0) continue;
    if (raidResult.outcome !== 'Extracted') {
      record.reconciliationEvidence.push(...forRaid.map(item => ({ ...item, reason: 'NonExtractedOutcomeRequiresPolicy' })));
      record.provisionalEvidence = record.provisionalEvidence.filter(item => !forRaid.includes(item));
      for (const item of forRaid) {
        const progress = objectiveProgress(record, item.objectiveId);
        progress.provisionalKeys = progress.provisionalKeys.filter(key => key !== item.uniqueKey);
      }
      continue;
    }
    for (const item of forRaid) {
      const objective = goal.objectives.find(value => value.objectiveId === item.objectiveId);
      if (!addCommittedEvidence(record, objective, item.evidence)) {
        record.reconciliationEvidence.push({ ...item, reason: 'ObjectiveCapacityConflict' });
        unresolvedEvidence = true;
      }
      const progress = objectiveProgress(record, item.objectiveId);
      progress.provisionalKeys = progress.provisionalKeys.filter(key => key !== item.uniqueKey);
    }
    record.provisionalEvidence = record.provisionalEvidence.filter(item => !forRaid.includes(item));
    const result = maybeComplete(record, goal, state.subjectId, state.scopeId, state.revision + 1);
    if (result.completion) completionIds.push(result.completion);
    entitlementIntents.push(...result.entitlementIntents);
  }
  next.appliedRaidResults[raidKey] = normalizedResult;
  const receipt = {
    accepted: true,
    reason: raidResult.outcome === 'Extracted' && !unresolvedEvidence ? null : 'PendingReconciliation',
    completionIds,
    entitlementIntents,
  };
  return transition(next, receipt, request, request.idempotencyKey);
}

export function resolveQuestReconciliation(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  requireQuestPolicy(policy, 'verifyReconciliationDecision');
  assertQuestId(request.goalId, 'goalId');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  const { decision } = request;
  if (!authorize(policy, 'ResolveQuestReconciliation', state, request.context)
    || policy.verifyReconciliationDecision({
      decision,
      goalId: request.goalId,
      subjectId: state.subjectId,
      scopeId: state.scopeId,
      context: request.context,
    }) !== true) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'UntrustedReconciliationDecision', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  assertQuestId(decision?.decisionId, 'decision.decisionId');
  if (!['commit', 'discard'].includes(decision?.disposition)) {
    return transition(state, { accepted: false, reason: 'InvalidReconciliationDisposition' }, request, request.idempotencyKey);
  }
  if (!Array.isArray(decision.evidenceEventIds) || decision.evidenceEventIds.length === 0) {
    return transition(state, { accepted: false, reason: 'ReconciliationEvidenceRequired' }, request, request.idempotencyKey);
  }
  for (const id of decision.evidenceEventIds) assertQuestId(id, 'decision evidence event id');
  if (new Set(decision.evidenceEventIds).size !== decision.evidenceEventIds.length) {
    return transition(state, { accepted: false, reason: 'DuplicateReconciliationEvidence' }, request, request.idempotencyKey);
  }
  const goal = catalog.goals[request.goalId];
  const current = state.goals[request.goalId];
  const pending = current?.reconciliationEvidence ?? [];
  const evidence = decision.evidenceEventIds.map(eventId =>
    pending.find(item => item.evidence.sourceEventId === eventId));
  if (!goal || evidence.some(item => !item)) {
    return transition(state, { accepted: false, reason: 'UnknownReconciliationEvidence' }, request, request.idempotencyKey);
  }
  if (decision.disposition === 'commit'
    && (current.status !== 'Active' || current.goalVersion !== goal.version
      || evidence.some(item => item.acceptanceId !== current.acceptanceId))) {
    return transition(state, { accepted: false, reason: 'GoalNotActiveForReconciliation' }, request, request.idempotencyKey);
  }

  const next = clone(state);
  const record = next.goals[request.goalId];
  const selectedIds = new Set(decision.evidenceEventIds);
  const selected = record.reconciliationEvidence.filter(item => selectedIds.has(item.evidence.sourceEventId));
  let completionId = null;
  let entitlementIntents = [];
  if (decision.disposition === 'commit') {
    for (const item of selected) {
      const objective = goal.objectives.find(value => value.objectiveId === item.objectiveId);
      if (!objective || !addCommittedEvidence(record, objective, item.evidence)) {
        return transition(state, { accepted: false, reason: 'ReconciliationEvidenceConflict' }, request, request.idempotencyKey);
      }
    }
    ({ completion: completionId, entitlementIntents } =
      maybeComplete(record, goal, state.subjectId, state.scopeId, state.revision + 1));
  }
  for (const item of selected) {
    const progress = objectiveProgress(record, item.objectiveId);
    progress.provisionalKeys = progress.provisionalKeys.filter(key => key !== item.uniqueKey);
  }
  record.reconciliationEvidence = record.reconciliationEvidence.filter(item => !selectedIds.has(item.evidence.sourceEventId));
  const receipt = {
    accepted: true,
    reason: null,
    goalId: request.goalId,
    disposition: decision.disposition,
    resolvedEvidenceEventIds: [...decision.evidenceEventIds],
    completionId,
    entitlementIntents,
  };
  return transition(next, receipt, request, request.idempotencyKey);
}

export function applyQuestEntitlementReceipt(state, request, catalog, policy) {
  validateState(state);
  requireQuestPolicy(policy, 'authorize');
  requireQuestPolicy(policy, 'verifyEntitlementReceipt');
  assertQuestId(request.idempotencyKey, 'idempotencyKey');
  const receipt = request.entitlementReceipt;
  if (!authorize(policy, 'ApplyEntitlementReceipt', state, request.context)
    || policy.verifyEntitlementReceipt({ receipt, subjectId: state.subjectId, scopeId: state.scopeId, context: request.context }) !== true) {
    return { state, receipt: deepFreeze({ accepted: false, reason: 'UntrustedEntitlementReceipt', idempotencyKey: request.idempotencyKey }) };
  }
  const replay = checkKeyAndPayload(state, request);
  if (replay) return replay;
  assertQuestId(request.goalId, 'goalId');
  assertQuestId(receipt?.entitlementId, 'entitlementReceipt.entitlementId');
  assertQuestId(receipt?.receiptRef, 'entitlementReceipt.receiptRef');
  if (receipt.accepted !== true) {
    return transition(state, { accepted: false, reason: 'EntitlementNotAccepted' }, request, request.idempotencyKey);
  }
  const record = state.goals[request.goalId];
  const entitlement = record?.entitlements[receipt.entitlementId];
  if (!catalog.goals[request.goalId] || !entitlement) {
    return transition(state, { accepted: false, reason: 'UnknownEntitlement' }, request, request.idempotencyKey);
  }
  if (receipt.subjectId !== state.subjectId || receipt.scopeId !== state.scopeId
    || receipt.completionId !== record.completionId
    || receipt.reference !== entitlement.reference
    || receipt.idempotencyKey !== entitlement.idempotencyKey) {
    return transition(state, { accepted: false, reason: 'EntitlementReceiptMismatch' }, request, request.idempotencyKey);
  }
  if (entitlement.status === 'Delivered') {
    const sameReceipt = entitlement.receiptRef === receipt.receiptRef;
    return transition(state, { accepted: sameReceipt, reason: sameReceipt ? 'AlreadyDelivered' : 'EntitlementReceiptConflict' }, request, request.idempotencyKey);
  }
  const next = clone(state);
  next.goals[request.goalId].entitlements[receipt.entitlementId].status = 'Delivered';
  next.goals[request.goalId].entitlements[receipt.entitlementId].receiptRef = receipt.receiptRef;
  return transition(next, { accepted: true, reason: null, entitlementId: receipt.entitlementId }, request, request.idempotencyKey);
}

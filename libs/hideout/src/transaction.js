import {
  boundedArray,
  deepFreeze,
  fail,
  fingerprint,
  identifier,
  object,
} from './common.js';
import { validateHideoutDefinition, validateHideoutState } from './definition.js';
import { validateOperationReceipt } from './operations.js';
import { prepareFacilityProgression } from './progression.js';

function sameSet(left, right) {
  return left.length === right.length && left.every((item, index) => item === right[index]);
}

function normalizeTransactionReceipt(input, expectedParticipantIds, limits) {
  object(input, 'transactionReceipt', ['transactionId', 'participants']);
  const transactionId = identifier(input.transactionId, 'transactionId', limits);
  boundedArray(input.participants, 'transaction participants', limits.maxEvidenceRefs);
  const participants = input.participants.map((participant, index) => {
    object(participant, `participants[${index}]`, ['participantId', 'receiptRef']);
    return {
      participantId: identifier(participant.participantId, 'participantId', limits),
      receiptRef: identifier(participant.receiptRef, 'receiptRef', limits),
    };
  }).sort((left, right) => {
    if (left.participantId < right.participantId) return -1;
    if (left.participantId > right.participantId) return 1;
    return 0;
  });
  if (new Set(participants.map(item => item.participantId)).size !== participants.length) {
    fail('transaction participant IDs must be unique');
  }
  if (new Set(participants.map(item => item.receiptRef)).size !== participants.length) {
    fail('transaction participant receipt references must be unique');
  }
  if (!sameSet(participants.map(item => item.participantId), [...expectedParticipantIds].sort())) {
    fail('transaction participant set does not match the upgrade definition');
  }
  return deepFreeze({ transactionId, participants });
}

export function applyFacilityProgression({
  state,
  definition,
  request,
  authority,
  dependencyEvidence,
  prior,
  plan: suppliedPlan,
  transactionReceipt,
  limits,
}) {
  const prepared = prepareFacilityProgression({
    state, definition, request, authority, dependencyEvidence, prior, limits,
  });
  if (prepared.status !== 'Prepared') return prepared;
  if (!suppliedPlan || fingerprint(suppliedPlan) !== fingerprint(prepared.plan)) {
    return deepFreeze({ status: 'Conflict', reason: 'PreparedPlanMismatch' });
  }
  const transaction = normalizeTransactionReceipt(
    transactionReceipt,
    prepared.plan.requiredParticipantIds,
    limits,
  );
  const currentState = validateHideoutState(state, validateHideoutDefinition(definition, limits), limits);
  const nextRevision = currentState.revision + 1;
  if (!Number.isSafeInteger(nextRevision)) fail('hideout state revision is exhausted');
  const nextFacilities = currentState.facilities.map(facility =>
    facility.facilityId === prepared.plan.facilityId
      ? { ...facility, stageId: prepared.plan.toStageId }
      : { ...facility });
  const nextState = deepFreeze({ ...currentState, revision: nextRevision, facilities: nextFacilities });
  const receipt = validateOperationReceipt({
    idempotencyKey: prepared.plan.request.idempotencyKey,
    payloadFingerprint: prepared.plan.payloadFingerprint,
    status: 'Committed',
    reason: null,
    hideoutId: currentState.hideoutId,
    upgradeId: prepared.plan.upgradeId,
    facilityId: prepared.plan.facilityId,
    stateRevision: nextRevision,
    fromStageId: prepared.plan.fromStageId,
    toStageId: prepared.plan.toStageId,
    transactionId: transaction.transactionId,
    participantReceipts: transaction.participants,
  }, limits);
  return deepFreeze({ status: 'Proposed', nextState, receipt });
}

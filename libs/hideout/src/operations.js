import {
  boundedArray,
  deepFreeze,
  fail,
  identifier,
  integer,
  object,
} from './common.js';

export function validateOperationReceipt(receipt, limits) {
  object(receipt, 'operation receipt', [
    'idempotencyKey', 'payloadFingerprint', 'status', 'reason', 'hideoutId',
    'upgradeId', 'facilityId', 'stateRevision', 'fromStageId', 'toStageId',
    'transactionId', 'participantReceipts',
  ]);
  const status = receipt.status;
  if (!['Committed', 'Rejected'].includes(status)) fail('operation receipt has an unsupported status');
  const idempotencyKey = identifier(receipt.idempotencyKey, 'receipt.idempotencyKey', limits);
  const payloadFingerprint = receipt.payloadFingerprint;
  if (typeof payloadFingerprint !== 'string' || !/^[a-f0-9]{64}$/.test(payloadFingerprint)) {
    fail('receipt payloadFingerprint must be a SHA-256 digest');
  }
  const stateRevision = integer(receipt.stateRevision, 'receipt.stateRevision');
  const optionalId = (value, label) => value === null ? null : identifier(value, label, limits);
  boundedArray(receipt.participantReceipts, 'receipt participantReceipts', limits.maxEvidenceRefs);
  if (status === 'Committed' &&
      (receipt.reason !== null || receipt.transactionId === null || receipt.upgradeId === null ||
        receipt.facilityId === null || receipt.fromStageId === null || receipt.toStageId === null ||
        receipt.participantReceipts.length === 0)) {
    fail('committed receipt requires a transaction, progression target, and participant receipts');
  }
  if (status === 'Rejected' && (typeof receipt.reason !== 'string' || receipt.reason.trim().length === 0 ||
      receipt.transactionId !== null || receipt.participantReceipts.length !== 0)) {
    fail('rejected receipt requires a reason and no transaction participants');
  }
  const participantReceipts = receipt.participantReceipts.map((item, index) => {
    object(item, `participantReceipts[${index}]`, ['participantId', 'receiptRef']);
    return {
      participantId: identifier(item.participantId, 'participantId', limits),
      receiptRef: identifier(item.receiptRef, 'receiptRef', limits),
    };
  });
  if (new Set(participantReceipts.map(item => item.participantId)).size !== participantReceipts.length) {
    fail('receipt participant IDs must be unique');
  }
  if (new Set(participantReceipts.map(item => item.receiptRef)).size !== participantReceipts.length) {
    fail('receipt participant references must be unique');
  }
  if (status === 'Committed' && !participantReceipts.some(item => item.participantId === 'hideout')) {
    fail('committed receipt must include the hideout participant');
  }
  return deepFreeze({
    idempotencyKey,
    payloadFingerprint,
    status,
    reason: status === 'Rejected' ? receipt.reason : null,
    hideoutId: optionalId(receipt.hideoutId, 'receipt.hideoutId'),
    upgradeId: optionalId(receipt.upgradeId, 'receipt.upgradeId'),
    facilityId: optionalId(receipt.facilityId, 'receipt.facilityId'),
    stateRevision,
    fromStageId: optionalId(receipt.fromStageId, 'receipt.fromStageId'),
    toStageId: optionalId(receipt.toStageId, 'receipt.toStageId'),
    transactionId: optionalId(receipt.transactionId, 'receipt.transactionId'),
    participantReceipts,
  });
}

export function replayPriorOperation(input, request, requestFingerprint, limits) {
  if (input === null) return null;
  object(input, 'prior operation', ['payloadFingerprint', 'status', 'receipt']);
  if (typeof input.payloadFingerprint !== 'string' || !/^[a-f0-9]{64}$/.test(input.payloadFingerprint)) {
    fail('prior payloadFingerprint must be a SHA-256 digest');
  }
  if (!['Pending', 'Committed', 'Rejected'].includes(input.status)) fail('prior operation has an unsupported status');
  if (input.payloadFingerprint !== requestFingerprint) {
    return deepFreeze({ status: 'Conflict', reason: 'IdempotencyPayloadMismatch' });
  }
  if (input.status === 'Pending') {
    if (input.receipt !== null) fail('pending operation must not have a final receipt');
    return deepFreeze({ status: 'Pending', reason: 'OutcomeUncertain' });
  }
  const receipt = validateOperationReceipt(input.receipt, limits);
  if (receipt.status !== input.status || receipt.idempotencyKey !== request.idempotencyKey ||
      receipt.payloadFingerprint !== requestFingerprint || receipt.hideoutId !== request.hideoutId ||
      receipt.upgradeId !== request.upgradeId) {
    fail('prior receipt does not match its operation');
  }
  if (input.status === 'Committed' &&
      (!Number.isSafeInteger(request.expectedRevision + 1) ||
        receipt.stateRevision !== request.expectedRevision + 1)) {
    fail('committed receipt has an inconsistent resulting state revision');
  }
  return deepFreeze({ status: 'Replay', receipt });
}

export function rejectedProgression(request, payloadFingerprint, reason, stateRevision, upgrade = null, stageId = null) {
  return deepFreeze({
    status: 'Rejected',
    receipt: {
      idempotencyKey: request.idempotencyKey,
      payloadFingerprint,
      status: 'Rejected',
      reason,
      hideoutId: request.hideoutId,
      upgradeId: request.upgradeId,
      facilityId: upgrade?.facilityId ?? null,
      stateRevision,
      fromStageId: stageId,
      toStageId: upgrade?.toStageId ?? null,
      transactionId: null,
      participantReceipts: [],
    },
  });
}

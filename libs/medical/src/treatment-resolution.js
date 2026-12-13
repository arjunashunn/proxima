import { snapshot, fail, id, nonNegativeInteger, object } from './common.js';
import {
  commit,
  lookupTreatmentDefinition,
  prepareActiveOperation,
  replay,
  requirePolicy,
  TERMINAL_STATUSES,
  validateActiveContext,
  validateOperationId,
  validateReceiptValue,
  validateState,
  validateTerminalAuthority,
  validationResult,
} from './internal.js';

export function completeTreatment(state, request, context, config) {
  validateState(state);
  object(request, 'treatment completion request', [
    'operationId', 'actionId', 'expectedRevision', 'now', 'inventoryCommit',
  ]);
  const operationId = validateOperationId(request.operationId);
  id(request.actionId, 'actionId');
  nonNegativeInteger(request.expectedRevision, 'expectedRevision');
  nonNegativeInteger(request.now, 'now');
  requirePolicy(config?.policies, 'canCompleteTreatment');
  const setup = prepareActiveOperation(state, operationId, request, context, config.policies.version);
  if (setup.result) return setup.result;
  request = setup.request;
  context = setup.context;
  const action = state.treatments[request.actionId];
  if (!action || action.status !== 'Treating') {
    return validationResult(state, operationId, 'TreatmentUnavailable', context.serverSequence);
  }
  if (request.now < action.startedAt) return validationResult(state, operationId, 'ServerTimeReversed', context.serverSequence);
  if (request.now < action.completesAt) return validationResult(state, operationId, 'TreatmentNotReady', context.serverSequence);
  const injury = state.injuries[action.injuryId];
  if (!injury || injury.status !== 'Injured') return validationResult(state, operationId, 'InjuryUnavailable', context.serverSequence);
  const treatment = lookupTreatmentDefinition(config.treatmentDefinitions, action.treatmentId, action.treatmentVersion);
  if (!treatment) return validationResult(state, operationId, 'TreatmentDefinitionUnavailable', context.serverSequence);
  if (config.policies.version !== action.policyVersion) {
    return validationResult(state, operationId, 'PolicyVersionMismatch', context.serverSequence);
  }
  if (config.policies.canCompleteTreatment({
    state,
    injury,
    treatment,
    action,
    context,
    now: request.now,
  }) !== true) {
    return validationResult(state, operationId, 'TreatmentCompletionIneligible', context.serverSequence);
  }
  let resourceAuthorized = false;
  const inventoryCommit = request.inventoryCommit === null
    ? null
    : snapshot(request.inventoryCommit);
  if (action.resourceMode === 'InventoryReservation') {
    validateReceiptValue(inventoryCommit, 'inventoryCommit');
    requirePolicy(config.policies, 'verifyInventoryCommit');
    resourceAuthorized = config.policies.verifyInventoryCommit({
      receipt: inventoryCommit,
      reservation: action.inventoryReservation,
      participantId: state.participantId,
      raidInstanceId: state.raidInstanceId,
      operationId,
      actionId: action.actionId,
      treatment,
    }) === true;
  } else {
    if (inventoryCommit !== null) return validationResult(state, operationId, 'UnexpectedInventoryCommit', context.serverSequence);
    requirePolicy(config.policies, 'authorizeNoInventoryTreatment');
    resourceAuthorized = config.policies.authorizeNoInventoryTreatment({
      participantId: state.participantId,
      raidInstanceId: state.raidInstanceId,
      operationId,
      actionId: action.actionId,
      treatment,
    }) === true;
  }
  if (!resourceAuthorized) return validationResult(state, operationId, 'ResourceAuthorizationFailed', context.serverSequence);
  const treatments = {
    ...state.treatments,
    [action.actionId]: {
      ...action,
      status: 'Completed',
      completionReceipt: inventoryCommit,
      completedAt: request.now,
      serverSequence: context.serverSequence,
    },
  };
  const injuries = {
    ...state.injuries,
    [injury.injuryId]: {
      ...injury,
      status: 'Resolved',
      resolvedByTreatmentId: action.actionId,
      resolvedServerSequence: context.serverSequence,
    },
  };
  return commit(
    state,
    operationId,
    setup.payload,
    'TreatmentCompleted',
    { actionId: action.actionId, injuryId: action.injuryId, treatmentId: action.treatmentId },
    context.serverSequence,
    { injuries, treatments },
  );
}

export function interruptTreatment(state, request, context) {
  validateState(state);
  object(request, 'treatment interruption request', [
    'operationId', 'actionId', 'causeEventId', 'reasonCode', 'expectedRevision',
  ]);
  const operationId = validateOperationId(request.operationId);
  id(request.actionId, 'actionId');
  id(request.causeEventId, 'causeEventId');
  id(request.reasonCode, 'reasonCode');
  nonNegativeInteger(request.expectedRevision, 'expectedRevision');
  const authReason = validateActiveContext(state, context);
  if (authReason === 'Unauthorized' || authReason === 'IdentityMismatch') {
    return validationResult(state, operationId, authReason, context.serverSequence);
  }
  const requestSnapshot = snapshot(request);
  const contextSnapshot = snapshot(context);
  const payload = { request: requestSnapshot, context: contextSnapshot };
  const prior = replay(state, operationId, payload);
  if (prior) return prior;
  if (authReason) return validationResult(state, operationId, authReason, context.serverSequence);
  if (request.expectedRevision !== state.revision) {
    return validationResult(state, operationId, 'RevisionMismatch', context.serverSequence);
  }
  const action = state.treatments[request.actionId];
  if (!action || action.status !== 'Treating') {
    return validationResult(state, operationId, 'TreatmentUnavailable', context.serverSequence);
  }
  const treatments = {
    ...state.treatments,
    [action.actionId]: {
      ...action,
      status: 'Interrupted',
      interruptionReason: request.reasonCode,
      interruptionCauseEventId: request.causeEventId,
      serverSequence: context.serverSequence,
    },
  };
  return commit(
    state,
    operationId,
    payload,
    'TreatmentInterrupted',
    { actionId: action.actionId, injuryId: action.injuryId, reasonCode: request.reasonCode },
    context.serverSequence,
    { treatments },
  );
}

export function finalizeMedicalState(state, request, authority) {
  validateState(state);
  object(request, 'medical terminal request', [
    'operationId', 'terminalStatus', 'expectedRevision',
  ]);
  const operationId = validateOperationId(request.operationId);
  if (!TERMINAL_STATUSES.has(request.terminalStatus)) fail('terminalStatus is unsupported');
  nonNegativeInteger(request.expectedRevision, 'expectedRevision');
  const authReason = validateTerminalAuthority(state, authority);
  if (authReason === 'Unauthorized' || authReason === 'IdentityMismatch') {
    return validationResult(state, operationId, authReason, authority.serverSequence);
  }
  const requestSnapshot = snapshot(request);
  const authoritySnapshot = snapshot(authority);
  const payload = { request: requestSnapshot, authority: authoritySnapshot };
  const prior = replay(state, operationId, payload);
  if (prior) return prior;
  if (authReason) return validationResult(state, operationId, authReason, authority.serverSequence);
  if (state.terminalStatus !== null) return validationResult(state, operationId, 'MedicalStateTerminal', authority.serverSequence);
  if (request.expectedRevision !== state.revision) {
    return validationResult(state, operationId, 'RevisionMismatch', authority.serverSequence);
  }
  const treatments = { ...state.treatments };
  const interruptedActionIds = [];
  for (const [actionId, action] of Object.entries(treatments)) {
    if (action.status === 'Treating') {
      treatments[actionId] = {
        ...action,
        status: 'Interrupted',
        interruptionReason: 'RaidTerminal',
        interruptionCauseEventId: operationId,
        serverSequence: authority.serverSequence,
      };
      interruptedActionIds.push(actionId);
    }
  }
  return commit(
    state,
    operationId,
    payload,
    'MedicalStateFinalized',
    { terminalStatus: request.terminalStatus, interruptedActionIds },
    authority.serverSequence,
    { terminalStatus: request.terminalStatus, treatments },
  );
}

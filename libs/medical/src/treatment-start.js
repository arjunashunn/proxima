import { snapshot, id, nonNegativeInteger, object } from './common.js';
import {
  commit,
  lookupTreatmentDefinition,
  prepareActiveOperation,
  requirePolicy,
  validateOperationId,
  validateReceiptValue,
  validateState,
  validationResult,
} from './internal.js';

export function startTreatment(state, request, context, config) {
  validateState(state);
  object(request, 'treatment start request', [
    'operationId', 'actionId', 'injuryId', 'treatmentId', 'treatmentVersion',
    'expectedRevision', 'now', 'inventoryReservation',
  ]);
  const operationId = validateOperationId(request.operationId);
  id(request.actionId, 'actionId');
  id(request.injuryId, 'injuryId');
  id(request.treatmentId, 'treatmentId');
  id(request.treatmentVersion, 'treatmentVersion');
  nonNegativeInteger(request.expectedRevision, 'expectedRevision');
  nonNegativeInteger(request.now, 'now');
  requirePolicy(config?.policies, 'canStartTreatment');
  const setup = prepareActiveOperation(state, operationId, request, context, config.policies.version);
  if (setup.result) return setup.result;
  request = setup.request;
  context = setup.context;
  const treatment = lookupTreatmentDefinition(config.treatmentDefinitions, request.treatmentId, request.treatmentVersion);
  if (!treatment) return validationResult(state, operationId, 'TreatmentDefinitionUnavailable', context.serverSequence);
  const injury = state.injuries[request.injuryId];
  if (!injury || injury.status !== 'Injured') return validationResult(state, operationId, 'InjuryUnavailable', context.serverSequence);
  if (!treatment.eligibleInjuryDefinitionIds.includes(injury.definitionId)) {
    return validationResult(state, operationId, 'TreatmentIneligibleForInjury', context.serverSequence);
  }
  if (Object.hasOwn(state.treatments, request.actionId)) {
    return validationResult(state, operationId, 'ActionIdAlreadyUsed', context.serverSequence);
  }
  if (Object.values(state.treatments).some(action =>
    action.injuryId === request.injuryId && action.status === 'Treating')) {
    return validationResult(state, operationId, 'TreatmentAlreadyInProgress', context.serverSequence);
  }
  if (!Number.isSafeInteger(request.now + treatment.durationMs)) {
    return validationResult(state, operationId, 'TreatmentTimeOverflow', context.serverSequence);
  }
  if (config.policies.canStartTreatment({
    state,
    injury,
    treatment,
    context,
    now: request.now,
  }) !== true) {
    return validationResult(state, operationId, 'TreatmentNotEligible', context.serverSequence);
  }
  let resourceAuthorized = false;
  const inventoryReservation = request.inventoryReservation === null
    ? null
    : snapshot(request.inventoryReservation);
  if (treatment.resourceMode === 'InventoryReservation') {
    validateReceiptValue(inventoryReservation, 'inventoryReservation');
    requirePolicy(config.policies, 'verifyInventoryReservation');
    resourceAuthorized = config.policies.verifyInventoryReservation({
      receipt: inventoryReservation,
      participantId: state.participantId,
      raidInstanceId: state.raidInstanceId,
      operationId,
      actionId: request.actionId,
      treatment,
    }) === true;
  } else {
    if (inventoryReservation !== null) return validationResult(state, operationId, 'UnexpectedInventoryReservation', context.serverSequence);
    requirePolicy(config.policies, 'authorizeNoInventoryTreatment');
    resourceAuthorized = config.policies.authorizeNoInventoryTreatment({
      participantId: state.participantId,
      raidInstanceId: state.raidInstanceId,
      operationId,
      actionId: request.actionId,
      treatment,
    }) === true;
  }
  if (!resourceAuthorized) return validationResult(state, operationId, 'ResourceAuthorizationFailed', context.serverSequence);
  const action = {
    actionId: request.actionId,
    operationId,
    injuryId: request.injuryId,
    treatmentId: treatment.treatmentId,
    treatmentVersion: treatment.version,
    startedAt: request.now,
    completesAt: request.now + treatment.durationMs,
    status: 'Treating',
    resourceMode: treatment.resourceMode,
    policyVersion: config.policies.version,
    inventoryReservation,
    completionReceipt: null,
    completedAt: null,
    interruptionReason: null,
    serverSequence: context.serverSequence,
  };
  return commit(
    state,
    operationId,
    setup.payload,
    'TreatmentStarted',
    { actionId: action.actionId, injuryId: action.injuryId, treatmentId: action.treatmentId },
    context.serverSequence,
    { treatments: { ...state.treatments, [action.actionId]: action } },
  );
}

import { deepFreeze, fail, fingerprint, id, nonNegativeInteger, object } from './common.js';
import {
  commit,
  lookupInjuryDefinition,
  prepareActiveOperation,
  requirePolicy,
  validateCombatResult,
  validateOperationId,
  validateState,
  validationResult,
} from './internal.js';

export function recordCombatResult(state, request, context, config) {
  validateState(state);
  object(request, 'combat evaluation request', [
    'operationId', 'expectedRevision', 'combatResult', 'policyVersion',
  ]);
  const operationId = validateOperationId(request.operationId);
  nonNegativeInteger(request.expectedRevision, 'expectedRevision');
  id(request.policyVersion, 'request policyVersion');
  requirePolicy(config?.policies, 'classifyCombatResult');
  const setup = prepareActiveOperation(state, operationId, request, context, config.policies.version);
  if (setup.result) return setup.result;
  request = setup.request;
  context = setup.context;
  if (request.policyVersion !== config.policies.version) {
    return validationResult(state, operationId, 'PolicyVersionMismatch', context.serverSequence);
  }
  const combatResult = validateCombatResult(request.combatResult, state.participantId);
  if (combatResult.eliminated) {
    return validationResult(state, operationId, 'CombatTerminal', context.serverSequence);
  }
  if (Object.hasOwn(state.combatEvents, combatResult.transactionId)) {
    return validationResult(state, operationId, 'CombatEventAlreadyProcessed', context.serverSequence);
  }
  const definitionId = config.policies.classifyCombatResult(deepFreeze({ ...combatResult }), state.participantId);
  if (definitionId !== null) id(definitionId, 'classified injury definitionId');
  const injuries = { ...state.injuries };
  const injuryId = `injury-${fingerprint([state.raidInstanceId, state.participantId, combatResult.transactionId, definitionId])}`;
  if (definitionId !== null) {
    if (!config.injuryDefinitions || typeof config.injuryDefinitions !== 'object') {
      fail('injuryDefinitions catalog is required');
    }
    const catalogDefinition = Object.hasOwn(config.injuryDefinitions, definitionId)
      ? config.injuryDefinitions[definitionId]
      : undefined;
    const definition = catalogDefinition
      ? lookupInjuryDefinition(config.injuryDefinitions, definitionId, catalogDefinition.version)
      : null;
    if (!definition) return validationResult(state, operationId, 'InjuryDefinitionUnavailable', context.serverSequence);
    injuries[injuryId] = {
      injuryId,
      definitionId: definition.definitionId,
      definitionVersion: definition.version,
      presentationKey: definition.presentationKey,
      sourceCombatTransactionId: combatResult.transactionId,
      recordedServerSequence: context.serverSequence,
      status: 'Injured',
      resolvedByTreatmentId: null,
    };
  }
  return commit(
    state,
    operationId,
    setup.payload,
    definitionId === null ? 'CombatResultEvaluated' : 'InjuryRecorded',
    {
      combatTransactionId: combatResult.transactionId,
      injuryId: definitionId === null ? null : injuryId,
      outcome: definitionId === null ? 'NoInjury' : 'Injured',
    },
    context.serverSequence,
    {
      injuries,
      combatEvents: { ...state.combatEvents, [combatResult.transactionId]: operationId },
    },
  );
}

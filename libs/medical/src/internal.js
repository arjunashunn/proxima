import {
  MEDICAL_SCHEMA_VERSION,
  assertSchemaVersion,
  canonical,
  deepFreeze,
  fail,
  fingerprint,
  id,
  nonNegativeInteger,
  object,
  positiveInteger,
  snapshot,
} from './common.js';

const STATE_FIELDS = [
  'schemaVersion', 'raidInstanceId', 'participantId', 'revision', 'sequence',
  'lastServerSequence', 'terminalStatus', 'injuries', 'treatments', 'combatEvents', 'operations',
];
const ACTIVE_CONTEXT_FIELDS = [
  'serverAuthorized', 'raidInstanceId', 'participantId', 'raidStatus',
  'participantStatus', 'combatStatus', 'serverSequence',
];
export const TERMINAL_STATUSES = new Set(['Extracted', 'Eliminated', 'Abandoned', 'Aborted']);
const RESOURCE_MODES = new Set(['InventoryReservation', 'NoInventory']);

export function validateState(state) {
  object(state, 'medical state', STATE_FIELDS);
  assertSchemaVersion(state.schemaVersion);
  id(state.raidInstanceId, 'raidInstanceId');
  id(state.participantId, 'participantId');
  nonNegativeInteger(state.revision, 'revision');
  nonNegativeInteger(state.sequence, 'sequence');
  nonNegativeInteger(state.lastServerSequence, 'lastServerSequence');
  if (state.terminalStatus !== null && !TERMINAL_STATUSES.has(state.terminalStatus)) {
    fail('medical state has an unsupported terminal status');
  }
  for (const field of ['injuries', 'treatments', 'combatEvents', 'operations']) {
    if (!state[field] || typeof state[field] !== 'object' || Array.isArray(state[field])) {
      fail(`medical state ${field} must be an object`);
    }
  }
}

export function validateOperationId(value) {
  return id(value, 'operationId');
}

export function validateActiveContext(state, context) {
  object(context, 'authority context', ACTIVE_CONTEXT_FIELDS);
  if (typeof context.serverAuthorized !== 'boolean') fail('serverAuthorized must be boolean');
  id(context.raidInstanceId, 'authority context raidInstanceId');
  id(context.participantId, 'authority context participantId');
  positiveInteger(context.serverSequence, 'authority context serverSequence');
  if (context.serverAuthorized !== true) return 'Unauthorized';
  if (context.raidInstanceId !== state.raidInstanceId || context.participantId !== state.participantId) return 'IdentityMismatch';
  if (context.raidStatus !== 'Active') return 'RaidUnavailable';
  if (context.participantStatus !== 'InRaid') return 'ParticipantUnavailable';
  if (context.combatStatus !== 'Active') return 'CombatUnavailable';
  if (state.terminalStatus !== null) return 'MedicalStateTerminal';
  if (context.serverSequence <= state.lastServerSequence) return 'StaleServerSequence';
  return null;
}

export function validateTerminalAuthority(state, authority) {
  object(authority, 'terminal authority', ['serverAuthorized', 'raidInstanceId', 'participantId', 'serverSequence']);
  if (typeof authority.serverAuthorized !== 'boolean') fail('serverAuthorized must be boolean');
  id(authority.raidInstanceId, 'terminal authority raidInstanceId');
  id(authority.participantId, 'terminal authority participantId');
  positiveInteger(authority.serverSequence, 'terminal authority serverSequence');
  if (authority.serverAuthorized !== true) return 'Unauthorized';
  if (authority.raidInstanceId !== state.raidInstanceId || authority.participantId !== state.participantId) return 'IdentityMismatch';
  if (authority.serverSequence <= state.lastServerSequence) return 'StaleServerSequence';
  return null;
}

export function requirePolicy(policies, method) {
  if (!policies || typeof policies !== 'object') fail('medical requires injected policies');
  id(policies.version, 'medical policy version');
  if (typeof policies[method] !== 'function') fail(`medical requires injected ${method} policy`);
}

export function validationResult(state, operationId, reason, serverSequence = null) {
  const event = deepFreeze({
    domain: 'medical',
    eventType: 'MedicalDecisionRejected',
    operationId,
    participantId: state.participantId,
    raidInstanceId: state.raidInstanceId,
    medicalSequence: state.sequence,
    serverSequence,
    reason,
  });
  return { state, result: deepFreeze({ accepted: false, reason, operationId, event }) };
}

export function replay(state, operationId, payload) {
  const prior = state.operations[operationId];
  if (!prior) return null;
  if (prior.fingerprint !== fingerprint(payload)) {
    return validationResult(state, operationId, 'IdempotencyPayloadMismatch');
  }
  return { state, result: prior.result };
}

export function commit(state, operationId, payload, eventType, details, serverSequence, updates = {}) {
  if (state.revision >= Number.MAX_SAFE_INTEGER || state.sequence >= Number.MAX_SAFE_INTEGER) {
    fail('medical state sequence is exhausted');
  }
  const revision = state.revision + 1;
  const sequence = state.sequence + 1;
  const event = deepFreeze({
    domain: 'medical',
    eventType,
    operationId,
    participantId: state.participantId,
    raidInstanceId: state.raidInstanceId,
    medicalSequence: sequence,
    serverSequence,
    ...details,
  });
  const result = deepFreeze({ accepted: true, reason: null, operationId, revision, sequence, event });
  const next = deepFreeze({
    ...state,
    ...updates,
    revision,
    sequence,
    lastServerSequence: serverSequence,
    operations: {
      ...state.operations,
      [operationId]: { fingerprint: fingerprint(payload), result },
    },
  });
  return { state: next, result };
}

export function prepareActiveOperation(state, operationId, request, context, policyVersion) {
  const authReason = validateActiveContext(state, context);
  if (authReason === 'Unauthorized' || authReason === 'IdentityMismatch') {
    return { result: validationResult(state, operationId, authReason, context.serverSequence) };
  }
  const requestSnapshot = snapshot(request);
  const contextSnapshot = snapshot(context);
  const payload = { request: requestSnapshot, context: contextSnapshot, policyVersion };
  const prior = replay(state, operationId, payload);
  if (prior) return { result: prior };
  if (authReason) return { result: validationResult(state, operationId, authReason, context.serverSequence) };
  if (requestSnapshot.expectedRevision !== state.revision) {
    return { result: validationResult(state, operationId, 'RevisionMismatch', context.serverSequence) };
  }
  return { payload, request: requestSnapshot, context: contextSnapshot };
}

export function lookupInjuryDefinition(catalog, definitionId, version) {
  if (!catalog || typeof catalog !== 'object' || Array.isArray(catalog)) fail('injuryDefinitions catalog is required');
  const definition = Object.hasOwn(catalog, definitionId) ? catalog[definitionId] : undefined;
  if (!definition) return null;
  object(definition, 'injury definition', ['definitionId', 'version', 'presentationKey']);
  id(definition.definitionId, 'injury definitionId');
  id(definition.version, 'injury definition version');
  id(definition.presentationKey, 'injury presentationKey');
  if (definition.definitionId !== definitionId || definition.version !== version) return null;
  return snapshot(definition);
}

export function lookupTreatmentDefinition(catalog, treatmentId, version) {
  if (!catalog || typeof catalog !== 'object' || Array.isArray(catalog)) fail('treatmentDefinitions catalog is required');
  const definition = Object.hasOwn(catalog, treatmentId) ? catalog[treatmentId] : undefined;
  if (!definition) return null;
  object(definition, 'treatment definition', [
    'treatmentId', 'version', 'durationMs', 'eligibleInjuryDefinitionIds',
    'completionEffect', 'resourceMode',
  ]);
  id(definition.treatmentId, 'treatmentId');
  id(definition.version, 'treatment definition version');
  nonNegativeInteger(definition.durationMs, 'treatment durationMs');
  if (!Array.isArray(definition.eligibleInjuryDefinitionIds) ||
      definition.eligibleInjuryDefinitionIds.length === 0) {
    fail('eligibleInjuryDefinitionIds must be a non-empty array');
  }
  const eligible = definition.eligibleInjuryDefinitionIds.map((value, index) =>
    id(value, `eligibleInjuryDefinitionIds[${index}]`));
  if (new Set(eligible).size !== eligible.length) fail('eligibleInjuryDefinitionIds must be unique');
  if (definition.completionEffect !== 'ResolveInjury') fail('unsupported treatment completionEffect');
  if (!RESOURCE_MODES.has(definition.resourceMode)) fail('unsupported treatment resourceMode');
  if (definition.treatmentId !== treatmentId || definition.version !== version) return null;
  return snapshot(definition);
}

export function validateCombatResult(event, participantId) {
  object(event, 'combat result', [
    'accepted', 'transactionId', 'actionId', 'attackerId', 'targetId', 'damage',
    'priorHealth', 'resultingHealth', 'eliminated', 'sequence', 'schemaVersion',
  ]);
  if (event.accepted !== true) fail('only accepted Combat results may be evaluated');
  if (event.schemaVersion !== 1) fail('combat result has unsupported schema version');
  id(event.transactionId, 'combat transactionId');
  id(event.attackerId, 'combat attackerId');
  if (event.actionId !== null) id(event.actionId, 'combat actionId');
  if (event.targetId !== participantId) fail('combat result target does not match medical participant');
  if (typeof event.damage !== 'number' || !Number.isFinite(event.damage) || event.damage <= 0) fail('combat damage must be finite and positive');
  if (typeof event.priorHealth !== 'number' || !Number.isFinite(event.priorHealth) || event.priorHealth <= 0) fail('combat priorHealth must be finite and positive');
  if (typeof event.resultingHealth !== 'number' || !Number.isFinite(event.resultingHealth) || event.resultingHealth < 0) fail('combat resultingHealth must be finite and non-negative');
  if (event.eliminated !== (event.resultingHealth === 0)) fail('combat result terminal flag does not match resultingHealth');
  positiveInteger(event.sequence, 'combat server sequence');
  return event;
}

export function validateReceiptValue(receipt, label) {
  if (receipt === null || typeof receipt !== 'object' || Array.isArray(receipt) ||
      ![Object.prototype, null].includes(Object.getPrototypeOf(receipt))) {
    fail(`${label} must be a plain receipt object`);
  }
  canonical(receipt);
}

export const SCHEMA_VERSION = 1;

const SETTLEMENT_STATUSES = new Set(['not_required', 'pending', 'settled', 'rejected']);

export class UnsupportedSchemaVersionError extends Error {
  constructor(version) {
    super(`Unsupported faction-standing schema version: ${String(version)}`);
    this.name = 'UnsupportedSchemaVersionError';
    this.version = version;
  }
}

export class IdempotencyConflictError extends Error {
  constructor() {
    super('Standing idempotency key was reused with a different payload');
    this.name = 'IdempotencyConflictError';
  }
}

function assertRecord(value, label) {
  if (!value || typeof value !== 'object' || Array.isArray(value)) {
    throw new TypeError(`${label} must be an object`);
  }
  return value;
}

function assertSchemaVersion(value = SCHEMA_VERSION) {
  if (value !== SCHEMA_VERSION) throw new UnsupportedSchemaVersionError(value);
}

function assertId(value, label) {
  if (typeof value !== 'string' || value.length === 0 || value.trim() !== value) {
    throw new TypeError(`${label} must be a non-empty, whitespace-trimmed opaque ID`);
  }
  return value;
}

function assertPositiveInteger(value, label) {
  if (!Number.isSafeInteger(value) || value <= 0) {
    throw new RangeError(`${label} must be a positive safe integer`);
  }
  return value;
}

function assertInteger(value, label) {
  if (!Number.isSafeInteger(value)) throw new TypeError(`${label} must be a safe integer`);
  return value;
}

function assertReason(value, label = 'reason') {
  if (typeof value !== 'string' || value.trim().length === 0) {
    throw new TypeError(`${label} must be a non-empty readable reason`);
  }
  return value;
}

function deepFreeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    Object.freeze(value);
    for (const child of Object.values(value)) deepFreeze(child);
  }
  return value;
}

function canonical(value) {
  if (value === null || typeof value !== 'object') return JSON.stringify(value);
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  return `{${Object.keys(value).sort().map(key => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
}

function normalizeTarget(target) {
  assertRecord(target, 'target');
  assertSchemaVersion(target.schemaVersion);
  const normalized = {
    schemaVersion: SCHEMA_VERSION,
    targetId: assertId(target.targetId, 'targetId'),
    identityRef: assertId(target.identityRef, 'identityRef'),
    scopeRef: assertId(target.scopeRef, 'scopeRef'),
    approvalStatus: target.approvalStatus,
    contentVersion: assertPositiveInteger(target.contentVersion, 'contentVersion'),
    status: target.status,
  };
  if (normalized.approvalStatus !== 'approved') {
    throw new TypeError('Standing target must have approved identity status');
  }
  if (!['active', 'retired'].includes(normalized.status)) {
    throw new TypeError('target status must be active or retired');
  }
  return normalized;
}

function requireActiveTarget(target) {
  if (target.status !== 'active') throw new TypeError('Standing effects require an active target');
}

function normalizeRule(rule, target) {
  assertRecord(rule, 'rule');
  assertSchemaVersion(rule.schemaVersion);
  const normalized = {
    schemaVersion: SCHEMA_VERSION,
    ruleId: assertId(rule.ruleId, 'ruleId'),
    ruleVersion: assertPositiveInteger(rule.ruleVersion, 'ruleVersion'),
    targetId: assertId(rule.targetId, 'rule.targetId'),
    targetContentVersion: assertPositiveInteger(rule.targetContentVersion, 'rule.targetContentVersion'),
    sourceType: assertId(rule.sourceType, 'rule.sourceType'),
    effectId: assertId(rule.effectId, 'effectId'),
    eligibleOutcomes: rule.eligibleOutcomes,
    delta: assertInteger(rule.delta, 'delta'),
    settlementRequirement: rule.settlementRequirement,
    reason: assertReason(rule.reason, 'rule.reason'),
  };
  if (!Array.isArray(normalized.eligibleOutcomes) || normalized.eligibleOutcomes.length === 0) {
    throw new TypeError('eligibleOutcomes must be a non-empty array');
  }
  normalized.eligibleOutcomes = normalized.eligibleOutcomes.map((outcome, index) =>
    assertId(outcome, `eligibleOutcomes[${index}]`));
  if (new Set(normalized.eligibleOutcomes).size !== normalized.eligibleOutcomes.length) {
    throw new TypeError('eligibleOutcomes must not contain duplicates');
  }
  if (!['none', 'terminal_raid'].includes(normalized.settlementRequirement)) {
    throw new TypeError('settlementRequirement must be none or terminal_raid');
  }
  if (normalized.delta === 0) throw new RangeError('delta must not be zero');
  if (normalized.targetId !== target.targetId) throw new TypeError('rule target does not match target definition');
  if (normalized.targetContentVersion !== target.contentVersion) {
    throw new TypeError('rule targetContentVersion does not match target definition');
  }
  return normalized;
}

function normalizeFact(fact) {
  assertRecord(fact, 'fact');
  assertSchemaVersion(fact.schemaVersion);
  if (fact.finalized !== true) throw new TypeError('fact must be finalized by its authoritative source');
  return {
    schemaVersion: SCHEMA_VERSION,
    producerNamespace: assertId(fact.producerNamespace, 'producerNamespace'),
    sourceEventId: assertId(fact.sourceEventId, 'sourceEventId'),
    sourceVersion: assertPositiveInteger(fact.sourceVersion, 'sourceVersion'),
    sourceType: assertId(fact.sourceType, 'sourceType'),
    subjectId: assertId(fact.subjectId, 'subjectId'),
    targetId: assertId(fact.targetId, 'targetId'),
    outcome: assertId(fact.outcome, 'outcome'),
    evidenceRef: assertId(fact.evidenceRef, 'evidenceRef'),
    occurredAt: assertId(fact.occurredAt, 'occurredAt'),
  };
}

function normalizeSettlement(settlement) {
  assertRecord(settlement, 'settlement');
  if (!SETTLEMENT_STATUSES.has(settlement.status)) {
    throw new TypeError('settlement status must be not_required, pending, settled, or rejected');
  }
  const settlementRef = settlement.settlementRef ?? null;
  if (settlementRef !== null) assertId(settlementRef, 'settlementRef');
  return { status: settlement.status, settlementRef };
}

function assertState(state) {
  assertRecord(state, 'state');
  assertSchemaVersion(state.schemaVersion);
  assertId(state.subjectId, 'state.subjectId');
  assertId(state.targetId, 'state.targetId');
  assertId(state.identityRef, 'state.identityRef');
  assertId(state.scopeRef, 'state.scopeRef');
  assertInteger(state.minStanding, 'state.minStanding');
  assertInteger(state.maxStanding, 'state.maxStanding');
  assertInteger(state.standing, 'state.standing');
  if (state.minStanding > state.maxStanding) throw new RangeError('state bounds are inverted');
  if (state.standing < state.minStanding || state.standing > state.maxStanding) {
    throw new RangeError('state standing is outside its configured bounds');
  }
  if (!Number.isSafeInteger(state.revision) || state.revision < 0) {
    throw new RangeError('state revision must be a non-negative safe integer');
  }
  if (!Array.isArray(state.entries) || !Array.isArray(state.receipts)) {
    throw new TypeError('state entries and receipts must be arrays');
  }
}

function idempotencyKey(fact, rule) {
  return canonical({
    producerNamespace: fact.producerNamespace,
    sourceEventId: fact.sourceEventId,
    subjectId: fact.subjectId,
    targetId: fact.targetId,
    effectId: rule.effectId,
  });
}

function payloadFor(fact, rule) {
  return {
    fact,
    rule: {
      ruleId: rule.ruleId,
      ruleVersion: rule.ruleVersion,
      targetContentVersion: rule.targetContentVersion,
      sourceType: rule.sourceType,
      effectId: rule.effectId,
      eligibleOutcomes: rule.eligibleOutcomes,
      delta: rule.delta,
      settlementRequirement: rule.settlementRequirement,
      reason: rule.reason,
    },
  };
}

function storeReceipt(state, receipt) {
  const receipts = [...state.receipts.filter(item => item.idempotencyKey !== receipt.idempotencyKey), receipt];
  return deepFreeze({ ...state, receipts });
}

function rejectFact(state, key, digest, fact, rule, reason) {
  const receipt = deepFreeze({
    idempotencyKey: key,
    payload: digest,
    status: 'rejected',
    reason,
    subjectId: fact.subjectId,
    targetId: fact.targetId,
    sourceEventId: fact.sourceEventId,
    producerNamespace: fact.producerNamespace,
    effectId: rule.effectId,
    ruleId: rule.ruleId,
    ruleVersion: rule.ruleVersion,
    settlementRef: null,
    revision: state.revision,
    before: state.standing,
    change: 0,
    after: state.standing,
  });
  return { state: storeReceipt(state, receipt), receipt };
}

export function validateStandingTarget(target) {
  return deepFreeze(normalizeTarget(target));
}

export function validateStandingRule(rule, targetDefinition) {
  const target = normalizeTarget(targetDefinition);
  requireActiveTarget(target);
  return deepFreeze(normalizeRule(rule, target));
}

export function createStandingState({ subjectId, target, minStanding, maxStanding, initialStanding }) {
  const normalizedTarget = normalizeTarget(target);
  requireActiveTarget(normalizedTarget);
  assertInteger(minStanding, 'minStanding');
  assertInteger(maxStanding, 'maxStanding');
  assertInteger(initialStanding, 'initialStanding');
  if (minStanding > maxStanding) throw new RangeError('minStanding must not exceed maxStanding');
  if (initialStanding < minStanding || initialStanding > maxStanding) {
    throw new RangeError('initialStanding must be within the configured bounds');
  }
  return deepFreeze({
    schemaVersion: SCHEMA_VERSION,
    subjectId: assertId(subjectId, 'subjectId'),
    targetId: normalizedTarget.targetId,
    identityRef: normalizedTarget.identityRef,
    scopeRef: normalizedTarget.scopeRef,
    minStanding,
    maxStanding,
    standing: initialStanding,
    revision: 0,
    entries: [],
    receipts: [],
  });
}

export function applyStandingFact(state, factInput, ruleInput, { target: targetInput, settlement: settlementInput = { status: 'not_required' } } = {}) {
  assertState(state);
  const target = normalizeTarget(targetInput);
  requireActiveTarget(target);
  const fact = normalizeFact(factInput);
  const rule = normalizeRule(ruleInput, target);
  const settlement = normalizeSettlement(settlementInput);
  if (fact.subjectId !== state.subjectId) throw new TypeError('fact subject does not match standing state');
  if (fact.targetId !== state.targetId || fact.targetId !== target.targetId) {
    throw new TypeError('fact target does not match standing state and target definition');
  }
  if (target.identityRef !== state.identityRef || target.scopeRef !== state.scopeRef) {
    throw new TypeError('target identity and scope references cannot change without a state migration');
  }
  if (fact.sourceType !== rule.sourceType) throw new TypeError('fact sourceType does not match standing rule');
  if (rule.settlementRequirement === 'none' && settlement.status !== 'not_required') {
    throw new TypeError('rule does not accept a terminal settlement status');
  }
  if (rule.settlementRequirement === 'terminal_raid' && settlement.status === 'not_required') {
    throw new TypeError('terminal raid rule requires an explicit settlement status');
  }
  if (settlement.status === 'settled' && settlement.settlementRef === null) {
    throw new TypeError('settled facts require a settlementRef');
  }

  const key = idempotencyKey(fact, rule);
  const digest = canonical(payloadFor(fact, rule));
  const prior = state.receipts.find(receipt => receipt.idempotencyKey === key);
  if (prior) {
    if (prior.payload !== digest) throw new IdempotencyConflictError();
    if (prior.status !== 'pending') {
      if (settlement.status === 'settled' && prior.settlementRef !== settlement.settlementRef) {
        throw new IdempotencyConflictError();
      }
      if (rule.settlementRequirement === 'terminal_raid' &&
          settlement.status === 'rejected' && prior.status === 'committed') {
        throw new IdempotencyConflictError();
      }
      return { state, receipt: prior };
    }
  }

  if (!rule.eligibleOutcomes.includes(fact.outcome)) {
    return rejectFact(state, key, digest, fact, rule, 'ineligible_outcome');
  }
  if (rule.settlementRequirement === 'terminal_raid') {
    if (settlement.status === 'pending') {
      const receipt = deepFreeze({
        idempotencyKey: key,
        payload: digest,
        status: 'pending',
        reason: 'awaiting_terminal_settlement',
        subjectId: fact.subjectId,
        targetId: fact.targetId,
        sourceEventId: fact.sourceEventId,
        producerNamespace: fact.producerNamespace,
        effectId: rule.effectId,
        ruleId: rule.ruleId,
        ruleVersion: rule.ruleVersion,
        settlementRef: null,
        revision: state.revision,
        before: state.standing,
        change: 0,
        after: state.standing,
      });
      return { state: storeReceipt(state, receipt), receipt };
    }
    if (settlement.status === 'rejected') {
      return rejectFact(state, key, digest, fact, rule, 'terminal_settlement_rejected');
    }
  }

  const before = state.standing;
  const candidate = BigInt(before) + BigInt(rule.delta);
  const after = Number(
    candidate < BigInt(state.minStanding)
      ? BigInt(state.minStanding)
      : candidate > BigInt(state.maxStanding)
        ? BigInt(state.maxStanding)
        : candidate,
  );
  const revision = state.revision + 1;
  if (!Number.isSafeInteger(revision)) throw new RangeError('standing revision exceeded safe integer range');
  const receipt = deepFreeze({
    idempotencyKey: key,
    payload: digest,
    status: 'committed',
    reason: rule.reason,
    subjectId: fact.subjectId,
    targetId: fact.targetId,
    sourceEventId: fact.sourceEventId,
    producerNamespace: fact.producerNamespace,
    effectId: rule.effectId,
    ruleId: rule.ruleId,
    ruleVersion: rule.ruleVersion,
    settlementRef: settlement.status === 'settled' ? settlement.settlementRef : null,
    revision,
    before,
    change: after - before,
    after,
  });
  const entry = deepFreeze({
    sequence: revision,
    subjectId: fact.subjectId,
    targetId: fact.targetId,
    sourceEventId: fact.sourceEventId,
    producerNamespace: fact.producerNamespace,
    evidenceRef: fact.evidenceRef,
    occurredAt: fact.occurredAt,
    outcome: fact.outcome,
    effectId: rule.effectId,
    ruleId: rule.ruleId,
    ruleVersion: rule.ruleVersion,
    settlementRef: receipt.settlementRef,
    before,
    change: after - before,
    after,
  });
  const receipts = [...state.receipts.filter(item => item.idempotencyKey !== key), receipt];
  const nextState = deepFreeze({
    ...state,
    standing: after,
    revision,
    entries: [...state.entries, entry],
    receipts,
  });
  return { state: nextState, receipt };
}

export function deriveStandingSnapshot(state, targetInput) {
  assertState(state);
  const target = normalizeTarget(targetInput);
  if (state.targetId !== target.targetId) throw new TypeError('target does not match standing state');
  if (target.identityRef !== state.identityRef || target.scopeRef !== state.scopeRef) {
    throw new TypeError('target identity and scope references do not match standing state');
  }
  return deepFreeze({
    schemaVersion: SCHEMA_VERSION,
    subjectId: state.subjectId,
    targetId: state.targetId,
    targetStatus: target.status,
    standing: state.standing,
    minStanding: state.minStanding,
    maxStanding: state.maxStanding,
    revision: state.revision,
    latestEntry: state.entries.at(-1) ?? null,
  });
}

export function evaluateStandingAccess(state, requirementInput, targetInput) {
  assertState(state);
  const target = normalizeTarget(targetInput);
  assertRecord(requirementInput, 'requirement');
  assertSchemaVersion(requirementInput.schemaVersion);
  const requirement = {
    ruleId: assertId(requirementInput.ruleId, 'requirement.ruleId'),
    ruleVersion: assertPositiveInteger(requirementInput.ruleVersion, 'requirement.ruleVersion'),
    targetId: assertId(requirementInput.targetId, 'requirement.targetId'),
    targetContentVersion: assertPositiveInteger(requirementInput.targetContentVersion, 'requirement.targetContentVersion'),
    actionId: assertId(requirementInput.actionId, 'requirement.actionId'),
    minStanding: requirementInput.minStanding === undefined ? null : assertInteger(requirementInput.minStanding, 'minStanding'),
    maxStanding: requirementInput.maxStanding === undefined ? null : assertInteger(requirementInput.maxStanding, 'maxStanding'),
    reason: assertReason(requirementInput.reason),
  };
  if (requirement.minStanding === null && requirement.maxStanding === null) {
    throw new TypeError('access requirement must specify minStanding or maxStanding');
  }
  if (requirement.minStanding !== null && requirement.maxStanding !== null && requirement.minStanding > requirement.maxStanding) {
    throw new RangeError('access requirement bounds are inverted');
  }
  if (requirement.targetId !== target.targetId || requirement.targetId !== state.targetId) {
    throw new TypeError('access requirement target does not match standing state and target definition');
  }
  if (target.identityRef !== state.identityRef || target.scopeRef !== state.scopeRef) {
    throw new TypeError('target identity and scope references do not match standing state');
  }
  if (requirement.targetContentVersion !== target.contentVersion) {
    throw new TypeError('access requirement targetContentVersion does not match target definition');
  }
  const common = {
    schemaVersion: SCHEMA_VERSION,
    actionId: requirement.actionId,
    targetId: target.targetId,
    revision: state.revision,
    ruleId: requirement.ruleId,
    ruleVersion: requirement.ruleVersion,
  };
  if (target.status !== 'active') {
    return deepFreeze({ ...common, decision: 'unavailable', reason: 'standing_target_retired' });
  }
  const meetsMinimum = requirement.minStanding === null || state.standing >= requirement.minStanding;
  const meetsMaximum = requirement.maxStanding === null || state.standing <= requirement.maxStanding;
  return deepFreeze(meetsMinimum && meetsMaximum
    ? { ...common, decision: 'allow', reason: null }
    : {
      ...common,
      decision: 'deny',
      reason: requirement.reason,
      requirements: {
        minStanding: requirement.minStanding,
        maxStanding: requirement.maxStanding,
      },
      currentStanding: state.standing,
    });
}

import { createHash } from 'node:crypto';
import {
  HIDEOUT_SCHEMA_VERSION,
  deepFreeze,
  fail,
  fingerprint,
  identifier,
  integer,
  object,
  schema,
  validateLimits,
} from './common.js';
import { validateHideoutDefinition, validateHideoutState } from './definition.js';
import { validateOperationReceipt } from './operations.js';
import { prepareFacilityProgression } from './progression.js';
import { applyFacilityProgression } from './transaction.js';

const ACTION_FIELDS = ['schemaVersion', 'hideoutId', 'upgradeId', 'expectedRevision', 'idempotencyKey'];
const CHARGE_FIELDS = ['currency_id', 'policy_id', 'policy_revision', 'amount_minor'];
const ECONOMY_RECEIPT_FIELDS = [
  'ok', 'replayed', 'operation_id', 'status', 'code', 'account_id', 'currency_id',
  'amount_minor', 'balance_minor', 'policy_id', 'policy_revision', 'payload_digest',
];
const ECONOMY_ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const ECONOMY_REVISION = /^[A-Za-z0-9_.:-]{1,64}$/;

function rejected(reason, receipt = null) {
  return deepFreeze({ status: 'Rejected', reason, ...(receipt ? { receipt } : {}) });
}

function pending(reason = 'OutcomeUncertain') {
  return deepFreeze({ status: 'Pending', reason });
}

function normalizeAction(input, limits) {
  object(input, 'upgrade action', ACTION_FIELDS);
  schema(input.schemaVersion, 'upgrade action');
  return deepFreeze({
    schemaVersion: HIDEOUT_SCHEMA_VERSION,
    hideoutId: identifier(input.hideoutId, 'action.hideoutId', limits),
    upgradeId: identifier(input.upgradeId, 'action.upgradeId', limits),
    expectedRevision: integer(input.expectedRevision, 'action.expectedRevision'),
    idempotencyKey: identifier(input.idempotencyKey, 'action.idempotencyKey', limits),
  });
}

function normalizePrincipal(input, limits) {
  if (!input || typeof input !== 'object' || Array.isArray(input) ||
      input.trusted !== true) return null;
  return {
    id: identifier(input.id, 'principal.id', limits),
    kind: identifier(input.kind, 'principal.kind', limits),
  };
}

function normalizeAuthorization(input, action, limits) {
  if (!input || typeof input !== 'object' || Array.isArray(input) ||
      input.allowed !== true) return null;
  object(input, 'authorization decision', [
    'allowed', 'hideoutId', 'ownerId', 'authorizationVersion',
  ]);
  const decision = {
    allowed: true,
    hideoutId: identifier(input.hideoutId, 'authorization.hideoutId', limits),
    ownerId: identifier(input.ownerId, 'authorization.ownerId', limits),
    authorizationVersion: integer(input.authorizationVersion, 'authorization.authorizationVersion', 1),
  };
  if (decision.hideoutId !== action.hideoutId) return null;
  return decision;
}

function normalizeCharge(input) {
  object(input, 'approved economy charge', CHARGE_FIELDS);
  if (typeof input.currency_id !== 'string' || !ECONOMY_ID.test(input.currency_id) ||
      typeof input.policy_id !== 'string' || !ECONOMY_ID.test(input.policy_id) ||
      typeof input.policy_revision !== 'string' || !ECONOMY_REVISION.test(input.policy_revision)) {
    fail('approved economy charge contains invalid identifiers');
  }
  integer(input.amount_minor, 'approved charge amount_minor', 1);
  return deepFreeze({
    currency_id: input.currency_id,
    policy_id: input.policy_id,
    policy_revision: input.policy_revision,
    amount_minor: input.amount_minor,
  });
}

function validEconomyReceipt(input, request, authorityId) {
  try {
    object(input, 'economy receipt', ECONOMY_RECEIPT_FIELDS);
    const expectedPayloadDigest = fingerprint({
      ...request,
      direction: 'DEBIT',
      authority_id: authorityId,
    });
    const expectedOperationId = `eco_${createHash('sha256')
      .update(`${request.idempotency_key}|${expectedPayloadDigest}`).digest('hex').slice(0, 40)}`;
    if (typeof input.ok !== 'boolean' || typeof input.replayed !== 'boolean' ||
        input.operation_id !== expectedOperationId ||
        !['COMMITTED', 'REJECTED'].includes(input.status) ||
        input.account_id !== request.account_id ||
        input.currency_id !== request.currency_id ||
        input.amount_minor !== request.amount_minor ||
        input.policy_id !== request.policy_id ||
        input.policy_revision !== request.policy_revision ||
        input.payload_digest !== expectedPayloadDigest ||
        !Number.isSafeInteger(input.balance_minor) || input.balance_minor < 0) return null;
    if (input.status === 'COMMITTED' && (input.ok !== true || input.code !== null)) return null;
    if (input.status === 'REJECTED' && (input.ok !== false || typeof input.code !== 'string' || !input.code)) return null;
    return structuredClone(input);
  } catch {
    return null;
  }
}

function economyRejectionReason(code) {
  return ({
    INSUFFICIENT_FUNDS: 'InsufficientFunds',
    BALANCE_LIMIT_EXCEEDED: 'CurrencyLimitExceeded',
  })[code] ?? 'EconomyRejected';
}

export function createHideoutCurrencyBridge({
  store,
  authenticator,
  authorizer,
  economy,
  economyCredential,
  economyPrincipalId,
  definitionProvider,
  dependencyEvidenceProvider,
  economyChargeProvider,
  limits,
  clock,
  reconcilerPrincipalKind,
}) {
  validateLimits(limits);
  for (const [name, value, method] of [
    ['store', store, 'getState'],
    ['authenticator', authenticator, 'authenticate'],
    ['authorizer', authorizer, 'authorize'],
    ['economy', economy, 'apply'],
    ['definitionProvider', definitionProvider, null],
    ['dependencyEvidenceProvider', dependencyEvidenceProvider, null],
    ['economyChargeProvider', economyChargeProvider, null],
    ['clock', clock, 'now'],
  ]) {
    if (method ? typeof value?.[method] !== 'function' : typeof value !== 'function') {
      throw new TypeError(`missing hideout currency bridge dependency: ${name}`);
    }
  }
  for (const method of ['getOperation', 'listPending', 'createPending', 'recordRejected',
    'completePending', 'rejectPending']) {
    if (typeof store[method] !== 'function') throw new TypeError(`hideout store is missing ${method}`);
  }
  if (typeof economyCredential !== 'string' || economyCredential.length === 0) {
    throw new TypeError('a private Economy service credential is required');
  }
  identifier(economyPrincipalId, 'economyPrincipalId', limits);
  identifier(reconcilerPrincipalKind, 'reconcilerPrincipalKind', limits);

  function now() {
    const value = clock.now();
    if (typeof value !== 'string' || !Number.isFinite(Date.parse(value)) ||
        new Date(value).toISOString() !== value) throw new Error('hideout clock returned an invalid UTC timestamp');
    return value;
  }

  async function authenticate(credential) {
    let result;
    try {
      result = await authenticator.authenticate(credential);
    } catch {
      return { result: null, error: 'AuthenticationUnavailable' };
    }
    try {
      const principal = normalizePrincipal(result, limits);
      return principal ? { result: principal, error: null } : { result: null, error: 'Unauthorized' };
    } catch {
      return { result: null, error: 'Unauthorized' };
    }
  }

  async function authorize(principal, action) {
    let result;
    try {
      result = await authorizer.authorize({
        principal: structuredClone(principal),
        action: 'UPGRADE_HIDEOUT',
        hideoutId: action.hideoutId,
      });
    } catch {
      return { result: null, error: 'AuthorizationUnavailable' };
    }
    try {
      const decision = normalizeAuthorization(result, action, limits);
      return decision ? { result: decision, error: null } : { result: null, error: 'Unauthorized' };
    } catch {
      return { result: null, error: 'Unauthorized' };
    }
  }

  function validateStoredReceipt(operation) {
    const receipt = validateOperationReceipt(operation.receipt, limits);
    const planFingerprint = operation.plan?.payloadFingerprint;
    if (receipt.idempotencyKey !== operation.idempotencyKey ||
        receipt.hideoutId !== operation.hideoutId ||
        receipt.upgradeId !== operation.action.upgradeId ||
        (planFingerprint && receipt.payloadFingerprint !== planFingerprint)) {
      fail('stored hideout receipt does not match its operation');
    }
    return receipt;
  }

  function validateStoredOperation(operation) {
    if (!operation || typeof operation !== 'object' || Array.isArray(operation)) {
      fail('stored hideout operation is invalid');
    }
    if (fingerprint(normalizeAction(operation.action, limits)) !== fingerprint(operation.action)) {
      fail('stored hideout action is invalid');
    }
    if (fingerprint({ actorId: operation.actorId, action: operation.action }) !== operation.actionFingerprint ||
        operation.action.hideoutId !== operation.hideoutId ||
        operation.action.idempotencyKey !== operation.idempotencyKey ||
        operation.action.expectedRevision !== operation.expectedRevision ||
        operation.request.hideoutId !== operation.hideoutId ||
        operation.request.ownerId !== operation.ownerId ||
        operation.request.actorId !== operation.actorId ||
        operation.request.idempotencyKey !== operation.idempotencyKey ||
        operation.request.expectedRevision !== operation.expectedRevision ||
        operation.request.upgradeId !== operation.action.upgradeId ||
        operation.authority.authenticatedActorId !== operation.actorId ||
        operation.authority.hideoutId !== operation.hideoutId ||
        operation.authority.ownerId !== operation.ownerId ||
        operation.authority.authorizationVersion !== operation.request.authorizationVersion ||
        operation.request.definitionRevision !== operation.definition.revision ||
        operation.request.evidenceVersion !== operation.dependencyEvidence.version) {
      fail('stored hideout operation does not match its authenticated action');
    }
    if (operation.plan) {
      if (fingerprint(operation.request) !== operation.plan.payloadFingerprint ||
          fingerprint(operation.plan.request) !== operation.plan.payloadFingerprint ||
          operation.plan.request.idempotencyKey !== operation.idempotencyKey) {
        fail('stored hideout plan does not match its request');
      }
      object(operation.authority, 'operation.authority', [
        'authenticatedActorId', 'hideoutId', 'ownerId', 'authorizationVersion', 'canManage',
      ]);
      object(operation.charge, 'operation.charge', CHARGE_FIELDS);
      object(operation.economyRequest, 'operation.economyRequest', [
        'schema_version', 'idempotency_key', 'account_id', 'currency_id',
        'policy_id', 'policy_revision', 'amount_minor', 'source_reference',
      ]);
      if (!operation.charge || !operation.economyRequest ||
          operation.economyRequest.schema_version !== '1' ||
          operation.economyRequest.account_id !== operation.ownerId ||
          operation.economyRequest.currency_id !== operation.charge.currency_id ||
          operation.economyRequest.policy_id !== operation.charge.policy_id ||
          operation.economyRequest.policy_revision !== operation.charge.policy_revision ||
          operation.economyRequest.amount_minor !== operation.charge.amount_minor ||
          operation.economyRequest.source_reference !== `hideout:${operation.idempotencyKey}` ||
          operation.economyRequest.idempotency_key !== `hideout_${fingerprint({
            hideoutId: operation.hideoutId,
            idempotencyKey: operation.idempotencyKey,
            payloadFingerprint: operation.plan.payloadFingerprint,
          })}`) {
        fail('stored hideout charge does not match its upgrade intent');
      }
    } else if (operation.charge !== null || operation.economyRequest !== null) {
      fail('non-prepared operation cannot contain a currency charge');
    }
    if (operation.status !== 'Pending') validateStoredReceipt(operation);
    return operation;
  }

  function durableReplay(operation) {
    validateStoredOperation(operation);
    validateStoredReceipt(operation);
    return deepFreeze({ status: 'Replay', receipt: structuredClone(operation.receipt) });
  }

  function createFinalRecord(operation, receipt, status, updatedAt) {
    return {
      ...operation,
      status,
      receipt: structuredClone(receipt),
      updatedAt,
    };
  }

  function interpretStoreResult(result) {
    if (result.kind === 'busy') return pending('AnotherHideoutOperationPending');
    if (result.kind === 'stale') return deepFreeze({ status: 'Conflict', reason: 'StateVersionChanged' });
    if (result.kind === 'conflict') return deepFreeze({ status: 'Conflict', reason: 'IdempotencyPayloadMismatch' });
    if (result.kind === 'existing') {
      if (result.operation.status !== 'Pending') return durableReplay(result.operation);
      return pending();
    }
    return null;
  }

  async function finishPending(operation) {
    validateStoredOperation(operation);
    if (operation.status !== 'Pending' || !operation.plan || !operation.economyRequest) {
      fail('only a prepared pending upgrade can be reconciled');
    }
    const state = store.getState(operation.hideoutId);
    if (!state) return pending('HideoutStateUnavailable');
    let currentPreparation;
    try {
      currentPreparation = prepareFacilityProgression({
        state,
        definition: operation.definition,
        request: operation.request,
        authority: operation.authority,
        dependencyEvidence: operation.dependencyEvidence,
        prior: null,
        limits,
      });
    } catch {
      return pending('HideoutCommitUnavailable');
    }
    if (currentPreparation.status !== 'Prepared' ||
        fingerprint(currentPreparation.plan) !== fingerprint(operation.plan)) {
      return pending('HideoutCommitUnavailable');
    }
    const upgrade = operation.definition.upgrades.find(item => item.upgradeId === operation.action.upgradeId);
    if (!upgrade ||
        !sameParticipants(upgrade.requiredParticipantIds, ['economy', 'hideout']) ||
        upgrade.requiredGrantRefs.length || upgrade.requiredCommitmentRefs.length) {
      return pending('RequiredParticipantUnavailable');
    }
    let rawEconomyReceipt;
    try {
      rawEconomyReceipt = await economy.apply(economyCredential, operation.economyRequest);
    } catch {
      return pending();
    }
    const economyReceipt = validEconomyReceipt(rawEconomyReceipt, operation.economyRequest, economyPrincipalId);
    if (!economyReceipt) return pending();

    if (economyReceipt.status === 'REJECTED') {
      const receipt = validateOperationReceipt({
        idempotencyKey: operation.idempotencyKey,
        payloadFingerprint: operation.plan.payloadFingerprint,
        status: 'Rejected',
        reason: economyRejectionReason(economyReceipt.code),
        hideoutId: operation.hideoutId,
        upgradeId: operation.action.upgradeId,
        facilityId: operation.plan.facilityId,
        stateRevision: operation.plan.stateRevision,
        fromStageId: operation.plan.fromStageId,
        toStageId: operation.plan.toStageId,
        transactionId: null,
        participantReceipts: [],
      }, limits);
      const stored = store.rejectPending(operation, receipt, now());
      if (stored.kind === 'rejected') return rejected(receipt.reason, receipt);
      const latest = store.getOperation(operation.idempotencyKey);
      return latest && latest.status !== 'Pending' ? durableReplay(latest) : pending();
    }

    let proposal;
    try {
      proposal = applyFacilityProgression({
        state,
        definition: operation.definition,
        request: operation.request,
        authority: operation.authority,
        dependencyEvidence: operation.dependencyEvidence,
        prior: null,
        plan: operation.plan,
        transactionReceipt: {
          transactionId: economyReceipt.operation_id,
          participants: [
            { participantId: 'economy', receiptRef: economyReceipt.operation_id },
            { participantId: 'hideout', receiptRef: `hideout:${operation.idempotencyKey}` },
          ],
        },
        limits,
      });
    } catch {
      return pending('HideoutCommitUnavailable');
    }
    if (proposal.status !== 'Proposed') {
      const latest = store.getOperation(operation.idempotencyKey);
      return latest && latest.status !== 'Pending'
        ? durableReplay(latest)
        : pending('HideoutCommitUnavailable');
    }
    const stored = store.completePending(operation, proposal.nextState, proposal.receipt, now());
    if (stored.kind === 'committed') {
      return deepFreeze({ status: 'Committed', receipt: structuredClone(stored.operation.receipt) });
    }
    const latest = store.getOperation(operation.idempotencyKey);
    return latest && latest.status !== 'Pending' ? durableReplay(latest) : pending('HideoutCommitUnavailable');
  }

  async function submitUpgrade(credential, input) {
    const action = normalizeAction(input, limits);
    const auth = await authenticate(credential);
    if (!auth.result) return rejected(auth.error);
    const authorization = await authorize(auth.result, action);
    if (!authorization.result) return rejected(authorization.error);

    const actionFingerprint = fingerprint({ actorId: auth.result.id, action });
    const prior = store.getOperation(action.idempotencyKey);
    if (prior) {
      if (prior.actionFingerprint !== actionFingerprint || prior.actorId !== auth.result.id ||
          prior.ownerId !== authorization.result.ownerId) {
        return deepFreeze({ status: 'Conflict', reason: 'IdempotencyPayloadMismatch' });
      }
      if (prior.status !== 'Pending') return durableReplay(prior);
      return finishPending(prior);
    }

    const state = store.getState(action.hideoutId);
    if (!state || state.ownerId !== authorization.result.ownerId) return rejected('HideoutUnavailable');
    let definition;
    let dependencyEvidence;
    try {
      definition = validateHideoutDefinition(
        await definitionProvider(state.definitionId, state.definitionRevision),
        limits,
      );
      if (definition.definitionId !== state.definitionId || definition.revision !== state.definitionRevision) {
        return rejected('DefinitionUnavailable');
      }
      dependencyEvidence = await dependencyEvidenceProvider({
        hideoutId: state.hideoutId,
        ownerId: state.ownerId,
        actorId: auth.result.id,
      });
    } catch {
      return rejected('DependencyUnavailable');
    }

    const upgrade = definition.upgrades.find(item => item.upgradeId === action.upgradeId);
    const request = {
      schemaVersion: HIDEOUT_SCHEMA_VERSION,
      hideoutId: action.hideoutId,
      ownerId: state.ownerId,
      actorId: auth.result.id,
      expectedRevision: action.expectedRevision,
      authorizationVersion: authorization.result.authorizationVersion,
      definitionRevision: definition.revision,
      evidenceVersion: dependencyEvidence?.version,
      idempotencyKey: action.idempotencyKey,
      upgradeId: action.upgradeId,
      grantRefs: upgrade?.requiredGrantRefs ?? [],
      commitmentRefs: upgrade?.requiredCommitmentRefs ?? [],
    };
    const authority = {
      authenticatedActorId: auth.result.id,
      hideoutId: action.hideoutId,
      ownerId: state.ownerId,
      authorizationVersion: authorization.result.authorizationVersion,
      canManage: true,
    };
    let prepared;
    try {
      prepared = prepareFacilityProgression({
        state,
        definition,
        request,
        authority,
        dependencyEvidence,
        prior: null,
        limits,
      });
    } catch {
      return rejected('DependencyUnavailable');
    }
    const createdAt = now();
    const baseRecord = {
      schemaVersion: HIDEOUT_SCHEMA_VERSION,
      idempotencyKey: action.idempotencyKey,
      hideoutId: action.hideoutId,
      ownerId: state.ownerId,
      actorId: auth.result.id,
      action,
      actionFingerprint,
      status: 'Rejected',
      receipt: null,
      request,
      authority,
      definition,
      dependencyEvidence,
      plan: null,
      charge: null,
      economyRequest: null,
      expectedRevision: action.expectedRevision,
      createdAt,
      updatedAt: createdAt,
    };
    if (prepared.status !== 'Prepared') {
      if (prepared.status !== 'Rejected' || !prepared.receipt) return rejected(prepared.reason ?? 'Unavailable');
      const terminal = createFinalRecord(baseRecord, prepared.receipt, 'Rejected', createdAt);
      const stored = store.recordRejected(terminal);
      const interpreted = interpretStoreResult(stored);
      return interpreted ?? rejected(prepared.receipt.reason, prepared.receipt);
    }

    if (!upgrade || !sameParticipants(prepared.plan.requiredParticipantIds, ['economy', 'hideout'])) {
      return deepFreeze({ status: 'Unavailable', reason: 'RequiredParticipantUnavailable' });
    }
    if (upgrade.requiredGrantRefs.length || upgrade.requiredCommitmentRefs.length) {
      return deepFreeze({ status: 'Unavailable', reason: 'ExternalDependencyUnavailable' });
    }

    let charge;
    try {
      charge = normalizeCharge(await economyChargeProvider({
        ownerId: state.ownerId,
        hideoutId: state.hideoutId,
        upgrade: structuredClone(upgrade),
        definitionRevision: definition.revision,
      }), limits);
    } catch {
      return deepFreeze({ status: 'Unavailable', reason: 'EconomyPolicyUnavailable' });
    }
    const economyIdempotencyKey = `hideout_${fingerprint({
      hideoutId: action.hideoutId,
      idempotencyKey: action.idempotencyKey,
      payloadFingerprint: prepared.plan.payloadFingerprint,
    })}`;
    const economyRequest = {
      schema_version: '1',
      idempotency_key: economyIdempotencyKey,
      account_id: state.ownerId,
      currency_id: charge.currency_id,
      policy_id: charge.policy_id,
      policy_revision: charge.policy_revision,
      amount_minor: charge.amount_minor,
      source_reference: `hideout:${action.idempotencyKey}`,
    };
    const operation = {
      ...baseRecord,
      status: 'Pending',
      plan: prepared.plan,
      charge,
      economyRequest,
    };
    const stored = store.createPending(operation);
    const interpreted = interpretStoreResult(stored);
    if (interpreted) {
      if (stored.kind === 'existing' && stored.operation.status === 'Pending') {
        return finishPending(stored.operation);
      }
      return interpreted;
    }
    return finishPending(operation);
  }

  async function getState(credential, hideoutId) {
    identifier(hideoutId, 'hideoutId', limits);
    const auth = await authenticate(credential);
    if (!auth.result) return rejected(auth.error);
    const action = { hideoutId };
    const authorization = await authorize(auth.result, action);
    if (!authorization.result) return rejected(authorization.error);
    const state = store.getState(hideoutId);
    if (!state || state.ownerId !== authorization.result.ownerId) return rejected('HideoutUnavailable');
    try {
      const definition = validateHideoutDefinition(
        await definitionProvider(state.definitionId, state.definitionRevision),
        limits,
      );
      if (definition.definitionId !== state.definitionId || definition.revision !== state.definitionRevision) {
        return rejected('HideoutUnavailable');
      }
      return deepFreeze({
        status: 'Snapshot',
        state: validateHideoutState(state, definition, limits),
      });
    } catch {
      return rejected('HideoutUnavailable');
    }
  }

  async function reconcilePending(credential, input = { afterIdempotencyKey: '', limit: 100 }) {
    object(input, 'reconcile request', ['afterIdempotencyKey', 'limit']);
    if (typeof input.afterIdempotencyKey !== 'string') fail('afterIdempotencyKey must be a string');
    if (input.afterIdempotencyKey !== '') identifier(input.afterIdempotencyKey, 'afterIdempotencyKey', limits);
    integer(input.limit, 'limit', 1);
    if (input.limit > 100) fail('reconcile limit exceeds 100');
    const auth = await authenticate(credential);
    if (!auth.result) return rejected(auth.error);
    if (auth.result.kind !== reconcilerPrincipalKind) return rejected('Unauthorized');
    const results = [];
    const operations = store.listPending({
      afterIdempotencyKey: input.afterIdempotencyKey,
      limit: input.limit,
    });
    for (const operation of operations) {
      try {
        const result = await finishPending(operation);
        results.push({
          idempotencyKey: operation.idempotencyKey,
          status: result.status,
          reason: result.reason ?? null,
        });
      } catch {
        results.push({ idempotencyKey: operation.idempotencyKey, status: 'Pending', reason: 'OutcomeUncertain' });
      }
    }
    const nextCursor = operations.at(-1)?.idempotencyKey ?? input.afterIdempotencyKey;
    const hasMore = operations.length === input.limit &&
      store.listPending({ afterIdempotencyKey: nextCursor, limit: 1 }).length > 0;
    return deepFreeze({
      status: 'Reconciled',
      results,
      nextCursor: hasMore ? nextCursor : null,
    });
  }

  return Object.freeze({ submitUpgrade, getState, reconcilePending });
}

function sameParticipants(actual, expected) {
  if (!Array.isArray(actual) || actual.length !== expected.length) return false;
  const sortedActual = [...actual].sort();
  const sortedExpected = [...expected].sort();
  return sortedActual.every((participant, index) => participant === sortedExpected[index]);
}

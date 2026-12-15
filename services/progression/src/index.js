import {
  acceptQuestGoal,
  abandonQuestGoal,
  applyQuestEntitlementReceipt,
  applyQuestRaidResult,
  createQuestProgressState,
  getQuestProgressView,
  recordQuestEvidence,
  resolveQuestReconciliation,
} from '../../../libs/quest-progression/src/index.js';

const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const has = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const clone = (value) => structuredClone(value);

function requestWithFields(input, required, optional = []) {
  if (!isRecord(input) || ![Object.prototype, null].includes(Object.getPrototypeOf(input))) return null;
  const keys = Reflect.ownKeys(input);
  const allowed = new Set([...required, ...optional]);
  if (keys.some((key) => typeof key !== 'string' || !allowed.has(key))
    || required.some((key) => !has(input, key))
    || keys.some((key) => {
      const descriptor = Object.getOwnPropertyDescriptor(input, key);
      return !descriptor || !has(descriptor, 'value');
    })) return null;
  return Object.fromEntries(keys.map((key) => [key, input[key]]));
}

function trustedPrincipal(value) {
  if (!isRecord(value) || value.trusted !== true
    || typeof value.id !== 'string' || !value.id.trim()
    || typeof value.kind !== 'string' || !value.kind.trim()
    || typeof value.subjectId !== 'string' || !value.subjectId.trim()
    || typeof value.scopeId !== 'string' || !value.scopeId.trim()
    || !Array.isArray(value.permissions)
    || !value.permissions.every((permission) => typeof permission === 'string')) return null;
  try { return clone(value); }
  catch { return null; }
}

function bindPendingIntent(intent, state, principal) {
  if (!isRecord(intent) || intent.subjectId !== principal.subjectId
    || intent.scopeId !== principal.scopeId
    || typeof intent.entitlementId !== 'string' || !intent.entitlementId
    || typeof intent.reference !== 'string' || !intent.reference
    || typeof intent.idempotencyKey !== 'string' || !intent.idempotencyKey
    || intent.status !== 'Pending' || intent.receiptRef !== null
    || !isRecord(state) || state.subjectId !== principal.subjectId || state.scopeId !== principal.scopeId
    || !isRecord(state.goals)) return null;

  const owners = Object.entries(state.goals).flatMap(([goalId, goal]) => {
    const entitlement = goal?.entitlements?.[intent.entitlementId];
    return entitlement ? [{ goalId, goal, entitlement }] : [];
  });
  if (owners.length !== 1) return null;
  const [{ goalId, goal, entitlement }] = owners;
  if (goal.status !== 'Completed' || typeof goal.completionId !== 'string' || !goal.completionId
    || entitlement.entitlementId !== intent.entitlementId
    || entitlement.reference !== intent.reference
    || entitlement.idempotencyKey !== intent.idempotencyKey
    || entitlement.status !== 'Pending' || entitlement.receiptRef !== null
    || (entitlement.goalId !== undefined && entitlement.goalId !== goalId)
    || (entitlement.completionId !== undefined && entitlement.completionId !== goal.completionId)
    || (intent.goalId !== undefined && intent.goalId !== goalId)
    || (intent.completionId !== undefined && intent.completionId !== goal.completionId)) return null;
  return { ...intent, goalId, completionId: goal.completionId };
}

const trustDenials = new Set([
  'Unauthorized',
  'UntrustedEvidence',
  'UntrustedRaidResult',
  'UntrustedEntitlementReceipt',
  'UntrustedReconciliationDecision',
]);

export function createProgressionService({ store, authenticator, policy, catalog } = {}) {
  if (typeof store?.transaction !== 'function' || typeof store?.read !== 'function') {
    throw new TypeError('progression requires an explicitly configured transactional store');
  }
  if (typeof authenticator?.authenticate !== 'function') {
    throw new TypeError('progression requires an authenticator');
  }
  for (const method of [
    'authorize',
    'verifyServerEvidence',
    'verifyRaidResult',
    'verifyEntitlementReceipt',
    'verifyReconciliationDecision',
  ]) {
    if (typeof policy?.[method] !== 'function') {
      throw new TypeError(`progression requires injected ${method} policy`);
    }
  }
  if (!isRecord(catalog) || !isRecord(catalog.projects) || !isRecord(catalog.goals)) {
    throw new TypeError('a validated quest catalog is required');
  }

  function authenticate(credential) {
    let principal;
    try { principal = trustedPrincipal(authenticator.authenticate(credential)); }
    catch { return { ok: false, code: 'AUTHENTICATION_UNAVAILABLE' }; }
    if (!principal) return { ok: false, code: 'UNAUTHENTICATED' };
    try {
      createQuestProgressState({ subjectId: principal.subjectId, scopeId: principal.scopeId });
    } catch {
      return { ok: false, code: 'UNAUTHENTICATED' };
    }
    return { ok: true, principal };
  }

  function scopedPolicy(principal) {
    const invoke = (method, arguments_) => {
      try {
        return policy[method](clone({ ...arguments_, principal })) === true;
      } catch {
        return false;
      }
    };
    return {
      authorize: (arguments_) => invoke('authorize', arguments_),
      verifyServerEvidence: (arguments_) => invoke('verifyServerEvidence', arguments_),
      verifyRaidResult: (arguments_) => invoke('verifyRaidResult', arguments_),
      verifyEntitlementReceipt: (arguments_) => invoke('verifyEntitlementReceipt', arguments_),
      verifyReconciliationDecision: (arguments_) => invoke('verifyReconciliationDecision', arguments_),
    };
  }

  function read(credential, action, selector) {
    const auth = authenticate(credential);
    if (!auth.ok) return auth;
    const { principal } = auth;
    try {
      const state = store.read().getState(principal.subjectId, principal.scopeId);
      const progressState = state ?? createQuestProgressState({
        subjectId: principal.subjectId,
        scopeId: principal.scopeId,
      });
      const permission = scopedPolicy(principal).authorize({
        action,
        subjectId: principal.subjectId,
        scopeId: principal.scopeId,
        context: undefined,
      });
      if (permission !== true) return { ok: false, code: 'FORBIDDEN' };
      return selector(progressState);
    } catch {
      return { ok: false, code: 'PERSISTENCE_UNAVAILABLE' };
    }
  }

  function mutate(credential, input, required, optional, transition, kind) {
    const auth = authenticate(credential);
    if (!auth.ok) return auth;
    const request = requestWithFields(input, required, optional);
    if (!request) return { ok: false, code: 'INVALID_REQUEST' };
    if (typeof request.idempotencyKey !== 'string' || !request.idempotencyKey.trim()) {
      return { ok: false, code: 'INVALID_REQUEST' };
    }
    const { principal } = auth;
    try {
      return store.transaction((tx) => {
        const existing = tx.getState(principal.subjectId, principal.scopeId);
        const current = existing ?? createQuestProgressState({
          subjectId: principal.subjectId,
          scopeId: principal.scopeId,
        });
        const prior = current.idempotency[request.idempotencyKey];
        let result;
        try {
          result = transition(current, request, catalog, scopedPolicy(principal));
        } catch {
          return { ok: false, code: 'INVALID_REQUEST' };
        }
        if (result.state.revision === current.revision) {
          if (trustDenials.has(result.receipt?.reason)) {
            return { ok: false, code: 'FORBIDDEN', receipt: clone(result.receipt) };
          }
          if (prior) {
            if (result.receipt?.reason === 'IdempotencyPayloadMismatch') {
              return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT', receipt: clone(result.receipt) };
            }
            return {
              ok: true,
              replayed: true,
              receipt: clone(result.receipt),
              progress: getQuestProgressView(current, catalog),
            };
          }
          return { ok: false, code: 'FORBIDDEN', receipt: clone(result.receipt) };
        }
        if (result.state.revision !== current.revision + 1) {
          throw new Error('quest transition did not advance exactly one revision');
        }
        tx.putState(principal.subjectId, principal.scopeId, current.revision, result.state);
        for (const intent of result.receipt?.entitlementIntents ?? []) {
          tx.putOutbox(principal.subjectId, principal.scopeId, intent);
        }
        if (kind === 'entitlement-receipt' && result.receipt?.accepted === true) {
          tx.markOutboxDelivered(
            request.entitlementReceipt.entitlementId,
            request.entitlementReceipt.receiptRef,
          );
        }
        return {
          ok: true,
          replayed: false,
          receipt: clone(result.receipt),
          progress: getQuestProgressView(result.state, catalog),
        };
      });
    } catch {
      return { ok: false, code: 'PERSISTENCE_UNAVAILABLE' };
    }
  }

  return Object.freeze({
    getProgress(credential) {
      return read(credential, 'ReadProgress', (state) => ({
        ok: true,
        progress: getQuestProgressView(state, catalog),
      }));
    },
    acceptGoal(credential, request) {
      return mutate(credential, request, ['goalId', 'goalVersion', 'acceptanceId', 'idempotencyKey'], [],
        acceptQuestGoal, 'goal');
    },
    abandonGoal(credential, request) {
      return mutate(credential, request, ['goalId', 'idempotencyKey'], [],
        abandonQuestGoal, 'goal');
    },
    recordEvidence(credential, request) {
      return mutate(credential, request, ['goalId', 'evidence', 'idempotencyKey'], ['objectiveId'],
        recordQuestEvidence, 'evidence');
    },
    applyRaidResult(credential, request) {
      return mutate(credential, request, ['raidResult', 'idempotencyKey'], [],
        applyQuestRaidResult, 'raid-result');
    },
    resolveReconciliation(credential, request) {
      return mutate(credential, request, ['goalId', 'decision', 'idempotencyKey'], [],
        resolveQuestReconciliation, 'reconciliation');
    },
    applyEntitlementReceipt(credential, request) {
      return mutate(credential, request, ['goalId', 'entitlementReceipt', 'idempotencyKey'], [],
        applyQuestEntitlementReceipt, 'entitlement-receipt');
    },
    getPendingEntitlementIntents(credential) {
      const auth = authenticate(credential);
      if (!auth.ok) return auth;
      const { principal } = auth;
      if (!scopedPolicy(principal).authorize({
        action: 'ReadEntitlementOutbox',
        subjectId: principal.subjectId,
        scopeId: principal.scopeId,
        context: undefined,
      })) return { ok: false, code: 'FORBIDDEN' };
      try {
        const view = store.read();
        const state = view.getState(principal.subjectId, principal.scopeId);
        const pending = view.listPendingOutbox(principal.subjectId, principal.scopeId);
        const intents = pending.map((intent) => bindPendingIntent(intent, state, principal));
        if (intents.some((intent) => intent === null)) {
          return { ok: false, code: 'PERSISTENCE_UNAVAILABLE' };
        }
        return { ok: true, intents: clone(intents) };
      } catch {
        return { ok: false, code: 'PERSISTENCE_UNAVAILABLE' };
      }
    },
  });
}

export { bindQuestRewardReferences, createQuestRewardCatalog } from './reward-catalog.js';
export { createQuestRewardFulfillmentService } from './reward-fulfillment.js';

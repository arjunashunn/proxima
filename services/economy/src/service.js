import { createHash } from 'node:crypto';

export const ECONOMY_SCHEMA_VERSION = '1';
export const DIRECTIONS = Object.freeze(['CREDIT', 'DEBIT']);

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const POLICY_REVISION = /^[A-Za-z0-9_.:-]{1,64}$/;
const MAX_MINOR = Number.MAX_SAFE_INTEGER;
const own = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const validId = (value) => typeof value === 'string' && ID.test(value);
const json = (value) => JSON.stringify(value);

export function canonicalize(value) {
  if (Array.isArray(value)) return `[${value.map(canonicalize).join(',')}]`;
  if (object(value)) {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonicalize(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
}

export function sha256(value) {
  return createHash('sha256').update(value).digest('hex');
}

export function transferLeg(transfer, direction) {
  const debit = direction === 'DEBIT';
  const payload = {
    schema_version: '1',
    idempotency_key: `xfer_${sha256(transfer.idempotency_key)}:${direction.toLowerCase()}`,
    account_id: debit ? transfer.from_account_id : transfer.to_account_id,
    currency_id: transfer.currency_id, policy_id: transfer.policy_id,
    policy_revision: transfer.policy_revision, direction, amount_minor: transfer.amount_minor,
    source_reference: transfer.source_reference, authority_id: transfer.authority_id,
  };
  const payload_digest = sha256(canonicalize(payload));
  return {
    ...payload, payload_digest,
    operation_id: `eco_${sha256(`${payload.idempotency_key}|${payload_digest}`).slice(0, 40)}`,
    created_at: transfer.created_at, status: 'COMMITTED', code: null,
    balance_minor: debit ? transfer.from_balance_minor : transfer.to_balance_minor,
  };
}

function transferReceipt(operation, replayed) {
  return { ...structuredClone(operation), ok: operation.status === 'COMMITTED', replayed };
}

function assertCatalog(currencies, policies) {
  if (!Array.isArray(currencies) || currencies.length === 0
    || !Array.isArray(policies) || policies.length === 0) {
    throw new TypeError('explicit currency and policy catalogs are required');
  }
  const currencyMap = new Map();
  for (const currency of currencies) {
    if (!object(currency) || !validId(currency.currency_id)
      || !Number.isSafeInteger(currency.max_balance_minor)
      || currency.max_balance_minor < 1 || currency.max_balance_minor > MAX_MINOR
      || currencyMap.has(currency.currency_id)) {
      throw new TypeError('invalid currency definition');
    }
    currencyMap.set(currency.currency_id, Object.freeze({ ...currency }));
  }
  const policyMap = new Map();
  for (const policy of policies) {
    if (!object(policy) || !validId(policy.policy_id)
      || typeof policy.revision !== 'string' || !POLICY_REVISION.test(policy.revision)
      || !DIRECTIONS.includes(policy.direction) || !validId(policy.currency_id)
      || !Number.isSafeInteger(policy.max_amount_minor) || policy.max_amount_minor < 1
      || policy.max_amount_minor > MAX_MINOR
      || !validId(policy.permission)
      || !Array.isArray(policy.allowed_principal_kinds) || policy.allowed_principal_kinds.length === 0
      || !policy.allowed_principal_kinds.every(validId)
      || new Set(policy.allowed_principal_kinds).size !== policy.allowed_principal_kinds.length
      || !currencyMap.has(policy.currency_id)) {
      throw new TypeError('invalid economy policy');
    }
    const key = `${policy.policy_id}|${policy.revision}`;
    if (policyMap.has(key)) throw new TypeError('duplicate economy policy revision');
    policyMap.set(key, Object.freeze({ ...policy, allowed_principal_kinds: Object.freeze([...policy.allowed_principal_kinds]) }));
  }
  return { currencyMap, policyMap };
}

function validateRequest(request) {
  const fields = [
    'schema_version', 'idempotency_key', 'account_id', 'currency_id',
    'policy_id', 'policy_revision', 'amount_minor', 'source_reference',
  ];
  if (!object(request) || ![Object.prototype, null].includes(Object.getPrototypeOf(request))) return null;
  const keys = Reflect.ownKeys(request);
  if (keys.length !== fields.length || keys.some((key) => typeof key !== 'string' || !fields.includes(key))
    || fields.some((field) => !own(request, field))) return null;
  if (fields.some((field) => {
    const descriptor = Object.getOwnPropertyDescriptor(request, field);
    return !descriptor || !own(descriptor, 'value');
  })) return null;
  if (request.schema_version !== ECONOMY_SCHEMA_VERSION
    || !validId(request.idempotency_key) || !validId(request.account_id)
    || !validId(request.currency_id) || !validId(request.policy_id)
    || typeof request.policy_revision !== 'string' || !POLICY_REVISION.test(request.policy_revision)
    || !Number.isSafeInteger(request.amount_minor) || request.amount_minor < 1
    || request.amount_minor > MAX_MINOR
    || typeof request.source_reference !== 'string'
    || request.source_reference.length < 1 || request.source_reference.length > 512
    || request.source_reference.trim() !== request.source_reference) return null;
  return {
    schema_version: request.schema_version,
    idempotency_key: request.idempotency_key,
    account_id: request.account_id,
    currency_id: request.currency_id,
    policy_id: request.policy_id,
    policy_revision: request.policy_revision,
    amount_minor: request.amount_minor,
    source_reference: request.source_reference,
  };
}

function receipt(operation, replayed) {
  return {
    ok: operation.status === 'COMMITTED',
    replayed,
    operation_id: operation.operation_id,
    status: operation.status,
    code: operation.code,
    account_id: operation.account_id,
    currency_id: operation.currency_id,
    amount_minor: operation.amount_minor,
    balance_minor: operation.balance_minor,
    policy_id: operation.policy_id,
    policy_revision: operation.policy_revision,
    payload_digest: operation.payload_digest,
  };
}

function timestamp(clock) {
  const value = clock.now();
  if (typeof value !== 'string' || !Number.isFinite(Date.parse(value))
    || new Date(value).toISOString() !== value) {
    throw new Error('economy clock returned an invalid UTC timestamp');
  }
  return value;
}

export function createEconomyService({
  store,
  authenticator,
  authorizer,
  clock,
  currencies,
  policies,
  transferPolicies = [],
}) {
  for (const [name, port, methods] of [
    ['store', store, ['transaction', 'read']],
    ['authenticator', authenticator, ['authenticate']],
    ['authorizer', authorizer, ['authorize']],
    ['clock', clock, ['now']],
  ]) {
    if (methods.some((method) => typeof port?.[method] !== 'function')) {
      throw new TypeError(`missing economy dependency: ${name}`);
    }
  }
  const { currencyMap, policyMap } = assertCatalog(currencies, policies);
  if (!Array.isArray(transferPolicies)) throw new TypeError('invalid transfer policy catalog');
  const transferMap = new Map();
  for (const policy of transferPolicies) {
    if (!object(policy) || own(policy, 'direction')
      || !Array.isArray(policy.allowed_principal_kinds)
      || !policy.allowed_principal_kinds.every((kind) =>
        typeof kind === 'string' && (kind === 'service' || kind.endsWith('_service')))) {
      throw new TypeError('transfer policies require service-only principal kinds');
    }
    const { policyMap: validated } = assertCatalog(currencies, [{ ...policy, direction: 'DEBIT' }]);
    const key = `${policy.policy_id}|${policy.revision}`;
    if (transferMap.has(key)) throw new TypeError('duplicate transfer policy revision');
    transferMap.set(key, validated.get(key));
  }

  function transfer(credential, input) {
    let principal;
    try { principal = authenticator.authenticate(credential); }
    catch { return { ok: false, code: 'AUTHENTICATION_UNAVAILABLE' }; }
    if (!object(principal) || principal.trusted !== true || !validId(principal.id)
      || !validId(principal.kind) || !Array.isArray(principal.permissions)
      || !principal.permissions.every(validId)) return { ok: false, code: 'UNAUTHENTICATED' };
    const fields = ['schema_version', 'idempotency_key', 'from_account_id', 'to_account_id',
      'currency_id', 'policy_id', 'policy_revision', 'amount_minor', 'source_reference'];
    let request;
    try {
      if (!object(input) || ![Object.prototype, null].includes(Object.getPrototypeOf(input))
        || Reflect.ownKeys(input).length !== fields.length
        || !fields.every((field) => own(Object.getOwnPropertyDescriptor(input, field) ?? {}, 'value'))
        || !validId(input.from_account_id) || !validId(input.to_account_id)
        || input.from_account_id === input.to_account_id) return { ok: false, code: 'INVALID_TRANSFER' };
      const single = { ...input, account_id: input.from_account_id };
      delete single.from_account_id;
      delete single.to_account_id;
      if (!validateRequest(single)) return { ok: false, code: 'INVALID_TRANSFER' };
      request = Object.fromEntries(fields.map((field) => [field, input[field]]));
    } catch { return { ok: false, code: 'INVALID_TRANSFER' }; }
    if (!currencyMap.has(request.currency_id)) return { ok: false, code: 'UNSUPPORTED_CURRENCY' };
    const policy = transferMap.get(`${request.policy_id}|${request.policy_revision}`);
    if (!policy || policy.currency_id !== request.currency_id) return { ok: false, code: 'UNSUPPORTED_POLICY' };
    if (!policy.allowed_principal_kinds.includes(principal.kind)
      || !principal.permissions.includes(policy.permission)) return { ok: false, code: 'FORBIDDEN' };
    let decision;
    try {
      decision = authorizer.authorize({
        principal: structuredClone(principal),
        operation: { ...request, operation_type: 'TRANSFER' },
        policy: { ...structuredClone(policy), direction: 'TRANSFER' },
      });
    } catch { return { ok: false, code: 'AUTHORIZATION_UNAVAILABLE' }; }
    if (!object(decision) || Reflect.ownKeys(decision).length !== 1 || decision.allowed !== true) {
      return { ok: false, code: 'FORBIDDEN' };
    }
    if (request.amount_minor > policy.max_amount_minor) return { ok: false, code: 'AMOUNT_EXCEEDS_POLICY' };
    const payload = { ...request, authority_id: principal.id, operation_type: 'TRANSFER' };
    const payload_digest = sha256(canonicalize(payload));
    const created_at = timestamp(clock);
    return store.transaction((tx) => {
      const prior = tx.getOperation(request.idempotency_key);
      if (prior) {
        if (prior.operation_type === 'TRANSFER' && prior.payload_digest === payload_digest) {
          return transferReceipt(prior, true);
        }
        tx.appendAudit({ at: created_at, event: 'ECONOMY_IDEMPOTENCY_CONFLICT',
          authority_id: principal.id, idempotency_key: request.idempotency_key,
          original_digest: prior.payload_digest, attempted_digest: payload_digest });
        return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
      }
      const beforeFrom = tx.getBalance(request.from_account_id, request.currency_id);
      const beforeTo = tx.getBalance(request.to_account_id, request.currency_id);
      const afterFrom = beforeFrom - request.amount_minor;
      const afterTo = beforeTo + request.amount_minor;
      const code = afterFrom < 0 ? 'INSUFFICIENT_FUNDS'
        : (!Number.isSafeInteger(afterTo) || afterTo > currencyMap.get(request.currency_id).max_balance_minor
          ? 'BALANCE_LIMIT_EXCEEDED' : null);
      const operation = {
        ...payload, payload_digest,
        operation_id: `xfer_${sha256(`${request.idempotency_key}|${payload_digest}`).slice(0, 40)}`,
        status: code ? 'REJECTED' : 'COMMITTED', code, created_at,
        from_balance_minor: code ? beforeFrom : afterFrom,
        to_balance_minor: code ? beforeTo : afterTo,
      };
      tx.commitTransfer(operation);
      return transferReceipt(operation, false);
    });
  }

  function apply(credential, input) {
    let principal;
    try { principal = authenticator.authenticate(credential); }
    catch { return { ok: false, code: 'AUTHENTICATION_UNAVAILABLE' }; }
    if (!object(principal) || principal.trusted !== true || !validId(principal.id)
      || !validId(principal.kind) || !Array.isArray(principal.permissions)
      || !principal.permissions.every(validId)) {
      return { ok: false, code: 'UNAUTHENTICATED' };
    }

    let request;
    try { request = validateRequest(input); }
    catch { return { ok: false, code: 'INVALID_OPERATION' }; }
    if (!request) return { ok: false, code: 'INVALID_OPERATION' };
    const currency = currencyMap.get(request.currency_id);
    if (!currency) return { ok: false, code: 'UNSUPPORTED_CURRENCY' };
    const policy = policyMap.get(`${request.policy_id}|${request.policy_revision}`);
    if (!policy || policy.currency_id !== request.currency_id) {
      return { ok: false, code: 'UNSUPPORTED_POLICY' };
    }
    if (!policy.allowed_principal_kinds.includes(principal.kind)
      || !principal.permissions.includes(policy.permission)) {
      return { ok: false, code: 'FORBIDDEN' };
    }
    const authorizedOperation = Object.freeze({ ...request, direction: policy.direction });
    let decision;
    try {
      decision = authorizer.authorize({
        principal: structuredClone(principal),
        operation: structuredClone(authorizedOperation),
        policy: structuredClone(policy),
      });
    } catch {
      return { ok: false, code: 'AUTHORIZATION_UNAVAILABLE' };
    }
    if (!object(decision) || Reflect.ownKeys(decision).length !== 1
      || decision.allowed !== true) return { ok: false, code: 'FORBIDDEN' };
    if (request.amount_minor > policy.max_amount_minor) {
      return { ok: false, code: 'AMOUNT_EXCEEDS_POLICY' };
    }

    const payload = { ...authorizedOperation, authority_id: principal.id };
    const payloadDigest = sha256(canonicalize(payload));
    const operationId = `eco_${sha256(`${request.idempotency_key}|${payloadDigest}`).slice(0, 40)}`;
    const at = timestamp(clock);

    return store.transaction((tx) => {
      const prior = tx.getOperation(request.idempotency_key);
      if (prior) {
        if (prior.operation_type !== 'TRANSFER' && prior.payload_digest === payloadDigest) return receipt(prior, true);
        tx.appendAudit({
          at, event: 'ECONOMY_IDEMPOTENCY_CONFLICT',
          authority_id: principal.id, idempotency_key: request.idempotency_key,
          original_digest: prior.payload_digest, attempted_digest: payloadDigest,
        });
        return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
      }

      const before = tx.getBalance(request.account_id, request.currency_id);
      const balanceMinor = policy.direction === 'CREDIT'
        ? before + request.amount_minor
        : before - request.amount_minor;
      const rejectCode = policy.direction === 'DEBIT' && request.amount_minor > before
        ? 'INSUFFICIENT_FUNDS'
        : (policy.direction === 'CREDIT' && balanceMinor > currency.max_balance_minor
          ? 'BALANCE_LIMIT_EXCEEDED' : null);
      const common = {
        schema_version: ECONOMY_SCHEMA_VERSION,
        operation_id: operationId,
        idempotency_key: request.idempotency_key,
        payload_digest: payloadDigest,
        account_id: request.account_id,
        currency_id: request.currency_id,
        policy_id: request.policy_id,
        policy_revision: request.policy_revision,
        direction: policy.direction,
        amount_minor: request.amount_minor,
        source_reference: request.source_reference,
        authority_id: principal.id,
        created_at: at,
      };

      if (rejectCode) {
        const operation = { ...common, status: 'REJECTED', code: rejectCode, balance_minor: before };
        tx.commitRejected(operation, {
          at, event: 'ECONOMY_OPERATION_REJECTED', operation_id: operationId,
          authority_id: principal.id, idempotency_key: request.idempotency_key,
          code: rejectCode, policy_id: policy.policy_id, policy_revision: policy.revision,
        });
        return receipt(operation, false);
      }

      if (!Number.isSafeInteger(balanceMinor) || balanceMinor < 0
        || balanceMinor > currency.max_balance_minor) {
        throw new RangeError('economy balance arithmetic exceeded configured integer bounds');
      }
      const operation = { ...common, status: 'COMMITTED', code: null, balance_minor: balanceMinor };
      const entry = {
        operation_id: operationId,
        account_id: request.account_id,
        currency_id: request.currency_id,
        direction: policy.direction,
        amount_minor: request.amount_minor,
        balance_after_minor: balanceMinor,
        source_reference: request.source_reference,
        policy_id: policy.policy_id,
        policy_revision: policy.revision,
        authority_id: principal.id,
        created_at: at,
      };
      tx.commitCommitted(operation, entry, balanceMinor, {
        at, event: 'ECONOMY_OPERATION_COMMITTED', operation_id: operationId,
        authority_id: principal.id, idempotency_key: request.idempotency_key,
        account_id: request.account_id, currency_id: request.currency_id,
        direction: policy.direction, amount_minor: request.amount_minor,
        balance_before_minor: before, balance_after_minor: balanceMinor,
        policy_id: policy.policy_id, policy_revision: policy.revision,
      });
      return receipt(operation, false);
    });
  }

  function getBalance(accountId, currencyId) {
    if (!validId(accountId) || !validId(currencyId) || !currencyMap.has(currencyId)) return null;
    return store.read().getBalance(accountId, currencyId);
  }

  function ledger(accountId, currencyId) {
    if (accountId !== undefined && !validId(accountId)) return [];
    if (currencyId !== undefined && (!validId(currencyId) || !currencyMap.has(currencyId))) return [];
    return store.read().listLedger({ accountId, currencyId });
  }

  function verifyAuditChain() {
    let previous = 'GENESIS';
    const entries = store.read().listAudit();
    for (let index = 0; index < entries.length; index++) {
      const { hash, ...body } = entries[index];
      if (body.sequence !== index + 1 || body.previous_hash !== previous || sha256(json(body)) !== hash) return false;
      previous = hash;
    }
    return true;
  }

  return Object.freeze({ apply, transfer, getBalance, ledger, verifyAuditChain });
}

import { createHash } from 'node:crypto';

export const MARKETPLACE_SCHEMA_VERSION = '1';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MAX_EXPIRY_BATCH_SIZE = 100;
const own = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const validId = (value) => typeof value === 'string' && ID.test(value);
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (object(value)) {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const sha256 = (value) => createHash('sha256').update(value).digest('hex');
const clone = (value) => structuredClone(value);

function exactObject(input, fields) {
  if (!object(input) || ![Object.prototype, null].includes(Object.getPrototypeOf(input))) return false;
  const keys = Reflect.ownKeys(input);
  return keys.length === fields.length && keys.every((key) =>
    typeof key === 'string' && fields.includes(key)
      && own(Object.getOwnPropertyDescriptor(input, key) ?? {}, 'value'))
    && fields.every((field) => own(input, field));
}

function parseListingRequest(input, currencies) {
  const fields = [
    'schema_version', 'idempotency_key', 'asset', 'quantity', 'currency_id',
    'unit_price_minor', 'expires_at',
  ];
  if (!exactObject(input, fields) || input.schema_version !== MARKETPLACE_SCHEMA_VERSION
    || !validId(input.idempotency_key) || !validId(input.currency_id)
    || !currencies.has(input.currency_id) || !Number.isSafeInteger(input.quantity)
    || input.quantity < 1 || !Number.isSafeInteger(input.unit_price_minor)
    || input.unit_price_minor < 1 || !object(input.asset)
    || !exactObject(input.asset, ['definition_id', 'instance_id', 'ownership_revision'])
    || !validId(input.asset.definition_id) || !validId(input.asset.instance_id)
    || !validId(input.asset.ownership_revision)
    || (input.expires_at !== null && (typeof input.expires_at !== 'string'
      || !Number.isFinite(Date.parse(input.expires_at))
      || new Date(input.expires_at).toISOString() !== input.expires_at))) return null;
  if (!Number.isSafeInteger(input.quantity * input.unit_price_minor)) return null;
  return {
    schema_version: input.schema_version,
    idempotency_key: input.idempotency_key,
    asset: { ...input.asset },
    quantity: input.quantity,
    currency_id: input.currency_id,
    unit_price_minor: input.unit_price_minor,
    expires_at: input.expires_at,
  };
}

function parsePurchaseRequest(input) {
  const fields = ['schema_version', 'idempotency_key', 'listing_id', 'state_revision', 'quantity'];
  if (!exactObject(input, fields) || input.schema_version !== MARKETPLACE_SCHEMA_VERSION
    || !validId(input.idempotency_key) || !validId(input.listing_id)
    || !Number.isSafeInteger(input.state_revision) || input.state_revision < 1
    || !Number.isSafeInteger(input.quantity) || input.quantity < 1) return null;
  return { ...input };
}

function parseTransitionRequest(input) {
  const fields = ['schema_version', 'idempotency_key', 'listing_id', 'state_revision'];
  if (!exactObject(input, fields) || input.schema_version !== MARKETPLACE_SCHEMA_VERSION
    || !validId(input.idempotency_key) || !validId(input.listing_id)
    || !Number.isSafeInteger(input.state_revision) || input.state_revision < 1) return null;
  return { ...input };
}

function parseExpirySweepRequest(input) {
  if (!exactObject(input, ['schema_version', 'limit'])
    || input.schema_version !== MARKETPLACE_SCHEMA_VERSION
    || !Number.isSafeInteger(input.limit) || input.limit < 1 || input.limit > MAX_EXPIRY_BATCH_SIZE) return null;
  return { schema_version: input.schema_version, limit: input.limit };
}

function utcNow(clock) {
  const value = clock.now();
  if (typeof value !== 'string' || !Number.isFinite(Date.parse(value))
    || new Date(value).toISOString() !== value) throw new Error('marketplace clock returned an invalid UTC timestamp');
  return value;
}

function response(operation, listing) {
  const successful = operation.status === 'ACTIVE' || operation.status === 'CANCELLED'
    || operation.status === 'EXPIRED' || operation.status === 'COMMITTED';
  return {
    ok: successful,
    operation_id: operation.operation_id,
    operation_type: operation.operation_type,
    status: operation.status,
    code: operation.code,
    listing: listing ? publicListing(listing) : null,
    replayed: operation.replayed === true,
  };
}

function publicListing(listing) {
  return {
    listing_id: listing.listing_id,
    asset: { definition_id: listing.asset.definition_id },
    quantity_available: listing.quantity,
    currency_id: listing.currency_id,
    unit_price_minor: listing.unit_price_minor,
    expires_at: listing.expires_at,
    state: listing.state,
    state_revision: listing.state_revision,
  };
}

function createOperation({
  operation_id, idempotency_key, payload_digest, type, authorityId, payload, status, code, createdAt, listingId, detail,
}) {
  return {
    schema_version: MARKETPLACE_SCHEMA_VERSION,
    operation_id,
    idempotency_key,
    payload_digest,
    operation_type: type,
    authority_id: authorityId,
    payload,
    listing_id: listingId,
    status,
    code,
    detail,
    created_at: createdAt,
    updated_at: createdAt,
  };
}

function validPrincipal(principal) {
  return object(principal) && principal.trusted === true && validId(principal.id)
    && validId(principal.kind) && Array.isArray(principal.permissions)
    && principal.permissions.every(validId);
}

export function createMarketplaceService({
  store,
  authenticator,
  authorizer,
  clock,
  currencies,
  inventory,
  settlement,
  settlementVerifier,
}) {
  for (const [name, port, methods] of [
    ['store', store, ['transaction', 'read']],
    ['authenticator', authenticator, ['authenticate']],
    ['authorizer', authorizer, ['authorize']],
    ['clock', clock, ['now']],
  ]) {
    if (methods.some((method) => typeof port?.[method] !== 'function')) {
      throw new TypeError(`missing marketplace dependency: ${name}`);
    }
  }
  if (!Array.isArray(currencies) || currencies.length === 0
    || currencies.some((currency) => !validId(currency))
    || new Set(currencies).size !== currencies.length) {
    throw new TypeError('an explicit, non-empty currency allowlist is required');
  }
  const currencySet = new Set(currencies);

  async function principalFor(credential) {
    let principal;
    try { principal = await authenticator.authenticate(credential); }
    catch { return { error: 'AUTHENTICATION_UNAVAILABLE' }; }
    return validPrincipal(principal) ? { principal } : { error: 'UNAUTHENTICATED' };
  }

  async function authorized(principal, action, payload) {
    let decision;
    try {
      decision = await authorizer.authorize({
        principal: clone(principal),
        action,
        payload: clone(payload),
      });
    } catch { return false; }
    return object(decision) && Reflect.ownKeys(decision).length === 1 && decision.allowed === true;
  }

  function operationIdentity(type, key, digest) {
    return {
      operation_id: `mkt_${sha256(`${type}|${key}|${digest}`).slice(0, 40)}`,
      idempotency_key: key,
      payload_digest: digest,
    };
  }

  function priorOperation(tx, key, digest, type) {
    const prior = tx.getOperation(key);
    if (!prior) return null;
    if (prior.payload_digest !== digest || prior.operation_type !== type) {
      return { conflict: true, operation: prior };
    }
    return { operation: { ...prior, replayed: true } };
  }

  function saveTransition(tx, operation, listing, event, at) {
    const updated = { ...operation, updated_at: at };
    tx.putOperation(updated);
    if (listing) tx.putListing(listing);
    tx.appendAudit({
      at, event, operation_id: updated.operation_id, operation_type: updated.operation_type,
      status: updated.status, listing_id: updated.listing_id,
      authority_id: updated.authority_id, code: updated.code,
    });
    return updated;
  }

  async function finishCustody(operation) {
    const listing = store.read().getListing(operation.listing_id);
    if (!listing || listing.state !== 'PENDING_CUSTODY') return operation;
    if (!inventory || typeof inventory.reserveForMarketplace !== 'function'
      || typeof inventory.verifyCustodyReceipt !== 'function') return operation;

    let result;
    try {
      result = await inventory.reserveForMarketplace({
        operation_id: operation.operation_id,
        idempotency_key: `${operation.operation_id}:custody`,
        seller_account_id: listing.seller_account_id,
        listing_id: listing.listing_id,
        asset: clone(listing.asset),
        quantity: listing.quantity,
      });
    } catch { return operation; }

    const expected = {
      operation_id: operation.operation_id, listing_id: listing.listing_id,
      seller_account_id: listing.seller_account_id, asset: listing.asset, quantity: listing.quantity,
    };
    let verified = false;
    try { verified = await inventory.verifyCustodyReceipt(clone(result), clone(expected)); }
    catch { return operation; }
    if (verified !== true || !exactObject(result, [
      'status', 'custody_id', 'operation_id', 'listing_id', 'seller_account_id',
      'asset_definition_id', 'asset_instance_id', 'ownership_revision', 'quantity',
    ]) || result.status !== 'COMMITTED' || result.operation_id !== expected.operation_id
      || result.listing_id !== expected.listing_id || result.seller_account_id !== expected.seller_account_id
      || result.asset_definition_id !== expected.asset.definition_id
      || result.asset_instance_id !== expected.asset.instance_id
      || result.ownership_revision !== expected.asset.ownership_revision
      || result.quantity !== expected.quantity
      || !validId(result.custody_id)) return operation;

    return store.transaction((tx) => {
      const current = tx.getOperation(operation.idempotency_key);
      const currentListing = tx.getListing(operation.listing_id);
      if (!current || !currentListing || current.status !== 'PENDING_CUSTODY'
        || currentListing.state !== 'PENDING_CUSTODY') return current ?? operation;
      const at = utcNow(clock);
      const activeListing = { ...currentListing, custody_id: result.custody_id, state: 'ACTIVE', state_revision: 2 };
      return saveTransition(tx, { ...current, status: 'ACTIVE', code: null, detail: { custody_id: result.custody_id } },
        activeListing, 'MARKETPLACE_LISTING_ACTIVATED', at);
    });
  }

  async function finishRelease(operation, kind) {
    const listing = kind === 'expire' && typeof store.getExpiryListing === 'function'
      ? store.getExpiryListing(operation.listing_id) : store.read().getListing(operation.listing_id);
    const pendingState = kind === 'cancel' ? 'PENDING_CANCELLATION' : 'PENDING_EXPIRY';
    if (!listing || listing.state !== pendingState) return operation;
    if (typeof store.completeCustodyRelease !== 'function') return operation;
    try {
      await store.completeCustodyRelease(operation.operation_id);
    } catch { return operation; }
    return store.read().getOperation(operation.idempotency_key) ?? operation;
  }

  async function finishSettlement(operation) {
    const listing = store.read().getListing(operation.listing_id);
    if (!listing || listing.state !== 'PURCHASE_PENDING') {
      return store.read().getOperation(operation.idempotency_key) ?? operation;
    }
    if (!settlement || typeof settlement.settleAtomically !== 'function'
      || !settlementVerifier || typeof settlementVerifier.verifyReceipt !== 'function') return operation;
    const transaction = {
      operation_id: operation.operation_id,
      idempotency_key: `${operation.operation_id}:settlement`,
      listing_id: listing.listing_id,
      listing_revision: operation.detail.state_revision,
      buyer_account_id: operation.authority_id,
      seller_account_id: listing.seller_account_id,
      custody_id: listing.custody_id,
      asset: clone(listing.asset),
      quantity: listing.quantity,
      currency_id: listing.currency_id,
      unit_price_minor: listing.unit_price_minor,
      total_price_minor: listing.quantity * listing.unit_price_minor,
    };
    transaction.transaction_digest = sha256(canonical(transaction));
    let receipt;
    try { receipt = await settlement.settleAtomically(clone(transaction)); }
    catch { return operation; }
    let verified = false;
    try { verified = await settlementVerifier.verifyReceipt(clone(receipt), clone(transaction)); }
    catch { return operation; }
    if (verified !== true || !exactObject(receipt, [
      'status', 'atomic', 'settlement_id', 'transaction_digest', 'operation_id', 'listing_id',
      'buyer_account_id', 'seller_account_id', 'custody_id', 'quantity', 'currency_id', 'total_price_minor',
    ])
      || !['COMMITTED', 'REJECTED'].includes(receipt.status)
      || receipt.atomic !== true || !validId(receipt.settlement_id)
      || receipt.transaction_digest !== transaction.transaction_digest
      || receipt.operation_id !== transaction.operation_id || receipt.listing_id !== transaction.listing_id
      || receipt.buyer_account_id !== transaction.buyer_account_id
      || receipt.seller_account_id !== transaction.seller_account_id || receipt.custody_id !== transaction.custody_id
      || receipt.quantity !== transaction.quantity || receipt.currency_id !== transaction.currency_id
      || receipt.total_price_minor !== transaction.total_price_minor) return operation;

    return store.transaction((tx) => {
      const current = tx.getOperation(operation.idempotency_key);
      const currentListing = tx.getListing(operation.listing_id);
      if (!current || !currentListing || current.status !== 'PENDING_SETTLEMENT'
        || currentListing.state !== 'PURCHASE_PENDING') return current ?? operation;
      const at = utcNow(clock);
      if (receipt.status === 'REJECTED') {
        const activeListing = { ...currentListing, state: 'ACTIVE', state_revision: currentListing.state_revision + 1 };
        return saveTransition(tx, { ...current, status: 'REJECTED', code: 'SETTLEMENT_REJECTED' },
          activeListing, 'MARKETPLACE_PURCHASE_REJECTED', at);
      }
      const soldListing = { ...currentListing, state: 'SOLD', state_revision: currentListing.state_revision + 1 };
      return saveTransition(tx, {
        ...current, status: 'COMMITTED', code: null, detail: { ...current.detail, settlement_id: receipt.settlement_id },
      }, soldListing, 'MARKETPLACE_PURCHASE_COMMITTED', at);
    });
  }

  async function createListing(credential, input) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error };
    const principal = auth.principal;
    const request = parseListingRequest(input, currencySet);
    if (!request) return { ok: false, code: 'INVALID_LISTING' };
    if (!await authorized(principal, 'marketplace.list', request)) return { ok: false, code: 'FORBIDDEN' };
    if (request.expires_at !== null && Date.parse(request.expires_at) <= Date.parse(utcNow(clock))) {
      return { ok: false, code: 'INVALID_EXPIRY' };
    }
    const payload = { ...request, authority_id: principal.id };
    const digest = sha256(canonical(payload));
    const ids = operationIdentity('LISTING_CREATE', request.idempotency_key, digest);
    let operation = store.transaction((tx) => {
      const prior = priorOperation(tx, request.idempotency_key, digest, 'LISTING_CREATE');
      if (prior) return prior;
      const at = utcNow(clock);
      const listing = {
        schema_version: MARKETPLACE_SCHEMA_VERSION,
        listing_id: `lst_${sha256(ids.operation_id).slice(0, 40)}`,
        seller_account_id: principal.id,
        asset: request.asset,
        quantity: request.quantity,
        currency_id: request.currency_id,
        unit_price_minor: request.unit_price_minor,
        expires_at: request.expires_at,
        state: 'PENDING_CUSTODY',
        state_revision: 1,
        custody_id: null,
        created_at: at,
      };
      const created = createOperation({
        ...ids, type: 'LISTING_CREATE', authorityId: principal.id, payload, status: 'PENDING_CUSTODY',
        code: 'CUSTODY_UNAVAILABLE', createdAt: at, listingId: listing.listing_id, detail: {},
      });
      tx.putListing(listing);
      tx.putOperation(created);
      tx.appendAudit({
        at, event: 'MARKETPLACE_LISTING_REQUESTED', operation_id: created.operation_id,
        operation_type: created.operation_type, status: created.status, listing_id: created.listing_id,
        authority_id: created.authority_id, code: created.code,
      });
      return created;
    });
    if (operation.conflict) return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    if (operation.operation) operation = operation.operation;
    if (operation.operation_type !== 'LISTING_CREATE' || operation.authority_id !== principal.id) {
      return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    }
    if (operation.status === 'PENDING_CUSTODY') {
      const replayed = operation.replayed === true;
      operation = { ...await finishCustody(operation), ...(replayed ? { replayed: true } : {}) };
    }
    return response(operation, store.read().getListing(operation.listing_id));
  }

  async function purchase(credential, input) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error };
    const principal = auth.principal;
    const request = parsePurchaseRequest(input);
    if (!request) return { ok: false, code: 'INVALID_PURCHASE' };
    if (!await authorized(principal, 'marketplace.purchase', request)) return { ok: false, code: 'FORBIDDEN' };
    const listing = store.read().getListing(request.listing_id);
    if (!listing) return { ok: false, code: 'LISTING_NOT_FOUND' };
    const payload = { ...request, buyer_account_id: principal.id };
    const digest = sha256(canonical(payload));
    const ids = operationIdentity('PURCHASE', request.idempotency_key, digest);
    let operation = store.transaction((tx) => {
      const prior = priorOperation(tx, request.idempotency_key, digest, 'PURCHASE');
      if (prior) return prior;
      const current = tx.getListing(request.listing_id);
      if (!current) return { error: 'LISTING_NOT_FOUND' };
      const at = utcNow(clock);
      const createRejected = (code) => {
        const rejected = createOperation({
          ...ids, type: 'PURCHASE', authorityId: principal.id, payload, status: 'REJECTED',
          code, createdAt: at, listingId: current.listing_id, detail: { state_revision: request.state_revision },
        });
        tx.putOperation(rejected);
        tx.appendAudit({
          at, event: 'MARKETPLACE_PURCHASE_REJECTED', operation_id: rejected.operation_id,
          operation_type: rejected.operation_type, status: rejected.status, listing_id: rejected.listing_id,
          authority_id: principal.id, code,
        });
        return rejected;
      };
      if (current.seller_account_id === principal.id) return { error: 'SELF_PURCHASE' };
      if (current.state !== 'ACTIVE') return createRejected('LISTING_UNAVAILABLE');
      if (current.state_revision !== request.state_revision) return createRejected('STALE_LISTING');
      if (current.expires_at !== null && Date.parse(current.expires_at) <= Date.parse(at)) return createRejected('LISTING_EXPIRED');
      if (request.quantity !== current.quantity) return createRejected('WHOLE_LISTING_ONLY');
      const created = createOperation({
        ...ids, type: 'PURCHASE', authorityId: principal.id, payload, status: 'PENDING_SETTLEMENT',
        code: 'ATOMIC_SETTLEMENT_UNAVAILABLE', createdAt: at, listingId: current.listing_id,
        detail: { state_revision: current.state_revision },
      });
      tx.putOperation(created);
      tx.putListing({ ...current, state: 'PURCHASE_PENDING', state_revision: current.state_revision + 1 });
      tx.appendAudit({
        at, event: 'MARKETPLACE_PURCHASE_REQUESTED', operation_id: created.operation_id,
        operation_type: created.operation_type, status: created.status, listing_id: created.listing_id,
        authority_id: principal.id, code: created.code,
      });
      return created;
    });
    if (operation.conflict) return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    if (operation.operation) operation = operation.operation;
    if (operation.error) return { ok: false, code: operation.error };
    if (operation.operation_type !== 'PURCHASE' || operation.authority_id !== principal.id) {
      return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    }
    if (operation.status === 'PENDING_SETTLEMENT') {
      const replayed = operation.replayed === true;
      operation = { ...await finishSettlement(operation), ...(replayed ? { replayed: true } : {}) };
    }
    return response(operation, store.read().getListing(operation.listing_id));
  }

  async function cancelListing(credential, input) {
    return transitionListing(credential, input, 'cancel');
  }

  async function expireListing(credential, input) {
    return transitionListing(credential, input, 'expire');
  }

  async function expireDueListings(credential, input) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error, outcomes: [] };
    const request = parseExpirySweepRequest(input);
    if (!request) return { ok: false, code: 'INVALID_EXPIRY_SWEEP', outcomes: [] };
    if (!await authorized(auth.principal, 'marketplace.expire.sweep', request)) {
      return { ok: false, code: 'FORBIDDEN', outcomes: [] };
    }
    if (typeof store.readExpirySweepPage !== 'function'
      || typeof store.advanceExpirySweepCursor !== 'function') {
      return { ok: false, code: 'EXPIRY_SWEEP_UNAVAILABLE', outcomes: [] };
    }

    const now = Date.parse(utcNow(clock));
    const page = store.readExpirySweepPage(auth.principal.id, request.limit);
    if (!page || !Array.isArray(page.listings) || page.listings.length > request.limit
      || page.listings.some((listing) => !validId(listing?.listing_id))) {
      return { ok: false, code: 'EXPIRY_SWEEP_UNAVAILABLE', outcomes: [] };
    }
    if (page.listings.length) {
      store.advanceExpirySweepCursor(
        auth.principal.id, page.listings.at(-1).listing_id, utcNow(clock),
      );
    }
    const candidates = [];
    for (const listing of page.listings) {
      if (!listing.expires_at || Date.parse(listing.expires_at) > now) continue;
      let stateRevision;
      if (listing.state === 'ACTIVE') {
        stateRevision = listing.state_revision;
      } else if (listing.state === 'PENDING_EXPIRY') {
        stateRevision = listing.state_revision - 1;
      } else {
        continue;
      }

      const idempotencyKey = `expiry-${sha256(
        `${auth.principal.id}|${listing.listing_id}|${stateRevision}`,
      ).slice(0, 40)}`;
      const transition = {
        schema_version: MARKETPLACE_SCHEMA_VERSION,
        idempotency_key: idempotencyKey,
        listing_id: listing.listing_id,
        state_revision: stateRevision,
      };
      candidates.push(transition);
    }

    const outcomes = [];
    for (const transition of candidates) {
      outcomes.push(await expireListing(credential, transition));
    }
    return { ok: outcomes.every((outcome) => outcome.ok), outcomes };
  }

  async function transitionListing(credential, input, kind) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error };
    const principal = auth.principal;
    const request = parseTransitionRequest(input);
    if (!request) return { ok: false, code: 'INVALID_LISTING_TRANSITION' };
    const action = kind === 'cancel' ? 'marketplace.cancel' : 'marketplace.expire';
    if (!await authorized(principal, action, request)) return { ok: false, code: 'FORBIDDEN' };
    const getListing = kind === 'expire' && typeof store.getExpiryListing === 'function'
      ? store.getExpiryListing.bind(store) : (id) => store.read().getListing(id);
    const initial = getListing(request.listing_id);
    if (!initial) return { ok: false, code: 'LISTING_NOT_FOUND' };
    const payload = { ...request, authority_id: principal.id, kind };
    const digest = sha256(canonical(payload));
    const ids = operationIdentity(kind === 'cancel' ? 'LISTING_CANCEL' : 'LISTING_EXPIRE', request.idempotency_key, digest);
    const transact = kind === 'expire' && typeof store.expiryTransaction === 'function'
      ? store.expiryTransaction.bind(store) : store.transaction.bind(store);
    let operation = transact((tx) => {
      const type = kind === 'cancel' ? 'LISTING_CANCEL' : 'LISTING_EXPIRE';
      const prior = priorOperation(tx, request.idempotency_key, digest, type);
      if (prior) return prior;
      const listing = tx.getListing(request.listing_id);
      if (!listing) return { error: 'LISTING_NOT_FOUND' };
      if (kind === 'cancel' && listing.seller_account_id !== principal.id) return { error: 'FORBIDDEN' };
      const at = utcNow(clock);
      const expectedState = kind === 'cancel' ? 'ACTIVE' : 'ACTIVE';
      if (listing.state !== expectedState) return { error: 'LISTING_UNAVAILABLE' };
      if (listing.state_revision !== request.state_revision) return { error: 'STALE_LISTING' };
      if (kind === 'expire' && (!listing.expires_at || Date.parse(listing.expires_at) > Date.parse(at))) {
        return { error: 'NOT_EXPIRED' };
      }
      const pendingState = kind === 'cancel' ? 'PENDING_CANCELLATION' : 'PENDING_EXPIRY';
      const created = createOperation({
        ...ids, type, authorityId: principal.id, payload, status: pendingState,
        code: 'CUSTODY_RELEASE_UNAVAILABLE', createdAt: at, listingId: listing.listing_id,
        detail: { state_revision: listing.state_revision },
      });
      tx.putOperation(created);
      tx.putListing({ ...listing, state: pendingState, state_revision: listing.state_revision + 1 });
      tx.appendAudit({
        at, event: `MARKETPLACE_LISTING_${kind.toUpperCase()}_REQUESTED`, operation_id: created.operation_id,
        operation_type: created.operation_type, status: created.status, listing_id: created.listing_id,
        authority_id: principal.id, code: created.code,
      });
      return created;
    });
    if (operation.conflict) return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    if (operation.operation) operation = operation.operation;
    if (operation.error) return { ok: false, code: operation.error };
    if (operation.operation_type !== (kind === 'cancel' ? 'LISTING_CANCEL' : 'LISTING_EXPIRE')
      || operation.authority_id !== principal.id) return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    if (operation.status === (kind === 'cancel' ? 'PENDING_CANCELLATION' : 'PENDING_EXPIRY')) {
      const replayed = operation.replayed === true;
      operation = { ...await finishRelease(operation, kind), ...(replayed ? { replayed: true } : {}) };
    }
    return response(operation, getListing(operation.listing_id));
  }

  async function search(credential) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error, listings: [] };
    if (!await authorized(auth.principal, 'marketplace.search', {})) {
      return { ok: false, code: 'FORBIDDEN', listings: [] };
    }
    const now = Date.parse(utcNow(clock));
    const listings = store.read().listListings().filter((listing) =>
      listing.state === 'ACTIVE' && (listing.expires_at === null || Date.parse(listing.expires_at) > now))
      .map(publicListing);
    return { ok: true, listings };
  }

  async function getOperation(credential, operationId) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error };
    if (!validId(operationId)) return { ok: false, code: 'INVALID_OPERATION_ID' };
    const operation = store.read().getOperationById(operationId);
    if (!operation) return { ok: false, code: 'OPERATION_NOT_FOUND' };
    if (operation.authority_id !== auth.principal.id
      && !await authorized(auth.principal, 'marketplace.support.read', { operation_id: operationId })) {
      return { ok: false, code: 'FORBIDDEN' };
    }
    const listing = operation.listing_id ? store.read().getListing(operation.listing_id) : null;
    return response(operation, listing);
  }

  async function retryPending(credential, operationId) {
    const auth = await principalFor(credential);
    if (auth.error) return { ok: false, code: auth.error };
    if (!validId(operationId)) return { ok: false, code: 'INVALID_OPERATION_ID' };
    const operation = store.read().getOperationById(operationId);
    if (!operation) return { ok: false, code: 'OPERATION_NOT_FOUND' };
    if (operation.authority_id !== auth.principal.id) return { ok: false, code: 'FORBIDDEN' };
    const pending = new Set(['PENDING_CUSTODY', 'PENDING_SETTLEMENT', 'PENDING_CANCELLATION', 'PENDING_EXPIRY']);
    if (!pending.has(operation.status)) {
      return response(operation, store.read().getListing(operation.listing_id));
    }
    const input = operation.payload;
    if (operation.operation_type === 'LISTING_CREATE') {
      return createListing(credential, {
        schema_version: input.schema_version, idempotency_key: input.idempotency_key,
        asset: input.asset, quantity: input.quantity, currency_id: input.currency_id,
        unit_price_minor: input.unit_price_minor, expires_at: input.expires_at,
      });
    }
    if (operation.operation_type === 'PURCHASE') {
      return purchase(credential, {
        schema_version: input.schema_version, idempotency_key: input.idempotency_key,
        listing_id: input.listing_id, state_revision: input.state_revision, quantity: input.quantity,
      });
    }
    const request = {
      schema_version: input.schema_version, idempotency_key: input.idempotency_key,
      listing_id: input.listing_id, state_revision: input.state_revision,
    };
    return operation.operation_type === 'LISTING_CANCEL'
      ? cancelListing(credential, request)
      : expireListing(credential, request);
  }

  return Object.freeze({
    createListing, purchase, cancelListing, expireListing, expireDueListings,
    search, getOperation, retryPending,
  });
}

import { createHash } from 'node:crypto';

export const INVENTORY_SCHEMA_VERSION = '1';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MARKETPLACE_OPERATION_ID = /^mkt_[a-f0-9]{40}$/;
const MARKETPLACE_LISTING_ID = /^lst_[a-f0-9]{40}$/;
const own = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const validId = (value) => typeof value === 'string' && ID.test(value);
const clone = (value) => structuredClone(value);
const sha256 = (value) => createHash('sha256').update(value).digest('hex');
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (object(value)) {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};

function exactObject(input, fields) {
  if (!object(input) || ![Object.prototype, null].includes(Object.getPrototypeOf(input))) return false;
  const keys = Reflect.ownKeys(input);
  return keys.length === fields.length && keys.every((key) =>
    typeof key === 'string' && fields.includes(key)
      && own(Object.getOwnPropertyDescriptor(input, key) ?? {}, 'value'))
    && fields.every((field) => own(input, field));
}

function jsonValue(value, depth = 0) {
  if (depth > 32) return false;
  if (value === null || typeof value === 'string' || typeof value === 'boolean') return true;
  if (typeof value === 'number') return Number.isFinite(value);
  if (Array.isArray(value)) return value.every((part) => jsonValue(part, depth + 1));
  if (!object(value) || ![Object.prototype, null].includes(Object.getPrototypeOf(value))) return false;
  return Reflect.ownKeys(value).every((key) => typeof key === 'string'
    && own(Object.getOwnPropertyDescriptor(value, key) ?? {}, 'value')
    && jsonValue(value[key], depth + 1));
}

function itemInput(input) {
  if (!exactObject(input, ['instance_id', 'definition_id', 'quantity'])
    || !validId(input.instance_id) || !validId(input.definition_id)
    || !Number.isSafeInteger(input.quantity) || input.quantity < 1) return null;
  return { instance_id: input.instance_id, definition_id: input.definition_id, quantity: input.quantity };
}

function locationInput(input) {
  if (exactObject(input, ['kind']) && input.kind === 'account') return { kind: 'account' };
  if (exactObject(input, ['kind', 'custody_id', 'purpose']) && input.kind === 'custody'
    && validId(input.custody_id) && validId(input.purpose)) {
    return { kind: 'custody', custody_id: input.custody_id, purpose: input.purpose };
  }
  return null;
}

function admissionInput(input) {
  if (!exactObject(input, ['schema_version', 'idempotency_key', 'account_id', 'item', 'source_reference'])
    || input.schema_version !== INVENTORY_SCHEMA_VERSION || !validId(input.idempotency_key)
    || !validId(input.account_id) || !jsonValue(input.source_reference)) return null;
  const item = itemInput(input.item);
  if (!item) return null;
  return {
    schema_version: input.schema_version,
    idempotency_key: input.idempotency_key,
    account_id: input.account_id,
    item,
    source_reference: clone(input.source_reference),
  };
}

function custodyInput(input) {
  if (!exactObject(input, [
    'schema_version', 'idempotency_key', 'account_id', 'instance_id', 'expected_revision',
    'to_location', 'verifier_receipt',
  ]) || input.schema_version !== INVENTORY_SCHEMA_VERSION || !validId(input.idempotency_key)
    || !validId(input.account_id) || !validId(input.instance_id)
    || !Number.isSafeInteger(input.expected_revision) || input.expected_revision < 1
    || !jsonValue(input.verifier_receipt)) return null;
  const to = locationInput(input.to_location);
  if (!to) return null;
  return {
    schema_version: input.schema_version,
    idempotency_key: input.idempotency_key,
    account_id: input.account_id,
    instance_id: input.instance_id,
    expected_revision: input.expected_revision,
    to_location: to,
    verifier_receipt: clone(input.verifier_receipt),
  };
}

function marketplaceReserveInput(input) {
  if (!exactObject(input, [
    'operation_id', 'idempotency_key', 'seller_account_id', 'listing_id', 'asset', 'quantity',
  ]) || !MARKETPLACE_OPERATION_ID.test(input.operation_id)
    || input.idempotency_key !== `${input.operation_id}:custody`
    || !validId(input.seller_account_id) || !MARKETPLACE_LISTING_ID.test(input.listing_id)
    || !Number.isSafeInteger(input.quantity) || input.quantity < 1
    || !exactObject(input.asset, ['definition_id', 'instance_id', 'ownership_revision'])
    || !validId(input.asset.definition_id) || !validId(input.asset.instance_id)
    || !validId(input.asset.ownership_revision)) return null;
  return {
    operation_id: input.operation_id,
    idempotency_key: input.idempotency_key,
    seller_account_id: input.seller_account_id,
    listing_id: input.listing_id,
    asset: {
      definition_id: input.asset.definition_id,
      instance_id: input.asset.instance_id,
      ownership_revision: input.asset.ownership_revision,
    },
    quantity: input.quantity,
  };
}

function marketplaceReleaseInput(input) {
  if (!exactObject(input, [
    'operation_id', 'idempotency_key', 'listing_id', 'custody_id', 'seller_account_id', 'quantity',
  ]) || !MARKETPLACE_OPERATION_ID.test(input.operation_id)
    || input.idempotency_key !== `${input.operation_id}:release`
    || !MARKETPLACE_LISTING_ID.test(input.listing_id) || !validId(input.custody_id)
    || !validId(input.seller_account_id) || !Number.isSafeInteger(input.quantity) || input.quantity < 1) return null;
  return {
    operation_id: input.operation_id,
    idempotency_key: input.idempotency_key,
    listing_id: input.listing_id,
    custody_id: input.custody_id,
    seller_account_id: input.seller_account_id,
    quantity: input.quantity,
  };
}

function validPrincipal(principal) {
  return object(principal) && principal.trusted === true && validId(principal.id);
}

function now(clock) {
  const value = clock.now();
  if (typeof value !== 'string' || !Number.isFinite(Date.parse(value))
    || new Date(value).toISOString() !== value) {
    throw new Error('inventory clock returned an invalid UTC timestamp');
  }
  return value;
}

function same(a, b) {
  return canonical(a) === canonical(b);
}

function operationId(key) {
  return `invop_${sha256(key).slice(0, 48)}`;
}

function ownershipRevision(item) {
  return `invrev_${sha256(canonical({
    owner_account_id: item.owner_account_id,
    instance_id: item.instance_id,
    revision: item.revision,
  })).slice(0, 40)}`;
}

function receipt(operation, replayed = false) {
  return {
    accepted: operation.status === 'ACCEPTED',
    operation_id: operation.operation_id,
    operation_type: operation.operation_type,
    status: operation.status,
    code: operation.code,
    item: operation.result?.item ? publicItem(operation.result.item) : null,
    replayed,
  };
}

function publicItem(item) {
  return {
    instance_id: item.instance_id,
    definition_id: item.definition_id,
    quantity: item.quantity,
    owner_account_id: item.owner_account_id,
    location: clone(item.location),
    revision: item.revision,
    ownership_revision: ownershipRevision(item),
    updated_at: item.updated_at,
  };
}

function operationRecord({ key, digest, type, accountId, instanceId, status, code, item, at }) {
  return {
    schema_version: INVENTORY_SCHEMA_VERSION,
    operation_id: operationId(key),
    idempotency_key: key,
    payload_digest: digest,
    operation_type: type,
    account_id: accountId,
    instance_id: instanceId,
    status,
    code,
    result: { item: item ? clone(item) : null },
    created_at: at,
  };
}

function payloadDigest(type, principalId, accountId, payload) {
  return sha256(canonical({ operation_type: type, principal_id: principalId, account_id: accountId, payload }));
}

function verifiedAdmission(value, accountId, item) {
  return object(value) && value.verified === true && value.account_id === accountId
    && same(value.item, item);
}

function verifiedTransition(value, expected) {
  return object(value) && value.verified === true && same({
    account_id: value.account_id,
    instance_id: value.instance_id,
    from_location: value.from_location,
    to_location: value.to_location,
    expected_revision: value.expected_revision,
  }, expected);
}

function makeItem({ accountId, item, location, sourceDigest, admissionOperationId, revision, updatedAt }) {
  return {
    instance_id: item.instance_id,
    definition_id: item.definition_id,
    quantity: item.quantity,
    owner_account_id: accountId,
    location: clone(location),
    revision,
    source_digest: sourceDigest,
    admission_operation_id: admissionOperationId,
    updated_at: updatedAt,
  };
}

function persistOperation(tx, operation, event) {
  tx.putOperation(operation);
  tx.appendAudit({
    event,
    operation_id: operation.operation_id,
    idempotency_key: operation.idempotency_key,
    payload_digest: operation.payload_digest,
    account_id: operation.account_id,
    instance_id: operation.instance_id,
    status: operation.status,
    code: operation.code,
    revision: operation.result.item?.revision ?? null,
    at: operation.created_at,
  });
  return receipt(operation);
}

function marketplaceCustodyId(operationIdValue, listingId) {
  return `mktcust_${sha256(canonical({ operation_id: operationIdValue, listing_id: listingId })).slice(0, 40)}`;
}

function marketplaceReceipt(type, request, custodyId, status) {
  if (type === 'MARKETPLACE_RESERVE') {
    return {
      status,
      custody_id: custodyId,
      operation_id: request.operation_id,
      listing_id: request.listing_id,
      seller_account_id: request.seller_account_id,
      asset_definition_id: request.asset.definition_id,
      asset_instance_id: request.asset.instance_id,
      ownership_revision: request.asset.ownership_revision,
      quantity: request.quantity,
    };
  }
  return {
    status,
    operation_id: request.operation_id,
    listing_id: request.listing_id,
    custody_id: custodyId,
    seller_account_id: request.seller_account_id,
    quantity: request.quantity,
  };
}

function marketplaceOperationRecord({ type, request, payload = request, principalId, custodyId, status, code, item, at }) {
  const reserve = type === 'MARKETPLACE_RESERVE';
  return {
    schema_version: INVENTORY_SCHEMA_VERSION,
    operation_id: request.operation_id,
    idempotency_key: request.idempotency_key,
    payload_digest: sha256(canonical({ operation_type: type, principal_id: principalId, request: payload })),
    operation_type: type,
    listing_id: request.listing_id,
    account_id: request.seller_account_id,
    instance_id: reserve ? request.asset.instance_id : request.instance_id ?? null,
    definition_id: reserve ? request.asset.definition_id : request.definition_id ?? null,
    ownership_revision: reserve ? request.asset.ownership_revision : request.ownership_revision ?? null,
    custody_id: custodyId,
    quantity: request.quantity,
    status,
    code,
    item: item ? clone(item) : null,
    receipt: marketplaceReceipt(type, request, custodyId, status),
    created_at: at,
  };
}

export function createInventoryService({ store, authority, verifier, clock = { now: () => new Date().toISOString() } }) {
  if (!store || typeof store.transaction !== 'function' || typeof store.read !== 'function') {
    throw new TypeError('inventory store is required');
  }
  if (!authority || typeof authority.authenticate !== 'function' || typeof authority.authorize !== 'function') {
    throw new TypeError('inventory authority with authenticate and authorize ports is required');
  }
  if (!verifier || typeof verifier.verifyItemAdmission !== 'function'
    || typeof verifier.verifyLocationTransition !== 'function') {
    throw new TypeError('inventory verifier with admission and location-transition ports is required');
  }
  if (!clock || typeof clock.now !== 'function') throw new TypeError('inventory clock is required');

  async function authorize(credential, action, accountId, payload) {
    let principal;
    try {
      principal = await authority.authenticate(credential);
    } catch {
      throw new Error('AUTHENTICATION_FAILED');
    }
    if (!validPrincipal(principal)) throw new Error('AUTHENTICATION_FAILED');
    let decision;
    try {
      decision = await authority.authorize({
        principal: clone(principal),
        action,
        account_id: accountId,
        payload: clone(payload),
      });
    } catch {
      throw new Error('AUTHORIZATION_FAILED');
    }
    if (!object(decision) || decision.allowed !== true) throw new Error('AUTHORIZATION_FAILED');
    return principal;
  }

  function existingOperation(key, digest) {
    const existing = store.read().getOperation(key);
    if (!existing) return null;
    if (existing.payload_digest !== digest) {
      return {
        accepted: false,
        operation_id: existing.operation_id,
        operation_type: existing.operation_type,
        status: 'REJECTED',
        code: 'IDEMPOTENCY_PAYLOAD_MISMATCH',
        item: null,
        replayed: false,
      };
    }
    return receipt(existing, true);
  }

  function marketplaceDuplicate(txOrStore, request, type, digest, custodyId) {
    const operation = txOrStore.getMarketplaceOperation(request.idempotency_key);
    if (!operation) return null;
    if (operation.payload_digest === digest && operation.operation_type === type) {
      return clone(operation.receipt);
    }
    return marketplaceReceipt(type, request, custodyId, 'REJECTED');
  }

  function persistMarketplaceOperation(tx, operation, event) {
    tx.putMarketplaceOperation(operation);
    tx.appendAudit({
      event,
      operation_id: operation.operation_id,
      idempotency_key: operation.idempotency_key,
      payload_digest: operation.payload_digest,
      account_id: operation.account_id,
      instance_id: operation.instance_id,
      status: operation.status,
      code: operation.code,
      revision: operation.item?.revision ?? null,
      at: operation.created_at,
    });
    return clone(operation.receipt);
  }

  async function reserveForMarketplace(credential, input) {
    const request = marketplaceReserveInput(input);
    if (!request) throw new TypeError('invalid marketplace custody reservation request');
    const principal = await authorize(credential, 'MARKETPLACE_RESERVE_CUSTODY', request.seller_account_id, request);
    const type = 'MARKETPLACE_RESERVE';
    const custodyId = marketplaceCustodyId(request.operation_id, request.listing_id);
    const digest = sha256(canonical({ operation_type: type, principal_id: principal.id, request }));
    const prior = marketplaceDuplicate(store.read(), request, type, digest, custodyId);
    if (prior) return prior;
    const at = now(clock);

    return store.transaction((tx) => {
      const duplicate = marketplaceDuplicate(tx, request, type, digest, custodyId);
      if (duplicate) return duplicate;
      const reject = (code) => persistMarketplaceOperation(tx, marketplaceOperationRecord({
        type,
        request,
        principalId: principal.id,
        custodyId,
        status: 'REJECTED',
        code,
        item: null,
        at,
      }), 'MARKETPLACE_CUSTODY_RESERVATION_REJECTED');

      if (tx.getMarketplaceCustodyByListing(request.listing_id)) return reject('LISTING_ALREADY_USED');
      if (tx.getMarketplaceCustodyById(custodyId)) return reject('CUSTODY_ID_IN_USE');
      const item = tx.getItem(request.asset.instance_id);
      if (!item) return reject('ITEM_NOT_FOUND');
      if (item.owner_account_id !== request.seller_account_id) return reject('OWNER_MISMATCH');
      if (item.definition_id !== request.asset.definition_id || item.quantity !== request.quantity) {
        return reject('ASSET_MISMATCH');
      }
      if (item.location.kind !== 'account') return reject('ITEM_NOT_AVAILABLE');
      if (ownershipRevision(item) !== request.asset.ownership_revision) return reject('STALE_OWNERSHIP');

      const reservedItem = {
        ...item,
        location: { kind: 'custody', custody_id: custodyId, purpose: 'marketplace' },
        revision: item.revision + 1,
        updated_at: at,
      };
      const reservation = {
        listing_id: request.listing_id,
        custody_id: custodyId,
        reserve_operation_id: request.operation_id,
        reserve_idempotency_key: request.idempotency_key,
        owner_account_id: request.seller_account_id,
        instance_id: item.instance_id,
        definition_id: item.definition_id,
        ownership_revision: request.asset.ownership_revision,
        quantity: request.quantity,
        state: 'HELD',
        release_operation_id: null,
        release_idempotency_key: null,
        created_at: at,
        updated_at: at,
      };
      const operation = marketplaceOperationRecord({
        type,
        request,
        principalId: principal.id,
        custodyId,
        status: 'COMMITTED',
        code: null,
        item: reservedItem,
        at,
      });
      tx.putItem(reservedItem);
      tx.putMarketplaceCustody(reservation);
      return persistMarketplaceOperation(tx, operation, 'MARKETPLACE_CUSTODY_RESERVED');
    });
  }

  async function releaseMarketplaceCustody(credential, input) {
    const request = marketplaceReleaseInput(input);
    if (!request) throw new TypeError('invalid marketplace custody release request');
    const principal = await authorize(credential, 'MARKETPLACE_RELEASE_CUSTODY', request.seller_account_id, request);
    const type = 'MARKETPLACE_RELEASE';
    const digest = sha256(canonical({ operation_type: type, principal_id: principal.id, request }));
    const prior = marketplaceDuplicate(store.read(), request, type, digest, request.custody_id);
    if (prior) return prior;
    const at = now(clock);

    return store.transaction((tx) => {
      const duplicate = marketplaceDuplicate(tx, request, type, digest, request.custody_id);
      if (duplicate) return duplicate;
      const reservation = tx.getMarketplaceCustodyByListing(request.listing_id);
      const reject = (code) => {
        const boundRequest = reservation ? {
          ...request,
          instance_id: reservation.instance_id,
          definition_id: reservation.definition_id,
          ownership_revision: reservation.ownership_revision,
        } : request;
        return persistMarketplaceOperation(tx, marketplaceOperationRecord({
          type,
          request: boundRequest,
          payload: request,
          principalId: principal.id,
          custodyId: request.custody_id,
          status: 'REJECTED',
          code,
          item: null,
          at,
        }), 'MARKETPLACE_CUSTODY_RELEASE_REJECTED');
      };
      if (!reservation || reservation.custody_id !== request.custody_id
        || reservation.owner_account_id !== request.seller_account_id
        || reservation.quantity !== request.quantity || reservation.state !== 'HELD') {
        return reject('RESERVATION_MISMATCH');
      }
      const item = tx.getItem(reservation.instance_id);
      if (!item || item.owner_account_id !== reservation.owner_account_id
        || item.definition_id !== reservation.definition_id || item.quantity !== reservation.quantity
        || item.location.kind !== 'custody' || item.location.custody_id !== reservation.custody_id
        || item.location.purpose !== 'marketplace') {
        return reject('CUSTODY_STATE_MISMATCH');
      }
      const releasedItem = {
        ...item,
        location: { kind: 'account' },
        revision: item.revision + 1,
        updated_at: at,
      };
      const releasedReservation = {
        ...reservation,
        state: 'RELEASED',
        release_operation_id: request.operation_id,
        release_idempotency_key: request.idempotency_key,
        updated_at: at,
      };
      const boundRequest = {
        ...request,
        instance_id: reservation.instance_id,
        definition_id: reservation.definition_id,
        ownership_revision: reservation.ownership_revision,
      };
      const operation = marketplaceOperationRecord({
        type,
        request: boundRequest,
        payload: request,
        principalId: principal.id,
        custodyId: reservation.custody_id,
        status: 'COMMITTED',
        code: null,
        item: releasedItem,
        at,
      });
      tx.putItem(releasedItem);
      tx.putMarketplaceCustody(releasedReservation);
      return persistMarketplaceOperation(tx, operation, 'MARKETPLACE_CUSTODY_RELEASED');
    });
  }

  function verifyCustodyReceipt(result, expected) {
    const fields = [
      'operation_id', 'listing_id', 'seller_account_id', 'asset', 'quantity',
    ];
    if (!exactObject(expected, fields) || !MARKETPLACE_OPERATION_ID.test(expected.operation_id)
      || !MARKETPLACE_LISTING_ID.test(expected.listing_id) || !validId(expected.seller_account_id)
      || !Number.isSafeInteger(expected.quantity) || expected.quantity < 1
      || !exactObject(expected.asset, ['definition_id', 'instance_id', 'ownership_revision'])
      || !validId(expected.asset.definition_id) || !validId(expected.asset.instance_id)
      || !validId(expected.asset.ownership_revision)
      || !exactObject(result, [
        'status', 'custody_id', 'operation_id', 'listing_id', 'seller_account_id',
        'asset_definition_id', 'asset_instance_id', 'ownership_revision', 'quantity',
      ]) || result.status !== 'COMMITTED' || !validId(result.custody_id)) return false;
    const operation = store.read().getMarketplaceOperationById(expected.operation_id);
    const reservation = store.read().getMarketplaceCustodyByListing(expected.listing_id);
    const item = store.read().getItem(expected.asset.instance_id);
    return Boolean(operation && operation.operation_type === 'MARKETPLACE_RESERVE'
      && operation.status === 'COMMITTED' && same(operation.receipt, result)
      && operation.listing_id === expected.listing_id
      && operation.account_id === expected.seller_account_id
      && operation.instance_id === expected.asset.instance_id
      && operation.definition_id === expected.asset.definition_id
      && operation.ownership_revision === expected.asset.ownership_revision
      && operation.quantity === expected.quantity
      && result.operation_id === expected.operation_id && result.listing_id === expected.listing_id
      && result.seller_account_id === expected.seller_account_id
      && result.asset_definition_id === expected.asset.definition_id
      && result.asset_instance_id === expected.asset.instance_id
      && result.ownership_revision === expected.asset.ownership_revision
      && result.quantity === expected.quantity
      && reservation && reservation.state === 'HELD'
      && reservation.custody_id === result.custody_id
      && reservation.reserve_operation_id === operation.operation_id
      && reservation.owner_account_id === expected.seller_account_id
      && reservation.instance_id === expected.asset.instance_id
      && reservation.quantity === expected.quantity
      && item && item.owner_account_id === expected.seller_account_id
      && item.definition_id === expected.asset.definition_id && item.quantity === expected.quantity
      && item.location.kind === 'custody' && item.location.purpose === 'marketplace'
      && item.location.custody_id === reservation.custody_id);
  }

  function verifyReleaseReceipt(result, expected) {
    if (!exactObject(expected, [
      'operation_id', 'listing_id', 'custody_id', 'seller_account_id', 'quantity',
    ]) || !MARKETPLACE_OPERATION_ID.test(expected.operation_id)
      || !MARKETPLACE_LISTING_ID.test(expected.listing_id) || !validId(expected.custody_id)
      || !validId(expected.seller_account_id) || !Number.isSafeInteger(expected.quantity)
      || expected.quantity < 1
      || !exactObject(result, [
        'status', 'operation_id', 'listing_id', 'custody_id', 'seller_account_id', 'quantity',
      ]) || result.status !== 'COMMITTED') return false;
    const operation = store.read().getMarketplaceOperationById(expected.operation_id);
    const reservation = store.read().getMarketplaceCustodyByListing(expected.listing_id);
    return Boolean(operation && operation.operation_type === 'MARKETPLACE_RELEASE'
      && operation.status === 'COMMITTED' && same(operation.receipt, result)
      && operation.listing_id === expected.listing_id && operation.custody_id === expected.custody_id
      && operation.account_id === expected.seller_account_id && operation.quantity === expected.quantity
      && result.operation_id === expected.operation_id && result.listing_id === expected.listing_id
      && result.custody_id === expected.custody_id && result.seller_account_id === expected.seller_account_id
      && result.quantity === expected.quantity
      && reservation && reservation.state === 'RELEASED'
      && reservation.release_operation_id === operation.operation_id
      && reservation.release_idempotency_key === operation.idempotency_key
      && reservation.custody_id === expected.custody_id
      && reservation.owner_account_id === expected.seller_account_id
      && reservation.quantity === expected.quantity);
  }

  function createMarketplaceCustodyAdapter(credential) {
    return Object.freeze({
      reserveForMarketplace: (request) => reserveForMarketplace(credential, request),
      verifyCustodyReceipt,
      releaseMarketplaceCustody: (request) => releaseMarketplaceCustody(credential, request),
      verifyReleaseReceipt,
    });
  }

  async function admitItem(credential, input) {
    const request = admissionInput(input);
    if (!request) throw new TypeError('invalid item admission request');
    const principal = await authorize(credential, 'ADMIT_ITEM', request.account_id, {
      schema_version: request.schema_version,
      idempotency_key: request.idempotency_key,
      item: request.item,
      source_digest: sha256(canonical(request.source_reference)),
    });
    const digest = payloadDigest('ADMIT_ITEM', principal.id, request.account_id, request);
    const prior = existingOperation(request.idempotency_key, digest);
    if (prior) return prior;

    let verified;
    try {
      verified = await verifier.verifyItemAdmission({
        account_id: request.account_id,
        principal_id: principal.id,
        item: clone(request.item),
        source_reference: clone(request.source_reference),
        idempotency_key: request.idempotency_key,
      });
    } catch {
      throw new Error('ITEM_ADMISSION_VERIFICATION_UNAVAILABLE');
    }
    const opId = operationId(request.idempotency_key);
    const at = now(clock);
    const sourceDigest = sha256(canonical(request.source_reference));

    return store.transaction((tx) => {
      const duplicate = tx.getOperation(request.idempotency_key);
      if (duplicate) return duplicate.payload_digest === digest
        ? receipt(duplicate, true)
        : {
          accepted: false,
          operation_id: duplicate.operation_id,
          operation_type: duplicate.operation_type,
          status: 'REJECTED',
          code: 'IDEMPOTENCY_PAYLOAD_MISMATCH',
          item: null,
          replayed: false,
        };

      const owned = tx.getItem(request.item.instance_id);
      if (owned) {
        const rejected = operationRecord({
          key: request.idempotency_key, digest, type: 'ADMIT_ITEM', accountId: request.account_id,
          instanceId: request.item.instance_id, status: 'REJECTED', code: 'ITEM_ALREADY_OWNED',
          item: null, at,
        });
        return persistOperation(tx, rejected, 'ITEM_ADMISSION_REJECTED');
      }
      if (!verifiedAdmission(verified, request.account_id, request.item)) {
        const rejected = operationRecord({
          key: request.idempotency_key, digest, type: 'ADMIT_ITEM', accountId: request.account_id,
          instanceId: request.item.instance_id, status: 'REJECTED', code: 'ADMISSION_NOT_VERIFIED',
          item: null, at,
        });
        return persistOperation(tx, rejected, 'ITEM_ADMISSION_REJECTED');
      }

      const admitted = makeItem({
        accountId: request.account_id,
        item: request.item,
        location: { kind: 'account' },
        sourceDigest,
        admissionOperationId: opId,
        revision: 1,
        updatedAt: at,
      });
      const accepted = operationRecord({
        key: request.idempotency_key, digest, type: 'ADMIT_ITEM', accountId: request.account_id,
        instanceId: request.item.instance_id, status: 'ACCEPTED', code: null, item: admitted, at,
      });
      tx.putItem(admitted);
      return persistOperation(tx, accepted, 'ITEM_ADMITTED');
    });
  }

  async function recordCustodyTransition(credential, input) {
    const request = custodyInput(input);
    if (!request) throw new TypeError('invalid custody transition request');
    const principal = await authorize(credential, 'RECORD_CUSTODY_TRANSITION', request.account_id, {
      schema_version: request.schema_version,
      idempotency_key: request.idempotency_key,
      account_id: request.account_id,
      instance_id: request.instance_id,
      expected_revision: request.expected_revision,
      to_location: request.to_location,
      verifier_receipt_digest: sha256(canonical(request.verifier_receipt)),
    });
    const digest = payloadDigest('RECORD_CUSTODY_TRANSITION', principal.id, request.account_id, request);
    const prior = existingOperation(request.idempotency_key, digest);
    if (prior) return prior;

    const current = store.read().getItem(request.instance_id);
    const at = now(clock);
    const createRejected = (tx, code, item = null) => {
      const rejected = operationRecord({
        key: request.idempotency_key,
        digest,
        type: 'RECORD_CUSTODY_TRANSITION',
        accountId: request.account_id,
        instanceId: request.instance_id,
        status: 'REJECTED',
        code,
        item,
        at,
      });
      return persistOperation(tx, rejected, 'CUSTODY_TRANSITION_REJECTED');
    };

    if (!current || current.owner_account_id !== request.account_id) {
      return store.transaction((tx) => {
        const duplicate = tx.getOperation(request.idempotency_key);
        if (duplicate) return duplicate.payload_digest === digest
          ? receipt(duplicate, true)
          : { ...receipt(duplicate), accepted: false, code: 'IDEMPOTENCY_PAYLOAD_MISMATCH', replayed: false };
        const latest = tx.getItem(request.instance_id);
        return createRejected(tx, !latest ? 'ITEM_NOT_FOUND' : 'OWNER_MISMATCH', null);
      });
    }
    if (current.revision !== request.expected_revision) {
      return store.transaction((tx) => {
        const duplicate = tx.getOperation(request.idempotency_key);
        if (duplicate) return duplicate.payload_digest === digest
          ? receipt(duplicate, true)
          : { ...receipt(duplicate), accepted: false, code: 'IDEMPOTENCY_PAYLOAD_MISMATCH', replayed: false };
        const latest = tx.getItem(request.instance_id);
        if (!latest || latest.owner_account_id !== request.account_id) {
          return createRejected(tx, !latest ? 'ITEM_NOT_FOUND' : 'OWNER_MISMATCH', null);
        }
        return createRejected(tx, 'STALE_REVISION', latest);
      });
    }
    if ((current.location.kind === 'custody' && current.location.purpose === 'marketplace')
      || (request.to_location.kind === 'custody' && request.to_location.purpose === 'marketplace')) {
      return store.transaction((tx) => {
        const duplicate = tx.getOperation(request.idempotency_key);
        if (duplicate) return duplicate.payload_digest === digest
          ? receipt(duplicate, true)
          : {
            accepted: false,
            operation_id: duplicate.operation_id,
            operation_type: duplicate.operation_type,
            status: 'REJECTED',
            code: 'IDEMPOTENCY_PAYLOAD_MISMATCH',
            item: null,
            replayed: false,
          };
        const latest = tx.getItem(request.instance_id);
        if (!latest || latest.owner_account_id !== request.account_id) {
          return createRejected(tx, !latest ? 'ITEM_NOT_FOUND' : 'OWNER_MISMATCH', null);
        }
        if (latest.revision !== request.expected_revision
          || !same(latest.location, current.location)) return createRejected(tx, 'STALE_REVISION', latest);
        return createRejected(tx, current.location.kind === 'custody'
          && current.location.purpose === 'marketplace'
          ? 'MARKETPLACE_RELEASE_REQUIRED'
          : 'MARKETPLACE_RESERVATION_REQUIRED', latest);
      });
    }
    if (same(current.location, request.to_location)) {
      return store.transaction((tx) => {
        const duplicate = tx.getOperation(request.idempotency_key);
        if (duplicate) return duplicate.payload_digest === digest
          ? receipt(duplicate, true)
          : { ...receipt(duplicate), accepted: false, code: 'IDEMPOTENCY_PAYLOAD_MISMATCH', replayed: false };
        const latest = tx.getItem(request.instance_id);
        if (!latest || latest.owner_account_id !== request.account_id) {
          return createRejected(tx, !latest ? 'ITEM_NOT_FOUND' : 'OWNER_MISMATCH', null);
        }
        return createRejected(tx, 'LOCATION_UNCHANGED', latest);
      });
    }
    if (current.location.kind === request.to_location.kind) {
      return store.transaction((tx) => {
        const duplicate = tx.getOperation(request.idempotency_key);
        if (duplicate) return duplicate.payload_digest === digest
          ? receipt(duplicate, true)
          : {
            accepted: false,
            operation_id: duplicate.operation_id,
            operation_type: duplicate.operation_type,
            status: 'REJECTED',
            code: 'IDEMPOTENCY_PAYLOAD_MISMATCH',
            item: null,
            replayed: false,
          };
        const latest = tx.getItem(request.instance_id);
        if (!latest || latest.owner_account_id !== request.account_id) {
          return createRejected(tx, !latest ? 'ITEM_NOT_FOUND' : 'OWNER_MISMATCH', null);
        }
        if (latest.revision !== request.expected_revision
          || !same(latest.location, current.location)) return createRejected(tx, 'STALE_REVISION', latest);
        return createRejected(tx, 'UNSUPPORTED_LOCATION_TRANSITION', latest);
      });
    }

    const expected = {
      account_id: request.account_id,
      instance_id: request.instance_id,
      from_location: clone(current.location),
      to_location: clone(request.to_location),
      expected_revision: request.expected_revision,
    };
    let verified;
    try {
      verified = await verifier.verifyLocationTransition({
        receipt: clone(request.verifier_receipt),
        expected: clone(expected),
      });
    } catch {
      throw new Error('CUSTODY_VERIFICATION_UNAVAILABLE');
    }
    return store.transaction((tx) => {
      const duplicate = tx.getOperation(request.idempotency_key);
      if (duplicate) return duplicate.payload_digest === digest
        ? receipt(duplicate, true)
        : {
          accepted: false,
          operation_id: duplicate.operation_id,
          operation_type: duplicate.operation_type,
          status: 'REJECTED',
          code: 'IDEMPOTENCY_PAYLOAD_MISMATCH',
          item: null,
          replayed: false,
        };
      const latest = tx.getItem(request.instance_id);
      if (!latest) return createRejected(tx, 'ITEM_NOT_FOUND', null);
      if (latest.owner_account_id !== request.account_id) return createRejected(tx, 'OWNER_MISMATCH', null);
      if (latest.revision !== request.expected_revision
        || !same(latest.location, current.location)) return createRejected(tx, 'STALE_REVISION', latest);
      if (!verifiedTransition(verified, expected)) return createRejected(tx, 'TRANSITION_NOT_VERIFIED', latest);
      const moved = {
        ...latest,
        location: clone(request.to_location),
        revision: latest.revision + 1,
        updated_at: at,
      };
      const accepted = operationRecord({
        key: request.idempotency_key,
        digest,
        type: 'RECORD_CUSTODY_TRANSITION',
        accountId: request.account_id,
        instanceId: request.instance_id,
        status: 'ACCEPTED',
        code: null,
        item: moved,
        at,
      });
      tx.putItem(moved);
      return persistOperation(tx, accepted, 'CUSTODY_LOCATION_RECORDED');
    });
  }

  async function getAccountInventory(credential, accountId) {
    if (!validId(accountId)) throw new TypeError('invalid account id');
    await authorize(credential, 'READ_ACCOUNT_INVENTORY', accountId, {});
    return store.read().listItems(accountId).map(publicItem);
  }

  return Object.freeze({
    admitItem,
    recordCustodyTransition,
    getAccountInventory,
    createMarketplaceCustodyAdapter,
  });
}

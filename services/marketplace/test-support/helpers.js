import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createLocalSqliteStore } from '../src/local-development/sqliteStore.js';
import { createMarketplaceService } from '../src/service.js';

const directory = dirname(fileURLToPath(import.meta.url));

export function createTestStore(t) {
  const filename = join(directory, `marketplace-test-${process.pid}-${randomUUID()}.sqlite`);
  const store = createLocalSqliteStore(filename);
  const stores = [store];
  t.after(() => {
    for (const opened of stores) {
      try { opened.close(); } catch {}
    }
    for (const suffix of ['', '-wal', '-shm']) {
      try { rmSync(`${filename}${suffix}`, { force: true }); } catch {}
    }
  });
  return {
    store,
    filename,
    reopen() {
      const reopened = createLocalSqliteStore(filename);
      stores.push(reopened);
      return reopened;
    },
  };
}

export function createPorts(overrides = {}) {
  const clock = { now: () => '2026-01-01T00:00:00.000Z' };
  const authenticator = {
    authenticate: (credential) => credential && ({
      trusted: credential.trusted === true,
      id: credential.accountId,
      kind: credential.kind ?? 'player',
      permissions: ['marketplace.list', 'marketplace.search', 'marketplace.purchase', 'marketplace.cancel'],
    }),
  };
  const authorizer = { authorize: () => ({ allowed: true }) };
  return { clock, authenticator, authorizer, ...overrides };
}

export function createService(store, overrides = {}) {
  return createMarketplaceService({
    store,
    currencies: ['test-credit'],
    ...createPorts(),
    ...overrides,
  });
}

export function listingRequest(idempotencyKey = 'list-1', overrides = {}) {
  return {
    schema_version: '1',
    idempotency_key: idempotencyKey,
    asset: { definition_id: 'medkit', instance_id: 'item-1', ownership_revision: 'rev-1' },
    quantity: 1,
    currency_id: 'test-credit',
    unit_price_minor: 125,
    expires_at: null,
    ...overrides,
  };
}

export function purchaseRequest(listingId, revision, idempotencyKey = 'buy-1', overrides = {}) {
  return {
    schema_version: '1',
    idempotency_key: idempotencyKey,
    listing_id: listingId,
    state_revision: revision,
    quantity: 1,
    ...overrides,
  };
}

export function custodyPort() {
  return {
    reserveForMarketplace: async (request) => ({
      status: 'COMMITTED', custody_id: `custody:${request.listing_id}`,
      operation_id: request.operation_id, listing_id: request.listing_id,
      seller_account_id: request.seller_account_id,
      asset_definition_id: request.asset.definition_id,
      asset_instance_id: request.asset.instance_id,
      ownership_revision: request.asset.ownership_revision,
      quantity: request.quantity,
    }),
    verifyCustodyReceipt: async (receipt, expected) =>
      receipt?.status === 'COMMITTED' && receipt?.custody_id === `custody:${expected.listing_id}`
      && receipt?.operation_id === expected.operation_id,
    releaseMarketplaceCustody: async (request) => ({
      status: 'COMMITTED', operation_id: request.operation_id, listing_id: request.listing_id,
      custody_id: request.custody_id, seller_account_id: request.seller_account_id, quantity: request.quantity,
    }),
    verifyReleaseReceipt: async (receipt, expected) =>
      receipt?.status === 'COMMITTED' && receipt?.operation_id === expected.operation_id,
  };
}

export function settlementPort(overrides = {}) {
  return {
    settlement: {
      settleAtomically: async (transaction) => ({
        status: 'COMMITTED',
        atomic: true,
        settlement_id: `settlement:${transaction.operation_id}`,
        transaction_digest: transaction.transaction_digest,
        operation_id: transaction.operation_id,
        listing_id: transaction.listing_id,
        buyer_account_id: transaction.buyer_account_id,
        seller_account_id: transaction.seller_account_id,
        custody_id: transaction.custody_id,
        quantity: transaction.quantity,
        currency_id: transaction.currency_id,
        total_price_minor: transaction.total_price_minor,
      }),
    },
    settlementVerifier: {
      verifyReceipt: async (receipt, transaction) => receipt?.status === 'COMMITTED'
        && receipt?.atomic === true && receipt?.settlement_id === `settlement:${transaction.operation_id}`,
    },
    ...overrides,
  };
}

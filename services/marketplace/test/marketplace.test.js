import test from 'node:test';
import assert from 'node:assert/strict';
import { createTestStore, createService, listingRequest, purchaseRequest, custodyPort, settlementPort, createPorts } from '../test-support/helpers.js';

const seller = { trusted: true, accountId: 'seller-1' };
const buyer = { trusted: true, accountId: 'buyer-1' };
const serviceFor = (store, overrides = {}) => createService(store, overrides);

test('listing is private and pending until verified custody, then survives reopen', async (t) => {
  const { store, reopen } = createTestStore(t);
  const pending = await serviceFor(store).createListing(seller, listingRequest());
  assert.equal(pending.ok, false);
  assert.equal(pending.status, 'PENDING_CUSTODY');
  assert.equal((await serviceFor(store).search(buyer)).listings.length, 0);
  assert.equal((await serviceFor(store, { authorizer: { authorize: ({ action }) => ({ allowed: action !== 'marketplace.support.read' }) } }).getOperation(
    { ...buyer, accountId: 'other-account' }, pending.operation_id,
  )).code, 'FORBIDDEN');
  assert.equal((await serviceFor(store).retryPending(
    { ...buyer, accountId: 'other-account' }, pending.operation_id,
  )).code, 'FORBIDDEN');

  const reopened = reopen();
  const activated = await serviceFor(reopened, { inventory: custodyPort() }).retryPending(seller, pending.operation_id);
  assert.equal(activated.ok, true, JSON.stringify(activated));
  assert.equal(activated.status, 'ACTIVE');
  assert.equal(activated.replayed, true);
  assert.equal(activated.listing.seller_account_id, undefined);
  assert.equal((await serviceFor(reopened).search(buyer)).listings.length, 1);
});

test('idempotency binds the request and authority', async (t) => {
  const { store } = createTestStore(t);
  const service = serviceFor(store, { inventory: custodyPort() });
  const first = await service.createListing(seller, listingRequest());
  const changed = await service.createListing(seller, listingRequest('list-1', { unit_price_minor: 126 }));
  const otherSeller = await service.createListing({ ...seller, accountId: 'seller-2' }, listingRequest());
  assert.equal(first.status, 'ACTIVE');
  assert.deepEqual(changed, { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' });
  assert.deepEqual(otherSeller, { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' });
  assert.equal(store.read().listListings().length, 1);
});

test('purchase remains pending without settlement and commits only with verified atomic receipt', async (t) => {
  const { store } = createTestStore(t);
  const withCustody = serviceFor(store, { inventory: custodyPort() });
  const listing = await withCustody.createListing(seller, listingRequest());
  const request = purchaseRequest(listing.listing.listing_id, listing.listing.state_revision);
  const pending = await serviceFor(store).purchase(buyer, request);
  assert.equal(pending.ok, false);
  assert.equal(pending.status, 'PENDING_SETTLEMENT');
  assert.equal((await serviceFor(store).search(buyer)).listings.length, 0);

  const completed = await serviceFor(store, settlementPort()).retryPending(buyer, pending.operation_id);
  assert.equal(completed.ok, true);
  assert.equal(completed.status, 'COMMITTED');
  assert.equal(completed.listing.state, 'SOLD');
  assert.equal((await serviceFor(store, settlementPort()).purchase(buyer, request)).replayed, true);
});

test('unverified settlement response never becomes success', async (t) => {
  const { store } = createTestStore(t);
  const service = serviceFor(store, { inventory: custodyPort() });
  const listing = await service.createListing(seller, listingRequest());
  const request = purchaseRequest(listing.listing.listing_id, listing.listing.state_revision);
  const response = await serviceFor(store, {
    ...settlementPort({
      settlementVerifier: { verifyReceipt: async () => false },
    }),
  }).purchase(buyer, request);
  assert.equal(response.ok, false);
  assert.equal(response.status, 'PENDING_SETTLEMENT');
});

test('concurrent buyers cannot claim one listing or invoke settlement twice', async (t) => {
  const { store, reopen } = createTestStore(t);
  const listing = await serviceFor(store, { inventory: custodyPort() }).createListing(seller, listingRequest());
  let releaseSettlement;
  let calls = 0;
  const delayed = new Promise((resolve) => { releaseSettlement = resolve; });
  const ports = settlementPort({
    settlement: {
      settleAtomically: async (transaction) => {
        calls++;
        await delayed;
        return {
          status: 'COMMITTED', atomic: true, settlement_id: `settlement:${transaction.operation_id}`,
          transaction_digest: transaction.transaction_digest, operation_id: transaction.operation_id,
          listing_id: transaction.listing_id, buyer_account_id: transaction.buyer_account_id,
          seller_account_id: transaction.seller_account_id, custody_id: transaction.custody_id,
          quantity: transaction.quantity, currency_id: transaction.currency_id,
          total_price_minor: transaction.total_price_minor,
        };
      },
    },
  });
  const firstService = serviceFor(store, ports);
  const first = firstService.purchase(buyer, purchaseRequest(listing.listing.listing_id, 2, 'buy-1'));
  const second = await serviceFor(reopen(), ports).purchase(
    { ...buyer, accountId: 'buyer-2' }, purchaseRequest(listing.listing.listing_id, 2, 'buy-2'),
  );
  assert.equal(second.ok, false);
  assert.equal(second.code, 'LISTING_UNAVAILABLE');
  assert.equal(calls, 1);
  releaseSettlement();
  assert.equal((await first).status, 'COMMITTED');
});

test('cancellation remains pending until inventory confirms release', async (t) => {
  const { store } = createTestStore(t);
  const listed = await serviceFor(store, { inventory: custodyPort() }).createListing(seller, listingRequest());
  const request = {
    schema_version: '1',
    idempotency_key: 'cancel-1',
    listing_id: listed.listing.listing_id,
    state_revision: listed.listing.state_revision,
  };
  const pending = await serviceFor(store).cancelListing(seller, request);
  assert.equal(pending.status, 'PENDING_CANCELLATION');
  assert.equal(pending.ok, false);
  const cancelled = await serviceFor(store, { inventory: custodyPort() }).cancelListing(seller, request);
  assert.equal(cancelled.status, 'CANCELLED');
  assert.equal(cancelled.ok, true);
});

test('expiry is hidden immediately and terminal only after confirmed release', async (t) => {
  const { store } = createTestStore(t);
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const sellerService = serviceFor(store, { inventory: custodyPort(), clock });
  const listed = await sellerService.createListing(seller, listingRequest('expire-list', {
    expires_at: '2026-01-02T00:00:00.000Z',
  }));
  assert.equal((await sellerService.search(buyer)).listings.length, 1);
  now = '2026-01-03T00:00:00.000Z';
  assert.equal((await sellerService.search(buyer)).listings.length, 0);
  const expired = await sellerService.expireListing(
    { trusted: true, accountId: 'market-scheduler', kind: 'service' },
    {
      schema_version: '1', idempotency_key: 'expire-1',
      listing_id: listed.listing.listing_id, state_revision: listed.listing.state_revision,
    },
  );
  assert.equal(expired.ok, true);
  assert.equal(expired.status, 'EXPIRED');
});

test('invalid authentication and currency catalog fail closed', async (t) => {
  const { store } = createTestStore(t);
  const invalid = await serviceFor(store).createListing({ trusted: false, accountId: 'seller-1' }, listingRequest());
  assert.equal(invalid.code, 'UNAUTHENTICATED');
  assert.throws(() => createService(store, { currencies: [] }), /currency allowlist/);
  const noAuthz = createService(store, {
    ...createPorts({
      authenticator: { authenticate: () => ({ trusted: true, id: 'seller-1', kind: 'player', permissions: [] }) },
      authorizer: { authorize: () => ({ allowed: false }) },
    }),
  });
  assert.equal((await noAuthz.createListing(seller, listingRequest())).code, 'FORBIDDEN');
});

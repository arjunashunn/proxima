import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { DatabaseSync } from 'node:sqlite';
import { fileURLToPath } from 'node:url';
import { createTestStore, createService, listingRequest, purchaseRequest, custodyPort, settlementPort, createPorts } from '../test-support/helpers.js';
import { createLocalSqliteStore, LOCAL_MARKETPLACE_SCHEMA } from '../src/local-development/sqliteStore.js';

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

test('cancellation remains pending without a fenced release authority', async (t) => {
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
  const retry = await serviceFor(store, { inventory: custodyPort() }).cancelListing(seller, request);
  assert.equal(retry.status, 'PENDING_CANCELLATION');
  assert.equal(retry.ok, false);
});

test('expiry is hidden immediately and remains pending without fencing', async (t) => {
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
  assert.equal(expired.ok, false);
  assert.equal(expired.status, 'PENDING_EXPIRY');
});

test('expiry sweep retains pending custody with a stable service identity without fencing', async (t) => {
  const { store, reopen } = createTestStore(t);
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
  const listed = await serviceFor(store, { inventory: custodyPort(), clock }).createListing(
    seller,
    listingRequest('scheduled-expiry-list', { expires_at: '2026-01-02T00:00:00.000Z' }),
  );
  now = '2026-01-03T00:00:00.000Z';

  const noReleasePort = await serviceFor(store, { clock }).expireDueListings(
    scheduler, { schema_version: '1', limit: 10 },
  );
  assert.equal(noReleasePort.ok, false);
  assert.equal(noReleasePort.outcomes[0].status, 'PENDING_EXPIRY');
  const operationId = noReleasePort.outcomes[0].operation_id;
  assert.equal((await serviceFor(store).search(buyer)).listings.length, 0);

  let releaseCalls = 0;
  const inventory = custodyPort();
  const originalRelease = inventory.releaseMarketplaceCustody;
  inventory.releaseMarketplaceCustody = async (...args) => {
    releaseCalls++;
    return originalRelease(...args);
  };
  const reopened = reopen();
  const resumed = await serviceFor(reopened, { inventory, clock }).expireDueListings(
    scheduler, { schema_version: '1', limit: 10 },
  );
  assert.equal(resumed.ok, false);
  assert.equal(resumed.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(resumed.outcomes[0].operation_id, operationId);
  assert.equal(releaseCalls, 0);
  assert.equal((await serviceFor(reopened, { inventory, clock }).expireDueListings(
    scheduler, { schema_version: '1', limit: 10 },
  )).outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(releaseCalls, 0);
  assert.equal(reopened.read().getListing(listed.listing.listing_id).state, 'PENDING_EXPIRY');
});

test('expiry sweep enforces its batch bound and per-listing authorization', async (t) => {
  const { store } = createTestStore(t);
  const service = serviceFor(store);
  const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
  assert.equal((await service.expireDueListings(scheduler, { schema_version: '1', limit: 101 })).code,
    'INVALID_EXPIRY_SWEEP');

  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const listed = await serviceFor(store, { inventory: custodyPort(), clock }).createListing(
    seller, listingRequest('denied-expiry-list', { expires_at: '2026-01-02T00:00:00.000Z' }),
  );
  now = '2026-01-03T00:00:00.000Z';
  const denied = await serviceFor(store, {
    clock,
    authorizer: { authorize: ({ action }) => ({ allowed: action !== 'marketplace.expire' }) },
  }).expireDueListings(scheduler, { schema_version: '1', limit: 1 });
  assert.equal(denied.ok, false);
  assert.equal(denied.outcomes[0].code, 'FORBIDDEN');
  assert.equal(store.read().getListing(listed.listing.listing_id).state, 'ACTIVE');
});

test('expiry sweep authorization is checked before any discovery or cursor mutation', async () => {
  let pageReads = 0;
  let cursorWrites = 0;
  let storeReads = 0;
  let transactions = 0;
  const actions = [];
  const store = {
    read: () => { storeReads++; throw new Error('must not read before sweep authorization'); },
    transaction: () => { transactions++; throw new Error('must not write before sweep authorization'); },
    readExpirySweepPage: () => { pageReads++; throw new Error('must not discover'); },
    advanceExpirySweepCursor: () => { cursorWrites++; throw new Error('must not advance cursor'); },
  };
  const service = serviceFor(store, {
    authorizer: {
      authorize: ({ action }) => {
        actions.push(action);
        return { allowed: action !== 'marketplace.expire.sweep' };
      },
    },
  });
  const denied = await service.expireDueListings(
    { trusted: true, accountId: 'unauthorized-scheduler', kind: 'service' },
    { schema_version: '1', limit: 1 },
  );
  assert.deepEqual(denied, { ok: false, code: 'FORBIDDEN', outcomes: [] });
  assert.deepEqual(actions, ['marketplace.expire.sweep']);
  assert.equal(pageReads, 0);
  assert.equal(cursorWrites, 0);
  assert.equal(storeReads, 0);
  assert.equal(transactions, 0);
});

test('expiry sweep surfaces page and cursor store failures unchanged', async () => {
  for (const failingMethod of ['readExpirySweepPage', 'advanceExpirySweepCursor']) {
    const failure = new Error(`${failingMethod} failed`);
    const store = {
      read: () => ({}),
      transaction: () => {},
      readExpirySweepPage: () => {
        if (failingMethod === 'readExpirySweepPage') throw failure;
        return { listings: [{ listing_id: 'lst-page' }] };
      },
      advanceExpirySweepCursor: () => {
        if (failingMethod === 'advanceExpirySweepCursor') throw failure;
      },
    };
    const service = serviceFor(store);
    await assert.rejects(
      service.expireDueListings(
        { trusted: true, accountId: 'expiry-scheduler', kind: 'service' },
        { schema_version: '1', limit: 1 },
      ),
      (error) => error === failure,
    );
  }
});

test('expiry sweep limits listing discovery to the requested page size', async (t) => {
  const { store } = createTestStore(t);
  const clock = { now: () => '2026-01-01T00:00:00.000Z' };
  const service = serviceFor(store, { clock, inventory: custodyPort() });
  for (const suffix of ['a', 'b', 'c']) {
    await service.createListing(seller, listingRequest(`page-${suffix}`, {
      asset: { definition_id: 'medkit', instance_id: `page-item-${suffix}`, ownership_revision: `rev-${suffix}` },
      expires_at: '2026-01-02T00:00:00.000Z',
    }));
  }
  let discovered = 0;
  let cursorWrites = 0;
  const readPage = store.readExpirySweepPage.bind(store);
  const advanceCursor = store.advanceExpirySweepCursor.bind(store);
  store.readExpirySweepPage = (...args) => {
    const page = readPage(...args);
    discovered = page.listings.length;
    return page;
  };
  store.advanceExpirySweepCursor = (...args) => {
    cursorWrites++;
    return advanceCursor(...args);
  };
  const result = await service.expireDueListings(
    { trusted: true, accountId: 'expiry-scheduler', kind: 'service' },
    { schema_version: '1', limit: 1 },
  );
  assert.equal(result.ok, true);
  assert.deepEqual(result.outcomes, []);
  assert.equal(discovered, 1);
  assert.equal(cursorWrites, 1);
});

test('standalone expiry validation scans history despite bounded page discovery', async (t) => {
  const measurements = [];
  for (const size of [3, 12]) {
    const { store } = createTestStore(t);
    let now = '2026-01-01T00:00:00.000Z';
    const clock = { now: () => now };
    const service = serviceFor(store, { inventory: custodyPort(), clock });
    for (let i = 0; i < size; i++) {
      await service.createListing(seller, listingRequest(`work-${i}`, {
        asset: { definition_id: 'medkit', instance_id: `work-${i}`, ownership_revision: 'rev-1' },
        expires_at: '2026-01-02T00:00:00.000Z',
      }));
    }
    now = '2026-01-03T00:00:00.000Z';
    const queries = [];
    const original = DatabaseSync.prototype.prepare;
    DatabaseSync.prototype.prepare = function (sql) {
      const statement = original.call(this, sql);
      return new Proxy(statement, {
        get(target, key) {
          const value = Reflect.get(target, key, target);
          if (typeof value !== 'function') return value;
          if (key !== 'all' && key !== 'get') return value.bind(target);
          return (...args) => {
            const result = value.apply(target, args);
            queries.push({ sql, rows: key === 'all' ? result.length : Number(result !== undefined) });
            return result;
          };
        },
      });
    };
    try {
      const result = await service.expireDueListings(
        { trusted: true, accountId: 'expiry-scheduler', kind: 'service' },
        { schema_version: '1', limit: 1 },
      );
      assert.equal(result.outcomes.length, 1);
      assert.equal(result.outcomes[0].status, 'PENDING_EXPIRY');
    } finally {
      DatabaseSync.prototype.prepare = original;
    }
    assert.ok(queries.some(({ sql }) => /PRAGMA integrity_check/i.test(sql)));
    measurements.push(Object.fromEntries(['listings', 'operations', 'audit'].map((table) => [
      table, queries.filter(({ sql }) => new RegExp(`FROM marketplace_${table} ORDER BY`, 'i').test(sql))
        .reduce((sum, query) => sum + query.rows, 0),
    ])));
  }
  for (const table of ['listings', 'operations', 'audit']) {
    assert.ok(measurements[0][table] > 0);
    assert.ok(measurements[1][table] > measurements[0][table]);
  }
});

test('wrapped expiry page never repeats listings when limit exceeds population', async (t) => {
  const { store, reopen } = createTestStore(t);
  const service = serviceFor(store, { inventory: custodyPort() });
  for (let i = 0; i < 3; i++) await service.createListing(seller, listingRequest(`wrap-${i}`));
  const initial = store.readExpirySweepPage('scheduler', 3).listings;
  store.advanceExpirySweepCursor('scheduler', initial[0].listing_id, '2026-01-01T00:00:00.000Z');
  const page = reopen().readExpirySweepPage('scheduler', 100).listings;
  assert.deepEqual(page.map((listing) => listing.listing_id),
    [initial[1], initial[2], initial[0]].map((listing) => listing.listing_id));
});

test('expiry transaction rolls back incomplete changes', async (t) => {
  const { store } = createTestStore(t);
  const listing = await serviceFor(store, { inventory: custodyPort() }).createListing(seller, listingRequest());
  const before = store.read().getListing(listing.listing.listing_id);
  assert.throws(() => store.expiryTransaction((tx) => tx.putListing({
    ...before, state: 'PENDING_EXPIRY', state_revision: before.state_revision + 1,
  })), /invalid or corrupt/);
  assert.throws(() => store.expiryTransaction((tx) => tx.appendAudit({ sequence: 100 })), /invalid or corrupt/);
  assert.deepEqual(store.read().getListing(before.listing_id), before);
});

test('expiry reads reject a corrupt touched listing from another connection', async (t) => {
  const { store, filename } = createTestStore(t);
  const listed = await serviceFor(store, { inventory: custodyPort() }).createListing(seller, listingRequest());
  const external = new DatabaseSync(filename);
  try {
    external.prepare(`UPDATE marketplace_listings SET record = json_set(record, '$.unit_price_minor', 0)
      WHERE listing_id = ?`).run(listed.listing.listing_id);
  } finally {
    external.close();
  }
  assert.throws(() => store.getExpiryListing(listed.listing.listing_id), /invalid or corrupt/);
  assert.throws(() => store.readExpirySweepPage('scheduler', 1), /invalid or corrupt/);
});

test('concurrent unfenced expiry workers preserve one pending operation', async (t) => {
  const { store, reopen } = createTestStore(t);
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  await serviceFor(store, { inventory: custodyPort(), clock }).createListing(
    seller, listingRequest('expiry-race', { expires_at: '2026-01-02T00:00:00.000Z' }),
  );
  const other = reopen();
  now = '2026-01-03T00:00:00.000Z';
  const inventory = custodyPort();
  let calls = 0;
  inventory.releaseMarketplaceCustody = async () => { calls++; };
  const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
  const request = { schema_version: '1', limit: 1 };
  const [completed, second] = await Promise.all([
    serviceFor(store, { inventory, clock }).expireDueListings(scheduler, request),
    serviceFor(other, { inventory, clock }).expireDueListings(scheduler, request),
  ]);
  assert.equal(second.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(completed.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(completed.outcomes[0].operation_id, second.outcomes[0].operation_id);
  assert.equal(calls, 0);
  assert.equal(other.read().listAudit().filter((entry) => entry.event === 'MARKETPLACE_LISTING_EXPIRE_REQUESTED').length, 1);
});

test('local marketplace schema v1 upgrades transactionally for durable sweep cursors', async (t) => {
  const filename = fileURLToPath(new URL(`./marketplace-v1-${process.pid}-${randomUUID()}.sqlite`, import.meta.url));
  let store;
  t.after(() => {
    try { store?.close(); } catch {}
    for (const suffix of ['', '-wal', '-shm']) {
      try { rmSync(`${filename}${suffix}`, { force: true }); } catch {}
    }
  });

  const legacy = new DatabaseSync(filename);
  legacy.exec('PRAGMA application_id = 1297040460; PRAGMA user_version = 1');
  for (const statement of LOCAL_MARKETPLACE_SCHEMA.statements) {
    if (!statement.startsWith('CREATE TABLE marketplace_expiry_sweep_cursors')) legacy.exec(statement);
  }
  legacy.close();

  store = createLocalSqliteStore(filename);
  assert.deepEqual(store.readExpirySweepPage('expiry-scheduler', 1), {
    cursor_listing_id: null,
    listings: [],
  });
  const verify = new DatabaseSync(filename);
  assert.equal(verify.prepare('PRAGMA user_version').get().user_version, 2);
  assert.equal(verify.prepare(
    "SELECT COUNT(*) AS count FROM sqlite_schema WHERE name = 'marketplace_expiry_sweep_cursors'",
  ).get().count, 1);
  verify.close();
});

test('expiry sweep cursor avoids stuck-listing starvation and redacts forbidden outcomes', async (t) => {
  const { store, reopen } = createTestStore(t);
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
  const service = serviceFor(store, { inventory: custodyPort(), clock });
  const first = await service.createListing(seller, listingRequest('fair-expiry-a', {
    asset: { definition_id: 'medkit', instance_id: 'fair-item-a', ownership_revision: 'rev-a' },
    expires_at: '2026-01-02T00:00:00.000Z',
  }));
  const second = await service.createListing(seller, listingRequest('fair-expiry-b', {
    asset: { definition_id: 'medkit', instance_id: 'fair-item-b', ownership_revision: 'rev-b' },
    expires_at: '2026-01-02T00:00:00.000Z',
  }));
  const third = await service.createListing(seller, listingRequest('fair-expiry-c', {
    asset: { definition_id: 'medkit', instance_id: 'fair-item-c', ownership_revision: 'rev-c' },
    expires_at: '2026-01-02T00:00:00.000Z',
  }));
  now = '2026-01-03T00:00:00.000Z';

  const firstAttempt = await serviceFor(store, { clock }).expireDueListings(
    scheduler, { schema_version: '1', limit: 1 },
  );
  const sortedIds = [first, second, third].map((item) => item.listing.listing_id).sort();
  const stuckId = sortedIds[0];
  const laterId = sortedIds[1];
  const deniedId = sortedIds[2];
  assert.equal(firstAttempt.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(firstAttempt.outcomes[0].listing.listing_id, stuckId);

  const reopened = reopen();
  const denyThirdListing = {
    authorize: ({ action, payload }) => ({
      allowed: action !== 'marketplace.expire' || payload.listing_id !== deniedId,
    }),
  };
  const next = await serviceFor(reopened, {
    clock, inventory: custodyPort(), authorizer: denyThirdListing,
  }).expireDueListings(scheduler, { schema_version: '1', limit: 1 });
  assert.equal(next.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(next.outcomes[0].listing.listing_id, laterId);

  const denied = await serviceFor(reopened, {
    clock, inventory: custodyPort(), authorizer: denyThirdListing,
  }).expireDueListings(scheduler, { schema_version: '1', limit: 1 });
  assert.deepEqual(denied.outcomes, [{ ok: false, code: 'FORBIDDEN' }]);
  assert.equal(JSON.stringify(denied.outcomes).includes(deniedId), false);

  const wrapped = await serviceFor(reopened, { clock, inventory: custodyPort() }).expireDueListings(
    scheduler, { schema_version: '1', limit: 1 },
  );
  assert.equal(wrapped.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(wrapped.outcomes[0].listing.listing_id, stuckId);
  assert.equal(reopened.read().getListing(stuckId).state, 'PENDING_EXPIRY');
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

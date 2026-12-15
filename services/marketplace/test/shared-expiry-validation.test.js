import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createInventoryService } from '../../inventory/src/service.js';
import { createEconomyService } from '../../economy/src/service.js';
import { createLocalAtomicSaleStore } from '../src/local-development/atomicSaleStore.js';
import { createService, listingRequest, purchaseRequest } from '../test-support/helpers.js';

const seller = { trusted: true, accountId: 'seller-1' };
const buyer = { trusted: true, accountId: 'buyer-1' };
const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
const sweep = { schema_version: '1', limit: 1 };

async function fixture(t, extra = 0) {
  const filename = fileURLToPath(new URL(`./shared-expiry-${process.pid}-${randomUUID()}.sqlite`, import.meta.url));
  const opened = [];
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const custodyRelease = {
    credential: 'trusted', clock,
    authority: {
      authenticate: async () => ({ id: 'release-authority', kind: 'service', trusted: true,
        permissions: ['marketplace.release'] }),
      authorize: () => ({ allowed: true }),
    },
  };
  const open = (release = custodyRelease) => {
    const shared = createLocalAtomicSaleStore(filename, release ? { custodyRelease: release } : {});
    opened.push(shared);
    return shared;
  };
  t.after(() => {
    for (const shared of opened) { try { shared.close(); } catch {} }
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(`${filename}${suffix}`, { force: true });
  });
  const shared = open();
  const inventory = createInventoryService({
    store: shared.stores.inventory, clock,
    authority: {
      authenticate: async () => ({ id: 'inventory-authority', trusted: true }),
      authorize: async () => ({ allowed: true }),
    },
    verifier: {
      verifyItemAdmission: async ({ account_id, item }) => ({ verified: true, account_id, item }),
      verifyLocationTransition: async ({ expected }) => ({ verified: true, ...expected }),
    },
  });
  const economyConfig = {
    clock,
    authenticator: { authenticate: () => ({
      id: 'economy-authority', kind: 'reward_service', trusted: true, permissions: ['economy.issue', 'economy.transfer'],
    }) },
    authorizer: { authorize: () => ({ allowed: true }) },
    currencies: [{ currency_id: 'test-credit', max_balance_minor: 100000 }],
    policies: [{
      policy_id: 'reward', revision: '1', direction: 'CREDIT', currency_id: 'test-credit',
      max_amount_minor: 1000, permission: 'economy.issue', allowed_principal_kinds: ['reward_service'],
    }],
    transferPolicies: [{
      policy_id: 'sale', revision: '1', currency_id: 'test-credit', max_amount_minor: 1000,
      permission: 'economy.transfer', allowed_principal_kinds: ['reward_service'],
    }],
  };
  const economy = createEconomyService({ ...economyConfig, store: shared.stores.economy });
  for (let i = 0; i <= extra; i++) {
    const credited = economy.apply('trusted', {
      schema_version: '1', idempotency_key: `credit-${i}`, account_id: i ? `other-${i}` : buyer.accountId,
      currency_id: 'test-credit', policy_id: 'reward', policy_revision: '1',
      amount_minor: 500, source_reference: `reward:${i}`,
    });
    assert.equal(credited.status, 'COMMITTED');
  }
  const custody = inventory.createMarketplaceCustodyAdapter('trusted');
  const market = createService(shared.stores.marketplace, { inventory: custody, clock });
  const list = async (id, expiresAt = null) => {
    const admitted = await inventory.admitItem('trusted', {
      schema_version: '1', idempotency_key: `admit-${id}`, account_id: seller.accountId,
      item: { instance_id: `item-${id}`, definition_id: 'medkit', quantity: 1 },
      source_reference: { issuer: 'fixture', grant_id: `grant-${id}` },
    });
    assert.equal(admitted.accepted, true);
    const listed = await market.createListing(seller, listingRequest(`list-${id}`, {
      asset: { definition_id: 'medkit', instance_id: admitted.item.instance_id,
        ownership_revision: admitted.item.ownership_revision },
      expires_at: expiresAt,
    }));
    assert.equal(listed.status, 'ACTIVE');
    return listed.listing;
  };
  const due = await list('due', '2026-01-02T00:00:00.000Z');
  for (let i = 0; i < extra; i++) await list(`extra-${i}`);
  return { filename, shared, open, clock, market, list, due, inventory, economy, economyConfig, custodyRelease,
    advanceClock: () => { now = '2026-01-03T00:00:00.000Z'; } };
}

test('shared expiry page actually scans unrelated service histories', async (t) => {
  const counts = [];
  for (const extra of [0, 5]) {
    const { shared } = await fixture(t, extra);
    const original = DatabaseSync.prototype.prepare;
    const rows = new Map();
    DatabaseSync.prototype.prepare = function (sql) {
      const statement = original.call(this, sql);
      return new Proxy(statement, {
        get(target, key) {
          const value = Reflect.get(target, key, target);
          if (typeof value !== 'function') return value;
          if (key !== 'all') return value.bind(target);
          return (...args) => {
            const result = value.apply(target, args);
            for (const table of ['economy_ledger', 'inventory_audit', 'marketplace_audit']) {
              if (new RegExp(`FROM ${table}\\b`, 'i').test(sql)) {
                rows.set(table, (rows.get(table) ?? 0) + result.length);
              }
            }
            return result;
          };
        },
      });
    };
    try {
      assert.equal(shared.stores.marketplace.readExpirySweepPage(scheduler.accountId, 1).listings.length, 1);
    } finally {
      DatabaseSync.prototype.prepare = original;
    }
    counts.push(rows);
  }
  for (const table of ['economy_ledger', 'inventory_audit', 'marketplace_audit']) {
    assert.ok(counts[0].get(table) > 0, table);
    assert.ok(counts[1].get(table) > counts[0].get(table), table);
  }
});

for (const stage of ['discovery', 'cursor']) {
  test(`shared expiry revalidates after ${stage} when another connection corrupts a wallet`, async (t) => {
    const f = await fixture(t);
    f.advanceClock();
    const store = f.shared.stores.marketplace;
    const external = new DatabaseSync(f.filename);
    const method = stage === 'discovery' ? 'readExpirySweepPage' : 'advanceExpirySweepCursor';
    const original = store[method].bind(store);
    store[method] = (...args) => {
      const result = original(...args);
      external.prepare("UPDATE economy_balances SET balance_minor = 501 WHERE account_id = 'buyer-1'").run();
      return result;
    };
    try {
      await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local economy store/);
      assert.equal(external.prepare('SELECT COUNT(*) AS count FROM marketplace_expiry_sweep_cursors').get().count,
        stage === 'cursor' ? 1 : 0);
      assert.equal(external.prepare('SELECT state FROM marketplace_listings WHERE listing_id = ?')
        .get(f.due.listing_id).state, 'ACTIVE');
      assert.equal(external.prepare("SELECT COUNT(*) AS count FROM inventory_marketplace_operations WHERE operation_type = 'MARKETPLACE_RELEASE'")
        .get().count, 0);
      external.prepare("UPDATE economy_balances SET balance_minor = 500 WHERE account_id = 'buyer-1'").run();
    } finally {
      store[method] = original;
      external.close();
    }
    assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'EXPIRED');
  });
}

test('shared expiry retries after the atomic commit acknowledgement is lost', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const store = f.shared.stores.marketplace;
  const complete = store.completeCustodyRelease.bind(store);
  store.completeCustodyRelease = async (id) => { await complete(id); throw new Error('lost acknowledgement'); };
  const pending = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(pending.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.shared.stores.inventory.read().getItem('item-due').location.kind, 'account');
  const reopened = f.open();
  const resumed = createService(reopened.stores.marketplace, { clock: f.clock });
  const operation = reopened.stores.marketplace.read().getOperationById(pending.outcomes[0].operation_id);
  const replay = await resumed.expireListing(scheduler, {
    schema_version: '1', idempotency_key: operation.idempotency_key,
    listing_id: operation.listing_id, state_revision: operation.payload.state_revision,
  });
  assert.equal(replay.status, 'EXPIRED');
  assert.equal(replay.operation_id, pending.outcomes[0].operation_id);
  const completed = await resumed.expireDueListings(scheduler, sweep);
  assert.deepEqual(completed.outcomes, []);
  assert.equal(reopened.stores.inventory.read().listMarketplaceOperations()
    .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 1);
  assert.equal(reopened.stores.inventory.read().getItem('item-due').revision, 3);
});

test('shared expiry workers on separate connections reuse the custody release', async (t) => {
  const f = await fixture(t);
  const second = f.open();
  f.advanceClock();
  let unblock;
  let started;
  const entered = new Promise((resolve) => { started = resolve; });
  const wait = new Promise((resolve) => { unblock = resolve; });
  const ids = [];
  const complete = f.shared.stores.marketplace.completeCustodyRelease.bind(f.shared.stores.marketplace);
  f.shared.stores.marketplace.completeCustodyRelease = async (id) => {
    ids.push(id); started(); await wait; return complete(id);
  };
  const otherComplete = second.stores.marketplace.completeCustodyRelease.bind(second.stores.marketplace);
  second.stores.marketplace.completeCustodyRelease = async (id) => { ids.push(id); return otherComplete(id); };
  const first = createService(f.shared.stores.marketplace, { clock: f.clock })
    .expireDueListings(scheduler, sweep);
  await entered;
  let other;
  try {
    other = await createService(second.stores.marketplace, { clock: f.clock })
      .expireDueListings(scheduler, sweep);
  } finally {
    unblock();
  }
  const completed = await first;
  assert.equal(other.outcomes[0].status, 'EXPIRED');
  assert.equal(completed.outcomes[0].status, 'EXPIRED');
  assert.equal(ids.length, 2);
  assert.equal(ids[0], ids[1]);
  assert.equal(second.stores.inventory.read().listMarketplaceOperations()
    .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 1);
  assert.equal(second.stores.inventory.read().getItem('item-due').revision, 3);
});

test('shared store rejects unfenced Inventory release and unauthorized completion', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  f.custodyRelease.authority.authorize = () => ({ allowed: false });
  const pending = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(pending.outcomes[0].status, 'PENDING_EXPIRY');
  const listing = f.shared.stores.marketplace.read().getListing(f.due.listing_id);
  const operationId = pending.outcomes[0].operation_id;
  assert.throws(() => f.shared.stores.marketplace.expiryTransaction((tx) => tx.putListing({
    ...listing, state: 'EXPIRED', state_revision: listing.state_revision + 1,
  })), /shared custody release authority required/);
  const custody = f.inventory.createMarketplaceCustodyAdapter('trusted');
  await assert.rejects(custody.releaseMarketplaceCustody({
    operation_id: operationId, idempotency_key: `${operationId}:release`,
    listing_id: listing.listing_id, custody_id: listing.custody_id,
    seller_account_id: listing.seller_account_id, quantity: listing.quantity,
  }), /shared custody release authority required/);
  assert.equal(f.shared.stores.inventory.read().getMarketplaceCustodyByListing(listing.listing_id).state, 'HELD');
  assert.equal(f.shared.stores.inventory.read().getItem('item-due').location.kind, 'custody');
  f.custodyRelease.authority.authorize = () => ({ allowed: true });
  const recovered = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(recovered.outcomes[0].status, 'EXPIRED');
  assert.equal(recovered.outcomes[0].operation_id, operationId);
  assert.equal(f.shared.stores.inventory.read().getItem('item-due').location.kind, 'account');
});

test('shared release fails closed on invalid principal and asynchronous authorization', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const auth = f.custodyRelease.authority;
  const authenticate = auth.authenticate;
  const authorize = auth.authorize;
  auth.authenticate = async () => ({ id: 'release-authority', kind: 'player', trusted: true,
    permissions: ['marketplace.release'] });
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'PENDING_EXPIRY');
  auth.authenticate = authenticate;
  auth.authorize = async () => ({ allowed: true });
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.shared.stores.inventory.read().getMarketplaceCustodyByListing(f.due.listing_id).state, 'HELD');
  auth.authorize = authorize;
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'EXPIRED');
});

test('shared cancellation stays pending without authority and resumes atomically when configured', async (t) => {
  const f = await fixture(t);
  const unconfigured = f.open(null);
  const request = { schema_version: '1', idempotency_key: 'cancel-due',
    listing_id: f.due.listing_id, state_revision: f.due.state_revision };
  const pending = await createService(unconfigured.stores.marketplace, {
    clock: f.clock, inventory: f.inventory.createMarketplaceCustodyAdapter('trusted'),
  }).cancelListing(seller, request);
  assert.equal(pending.status, 'PENDING_CANCELLATION');
  assert.equal(unconfigured.stores.inventory.read().getMarketplaceCustodyByListing(f.due.listing_id).state, 'HELD');
  const completed = await f.market.cancelListing(seller, request);
  assert.equal(completed.status, 'CANCELLED');
  assert.equal(completed.operation_id, pending.operation_id);
  assert.equal(f.shared.stores.inventory.read().getItem('item-due').location.kind, 'account');
  assert.equal(f.shared.stores.inventory.read().getMarketplaceCustodyByListing(f.due.listing_id).state, 'RELEASED');
});

test('shared journey releases, relists the real item and preserves a pending purchase on reopen', async (t) => {
  const f = await fixture(t);
  const cancelled = await f.market.cancelListing(seller, {
    schema_version: '1', idempotency_key: 'journey-cancel',
    listing_id: f.due.listing_id, state_revision: f.due.state_revision,
  });
  assert.equal(cancelled.status, 'CANCELLED');
  const [item] = await f.inventory.getAccountInventory('trusted', seller.accountId);
  assert.equal(item.location.kind, 'account');
  assert.equal(item.revision, 3);
  const relisted = await f.market.createListing(seller, listingRequest('journey-relist', {
    asset: { definition_id: item.definition_id, instance_id: item.instance_id,
      ownership_revision: item.ownership_revision },
  }));
  assert.equal(relisted.status, 'ACTIVE');
  const purchase = await f.market.purchase(buyer, purchaseRequest(
    relisted.listing.listing_id, relisted.listing.state_revision, 'journey-buy',
  ));
  assert.equal(purchase.status, 'PENDING_SETTLEMENT');
  const reopened = f.open();
  assert.equal(reopened.stores.marketplace.read().getOperationById(purchase.operation_id).status, 'PENDING_SETTLEMENT');
  assert.equal(reopened.stores.inventory.read().getItem(item.instance_id).location.kind, 'custody');
});

test('shared release rechecks the pending intent after asynchronous authentication', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const authenticate = f.custodyRelease.authority.authenticate;
  let started;
  let unblock;
  const entered = new Promise((resolve) => { started = resolve; });
  const wait = new Promise((resolve) => { unblock = resolve; });
  f.custodyRelease.authority.authenticate = async (...args) => { started(); await wait; return authenticate(...args); };
  const attempt = f.market.expireDueListings(scheduler, sweep);
  await entered;
  const external = new DatabaseSync(f.filename);
  try {
    const original = external.prepare('SELECT state, record FROM marketplace_listings WHERE listing_id = ?')
      .get(f.due.listing_id);
    assert.equal(original.state, 'PENDING_EXPIRY');
    external.prepare(`UPDATE marketplace_listings SET state = 'ACTIVE',
      record = json_set(record, '$.state', 'ACTIVE', '$.state_revision', 4) WHERE listing_id = ?`).run(f.due.listing_id);
    unblock();
    await assert.rejects(attempt, /invalid or corrupt local marketplace store/);
    assert.equal(f.shared.stores.inventory.read().getItem('item-due').location.kind, 'custody');
    assert.equal(f.shared.stores.inventory.read().listMarketplaceOperations()
      .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 0);
    external.prepare('UPDATE marketplace_listings SET state = ?, record = ? WHERE listing_id = ?')
      .run(original.state, original.record, f.due.listing_id);
  } finally {
    unblock();
    external.close();
    f.custodyRelease.authority.authenticate = authenticate;
  }
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'EXPIRED');
});

test('a concurrent purchase cannot pass a claimed shared expiry', async (t) => {
  const f = await fixture(t);
  const other = f.open();
  f.advanceClock();
  const authenticate = f.custodyRelease.authority.authenticate;
  let started;
  let unblock;
  const entered = new Promise((resolve) => { started = resolve; });
  const wait = new Promise((resolve) => { unblock = resolve; });
  f.custodyRelease.authority.authenticate = async (...args) => { started(); await wait; return authenticate(...args); };
  const expiry = f.market.expireDueListings(scheduler, sweep);
  await entered;
  try {
    const purchase = await createService(other.stores.marketplace, { clock: f.clock })
      .purchase(buyer, purchaseRequest(f.due.listing_id, f.due.state_revision, 'competing-buy'));
    assert.equal(purchase.code, 'LISTING_UNAVAILABLE');
  } finally {
    unblock();
    f.custodyRelease.authority.authenticate = authenticate;
  }
  assert.equal((await expiry).outcomes[0].status, 'EXPIRED');
  assert.equal(other.stores.inventory.read().getItem('item-due').location.kind, 'account');
  assert.equal(other.stores.inventory.read().listMarketplaceOperations()
    .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 1);
});

test('process death during shared release rolls back custody and workflow together', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  f.custodyRelease.authority.authorize = () => ({ allowed: false });
  const pending = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(pending.outcomes[0].status, 'PENDING_EXPIRY');
  const operationId = pending.outcomes[0].operation_id;
  f.custodyRelease.authority.authorize = () => ({ allowed: true });
  f.shared.close();

  const moduleUrl = pathToFileURL(fileURLToPath(new URL('../src/local-development/atomicSaleStore.js', import.meta.url))).href;
  const script = `
    import { DatabaseSync } from 'node:sqlite';
    import { createLocalAtomicSaleStore } from ${JSON.stringify(moduleUrl)};
    const store = createLocalAtomicSaleStore(process.argv[1], { custodyRelease: {
      credential: 'trusted', clock: { now: () => '2026-01-03T00:00:00.000Z' },
      authority: { authenticate: async () => ({ id: 'release-authority', kind: 'service',
        trusted: true, permissions: ['marketplace.release'] }), authorize: () => ({ allowed: true }) },
    } });
    const prepare = DatabaseSync.prototype.prepare;
    DatabaseSync.prototype.prepare = function(sql) {
      const statement = prepare.call(this, sql);
      if (!/INSERT INTO marketplace_audit VALUES/i.test(sql)) return statement;
      return new Proxy(statement, { get(target, key) {
        if (key === 'run') return () => {
          process._rawDebug('RELEASE_WRITES_DONE');
          process.kill(process.pid, 'SIGKILL');
        };
        const value = Reflect.get(target, key, target);
        return typeof value === 'function' ? value.bind(target) : value;
      } });
    };
    await store.stores.marketplace.completeCustodyRelease(process.argv[2]);
    process.exit(92);
  `;
  const child = spawnSync(process.execPath, ['--input-type=module', '-e', script, f.filename, operationId],
    { encoding: 'utf8', timeout: 120000 });
  assert.match(child.stderr, /RELEASE_WRITES_DONE/);
  assert.ok(child.status === 1 || child.signal === 'SIGKILL', child.stderr || child.stdout);
  const reopened = f.open();
  assert.equal(reopened.stores.marketplace.read().getOperationById(operationId).status, 'PENDING_EXPIRY');
  assert.equal(reopened.stores.inventory.read().getMarketplaceCustodyByListing(f.due.listing_id).state, 'HELD');
  assert.equal(reopened.stores.inventory.read().getItem('item-due').location.kind, 'custody');
  assert.equal(reopened.stores.economy.read().getBalance(buyer.accountId, 'test-credit'), 500);
  assert.equal(reopened.stores.inventory.read().listMarketplaceOperations()
    .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 0);
  const result = await createService(reopened.stores.marketplace, { clock: f.clock }).expireDueListings(scheduler, sweep);
  assert.equal(result.outcomes[0].status, 'EXPIRED');
  assert.equal(result.outcomes[0].operation_id, operationId);
  assert.equal(reopened.stores.inventory.read().listMarketplaceOperations()
    .filter((operation) => operation.operation_type === 'MARKETPLACE_RELEASE').length, 1);
  assert.equal(reopened.stores.economy.read().getBalance(buyer.accountId, 'test-credit'), 500);
});

for (const kind of ['wallet', 'inventory']) {
  test(`shared sweep fails closed on unrelated ${kind} corruption and recovers after repair`, async (t) => {
    const f = await fixture(t, 1);
    f.advanceClock();
    const external = new DatabaseSync(f.filename);
    const damage = kind === 'wallet'
      ? "UPDATE economy_balances SET balance_minor = balance_minor + 1 WHERE account_id = 'other-1'"
      : "UPDATE inventory_items SET record = json_set(record, '$.quantity', 2) WHERE instance_id = 'item-extra-0'";
    const repair = kind === 'wallet'
      ? "UPDATE economy_balances SET balance_minor = balance_minor - 1 WHERE account_id = 'other-1'"
      : "UPDATE inventory_items SET record = json_set(record, '$.quantity', 1) WHERE instance_id = 'item-extra-0'";
    try {
      assert.equal(external.prepare(damage).run().changes, 1);
      assert.equal(external.prepare('PRAGMA integrity_check').get().integrity_check, 'ok');
      await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local (economy|inventory) store/);
      assert.equal(external.prepare('SELECT COUNT(*) AS count FROM marketplace_expiry_sweep_cursors').get().count, 0);
      assert.throws(() => f.open(), /invalid or corrupt local (economy|inventory) store/);
      assert.equal(external.prepare(repair).run().changes, 1);
    } finally {
      external.close();
    }
    const recovered = f.open();
    const inventory = createInventoryService({
      store: recovered.stores.inventory, clock: f.clock,
      authority: { authenticate: async () => ({ id: 'inventory-authority', trusted: true }),
        authorize: async () => ({ allowed: true }) },
      verifier: { verifyItemAdmission: async () => ({ verified: false }),
        verifyLocationTransition: async () => ({ verified: false }) },
    });
    const market = createService(recovered.stores.marketplace, {
      inventory: inventory.createMarketplaceCustodyAdapter('trusted'), clock: f.clock,
    });
    for (let i = 0; i < 2; i++) await market.expireDueListings(scheduler, sweep);
    assert.equal(recovered.stores.marketplace.read().getListing(f.due.listing_id).state, 'EXPIRED');
    assert.equal(recovered.stores.inventory.read().getItem('item-due').location.kind, 'account');
    assert.equal(recovered.stores.economy.read().getBalance('other-1', 'test-credit'), 500);
  });
}

test('shared expiry rejects an unrelated cross-sale mismatch on all connections until repaired', async (t) => {
  const f = await fixture(t);
  const soldListing = await f.list('sold');
  const settlement = f.shared.createSettlementAdapter({
    credential: 'trusted', economyCredential: 'trusted', economy: f.economyConfig, clock: f.clock,
    transferPolicy: { policy_id: 'sale', policy_revision: '1' },
    authority: {
      authenticate: async () => ({ id: 'sale-authority', kind: 'service', trusted: true,
        permissions: ['marketplace.settle'] }),
      authorize: () => ({ allowed: true }),
    },
  });
  const market = createService(f.shared.stores.marketplace, {
    clock: f.clock, inventory: f.inventory.createMarketplaceCustodyAdapter('trusted'), ...settlement,
  });
  const sold = await market.purchase(buyer, purchaseRequest(soldListing.listing_id, soldListing.state_revision, 'buy-sold'));
  assert.equal(sold.status, 'COMMITTED');
  assert.equal(f.shared.stores.economy.read().getBalance(buyer.accountId, 'test-credit'), 375);
  assert.equal(f.shared.stores.economy.read().getBalance(seller.accountId, 'test-credit'), 125);
  f.shared.stores.marketplace.advanceExpirySweepCursor(scheduler.accountId, soldListing.listing_id, f.clock.now());
  const second = f.open();
  assert.equal(second.stores.marketplace.readExpirySweepPage(scheduler.accountId, 1).listings[0].listing_id, f.due.listing_id);
  f.advanceClock();

  const external = new DatabaseSync(f.filename);
  try {
    const original = external.prepare('SELECT record FROM marketplace_operations WHERE operation_id = ?')
      .get(sold.operation_id).record;
    assert.equal(external.prepare(`UPDATE marketplace_operations
      SET record = json_set(record, '$.detail.transaction_digest', ?) WHERE operation_id = ?`)
      .run('0'.repeat(64), sold.operation_id).changes, 1);
    assert.equal(external.prepare('PRAGMA integrity_check').get().integrity_check, 'ok');
    await assert.rejects(f.market.expireDueListings(scheduler, sweep), /inconsistent atomic sale ownership\/currency\/workflow/);
    assert.throws(() => second.stores.marketplace.readExpirySweepPage(scheduler.accountId, 1),
      /inconsistent atomic sale ownership\/currency\/workflow/);
    assert.throws(() => f.open(), /inconsistent atomic sale ownership\/currency\/workflow/);
    assert.equal(external.prepare('SELECT cursor_listing_id FROM marketplace_expiry_sweep_cursors WHERE authority_id = ?')
      .get(scheduler.accountId).cursor_listing_id, soldListing.listing_id);
    assert.equal(external.prepare('UPDATE marketplace_operations SET record = ? WHERE operation_id = ?')
      .run(original, sold.operation_id).changes, 1);
  } finally {
    external.close();
  }
  const result = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(result.outcomes[0].status, 'EXPIRED');
  const reopened = f.open();
  assert.equal(reopened.stores.inventory.read().getItem('item-due').location.kind, 'account');
  assert.equal(reopened.stores.inventory.read().getItem('item-sold').owner_account_id, buyer.accountId);
  assert.equal(reopened.stores.economy.read().getBalance(buyer.accountId, 'test-credit'), 375);
  assert.equal(reopened.stores.economy.read().getBalance(seller.accountId, 'test-credit'), 125);
});

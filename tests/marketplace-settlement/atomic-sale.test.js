import assert from 'node:assert/strict';
import test from 'node:test';
import { spawn } from 'node:child_process';
import { DatabaseSync } from 'node:sqlite';
import { createLocalSqliteStore as inventoryStore, LOCAL_INVENTORY_SCHEMA } from '../../services/inventory/src/index.js';
import { createLocalSqliteStore as economyStore } from '../../services/economy/src/index.js';
import { createLocalSqliteStore as marketplaceStore } from '../../services/marketplace/src/index.js';
import { saleFixture, compose, saleConfig, fund, listOwnedItem, buy, pendingTransaction } from './sale-fixtures.js';

function assertHeld(context, listingId) {
  const listing = context.stores.marketplace.read().getListing(listingId);
  const item = context.stores.inventory.read().getItem(listing.asset.instance_id);
  assert.equal(item.owner_account_id, 'seller');
  assert.equal(item.location.kind, 'custody');
  assert.equal(item.revision, 2);
  assert.equal(context.stores.inventory.read().getMarketplaceCustodyByListing(listingId).state, 'HELD');
  assert.equal(context.stores.inventory.read().listMarketplaceDeliveries().length, 0);
  assert.equal(context.economy.getBalance('buyer', 'credits'), 500);
  assert.equal(context.economy.getBalance('seller', 'credits'), 0);
  assert.equal(context.economy.ledger().length, 1);
}

function assertSold(context, operationId, buyer = 'buyer') {
  const operation = context.stores.marketplace.read().getOperationById(operationId);
  const listing = context.stores.marketplace.read().getListing(operation.listing_id);
  const item = context.stores.inventory.read().getItem(listing.asset.instance_id);
  assert.equal(operation.status, 'COMMITTED');
  assert.equal(listing.state, 'SOLD');
  assert.equal(item.owner_account_id, buyer);
  assert.equal(item.location.kind, 'account');
  assert.equal(item.revision, 3);
  assert.equal(context.stores.inventory.read().getMarketplaceCustodyByListing(listing.listing_id).state, 'DELIVERED');
  assert.equal(context.stores.inventory.read().listMarketplaceDeliveries().length, 1);
  assert.equal(context.economy.getBalance(buyer, 'credits'), 375);
  assert.equal(context.economy.getBalance('seller', 'credits'), 125);
  assert.equal(context.economy.verifyAuditChain(), true);
}

test('actual shared authority commits ownership, balanced currency, listing, replay and all audits', async (t) => {
  const files = saleFixture(t);
  let context = files.open();
  assert.equal(fund(context).ok, true);
  const active = await listOwnedItem(context);
  assert.equal(active.status, 'ACTIVE');
  const request = buy(active.listing);
  const sold = await context.marketplace.purchase('buyer', request);
  assert.equal(sold.ok, true, JSON.stringify(sold));
  assertSold(context, sold.operation_id);
  assert.equal((await context.inventory.getAccountInventory('seller', 'seller')).length, 0);
  assert.equal((await context.inventory.getAccountInventory('buyer', 'buyer')).length, 1);
  assert.equal(context.economy.ledger().length, 3);
  assert.equal((await context.marketplace.purchase('buyer', request)).replayed, true);
  assert.equal((await context.marketplace.purchase('buyer', { ...request, quantity: 2 })).code, 'IDEMPOTENCY_KEY_CONFLICT');
  const transaction = pendingTransaction(context, sold.operation_id);
  const receipt = await context.ports.settlement.settleAtomically(transaction);
  assert.equal(context.ports.settlementVerifier.verifyReceipt(receipt, transaction), true);
  assert.equal(context.ports.settlementVerifier.verifyReceipt({ ...receipt, total_price_minor: 1 }, transaction), false);
  files.closeAll();
  context = files.open();
  assertSold(context, sold.operation_id);
  assert.equal((await context.marketplace.purchase('buyer', request)).status, 'COMMITTED');
  assert.equal(context.economy.ledger().length, 3);
});

test('the actual pending three-file journey migrates ownership/currency/workflow and freezes old writers', async (t) => {
  const files = saleFixture(t);
  const legacy = files.openLegacy();
  fund(legacy);
  const active = await listOwnedItem(legacy);
  const request = buy(active.listing);
  const pending = await legacy.marketplace.purchase('buyer', request);
  assert.equal(pending.status, 'PENDING_SETTLEMENT');
  legacy.stores.marketplace.close();
  const context = files.open({}, true);
  assertHeld(context, active.listing.listing_id);
  assert.throws(() => legacy.stores.inventory.read(), /invalid or corrupt/);
  assert.throws(() => legacy.economy.apply('source', { schema_version: '1', idempotency_key: 'late-grant',
    account_id: 'buyer', currency_id: 'credits', policy_id: 'verified-grant', policy_revision: '1',
    amount_minor: 1, source_reference: 'fixture:verified-fund:buyer' }), /invalid or corrupt/);
  const resumed = await context.marketplace.retryPending('buyer', pending.operation_id);
  assert.equal(resumed.status, 'COMMITTED', JSON.stringify(resumed));
  assertSold(context, pending.operation_id);
  for (const [name, factory] of Object.entries({ inventory: inventoryStore, economy: economyStore, marketplace: marketplaceStore })) {
    assert.throws(() => factory(files.legacyFiles[name]), /invalid or corrupt/);
  }
  files.closeAll();
  const reopened = files.open({}, true);
  assertSold(reopened, pending.operation_id);
  assert.equal((await reopened.marketplace.purchase('buyer', request)).replayed, true);
});

test('invalid joint legacy sale evidence aborts migration without redirecting or losing any source', async (t) => {
  const files = saleFixture(t);
  const legacy = files.openLegacy();
  fund(legacy);
  const active = await listOwnedItem(legacy);
  const pending = await legacy.marketplace.purchase('buyer', buy(active.listing));
  legacy.stores.marketplace.transaction((tx) => {
    const operation = tx.getOperationById(pending.operation_id);
    const listing = tx.getListing(active.listing.listing_id);
    // The old standalone workflow schema cannot prove currency or ownership.
    tx.putOperation({ ...operation, status: 'COMMITTED', code: null });
    tx.putListing({ ...listing, state: 'SOLD', state_revision: listing.state_revision + 1 });
    tx.appendAudit({ at: operation.created_at, event: 'MARKETPLACE_PURCHASE_COMMITTED',
      operation_id: operation.operation_id, operation_type: 'PURCHASE', status: 'COMMITTED',
      listing_id: listing.listing_id, authority_id: operation.authority_id, code: null });
  });
  files.closeAll();
  assert.throws(() => files.open({}, true), /without atomic delivery/);
  const reopened = files.openLegacy();
  assert.equal(reopened.economy.getBalance('buyer', 'credits'), 500);
  assert.equal(reopened.stores.inventory.read().getItem('sale-item').owner_account_id, 'seller');
  assert.equal(reopened.stores.marketplace.read().getListing(active.listing.listing_id).state, 'SOLD');
  const db = new DatabaseSync(files.filename);
  assert.equal(db.prepare("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all().length, 0);
  db.close();
});

test('Inventory v2 held/released history upgrades without loss and imports into the shared authority', async (t) => {
  const files = saleFixture(t);
  const legacy = files.openLegacy();
  const active = await listOwnedItem(legacy);
  const cancelled = await legacy.marketplace.cancelListing('seller', {
    schema_version: '1', idempotency_key: 'cancel-old', listing_id: active.listing.listing_id,
    state_revision: active.listing.state_revision,
  });
  assert.equal(cancelled.status, 'PENDING_CANCELLATION');
  assert.equal(legacy.stores.inventory.read().getMarketplaceCustodyByListing(active.listing.listing_id).state, 'HELD');
  const operation = legacy.stores.marketplace.read().getOperationById(cancelled.operation_id);
  const listing = legacy.stores.marketplace.read().getListing(operation.listing_id);
  // Recreate a pre-fencing, already released v2 history for migration compatibility.
  const release = await legacy.inventory.createMarketplaceCustodyAdapter('inventory-market').releaseMarketplaceCustody({
    operation_id: operation.operation_id, idempotency_key: `${operation.operation_id}:release`,
    listing_id: listing.listing_id, custody_id: listing.custody_id,
    seller_account_id: listing.seller_account_id, quantity: listing.quantity,
  });
  assert.equal(release.status, 'COMMITTED');
  legacy.stores.marketplace.transaction((tx) => {
    tx.putOperation({ ...operation, status: 'CANCELLED', code: null });
    tx.putListing({ ...listing, state: 'CANCELLED', state_revision: listing.state_revision + 1 });
    tx.appendAudit({ at: operation.updated_at, event: 'MARKETPLACE_LISTING_CANCELLED',
      operation_id: operation.operation_id, operation_type: operation.operation_type,
      status: 'CANCELLED', listing_id: listing.listing_id, authority_id: operation.authority_id, code: null });
  });
  const held = await listOwnedItem(legacy, 'held-item');
  const pending = await legacy.marketplace.cancelListing('seller', {
    schema_version: '1', idempotency_key: 'cancel-held', listing_id: held.listing.listing_id,
    state_revision: held.listing.state_revision,
  });
  assert.equal(pending.status, 'PENDING_CANCELLATION');
  assert.equal(legacy.stores.inventory.read().getMarketplaceCustodyByListing(held.listing.listing_id).state, 'HELD');
  const before = legacy.stores.inventory.read().getItem('sale-item');
  files.closeAll();
  const db = new DatabaseSync(files.legacyFiles.inventory);
  const rows = db.prepare('SELECT * FROM inventory_marketplace_reservations').all();
  const statements = LOCAL_INVENTORY_SCHEMA.statements.filter((sql) =>
    /^CREATE TABLE inventory_marketplace_reservations|^CREATE INDEX inventory_marketplace_by_instance|^CREATE TRIGGER inventory_marketplace_reservation_/.test(sql))
    .map((sql) => sql.replace("state IN ('HELD', 'RELEASED', 'DELIVERED')", "state IN ('HELD', 'RELEASED')")
      .replace("state IN ('RELEASED', 'DELIVERED') AND release_operation_id", "state = 'RELEASED' AND release_operation_id")
      .replace("NEW.state NOT IN ('RELEASED', 'DELIVERED')", "NEW.state != 'RELEASED'"));
  db.exec('BEGIN IMMEDIATE; DROP TABLE inventory_marketplace_reservations; DROP TABLE inventory_marketplace_deliveries');
  db.exec(statements.find((sql) => sql.startsWith('CREATE TABLE ')));
  for (const row of rows) db.prepare('INSERT INTO inventory_marketplace_reservations VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)')
    .run(row.listing_id, row.custody_id, row.reserve_operation_id, row.reserve_idempotency_key,
      row.owner_account_id, row.instance_id, row.state, row.release_operation_id, row.release_idempotency_key, row.record);
  for (const sql of statements.filter((sql) => !sql.startsWith('CREATE TABLE '))) db.exec(sql);
  db.exec('PRAGMA user_version = 2; COMMIT');
  db.close();
  const context = files.open({}, true);
  assert.deepEqual(context.stores.inventory.read().getItem('sale-item'), before);
  assert.equal(context.stores.inventory.read().getMarketplaceCustodyByListing(active.listing.listing_id).state, 'RELEASED');
  assert.equal(context.stores.marketplace.read().getListing(active.listing.listing_id).state, 'CANCELLED');
  const resumed = await context.marketplace.retryPending('seller', pending.operation_id);
  assert.equal(resumed.status, 'CANCELLED');
  assert.equal(resumed.operation_id, pending.operation_id);
  assert.equal(context.stores.inventory.read().getMarketplaceCustodyByListing(held.listing.listing_id).state, 'RELEASED');
  assert.equal(context.stores.inventory.read().getItem('held-item').revision, 3);
  files.closeAll();
  const reopened = files.open({}, true);
  assert.equal((await reopened.marketplace.retryPending('seller', pending.operation_id)).status, 'CANCELLED');
  assert.equal(reopened.stores.inventory.read().listMarketplaceOperations()
    .filter((entry) => entry.operation_type === 'MARKETPLACE_RELEASE' && entry.listing_id === held.listing.listing_id).length, 1);
});

for (const stage of ['currency', 'delivery', 'workflow']) {
  test(`failure after ${stage} writes rolls back every sale mutation and recovers after reopen`, async (t) => {
    const files = saleFixture(t);
    let context = files.open();
    fund(context);
    const active = await listOwnedItem(context);
    const name = { currency: 'economy', delivery: 'inventory', workflow: 'marketplace' }[stage];
    const store = context.stores[name];
    const original = store.transaction.bind(store);
    store.transaction = (callback) => original((tx) => callback({
      ...tx,
      ...(stage === 'currency' ? { commitTransfer(...args) {
        tx.commitTransfer(...args); throw new Error('failure after currency');
      } } : stage === 'delivery' ? { deliverMarketplaceItem(...args) {
        tx.deliverMarketplaceItem(...args); throw new Error('failure after delivery');
      } } : { appendAudit(entry) {
        tx.appendAudit(entry);
        if (entry.event === 'MARKETPLACE_PURCHASE_COMMITTED') throw new Error('failure after workflow');
      } }),
    }));
    const pending = await context.marketplace.purchase('buyer', buy(active.listing));
    assert.equal(pending.status, 'PENDING_SETTLEMENT', JSON.stringify(pending));
    assert.equal(pending.ok, false);
    assertHeld(context, active.listing.listing_id);
    assert.equal(context.stores.marketplace.read().getListing(active.listing.listing_id).state, 'PURCHASE_PENDING');
    files.closeAll();
    context = files.open();
    assert.equal((await context.marketplace.retryPending('buyer', pending.operation_id)).status, 'COMMITTED');
    assertSold(context, pending.operation_id);
    assert.equal(context.economy.ledger().length, 3);
  });
}

test('lost sale acknowledgement reopens to the single committed ownership and currency result', async (t) => {
  const files = saleFixture(t);
  let context = files.open();
  fund(context);
  const active = await listOwnedItem(context);
  const originalPorts = context.ports;
  const ports = { ...originalPorts, settlement: { async settleAtomically(transaction) {
    await originalPorts.settlement.settleAtomically(transaction);
    throw new Error('acknowledgement lost after commit');
  } } };
  const lost = await compose(context.stores, ports).marketplace.purchase('buyer', buy(active.listing));
  assert.equal(lost.ok, false);
  assert.equal(lost.status, 'PENDING_SETTLEMENT');
  assertSold(context, lost.operation_id);
  files.closeAll();
  context = files.open();
  const replay = await context.marketplace.retryPending('buyer', lost.operation_id);
  assert.equal(replay.ok, true);
  assertSold(context, lost.operation_id);
  assert.equal(context.economy.ledger().length, 3);
});

function childSale(filename, credential, request, crashStage) {
  return new Promise((resolve, reject) => {
    const child = spawn(process.execPath, ['--input-type=module', '-e', `
      import { openSale } from './sale-fixtures.js';
      const [filename, credential, input, crashStage] = process.argv.slice(1);
      const context = openSale(filename);
      if (crashStage) {
        const name = crashStage === 'currency' ? 'economy' : 'inventory';
        const store = context.stores[name];
        const original = store.transaction.bind(store);
        store.transaction = callback => original(tx => callback({
          ...tx,
          ...(crashStage === 'currency' ? { commitTransfer(...args) {
            tx.commitTransfer(...args); process.exit(0);
          } } : { deliverMarketplaceItem(...args) {
            tx.deliverMarketplaceItem(...args); process.exit(0);
          } }),
        }));
      }
      try { console.log(JSON.stringify(await context.marketplace.purchase(credential, JSON.parse(input)))); }
      finally { context.bundle.close(); }
    `, filename, credential, JSON.stringify(request), crashStage ?? ''], { cwd: new URL('.', import.meta.url) });
    let output = '';
    let errors = '';
    child.stdout.on('data', (chunk) => { output += chunk; });
    child.stderr.on('data', (chunk) => { errors += chunk; });
    child.on('error', reject);
    child.on('exit', (code) => {
      if (code !== 0) reject(new Error(errors));
      else if (crashStage) resolve(null);
      else { try { resolve(JSON.parse(output)); } catch (error) { reject(error); } }
    });
  });
}

test('independent real service processes serialize buyer races and same-key retries', { timeout: 30000 }, async (t) => {
  const files = saleFixture(t);
  let context = files.open();
  fund(context);
  fund(context, 'other-buyer');
  const active = await listOwnedItem(context);
  files.closeAll();
  const results = await Promise.all([
    childSale(files.filename, 'buyer', buy(active.listing, 'buyer-claim')),
    childSale(files.filename, 'other-buyer', buy(active.listing, 'other-claim')),
  ]);
  assert.equal(results.filter((result) => result.status === 'COMMITTED').length, 1);
  assert.equal(results.filter((result) => result.code === 'LISTING_UNAVAILABLE').length, 1);
  const winner = results.find((result) => result.status === 'COMMITTED');
  context = files.open();
  const operation = context.stores.marketplace.read().getOperationById(winner.operation_id);
  assertSold(context, winner.operation_id, operation.authority_id);
  assert.equal(context.economy.ledger().length, 4);
  files.closeAll();
  const same = await Promise.all([
    childSale(files.filename, operation.authority_id, buy(active.listing, operation.idempotency_key)),
    childSale(files.filename, operation.authority_id, buy(active.listing, operation.idempotency_key)),
  ]);
  assert.equal(same.every((result) => result.status === 'COMMITTED' && result.replayed), true);
  context = files.open();
  assert.equal(context.economy.ledger().length, 4);
});

test('simultaneous first-attempt same-key sales commit one delivery and two currency legs', { timeout: 30000 }, async (t) => {
  const files = saleFixture(t);
  let context = files.open();
  fund(context);
  const active = await listOwnedItem(context);
  files.closeAll();
  const results = await Promise.all([
    childSale(files.filename, 'buyer', buy(active.listing)),
    childSale(files.filename, 'buyer', buy(active.listing)),
  ]);
  assert.equal(results.every((result) => result.status === 'COMMITTED'), true);
  assert.equal(results[0].operation_id, results[1].operation_id);
  context = files.open();
  assertSold(context, results[0].operation_id);
  assert.equal(context.economy.ledger().length, 3);
});

for (const stage of ['currency', 'delivery']) {
  test(`process death after ${stage} writes recovers uncommitted sale without partial ownership/currency`, { timeout: 30000 }, async (t) => {
    const files = saleFixture(t);
    let context = files.open();
    fund(context);
    const active = await listOwnedItem(context);
    files.closeAll();
    await childSale(files.filename, 'buyer', buy(active.listing), stage);
    context = files.open();
    assertHeld(context, active.listing.listing_id);
    const pending = context.stores.marketplace.read().getOperation('sale-purchase');
    assert.equal(pending.status, 'PENDING_SETTLEMENT');
    assert.equal((await context.marketplace.retryPending('buyer', pending.operation_id)).status, 'COMMITTED');
    assertSold(context, pending.operation_id);
  });
}

test('service and player authority, exact intent and no detached currency/delivery are enforced', async (t) => {
  const files = saleFixture(t);
  const context = files.open({ credential: 'player' });
  fund(context);
  const active = await listOwnedItem(context);
  assert.equal((await context.marketplace.purchase('unknown', buy(active.listing))).code, 'UNAUTHENTICATED');
  assert.equal((await context.marketplace.purchase('seller', buy(active.listing))).code, 'SELF_PURCHASE');
  const pending = await context.marketplace.purchase('buyer', buy(active.listing));
  assert.equal(pending.status, 'PENDING_SETTLEMENT');
  assertHeld(context, active.listing.listing_id);
  const expected = pendingTransaction(context, pending.operation_id);
  await assert.rejects(context.inventory.createMarketplaceCustodyAdapter('inventory-market').releaseMarketplaceCustody({
    operation_id: pending.operation_id, idempotency_key: `${pending.operation_id}:release`,
    listing_id: expected.listing_id, custody_id: expected.custody_id,
    seller_account_id: 'seller', quantity: 1,
  }), /AUTHORIZATION_FAILED/);
  await assert.rejects(context.ports.settlement.settleAtomically(expected), /AUTHENTICATION_FAILED/);
  const good = context.bundle.createSettlementAdapter(saleConfig(context.stores));
  await assert.rejects(good.settlement.settleAtomically({ ...expected, seller_account_id: 'buyer' }), /SALE_INTENT_MISMATCH/);
  const denied = context.bundle.createSettlementAdapter(saleConfig(context.stores, {
    authority: { authenticate: () => ({ trusted: true, id: 'sale-service', kind: 'sale_service',
      permissions: ['marketplace.settle'] }), authorize: () => ({ allowed: false }) },
  }));
  await assert.rejects(denied.settlement.settleAtomically(expected), /AUTHORIZATION_FAILED/);
  assert.equal(context.economy.transfer('buyer', { schema_version: '1', idempotency_key: 'self-pay',
    from_account_id: 'seller', to_account_id: 'buyer', currency_id: 'credits', policy_id: 'sale-payment',
    policy_revision: '1', amount_minor: 125, source_reference: `marketplace:${pending.operation_id}` }).code, 'FORBIDDEN');
  assert.throws(() => context.economy.transfer('sale-service', { schema_version: '1',
    idempotency_key: expected.idempotency_key, from_account_id: 'buyer', to_account_id: 'seller',
    currency_id: 'credits', policy_id: 'sale-payment', policy_revision: '1',
    amount_minor: 125, source_reference: `marketplace:${pending.operation_id}` }), /shared authenticated sale/);
  assert.throws(() => context.stores.inventory.transaction((tx) => tx.deliverMarketplaceItem({})), /shared authenticated sale/);
  assertHeld(context, active.listing.listing_id);
  assert.throws(() => context.stores.marketplace.transaction((tx) => {
    const operation = tx.getOperationById(pending.operation_id);
    const listing = tx.getListing(active.listing.listing_id);
    tx.putOperation({ ...operation, status: 'COMMITTED', code: null });
    tx.putListing({ ...listing, state: 'SOLD', state_revision: listing.state_revision + 1 });
    tx.appendAudit({ at: operation.created_at, event: 'MARKETPLACE_PURCHASE_COMMITTED',
      operation_id: operation.operation_id, operation_type: operation.operation_type, status: 'COMMITTED',
      listing_id: listing.listing_id, authority_id: operation.authority_id, code: null });
  }), /without atomic delivery/);
  assert.throws(() => context.stores.economy.transaction(() => {
    try { context.stores.inventory.transaction((tx) => tx.deliverMarketplaceItem({})); } catch {}
  }), /aborted by a nested failure/);
  assertHeld(context, active.listing.listing_id);
  const sold = await compose(context.stores, good).marketplace.retryPending('buyer', pending.operation_id);
  assert.equal(sold.status, 'COMMITTED');
});

test('the shared currency capability rejects recipient substitution even during an authorized sale', async (t) => {
  const files = saleFixture(t);
  const context = files.open();
  fund(context);
  const active = await listOwnedItem(context);
  const store = context.stores.economy;
  const original = store.transaction.bind(store);
  store.transaction = (callback) => original((tx) => callback({
    ...tx, commitTransfer(transfer) {
      return tx.commitTransfer({ ...transfer, to_account_id: 'sale-service' });
    },
  }));
  const pending = await context.marketplace.purchase('buyer', buy(active.listing));
  assert.equal(pending.status, 'PENDING_SETTLEMENT');
  assertHeld(context, active.listing.listing_id);
  assert.equal(context.economy.getBalance('sale-service', 'credits'), 0);
});

test('insufficient funds rejects the sale without delivery and permits a fresh authorized funded attempt', async (t) => {
  const files = saleFixture(t);
  const context = files.open();
  const active = await listOwnedItem(context);
  const request = buy(active.listing);
  const rejected = await context.marketplace.purchase('buyer', request);
  assert.equal(rejected.status, 'REJECTED', JSON.stringify(rejected));
  assert.equal(rejected.ok, false);
  assert.equal(rejected.listing.state, 'ACTIVE');
  assert.equal(context.economy.ledger().length, 0);
  assert.equal(context.stores.inventory.read().getItem('sale-item').owner_account_id, 'seller');
  assert.equal(context.stores.inventory.read().listMarketplaceDeliveries().length, 0);
  fund(context);
  assert.equal((await context.marketplace.purchase('buyer', request)).status, 'REJECTED');
  const sold = await context.marketplace.purchase('buyer', buy(rejected.listing, 'funded-attempt'));
  assert.equal(sold.status, 'COMMITTED', JSON.stringify(sold));
  assertSold(context, sold.operation_id);
});

test('buyer can relist the delivered instance without duplicating item provenance or ownership', async (t) => {
  const context = saleFixture(t).open();
  fund(context);
  fund(context, 'other-buyer');
  const first = await context.marketplace.purchase('buyer', buy((await listOwnedItem(context)).listing));
  assert.equal(first.status, 'COMMITTED');
  const [owned] = await context.inventory.getAccountInventory('buyer', 'buyer');
  const relisted = await context.marketplace.createListing('buyer', { schema_version: '1',
    idempotency_key: 'relist', asset: { instance_id: owned.instance_id,
      definition_id: owned.definition_id, ownership_revision: owned.ownership_revision },
    quantity: 1, currency_id: 'credits', unit_price_minor: 125, expires_at: null });
  assert.equal(relisted.status, 'ACTIVE', JSON.stringify(relisted));
  const second = await context.marketplace.purchase('other-buyer', buy(relisted.listing, 'second-sale'));
  assert.equal(second.status, 'COMMITTED', JSON.stringify(second));
  const item = context.stores.inventory.read().getItem('sale-item');
  assert.equal(item.owner_account_id, 'other-buyer');
  assert.equal(item.revision, 5);
  assert.equal(context.stores.inventory.read().listMarketplaceDeliveries().length, 2);
  assert.equal(context.economy.ledger().length, 6);
  assert.equal(context.economy.getBalance('buyer', 'credits'), 500);
  assert.equal(context.economy.getBalance('seller', 'credits'), 125);
  assert.equal(context.economy.getBalance('other-buyer', 'credits'), 375);
});

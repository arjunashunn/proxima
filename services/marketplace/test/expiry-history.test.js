import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createInventoryService } from '../../inventory/src/service.js';
import { createLocalSqliteStore as createInventoryStore } from '../../inventory/src/sqlite-store.js';
import { createTestStore, createService, listingRequest, purchaseRequest, settlementPort } from '../test-support/helpers.js';

const seller = { trusted: true, accountId: 'seller-1' };
const buyer = { trusted: true, accountId: 'buyer-1' };
const scheduler = { trusted: true, accountId: 'expiry-scheduler', kind: 'service' };
const sweep = { schema_version: '1', limit: 1 };

async function fixture(t) {
  const { store, filename } = createTestStore(t);
  const inventoryFile = fileURLToPath(new URL(`./expiry-inventory-${process.pid}-${randomUUID()}.sqlite`, import.meta.url));
  const inventoryStore = createInventoryStore(inventoryFile);
  t.after(() => {
    inventoryStore.close();
    for (const suffix of ['', '-wal', '-shm']) rmSync(`${inventoryFile}${suffix}`, { force: true });
  });
  let now = '2026-01-01T00:00:00.000Z';
  const clock = { now: () => now };
  const inventory = createInventoryService({
    store: inventoryStore, clock,
    authority: {
      authenticate: async () => ({ id: 'trusted-inventory-service', trusted: true }),
      authorize: async () => ({ allowed: true }),
    },
    verifier: {
      verifyItemAdmission: async ({ account_id, item }) => ({ verified: true, account_id, item }),
      verifyLocationTransition: async ({ expected }) => ({ verified: true, ...expected }),
    },
  });
  const admitted = await inventory.admitItem('trusted', {
    schema_version: '1', idempotency_key: 'admit', account_id: seller.accountId,
    item: { instance_id: 'real-item', definition_id: 'medkit', quantity: 1 },
    source_reference: { issuer: 'fixture', grant_id: 'grant-1' },
  });
  assert.equal(admitted.accepted, true);
  const custody = inventory.createMarketplaceCustodyAdapter('trusted');
  let releases = 0;
  const port = { ...custody, releaseMarketplaceCustody: async (request) => {
    releases++;
    return custody.releaseMarketplaceCustody(request);
  } };
  const market = createService(store, { inventory: port, clock });
  const listed = await market.createListing(seller, listingRequest('list', {
    asset: { definition_id: 'medkit', instance_id: 'real-item', ownership_revision: admitted.item.ownership_revision },
    expires_at: '2026-01-02T00:00:00.000Z',
  }));
  assert.equal(listed.status, 'ACTIVE');
  return { store, filename, inventoryStore, port, market, clock, listed,
    releases: () => releases, advanceClock: () => { now = '2026-01-03T00:00:00.000Z'; } };
}

test('expiry rejects a forged active listing while its purchase is pending', async (t) => {
  const f = await fixture(t);
  const id = f.listed.listing.listing_id;
  const purchase = await f.market.purchase(buyer, purchaseRequest(id, f.listed.listing.state_revision, 'buy'));
  assert.equal(purchase.status, 'PENDING_SETTLEMENT');
  f.advanceClock();
  const external = new DatabaseSync(f.filename);
  try {
    const original = external.prepare('SELECT state, record FROM marketplace_listings WHERE listing_id = ?').get(id);
    assert.equal(original.state, 'PURCHASE_PENDING');
    const auditCount = external.prepare('SELECT COUNT(*) AS count FROM marketplace_audit').get().count;
    external.prepare(`UPDATE marketplace_listings SET state = 'ACTIVE',
      record = json_set(record, '$.state', 'ACTIVE', '$.state_revision', 4) WHERE listing_id = ?`).run(id);
    assert.equal(external.prepare('PRAGMA integrity_check').get().integrity_check, 'ok');
    await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local marketplace store/);
    await assert.rejects(f.market.expireListing(scheduler, {
      schema_version: '1', idempotency_key: 'manual-expire', listing_id: id, state_revision: 4,
    }), /invalid or corrupt local marketplace store/);
    assert.equal(f.releases(), 0);
    assert.equal(external.prepare('SELECT COUNT(*) AS count FROM marketplace_audit').get().count, auditCount);
    assert.equal(external.prepare('SELECT COUNT(*) AS count FROM marketplace_expiry_sweep_cursors').get().count, 0);
    assert.equal(f.inventoryStore.read().getMarketplaceCustodyByListing(id).state, 'HELD');
    assert.equal(f.inventoryStore.read().getItem('real-item').location.kind, 'custody');
    external.prepare('UPDATE marketplace_listings SET state = ?, record = ? WHERE listing_id = ?')
      .run(original.state, original.record, id);
  } finally {
    external.close();
  }
  const settlement = settlementPort();
  const settle = settlement.settlement.settleAtomically;
  settlement.settlement.settleAtomically = async (transaction) => ({ ...await settle(transaction), status: 'REJECTED' });
  settlement.settlementVerifier.verifyReceipt = async () => true;
  const rejected = await createService(f.store, { ...settlement, inventory: f.port, clock: f.clock })
    .retryPending(buyer, purchase.operation_id);
  assert.equal(rejected.status, 'REJECTED');
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.releases(), 0);
  assert.equal(f.inventoryStore.read().getItem('real-item').location.kind, 'custody');
});

test('unfenced cancellation never calls the real inventory release adapter', async (t) => {
  const f = await fixture(t);
  const id = f.listed.listing.listing_id;
  const cancelled = await f.market.cancelListing(seller, {
    schema_version: '1', idempotency_key: 'cancel', listing_id: id,
    state_revision: f.listed.listing.state_revision,
  });
  assert.equal(cancelled.status, 'PENDING_CANCELLATION');
  assert.equal(f.releases(), 0);
  assert.equal(f.inventoryStore.read().getMarketplaceCustodyByListing(id).state, 'HELD');
  assert.equal(f.inventoryStore.read().getItem('real-item').revision, 2);
});

test('expiry rejects a selected listing with an inconsistent prior operation and audit', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const external = new DatabaseSync(f.filename);
  try {
    const original = external.prepare('SELECT status, record FROM marketplace_operations WHERE operation_id = ?')
      .get(f.listed.operation_id);
    assert.equal(original.status, 'ACTIVE');
    external.prepare(`UPDATE marketplace_operations SET status = 'PENDING_CUSTODY',
      record = json_set(record, '$.status', 'PENDING_CUSTODY') WHERE operation_id = ?`).run(f.listed.operation_id);
    assert.equal(external.prepare('PRAGMA integrity_check').get().integrity_check, 'ok');
    await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local marketplace store/);
    assert.equal(f.releases(), 0);
    assert.equal(f.inventoryStore.read().getMarketplaceCustodyByListing(f.listed.listing.listing_id).state, 'HELD');
    external.prepare('UPDATE marketplace_operations SET status = ?, record = ? WHERE operation_id = ?')
      .run(original.status, original.record, f.listed.operation_id);
  } finally {
    external.close();
  }
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.releases(), 0);
});

test('expiry revalidates selected history after the pending transition and before release', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const external = new DatabaseSync(f.filename);
  const originalTransaction = f.store.expiryTransaction.bind(f.store);
  const original = external.prepare('SELECT status, record FROM marketplace_operations WHERE operation_id = ?')
    .get(f.listed.operation_id);
  let changed = false;
  f.store.expiryTransaction = (callback) => {
    const result = originalTransaction(callback);
    if (!changed) {
      changed = true;
      external.prepare(`UPDATE marketplace_operations SET status = 'PENDING_CUSTODY',
        record = json_set(record, '$.status', 'PENDING_CUSTODY') WHERE operation_id = ?`).run(f.listed.operation_id);
    }
    return result;
  };
  try {
    await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local marketplace store/);
    assert.equal(f.releases(), 0);
    assert.equal(f.inventoryStore.read().getMarketplaceCustodyByListing(f.listed.listing.listing_id).state, 'HELD');
    assert.equal(external.prepare('SELECT state FROM marketplace_listings WHERE listing_id = ?')
      .get(f.listed.listing.listing_id).state, 'PENDING_EXPIRY');
    external.prepare('UPDATE marketplace_operations SET status = ?, record = ? WHERE operation_id = ?')
      .run(original.status, original.record, f.listed.operation_id);
  } finally {
    f.store.expiryTransaction = originalTransaction;
    external.close();
  }
  const recovered = await f.market.expireDueListings(scheduler, sweep);
  assert.equal(recovered.outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.releases(), 0);
});

test('expiry rejects a rehashed but inconsistent selected-listing audit history', async (t) => {
  const f = await fixture(t);
  f.advanceClock();
  const external = new DatabaseSync(f.filename);
  try {
    const trigger = external.prepare("SELECT sql FROM sqlite_schema WHERE name = 'marketplace_audit_no_update'").get().sql;
    const original = external.prepare('SELECT sequence, record FROM marketplace_audit ORDER BY sequence').all();
    let previous = 'GENESIS';
    const altered = original.map((row, index) => {
      const { hash, ...body } = JSON.parse(row.record);
      if (index === 0) body.event = 'MARKETPLACE_LISTING_ACTIVATED';
      body.previous_hash = previous;
      previous = createHash('sha256').update(JSON.stringify(body)).digest('hex');
      return { sequence: row.sequence, record: JSON.stringify({ ...body, hash: previous }) };
    });
    const replaceAudit = (rows) => {
      external.exec('BEGIN IMMEDIATE; DROP TRIGGER marketplace_audit_no_update');
      const update = external.prepare('UPDATE marketplace_audit SET record = ? WHERE sequence = ?');
      for (const row of rows) update.run(row.record, row.sequence);
      external.exec(`${trigger}; COMMIT`);
    };
    replaceAudit(altered);
    assert.equal(external.prepare('PRAGMA integrity_check').get().integrity_check, 'ok');
    await assert.rejects(f.market.expireDueListings(scheduler, sweep), /invalid or corrupt local marketplace store/);
    assert.equal(f.releases(), 0);
    assert.equal(f.inventoryStore.read().getMarketplaceCustodyByListing(f.listed.listing.listing_id).state, 'HELD');
    replaceAudit(original);
  } finally {
    external.close();
  }
  assert.equal((await f.market.expireDueListings(scheduler, sweep)).outcomes[0].status, 'PENDING_EXPIRY');
  assert.equal(f.releases(), 0);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, rmSync } from 'node:fs';
import { join, relative } from 'node:path';
import { fileURLToPath } from 'node:url';
import { randomUUID } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import {
  createLocalSqliteStore, createSettlementService, fixedClock, staticAuthenticator, SUBMIT_PERMISSION,
} from '../src/index.js';

const result = (over = {}) => ({
  schema_version: '1', raid_id: 'raid-1', raid_instance_id: 'instance-1',
  account_id: 'account-1', character_id: 'character-1', server_id: 'server-1',
  server_sequence: 4, outcome: 'EXTRACTED', idempotency_key: 'key-1',
  loot: [{ item_id: 'item-1', definition_id: 'def-1', quantity: 2 }], ...over,
});
const authenticator = staticAuthenticator({
  good: { id: 'server-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] },
});
const service = (store, ports = {}) => createSettlementService({
  store, clock: fixedClock(), ids: { next: (prefix) => `${prefix}_${randomUUID()}` }, authenticator, allowUnboundLocalPrototype: true, ...ports,
});

function fixture(t) {
  // Scratch database stays in the allowed package directory and is removed after each test.
  const directory = join(relative(process.cwd(), fileURLToPath(new URL('..', import.meta.url))),
    `.sqlite-test-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'settlement.db');
  const stores = [];
  t.after(() => {
    for (const store of stores) store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  return { filename, open: () => {
    const store = createLocalSqliteStore(filename);
    stores.push(store);
    return store;
  } };
}

test('local SQLite reopens committed inventory, receipt, idempotency and audit', (t) => {
  const f = fixture(t);
  const first = f.open();
  const svc = service(first);
  const receipt = svc.settleRaidResult('good', result(), 'key-1');
  assert.equal(receipt.state, 'COMMITTED');
  const report = svc.reconcile();
  const audit = svc.auditLog();
  first.close();
  const reopened = f.open();
  const next = service(reopened);
  assert.deepEqual(next.reconcile(), report);
  assert.deepEqual(next.auditLog(), audit);
  assert.equal(next.verifyAuditChain(), true);
  const stableRead = reopened.read();
  const peer = f.open();
  const replay = service(peer).settleRaidResult('good', result(), 'key-1');
  assert.equal(replay.replayed, true);
  assert.equal(replay.settlement_id, receipt.settlement_id);
  assert.deepEqual(next.getInventory('account-1'), svcInventory(receipt.settlement_id));
  const second = next.settleRaidResult('good', result({
    raid_instance_id: 'instance-2', idempotency_key: 'key-2', loot: [],
  }), 'key-2');
  assert.equal(second.state, 'COMMITTED');
  assert.notEqual(second.settlement_id, receipt.settlement_id);
  assert.equal(stableRead.listSettlements().length, 1);
  assert.equal(service(peer).reconcile().totals.settlements, 2);
});

const svcInventory = (settlement_id) => [
  { item_id: 'item-1', definition_id: 'def-1', quantity: 2, settlement_id },
];

test('local SQLite preserves conflict quarantine and participant uniqueness across reopen', (t) => {
  const f = fixture(t);
  const first = f.open();
  service(first).settleRaidResult('good', result(), 'key-1');
  first.close();
  const second = f.open();
  const svc = service(second);
  assert.equal(svc.settleRaidResult('good', result({ loot: [] }), 'key-1').code, 'CONFLICTING_RESULT');
  assert.equal(svc.settleRaidResult('good', result({ idempotency_key: 'key-2' }), 'key-2').code, 'DUPLICATE_RESULT');
  const owned = svc.settleRaidResult('good', result({
    raid_instance_id: 'instance-2', account_id: 'account-2', idempotency_key: 'key-3',
    loot: [{ item_id: 'new-item', definition_id: 'def-1', quantity: 1 }, ...result().loot],
  }), 'key-3');
  assert.equal(owned.state, 'REJECTED');
  assert.equal(owned.reason, 'ITEM_ALREADY_OWNED');
  assert.deepEqual(svc.getInventory('account-2'), []);
  second.close();
  const next = service(f.open());
  assert.equal(next.quarantined().length, 2);
  assert.equal(next.reconcile().totals.settlements, 2);
  assert.equal(next.reconcile().consistent, true);
  assert.equal(next.verifyAuditChain(), true);
  assert.equal(next.settleRaidResult('good', result({
    raid_instance_id: 'instance-2', account_id: 'account-2', idempotency_key: 'key-3',
    loot: [{ item_id: 'new-item', definition_id: 'def-1', quantity: 1 }, ...result().loot],
  }), 'key-3').settlement_id, owned.settlement_id);
});

test('local SQLite rolls back failure after grants and audit, allowing a clean retry', (t) => {
  const f = fixture(t);
  const store = f.open();
  const broken = {
    transaction: (fn) => store.transaction((tx) => fn({
      ...tx, putSettlement: (rec) => { tx.putSettlement(rec); throw new Error('injected failure after write'); },
    })),
    read: () => store.read(),
  };
  assert.throws(() => service(broken).settleRaidResult('good', result(), 'key-1'), /injected failure/);
  const empty = service(store).reconcile();
  assert.equal(empty.totals.settlements, 0);
  assert.equal(empty.totals.audit_entries, 0);
  assert.deepEqual(store.read().getInventory('account-1'), []);
  assert.equal(store.read().getIdempotency('key-1'), undefined);
  assert.equal(store.read().findByParticipant('instance-1|account-1'), undefined);
  store.close();
  assert.equal(service(f.open()).settleRaidResult('good', result(), 'key-1').state, 'COMMITTED');
});

test('local SQLite constraints and synchronous transaction lifecycle fail closed', (t) => {
  const f = fixture(t);
  const store = f.open();
  const svc = service(store);
  const receipt = svc.settleRaidResult('good', result(), 'key-1');
  const before = svc.reconcile();
  assert.throws(() => store.transaction((tx) => tx.putIdempotency('key-1', {
    settlement_id: receipt.settlement_id, payload_digest: receipt.payload_digest,
  })), /UNIQUE/);
  assert.throws(() => store.transaction((tx) => tx.putIdempotency('new', {
    settlement_id: 'missing', payload_digest: 'a'.repeat(64),
  })), /invalid or corrupt/);
  assert.throws(() => store.transaction((tx) => tx.grantItems('account-1', result().loot, receipt.settlement_id)), /UNIQUE/);
  assert.throws(() => store.transaction((tx) => tx.grantItems('account-1', [
    { item_id: 'rogue', definition_id: 'def-1', quantity: 0 },
  ], receipt.settlement_id)), /CHECK/);
  let expired;
  assert.throws(() => store.transaction((tx) => {
    expired = tx;
    tx.appendAudit({ at: 'test', event: 'test' });
    return Promise.resolve();
  }), /synchronous/);
  assert.throws(() => expired.appendAudit({ at: 'test', event: 'test' }), /expired/);
  assert.throws(() => store.transaction(() => store.transaction(() => {})), /nested/);
  assert.throws(() => store.transaction(async () => {}), /synchronous/);
  assert.deepEqual(svc.reconcile(), before);
});

test('local SQLite persists only rejection audit for unauthorized submissions', (t) => {
  const f = fixture(t);
  const store = f.open();
  const svc = service(store);
  assert.equal(svc.settleRaidResult('unknown', result(), 'key-1').code, 'UNAUTHENTICATED');
  assert.equal(svc.settleRaidResult('good', result({ server_id: 'other' }), 'key-1').code, 'IDENTITY_MISMATCH');
  store.close();
  const next = service(f.open());
  assert.equal(next.reconcile().totals.settlements, 0);
  assert.deepEqual(next.getInventory('account-1'), []);
  assert.deepEqual(next.auditLog().map((a) => a.event), ['SETTLEMENT_REJECTED', 'SETTLEMENT_REJECTED']);
  assert.equal(next.verifyAuditChain(), true);
});

test('local SQLite refuses unrelated databases without replacing their data', (t) => {
  const f = fixture(t);
  const db = new DatabaseSync(f.filename);
  try { db.exec('CREATE TABLE unrelated(value TEXT); INSERT INTO unrelated VALUES (\'retain\')'); }
  finally { db.close(); }
  assert.throws(() => f.open(), /invalid or corrupt/);
  const existing = new DatabaseSync(f.filename);
  try { assert.equal(existing.prepare('SELECT value FROM unrelated').get().value, 'retain'); }
  finally { existing.close(); }
});

test('local SQLite rejects corrupt audit or grants on read and reopen', (t) => {
  for (const mutation of [
    "UPDATE audit SET record = json_set(record, '$.event', 'tampered') WHERE seq = 1",
    "UPDATE inventory SET record = json_set(record, '$.quantity', 99)",
    "DELETE FROM idempotency",
    'DELETE FROM audit',
    'PRAGMA user_version = 99',
  ]) {
    const f = fixture(t);
    const store = f.open();
    service(store).settleRaidResult('good', result(), 'key-1');
    const db = new DatabaseSync(f.filename);
    try { db.exec(mutation); } finally { db.close(); }
    assert.throws(() => store.read(), /invalid or corrupt/);
    assert.throws(() => service(store).settleRaidResult('good', result(), 'key-1'), /invalid or corrupt/);
    store.close();
    assert.throws(() => f.open(), /invalid or corrupt/);
  }
});

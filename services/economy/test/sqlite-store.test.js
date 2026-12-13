import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { randomUUID } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { createEconomyService } from '../src/service.js';
import { createLocalSqliteStore } from '../src/local-development/sqliteStore.js';

const packageDirectory = fileURLToPath(new URL('..', import.meta.url));
const policySet = [
  {
    policy_id: 'reward', revision: '1', direction: 'CREDIT', currency_id: 'credits',
    max_amount_minor: 100, permission: 'economy.issue', allowed_principal_kinds: ['reward_service'],
  },
];

function fixture(t) {
  const directory = join(packageDirectory, `.sqlite-test-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'economy.db');
  const stores = [];
  t.after(() => {
    for (const store of stores) store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  return {
    filename,
    open: () => {
      const store = createLocalSqliteStore(filename);
      stores.push(store);
      return store;
    },
  };
}

function service(store) {
  return createEconomyService({
    store,
    authenticator: { authenticate: () => ({
      id: 'quest-worker', kind: 'reward_service', trusted: true, permissions: ['economy.issue'],
    }) },
    authorizer: { authorize: () => ({ allowed: true }) },
    clock: { now: () => '2026-01-01T00:00:00.000Z' },
    currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
    policies: policySet,
  });
}

const request = {
  schema_version: '1',
  idempotency_key: 'persistent-op',
  account_id: 'account-2',
  currency_id: 'credits',
  policy_id: 'reward',
  policy_revision: '1',
  amount_minor: 42,
  source_reference: 'quest:terminal:1',
};

test('local SQLite persists operation, balance, ledger and audit atomically across reopen', (t) => {
  const file = fixture(t);
  const firstStore = file.open();
  const firstService = service(firstStore);
  const receipt = firstService.apply('credential', request);
  assert.equal(receipt.balance_minor, 42);
  assert.equal(firstService.verifyAuditChain(), true);
  firstStore.close();

  const reopened = file.open();
  const next = service(reopened);
  assert.equal(next.getBalance('account-2', 'credits'), 42);
  assert.equal(next.ledger().length, 1);
  assert.equal(next.apply('credential', request).operation_id, receipt.operation_id);
  assert.equal(next.verifyAuditChain(), true);
});

test('SQLite serializes independent connections and preserves exact idempotent balance', (t) => {
  const file = fixture(t);
  const first = service(file.open());
  const second = service(file.open());
  const a = first.apply('credential', request);
  const b = second.apply('credential', request);
  assert.equal(a.operation_id, b.operation_id);
  assert.equal(b.replayed, true);
  assert.equal(second.getBalance('account-2', 'credits'), 42);
  assert.equal(second.ledger().length, 1);
});

test('SQLite rolls back all writes after a failure within the transaction', (t) => {
  const file = fixture(t);
  const durable = file.open();
  const interruptedStore = {
    transaction: (callback) => durable.transaction((tx) => callback({
      ...tx,
      commitCommitted: (...args) => {
        tx.commitCommitted(...args);
        throw new Error('injected failure after SQLite writes');
      },
    })),
    read: () => durable.read(),
  };
  assert.throws(() => service(interruptedStore).apply('credential', request), /injected failure/);
  assert.equal(durable.read().getBalance('account-2', 'credits'), 0);
  assert.equal(durable.read().getOperation('persistent-op'), undefined);
  assert.equal(durable.read().listLedger().length, 0);
  assert.equal(durable.read().listAudit().length, 0);
  assert.equal(service(durable).apply('credential', request).balance_minor, 42);
});

test('unknown or altered SQLite schemas are rejected rather than recreated', (t) => {
  const file = fixture(t);
  const store = file.open();
  store.close();
  const db = new DatabaseSync(file.filename);
  db.exec('DROP TABLE economy_balances');
  db.close();
  assert.throws(() => createLocalSqliteStore(file.filename), /invalid or corrupt local economy store/);
});

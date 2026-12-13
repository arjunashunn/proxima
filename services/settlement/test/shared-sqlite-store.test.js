import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import {
  LOCAL_SETTLEMENT_SCHEMA, createLocalSqliteStore, createSettlementService,
  fixedClock, staticAuthenticator, SUBMIT_PERMISSION,
} from '../src/index.js';
import { LOCAL_MATCHMAKING_SCHEMA, createSqliteMatchmakingStore, createTransactionalMatchmaking } from '../../matchmaking/src/index.js';
import { setup, TEST_CONFIG } from '../../matchmaking/test/helpers.js';

// Test-only parent with the same synchronous, rollback-only nesting contract as
// the marketplace shared authority. It is not a matchmaking/settlement authority.
function openParent(filename) {
  const db = new DatabaseSync(filename);
  db.exec('PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = 0');
  const isNew = !db.prepare("SELECT name FROM sqlite_schema WHERE name = 'peer_state'").get();
  if (isNew) {
    db.exec('BEGIN IMMEDIATE');
    try {
      for (const sql of LOCAL_SETTLEMENT_SCHEMA.statements) db.exec(sql);
      for (const sql of LOCAL_MATCHMAKING_SCHEMA.statements) db.exec(sql);
      db.exec('CREATE TABLE peer_state (id INTEGER PRIMARY KEY, value INTEGER NOT NULL) STRICT; INSERT INTO peer_state VALUES (1, 0); COMMIT');
    } catch (error) {
      db.exec('ROLLBACK');
      db.close();
      throw error;
    }
  }
  const validators = new Map();
  let active = false;
  let writable = false;
  let rollbackOnly = false;
  return {
    database: db,
    version: (name) => ['settlement', 'matchmaking'].includes(name) ? 1 : undefined,
    initializeMatchmaking: isNew,
    register: (name, validate) => validators.set(name, validate),
    transaction(fn, write = true) {
      if (active) {
        try {
          if (write && !writable) throw new Error('read-only parent transaction');
          return fn();
        } catch (error) {
          rollbackOnly = true;
          throw error;
        }
      }
      active = true;
      writable = write;
      rollbackOnly = false;
      let begun = false;
      try {
        db.exec(write ? 'BEGIN IMMEDIATE' : 'BEGIN');
        begun = true;
        for (const validate of validators.values()) validate();
        const result = fn();
        if (result && typeof result.then === 'function') throw new TypeError('synchronous transaction required');
        if (rollbackOnly) throw new Error('parent transaction is rollback-only');
        for (const validate of validators.values()) validate();
        db.exec('COMMIT');
        return result;
      } catch (error) {
        if (begun) db.exec('ROLLBACK');
        throw error;
      } finally {
        active = false;
        writable = false;
      }
    },
    close: () => db.close(),
  };
}

function fixture(t) {
  const filename = join(fileURLToPath(new URL('..', import.meta.url)), `.shared-settlement-${randomUUID()}.db`);
  const resources = [];
  t.after(() => {
    for (const close of resources.reverse()) close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const open = () => {
    const parent = openParent(filename);
    const store = createLocalSqliteStore(filename, { shared: parent });
    let closed = false;
    const close = () => {
      if (!closed) { store.close(); parent.close(); closed = true; }
    };
    resources.push(close);
    return { parent, store, close };
  };
  return { filename, open, onClose: (close) => resources.push(close) };
}

const proposal = {
  schema_version: '1', raid_id: 'raid', raid_instance_id: 'instance', account_id: 'account',
  character_id: 'character', server_id: 'server', server_sequence: 1, outcome: 'EXTRACTED',
  idempotency_key: 'key', loot: [{ item_id: 'item', definition_id: 'definition', quantity: 1 }],
};
const authenticator = staticAuthenticator({
  credential: { id: 'server', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] },
});
const service = (store, options = {}) => createSettlementService({
  store, authenticator, clock: fixedClock(), ids: { next: () => `settlement_${randomUUID()}` }, ...options,
});

test('shared SQLite rolls back peer and settlement together and serializes another connection', (t) => {
  const f = fixture(t);
  const { parent, store, close } = f.open();
  const svc = service(store, { allowUnboundLocalPrototype: true });
  const peer = new DatabaseSync(f.filename);
  peer.exec('PRAGMA busy_timeout = 0');
  f.onClose(() => peer.close());

  assert.throws(() => parent.transaction(() => {
    parent.database.exec('UPDATE peer_state SET value = 1');
    assert.equal(svc.settleRaidResult('credential', proposal, 'key').state, 'COMMITTED');
    assert.equal(peer.prepare('SELECT value FROM peer_state').get().value, 0);
    assert.throws(() => peer.exec('UPDATE peer_state SET value = 2'), /locked|busy/i);
    throw new Error('abort both writes');
  }), /abort both writes/);
  assert.equal(peer.prepare('SELECT value FROM peer_state').get().value, 0);
  assert.equal(svc.reconcile().totals.settlements, 0);

  const receipt = parent.transaction(() => {
    parent.database.exec('UPDATE peer_state SET value = 3');
    return svc.settleRaidResult('credential', proposal, 'key');
  });
  assert.equal(receipt.state, 'COMMITTED');
  assert.equal(peer.prepare('SELECT value FROM peer_state').get().value, 3);
  close();
  const reopened = f.open();
  const replay = service(reopened.store, { allowUnboundLocalPrototype: true })
    .settleRaidResult('credential', proposal, 'key');
  assert.equal(replay.settlement_id, receipt.settlement_id);
  assert.equal(replay.replayed, true);
  assert.equal(reopened.store.read().getInventory('account').length, 1);
});

test('shared nested failure makes the whole transaction rollback-only', (t) => {
  const { parent, store } = fixture(t).open();
  let leaked;
  assert.throws(() => parent.transaction(() => {
    parent.database.exec('UPDATE peer_state SET value = 1');
    try {
      store.transaction((tx) => {
        leaked = tx;
        tx.appendAudit({ at: '2026-01-01', event: 'TEST' });
        throw new Error('nested failure');
      });
    } catch {}
  }), /rollback-only/);
  assert.throws(() => leaked.listAudit(), /expired/);
  assert.equal(parent.database.prepare('SELECT value FROM peer_state').get().value, 0);
  assert.equal(store.read().listAudit().length, 0);
});

test('shared adapter rejects asynchronous writes and writes in a read transaction', (t) => {
  const { parent, store } = fixture(t).open();
  assert.throws(() => store.transaction(async () => {}), /synchronous/);
  assert.throws(() => store.transaction(() => Promise.resolve()), /synchronous/);
  assert.throws(() => parent.transaction(() => store.transaction(() => {}), false), /read-only/);
  assert.equal(store.read().listAudit().length, 0);
});

test('shared store still denies unbound settlements and rejects incompatible schema versions', (t) => {
  const f = fixture(t);
  const { parent, store } = f.open();
  assert.equal(service(store).settleRaidResult('credential', proposal, 'key').code, 'BINDING_AUTHORIZER_ABSENT');
  assert.equal(store.read().getInventory('account').length, 0);
  assert.throws(() => createLocalSqliteStore(f.filename, { shared: { ...parent, version: () => 99 } }), /invalid or corrupt/);
});

test('real matchmaking and settlement stores share rollback and cross-connection fencing', (t) => {
  const f = fixture(t);
  const first = f.open();
  const openMatchmaking = (parent) => {
    const mmStore = createSqliteMatchmakingStore({ filename: f.filename, config: TEST_CONFIG, shared: parent });
    let closed = false;
    const close = () => { if (!closed) { mmStore.close(); closed = true; } };
    f.onClose(close);
    const fixture = setup({}, {}, ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store: mmStore }));
    return { ...fixture, close };
  };
  const m1 = openMatchmaking(first.parent);
  const server = m1.readyServer('s1');
  const allocation = m1.alloc(m1.mm.queue.createTicket(m1.ticketReq()).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = m1.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  server.admit({ token: grant.token, sessionId: 's-a1' });
  const request = { ...proposal, server_id: 's1', account_id: 'a1', character_id: 'c1' };
  const svc = service(first.store, {
    authenticator: staticAuthenticator({ credential: { id: 's1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] } }),
    allowUnboundLocalPrototype: true,
  });
  const second = f.open();
  const m2 = openMatchmaking(second.parent);
  const release = (mm) => mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release' });

  assert.throws(() => first.parent.transaction(() => {
    assert.throws(() => release(m2.mm), /locked|busy/i);
    assert.throws(() => m2.server('s1').start(), /locked|busy/i);
    release(m1.mm);
    assert.equal(svc.settleRaidResult('credential', request, 'key').state, 'COMMITTED');
    throw new Error('abort both services');
  }), /abort both services/);
  assert.equal(m2.mm.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.equal(second.store.read().listSettlements().length, 0);

  const receipt = first.parent.transaction(() => {
    release(m1.mm);
    return svc.settleRaidResult('credential', request, 'key');
  });
  assert.equal(m2.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.equal(second.store.read().getInventory('a1').length, 1);
  m1.close(); first.close();
  m2.close(); second.close();
  const reopened = f.open();
  const m3 = openMatchmaking(reopened.parent);
  assert.equal(m3.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.equal(reopened.store.read().getSettlement(receipt.settlement_id).state, 'COMMITTED');
});

test('shared matchmaking does not silently reinitialize missing state on reopen', (t) => {
  const f = fixture(t);
  const first = f.open();
  const mmStore = createSqliteMatchmakingStore({ filename: f.filename, config: TEST_CONFIG, shared: first.parent });
  mmStore.close();
  first.parent.database.exec('DELETE FROM mm_metadata');
  first.close();
  const reopened = f.open();
  assert.throws(() => createSqliteMatchmakingStore({ filename: f.filename, config: TEST_CONFIG, shared: reopened.parent }),
    /corrupt matchmaking metadata/);
});

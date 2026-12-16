import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { readFileSync, rmSync } from 'node:fs';
import { DatabaseSync } from 'node:sqlite';
import { RaidEventScheduler } from '../src/index.js';

const fullEvents = JSON.parse(readFileSync(new URL('../../../content/game/shipboard-events.json', import.meta.url)));
const gameplay = JSON.parse(readFileSync(new URL('../../../content/game/shipboard-catalog.json', import.meta.url)));
const raid = '1234567890abcdef1234567890abcdef';
const map = 'ship_maintenance_bay';
const events = {
  ...fullEvents,
  events: [fullEvents.events.find((entry) => entry.map_id === map)],
};
const digest = (value) => createHash('sha256').update(value).digest('hex');
const path = () => `raid-event-delivery-test-${randomUUID()}.sqlite`;
function cleanup(file) {
  for (const suffix of ['', '-wal', '-shm', '-journal']) rmSync(file + suffix, { force: true });
}

// Test receiver only: persists a simulated mutation and receipt in one transaction.
function fixtureReceiver(file) {
  const db = new DatabaseSync(file);
  db.exec(`CREATE TABLE received (
    transition_id TEXT PRIMARY KEY, binding_json TEXT NOT NULL, commit_id TEXT NOT NULL UNIQUE
  ) STRICT`);
  return {
    db,
    async execute(binding) {
      db.prepare(`INSERT INTO received VALUES (?, ?, ?) ON CONFLICT(transition_id) DO NOTHING`)
        .run(binding.transition_id, JSON.stringify(binding), `commit-${binding.transition_id}`);
      return { untrusted: 'response' };
    },
    async verifyCommitted(binding) {
      const row = db.prepare('SELECT * FROM received WHERE transition_id = ?').get(binding.transition_id);
      if (!row || row.binding_json !== JSON.stringify(binding)) return null;
      return { schema_version: 2, status: 'COMMITTED', transition_id: binding.transition_id,
        binding_digest: digest(row.binding_json), commit_id: row.commit_id,
        commit_digest: digest(`fixture:${row.binding_json}`), purpose: 'TRANSITION_DELIVERY_ONLY' };
    }
  };
}

test('outbox commits atomically with clock and rolls back on delivery-journal failure', () => {
  const scheduler = new RaidEventScheduler(':memory:', events, gameplay);
  try {
    const e = scheduler.create(raid, map).events[0];
    scheduler.db.exec(`CREATE TRIGGER fail_delivery BEFORE INSERT ON raid_event_delivery
      BEGIN SELECT RAISE(ABORT, 'outbox unavailable'); END`);
    assert.throws(() => scheduler.advance(raid, e.warning_ms, 0), /outbox unavailable/);
    assert.equal(scheduler.snapshot(raid).elapsed_ms, 0);
    assert.deepEqual(scheduler.history(raid), []);
    assert.deepEqual(scheduler.deliveryStatus(raid), []);
    scheduler.db.exec('DROP TRIGGER fail_delivery');
    scheduler.advance(raid, e.warning_ms, 0);
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'PENDING');
  } finally { scheduler.close(); }
});

test('unavailable and unverified receiver cannot acknowledge; lost response recovers without duplicate mutation', async () => {
  const journal = path(), receiverFile = path();
  let scheduler = new RaidEventScheduler(journal, events, gameplay);
  const receiver = fixtureReceiver(receiverFile);
  try {
    const event = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, event.warning_ms, 0);
    await assert.rejects(scheduler.deliverNext(raid, null), /receiver unavailable/);
    const unverified = { execute: async () => ({}), verifyCommitted: async () => ({
      schema_version: 1, status: 'COMMITTED', transition_id: 'wrong', binding_digest: '0'.repeat(64),
      commit_id: 'not-real', commit_digest: '0'.repeat(64)
    }) };
    await assert.rejects(scheduler.deliverNext(raid, unverified), /receipt unverified/);
    const legacy = {
      execute: async (binding) => receiver.execute(binding),
      verifyCommitted: async (binding, response) => {
        const { purpose, ...proof } = await receiver.verifyCommitted(binding, response);
        return { ...proof, schema_version: 1 };
      }
    };
    await assert.rejects(scheduler.deliverNext(raid, legacy), /receipt unverified/);
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'PENDING');
    const lostResponse = {
      execute: async (binding) => { await receiver.execute(binding); throw new Error('connection lost'); },
      verifyCommitted: receiver.verifyCommitted
    };
    await assert.rejects(scheduler.deliverNext(raid, lostResponse), /connection lost/);
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'PENDING');
    scheduler.close();
    scheduler = new RaidEventScheduler(journal, events, gameplay);
    const receipt = await scheduler.deliverNext(raid, receiver);
    assert.equal(receipt.status, 'COMMITTED');
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'ACKNOWLEDGED');
    assert.equal(receiver.db.prepare('SELECT COUNT(*) AS n FROM received').get().n, 1);
    assert.equal(await scheduler.deliverNext(raid, receiver), null);
    scheduler.close();
    scheduler = new RaidEventScheduler(journal, events, gameplay);
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'ACKNOWLEDGED');
    assert.deepEqual(scheduler.deliveryReceipt(raid, receipt.transition_id), receipt);
  } finally {
    scheduler.close();
    receiver.db.close();
    cleanup(journal);
    cleanup(receiverFile);
  }
});

test('historical informational transitions are not delivered and missing outbox rows fail closed', async () => {
  const file = path();
  let scheduler = new RaidEventScheduler(file, events, gameplay);
  try {
    const event = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, event.warning_ms, 0);
    scheduler.close();
    const legacy = new DatabaseSync(file);
    legacy.exec('DROP TABLE raid_event_delivery; DROP TABLE raid_event_delivery_upgrades');
    legacy.close();
    scheduler = new RaidEventScheduler(file, events, gameplay);
    scheduler.create(raid, map);
    assert.equal(scheduler.deliveryStatus(raid)[0].status, 'HISTORICAL');
    scheduler.advance(raid, event.start_ms, 1);
    assert.deepEqual(scheduler.deliveryStatus(raid).map((r) => r.status), ['HISTORICAL', 'PENDING']);
    scheduler.db.prepare("DELETE FROM raid_event_delivery WHERE status = 'PENDING'").run();
    assert.throws(() => scheduler.deliveryStatus(raid), /journal mismatch/);
    await assert.rejects(scheduler.deliverNext(raid, {
      execute: async () => {}, verifyCommitted: async () => {}
    }), /journal mismatch/);
    assert.throws(() => scheduler.advance(raid, event.end_ms, 2), /journal mismatch/);
  } finally {
    scheduler.close();
    cleanup(file);
  }
});

test('concurrent retries converge and a receiver commit cannot acknowledge another transition', async () => {
  const file = path(), receiverFile = path();
  const scheduler = new RaidEventScheduler(file, events, gameplay);
  const receiver = fixtureReceiver(receiverFile);
  try {
    const event = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, event.start_ms, 0);
    const [first, second] = await Promise.all([
      scheduler.deliverNext(raid, receiver), scheduler.deliverNext(raid, receiver)
    ]);
    assert.deepEqual(first, second);
    assert.equal(receiver.db.prepare('SELECT COUNT(*) AS n FROM received').get().n, 1);
    const reusedCommit = {
      execute: async () => ({}),
      verifyCommitted: async (binding) => ({
        schema_version: 2, status: 'COMMITTED', transition_id: binding.transition_id,
        binding_digest: digest(JSON.stringify(binding)), commit_id: first.commit_id,
        commit_digest: first.commit_digest, purpose: 'TRANSITION_DELIVERY_ONLY'
      })
    };
    await assert.rejects(scheduler.deliverNext(raid, reusedCommit), /UNIQUE constraint failed/);
    assert.deepEqual(scheduler.deliveryStatus(raid).map((r) => r.status), ['ACKNOWLEDGED', 'PENDING']);
  } finally {
    scheduler.close();
    receiver.db.close();
    cleanup(file);
    cleanup(receiverFile);
  }
});

test('a clock advance during delivery leaves the receipt pending for reconciliation', async () => {
  const file = path(), receiverFile = path();
  const scheduler = new RaidEventScheduler(file, events, gameplay);
  const receiver = fixtureReceiver(receiverFile);
  try {
    const event = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, event.warning_ms, 0);
    const racing = {
      execute: async (binding) => {
        const result = await receiver.execute(binding);
        scheduler.advance(raid, event.start_ms, 1);
        return result;
      },
      verifyCommitted: receiver.verifyCommitted
    };
    await assert.rejects(scheduler.deliverNext(raid, racing), /clock advanced/);
    assert.deepEqual(scheduler.deliveryStatus(raid).map((r) => r.status), ['PENDING', 'PENDING']);
    await scheduler.deliverNext(raid, receiver);
    assert.equal(receiver.db.prepare('SELECT COUNT(*) AS n FROM received').get().n, 1);
  } finally {
    scheduler.close();
    receiver.db.close();
    cleanup(file);
    cleanup(receiverFile);
  }
});

test('previously stored version 1 delivery receipts remain readable after restart', async () => {
  const file = path(), receiverFile = path();
  let scheduler = new RaidEventScheduler(file, events, gameplay);
  const receiver = fixtureReceiver(receiverFile);
  try {
    const event = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, event.warning_ms, 0);
    const receipt = await scheduler.deliverNext(raid, receiver);
    const { purpose, ...oldReceipt } = receipt;
    oldReceipt.schema_version = 1;
    scheduler.db.prepare('UPDATE raid_event_delivery SET receipt_json = ? WHERE transition_id = ?')
      .run(JSON.stringify(oldReceipt), receipt.transition_id);
    scheduler.close();
    scheduler = new RaidEventScheduler(file, events, gameplay);
    assert.deepEqual(scheduler.deliveryReceipt(raid, receipt.transition_id), oldReceipt);
  } finally {
    scheduler.close();
    receiver.db.close();
    cleanup(file);
    cleanup(receiverFile);
  }
});

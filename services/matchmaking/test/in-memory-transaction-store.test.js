import test from 'node:test';
import assert from 'node:assert/strict';
import { createInMemoryTransactionStore } from '../src/index.js';

test('state and events commit together; thrown errors roll back both', () => {
  const store = createInMemoryTransactionStore({ ticket: 'QUEUED', grantUsed: false });
  assert.throws(() => store.transact(({ state, emit }) => {
    state.ticket = 'MATCHED';
    state.grantUsed = true;
    emit({ type: 'matched' });
    throw new Error('injected failure');
  }), /injected failure/);
  assert.deepEqual(store.read(), { ticket: 'QUEUED', grantUsed: false });
  assert.deepEqual(store.pendingEvents(), []);

  const result = store.transact(({ state, emit }) => {
    state.ticket = 'MATCHED';
    emit({ type: 'matched' });
    return { allocation: 'reserved' };
  });
  assert.deepEqual(result, { allocation: 'reserved' });
  assert.equal(store.read().ticket, 'MATCHED');
  assert.deepEqual(store.pendingEvents().map((entry) => entry.event.type), ['matched']);
});

test('a committed denial is an outcome, not a rollback', () => {
  const store = createInMemoryTransactionStore({ ticket: 'QUEUED' });
  const outcome = store.transact(({ state, emit }) => {
    state.ticket = 'FAILED';
    emit({ type: 'ticket_failed', reason: 'IDENTITY_INVALID' });
    return { ok: false, code: 'IDENTITY_INVALID' };
  });
  assert.deepEqual(outcome, { ok: false, code: 'IDENTITY_INVALID' });
  assert.equal(store.read().ticket, 'FAILED');
  assert.equal(store.pendingEvents()[0].event.reason, outcome.code);
});

test('publication acknowledges only successes; failed event retries in order with the same ID', () => {
  const store = createInMemoryTransactionStore({});
  store.transact(({ emit }) => {
    emit({ type: 'first' });
    emit({ type: 'second' });
    emit({ type: 'third' });
  });
  const original = store.pendingEvents();
  const delivered = [];
  assert.throws(() => store.publish((entry) => {
    delivered.push(entry);
    if (entry.event.type === 'second') throw new Error('published but acknowledgement lost');
  }), /acknowledgement lost/);
  assert.deepEqual(delivered.map((entry) => entry.event.type), ['first', 'second']);
  assert.deepEqual(store.pendingEvents().map((entry) => entry.eventId), original.slice(1).map((entry) => entry.eventId));
  const retry = [];
  assert.equal(store.publish((entry) => retry.push(entry)), 2);
  assert.deepEqual(retry.map((entry) => entry.event.type), ['second', 'third']);
  assert.equal(retry[0].eventId, delivered[1].eventId);
  assert.deepEqual(store.pendingEvents(), []);
});

test('IDs are ordered, store-scoped and unaffected by rolled-back transactions', () => {
  const store = createInMemoryTransactionStore({});
  assert.throws(() => store.transact(({ emit }) => { emit('discarded'); throw new Error('rollback'); }));
  store.transact(({ emit }) => { emit('a'); emit('b'); });
  const first = store.pendingEvents();
  assert.deepEqual(first.map((entry) => entry.sequence), [1, 2]);
  assert.notEqual(first[0].eventId, first[1].eventId);
  const other = createInMemoryTransactionStore({});
  other.transact(({ emit }) => emit('a'));
  assert.notEqual(other.pendingEvents()[0].eventId, first[0].eventId);
  assert.equal(store.publish(() => {}, { limit: 1 }), 1);
  store.transact(({ emit }) => emit('c'));
  assert.deepEqual(store.pendingEvents().map((entry) => entry.sequence), [2, 3]);
});

test('drafts, return values, events and publisher input cannot mutate committed state', () => {
  const input = { count: 1 };
  const store = createInMemoryTransactionStore(input);
  let draft;
  let emitLater;
  input.count = 2;
  const result = store.transact((tx) => {
    draft = tx.state;
    emitLater = tx.emit;
    const event = { type: 'created', data: { count: 1 } };
    tx.emit(event);
    event.data.count = 4;
    return tx.state;
  });
  draft.count = 5;
  result.count = 6;
  assert.throws(() => emitLater('late'), /no longer active/);
  assert.equal(store.read().count, 1);
  const pending = store.pendingEvents();
  pending[0].event.data.count = 7;
  assert.throws(() => store.publish((entry) => {
    entry.event.data.count = 8;
    throw new Error('failed');
  }), /failed/);
  assert.equal(store.pendingEvents()[0].event.data.count, 1);
});

test('serialization errors, reentry and asynchronous callbacks do not commit', () => {
  const store = createInMemoryTransactionStore({ value: 0 });
  assert.throws(() => store.transact(({ state, emit }) => {
    state.value = 1;
    emit({ fn() {} });
  }));
  assert.throws(() => store.transact(({ state }) => {
    state.value = 2;
    store.transact(() => {});
  }), /already in use/);
  assert.throws(() => store.transact(({ state }) => {
    state.value = 3;
    return Promise.resolve();
  }), /must be synchronous/);
  assert.throws(() => store.transact(({ state, emit }) => {
    state.value = 4;
    state.bad = () => {};
    emit('must-not-commit');
  }));
  assert.throws(() => store.transact(({ state, emit }) => {
    state.value = 5;
    emit('also-not-committed');
    return () => {};
  }));
  assert.deepEqual(store.read(), { value: 0 });
  assert.deepEqual(store.pendingEvents(), []);

  store.transact(({ emit }) => emit('ready'));
  const eventId = store.pendingEvents()[0].eventId;
  assert.throws(() => store.publish(() => store.transact(() => {})), /already in use/);
  assert.throws(() => store.publish(() => Promise.resolve()), /must be synchronous/);
  assert.equal(store.pendingEvents()[0].eventId, eventId);
  assert.equal(store.publish(() => {}), 1);
});

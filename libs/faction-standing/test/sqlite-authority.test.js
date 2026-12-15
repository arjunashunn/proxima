import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Worker } from 'node:worker_threads';
import { IdempotencyConflictError } from '../src/index.js';
import { SqliteStandingAuthority } from '../src/local-development/sqlite-authority.js';
import { initial, target, verified } from '../test-support/fixtures.js';

function database() {
  const directory = mkdtempSync(join(dirname(fileURLToPath(import.meta.url)), '.standing-'));
  return { filename: join(directory, 'standing.sqlite'), cleanup: () => rmSync(directory, { recursive: true, force: true }) };
}

test('requires a verifier and persists verified outcomes and idempotency across restart', t => {
  const { filename, cleanup } = database();
  let authority;
  t.after(() => { authority?.close(); cleanup(); });
  assert.throws(() => new SqliteStandingAuthority({ filename }), /verifyEvidence/);
  const evidence = new Map([
    ['one', verified('one')],
    ['ineligible', verified('ineligible', { fact: { outcome: 'failure' } })],
    ['raid-pending', verified('raid', {
      rule: { settlementRequirement: 'terminal_raid' }, settlement: { status: 'pending' },
    })],
    ['raid-settled', verified('raid', {
      rule: { settlementRequirement: 'terminal_raid' },
      settlement: { status: 'settled', settlementRef: 'settlement:test' },
    })],
    ['raid-rejected', verified('raid', {
      rule: { settlementRequirement: 'terminal_raid' }, settlement: { status: 'rejected' },
    })],
  ]);
  const open = () => new SqliteStandingAuthority({ filename, verifyEvidence: ref => evidence.get(ref) });
  authority = open();
  authority.initialize(initial);
  assert.equal(authority.apply('one').revision, 1);
  assert.equal(authority.apply('ineligible').status, 'rejected');
  assert.equal(authority.apply('raid-pending').status, 'pending');
  assert.throws(() => authority.apply('untrusted'), /verifyEvidence/);
  authority.close();
  authority = undefined;

  authority = open();
  assert.equal(authority.initialize(initial).revision, 1);
  assert.throws(() => authority.initialize({ ...initial, initialStanding: 1 }), /conflicts/);
  assert.equal(authority.apply('one').revision, 1);
  assert.equal(authority.apply('ineligible').status, 'rejected');
  assert.equal(authority.apply('raid-pending').status, 'pending');
  assert.equal(authority.apply('raid-settled').revision, 2);
  assert.throws(() => authority.apply('raid-rejected'), IdempotencyConflictError);
  evidence.set('one', verified('one', { rule: { delta: 2 } }));
  assert.throws(() => authority.apply('one'), IdempotencyConflictError);
  assert.deepEqual(authority.read(initial.subjectId, target.targetId).entries.map(e => e.sequence), [1, 2]);
  assert.equal(authority.snapshot(initial.subjectId, target).standing, 2);
  assert.equal(authority.evaluateAccess(initial.subjectId, {
    ruleId: 'access:test', ruleVersion: 1, targetId: target.targetId,
    targetContentVersion: 1, actionId: 'action:test', minStanding: 2, reason: 'Standing required',
  }, target).decision, 'allow');
});

test('concurrent connections serialize distinct and duplicate effects', { timeout: 30000 }, async t => {
  const { filename, cleanup } = database();
  const authority = new SqliteStandingAuthority({ filename, verifyEvidence: eventId => verified(eventId) });
  authority.initialize(initial);
  const gate = new SharedArrayBuffer(4);
  const events = ['same', 'same', 'same', 'same', ...Array.from({ length: 8 }, (_, i) => `event-${i}`)];
  let ready = 0;
  const workers = events.map(eventId => new Worker(new URL('../test-support/concurrency-worker.js', import.meta.url), {
    workerData: { filename, eventId, gate },
  }));
  t.after(async () => {
    await Promise.all(workers.map(worker => worker.terminate()));
    authority.close();
    cleanup();
  });
  const results = workers.map(worker => new Promise((resolve, reject) => {
    worker.on('error', reject);
    worker.on('exit', code => { if (code !== 0) reject(new Error(`Worker exited ${code}`)); });
    worker.on('message', message => {
      if (message.type === 'ready' && ++ready === workers.length) {
        Atomics.store(new Int32Array(gate), 0, 1);
        Atomics.notify(new Int32Array(gate), 0);
      }
      if (message.type === 'result') resolve(message.receipt);
      if (message.type === 'failure') reject(new Error(message.name));
    });
  }));
  const receipts = await Promise.all(results);
  assert.equal(new Set(receipts.slice(0, 4).map(receipt => receipt.revision)).size, 1);
  const state = authority.read(initial.subjectId, target.targetId);
  assert.equal(state.standing, 9);
  assert.equal(state.revision, 9);
  assert.deepEqual(state.entries.map(entry => entry.sequence), [1, 2, 3, 4, 5, 6, 7, 8, 9]);
  assert.equal(state.receipts.length, 9);
});

test('conflicting concurrent replays commit only one payload', { timeout: 30000 }, async t => {
  const { filename, cleanup } = database();
  const authority = new SqliteStandingAuthority({ filename, verifyEvidence: () => undefined });
  authority.initialize(initial);
  const gate = new SharedArrayBuffer(4);
  const workers = [1, 2].map(delta => new Worker(new URL('../test-support/concurrency-worker.js', import.meta.url), {
    workerData: { filename, eventId: 'conflict', gate, delta },
  }));
  t.after(async () => {
    await Promise.all(workers.map(worker => worker.terminate()));
    authority.close();
    cleanup();
  });
  let ready = 0;
  const results = await Promise.all(workers.map(worker => new Promise((resolve, reject) => {
    worker.on('error', reject);
    worker.on('exit', code => { if (code !== 0) reject(new Error(`Worker exited ${code}`)); });
    worker.on('message', message => {
      if (message.type === 'ready' && ++ready === workers.length) {
        Atomics.store(new Int32Array(gate), 0, 1);
        Atomics.notify(new Int32Array(gate), 0);
      } else if (message.type === 'result' || message.type === 'failure') {
        resolve(message);
      }
    });
  })));
  assert.equal(results.filter(result => result.type === 'result').length, 1);
  assert.equal(results.find(result => result.type === 'failure').name, 'IdempotencyConflictError');
  const state = authority.read(initial.subjectId, target.targetId);
  assert.equal(state.revision, 1);
  assert.equal(state.entries.length, 1);
  assert.equal(state.standing, results.find(result => result.type === 'result').receipt.change);
});

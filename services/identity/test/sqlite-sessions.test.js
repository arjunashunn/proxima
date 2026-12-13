import test from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { randomUUID } from 'node:crypto';
import { mkdirSync, readFileSync, readdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Worker } from 'node:worker_threads';
import { LocalDevelopmentSqliteSessions } from '../src/local-development/sqliteSessions.js';
import { fixture } from '../test-support/helpers.js';

function localFixture(t) {
  const directory = join(dirname(fileURLToPath(import.meta.url)), `.sqlite-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'identity.sqlite');
  const opened = [];
  const baseline = fixture();
  const open = (options = {}) => {
    const store = new LocalDevelopmentSqliteSessions({ filename, clock: baseline.clock, ...options });
    opened.push(store);
    return store;
  };
  t.after(() => {
    for (const store of opened) store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  const store = open();
  assert.deepEqual(store.setSession(baseline.session), { ok: true, version: 1 });
  const f = fixture({ sessions: store, clock: baseline.clock });
  const issue = () => {
    const issued = f.issue();
    assert.equal(issued.ok, true);
    const claims = JSON.parse(Buffer.from(issued.token.split('.')[0], 'base64url').toString('utf8'));
    return { ...issued, claims };
  };
  return { ...f, clock: baseline.clock, store, open, filename, directory, issue };
}

async function race(filename, tasks) {
  const gate = new SharedArrayBuffer(4);
  const workers = [];
  const ready = [];
  const results = [];
  try {
    for (const task of tasks) {
      const worker = new Worker(new URL('../test-support/sqliteRaceWorker.js', import.meta.url), {
        workerData: { filename, gate, ...task }
      });
      workers.push(worker);
      let readyResolve, readyReject, resultResolve, resultReject;
      ready.push(new Promise((resolve, reject) => { readyResolve = resolve; readyReject = reject; }));
      results.push(new Promise((resolve, reject) => { resultResolve = resolve; resultReject = reject; }));
      worker.on('message', (message) => {
        if (message.ready) readyResolve();
        else if (message.error) {
          readyReject(Error(message.error));
          resultReject(Error(message.error));
        } else resultResolve(message.result);
      });
      worker.on('error', (error) => { readyReject(error); resultReject(error); });
      worker.on('exit', (code) => {
        if (code !== 0) {
          readyReject(Error(`Worker exit ${code}`));
          resultReject(Error(`Worker exit ${code}`));
        }
      });
    }
    // Attach result handlers before waiting for startup to avoid an unhandled startup rejection.
    const resultPromise = Promise.all(results);
    resultPromise.catch(() => {});
    await Promise.all(ready);
    Atomics.store(new Int32Array(gate), 0, 1);
    Atomics.notify(new Int32Array(gate), 0, workers.length);
    return await resultPromise;
  } finally {
    await Promise.all(workers.map((worker) => worker.terminate()));
  }
}

test('local SQLite persists sessions, unused grants and single-use replay across reopen', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  f.store.close();
  const restarted = f.open();
  assert.deepEqual(restarted.resolve('session_one'), f.session);
  const service = fixture({ ...f.ports, sessions: restarted });
  assert.equal(service.redeem(grant.token).ok, true);
  restarted.close();
  assert.deepEqual(f.open().consumeGrant({ claims: grant.claims, now: 1000 }),
    { ok: false, reason: 'GRANT_REPLAYED' });
});

test('local SQLite revocation and identity updates persist and stale maintenance writes conflict', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  const second = f.open();
  assert.deepEqual(second.setSession({ ...f.session, identityRevision: 2 }, { expectedVersion: 1 }),
    { ok: true, version: 2 });
  assert.deepEqual(f.store.setSession({ ...f.session, identityRevision: 3 }, { expectedVersion: 1 }),
    { ok: false, reason: 'SESSION_CONFLICT' });
  assert.deepEqual(f.store.setSession(f.session, { expectedVersion: 2 }),
    { ok: false, reason: 'SESSION_CONFLICT' });
  assert.deepEqual(second.sessionSnapshot('session_one'), { record: { ...f.session, identityRevision: 2 }, version: 2 });
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }),
    { ok: false, reason: 'IDENTITY_MISMATCH' });
  assert.equal(second.revokeSession('session_one'), true);
  second.close();
  f.store.close();
  const restarted = f.open();
  assert.equal(restarted.resolve('session_one').sessionState, 'REVOKED');
  assert.equal(restarted.sessionVersion('session_one'), 3);
  assert.deepEqual(restarted.setSession({ ...f.session, identityRevision: 4 }, { expectedVersion: 3 }),
    { ok: false, reason: 'SESSION_REVOKED' });
  assert.deepEqual(restarted.consumeGrant({ claims: grant.claims, now: 1000 }),
    { ok: false, reason: 'SESSION_REVOKED' });
  assert.equal(restarted.registerGrant({ ...grant.claims, grantId: 'grant_new' }), false);
});

test('SQLite consumption rejects exact-claim mismatch, unknown, revoked, expired and stale sessions', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  for (const claims of [
    { ...grant.claims, grantId: 'grant_unknown' },
    { ...grant.claims, expiresAt: grant.claims.expiresAt - 1 },
    { ...grant.claims, permissions: ['admin'] },
    { ...grant.claims, schemaVersion: 2 }
  ]) assert.deepEqual(f.store.consumeGrant({ claims, now: 1000 }), { ok: false, reason: 'GRANT_INVALID' });
  for (const now of [NaN, -1, null, 999]) {
    assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now }), { ok: false, reason: 'GRANT_INVALID' });
  }
  f.clock.value = grant.expiresAt;
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: grant.expiresAt }),
    { ok: false, reason: 'GRANT_EXPIRED' });
  f.clock.value = 1000;
  assert.equal(f.store.revokeGrant(grant.claims.grantId), true);
  f.store.close();
  assert.deepEqual(f.open().consumeGrant({ claims: grant.claims, now: 1000 }),
    { ok: false, reason: 'GRANT_REVOKED' });
  for (const [sessionId, changes, reason] of [
    ['session_expired', { expiresAt: 1000 }, 'SESSION_EXPIRED'],
    ['session_suspended', { accountState: 'SUSPENDED' }, 'ACCOUNT_SUSPENDED'],
    ['session_permission', { permissions: [] }, 'IDENTITY_MISMATCH'],
    ['session_party', { partyId: 'party_other' }, 'IDENTITY_MISMATCH']
  ]) {
    const store = f.open();
    assert.equal(store.setSession({ ...f.session, sessionId }).ok, true);
    const claims = { ...grant.claims, sessionId, grantId: `grant_${sessionId}` };
    assert.equal(store.registerGrant(claims), true);
    assert.equal(store.setSession({ ...f.session, sessionId, identityRevision: 2, ...changes }, { expectedVersion: 1 }).ok, true);
    assert.deepEqual(store.consumeGrant({ claims, now: 1000 }), { ok: false, reason });
  }
});

test('registration rejects collisions, missing sessions, malformed evidence and credentials', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  assert.equal(f.store.registerGrant(grant.claims), false);
  assert.equal(f.store.registerGrant({ ...grant.claims, sessionId: 'session_missing', grantId: 'grant_missing' }), false);
  assert.equal(f.store.resolve('session_missing'), null);
  assert.equal(f.store.revokeSession('session_missing'), false);
  assert.equal(f.store.revokeGrant('grant_missing'), false);
  assert.throws(() => f.store.setSession({ ...f.session, credential: 'never-store-this-credential' }), TypeError);
  assert.throws(() => f.store.setSession({ ...f.session, providerIdentity: { ...f.session.providerIdentity, token: 'never-store-this-token' } }), TypeError);
  assert.throws(() => f.store.setSession({ ...f.session, sessionId: 'session_malformed', expiresAt: null }), TypeError);
  assert.throws(() => f.store.setSession({ ...f.session, schemaVersion: 2 }), TypeError);
  assert.equal(f.store.registerGrant({ ...grant.claims, bearerToken: 'never-store-this-bearer' }), false);
  f.store.close();
  const bytes = readdirSync(f.directory).map((name) => readFileSync(join(f.directory, name)).toString('utf8')).join('');
  assert.equal(bytes.includes('never-store-this'), false);
  assert.equal(bytes.includes(grant.token), false);
});

test('two independent worker connections race to consume one grant: exactly one local winner', async (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  const results = await race(f.filename, Array.from({ length: 4 }, () => ({ action: 'consume', claims: grant.claims })));
  assert.equal(results.filter((result) => result.ok).length, 1);
  assert.equal(results.filter((result) => result.reason === 'GRANT_REPLAYED').length, 3);
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: false, reason: 'GRANT_REPLAYED' });
});

test('competing local connections cannot duplicate registration or overwrite a newer session', async (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  const claims = { ...grant.claims, grantId: 'grant_racing' };
  const registered = await race(f.filename, Array.from({ length: 3 }, () => ({ action: 'register', claims })));
  assert.equal(registered.filter(Boolean).length, 1);
  const updated = await race(f.filename, [2, 3].map((identityRevision) => ({
    action: 'update', session: { ...f.session, identityRevision }
  })));
  assert.equal(updated.filter((result) => result.ok).length, 1);
  assert.equal(updated.filter((result) => result.reason === 'SESSION_CONFLICT').length, 1);
  assert.equal(f.store.sessionVersion('session_one'), 2);
  assert.deepEqual(f.store.consumeGrant({ claims, now: 1000 }), { ok: false, reason: 'IDENTITY_MISMATCH' });
});

test('revocation and revision races serialize with consumption and prevent subsequent fresh use', async (t) => {
  for (const action of ['revoke', 'update']) {
    await t.test(action, async (subtest) => {
      const f = localFixture(subtest);
      const grant = f.issue();
      const [consumed, changed] = await race(f.filename, [
        { action: 'consume', claims: grant.claims },
        { action, claims: grant.claims, session: { ...f.session, identityRevision: 2 } }
      ]);
      const denial = action === 'revoke' ? 'SESSION_REVOKED' : 'IDENTITY_MISMATCH';
      assert.equal(action === 'revoke' ? changed : changed.ok, true);
      assert.ok(consumed.ok === true || consumed.reason === denial);
      assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }),
        { ok: false, reason: consumed.ok ? 'GRANT_REPLAYED' : denial });
      assert.equal(f.store.registerGrant({ ...grant.claims, grantId: 'grant_after_race' }), false);
    });
  }
});

test('lock timeout fails closed without consuming; rollback and connection restart restore eligibility', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  const blocked = f.open({ busyTimeoutMs: 0 });
  const lock = new DatabaseSync(f.filename);
  try {
    lock.exec('BEGIN IMMEDIATE');
    lock.prepare('UPDATE admission_grants SET used = 1 WHERE grant_id = ?').run(grant.claims.grantId);
    assert.throws(() => blocked.consumeGrant({ claims: grant.claims, now: 1000 }), /LOCAL_STORE_UNAVAILABLE/);
    // Closing an uncommitted writer rolls it back; no success was returned for the blocked consumer.
    lock.close();
    blocked.close();
    assert.deepEqual(f.open().consumeGrant({ claims: grant.claims, now: 1000 }), { ok: true });
  } finally {
    if (lock.isOpen) lock.close();
  }
});

test('unknown database versions and unrecognized databases fail closed without adopting their schema', (t) => {
  const f = localFixture(t);
  f.store.close();
  const db = new DatabaseSync(f.filename);
  db.exec('PRAGMA user_version = 99');
  db.close();
  assert.throws(f.open, /LOCAL_STORE_UNAVAILABLE/);
  const foreignFilename = join(f.directory, 'unrelated.sqlite');
  const foreign = new DatabaseSync(foreignFilename);
  foreign.exec('CREATE TABLE unrelated (id INTEGER)');
  foreign.close();
  assert.throws(() => new LocalDevelopmentSqliteSessions({ filename: foreignFilename, clock: f.clock }), /LOCAL_STORE_UNAVAILABLE/);
  assert.throws(() => new LocalDevelopmentSqliteSessions({ filename: ':memory:' }), TypeError);
});

test('verification clock is sampled inside the transaction, not silently frozen at the earlier caller time', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  f.clock.value = grant.expiresAt;
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: false, reason: 'GRANT_EXPIRED' });
  assert.equal(f.store.registerGrant({ ...grant.claims, grantId: 'grant_late' }), false);
  f.clock.value = 999;
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: false, reason: 'GRANT_INVALID' });
  f.clock.value = NaN;
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: false, reason: 'GRANT_INVALID' });
  f.clock.value = 1000;
  assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: true });
});

test('missing revision history and malformed persisted records never consume a grant', (t) => {
  const f = localFixture(t);
  const grant = f.issue();
  const db = new DatabaseSync(f.filename);
  try {
    db.prepare('DELETE FROM session_identity_revisions WHERE session_id = ?').run('session_one');
    assert.throws(() => f.store.resolve('session_one'), /LOCAL_STORE_UNAVAILABLE/);
    assert.throws(() => f.store.consumeGrant({ claims: grant.claims, now: 1000 }), /LOCAL_STORE_UNAVAILABLE/);
    db.prepare('INSERT INTO session_identity_revisions (session_id, revision) VALUES (?, ?)').run('session_one', '1');
    const malformed = { ...f.session };
    delete malformed.permissions;
    db.prepare('UPDATE identity_sessions SET record = ? WHERE session_id = ?').run(JSON.stringify(malformed), 'session_one');
    assert.throws(() => f.store.consumeGrant({ claims: grant.claims, now: 1000 }), /LOCAL_STORE_UNAVAILABLE/);
    db.prepare('UPDATE identity_sessions SET record = ? WHERE session_id = ?').run(JSON.stringify(f.session), 'session_one');
    db.prepare('UPDATE admission_grants SET claims = ? WHERE grant_id = ?').run('{}', grant.claims.grantId);
    assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: false, reason: 'GRANT_INVALID' });
    db.prepare('UPDATE admission_grants SET claims = ? WHERE grant_id = ?').run(JSON.stringify(grant.claims), grant.claims.grantId);
    assert.deepEqual(f.store.consumeGrant({ claims: grant.claims, now: 1000 }), { ok: true });
  } finally {
    db.close();
  }
});

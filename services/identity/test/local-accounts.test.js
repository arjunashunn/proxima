import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { mkdirSync, readFileSync, readdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Worker } from 'node:worker_threads';
import { createSessionIdentity } from '../src/index.js';
import { LocalDevelopmentSqliteSessions } from '../src/local-development/sqliteSessions.js';

function setup(t) {
  const directory = join(dirname(fileURLToPath(import.meta.url)), `.accounts-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'identity.sqlite');
  const clock = { value: 1000, now() { return this.value; } };
  const opened = [];
  const open = () => {
    const sessions = new LocalDevelopmentSqliteSessions({ filename, clock });
    opened.push(sessions);
    return sessions;
  };
  t.after(() => {
    for (const sessions of opened) sessions.close();
    rmSync(directory, { recursive: true, force: true });
  });
  const account = {
    username: 'test-player', password: 'a local test password', accountId: 'account_one',
    characterId: 'character_one', partyId: null, permissions: ['raid:admit'], roles: []
  };
  const credentials = { username: account.username, password: account.password };
  const identity = (sessions) => createSessionIdentity({
    provider: { verify: (token) => sessions.verifyLocalBearer(token) }, sessions, clock,
    ids: { validate: (kind, value) => new RegExp(`^${kind}_[a-z0-9]+$`).test(value) }
  });
  return { directory, filename, clock, open, account, credentials, identity };
}

test('provisioned local account authenticates with durable opaque bearer and logout survives reopen', (t) => {
  const f = setup(t);
  const store = f.open();
  assert.deepEqual(store.createLocalAccount(f.account), { ok: true });
  assert.equal(store.isLocalAccountActive(f.account.accountId), true);
  assert.equal(store.isLocalAccountActive('account_unknown'), false);
  assert.deepEqual(store.createLocalAccount(f.account), { ok: false, reason: 'ACCOUNT_CONFLICT' });
  assert.deepEqual(store.createLocalSession({ ...f.credentials, password: 'incorrect password' }, { ttlMs: 5000 }),
    { ok: false, reason: 'AUTHENTICATION_FAILED' });
  assert.deepEqual(store.createLocalSession({ ...f.credentials, username: 'unknown' }, { ttlMs: 5000 }),
    { ok: false, reason: 'AUTHENTICATION_FAILED' });
  const issued = store.createLocalSession(f.credentials, { ttlMs: 5000 });
  assert.equal(issued.ok, true);
  assert.equal(issued.expiresAt, 6000);
  const identity = f.identity(store);
  const principal = identity.validateProviderIdentity(issued.token);
  assert.equal(principal.ok, true);
  assert.equal(principal.principal.accountId, f.account.accountId);
  assert.equal(identity.validateProviderIdentity(principal.principal.sessionId).ok, false);
  assert.equal(identity.validateProviderIdentity(`${issued.token}x`).ok, false);
  store.close();
  const reopened = f.open();
  assert.equal(f.identity(reopened).validateProviderIdentity(issued.token).ok, true);
  assert.equal(reopened.revokeLocalBearer(issued.token), true);
  assert.equal(reopened.revokeLocalBearer(issued.token), true);
  reopened.close();
  assert.equal(f.identity(f.open()).validateProviderIdentity(issued.token).ok, false);
  for (const s of [f.open()]) s.close();
  const bytes = readdirSync(f.directory).map((name) => readFileSync(join(f.directory, name)).toString('utf8')).join('');
  assert.equal(bytes.includes(f.account.password), false);
  assert.equal(bytes.includes(issued.token), false);
});

test('expiry and trusted account disable deny every session and future login', (t) => {
  const f = setup(t);
  const a = f.open();
  const b = f.open();
  a.createLocalAccount(f.account);
  const first = a.createLocalSession(f.credentials, { ttlMs: 100 });
  const second = b.createLocalSession(f.credentials, { ttlMs: 200 });
  assert.notEqual(first.token, second.token);
  f.clock.value = first.expiresAt;
  assert.equal(f.identity(b).validateProviderIdentity(first.token).ok, false);
  const principal = f.identity(b).validateProviderIdentity(second.token);
  assert.equal(principal.ok, true);
  assert.equal(a.disableLocalAccount(f.account.username), true);
  assert.equal(b.isLocalAccountActive(f.account.accountId), false);
  assert.equal(f.identity(b).validateProviderIdentity(second.token).ok, false);
  assert.deepEqual(b.createLocalSession(f.credentials, { ttlMs: 200 }),
    { ok: false, reason: 'AUTHENTICATION_FAILED' });
  assert.equal(a.resolve(principal.principal.sessionId).sessionState, 'REVOKED');
});

test('local provisioning and issuance reject untrusted fields and unsafe lifetimes', (t) => {
  const f = setup(t);
  const store = f.open();
  assert.throws(() => store.createLocalAccount({ ...f.account, issuer: 'provider', subject: 'unknown' }), TypeError);
  assert.throws(() => store.createLocalAccount({ ...f.account, password: 'short' }), TypeError);
  store.createLocalAccount(f.account);
  for (const ttlMs of [0, -1, 86400001, null]) {
    assert.equal(store.createLocalSession(f.credentials, { ttlMs }).ok, false);
  }
  assert.equal(store.createLocalSession({ ...f.credentials, accountId: 'account_other' }, { ttlMs: 100 }).ok, false);
  assert.equal(store.revokeLocalBearer('unknown'), false);
});

test('password change requires current password and atomically revokes all old sessions', (t) => {
  const f = setup(t);
  const store = f.open();
  store.createLocalAccount(f.account);
  const one = store.createLocalSession(f.credentials, { ttlMs: 1000 });
  const two = store.createLocalSession(f.credentials, { ttlMs: 1000 });
  const replacement = 'a different local password';
  assert.equal(store.changeLocalPassword({ ...f.credentials, password: 'wrong local password' }, replacement).ok, false);
  assert.equal(f.identity(store).validateProviderIdentity(one.token).ok, true);
  assert.deepEqual(store.changeLocalPassword(f.credentials, replacement), { ok: true });
  assert.equal(f.identity(store).validateProviderIdentity(one.token).ok, false);
  assert.equal(f.identity(store).validateProviderIdentity(two.token).ok, false);
  store.close();
  const reopened = f.open();
  assert.equal(reopened.createLocalSession(f.credentials, { ttlMs: 1000 }).ok, false);
  assert.equal(reopened.createLocalSession({ ...f.credentials, password: replacement }, { ttlMs: 1000 }).ok, true);
});

test('existing version 1 session databases migrate without losing sessions', (t) => {
  const f = setup(t);
  const store = f.open();
  const record = {
    schemaVersion: 1, sessionId: 'session_existing', accountId: 'account_one',
    characterId: 'character_one', partyId: null, sessionState: 'ACTIVE', accountState: 'ACTIVE',
    expiresAt: 5000, identityRevision: 1, permissions: ['raid:admit'], roles: []
  };
  assert.equal(store.setSession(record).ok, true);
  store.close();
  const db = new DatabaseSync(f.filename);
  db.exec('DROP TABLE local_bearers; DROP TABLE local_accounts; PRAGMA user_version = 1');
  db.close();
  const migrated = f.open();
  assert.deepEqual(migrated.resolve(record.sessionId), record);
  assert.equal(migrated.createLocalAccount(f.account).ok, true);
  assert.equal(migrated.createLocalSession(f.credentials, { ttlMs: 1000 }).ok, true);
});

test('racing account disable and login leave no usable session', async (t) => {
  const f = setup(t);
  const store = f.open();
  store.createLocalAccount(f.account);
  const gate = new SharedArrayBuffer(4);
  const workers = ['login', 'disable'].map((action) => new Worker(
    new URL('../test-support/localAccountRaceWorker.js', import.meta.url),
    { workerData: { action, gate, filename: f.filename, credentials: f.credentials } }
  ));
  try {
    const ready = [];
    const results = workers.map((worker) => {
      let markReady;
      ready.push(new Promise((resolve) => { markReady = resolve; }));
      return new Promise((resolve, reject) => {
        worker.on('message', (message) => {
          if (message.ready) markReady();
          else if (message.error) reject(new Error(message.error));
          else resolve(message.result);
        });
        worker.on('error', reject);
        worker.on('exit', (code) => { if (code !== 0) reject(new Error(`Worker exit ${code}`)); });
      });
    });
    const allResults = Promise.all(results);
    allResults.catch(() => {});
    await Promise.race([Promise.all(ready), allResults.then(() => { throw Error('Workers finished before ready'); })]);
    Atomics.store(new Int32Array(gate), 0, 1);
    Atomics.notify(new Int32Array(gate), 0, workers.length);
    const [login, disabled] = await allResults;
    assert.equal(disabled, true);
    if (login.ok) assert.equal(f.identity(store).validateProviderIdentity(login.token).ok, false);
    else assert.equal(login.reason, 'AUTHENTICATION_FAILED');
    assert.equal(store.isLocalAccountActive(f.account.accountId), false);
  } finally {
    await Promise.all(workers.map((worker) => worker.terminate()));
  }
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { resolve } from 'node:path';
import { spawn, spawnSync } from 'node:child_process';
import { DatabaseSync } from 'node:sqlite';
import { deserialize, serialize } from 'node:v8';
import { createHmacSigner, createSqliteMatchmakingStore, createTransactionalMatchmaking, ManualClock, uuidIds } from '../src/index.js';
import { setup, TEST_CONFIG } from './helpers.js';

function database(t) {
  const filename = resolve('test', `.matchmaking-${randomUUID()}.db`);
  const stores = new Set();
  const open = (config = TEST_CONFIG, busyTimeoutMs = 2000) => {
    const store = createSqliteMatchmakingStore({ filename, config, busyTimeoutMs });
    stores.add(store);
    return store;
  };
  const close = (store) => { store.close(); stores.delete(store); };
  t.after(() => {
    for (const store of stores) store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  return { filename, open, close };
}

function fixture(store, ports = {}) {
  return setup({}, { signer: createHmacSigner('local-test-key'), clock: new ManualClock(1000), ids: uuidIds, ...ports },
    ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store }));
}

function admission(f) {
  const server = f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const allocation = f.alloc(ticket.queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  return { server, ticket, allocation, grant };
}

const worker = `
  import { createSqliteMatchmakingStore, createTransactionalMatchmaking, createHmacSigner } from './src/index.js';
  import { TEST_CONFIG } from './test/helpers.js';
  const store = createSqliteMatchmakingStore({ filename: process.argv[1], config: TEST_CONFIG, busyTimeoutMs: 5000 });
  const mm = createTransactionalMatchmaking({
    config: TEST_CONFIG, store, signer: createHmacSigner('local-test-key'), clock: { now: () => 1000 },
    identity: { validateParticipant: () => ({ ok: true, identityRevision: 1 }) },
    serverAuth: { verify: ({ credential }) => credential === 'good-cred' }
  });
  process.send('ready');
  process.on('message', (request) => {
    try { process.send({ result: mm.allocations.validateAdmission(request) }); }
    catch (e) { process.send({ error: e.message }); }
    finally { store.close(); process.disconnect(); }
  });
`;

function child(filename, script = worker) {
  const p = spawn(process.execPath, ['--input-type=module', '-e', script, filename], { stdio: ['ignore', 'pipe', 'pipe', 'ipc'] });
  let errors = '';
  p.stderr.on('data', (data) => { errors += data; });
  const ready = new Promise((resolveReady, reject) => {
    p.once('error', reject);
    p.once('message', (message) => message === 'ready' ? resolveReady() : reject(new Error('worker failed to start')));
    p.once('exit', (code) => { if (code !== 0) reject(new Error(`worker exited ${code}: ${errors}`)); });
  });
  const result = () => new Promise((resolveResult, reject) => {
    p.once('message', (message) => message.error ? reject(new Error(message.error)) : resolveResult(message.result));
    p.once('error', reject);
    p.once('exit', (code) => { if (code !== 0) reject(new Error(`worker exited ${code}: ${errors}`)); });
  });
  return { p, ready, result };
}

test('old persisted tickets without cancellation or withdrawal maps reopen safely', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  const cancelled = f.mm.queue.createTicket(f.ticketReq(1, { idempotencyKey: 'cancel-old' }));
  const withdrawn = f.mm.queue.createTicket(f.ticketReq(2, { idempotencyKey: 'withdraw-old' }));
  db.close(store);

  const raw = new DatabaseSync(db.filename);
  const row = raw.prepare('SELECT * FROM mm_metadata WHERE id = 1').get();
  const state = deserialize(row.state);
  for (const privateTicket of state.queue.privateData.values()) {
    delete privateTicket.cancellationKeys;
    delete privateTicket.withdrawalKeys;
  }
  const stateBlob = serialize(state);
  const stateHash = createHash('sha256').update(stateBlob).digest('hex');
  const metadataHash = createHash('sha256').update(JSON.stringify([
    stateHash, row.config, row.instance_id, row.first_sequence, row.next_sequence
  ])).digest('hex');
  raw.prepare('UPDATE mm_metadata SET state = ?, state_hash = ?, metadata_hash = ? WHERE id = 1')
    .run(stateBlob, stateHash, metadataHash);
  raw.close();

  const reopened = fixture(db.open());
  assert.equal(reopened.mm.queue.cancelTicket({
    queueTicketId: cancelled.queueTicketId,
    requesterAccountId: 'a1',
    idempotencyKey: 'cancel-old-retry'
  }).state, 'CANCELLED');
  assert.equal(reopened.mm.queue.withdrawReadiness({
    schemaVersion: 1,
    queueTicketId: withdrawn.queueTicketId,
    accountId: 'a2',
    sessionId: 's-a2',
    idempotencyKey: 'withdraw-old-retry'
  }).state, 'CANCELLED');
});

test('corrupt persisted queue private maps fail closed', (t) => {
  for (const corrupt of ['sessions', 'revisions', 'cancellationKeys', 'withdrawalKeys']) {
    const db = database(t);
    const store = db.open();
    const f = fixture(store);
    f.mm.queue.createTicket(f.ticketReq());
    db.close(store);

    const raw = new DatabaseSync(db.filename);
    const row = raw.prepare('SELECT * FROM mm_metadata WHERE id = 1').get();
    const state = deserialize(row.state);
    const privateTicket = state.queue.privateData.values().next().value;
    privateTicket[corrupt] = [];
    const stateBlob = serialize(state);
    const stateHash = createHash('sha256').update(stateBlob).digest('hex');
    const metadataHash = createHash('sha256').update(JSON.stringify([
      stateHash, row.config, row.instance_id, row.first_sequence, row.next_sequence
    ])).digest('hex');
    raw.prepare('UPDATE mm_metadata SET state = ?, state_hash = ?, metadata_hash = ? WHERE id = 1')
      .run(stateBlob, stateHash, metadataHash);
    raw.close();

    assert.throws(() => db.open(), /corrupt matchmaking queue private state/);
  }

  for (const missing of ['sessions', 'revisions']) {
    const db = database(t);
    const store = db.open();
    const f = fixture(store);
    f.mm.queue.createTicket(f.ticketReq());
    db.close(store);

    const raw = new DatabaseSync(db.filename);
    const row = raw.prepare('SELECT * FROM mm_metadata WHERE id = 1').get();
    const state = deserialize(row.state);
    const privateTicket = state.queue.privateData.values().next().value;
    delete privateTicket[missing];
    const stateBlob = serialize(state);
    const stateHash = createHash('sha256').update(stateBlob).digest('hex');
    const metadataHash = createHash('sha256').update(JSON.stringify([
      stateHash, row.config, row.instance_id, row.first_sequence, row.next_sequence
    ])).digest('hex');
    raw.prepare('UPDATE mm_metadata SET state = ?, state_hash = ?, metadata_hash = ? WHERE id = 1')
      .run(stateBlob, stateHash, metadataHash);
    raw.close();

    assert.throws(() => db.open(), /corrupt matchmaking queue private state/);
  }
});

test('process reopen preserves consumed grants, lease fencing and pending event IDs', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  const { allocation, grant } = admission(f);
  const request = { token: grant.token, serverId: 's1', credential: 'good-cred', leaseVersion: 1, allocationId: allocation.allocationId, sessionId: 's-a1' };
  assert.equal(f.mm.allocations.validateAdmission(request).ok, true);
  const eventIds = f.mm.pendingEvents().map((entry) => entry.eventId);
  db.close(store);

  const script = `
    import { createSqliteMatchmakingStore, createTransactionalMatchmaking, createHmacSigner } from './src/index.js';
    import { TEST_CONFIG } from './test/helpers.js';
    const store = createSqliteMatchmakingStore({ filename: process.argv[1], config: TEST_CONFIG });
    const mm = createTransactionalMatchmaking({ config: TEST_CONFIG, store, signer: createHmacSigner('local-test-key'),
      identity: { validateParticipant: () => ({ ok: true, identityRevision: 1 }) },
      serverAuth: { verify: ({credential}) => credential === 'good-cred' }, clock: { now: () => 1000 } });
    const request = JSON.parse(process.argv[2]);
    const replay = mm.allocations.validateAdmission(request);
    const server = mm.servers.register({ schemaVersion: 1, serverId: 's1', credential: 'good-cred', buildId: 'next',
      endpoint: 'mock://s1', capabilities: { raidConfigVersions: ['rc1'], policyVersions: ['p1'] } });
    console.log(JSON.stringify({ replay, lease: server.leaseVersion }));
    store.close();
  `;
  const result = spawnSync(process.execPath, ['--input-type=module', '-e', script, db.filename, JSON.stringify(request)], { encoding: 'utf8' });
  assert.equal(result.status, 0, result.stderr);
  assert.deepEqual(JSON.parse(result.stdout), { replay: { ok: false, reason: 'GRANT_REPLAYED' }, lease: 2 });
  const reopened = db.open();
  const again = fixture(reopened);
  assert.equal(again.mm.allocations.validateAdmission(request).reason, 'LEASE_FENCED');
  assert.equal(again.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.deepEqual(again.mm.pendingEvents().slice(0, eventIds.length).map((entry) => entry.eventId), eventIds);
});

test('concurrent processes cannot consume the same grant twice', async (t) => {
  const db = database(t);
  const f = fixture(db.open());
  const { allocation, grant } = admission(f);
  const request = { token: grant.token, serverId: 's1', credential: 'good-cred', leaseVersion: 1, allocationId: allocation.allocationId, sessionId: 's-a1' };
  const a = child(db.filename);
  const b = child(db.filename);
  await Promise.all([a.ready, b.ready]);
  const results = [a.result(), b.result()];
  a.p.send(request);
  b.p.send(request);
  const decisions = await Promise.all(results);
  assert.equal(decisions.filter((v) => v.ok === true).length, 1);
  assert.equal(decisions.filter((v) => v.reason === 'GRANT_REPLAYED').length, 1);
  assert.equal(f.mm.allocations.validateAdmission(request).reason, 'GRANT_REPLAYED');
});

test('stale connections cannot overwrite lease changes or reuse expired credentials', (t) => {
  const db = database(t);
  const first = fixture(db.open());
  const second = fixture(db.open());
  const s = first.readyServer('s1');
  const { leaseVersion: newer } = second.server('s1').start();
  assert.equal(newer, 2);
  assert.throws(() => s.heartbeat(), { code: 'LEASE_FENCED' });
  assert.equal(first.mm.servers.getServer('s1').leaseVersion, 2);
});

test('concurrent registrations receive distinct leases and fence the old process', async (t) => {
  const db = database(t);
  const f = fixture(db.open());
  const old = f.readyServer('s1');
  const script = worker.replace('mm.allocations.validateAdmission(request)', 'mm.servers.register(request)');
  const a = child(db.filename, script);
  const b = child(db.filename, script);
  await Promise.all([a.ready, b.ready]);
  const results = [a.result(), b.result()];
  const request = { schemaVersion: 1, serverId: 's1', credential: 'good-cred', buildId: 'build', endpoint: 'mock://s1',
    capabilities: { raidConfigVersions: ['rc1'], policyVersions: ['p1'] } };
  a.p.send(request);
  b.p.send(request);
  const registrations = await Promise.all(results);
  assert.deepEqual(registrations.map((entry) => entry.leaseVersion).sort(), [2, 3]);
  assert.throws(() => old.heartbeat(), { code: 'LEASE_FENCED' });
  assert.equal(f.mm.servers.getServer('s1').leaseVersion, 3);
});

test('domain failure rolls back state and outbox, including across connections', (t) => {
  const db = database(t);
  let calls = 0;
  let failAt = Infinity;
  const clock = { now() { if (++calls === failAt) throw new Error('injected failure'); return 1000; } };
  const first = fixture(db.open(), { clock });
  first.readyServer('s1');
  const ticket = first.mm.queue.createTicket(first.ticketReq());
  const before = first.mm.pendingEvents();
  failAt = calls + 4;
  assert.throws(() => first.alloc(ticket.queueTicketId), /injected failure/);
  failAt = Infinity;
  const other = fixture(db.open());
  assert.equal(other.mm.queue.getTicket(ticket.queueTicketId).state, 'QUEUED');
  assert.equal(other.mm.servers.getServer('s1').state, 'READY');
  assert.deepEqual(other.mm.pendingEvents(), before);
  assert.equal(other.alloc(ticket.queueTicketId).state, 'RESERVED');
});

test('a committed identity denial and its events survive reopening', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  f.revoked.add('a1');
  assert.throws(() => f.alloc(ticket.queueTicketId), { code: 'IDENTITY_INVALID' });
  const denialEvents = f.mm.pendingEvents().slice(-2);
  db.close(store);
  const reopened = fixture(db.open());
  assert.equal(reopened.mm.queue.getTicket(ticket.queueTicketId).state, 'FAILED');
  assert.deepEqual(reopened.mm.pendingEvents().slice(-2), denialEvents);
});

test('unauthorized validation cannot consume a persisted grant', (t) => {
  const db = database(t);
  const f = fixture(db.open());
  const { allocation, grant } = admission(f);
  const request = { token: grant.token, serverId: 's1', credential: 'bad', leaseVersion: 1, allocationId: allocation.allocationId, sessionId: 's-a1' };
  assert.equal(f.mm.allocations.validateAdmission(request).reason, 'UNAUTHORIZED');
  assert.equal(f.mm.allocations.validateAdmission({ ...request, credential: 'good-cred' }).ok, true);
  const second = fixture(db.open());
  assert.equal(second.mm.allocations.validateAdmission({ ...request, credential: 'good-cred' }).reason, 'GRANT_REPLAYED');
});

test('commit lock errors are surfaced and do not leave partial changes', (t) => {
  const db = database(t);
  const f = fixture(db.open(TEST_CONFIG, 50));
  const first = f.mm.queue.createTicket(f.ticketReq());
  const events = f.mm.pendingEvents();
  const reader = new DatabaseSync(db.filename);
  try {
    reader.exec('BEGIN');
    reader.prepare('SELECT * FROM mm_metadata').get();
    assert.throws(() => f.mm.queue.createTicket(f.ticketReq(2)), /locked|busy/i);
  } finally {
    reader.exec('ROLLBACK');
    reader.close();
  }
  assert.deepEqual(f.mm.queue.queuedTicketIds(), [first.queueTicketId]);
  assert.deepEqual(f.mm.pendingEvents(), events);
  assert.equal(f.mm.queue.createTicket(f.ticketReq(2)).state, 'QUEUED');
});

test('reused IDs cannot overwrite persisted ticket or allocation state', (t) => {
  const db = database(t);
  let reuseTicket = true;
  const ids = { next: (prefix) => prefix === 'qt' && reuseTicket ? 'qt-same' : prefix === 'al' ? 'al-same' : `${prefix}-${randomUUID()}` };
  const f = fixture(db.open(), { ids });
  const server = f.readyServer('s1');
  const t1 = f.mm.queue.createTicket(f.ticketReq());
  const a1 = f.alloc(t1.queueTicketId);
  assert.throws(() => f.mm.queue.createTicket(f.ticketReq(2)), { code: 'ID_COLLISION' });
  assert.equal(f.mm.queue.getTicket(t1.queueTicketId).allocationId, a1.allocationId);
  reuseTicket = false;
  server.acceptAllocation(a1.allocationId);
  server.finishAndReset();
  const t2 = f.mm.queue.createTicket(f.ticketReq(2));
  assert.throws(() => f.alloc(t2.queueTicketId), { code: 'ID_COLLISION' });
  assert.equal(f.mm.allocations.getAllocation(a1.allocationId).state, 'RELEASED');
  assert.equal(f.mm.queue.getTicket(t2.queueTicketId).state, 'QUEUED');
});

test('exhausted lease counters fail closed instead of reusing a lease', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  f.readyServer('s1');
  store.transact(({ state }) => {
    state.servers.epochs.set('s1', Number.MAX_SAFE_INTEGER);
  });
  assert.throws(() => f.server('s1').start(), { code: 'LEASE_EXHAUSTED' });
  assert.equal(f.mm.servers.getServer('s1').leaseVersion, 1);
});

test('publisher errors leave failed event durable with the same ID and order', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  f.readyServer('s1');
  const before = f.mm.pendingEvents();
  const attempts = [];
  assert.throws(() => f.mm.publishEvents((entry) => {
    attempts.push(entry.eventId);
    if (attempts.length === 2) throw new Error('uncertain delivery');
  }), /uncertain delivery/);
  db.close(store);
  const reopened = fixture(db.open());
  assert.equal(reopened.mm.pendingEvents()[0].eventId, before[1].eventId);
  const retried = [];
  reopened.mm.publishEvents((entry) => retried.push(entry.eventId));
  assert.equal(retried[0], attempts[1]);
  assert.deepEqual(reopened.mm.pendingEvents(), []);
});

test('a failed publication commit surfaces the error and retries the same event', (t) => {
  const db = database(t);
  const f = fixture(db.open(TEST_CONFIG, 50));
  f.mm.queue.createTicket(f.ticketReq());
  const event = f.mm.pendingEvents()[0];
  const reader = new DatabaseSync(db.filename);
  const delivered = [];
  try {
    reader.exec('BEGIN');
    reader.prepare('SELECT * FROM mm_metadata').get();
    assert.throws(() => f.mm.publishEvents((entry) => delivered.push(entry.eventId)), /locked|busy/i);
  } finally {
    reader.exec('ROLLBACK');
    reader.close();
  }
  assert.deepEqual(delivered, [event.eventId]);
  assert.equal(f.mm.pendingEvents()[0].eventId, event.eventId);
  f.mm.publishEvents((entry) => delivered.push(entry.eventId));
  assert.deepEqual(delivered, [event.eventId, event.eventId]);
});

test('facade keeps a stable copy of its configuration after store binding', (t) => {
  const db = database(t);
  const config = { ...TEST_CONFIG, supportedRaidConfigVersions: [...TEST_CONFIG.supportedRaidConfigVersions] };
  const store = db.open(config);
  const f = setup(config, { signer: createHmacSigner('local-test-key'), clock: new ManualClock(1000), ids: uuidIds },
    ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store }));
  config.supportedRaidConfigVersions[0] = 'changed';
  assert.equal(f.mm.queue.createTicket(f.ticketReq()).state, 'QUEUED');
});

test('unknown schemas, mismatched config and corrupt state fail closed', (t) => {
  const db = database(t);
  const store = db.open();
  db.close(store);
  assert.throws(() => db.open({ ...TEST_CONFIG, reservationTtlMs: 999 }), /configuration mismatch/);
  let raw = new DatabaseSync(db.filename);
  raw.exec('PRAGMA user_version = 99');
  raw.close();
  assert.throws(() => db.open(), /unknown SQLite matchmaking schema/);
  raw = new DatabaseSync(db.filename);
  raw.exec("PRAGMA user_version = 1; UPDATE mm_metadata SET state = X'00'");
  raw.close();
  assert.throws(() => db.open(), /corrupt matchmaking state/);
});

test('metadata and outbox corruption are detected before state operations', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  f.mm.queue.createTicket(f.ticketReq());
  db.close(store);
  let raw = new DatabaseSync(db.filename);
  raw.exec('UPDATE mm_metadata SET next_sequence = next_sequence + 1');
  raw.close();
  assert.throws(() => db.open(), /corrupt matchmaking metadata/);

  raw = new DatabaseSync(db.filename);
  raw.exec('UPDATE mm_metadata SET next_sequence = next_sequence - 1; UPDATE mm_outbox SET payload = X\'00\'');
  raw.close();
  assert.throws(() => db.open(), /corrupt matchmaking outbox/);
});

test('missing pending outbox rows cannot be mistaken for acknowledged events', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  f.readyServer('s1');
  db.close(store);
  const raw = new DatabaseSync(db.filename);
  raw.exec('DELETE FROM mm_outbox WHERE sequence = 1');
  raw.close();
  assert.throws(() => db.open(), /corrupt matchmaking outbox/);
});

test('corruption introduced by another connection is rejected on the next operation', (t) => {
  const db = database(t);
  const store = db.open();
  const f = fixture(store);
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const raw = new DatabaseSync(db.filename);
  raw.exec('UPDATE mm_outbox SET payload = X\'00\'');
  raw.close();
  assert.throws(() => f.mm.queue.getTicket(ticket.queueTicketId), /corrupt matchmaking outbox/);
});

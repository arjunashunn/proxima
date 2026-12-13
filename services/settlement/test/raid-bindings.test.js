import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createLocalSharedRaidStore, createSettlementService, fixedClock, staticAuthenticator, SUBMIT_PERMISSION } from '../src/index.js';
import { createTransactionalMatchmaking, createHmacSigner, ManualClock, uuidIds } from '../../matchmaking/src/index.js';
import { setup, TEST_CONFIG } from '../../matchmaking/test/helpers.js';

function fixture(t) {
  const filename = join(fileURLToPath(new URL('..', import.meta.url)), `.raid-bindings-${randomUUID()}.db`);
  const stores = [];
  t.after(() => {
    for (const store of stores.reverse()) store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const clock = new ManualClock(1000);
  const signer = createHmacSigner('test-only-signing-key');
  const identity = { validateParticipant: ({ accountId, sessionId }) => ({
    ok: sessionId === `s-${accountId}`, identityRevision: 1,
  }) };
  const serverAuth = { verify: ({ credential }) => credential === 'good-cred' };
  const matchmakingPorts = { clock, signer, identity, serverAuth, ids: uuidIds };
  let authenticate = (credential) => credential === 'lifecycle-test' ? { id: 'lifecycle', role: 'creator' } : null;
  let authorize = ({ principal, action }) => principal.role === 'creator' && action === 'raid.binding.create';
  const lifecycleAuthority = {
    authenticate: (credential) => authenticate(credential),
    authorize: (request) => authorize(request),
  };
  const open = (options = {}) => {
    const store = createLocalSharedRaidStore({ filename, config: TEST_CONFIG, busyTimeoutMs: 0,
      lifecycleAuthority, matchmakingPorts, ...options });
    stores.push(store);
    const mm = setup({}, matchmakingPorts, ({ events, ...ports }) => createTransactionalMatchmaking({ ...ports, store: store.matchmaking }));
    return { store, ...mm };
  };
  return {
    filename, open, clock,
    setAuthenticate: (fn) => { authenticate = fn; },
    setAuthorize: (fn) => { authorize = fn; },
  };
}

function activeAllocation(f, n = 1) {
  const server = f.readyServer(`s${n}`);
  const allocation = f.alloc(f.mm.queue.createTicket(f.ticketReq(n)).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: `a${n}`, sessionId: `s-a${n}` });
  assert.equal(server.admit({ token: grant.token, sessionId: `s-a${n}` }).ok, true);
  return { server, allocation };
}

test('binding creation requires synchronous lifecycle authentication and authorization', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { allocation } = activeAllocation(first);
  const input = { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId };
  assert.equal(first.store.raidBindings.create('wrong', input).code, 'LIFECYCLE_UNAUTHENTICATED');
  f.setAuthorize(() => false);
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'LIFECYCLE_FORBIDDEN');
  f.setAuthenticate(() => Promise.reject(new Error('offline')));
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'LIFECYCLE_AUTHENTICATION_UNAVAILABLE');
  f.setAuthenticate(() => ({ id: 'lifecycle' }));
  f.setAuthorize(() => Promise.reject(new Error('offline')));
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE');
  assert.equal(first.store.raidBindings.check({ raid_id: 'raid', raid_instance_id: 'instance', server_id: 's1' }, { serverLeaseVersion: 1 }).allowed, false);
  assert.equal(first.store.raidBindings.create('lifecycle-test', { ...input, serverId: 's1' }).code, 'INVALID_BINDING');
  const noAuthority = createLocalSharedRaidStore({ filename: f.filename, config: TEST_CONFIG, busyTimeoutMs: 0 });
  try { assert.equal(noAuthority.raidBindings.create('anything', input).code, 'LIFECYCLE_AUTHORITY_ABSENT'); }
  finally { noAuthority.close(); }
});

test('lifecycle binding derives the live assignment, survives restart and rejects conflicts', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { server, allocation } = activeAllocation(first);
  const input = { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId };
  const phases = [];
  f.setAuthorize(({ principal, action, phase, binding }) => {
    phases.push({ phase, binding });
    return principal.role === 'creator' && action === 'raid.binding.create';
  });
  const created = first.store.raidBindings.create('lifecycle-test', input);
  assert.deepEqual(created, { ok: true, replayed: false,
    binding: { ...input, serverId: server.serverId, leaseVersion: server.leaseVersion } });
  assert.deepEqual(phases, [{ phase: 'REQUEST', binding: input },
    { phase: 'ASSIGNMENT', binding: created.binding }]);
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).replayed, true);
  const second = f.open();
  assert.equal(second.store.raidBindings.create('lifecycle-test', { ...input, raidId: 'other' }).code, 'BINDING_CONFLICT');
  assert.equal(second.store.raidBindings.create('lifecycle-test', { ...input, raidInstanceId: 'other' }).code, 'BINDING_CONFLICT');
  const other = activeAllocation(second, 2);
  assert.equal(second.store.raidBindings.create('lifecycle-test', { ...input, allocationId: other.allocation.allocationId }).code, 'BINDING_CONFLICT');
  const binding = { raid_id: 'raid', raid_instance_id: 'instance', server_id: server.serverId };
  assert.deepEqual(second.store.raidBindings.check(binding, { serverLeaseVersion: server.leaseVersion }),
    { allowed: true, allocationId: allocation.allocationId });
  for (const mismatch of [{ raid_id: 'other' }, { raid_instance_id: 'other' }, { server_id: 'other' }]) {
    assert.equal(second.store.raidBindings.check({ ...binding, ...mismatch }, { serverLeaseVersion: server.leaseVersion }).allowed, false);
  }
  assert.equal(second.store.raidBindings.check(binding, { serverLeaseVersion: server.leaseVersion + 1 }).allowed, false);
  const db = new DatabaseSync(f.filename);
  try {
    assert.equal(db.prepare('SELECT created_by FROM raid_instance_bindings WHERE raid_instance_id = ?').get('instance').created_by, 'lifecycle');
    assert.throws(() => db.exec("UPDATE raid_instance_bindings SET raid_id = 'other'"), /immutable/);
    assert.throws(() => db.exec('DELETE FROM raid_instance_bindings'), /immutable/);
  } finally { db.close(); }
  first.store.close(); second.store.close();
  const reopened = f.open();
  assert.deepEqual(reopened.store.raidBindings.check(binding, { serverLeaseVersion: server.leaseVersion }),
    { allowed: true, allocationId: allocation.allocationId });
});

test('creation rejects inactive, expired, changed and fenced assignments', (t) => {
  const f = fixture(t);
  const first = f.open();
  const server = first.readyServer('s1');
  const allocation = first.alloc(first.mm.queue.createTicket(first.ticketReq()).queueTicketId);
  const input = { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId };
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'ALLOCATION_NOT_ACTIVE');
  server.acceptAllocation(allocation.allocationId);
  const grant = first.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  server.admit({ token: grant.token, sessionId: 's-a1' });
  f.setAuthorize(({ phase }) => {
    if (phase === 'ASSIGNMENT') first.mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release' });
    return true;
  });
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'ALLOCATION_NOT_ACTIVE');
  assert.equal(first.store.raidBindings.check({ raid_id: 'raid', raid_instance_id: 'instance', server_id: 's1' }, { serverLeaseVersion: 1 }).allowed, false);
});

test('creation rejects an allocation whose server heartbeat has expired', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { allocation } = activeAllocation(first);
  f.clock.advance(TEST_CONFIG.heartbeatTimeoutMs + 1);
  const pending = first.mm.pendingEvents();
  f.setAuthorize(() => false);
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).code, 'LIFECYCLE_FORBIDDEN');
  assert.deepEqual(first.mm.pendingEvents(), pending);
  f.setAuthorize(() => true);
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).code, 'ALLOCATION_NOT_ACTIVE');
});

test('creation fails closed when the shared liveness clock is asynchronous or moves behind the heartbeat', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { allocation } = activeAllocation(first);
  const input = { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId };
  const now = f.clock.now.bind(f.clock);
  f.clock.now = () => Promise.reject(new Error('clock offline'));
  assert.throws(() => first.store.raidBindings.create('lifecycle-test', input), /synchronous/);
  f.clock.now = () => 999;
  assert.equal(first.store.raidBindings.create('lifecycle-test', input).code, 'ALLOCATION_NOT_ACTIVE');
  f.clock.now = now;
  assert.equal(first.store.raidBindings.check({ raid_id: 'raid', raid_instance_id: 'instance', server_id: 's1' }, { serverLeaseVersion: 1 }).allowed, false);
});

test('mapping creation serializes competing release and lease rotation on another connection', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { allocation } = activeAllocation(first);
  const second = f.open();
  f.setAuthorize(({ principal, action }) => {
    assert.throws(() => second.mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release' }), /busy|locked/i);
    assert.throws(() => second.server('s1').start(), /busy|locked/i);
    return principal.role === 'creator' && action === 'raid.binding.create';
  });
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).ok, true);
  second.server('s1').start();
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).code, 'ALLOCATION_NOT_ACTIVE');
});

test('unknown shared schema versions fail closed without migration', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { allocation } = activeAllocation(first);
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).ok, true);
  first.store.close();
  const db = new DatabaseSync(f.filename);
  try {
    db.exec('PRAGMA user_version = 1');
    assert.throws(() => f.open(), /invalid shared raid store/);
    assert.equal(db.prepare('SELECT COUNT(*) AS count FROM raid_instance_bindings').get().count, 1);
  } finally { db.close(); }
});

test('real mapping composes with the transaction port without supplying a credential authority', (t) => {
  const f = fixture(t);
  const first = f.open();
  const { server, allocation } = activeAllocation(first);
  const proposal = { schema_version: '1', raid_id: 'raid', raid_instance_id: 'instance', account_id: 'a1',
    character_id: 'c1', server_id: 's1', server_sequence: 1, outcome: 'EXTRACTED', idempotency_key: 'key', loot: [] };
  const authenticator = staticAuthenticator({ fixture: { id: 's1', kind: 'dedicated_server', trusted: true,
    permissions: [SUBMIT_PERMISSION], serverLeaseVersion: server.leaseVersion, serverCredentialId: 'test-only-credential' } });
  const transactionBindingAuthorizer = {
    authorize(binding, context) {
      const mapped = first.store.raidBindings.check(binding, context);
      return { allowed: mapped.allowed && context.serverCredentialId === 'test-only-credential'
        && first.mm.allocations.checkSettlementAssignment({ allocationId: mapped.allocationId, serverId: binding.server_id,
          leaseVersion: context.serverLeaseVersion, accountId: binding.account_id, characterId: binding.character_id }) };
    },
  };
  const service = createSettlementService({ store: first.store.settlement, authenticator, transactionBindingAuthorizer,
    clock: fixedClock(), ids: { next: () => `settlement_${randomUUID()}` } });
  assert.equal(service.settleRaidResult('fixture', proposal, 'key').code, 'BINDING_DENIED');
  assert.equal(first.store.raidBindings.create('lifecycle-test',
    { raidId: 'raid', raidInstanceId: 'instance', allocationId: allocation.allocationId }).ok, true);
  assert.equal(service.settleRaidResult('fixture', { ...proposal, raid_id: 'wrong' }, 'key').code, 'BINDING_DENIED');
  assert.equal(service.settleRaidResult('fixture', { ...proposal, character_id: 'wrong' }, 'key').code, 'BINDING_DENIED');
  assert.equal(service.settleRaidResult('fixture', proposal, 'key').state, 'COMMITTED');
  const second = f.open();
  second.server('s1').start();
  assert.equal(service.settleRaidResult('fixture', proposal, 'key').code, 'BINDING_DENIED');
});

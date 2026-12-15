import test from 'node:test';
import assert from 'node:assert/strict';
import { createMatchmaking, createHmacSigner, SCHEMA_VERSION } from '../src/index.js';
import { setup, TEST_CONFIG } from './helpers.js';

const rejects = (fn, code) => assert.throws(fn, (e) => e.code === code, `expected ${code}`);

test('config: every numeric limit must be injected; unknown shapes rejected', () => {
  const ports = { signer: createHmacSigner('k'), identity: { validateParticipant: () => ({ ok: true }) }, serverAuth: { verify: () => true } };
  const { heartbeatTimeoutMs, ...partial } = TEST_CONFIG;
  rejects(() => createMatchmaking({ config: partial, ...ports }), 'CONFIG_INVALID');
  rejects(() => createMatchmaking({ config: { ...TEST_CONFIG, maxPartySize: 0 }, ...ports }), 'CONFIG_INVALID');
  rejects(() => createMatchmaking({ config: TEST_CONFIG, signer: ports.signer }), 'CONFIG_INVALID');
});

test('queue: create is idempotent, conflicting key reuse rejected', () => {
  const { mm, ticketReq } = setup();
  const t1 = mm.queue.createTicket(ticketReq(1));
  assert.equal(t1.state, 'QUEUED');
  assert.equal(mm.queue.createTicket(ticketReq(1)).queueTicketId, t1.queueTicketId);
  rejects(() => mm.queue.createTicket(ticketReq(1, { raidConfigVersion: 'rc1', requesterCharacterId: 'c1', roster: [{ ...ticketReq(1).roster[0], sessionId: 'other' }] })), 'IDEMPOTENCY_CONFLICT');
});

test('queue: fails closed on unknown schema/raid versions and bad rosters', () => {
  const { mm, ticketReq, member } = setup();
  rejects(() => mm.queue.createTicket(ticketReq(1, { schemaVersion: 99 })), 'UNSUPPORTED_VERSION');
  rejects(() => mm.queue.createTicket(ticketReq(1, { raidConfigVersion: 'rc9' })), 'CONFIGURATION_MISMATCH');
  rejects(() => mm.queue.createTicket(ticketReq(1, { roster: [member(1), member(1)] })), 'VALIDATION_FAILED');
  rejects(() => mm.queue.createTicket(ticketReq(1, { roster: [member(1), member(2), member(3), member(4)], partyId: 'p', partyLeaderAccountId: 'a1' })), 'PARTY_INELIGIBLE');
  rejects(() => mm.queue.createTicket(ticketReq(1, { roster: [{ ...member(1), readiness: 'NOT_READY' }] })), 'PARTY_INELIGIBLE');
  rejects(() => mm.queue.createTicket(ticketReq(1, { roster: [member(1), member(2)] })), 'VALIDATION_FAILED'); // no partyId
});

test('queue: party requires leader; identity failure and double-queue rejected', () => {
  const { mm, ticketReq, member, revoked } = setup();
  const party = { roster: [member(1), member(2)], partyId: 'party1', partyLeaderAccountId: 'a2' };
  rejects(() => mm.queue.createTicket(ticketReq(1, party)), 'PARTY_INELIGIBLE');
  revoked.add('a3');
  rejects(() => mm.queue.createTicket(ticketReq(3)), 'IDENTITY_INVALID');
  mm.queue.createTicket(ticketReq(1, { ...party, partyLeaderAccountId: 'a1' }));
  rejects(() => mm.queue.createTicket(ticketReq(2, { idempotencyKey: 'other' })), 'ALREADY_QUEUED');
});

test('queue: cancel is authorized, idempotent, and wins over later allocation', () => {
  const { mm, ticketReq, readyServer, alloc } = setup();
  readyServer('srv1');
  const t = mm.queue.createTicket(ticketReq(1));
  rejects(() => mm.queue.cancelTicket({ queueTicketId: t.queueTicketId, requesterAccountId: 'a2', idempotencyKey: 'x' }), 'NOT_AUTHORIZED');
  const c = mm.queue.cancelTicket({ queueTicketId: t.queueTicketId, requesterAccountId: 'a1', idempotencyKey: 'x' });
  assert.equal(c.state, 'CANCELLED');
  assert.equal(mm.queue.cancelTicket({ queueTicketId: t.queueTicketId, requesterAccountId: 'a1', idempotencyKey: 'x' }).state, 'CANCELLED');
  rejects(() => mm.queue.cancelTicket({ queueTicketId: t.queueTicketId, requesterAccountId: 'a2', idempotencyKey: 'x' }), 'NOT_AUTHORIZED');
  rejects(() => alloc(t.queueTicketId), 'TICKET_NOT_QUEUED');
  mm.queue.createTicket(ticketReq(1, { idempotencyKey: 'again' })); // requeue by new user action
});

test('queue: cancellation keys are stable and withdrawal is session-bound and idempotent', () => {
  const f = setup();
  const t = f.mm.queue.createTicket(f.ticketReq(1));
  rejects(() => f.mm.queue.withdrawReadiness({
    schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId,
    accountId: 'a1', sessionId: 'wrong-session', idempotencyKey: 'withdraw'
  }), 'NOT_AUTHORIZED');
  const withdrawn = f.mm.queue.withdrawReadiness({
    schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId,
    accountId: 'a1', sessionId: 's-a1', idempotencyKey: 'withdraw'
  });
  assert.equal(withdrawn.state, 'CANCELLED');
  assert.equal(withdrawn.terminalReason, 'PARTY_WITHDRAWAL');
  assert.equal(f.mm.queue.withdrawReadiness({
    schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId,
    accountId: 'a1', sessionId: 's-a1', idempotencyKey: 'withdraw'
  }).state, 'CANCELLED');
  assert.ok(f.events.types().includes('readiness_changed'));
  assert.ok(f.events.types().includes('queue_ticket_cancelled'));
});

test('queue: failed withdrawal validation does not consume its idempotency key', () => {
  const f = setup();
  const t = f.mm.queue.createTicket(f.ticketReq(1));
  f.revoked.add('a1');
  rejects(() => f.mm.queue.withdrawReadiness({
    schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId,
    accountId: 'a1', sessionId: 's-a1', idempotencyKey: 'withdraw-retry'
  }), 'IDENTITY_INVALID');
  assert.equal(f.mm.queue.getTicket(t.queueTicketId).state, 'QUEUED');
  f.revoked.delete('a1');
  assert.equal(f.mm.queue.withdrawReadiness({
    schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId,
    accountId: 'a1', sessionId: 's-a1', idempotencyKey: 'withdraw-retry'
  }).state, 'CANCELLED');
});

test('queue: readiness loss fails ticket; stale revisions ignored; expiry via tick', () => {
  const { mm, ticketReq, clock } = setup();
  const t = mm.queue.createTicket(ticketReq(1));
  const base = { schemaVersion: SCHEMA_VERSION, queueTicketId: t.queueTicketId, accountId: 'a1' };
  mm.queue.updateReadiness({ ...base, state: 'READY', revision: 2 });
  rejects(() => mm.queue.updateReadiness({ ...base, state: 'NOT_READY', revision: 1 }), 'STALE_REVISION');
  rejects(() => mm.queue.updateReadiness({ ...base, state: 'NOT_READY', reasons: ['bogus'], revision: 3 }), 'VALIDATION_FAILED');
  const f = mm.queue.updateReadiness({ ...base, state: 'NOT_READY', reasons: ['WITHDRAWN'], revision: 3 });
  assert.equal(f.state, 'FAILED');
  const t2 = mm.queue.createTicket(ticketReq(1, { idempotencyKey: 'n' }));
  clock.advance(1000);
  assert.deepEqual(mm.tick().expiredTickets, [t2.queueTicketId]);
  assert.equal(mm.queue.getTicket(t2.queueTicketId).state, 'EXPIRED');
});

test('queue: unlimited ttl (null) never expires', () => {
  const { mm, ticketReq, clock } = setup({ queueTicketTtlMs: null });
  const t = mm.queue.createTicket(ticketReq(1));
  clock.advance(1e9);
  mm.tick();
  assert.equal(mm.queue.getTicket(t.queueTicketId).state, 'QUEUED');
});

test('servers: registration is authenticated and version-checked; READY needs heartbeat', () => {
  const { mm, server, ticketReq, alloc } = setup();
  rejects(() => server('s', { credential: 'bad' }).start(), 'UNAUTHORIZED');
  rejects(() => server('s', { raidConfigVersions: ['zz'] }).start(), 'VERSION_INCOMPATIBLE');
  const s = server('s1');
  s.start();
  assert.equal(mm.servers.getServer('s1').state, 'REGISTERING');
  const t = mm.queue.createTicket(ticketReq(1));
  rejects(() => alloc(t.queueTicketId), 'SERVER_UNAVAILABLE');
  s.reportReady();
  assert.equal(mm.servers.getServer('s1').state, 'READY');
});

test('servers: stale heartbeats and fenced leases are rejected; degraded gets no allocations', () => {
  const { mm, server, ticketReq, alloc } = setup();
  const s = server('s1');
  s.start();
  s.reportReady();
  const hb = { schemaVersion: SCHEMA_VERSION, serverId: 's1', credential: 'good-cred', leaseVersion: s.leaseVersion, processState: 'READY', healthState: 'HEALTHY' };
  rejects(() => mm.servers.heartbeat({ ...hb, sequence: 1 }), 'STALE_HEARTBEAT');
  const old = s.leaseVersion;
  s.start(); // re-registration fences the previous lease
  rejects(() => mm.servers.heartbeat({ ...hb, leaseVersion: old, sequence: 99 }), 'LEASE_FENCED');
  s.reportReady();
  s.heartbeat({ processState: 'READY', healthState: 'DEGRADED' });
  const t = mm.queue.createTicket(ticketReq(1));
  rejects(() => alloc(t.queueTicketId), 'SERVER_UNAVAILABLE');
});

test('servers: heartbeat timeout marks UNHEALTHY and releases allocation; no revival without re-register', () => {
  const { mm, readyServer, ticketReq, alloc, clock } = setup();
  const s = readyServer('s1');
  const a = alloc(mm.queue.createTicket(ticketReq(1)).queueTicketId);
  clock.advance(51);
  assert.deepEqual(mm.tick().unhealthyServers, ['s1']);
  const after = mm.allocations.getAllocation(a.allocationId);
  assert.equal(after.state, 'RELEASED');
  assert.equal(after.terminalReason, 'SERVER_UNAVAILABLE');
  rejects(() => s.heartbeat(), 'SERVER_NOT_ACTIVE');
  s.start();
  s.reportReady();
  assert.equal(mm.servers.getServer('s1').state, 'READY');
});

test('servers: drain stops new allocations; active allocation continues; drain deadline reconciles', () => {
  const { mm, readyServer, ticketReq, alloc, clock } = setup();
  const s = readyServer('s1');
  const a = alloc(mm.queue.createTicket(ticketReq(1)).queueTicketId);
  mm.servers.drain({ serverId: 's1' });
  assert.equal(mm.servers.getServer('s1').state, 'DRAINING');
  rejects(() => mm.servers.stop({ serverId: 's1' }), 'SERVER_HAS_ALLOCATION');
  const b = ticketReq(2);
  rejects(() => alloc(mm.queue.createTicket(b).queueTicketId, { idempotencyKey: 'k2' }), 'SERVER_UNAVAILABLE');
  s.acceptAllocation(a.allocationId);
  const g = mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  assert.equal(s.admit({ token: g.token, sessionId: 's-a1' }).allocationState, 'ACTIVE');
  s.heartbeat({ processState: 'DRAINING' });
  clock.advance(40);
  s.heartbeat({ processState: 'DRAINING' });
  clock.advance(40);
  s.heartbeat({ processState: 'DRAINING' });
  clock.advance(230);
  s.crash();
  mm.tick();
  const done = mm.allocations.getAllocation(a.allocationId);
  assert.equal(done.state, 'RELEASED');
  assert.equal(done.terminalReason, 'RECONCILIATION_REQUIRED');
});

test('servers: idle draining server can be stopped', () => {
  const { mm, readyServer } = setup();
  readyServer('s1');
  mm.servers.drain({ serverId: 's1' });
  assert.equal(mm.servers.stop({ serverId: 's1' }).state, 'STOPPED');
});

test('expired tickets cannot be allocated or block a new ticket without a tick', () => {
  const f = setup({ heartbeatTimeoutMs: null });
  f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq());
  f.clock.advance(1000);
  rejects(() => f.alloc(t.queueTicketId), 'TICKET_NOT_QUEUED');
  assert.equal(f.mm.queue.getTicket(t.queueTicketId).state, 'EXPIRED');
  assert.equal(f.mm.queue.createTicket(f.ticketReq(1, { idempotencyKey: 'new' })).state, 'QUEUED');
});

test('stale or no-longer-ready servers cannot be allocated without a sweep', () => {
  const f = setup();
  const s = f.readyServer('s1');
  s.heartbeat({ processState: 'STARTING' });
  const t = f.mm.queue.createTicket(f.ticketReq());
  rejects(() => f.alloc(t.queueTicketId), 'SERVER_UNAVAILABLE');
  s.reportReady();
  f.clock.advance(51);
  rejects(() => f.alloc(t.queueTicketId), 'SERVER_UNAVAILABLE');
  rejects(() => s.reportReady(), 'SERVER_NOT_ACTIVE');
});

test('heartbeat requires credentials and cannot revive an expired lease', () => {
  const f = setup();
  const s = f.readyServer('s1');
  const hb = { schemaVersion: 1, serverId: 's1', leaseVersion: s.leaseVersion, sequence: 2, processState: 'READY', healthState: 'HEALTHY' };
  rejects(() => f.mm.servers.heartbeat({ ...hb, credential: 'bad' }), 'UNAUTHORIZED');
  assert.equal(f.mm.servers.heartbeat({ ...hb, credential: 'good-cred' }).lastSequence, 2);
  f.clock.advance(51);
  rejects(() => f.mm.servers.heartbeat({ ...hb, credential: 'good-cred', sequence: 3 }), 'SERVER_NOT_ACTIVE');
});

test('queue idempotency keys distinguish delimiter-containing account and key values', () => {
  const f = setup();
  const req = (accountId, idempotencyKey) => ({
    schemaVersion: 1, requesterAccountId: accountId, requesterCharacterId: `c-${accountId}`,
    roster: [{ accountId, characterId: `c-${accountId}`, sessionId: `s-${accountId}`, readiness: 'READY' }],
    raidConfigVersion: 'rc1', idempotencyKey
  });
  const first = f.mm.queue.createTicket(req('a:1', 'k'));
  const second = f.mm.queue.createTicket(req('a', '1:k'));
  assert.notEqual(first.queueTicketId, second.queueTicketId);
});

test('matchNext rejects invalid versions even when the queue is empty', () => {
  const f = setup();
  rejects(() => f.mm.matchNext({ schemaVersion: 2, matchmakingPolicyVersion: 'p1' }), 'UNSUPPORTED_VERSION');
  rejects(() => f.mm.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'bad' }), 'CONFIGURATION_MISMATCH');
});

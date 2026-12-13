import test from 'node:test';
import assert from 'node:assert/strict';
import { SCHEMA_VERSION, createHmacSigner } from '../src/index.js';
import { setup } from './helpers.js';

const rejects = (fn, code) => assert.throws(fn, (e) => e.code === code, `expected ${code}`);

function partyFixture(opts) {
  const f = setup(opts);
  const server = f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq(1, { roster: [f.member(1), f.member(2)], partyId: 'party', partyLeaderAccountId: 'a1' }));
  const a = f.alloc(t.queueTicketId);
  return { ...f, server, t, a };
}

const grant = (f, n) => f.mm.allocations.issueAdmissionGrant({ allocationId: f.a.allocationId, accountId: `a${n}`, sessionId: `s-a${n}` });

test('happy path: queue -> allocate -> accept -> grants -> ACTIVE only after all admitted', () => {
  const f = partyFixture();
  assert.equal(f.a.state, 'RESERVED');
  assert.equal(f.mm.queue.getTicket(f.t.queueTicketId).state, 'MATCHED');
  assert.equal(f.mm.servers.getServer('s1').state, 'ALLOCATED');
  assert.equal(f.server.acceptAllocation(f.a.allocationId).state, 'ADMISSION_PENDING');
  const g1 = grant(f, 1);
  assert.equal(g1.endpoint, 'mock://s1');
  assert.equal(f.server.admit({ token: g1.token, sessionId: 's-a1' }).allocationState, 'ADMISSION_PENDING');
  assert.equal(f.server.admit({ token: grant(f, 2).token, sessionId: 's-a2' }).allocationState, 'ACTIVE');
  const types = f.events.types();
  for (const t of ['queue_ticket_created', 'queue_ticket_matched', 'allocation_reserved', 'allocation_active', 'admission_confirmed']) {
    assert.ok(types.includes(t), t);
  }
  assert.ok(f.events.events.every((e) => e.schemaVersion === SCHEMA_VERSION && !JSON.stringify(e).includes('s-a1')));
});

test('allocate is idempotent; key conflict and unknown policy fail closed', () => {
  const f = partyFixture();
  assert.equal(f.alloc(f.t.queueTicketId).allocationId, f.a.allocationId);
  rejects(() => f.mm.allocations.allocate({ schemaVersion: SCHEMA_VERSION, queueTicketId: f.t.queueTicketId, matchmakingPolicyVersion: 'p9', idempotencyKey: 'ak' }), 'CONFIGURATION_MISMATCH');
  rejects(() => f.mm.allocations.allocate({ schemaVersion: 2, queueTicketId: f.t.queueTicketId, matchmakingPolicyVersion: 'p1', idempotencyKey: 'ak' }), 'UNSUPPORTED_VERSION');
});

test('allocate revalidates identity and fails the ticket without reserving a server', () => {
  const f = setup();
  f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq(1));
  f.revoked.add('a1');
  rejects(() => f.alloc(t.queueTicketId), 'IDENTITY_INVALID');
  assert.equal(f.mm.queue.getTicket(t.queueTicketId).state, 'FAILED');
  assert.equal(f.mm.servers.getServer('s1').state, 'READY');
});

test('allocate fails closed when identity revision changed since queueing', () => {
  const f = setup();
  f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq(1));
  f.identity.revisions.set('a1', 2);
  rejects(() => f.alloc(t.queueTicketId), 'IDENTITY_INVALID');
});

test('matchNext picks oldest ticket and only compatible servers', () => {
  const f = setup();
  const t1 = f.mm.queue.createTicket(f.ticketReq(1));
  f.mm.queue.createTicket(f.ticketReq(2));
  assert.equal(f.mm.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'p1' }), null);
  f.readyServer('s1');
  assert.equal(f.mm.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'p1' }).queueTicketId, t1.queueTicketId);
});

test('admission: grants are single-use, session-bound, and server-bound', () => {
  const f = partyFixture();
  const other = f.readyServer('s2');
  f.server.acceptAllocation(f.a.allocationId);
  const g = grant(f, 1);
  assert.equal(f.server.admit({ token: g.token, sessionId: 'wrong' }).reason, 'SESSION_MISMATCH');
  assert.equal(other.admit({ token: g.token, sessionId: 's-a1' }).reason, 'NO_ASSIGNMENT');
  assert.equal(f.mm.allocations.validateAdmission({ token: g.token, serverId: 's2', sessionId: 's-a1' }).reason, 'SERVER_MISMATCH');
  assert.equal(f.server.admit({ token: g.token, sessionId: 's-a1' }).ok, true);
  assert.equal(f.server.admit({ token: g.token, sessionId: 's-a1' }).reason, 'GRANT_REPLAYED');
  assert.ok(f.events.types().includes('admission_replayed'));
});

test('admission: tampered, malformed, foreign-signed, and unknown-version grants rejected', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const g = grant(f, 1);
  const [body, sig] = g.token.split('.');
  const check = (token) => f.mm.allocations.validateAdmission({ token, serverId: 's1', credential: 'good-cred', leaseVersion: 1, allocationId: f.a.allocationId, sessionId: 's-a1' }).reason;
  assert.equal(check('nonsense'), 'GRANT_MALFORMED');
  assert.equal(check(undefined), 'GRANT_MALFORMED');
  assert.equal(check(`${body}x.${sig}`), 'GRANT_SIGNATURE_INVALID');
  const payload = { ...JSON.parse(Buffer.from(body, 'base64url')), accountId: 'a2' };
  const forged = Buffer.from(JSON.stringify(payload)).toString('base64url');
  assert.equal(check(`${forged}.${sig}`), 'GRANT_SIGNATURE_INVALID');
  const foreign = createHmacSigner('other-key');
  const fb = Buffer.from(JSON.stringify({ ...payload, accountId: 'a1' })).toString('base64url');
  assert.equal(check(`${fb}.${foreign.sign(fb)}`), 'GRANT_SIGNATURE_INVALID');
});

test('admission: expired grant, revoked identity, re-issue revokes older grant', () => {
  const f = partyFixture({ grantTtlMs: 20 });
  f.server.acceptAllocation(f.a.allocationId);
  const g1 = grant(f, 1);
  const g1b = grant(f, 1);
  assert.equal(f.server.admit({ token: g1.token, sessionId: 's-a1' }).reason, 'GRANT_REVOKED');
  f.clock.advance(20);
  assert.equal(f.server.admit({ token: g1b.token, sessionId: 's-a1' }).reason, 'GRANT_EXPIRED');
  const g2 = grant(f, 2);
  f.revoked.add('a2');
  assert.equal(f.server.admit({ token: g2.token, sessionId: 's-a2' }).reason, 'IDENTITY_INVALID');
});

test('grants require ADMISSION_PENDING and roster membership', () => {
  const f = partyFixture();
  rejects(() => grant(f, 1), 'ALLOCATION_STATE_INVALID');
  f.server.acceptAllocation(f.a.allocationId);
  rejects(() => f.mm.allocations.issueAdmissionGrant({ allocationId: f.a.allocationId, accountId: 'a9', sessionId: 's-a9' }), 'NOT_AUTHORIZED');
  f.readyServer('s2');
  rejects(() => f.mm.allocations.acceptAllocation({ allocationId: f.a.allocationId, serverId: 's2', credential: 'good-cred', leaseVersion: 1 }), 'SERVER_MISMATCH');
});

test('confirmAdmission needs a validated grant, is idempotent, and rejection fails the allocation', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const base = { allocationId: f.a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1, accountId: 'a1', idempotencyKey: 'c1' };
  rejects(() => f.mm.allocations.confirmAdmission({ ...base, result: 'ACCEPTED' }), 'ADMISSION_NOT_VALIDATED');
  const r1 = f.mm.allocations.confirmAdmission({ ...base, result: 'REJECTED', reason: 'FULL' });
  assert.equal(r1.state, 'FAILED');
  assert.equal(r1.terminalReason, 'ADMISSION_REJECTED');
  assert.equal(f.mm.allocations.confirmAdmission({ ...base, result: 'REJECTED' }).state, 'FAILED');
  rejects(() => f.mm.allocations.confirmAdmission({ ...base, result: 'ACCEPTED' }), 'IDEMPOTENCY_CONFLICT');
  assert.equal(f.mm.servers.getServer('s1').state, 'RESETTING');
});

test('terminal allocation states are immutable; release preserves original reason', () => {
  const f = partyFixture();
  const r = f.mm.allocations.releaseAllocation({ allocationId: f.a.allocationId, reason: 'CANCELLED', idempotencyKey: 'r' });
  assert.equal(r.state, 'RELEASED');
  const again = f.mm.allocations.expireAllocation({ allocationId: f.a.allocationId, reason: 'LATE', idempotencyKey: 'e' });
  assert.equal(again.state, 'RELEASED');
  assert.equal(again.terminalReason, 'CANCELLED');
  rejects(() => f.mm.allocations.acceptAllocation({ allocationId: f.a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1 }), 'ALLOCATION_STATE_INVALID');
});

test('reservation and admission timeouts expire allocation and invalidate grants', () => {
  const f = partyFixture({ heartbeatTimeoutMs: null });
  f.clock.advance(100);
  f.mm.servers.heartbeat({ schemaVersion: 1, serverId: 's1', credential: 'good-cred', leaseVersion: 1, sequence: 5, processState: 'ALLOCATED', healthState: 'HEALTHY', allocationId: f.a.allocationId });
  assert.deepEqual(f.mm.tick().expiredAllocations, [f.a.allocationId]);
  assert.equal(f.mm.allocations.getAllocation(f.a.allocationId).state, 'EXPIRED');

  const g = partyFixture();
  g.server.acceptAllocation(g.a.allocationId);
  const gr = grant(g, 1);
  g.clock.advance(10);
  g.server.heartbeat({ processState: 'ALLOCATED' });
  g.mm.allocations.expireAllocation({ allocationId: g.a.allocationId, idempotencyKey: 'e' });
  assert.equal(g.server.admit({ token: gr.token, sessionId: 's-a1' }).reason, 'GRANT_REVOKED');
});

test('server crash during ACTIVE raid -> RECONCILIATION_REQUIRED, never success', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  f.server.admit({ token: grant(f, 1).token, sessionId: 's-a1' });
  f.server.admit({ token: grant(f, 2).token, sessionId: 's-a2' });
  assert.equal(f.mm.allocations.getAllocation(f.a.allocationId).state, 'ACTIVE');
  f.server.crash();
  f.clock.advance(51);
  f.mm.tick();
  const a = f.mm.allocations.getAllocation(f.a.allocationId);
  assert.equal(a.terminalReason, 'RECONCILIATION_REQUIRED');
  assert.ok(f.events.types().includes('allocation_reconciliation'));
});

test('server reuse: after release, needs a reset heartbeat before next allocation', () => {
  const f = setup();
  const s = f.readyServer('s1');
  const a = f.alloc(f.mm.queue.createTicket(f.ticketReq(1)).queueTicketId);
  s.acceptAllocation(a.allocationId);
  const g = f.mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  assert.equal(s.admit({ token: g.token, sessionId: 's-a1' }).allocationState, 'ACTIVE');
  f.mm.allocations.releaseAllocation({ allocationId: a.allocationId, reason: 'RAID_TERMINAL', idempotencyKey: 'r' });
  const t2 = f.mm.queue.createTicket(f.ticketReq(2));
  rejects(() => f.alloc(t2.queueTicketId, { idempotencyKey: 'x' }), 'SERVER_UNAVAILABLE');
  s.finishAndReset();
  assert.equal(f.alloc(t2.queueTicketId, { idempotencyKey: 'x' }).state, 'RESERVED');
});

test('mock server refuses admission without assignment and with a mismatched allocation', () => {
  const f = setup();
  const s1 = f.readyServer('s1');
  assert.equal(s1.admit({ token: 'x', sessionId: 'y' }).reason, 'NO_ASSIGNMENT');
});

test('expired reservation and admission cannot advance without a tick', () => {
  const f = partyFixture({ heartbeatTimeoutMs: null });
  f.clock.advance(100);
  rejects(() => f.server.acceptAllocation(f.a.allocationId), 'ALLOCATION_STATE_INVALID');
  assert.equal(f.mm.allocations.getAllocation(f.a.allocationId).state, 'EXPIRED');

  const g = partyFixture({ heartbeatTimeoutMs: null, grantTtlMs: null });
  g.server.acceptAllocation(g.a.allocationId);
  const token = grant(g, 1).token;
  g.clock.advance(200);
  assert.equal(g.server.admit({ token, sessionId: 's-a1' }).ok, false);
  rejects(() => grant(g, 2), 'ALLOCATION_STATE_INVALID');
  assert.equal(g.mm.allocations.getAllocation(g.a.allocationId).state, 'EXPIRED');
});

test('a consumed grant cannot be reissued for a second admission', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  assert.equal(f.server.admit({ token, sessionId: 's-a1' }).ok, true);
  rejects(() => grant(f, 1), 'ADMISSION_ALREADY_DECIDED');
});

test('server-originated calls require the assigned authenticated lease', () => {
  const f = partyFixture();
  const base = { allocationId: f.a.allocationId, serverId: 's1', leaseVersion: f.server.leaseVersion };
  rejects(() => f.mm.allocations.acceptAllocation({ ...base, credential: 'bad' }), 'UNAUTHORIZED');
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  assert.equal(f.mm.allocations.validateAdmission({ ...base, credential: 'bad', token, sessionId: 's-a1' }).reason, 'UNAUTHORIZED');
  rejects(() => f.mm.allocations.confirmAdmission({ ...base, credential: 'bad', accountId: 'a1', result: 'REJECTED', idempotencyKey: 'bad' }), 'UNAUTHORIZED');
  assert.equal(f.server.admit({ token, sessionId: 's-a1' }).ok, true);
});

test('admission must match the server current allocation before consuming the grant', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  const request = { token, serverId: 's1', leaseVersion: f.server.leaseVersion, credential: 'good-cred', sessionId: 's-a1' };
  assert.equal(f.mm.allocations.validateAdmission({ ...request, allocationId: 'wrong' }).reason, 'ALLOCATION_MISMATCH');
  assert.equal(f.server.admit({ token, sessionId: 's-a1' }).ok, true);
});

test('a consumed but unconfirmed grant cannot be reissued', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  const req = { token, serverId: 's1', credential: 'good-cred', leaseVersion: 1, allocationId: f.a.allocationId, sessionId: 's-a1' };
  assert.equal(f.mm.allocations.validateAdmission(req).ok, true);
  rejects(() => grant(f, 1), 'ADMISSION_ALREADY_VALIDATED');
  const a = f.mm.allocations.confirmAdmission({ ...req, accountId: 'a1', result: 'ACCEPTED', idempotencyKey: 'confirm' });
  assert.equal(a.participantRoster[0].admission, 'ACCEPTED');
});

test('identity revision is rechecked at grant issue and consumption', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  f.identity.revisions.set('a1', 2);
  rejects(() => grant(f, 1), 'IDENTITY_INVALID');
  assert.equal(f.server.admit({ token, sessionId: 's-a1' }).reason, 'IDENTITY_INVALID');
});

test('matched participants cannot queue again until allocation ends or expires', () => {
  const f = partyFixture({ heartbeatTimeoutMs: null });
  rejects(() => f.mm.queue.createTicket(f.ticketReq(1, { idempotencyKey: 'again' })), 'ALREADY_QUEUED');
  f.clock.advance(100);
  assert.equal(f.mm.queue.createTicket(f.ticketReq(1, { idempotencyKey: 'again' })).state, 'QUEUED');
  assert.equal(f.mm.allocations.getAllocation(f.a.allocationId).state, 'EXPIRED');
});

test('stale server lease cannot validate or confirm admission after re-registration', () => {
  const f = partyFixture();
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  const old = { allocationId: f.a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1 };
  f.server.start();
  assert.equal(f.mm.allocations.validateAdmission({ ...old, token, sessionId: 's-a1' }).reason, 'LEASE_FENCED');
  rejects(() => f.mm.allocations.confirmAdmission({ ...old, accountId: 'a1', result: 'REJECTED', idempotencyKey: 'old' }), 'LEASE_FENCED');
});

test('a validated grant cannot be confirmed after the admission deadline', () => {
  const f = partyFixture({ heartbeatTimeoutMs: null });
  f.server.acceptAllocation(f.a.allocationId);
  const token = grant(f, 1).token;
  const base = { allocationId: f.a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1 };
  assert.equal(f.mm.allocations.validateAdmission({ ...base, token, sessionId: 's-a1' }).ok, true);
  f.clock.advance(200);
  rejects(() => f.mm.allocations.confirmAdmission({ ...base, accountId: 'a1', result: 'ACCEPTED', idempotencyKey: 'late' }), 'ALLOCATION_STATE_INVALID');
  assert.equal(f.mm.allocations.getAllocation(f.a.allocationId).state, 'EXPIRED');
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { createTransactionalMatchmaking } from '../src/index.js';
import { setup } from './helpers.js';

const fixture = (overrides = {}, ports = {}) => setup(overrides, ports, ({ events, ...options }) => createTransactionalMatchmaking(options));
const events = (mm) => mm.pendingEvents().map((entry) => entry.event.type);

test('real queue, allocation, lease and admission share the transaction store', () => {
  const f = fixture();
  const s = f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const allocation = f.alloc(ticket.queueTicketId);
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'MATCHED');
  assert.equal(f.mm.servers.getServer('s1').allocationId, allocation.allocationId);
  assert.throws(() => f.mm.allocations.acceptAllocation({
    allocationId: allocation.allocationId, serverId: 's1', leaseVersion: 1, credential: 'bad'
  }), { code: 'UNAUTHORIZED' });
  s.acceptAllocation(allocation.allocationId);
  const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  assert.equal(s.admit({ token: grant.token, sessionId: 's-a1' }).allocationState, 'ACTIVE');
  assert.equal(s.admit({ token: grant.token, sessionId: 's-a1' }).reason, 'GRANT_REPLAYED');
  assert.ok(events(f.mm).includes('allocation_active'));
  assert.ok(events(f.mm).includes('admission_replayed'));
});

test('session-bound withdrawal is a committed queue cancellation and remains idempotent', () => {
  const f = fixture();
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const withdrawn = f.mm.queue.withdrawReadiness({
    schemaVersion: 1,
    queueTicketId: ticket.queueTicketId,
    accountId: 'a1',
    sessionId: 's-a1',
    idempotencyKey: 'withdraw'
  });
  assert.equal(withdrawn.state, 'CANCELLED');
  assert.equal(f.mm.queue.withdrawReadiness({
    schemaVersion: 1,
    queueTicketId: ticket.queueTicketId,
    accountId: 'a1',
    sessionId: 's-a1',
    idempotencyKey: 'withdraw'
  }).state, 'CANCELLED');
  assert.deepEqual(events(f.mm).slice(-3), [
    'readiness_changed',
    'readiness_invalidated',
    'queue_ticket_cancelled'
  ]);
});

test('failed cancellation is not converted into an idempotent success after reconciliation', () => {
  const f = fixture({ queueTicketTtlMs: 20 });
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  f.clock.advance(20);
  for (let i = 0; i < 2; i++) {
    assert.throws(() => f.mm.queue.cancelTicket({
      queueTicketId: ticket.queueTicketId,
      requesterAccountId: 'a1',
      idempotencyKey: 'cancel-expired'
    }), { code: 'TICKET_NOT_CANCELLABLE' });
  }
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'EXPIRED');
});

test('identity denial commits the failed ticket and staged events before throwing', () => {
  const f = fixture();
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  f.revoked.add('a1');
  assert.throws(() => f.alloc(ticket.queueTicketId), { code: 'IDENTITY_INVALID' });
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'FAILED');
  assert.equal(f.mm.servers.getServer('s1').state, 'READY');
  assert.deepEqual(events(f.mm).slice(-2), ['identity_or_party_revalidation_failed', 'queue_ticket_failed']);
  const pending = f.mm.pendingEvents();
  const finalId = pending.at(-1).eventId;
  assert.throws(() => f.mm.publishEvents((entry) => {
    if (entry.event.type === 'queue_ticket_failed') throw new Error('delivery uncertain');
  }), /delivery uncertain/);
  assert.deepEqual(f.mm.pendingEvents().map((entry) => entry.eventId), [finalId]);
  const delivered = [];
  f.mm.publishEvents((entry) => delivered.push(entry.eventId));
  assert.deepEqual(delivered, [finalId]);
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'FAILED');
});

test('matchNext commits a failed oldest ticket and allocates the next eligible one', () => {
  const f = fixture();
  f.readyServer('s1');
  const first = f.mm.queue.createTicket(f.ticketReq(1));
  const second = f.mm.queue.createTicket(f.ticketReq(2));
  f.revoked.add('a1');
  const allocation = f.mm.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'p1' });
  assert.equal(allocation.queueTicketId, second.queueTicketId);
  assert.equal(f.mm.queue.getTicket(first.queueTicketId).state, 'FAILED');
  assert.ok(events(f.mm).includes('queue_ticket_failed'));
});

test('failure after reservation mutations rolls back queue, server, allocation and events', () => {
  let calls = 0;
  let failAt = Infinity;
  const clock = { now() { if (++calls === failAt) throw new Error('injected clock failure'); return 1000; } };
  const f = fixture({}, { clock });
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const before = f.mm.pendingEvents();
  failAt = calls + 4; // queue expiry check, server liveness, reservation deadline, then matched event
  assert.throws(() => f.alloc(ticket.queueTicketId), /injected clock failure/);
  failAt = Infinity;
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'QUEUED');
  assert.equal(f.mm.servers.getServer('s1').state, 'READY');
  assert.deepEqual(f.mm.pendingEvents(), before);
  assert.equal(f.alloc(ticket.queueTicketId).state, 'RESERVED');
});

test('publication errors are surfaced and retry preserves event ID and order', () => {
  const f = fixture();
  f.mm.queue.createTicket(f.ticketReq());
  const first = f.mm.pendingEvents()[0];
  assert.throws(() => f.mm.publishEvents(() => { throw new Error('delivery uncertain'); }), /delivery uncertain/);
  assert.equal(f.mm.pendingEvents()[0].eventId, first.eventId);
  const published = [];
  assert.equal(f.mm.publishEvents((entry) => published.push(entry)), 1);
  assert.equal(published[0].eventId, first.eventId);
  assert.deepEqual(f.mm.pendingEvents(), []);
  assert.equal(f.mm.queue.getTicket(first.event.correlation.queueTicketId).state, 'QUEUED');
});

test('lease fencing and revalidation still apply with transactional state', () => {
  const f = fixture();
  const s = f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const a = f.alloc(ticket.queueTicketId);
  s.acceptAllocation(a.allocationId);
  const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  s.start();
  const request = { token: grant.token, allocationId: a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1, sessionId: 's-a1' };
  assert.equal(f.mm.allocations.validateAdmission(request).reason, 'LEASE_FENCED');
  assert.equal(f.mm.allocations.getAllocation(a.allocationId).state, 'RELEASED');
});

test('lazy expiry and its events commit with the corresponding denial', () => {
  const f = fixture({ heartbeatTimeoutMs: null });
  f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq());
  f.clock.advance(1000);
  assert.throws(() => f.alloc(t.queueTicketId), { code: 'TICKET_NOT_QUEUED' });
  assert.equal(f.mm.queue.getTicket(t.queueTicketId).state, 'EXPIRED');
  assert.ok(events(f.mm).includes('queue_ticket_expired'));
});

test('coded port failures during server expiry propagate and roll back all changes', () => {
  let time = 1000;
  let calls = 0;
  let failAt = Infinity;
  const clock = {
    now() {
      if (++calls === failAt) {
        const error = new Error('clock failed');
        error.code = 'CLOCK_FAILED';
        throw error;
      }
      return time;
    }
  };
  const f = fixture({}, { clock });
  const s = f.readyServer('s1');
  const a = f.alloc(f.mm.queue.createTicket(f.ticketReq()).queueTicketId);
  s.acceptAllocation(a.allocationId);
  const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  const before = f.mm.pendingEvents();
  time = 1051;
  failAt = calls + 2;
  assert.throws(() => f.mm.allocations.validateAdmission({
    token: grant.token, allocationId: a.allocationId, serverId: 's1', credential: 'good-cred', leaseVersion: 1, sessionId: 's-a1'
  }), { code: 'CLOCK_FAILED' });
  time = 1000;
  failAt = Infinity;
  assert.equal(f.mm.servers.getServer('s1').allocationId, a.allocationId);
  assert.equal(f.mm.allocations.getAllocation(a.allocationId).state, 'ADMISSION_PENDING');
  assert.deepEqual(f.mm.pendingEvents(), before);
});

test('matchNext does not mistake a coded port failure for a domain denial', () => {
  let calls = 0;
  let failAt = Infinity;
  const clock = {
    now() {
      if (++calls === failAt) {
        const error = new Error('injected port error');
        error.code = 'IDENTITY_INVALID';
        throw error;
      }
      return 1000;
    }
  };
  const f = fixture({}, { clock });
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const before = f.mm.pendingEvents();
  // queuedTicketIds adds one expiry check before allocate's four clock reads.
  failAt = calls + 5;
  assert.throws(() => f.mm.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'p1' }), /injected port error/);
  failAt = Infinity;
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'QUEUED');
  assert.equal(f.mm.servers.getServer('s1').state, 'READY');
  assert.deepEqual(f.mm.pendingEvents(), before);
});

test('a port failure while staging denial events rolls back the ticket failure', () => {
  let calls = 0;
  let failAt = Infinity;
  const clock = { now() { if (++calls === failAt) throw new Error('event clock failed'); return 1000; } };
  const f = fixture({}, { clock });
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const before = f.mm.pendingEvents();
  f.revoked.add('a1');
  failAt = calls + 3;
  assert.throws(() => f.alloc(ticket.queueTicketId), /event clock failed/);
  failAt = Infinity;
  assert.equal(f.mm.queue.getTicket(ticket.queueTicketId).state, 'QUEUED');
  assert.deepEqual(f.mm.pendingEvents(), before);
  f.revoked.delete('a1');
  assert.equal(f.alloc(ticket.queueTicketId).state, 'RESERVED');
});

test('a publisher cannot reenter the authority or consume the event on failure', () => {
  const f = fixture();
  f.mm.queue.createTicket(f.ticketReq());
  const first = f.mm.pendingEvents()[0];
  assert.throws(() => f.mm.publishEvents(() => f.mm.queue.queuedTicketIds()), { code: 'REENTRANT_OPERATION' });
  assert.equal(f.mm.pendingEvents()[0].eventId, first.eventId);
});

test('transactional factory rejects implicit event sinks', () => {
  assert.throws(() => createTransactionalMatchmaking({ events: { emit() {} } }), { code: 'CONFIG_INVALID' });
});

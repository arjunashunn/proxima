import test from 'node:test';
import assert from 'node:assert/strict';
import { createHmacSigner } from '../src/index.js';
import { setup } from './helpers.js';

test('a signing failure does not revoke the existing admission grant', () => {
  const hmac = createHmacSigner('local-test-key');
  let broken = false;
  const signer = {
    sign(body) {
      if (broken) throw new Error('signer unavailable');
      return hmac.sign(body);
    },
    verify: hmac.verify
  };
  const f = setup({}, { signer });
  const s = f.readyServer('s1');
  const t = f.mm.queue.createTicket(f.ticketReq());
  const a = f.alloc(t.queueTicketId);
  s.acceptAllocation(a.allocationId);
  const issue = () => f.mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  const original = issue();
  broken = true;
  assert.throws(issue, /signer unavailable/);
  assert.equal(s.admit({ token: original.token, sessionId: 's-a1' }).ok, true);
});

test('invalid signatures and repeated grant IDs do not invalidate an existing grant', () => {
  const hmac = createHmacSigner('local-test-key');
  let invalid = false;
  const signer = { sign: (body) => invalid ? '' : hmac.sign(body), verify: hmac.verify };
  let next = 0;
  const ids = { next: (prefix) => prefix === 'gr' ? 'gr-reused' : `${prefix}-${++next}` };
  const f = setup({}, { signer, ids });
  const s = f.readyServer('s1');
  const a = f.alloc(f.mm.queue.createTicket(f.ticketReq()).queueTicketId);
  s.acceptAllocation(a.allocationId);
  const issue = () => f.mm.allocations.issueAdmissionGrant({ allocationId: a.allocationId, accountId: 'a1', sessionId: 's-a1' });
  invalid = true;
  assert.throws(issue, { code: 'SIGNER_INVALID' });
  invalid = false;
  const original = issue();
  assert.throws(issue, { code: 'ID_COLLISION' });
  assert.equal(s.admit({ token: original.token, sessionId: 's-a1' }).ok, true);
});

test('identity callbacks cannot reenter the authority to double queue a participant', () => {
  let mm;
  let request;
  let nestedError;
  let once = false;
  const identity = {
    validateParticipant() {
      if (!once) {
        once = true;
        try {
          mm.queue.createTicket({ ...request, idempotencyKey: 'nested' });
        } catch (e) {
          nestedError = e;
        }
      }
      return { ok: true, identityRevision: 1 };
    }
  };
  const f = setup({}, { identity });
  mm = f.mm;
  request = f.ticketReq();
  const ticket = mm.queue.createTicket(request);
  assert.equal(ticket.state, 'QUEUED');
  assert.equal(nestedError?.code, 'REENTRANT_OPERATION');
  assert.throws(() => mm.queue.createTicket({ ...request, idempotencyKey: 'other' }), { code: 'ALREADY_QUEUED' });
  assert.equal(mm.queue.queuedTicketIds().length, 1);
});

test('event callbacks cannot reenter during allocation and fence its server', () => {
  let mm;
  let nestedError;
  const events = {
    emit(event) {
      if (event.type !== 'queue_ticket_matched') return;
      try {
        mm.servers.register({
          schemaVersion: 1, serverId: 's1', credential: 'good-cred', buildId: 'other',
          endpoint: 'mock://s1', capabilities: { raidConfigVersions: ['rc1'], policyVersions: ['p1'] }
        });
      } catch (e) {
        nestedError = e;
      }
    }
  };
  const f = setup({}, { events });
  mm = f.mm;
  f.readyServer('s1');
  const t = mm.queue.createTicket(f.ticketReq());
  const a = f.alloc(t.queueTicketId);
  assert.equal(nestedError?.code, 'REENTRANT_OPERATION');
  assert.equal(mm.servers.getServer('s1').allocationId, a.allocationId);
  assert.equal(mm.allocations.getAllocation(a.allocationId).state, 'RESERVED');
});

test('internal mutable state and lifecycle callbacks are not exposed by the facade', () => {
  const f = setup();
  assert.equal(f.mm.queue.internal, undefined);
  assert.equal(f.mm.servers.internal, undefined);
  assert.equal(f.mm.servers.bindAllocationLossHandler, undefined);
});

test('server authentication requires a literal synchronous true', () => {
  for (const result of [Promise.resolve(true), 'true', { ok: true }, 1, null]) {
    const f = setup({}, { serverAuth: { verify: () => result } });
    assert.throws(() => f.server('s1').start(), { code: 'UNAUTHORIZED' });
  }
  const f = setup({}, { serverAuth: { verify: () => { throw new Error('unavailable'); } } });
  assert.throws(() => f.server('s1').start(), { code: 'UNAUTHORIZED' });
  let valid = true;
  const g = setup({}, { serverAuth: { verify: () => valid ? true : Promise.resolve(true) } });
  const server = g.readyServer('s1');
  valid = false;
  assert.throws(() => server.heartbeat(), { code: 'UNAUTHORIZED' });
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { createTransactionalMatchmaking } from '../src/index.js';
import { setup } from './helpers.js';

const factories = [
  ['in-memory', undefined],
  ['transactional', ({ events, ...options }) => createTransactionalMatchmaking(options)],
];

for (const [name, factory] of factories) {
  test(`${name}: settlement assignment requires an active allocation and admitted matching participant`, () => {
    const f = setup({}, {}, factory);
    const server = f.readyServer('s1');
    const allocation = f.alloc(f.mm.queue.createTicket(f.ticketReq()).queueTicketId);
    const binding = { allocationId: allocation.allocationId, serverId: 's1', leaseVersion: server.leaseVersion, accountId: 'a1', characterId: 'c1' };
    const check = (overrides = {}) => f.mm.allocations.checkSettlementAssignment({ ...binding, ...overrides });
    assert.equal(check(), false);
    server.acceptAllocation(allocation.allocationId);
    assert.equal(check(), false);
    const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
    assert.equal(server.admit({ token: grant.token, sessionId: 's-a1' }).ok, true);
    assert.equal(check(), true);
    for (const mismatch of [
      { allocationId: 'missing' }, { serverId: 's2' }, { leaseVersion: 2 },
      { leaseVersion: '1' }, { accountId: 'a2' }, { characterId: 'c2' },
    ]) assert.equal(check(mismatch), false);
    assert.equal(f.mm.allocations.checkSettlementAssignment(), false);
    assert.equal(f.mm.allocations.checkSettlementAssignment(null), false);
    server.finishAndReset();
    assert.equal(check(), false);
  });

  test(`${name}: assignment lookup reconciles expiration and server fencing`, () => {
    for (const cause of ['timeout', 'fence', 'allocation-expiry']) {
      const f = setup(cause === 'allocation-expiry' ? { activeLeaseTtlMs: 20 } : {}, {}, factory);
      const server = f.readyServer('s1');
      const allocation = f.alloc(f.mm.queue.createTicket(f.ticketReq()).queueTicketId);
      server.acceptAllocation(allocation.allocationId);
      const grant = f.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
      server.admit({ token: grant.token, sessionId: 's-a1' });
      const binding = { allocationId: allocation.allocationId, serverId: 's1', leaseVersion: server.leaseVersion, accountId: 'a1', characterId: 'c1' };
      assert.equal(f.mm.allocations.checkSettlementAssignment(binding), true);
      if (cause === 'timeout') f.clock.advance(51);
      else if (cause === 'fence') f.server('s1').start();
      else f.clock.advance(20);
      assert.equal(f.mm.allocations.checkSettlementAssignment(binding), false);
    }
  });
}

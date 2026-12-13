import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import {
  createLocalSharedRaidStore, createSettlementService, fixedClock, staticAuthenticator, SUBMIT_PERMISSION,
} from '../src/index.js';
import { createTransactionalMatchmaking } from '../../matchmaking/src/index.js';
import { setup, TEST_CONFIG } from '../../matchmaking/test/helpers.js';

function fixture(t) {
  const filename = join(fileURLToPath(new URL('..', import.meta.url)), `.shared-raid-${randomUUID()}.db`);
  const stores = [];
  t.after(() => {
    for (const store of stores.reverse()) store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const open = () => {
    const store = createLocalSharedRaidStore({ filename, config: TEST_CONFIG, busyTimeoutMs: 0 });
    stores.push(store);
    const mm = setup({}, {}, ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store: store.matchmaking }));
    return { store, ...mm };
  };
  return { filename, open };
}

const proposal = {
  schema_version: '1', raid_id: 'raid', raid_instance_id: 'instance', account_id: 'a1',
  character_id: 'c1', server_id: 's1', server_sequence: 1, outcome: 'EXTRACTED',
  idempotency_key: 'key', loot: [{ item_id: 'item', definition_id: 'definition', quantity: 1 }],
};
const authenticator = staticAuthenticator({
  credential: { id: 's1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] },
});
const service = (store, options = {}) => createSettlementService({
  store: store.settlement, authenticator, clock: fixedClock(),
  ids: { next: () => `settlement_${randomUUID()}` }, ...options,
});

test('real shared coordinator fences release and lease changes, rolls back and reopens', (t) => {
  const f = fixture(t);
  const first = f.open();
  const server = first.readyServer('s1');
  const allocation = first.alloc(first.mm.queue.createTicket(first.ticketReq()).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = first.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  assert.equal(server.admit({ token: grant.token, sessionId: 's-a1' }).ok, true);
  const second = f.open();
  // This opt-out exercises transaction mechanics only; it is not a binding authorizer.
  const svc = service(first.store, { allowUnboundLocalPrototype: true });
  const release = (mm) => mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release' });

  assert.throws(() => first.store.transaction(() => {
    assert.throws(() => release(second.mm), /locked|busy/i);
    assert.throws(() => second.server('s1').start(), /locked|busy/i);
    release(first.mm);
    assert.equal(svc.settleRaidResult('credential', proposal, 'key').state, 'COMMITTED');
    throw new Error('abort both services');
  }), /abort both services/);
  assert.equal(second.mm.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.equal(second.store.settlement.read().listSettlements().length, 0);

  const receipt = first.store.transaction(() => {
    release(first.mm);
    return svc.settleRaidResult('credential', proposal, 'key');
  });
  assert.equal(second.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  assert.equal(second.store.settlement.read().getInventory('a1').length, 1);
  first.store.close();
  second.store.close();
  const reopened = f.open();
  assert.equal(reopened.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
  const replay = service(reopened.store, { allowUnboundLocalPrototype: true })
    .settleRaidResult('credential', proposal, 'key');
  assert.equal(replay.replayed, true);
  assert.equal(replay.settlement_id, receipt.settlement_id);
});

test('real coordinator enforces rollback-only nesting and synchronous read/write scopes', (t) => {
  const { store } = fixture(t).open();
  assert.throws(() => store.transaction(() => {
    try {
      store.settlement.transaction((tx) => {
        tx.appendAudit({ at: '2026-01-01', event: 'TEST' });
        throw new Error('inner failure');
      });
    } catch {}
  }), /rollback-only/);
  assert.equal(store.settlement.read().listAudit().length, 0);
  assert.throws(() => store.transaction(async () => {}), /synchronous/);
  assert.throws(() => store.transaction(() => store.settlement.transaction(() => {}), false), /cannot write/);
});

test('lease rotation fences the old assignment across connections and restart', (t) => {
  const f = fixture(t);
  const first = f.open();
  const server = first.readyServer('s1');
  const allocation = first.alloc(first.mm.queue.createTicket(first.ticketReq()).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = first.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  server.admit({ token: grant.token, sessionId: 's-a1' });
  const binding = { allocationId: allocation.allocationId, serverId: 's1', leaseVersion: server.leaseVersion, accountId: 'a1', characterId: 'c1' };
  assert.equal(first.mm.allocations.checkSettlementAssignment(binding), true);
  const second = f.open();
  assert.equal(second.server('s1').start().leaseVersion, server.leaseVersion + 1);
  assert.equal(first.mm.allocations.checkSettlementAssignment(binding), false);
  assert.equal(service(first.store).settleRaidResult('credential', proposal, 'key').code, 'BINDING_AUTHORIZER_ABSENT');
  first.store.close(); second.store.close();
  const reopened = f.open();
  assert.equal(reopened.mm.allocations.checkSettlementAssignment(binding), false);
  assert.equal(reopened.mm.allocations.getAllocation(allocation.allocationId).state, 'RELEASED');
});

function boundFixture(t) {
  const f = fixture(t);
  const first = f.open();
  const server = first.readyServer('s1');
  const allocation = first.alloc(first.mm.queue.createTicket(first.ticketReq()).queueTicketId);
  server.acceptAllocation(allocation.allocationId);
  const grant = first.mm.allocations.issueAdmissionGrant({ allocationId: allocation.allocationId, accountId: 'a1', sessionId: 's-a1' });
  server.admit({ token: grant.token, sessionId: 's-a1' });
  const second = f.open();
  const principal = { id: 's1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION],
    serverLeaseVersion: server.leaseVersion, serverCredentialId: 'test-credential' };
  // Synthetic mapping/credential authority for this transaction-boundary test only.
  const options = {
    authenticator: staticAuthenticator({ credential: principal }),
    transactionBindingAuthorizer: {
      authorize(binding, context) {
        return { allowed: binding.raid_id === 'raid' && binding.raid_instance_id === 'instance'
          && context.serverCredentialId === 'test-credential'
          && first.mm.allocations.checkSettlementAssignment({
            allocationId: allocation.allocationId, serverId: binding.server_id,
            leaseVersion: context.serverLeaseVersion, accountId: binding.account_id, characterId: binding.character_id,
          }) };
      },
    },
  };
  const release = (mm) => mm.allocations.releaseAllocation({ allocationId: allocation.allocationId, idempotencyKey: 'release' });
  return { f, first, second, allocation, options, release };
}

test('transaction-bound recheck fences concurrent release and rotation; replay is denied after release', (t) => {
  const { f, first, second, options, release } = boundFixture(t);
  const authorize = options.transactionBindingAuthorizer.authorize;
  let checks = 0;
  options.transactionBindingAuthorizer.authorize = (binding, context) => {
    checks++;
    assert.throws(() => release(second.mm), /locked|busy/i);
    assert.throws(() => second.server('s1').start(), /locked|busy/i);
    return authorize(binding, context);
  };
  const svc = service(first.store, options);
  assert.equal(svc.settleRaidResult('credential', { ...proposal, raid_id: 'wrong' }, 'key').code, 'BINDING_DENIED');
  assert.equal(svc.settleRaidResult('credential', { ...proposal, character_id: 'wrong' }, 'key').code, 'BINDING_DENIED');
  const receipt = svc.settleRaidResult('credential', proposal, 'key');
  assert.equal(receipt.state, 'COMMITTED');
  assert.ok(checks >= 4);
  release(second.mm);
  assert.equal(svc.settleRaidResult('credential', proposal, 'key').code, 'BINDING_DENIED');
  assert.equal(svc.getInventory('a1').length, 1);
  first.store.close(); second.store.close();
  const reopened = f.open();
  assert.equal(reopened.store.settlement.read().getSettlement(receipt.settlement_id).state, 'COMMITTED');
});

test('same-connection release during settlement rolls back settlement, allocation and outbox', (t) => {
  const { first, second, allocation, options, release } = boundFixture(t);
  const before = first.mm.pendingEvents();
  const svc = service(first.store, {
    ...options,
    ids: { next: () => { release(first.mm); return 'settlement-1'; } },
  });
  assert.equal(svc.settleRaidResult('credential', proposal, 'key').code, 'BINDING_DENIED');
  assert.equal(second.mm.allocations.getAllocation(allocation.allocationId).state, 'ACTIVE');
  assert.deepEqual(first.mm.pendingEvents(), before);
  assert.equal(svc.reconcile().totals.settlements, 0);
  assert.equal(svc.getInventory('a1').length, 0);
});

test('transaction-bound check rejects a fenced lease after another connection rotates it', (t) => {
  const { first, second, options } = boundFixture(t);
  const svc = service(first.store, options);
  second.server('s1').start();
  assert.equal(svc.settleRaidResult('credential', proposal, 'key').code, 'BINDING_DENIED');
  assert.equal(svc.getInventory('a1').length, 0);
});

test('shared coordinator retains fail-closed authorization and rejects schema corruption', (t) => {
  const f = fixture(t);
  const { store } = f.open();
  assert.equal(service(store).settleRaidResult('credential', proposal, 'key').code, 'BINDING_AUTHORIZER_ABSENT');
  assert.equal(store.settlement.read().getInventory('a1').length, 0);
  const db = new DatabaseSync(f.filename);
  try { db.exec('CREATE TABLE unexpected_data (id INTEGER) STRICT'); } finally { db.close(); }
  assert.throws(() => store.settlement.read(), /invalid shared raid schema/);
  store.close();
  assert.throws(() => f.open(), /invalid shared raid schema/);
});

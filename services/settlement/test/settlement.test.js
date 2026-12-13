import test from 'node:test';
import assert from 'node:assert/strict';
import {
  createInMemoryStore, createSettlementService, fixedClock, sequentialIds, staticAuthenticator, SUBMIT_PERMISSION,
} from '../src/index.js';

const SERVER = { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] };
const authenticator = staticAuthenticator({
  'cred-good': SERVER,
  'cred-untrusted': { ...SERVER, id: 'srv-2', trusted: false },
  'cred-noperm': { ...SERVER, id: 'srv-3', permissions: [] },
  'cred-client': { id: 'srv-1', kind: 'game_client', trusted: true, permissions: [SUBMIT_PERMISSION] },
});

function setup() {
  const store = createInMemoryStore();
  const svc = createSettlementService({ store, clock: fixedClock(), ids: sequentialIds(), authenticator, allowUnboundLocalPrototype: true });
  return { store, svc };
}

const result = (over = {}) => ({
  schema_version: '1', raid_id: 'raid-a', raid_instance_id: 'ri-1', account_id: 'acc-1', character_id: 'chr-1',
  server_id: 'srv-1', server_sequence: 7, outcome: 'EXTRACTED', idempotency_key: 'key-1',
  loot: [{ item_id: 'it-1', definition_id: 'def-x', quantity: 1 }, { item_id: 'it-2', definition_id: 'def-y', quantity: 3 }],
  ...over,
});

test('commits extracted loot and returns receipt', () => {
  const { svc } = setup();
  const r = svc.settleRaidResult('cred-good', result(), 'key-1');
  assert.equal(r.ok, true);
  assert.equal(r.state, 'COMMITTED');
  assert.equal(svc.getInventory('acc-1').length, 2);
  assert.equal(svc.lookupSettlement(r.settlement_id).state, 'COMMITTED');
});

test('death grants nothing but settles', () => {
  const { svc } = setup();
  const r = svc.settleRaidResult('cred-good', result({ outcome: 'DIED', loot: [] }), 'key-1');
  assert.equal(r.state, 'COMMITTED');
  assert.equal(svc.getInventory('acc-1').length, 0);
});

test('same key and payload is idempotent', () => {
  const { svc } = setup();
  const a = svc.settleRaidResult('cred-good', result(), 'key-1');
  const b = svc.settleRaidResult('cred-good', result(), 'key-1');
  assert.equal(b.replayed, true);
  assert.equal(b.settlement_id, a.settlement_id);
  assert.equal(svc.getInventory('acc-1').length, 2);
});

test('same key different payload conflicts and is quarantined', () => {
  const { svc } = setup();
  svc.settleRaidResult('cred-good', result(), 'key-1');
  const b = svc.settleRaidResult('cred-good', result({ outcome: 'DIED', loot: [] }), 'key-1');
  assert.equal(b.code, 'CONFLICTING_RESULT');
  assert.equal(svc.quarantined().length, 1);
  assert.equal(svc.getInventory('acc-1').length, 2);
});

test('new key for same participant/raid is a duplicate', () => {
  const { svc } = setup();
  svc.settleRaidResult('cred-good', result(), 'key-1');
  const same = svc.settleRaidResult('cred-good', result({ idempotency_key: 'key-2' }), 'key-2');
  assert.equal(same.code, 'DUPLICATE_RESULT');
  assert.equal(svc.quarantined().length, 0);
  const diff = svc.settleRaidResult('cred-good', result({ idempotency_key: 'key-3', server_sequence: 9, loot: [] }), 'key-3');
  assert.equal(diff.code, 'DUPLICATE_RESULT');
  assert.equal(svc.quarantined().length, 1);
  assert.equal(svc.getInventory('acc-1').length, 2);
});

test('item already owned is rejected without partial grant', () => {
  const { svc } = setup();
  svc.settleRaidResult('cred-good', result(), 'key-1');
  const r = svc.settleRaidResult('cred-good', result({
    raid_instance_id: 'ri-2', account_id: 'acc-2', idempotency_key: 'key-2',
    loot: [{ item_id: 'it-9', definition_id: 'd', quantity: 1 }, { item_id: 'it-1', definition_id: 'd', quantity: 1 }],
  }), 'key-2');
  assert.equal(r.state, 'REJECTED');
  assert.equal(r.reason, 'ITEM_ALREADY_OWNED');
  assert.equal(svc.getInventory('acc-2').length, 0);
  assert.equal(svc.reconcile().consistent, true);
});

test('fails closed on unknown or missing schema version', () => {
  const { svc } = setup();
  for (const v of ['2', undefined, 1]) {
    const r = svc.settleRaidResult('cred-good', result({ schema_version: v }), 'key-1');
    assert.equal(r.code, 'UNSUPPORTED_SCHEMA_VERSION');
  }
  assert.equal(svc.reconcile().totals.settlements, 0);
});

test('rejects unauthenticated and untrusted submitters', () => {
  const { svc } = setup();
  assert.equal(svc.settleRaidResult(undefined, result(), 'key-1').code, 'UNAUTHENTICATED');
  assert.equal(svc.settleRaidResult('bogus', result(), 'key-1').code, 'UNAUTHENTICATED');
  assert.equal(svc.settleRaidResult('cred-untrusted', result({ server_id: 'srv-2' }), 'key-1').code, 'FORBIDDEN');
  assert.equal(svc.settleRaidResult('cred-noperm', result({ server_id: 'srv-3' }), 'key-1').code, 'FORBIDDEN');
  assert.equal(svc.settleRaidResult('cred-client', result(), 'key-1').code, 'FORBIDDEN');
  assert.equal(svc.getInventory('acc-1').length, 0);
});

test('rejects invalid payloads, key mismatch and identity mismatch', () => {
  const { svc } = setup();
  assert.equal(svc.settleRaidResult('cred-good', result({ outcome: 'WON' }), 'key-1').code, 'INVALID_RESULT');
  assert.equal(svc.settleRaidResult('cred-good', result({ outcome: 'DIED' }), 'key-1').code, 'INVALID_RESULT');
  assert.equal(svc.settleRaidResult('cred-good', result({ loot: [{ item_id: 'a', definition_id: 'b', quantity: 0 }] }), 'key-1').code, 'INVALID_RESULT');
  assert.equal(svc.settleRaidResult('cred-good', result(), '').code, 'INVALID_IDEMPOTENCY_KEY');
  assert.equal(svc.settleRaidResult('cred-good', result(), 'other').code, 'IDEMPOTENCY_KEY_MISMATCH');
  assert.equal(svc.settleRaidResult('cred-good', result({ server_id: 'srv-9' }), 'key-1').code, 'IDENTITY_MISMATCH');
  assert.equal(svc.settleRaidResult('cred-good', null, 'key-1').code, 'UNSUPPORTED_SCHEMA_VERSION');
});

test('failed commit leaves no partial state', () => {
  const store = createInMemoryStore();
  const svc = createSettlementService({ store, clock: fixedClock(), ids: { next: () => { throw new Error('id down'); } }, authenticator, allowUnboundLocalPrototype: true });
  assert.throws(() => svc.settleRaidResult('cred-good', result(), 'key-1'));
  assert.equal(svc.reconcile().totals.settlements, 0);
  assert.equal(svc.getInventory('acc-1').length, 0);
});

test('reconciliation report is deterministic and detects drift', () => {
  const run = () => {
    const { svc } = setup();
    svc.settleRaidResult('cred-good', result(), 'key-1');
    svc.settleRaidResult('cred-good', result({ raid_instance_id: 'ri-2', idempotency_key: 'key-2', loot: [] }), 'key-2');
    return svc.reconcile();
  };
  const a = run();
  const b = run();
  assert.deepEqual(a, b);
  assert.equal(a.consistent, true);
  assert.equal(a.totals.COMMITTED, 2);

  const { store, svc } = setup();
  svc.settleRaidResult('cred-good', result(), 'key-1');
  store.transaction((tx) => tx.grantItems('acc-9', [{ item_id: 'rogue', definition_id: 'd', quantity: 1 }], null));
  const rep = svc.reconcile();
  assert.equal(rep.consistent, false);
  assert.equal(rep.discrepancies[0].type, 'UNSETTLED_ITEM');
});

test('audit log records all outcomes in a verifiable chain', () => {
  const { svc } = setup();
  svc.settleRaidResult('bogus', result(), 'key-1');
  svc.settleRaidResult('cred-good', result(), 'key-1');
  svc.settleRaidResult('cred-good', result(), 'key-1');
  const events = svc.auditLog().map((e) => e.event);
  assert.deepEqual(events, ['SETTLEMENT_REJECTED', 'SETTLEMENT_RECEIVED', 'SETTLEMENT_COMMITTED', 'SETTLEMENT_REPLAYED']);
  assert.equal(svc.verifyAuditChain(), true);
  assert.equal(JSON.stringify(svc.auditLog()).includes('cred-good'), false);
});

test('service exposes no inventory write path', () => {
  const { svc } = setup();
  assert.equal(Object.keys(svc).some((k) => /grant|write|put/i.test(k)), false);
});

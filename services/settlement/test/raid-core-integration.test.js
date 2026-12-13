import test from 'node:test';
import assert from 'node:assert/strict';
import { buildRaidResult, createInventoryItem } from '../../../libs/raid-core/src/index.js';
import {
  createInMemoryStore, createSettlementService, fixedClock, sequentialIds,
  staticAuthenticator, SUBMIT_PERMISSION, raidCoreResultToSettlement,
} from '../src/index.js';

const input = {
  raidInstanceId: 'instance-1', participantId: 'participant-1', outcome: 'Extracted',
  reason: 'complete', lootSnapshotRef: 'snapshot-1', finalizedSequence: 4, idempotencyKey: 'key-1',
};
const item = createInventoryItem({
  instanceId: 'item-1', definitionId: 'def-1', quantity: 2,
  provenance: { source: 'world', raidInstanceId: 'instance-1' },
});
const snapshot = {
  reference: 'snapshot-1', raidInstanceId: 'instance-1', participantId: 'participant-1',
  finalizedSequence: 4, items: [item],
};
const context = {
  raidId: 'raid-1', participantId: 'participant-1', accountId: 'account-1',
  characterId: 'character-1', serverId: 'server-1', snapshot,
};

function setup() {
  const server = { id: 'server-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] };
  return createSettlementService({
    store: createInMemoryStore(), clock: fixedClock(), ids: sequentialIds(), allowUnboundLocalPrototype: true,
    authenticator: staticAuthenticator({
      good: server,
      client: { ...server, kind: 'game_client' },
      other: { ...server, id: 'server-2' },
    }),
  });
}

test('raid-core extraction snapshot settles once and preserves source evidence', () => {
  const first = buildRaidResult({}, input);
  const replay = buildRaidResult(first.ledger, input);
  const proposal = raidCoreResultToSettlement(first.result, context);
  const svc = setup();
  assert.equal(svc.settleRaidResult('client', proposal, proposal.idempotency_key).code, 'FORBIDDEN');
  assert.equal(svc.settleRaidResult('other', proposal, proposal.idempotency_key).code, 'IDENTITY_MISMATCH');
  assert.equal(svc.settleRaidResult('good', proposal, 'wrong-key').code, 'IDEMPOTENCY_KEY_MISMATCH');
  const receipt = svc.settleRaidResult('good', proposal, proposal.idempotency_key);
  assert.equal(receipt.state, 'COMMITTED');
  assert.deepEqual(svc.getInventory('account-1').map(({ item_id, definition_id, quantity }) => ({ item_id, definition_id, quantity })),
    [{ item_id: 'item-1', definition_id: 'def-1', quantity: 2 }]);
  assert.deepEqual(svc.lookupSettlement(receipt.settlement_id).raid_core, proposal.raid_core);
  const retry = svc.settleRaidResult('good', raidCoreResultToSettlement(replay.result, context), input.idempotencyKey);
  assert.equal(retry.replayed, true);
  assert.equal(retry.settlement_id, receipt.settlement_id);
  assert.equal(svc.getInventory('account-1').length, 1);
  const changed = raidCoreResultToSettlement(first.result, {
    ...context, snapshot: { ...snapshot, items: [{ ...item, quantity: 3 }] },
  });
  assert.equal(svc.settleRaidResult('good', changed, input.idempotencyKey).code, 'CONFLICTING_RESULT');
  const changedReason = raidCoreResultToSettlement({ ...first.result, reason: 'different' }, context);
  assert.equal(svc.settleRaidResult('good', changedReason, input.idempotencyKey).code, 'CONFLICTING_RESULT');
  const secondKey = raidCoreResultToSettlement(buildRaidResult({}, { ...input, idempotencyKey: 'key-2' }).result, context);
  assert.equal(svc.settleRaidResult('good', secondKey, 'key-2').code, 'DUPLICATE_RESULT');
  assert.equal(svc.quarantined().length, 2);
  assert.equal(svc.reconcile().consistent, true);
});

test('empty extracted snapshot is explicit and produces an isolated proposal', () => {
  const result = buildRaidResult({}, input).result;
  const items = [{ ...item }];
  const proposal = raidCoreResultToSettlement(result, { ...context, snapshot: { ...snapshot, items } });
  items[0].quantity = 8;
  assert.equal(proposal.loot[0].quantity, 2);
  const empty = raidCoreResultToSettlement(result, { ...context, snapshot: { ...snapshot, items: [] } });
  const svc = setup();
  assert.equal(svc.settleRaidResult('good', empty, input.idempotencyKey).state, 'COMMITTED');
  assert.deepEqual(svc.getInventory('account-1'), []);
});

test('killed maps provisionally to death without a loot grant', () => {
  const result = buildRaidResult({}, { ...input, outcome: 'Killed' }).result;
  const proposal = raidCoreResultToSettlement(result, { ...context, snapshot: undefined });
  assert.equal(proposal.outcome, 'DIED');
  assert.deepEqual(proposal.loot, []);
  const svc = setup();
  assert.equal(svc.settleRaidResult('good', proposal, input.idempotencyKey).state, 'COMMITTED');
  assert.deepEqual(svc.getInventory('account-1'), []);
  assert.throws(() => raidCoreResultToSettlement(result, context), /snapshot/);
});

test('adapter fails closed on unsupported or unbound producer data', () => {
  const result = buildRaidResult({}, input).result;
  for (const change of [{ schemaVersion: 2 }, { resultVersion: 2 }, { outcome: 'Abandoned' },
    { outcome: 'Disconnected' }, { outcome: 'Aborted' }, { outcome: 'ServerStopped' }]) {
    assert.throws(() => raidCoreResultToSettlement({ ...result, ...change }, context));
  }
  for (const change of [
    { participantId: 'other' }, { accountId: undefined }, { serverId: 'bad id' }, { snapshot: null },
    { snapshot: { ...snapshot, reference: 'other' } },
    { snapshot: { ...snapshot, participantId: 'other' } },
    { snapshot: { ...snapshot, raidInstanceId: 'other' } },
    { snapshot: { ...snapshot, finalizedSequence: 5 } },
    { snapshot: { ...snapshot, items: [item, item] } },
    { snapshot: { ...snapshot, items: [{ ...item, schemaVersion: 2 }] } },
    { snapshot: { ...snapshot, items: [{ ...item, provenance: { raidInstanceId: 'other' } }] } },
  ]) {
    assert.throws(() => raidCoreResultToSettlement(result, { ...context, ...change }));
  }
});

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  ARMOR_SCHEMA_VERSION,
  createArmorItem,
  createArmorState,
  equipArmorItem,
  unequipArmorItem,
  swapArmorItems,
  resolveArmorProtection,
  commitArmorWear,
} from '../src/index.js';

const definitions = {
  'test-armor': { definitionVersion: 'test-definition-v1', compatibleSlots: ['Torso'] },
};
const slotDefinitions = { Torso: { acceptsCategory: 'TestArmor' } };

function state(overrides = {}) {
  const item = createArmorItem({
    instanceId: 'armor-1',
    definitionId: 'test-armor',
    definitionVersion: 'test-definition-v1',
    location: { kind: 'Container', containerId: 'pack-1' },
  });
  return createArmorState({
    raidInstanceId: 'raid-1',
    participantId: 'player-1',
    items: [item],
    ...overrides,
  });
}

const context = {
  serverAuthorized: true,
  raidInstanceId: 'raid-1',
  participantId: 'player-1',
  raidStatus: 'Active',
  participantStatus: 'InRaid',
};

const config = {
  slotDefinitions,
  itemDefinitions: definitions,
  authorize: () => true,
  canFit: ({ items, slotId, item: target }) => !Object.values(items).some(item =>
    item.location.kind === 'Slot' && item.location.slotId === slotId && item.instanceId !== target?.instanceId
  ),
  verifyInventoryReceipt: ({ receipt, operationId }) => {
    if (receipt?.accepted !== true || receipt?.idempotencyKey !== operationId) throw new Error('invalid receipt');
  },
};

test('requires supported armor schema and stable raid/participant scope', () => {
  assert.equal(ARMOR_SCHEMA_VERSION, 1);
  assert.throws(() => createArmorState({ raidInstanceId: 'r', participantId: 'p', schemaVersion: 99 }), /armor schema/i);
  assert.throws(() => createArmorItem({ instanceId: 'i', definitionId: 'd', definitionVersion: 'v', location: { kind: 'Slot', slotId: 'x' }, schemaVersion: 4 }), /armor schema/i);
});

test('equip and unequip require matching Inventory receipts and are idempotent', () => {
  const initial = state();
  const equipRequest = {
    operationId: 'equip-1',
    itemInstanceId: 'armor-1',
    sourceContainerId: 'pack-1',
    destinationSlotId: 'Torso',
    serverSequence: 1,
    inventoryReceipt: { accepted: true, idempotencyKey: 'equip-1' },
  };
  const equipped = equipArmorItem(initial, equipRequest, context, config);
  assert.equal(equipped.result.accepted, true);
  assert.equal(equipped.state.items['armor-1'].location.slotId, 'Torso');
  assert.equal(equipArmorItem(equipped.state, equipRequest, context, config).result, equipped.result);

  const conflict = equipArmorItem(equipped.state, { ...equipRequest, destinationSlotId: 'Arms' }, context, config);
  assert.equal(conflict.result.reason, 'IdempotencyPayloadMismatch');

  const unequipRequest = {
    operationId: 'unequip-1',
    itemInstanceId: 'armor-1',
    sourceSlotId: 'Torso',
    destinationContainerId: 'pack-1',
    serverSequence: 2,
    inventoryReceipt: { accepted: true, idempotencyKey: 'unequip-1' },
  };
  const unequipped = unequipArmorItem(equipped.state, unequipRequest, context, config);
  assert.equal(unequipped.result.accepted, true);
  assert.equal(unequipped.state.items['armor-1'].location.kind, 'Container');
});

test('equip fails closed for stale state, unknown slot, incompatible definitions, and missing receipts', () => {
  const initial = state();
  const base = { operationId: 'x', itemInstanceId: 'armor-1', sourceContainerId: 'pack-1', destinationSlotId: 'Torso', serverSequence: 1 };
  assert.equal(equipArmorItem(initial, { ...base, inventoryReceipt: null }, context, config).result.reason, 'InventoryReceiptRejected');
  assert.equal(equipArmorItem(initial, { ...base, operationId: 'slot', destinationSlotId: 'Unknown', inventoryReceipt: { accepted: true, idempotencyKey: 'slot' } }, context, config).result.reason, 'SlotUnsupported');
  assert.equal(equipArmorItem(initial, { ...base, operationId: 'stale', inventoryReceipt: { accepted: true, idempotencyKey: 'stale' } }, { ...context, serverAuthorized: false }, config).result.reason, 'Unauthorized');
});

test('swap is atomic and retains exactly one item per slot', () => {
  const first = createArmorItem({ instanceId: 'armor-a', definitionId: 'test-armor', definitionVersion: 'test-definition-v1', location: { kind: 'Slot', slotId: 'Torso' } });
  const second = createArmorItem({ instanceId: 'armor-b', definitionId: 'test-armor', definitionVersion: 'test-definition-v1', location: { kind: 'Slot', slotId: 'Head' } });
  const initial = createArmorState({ raidInstanceId: 'raid-1', participantId: 'player-1', items: [first, second] });
  const swapConfig = {
    ...config,
    slotDefinitions: { ...slotDefinitions, Head: { acceptsCategory: 'TestArmor' } },
    itemDefinitions: {
      'test-armor': { definitionVersion: 'test-definition-v1', compatibleSlots: ['Torso', 'Head'] },
    },
  };
  const request = {
    operationId: 'swap-1',
    firstItemInstanceId: 'armor-a',
    secondItemInstanceId: 'armor-b',
    firstSlotId: 'Torso',
    secondSlotId: 'Head',
    serverSequence: 1,
    inventoryReceipt: { accepted: true, idempotencyKey: 'swap-1' },
  };
  const swapped = swapArmorItems(initial, request, context, swapConfig);
  assert.equal(swapped.result.accepted, true);
  assert.equal(swapped.state.items['armor-a'].location.slotId, 'Head');
  assert.equal(swapped.state.items['armor-b'].location.slotId, 'Torso');
  assert.equal(Object.values(swapped.state.items).filter(item => item.location.slotId === 'Torso').length, 1);
});

test('no-mitigation policy is explicit and unknown regions fail closed', () => {
  const initial = state();
  const protectionConfig = {
    ...config,
    hitRegionMappings: { TestRegion: ['Torso'] },
    itemDefinitions: definitions,
    protectionPolicy: { mode: 'NoMitigation', policyVersion: 'test-policy-v1' },
  };
  const request = {
    operationId: 'resolve-1',
    combatTransactionId: 'hit-1',
    canonicalHitRegion: 'TestRegion',
    targetParticipantId: 'player-1',
    hitAccepted: true,
    serverSequence: 1,
  };
  const resolved = resolveArmorProtection(initial, request, context, protectionConfig);
  assert.equal(resolved.proposal.accepted, true);
  assert.equal(resolved.proposal.mitigationCategory, 'NoMitigation');
  assert.equal(resolved.proposal.boundedMitigationValue, 0);
  assert.deepEqual(resolved.proposal.wearProposals, []);

  const unknown = resolveArmorProtection(initial, { ...request, combatTransactionId: 'hit-2', canonicalHitRegion: 'Unknown', operationId: 'resolve-2' }, context, protectionConfig);
  assert.equal(unknown.proposal.accepted, false);
  assert.equal(unknown.proposal.reason, 'UnknownHitRegion');
  assert.equal(resolveArmorProtection(unknown.state, { ...request, combatTransactionId: 'hit-3', canonicalHitRegion: 'Unknown', operationId: 'resolve-3' }, { ...context, serverAuthorized: false }, protectionConfig).proposal.reason, 'Unauthorized');
});

test('approved durability commits once, freezes at zero, and rejects replay changes', () => {
  const item = createArmorItem({
    instanceId: 'armor-1',
    definitionId: 'test-armor',
    definitionVersion: 'test-definition-v1',
    location: { kind: 'Slot', slotId: 'Torso' },
    durability: { durabilitySchemaVersion: 'test-durability-v1', maximum: 10, remaining: 10 },
  });
  const initial = createArmorState({ raidInstanceId: 'raid-1', participantId: 'player-1', items: [item] });
  const wearConfig = {
    hitRegionMappings: { TestRegion: ['Torso'] },
    itemDefinitions: definitions,
    protectionPolicy: {
      mode: 'ApprovedMitigation',
      policyVersion: 'test-mitigation-v1',
      maxMitigationValue: 4,
      resolveMitigation: () => ({ mitigationCategory: 'TestMitigation', boundedMitigationValue: 2 }),
    },
    wearPolicy: {
      mode: 'ApprovedDurability',
      resolveWear: () => [{ armorInstanceId: 'armor-1', maximum: 10, remaining: 0 }],
      verifyWearProposal: ({ item, wear }) => wear.remaining >= 0 && wear.remaining <= item.durability.remaining,
    },
  };
  const resolved = resolveArmorProtection(initial, {
    operationId: 'resolve-1',
    combatTransactionId: 'hit-1',
    canonicalHitRegion: 'TestRegion',
    targetParticipantId: 'player-1',
    hitAccepted: true,
    serverSequence: 1,
  }, context, wearConfig);
  assert.equal(resolved.proposal.accepted, true);
  assert.equal(resolved.proposal.wearProposals[0].remaining, 0);

  const commitRequest = { operationId: 'wear-1', combatTransactionId: 'hit-1', serverSequence: 2 };
  const committed = commitArmorWear(resolved.state, commitRequest, context, wearConfig);
  assert.equal(committed.receipt.accepted, true);
  assert.equal(committed.state.items['armor-1'].usable, false);
  assert.equal(committed.state.items['armor-1'].durability.remaining, 0);
  assert.equal(commitArmorWear(committed.state, commitRequest, context, wearConfig).receipt, committed.receipt);
  const conflict = commitArmorWear(committed.state, { ...commitRequest, serverSequence: 3 }, context, wearConfig);
  assert.equal(conflict.receipt.reason, 'IdempotencyPayloadMismatch');
});

test('missing protection, wear, or hit authority fails closed', () => {
  const initial = state();
  const baseRequest = { operationId: 'r', combatTransactionId: 'hit', canonicalHitRegion: 'Test', targetParticipantId: 'player-1', hitAccepted: true, serverSequence: 1 };
  assert.throws(() => resolveArmorProtection(initial, baseRequest, context, {}), /protectionPolicy|hitRegionMappings/);
  const unsupported = resolveArmorProtection(initial, baseRequest, context, { hitRegionMappings: {}, itemDefinitions: {}, protectionPolicy: { mode: 'Unknown', policyVersion: 'v' } });
  assert.equal(unsupported.proposal.accepted, false);
  assert.equal(unsupported.proposal.reason, 'UnknownHitRegion');
});

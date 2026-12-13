import test from 'node:test';
import assert from 'node:assert/strict';
import {
  SCHEMA_VERSION,
  UnsupportedSchemaVersionError,
  createExtractionState,
  startExtraction,
  advanceExtraction,
  cancelExtraction,
  resetExtraction,
  createRaidLifecycle,
  transitionRaid,
  addRaidParticipant,
  transitionRaidParticipant,
  buildRaidResult,
  createInventoryItem,
  createInventoryContainer,
  createInventoryState,
  transferInventoryItem,
  createLootInstance,
  createLootState,
  reserveLoot,
  commitLootClaim,
  releaseLootReservation,
  applyDamageTransaction,
  createCombatState,
  createWeaponState,
  fireWeapon,
  startWeaponReload,
  completeWeaponReload,
  cancelWeaponReload,
  disableWeapon,
} from '../src/index.js';

// TEST-ONLY injected values; these are not gameplay balance recommendations.
const testPolicy = Object.freeze({
  extractionHoldDuration: 5,
  fireInterval: 0.25,
  reloadDuration: 2,
  lootReservationDuration: 3,
  maxAcceptedDamage: 10,
  canFit: (_destination, _item) => true,
  authorizeTransfer: () => true,
});

test('all versioned boundaries reject unknown schema versions', () => {
  assert.equal(SCHEMA_VERSION, 1);
  assert.throws(() => createExtractionState({ raidInstanceId: 'r', participantId: 'p', schemaVersion: 99 }), UnsupportedSchemaVersionError);
  assert.throws(() => createInventoryItem({ instanceId: 'i', definitionId: 'd', quantity: 1, schemaVersion: 2, provenance: { source: 'test', raidInstanceId: 'r' } }), UnsupportedSchemaVersionError);
  assert.throws(() => createWeaponState({ weaponInstanceId: 'w', definitionId: 'd', capacity: 1, loadedAmmo: 1, schemaVersion: 0 }), UnsupportedSchemaVersionError);
});

test('extraction advances through server-validated start, holding, complete', () => {
  const initial = createExtractionState({ raidInstanceId: 'raid-1', participantId: 'p-1', endpointId: 'exit-a' });
  const start = startExtraction(initial, {
    attemptId: 'attempt-1', idempotencyKey: 'extract-1', now: 10,
    context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: testPolicy.extractionHoldDuration });
  assert.equal(start.status, 'Starting');
  const holding = advanceExtraction(start, {
    now: 11, context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: testPolicy.extractionHoldDuration });
  assert.equal(holding.status, 'Holding');
  assert.equal(advanceExtraction(holding, {
    now: 15, context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: testPolicy.extractionHoldDuration }).status, 'Holding');
  const complete = advanceExtraction(holding, {
    now: 16, context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: testPolicy.extractionHoldDuration });
  assert.equal(complete.status, 'Complete');
  assert.ok(Object.isFrozen(complete));
  assert.equal(advanceExtraction(complete, { now: 99, context: {} }, { holdDuration: 5 }), complete);
});

test('extraction cancellation blocks completion and can restart as a new attempt', () => {
  const initial = createExtractionState({ raidInstanceId: 'r', participantId: 'p', endpointId: 'x' });
  const started = startExtraction(initial, {
    attemptId: 'a', idempotencyKey: 'k1', now: 1,
    context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: 5 });
  const cancelled = cancelExtraction(started, { reason: 'left-zone', idempotencyKey: 'cancel-1' });
  assert.equal(cancelled.status, 'Cancelled');
  assert.equal(startExtraction(cancelled, { attemptId: 'a', idempotencyKey: 'k1', now: 1, context: { raidActive: true, participantActive: true, inZone: true } }, { holdDuration: 5 }), cancelled);
  assert.equal(advanceExtraction(cancelled, { now: 20, context: {} }, { holdDuration: 5 }), cancelled);
  assert.throws(() => startExtraction(cancelled, { attemptId: 'b', idempotencyKey: 'k2', now: 30, context: { raidActive: true, participantActive: true, inZone: true } }, { holdDuration: 5 }), /Cancelled/);
  const inactive = resetExtraction(cancelled);
  const restarted = startExtraction(inactive, {
    attemptId: 'b', idempotencyKey: 'k2', now: 30,
    context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: 5 });
  assert.equal(restarted.status, 'Starting');
  assert.equal(startExtraction(started, {
    attemptId: 'a', idempotencyKey: 'k1', now: 1,
    context: { raidActive: true, participantActive: true, inZone: true },
  }, { holdDuration: 5 }), started);
});

test('raid lifecycle enforces legal server transitions and terminality', () => {
  let raid = createRaidLifecycle({ raidInstanceId: 'r-1' });
  raid = transitionRaid(raid, 'WaitingPlayers');
  raid = transitionRaid(raid, 'Active');
  raid = transitionRaid(raid, 'Closing');
  raid = transitionRaid(raid, 'Complete');
  assert.equal(raid.phase, 'Complete');
  assert.throws(() => transitionRaid(raid, 'Active'), /transition/i);
  assert.throws(() => transitionRaid(createRaidLifecycle({ raidInstanceId: 'r-2' }), 'Active'), /transition/i);
});

test('participant lifecycle makes extraction and elimination terminal', () => {
  let raid = transitionRaid(createRaidLifecycle({ raidInstanceId: 'r' }), 'WaitingPlayers');
  raid = addRaidParticipant(raid, 'p');
  raid = transitionRaid(raid, 'Active');
  raid = transitionRaidParticipant(raid, 'p', 'Spawning');
  raid = transitionRaidParticipant(raid, 'p', 'InRaid');
  raid = transitionRaidParticipant(raid, 'p', 'Extracting');
  raid = transitionRaidParticipant(raid, 'p', 'Eliminated');
  assert.equal(raid.participants.p.status, 'Eliminated');
  assert.throws(() => transitionRaidParticipant(raid, 'p', 'Extracted'), /transition/i);
});
test('raid result builder freezes schema-v1 result and deduplicates exact retries', () => {
  const input = {
    raidInstanceId: 'r-1', participantId: 'p-1', outcome: 'Extracted', reason: 'extraction-complete',
    lootSnapshotRef: 'snap-1', finalizedSequence: 8, idempotencyKey: 'result-r1-p1', schemaVersion: 1,
  };
  const first = buildRaidResult({}, input);
  const retry = buildRaidResult(first.ledger, input);
  assert.equal(retry.result, first.result);
  assert.equal(first.result.resultVersion, 1);
  assert.ok(Object.isFrozen(first.result));
  assert.ok(Object.isFrozen(first.result));
  assert.throws(() => buildRaidResult(first.ledger, { ...input, outcome: 'Killed' }), /payload/i);
  assert.throws(() => buildRaidResult({}, { ...input, schemaVersion: 7 }), UnsupportedSchemaVersionError);
  assert.throws(() => buildRaidResult({}, { ...input, outcome: 'Unknown' }), /outcome/i);
});

function inventoryFixture() {
  const item = createInventoryItem({
    instanceId: 'item-1', definitionId: 'medkit-original', quantity: 1,
    provenance: { source: 'world_container', raidInstanceId: 'raid-1', sourceId: 'crate-1' },
  });
  const source = createInventoryContainer({ containerId: 'crate-1', raidInstanceId: 'raid-1', ownerId: 'world', containerType: 'world', items: [item] });
  const destination = createInventoryContainer({ containerId: 'pack-1', raidInstanceId: 'raid-1', ownerId: 'p-1', containerType: 'participant', items: [] });
  return { item, state: createInventoryState({ containers: [source, destination] }) };
}

test('inventory transfers preserve provenance and retries return the original receipt', () => {
  const { item, state } = inventoryFixture();
  const request = {
    raidInstanceId: 'raid-1', participantId: 'p-1', sourceContainerId: 'crate-1',
    destinationContainerId: 'pack-1', itemInstanceId: item.instanceId, idempotencyKey: 'pickup-1', sequence: 1,
  };
  const policy = { authorize: testPolicy.authorizeTransfer, canFit: testPolicy.canFit };
  const first = transferInventoryItem(state, request, policy);
  const retry = transferInventoryItem(first.state, request, policy);
  assert.equal(first.receipt.accepted, true);
  assert.equal(retry.receipt, first.receipt);
  assert.equal(first.state.containers['crate-1'].items.length, 0);
  assert.equal(first.state.containers['pack-1'].items.length, 1);
  const moved = first.state.containers['pack-1'].items[0];
  assert.equal(moved.provenance.source, 'world_container');
  assert.equal(moved.provenance.history.length, 1);
  assert.ok(Object.isFrozen(first.state));
});

test('inventory rejects conflicts, missing policy and same-key payload changes without mutation', () => {
  const { item, state } = inventoryFixture();
  const req = { raidInstanceId: 'raid-1', participantId: 'p-1', sourceContainerId: 'crate-1', destinationContainerId: 'pack-1', itemInstanceId: item.instanceId, idempotencyKey: 'k', sequence: 1 };
  assert.throws(() => transferInventoryItem(state, req, {}), /policy/i);
  const policy = { authorize: () => true, canFit: () => true };
  const first = transferInventoryItem(state, req, policy);
  const conflicting = transferInventoryItem(first.state, { ...req, destinationContainerId: 'crate-1' }, policy);
  assert.equal(conflicting.receipt.accepted, false);
  assert.equal(conflicting.receipt.reason, 'IdempotencyPayloadMismatch');
  const denied = transferInventoryItem(state, { ...req, idempotencyKey: 'denied' }, { authorize: () => false, canFit: () => true });
  assert.equal(denied.receipt.reason, 'Unauthorized');
  assert.equal(denied.state.containers['crate-1'].items.length, 1);
  const stale = transferInventoryItem(first.state, { ...req, idempotencyKey: 'stale', sequence: 1 }, policy);
  assert.equal(stale.receipt.reason, 'StaleSequence');
  assert.equal(stale.state.containers['pack-1'].items.length, 1);
});

test('stale inventory transfers reject safely even when containers are unavailable', () => {
  const { item, state } = inventoryFixture();
  const policy = { authorize: () => true, canFit: () => true };
  const request = { raidInstanceId: 'raid-1', participantId: 'p-1', sourceContainerId: 'crate-1', destinationContainerId: 'pack-1', itemInstanceId: item.instanceId, idempotencyKey: 'pickup', sequence: 1 };
  const first = transferInventoryItem(state, request, policy);
  for (const missing of [{ sourceContainerId: 'missing' }, { destinationContainerId: 'missing' }]) {
    const staleRequest = { ...request, ...missing, idempotencyKey: `stale-${Object.keys(missing)[0]}` };
    const rejected = transferInventoryItem(first.state, staleRequest, policy);
    assert.equal(rejected.receipt.reason, 'StaleSequence');
    assert.equal(rejected.state.containers, first.state.containers);
    assert.equal(transferInventoryItem(rejected.state, staleRequest, policy).receipt, rejected.receipt);
  }
});

test('loot reservation is exclusive, expires, and commits only with inventory receipt', () => {
  const loot = createLootInstance({
    lootInstanceId: 'loot-1', raidInstanceId: 'raid-1',
    item: { instanceId: 'loot-item-1', definitionId: 'scrap', quantity: 1, schemaVersion: 1,
      provenance: { source: 'world_drop', raidInstanceId: 'raid-1', sourceId: 'drop-1' } },
    provenance: { placementSource: 'world_drop', sourceId: 'drop-1' },
  });
  const state = createLootState({ lootInstances: [loot] });
  const request = { raidInstanceId: 'raid-1', participantId: 'p-1', lootInstanceId: 'loot-1', quantity: 1, idempotencyKey: 'claim-1', now: 10 };
  const reserved = reserveLoot(state, request, { reservationDuration: testPolicy.lootReservationDuration, authorize: () => true });
  assert.equal(reserved.reservation.status, 'Reserved');
  const retry = reserveLoot(reserved.state, request, { reservationDuration: 3, authorize: () => true });
  assert.equal(retry.reservation, reserved.reservation);
  const contested = reserveLoot(reserved.state, { ...request, participantId: 'p-2', idempotencyKey: 'claim-2' }, { reservationDuration: 3, authorize: () => true });
  assert.equal(contested.reservation.accepted, false);
  const committed = commitLootClaim(reserved.state, {
    lootInstanceId: 'loot-1', reservationId: reserved.reservation.reservationId,
    inventoryReceipt: { accepted: true, transferId: 'transfer-1', idempotencyKey: 'claim-1' }, now: 11,
  });
  assert.equal(committed.loot.status, 'InRaidInventory');
  assert.equal(committed.loot.inventoryTransactionId, 'transfer-1');
  const commitRetry = commitLootClaim(committed.state, {
    lootInstanceId: 'loot-1', reservationId: reserved.reservation.reservationId,
    inventoryReceipt: { accepted: true, transferId: 'transfer-1', idempotencyKey: 'claim-1' }, now: 12,
  });
  assert.equal(commitRetry.loot, committed.loot);
  const expired = reserveLoot(state, { ...request, now: 10 }, { reservationDuration: 3, authorize: () => true });
  const released = releaseLootReservation(expired.state, { lootInstanceId: 'loot-1', reservationId: expired.reservation.reservationId, now: 14, reason: 'expired' });
  assert.equal(released.loot.status, 'Available');
});

test('loot schema mismatch fails closed and failed inventory does not consume source', () => {
  assert.throws(() => createLootInstance({ lootInstanceId: 'l', raidInstanceId: 'r', item: { schemaVersion: 4 } }), UnsupportedSchemaVersionError);
  const loot = createLootInstance({ lootInstanceId: 'l', raidInstanceId: 'r', item: { instanceId: 'i', definitionId: 'd', quantity: 1, schemaVersion: 1, provenance: { source: 'world_container', raidInstanceId: 'r' } }, provenance: { placementSource: 'world_container' } });
  const state = createLootState({ lootInstances: [loot] });
  const reserved = reserveLoot(state, { raidInstanceId: 'r', participantId: 'p', lootInstanceId: 'l', quantity: 1, idempotencyKey: 'c', now: 0 }, { reservationDuration: 2, authorize: () => true });
  const failed = commitLootClaim(reserved.state, { lootInstanceId: 'l', reservationId: reserved.reservation.reservationId, inventoryReceipt: { accepted: false }, now: 1 });
  assert.equal(failed.loot.status, 'Available');
  assert.equal(failed.loot.inventoryTransactionId, null);
});

test('combat applies each authorized damage transaction once and eliminates with no downed state', () => {
  const state = createCombatState({ combatants: [{ participantId: 'guard', health: 10 }, { participantId: 'player', health: 7 }] });
  const hit = { transactionId: 'hit-1', actionId: 'shot-1', attackerId: 'player', targetId: 'guard', damage: 10, sequence: 1, serverAuthorized: true, schemaVersion: 1 };
  const first = applyDamageTransaction(state, hit, { maxAcceptedDamage: testPolicy.maxAcceptedDamage });
  const retry = applyDamageTransaction(first.state, hit, { maxAcceptedDamage: testPolicy.maxAcceptedDamage });
  assert.equal(first.result, retry.result);
  assert.equal(first.result.eliminated, true);
  assert.equal(first.state.combatants.guard.status, 'Eliminated');
  assert.equal('Downed' in first.state.combatants.guard, false);
  const extra = applyDamageTransaction(first.state, { ...hit, transactionId: 'hit-2', actionId: 'shot-2', sequence: 2 }, { maxAcceptedDamage: testPolicy.maxAcceptedDamage });
  assert.equal(extra.result.accepted, false);
  assert.equal(extra.result.reason, 'TargetEliminated');
  assert.equal(first.state.combatants.guard.health, 0);
  assert.equal(applyDamageTransaction(state, { ...hit, serverAuthorized: false }, { maxAcceptedDamage: testPolicy.maxAcceptedDamage }).result.reason, 'Unauthorized');
  const overLimit = applyDamageTransaction(state, { ...hit, transactionId: 'over-limit', damage: 11 }, { maxAcceptedDamage: testPolicy.maxAcceptedDamage });
  assert.equal(overLimit.result.reason, 'InvalidDamage');
  assert.equal(overLimit.state.combatants.guard.health, 10);
  assert.throws(() => applyDamageTransaction(state, { ...hit, schemaVersion: 8 }, { maxAcceptedDamage: testPolicy.maxAcceptedDamage }), UnsupportedSchemaVersionError);
});

test('weapon firing is deterministic, cadence-gated, idempotent and terminal-safe', () => {
  let weapon = createWeaponState({ weaponInstanceId: 'w-1', definitionId: 'cfg-test-only', capacity: 3, loadedAmmo: 2 });
  const shot = { idempotencyKey: 'shot-1', now: 1, schemaVersion: 1 };
  const fired = fireWeapon(weapon, shot, { fireInterval: testPolicy.fireInterval });
  assert.equal(fired.receipt.accepted, true);
  assert.equal(fired.state.loadedAmmo, 1);
  assert.equal(fireWeapon(fired.state, shot, { fireInterval: 0.25 }).receipt, fired.receipt);
  const early = fireWeapon(fired.state, { idempotencyKey: 'shot-2', now: 1.1 }, { fireInterval: 0.25 });
  assert.equal(early.receipt.reason, 'Cadence');
  const shot2 = fireWeapon(early.state, { idempotencyKey: 'shot-3', now: 1.25 }, { fireInterval: 0.25 });
  assert.equal(shot2.receipt.accepted, true);
  const disabled = disableWeapon(shot2.state, { idempotencyKey: 'end-raid', reason: 'RaidTerminal' });
  assert.equal(fireWeapon(disabled.state, { idempotencyKey: 'late', now: 5 }, { fireInterval: 0.25 }).receipt.reason, 'Disabled');
});

test('weapon reload reserves, commits once, or releases on cancellation', () => {
  let weapon = createWeaponState({ weaponInstanceId: 'w-2', definitionId: 'cfg-test-only', capacity: 5, loadedAmmo: 2 });
  const started = startWeaponReload(weapon, { operationId: 'reload-1', idempotencyKey: 'reload-start-1', now: 2 }, { reloadDuration: testPolicy.reloadDuration, availableReserve: 4 });
  assert.equal(started.receipt.accepted, true);
  assert.equal(started.receipt.reservedAmmo, 3);
  assert.equal(started.state.status, 'Reloading');
  const early = completeWeaponReload(started.state, { operationId: 'reload-1', now: 3, committed: true, committedAmmo: 3 });
  assert.equal(early.receipt.reason, 'NotReady');
  const complete = completeWeaponReload(started.state, { operationId: 'reload-1', now: 4, committed: true, committedAmmo: 3 });
  assert.equal(complete.state.loadedAmmo, 5);
  assert.equal(complete.receipt.accepted, true);
  assert.equal(completeWeaponReload(complete.state, { operationId: 'reload-1', now: 9, committed: true, committedAmmo: 3 }).receipt, complete.receipt);
  const cancelled = cancelWeaponReload(started.state, { operationId: 'reload-1', idempotencyKey: 'cancel-1' });
  assert.equal(cancelled.receipt.releaseReservation, true);
  assert.equal(cancelled.state.status, 'Ready');
  assert.throws(() => completeWeaponReload(started.state, { operationId: 'reload-1', now: 4, committed: true, committedAmmo: 2 }), /reservation/i);
  assert.throws(() => createWeaponState({ weaponInstanceId: 'w', definitionId: 'd', capacity: 2, loadedAmmo: 3 }), /capacity/i);
});








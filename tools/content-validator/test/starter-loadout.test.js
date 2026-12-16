import { test } from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { loadShipboardCatalog } from '../../../services/game-api/src/shipboard-catalog.js';
import { createLocalPlayerStore } from '../../../services/game-api/src/local-player-store.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');

test('local starter grant seeds canonical slots and reserve once and survives reopening', () => {
  const catalog = loadShipboardCatalog();
  const filename = join(root, 'tools', 'content-validator', 'test', `.starter-contract-${randomUUID()}.sqlite`);
  let store;
  try {
    store = createLocalPlayerStore(filename, { catalog });
    const first = store.ensureStarterGrant('starter-account');
    assert.equal(first.ok, true);
    assert.equal(first.replayed, false);
    const profile = store.getProfile('starter-account');
    assert.equal(profile.catalog_id, catalog.catalogId);
    assert.equal(profile.catalog_version, catalog.catalogVersion);
    assert.equal(profile.stash_capacity_slots, catalog.stashCapacitySlots);
    assert.equal(profile.stash.length, catalog.starterGrant.items.length);
    assert.equal(new Set(profile.stash.map((item) => item.instance_id)).size, profile.stash.length);
    const definitions = new Map(profile.stash.map((item) => [item.instance_id, item]));
    for (const grant of catalog.starterGrant.items) {
      const selected = profile.slots.find((slot) => slot.slot_id === grant.slot_id);
      const item = definitions.get(selected?.instance_id);
      assert.equal(item?.definition_id, grant.definition_id);
      assert.equal(item?.quantity, grant.quantity);
      const supported = profile.supported_slots.find((slot) => slot.slot_id === grant.slot_id);
      assert.ok(supported?.allowed_definition_ids.includes(grant.definition_id));
    }
    const weaponGrant = catalog.starterGrant.items.find((entry) => entry.slot_id === catalog.document.selected_weapon_slot_id);
    const ammoId = catalog.items.get(weaponGrant.definition_id).weapon.ammo_definition_id;
    assert.ok(catalog.starterGrant.items.some((entry) => entry.definition_id === ammoId && entry.quantity > 0));
    store.close();
    store = createLocalPlayerStore(filename, { catalog });
    const replay = store.ensureStarterGrant('starter-account');
    assert.equal(replay.ok, true);
    assert.equal(replay.replayed, true);
    assert.deepEqual(replay.items, first.items);
    assert.equal(store.getProfile('starter-account').stash.length, profile.stash.length);
  } finally {
    store?.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  }
});

test('starter weapon admission succeeds with durable magazine custody in all authored areas', () => {
  const catalog = loadShipboardCatalog();
  for (const [index, mission] of catalog.document.missions.entries()) {
    const filename = join(root, 'tools', 'content-validator', 'test', `.starter-contract-${randomUUID()}.sqlite`);
    let store;
    try {
      store = createLocalPlayerStore(filename, { catalog });
      const accountId = `starter-admission-account-${index}`;
      assert.equal(store.ensureStarterGrant(accountId).ok, true);
      const request = {
        raid_id: mission.map_id, raid_instance_id: `${index + 1}`.padStart(32, '0'),
        participant_id: 'starter-participant', idempotency_key: `admission-${index}`,
        account_id: accountId, character_id: 'starter-character', admission_id: `admission-record-${index}`,
        map_id: mission.map_id, map_package: mission.map_package,
        catalog_id: catalog.catalogId, catalog_version: catalog.catalogVersion,
      };
      const admitted = store.recordAdmission(request);
      assert.equal(admitted.ok, true);
      assert.equal(admitted.replayed, false);
      assert.equal(admitted.weapon_state_verified, true);
      assert.equal(admitted.loadout_items.length, catalog.starterGrant.items.length);
      const weaponItem = admitted.loadout_items.find((entry) => entry.slot_id === catalog.document.selected_weapon_slot_id);
      const weaponDef = catalog.items.get(weaponItem.definition_id).weapon;
      assert.deepEqual(admitted.magazines, [{
        weapon_instance_id: weaponItem.instance_id,
        ammo_definition_id: weaponDef.ammo_definition_id,
        capacity: weaponDef.capacity,
        loaded_rounds: weaponDef.initial_ammo,
        revision: 1,
      }]);
      const replay = store.recordAdmission(request);
      assert.equal(replay.ok, true);
      assert.equal(replay.replayed, true);
      assert.equal(replay.weapon_state_verified, true);
      assert.deepEqual(replay.magazines, admitted.magazines);
      assert.equal(store.getProfile(accountId).stash.length, 0);
    } finally {
      store?.close();
      for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
    }
  }
});

test('a seal patch cannot be consumed by reducing its extraction snapshot quantity', () => {
  const catalog = loadShipboardCatalog();
  const filename = join(root, 'tools', 'content-validator', 'test', `.starter-contract-${randomUUID()}.sqlite`);
  let store;
  try {
    store = createLocalPlayerStore(filename, { catalog });
    const accountId = 'patch-account';
    const characterId = 'patch-character';
    assert.equal(store.ensureStarterGrant(accountId).ok, true);
    const profile = store.getProfile(accountId);
    const medicalSlot = profile.slots.find((slot) => slot.slot_id === 'medical');
    assert.equal(store.saveLoadout(accountId, profile.revision, [medicalSlot]).ok, true);
    const mission = catalog.document.missions[0];
    const raidInstanceId = '00000000000000000000000000000001';
    const participantId = 'patch-participant';
    const admission = store.recordAdmission({
      raid_id: mission.map_id, raid_instance_id: raidInstanceId, participant_id: participantId,
      idempotency_key: 'patch-admission', account_id: accountId, character_id: characterId,
      admission_id: 'patch-admission-id', map_id: mission.map_id,
      map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
      catalog_id: catalog.catalogId, catalog_version: catalog.catalogVersion,
    });
    assert.equal(admission.ok, true);
    const patch = admission.loadout_items.find((item) => item.slot_id === 'medical');
    assert.equal(patch.definition_id, 'shipboard.medical.seal_patch');
    const result = {
      schemaVersion: 1, resultVersion: 1, raidInstanceId, participantId, outcome: 'Extracted',
      reason: null, lootSnapshotRef: 'patch-snapshot', finalizedSequence: 1, idempotencyKey: 'patch-extraction',
    };
    const snapshot = {
      schemaVersion: 1, snapshotVersion: 1, reference: result.lootSnapshotRef,
      raidInstanceId, participantId, finalizedSequence: 1,
      items: [{ schemaVersion: 1, instanceId: patch.instance_id, definitionId: patch.definition_id,
        quantity: patch.quantity - 1, provenance: patch.provenance }],
    };
    const request = { raidId: mission.map_id, principal: { accountId, characterId }, result, snapshot };
    assert.equal(store.settleExtraction(request).code, 'ITEM_SNAPSHOT_MISMATCH');
    snapshot.items[0].quantity = patch.quantity;
    assert.equal(store.settleExtraction(request).ok, true);
    assert.equal(store.getProfile(accountId).stash.find((item) => item.instance_id === patch.instance_id).quantity, patch.quantity);
  } finally {
    store?.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  }
});

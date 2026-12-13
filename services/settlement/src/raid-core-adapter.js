import { validateResult } from './service.js';

// Provisional translation only; it does not authenticate the caller or verify a snapshot's origin.
export function raidCoreResultToSettlement(result, context) {
  if (!result || result.schemaVersion !== 1 || result.resultVersion !== 1) {
    throw new TypeError('unsupported raid-core result version');
  }
  if (!context || typeof result.participantId !== 'string'
    || !/^[A-Za-z0-9_.:-]{1,128}$/.test(result.participantId)
    || context.participantId !== result.participantId) throw new TypeError('participant binding mismatch');
  if (result.reason !== null && typeof result.reason !== 'string') throw new TypeError('invalid result reason');
  if (result.lootSnapshotRef !== null && typeof result.lootSnapshotRef !== 'string') throw new TypeError('invalid snapshot reference');

  const outcomes = { Extracted: 'EXTRACTED', Killed: 'DIED' };
  if (!Object.hasOwn(outcomes, result.outcome)) throw new TypeError('unsupported raid-core outcome');
  let loot = [];
  if (result.outcome === 'Extracted') {
    const snapshot = context.snapshot;
    if (typeof result.lootSnapshotRef !== 'string' || !result.lootSnapshotRef.trim()
      || !snapshot || snapshot.reference !== result.lootSnapshotRef
      || snapshot.raidInstanceId !== result.raidInstanceId
      || snapshot.participantId !== result.participantId
      || snapshot.finalizedSequence !== result.finalizedSequence
      || !Array.isArray(snapshot.items)) {
      throw new TypeError('snapshot binding mismatch');
    }
    loot = snapshot.items.map((item) => {
      if (!item || item.schemaVersion !== 1 || item.provenance?.raidInstanceId !== result.raidInstanceId) {
        throw new TypeError('invalid snapshot item');
      }
      return { item_id: item.instanceId, definition_id: item.definitionId, quantity: item.quantity };
    });
  } else if (context.snapshot != null) {
    throw new TypeError('snapshot not accepted for killed outcome');
  }

  const proposal = {
    schema_version: '1',
    raid_id: context.raidId,
    raid_instance_id: result.raidInstanceId,
    account_id: context.accountId,
    character_id: context.characterId,
    server_id: context.serverId,
    server_sequence: result.finalizedSequence,
    outcome: outcomes[result.outcome],
    idempotency_key: result.idempotencyKey,
    loot,
    raid_core: {
      schema_version: result.schemaVersion,
      result_version: result.resultVersion,
      participant_id: result.participantId,
      outcome: result.outcome,
      reason: result.reason,
      loot_snapshot_ref: result.lootSnapshotRef,
    },
  };
  const errors = validateResult(proposal);
  if (errors.length) throw new TypeError(`invalid settlement proposal: ${errors.join('; ')}`);
  return proposal;
}

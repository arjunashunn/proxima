import { SCHEMA_VERSION, assertSchemaVersion, assertId, assertPositiveInteger, assertNonNegative, deepFreeze, clone, canonical, requireDuration, requirePolicyFunction } from './common.js';
import { createInventoryItem } from './inventory.js';

export function createLootInstance({ lootInstanceId, raidInstanceId, item, provenance, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'loot instance');
  assertSchemaVersion(item?.schemaVersion ?? SCHEMA_VERSION, 'loot item');
  assertId(lootInstanceId, 'lootInstanceId');
  assertId(raidInstanceId, 'raidInstanceId');
  const normalizedItem = createInventoryItem(item);
  if (normalizedItem.provenance.raidInstanceId !== raidInstanceId) throw new Error('Loot item provenance raid mismatch');
  return deepFreeze({ schemaVersion, lootInstanceId, raidInstanceId, item: normalizedItem, provenance: clone(provenance ?? {}), status: 'Available', reservation: null, inventoryTransactionId: null, disposition: null });
}

export function createLootState({ lootInstances = [], schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'loot state');
  const indexed = Object.create(null);
  for (const loot of lootInstances) {
    assertSchemaVersion(loot.schemaVersion, 'loot instance');
    assertSchemaVersion(loot.item?.schemaVersion, 'loot item');
    const validatedItem = createInventoryItem(loot.item);
    if (validatedItem.provenance.raidInstanceId !== loot.raidInstanceId) throw new Error('Loot item provenance raid mismatch');
    if (indexed[loot.lootInstanceId]) throw new Error(`Duplicate loot instance: ${loot.lootInstanceId}`);
    indexed[loot.lootInstanceId] = loot;
  }
  return deepFreeze({ schemaVersion, lootInstances: indexed, operations: {} });
}

export function reserveLoot(state, request, config) {
  assertSchemaVersion(state?.schemaVersion, 'loot state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'loot claim');
  const duration = requireDuration(config, 'reservationDuration', 'loot reservation');
  requirePolicyFunction(config, 'authorize', 'loot reservation');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  assertId(request?.raidInstanceId, 'raidInstanceId');
  assertId(request?.participantId, 'participantId');
  assertId(request?.lootInstanceId, 'lootInstanceId');
  assertNonNegative(request?.now, 'now');
  assertPositiveInteger(request?.quantity, 'quantity');
  const digest = canonical(request);
  const prior = Object.hasOwn(state.operations, request.idempotencyKey) ? state.operations[request.idempotencyKey] : null;
  if (prior) {
    if (prior.digest !== digest) return { state, reservation: deepFreeze({ accepted: false, status: 'Rejected', reason: 'IdempotencyPayloadMismatch', idempotencyKey: request.idempotencyKey }) };
    return { state, reservation: prior.reservation };
  }
  const loot = Object.hasOwn(state.lootInstances, request.lootInstanceId) ? state.lootInstances[request.lootInstanceId] : undefined;
  let reason = null;
  if (!loot || loot.raidInstanceId !== request.raidInstanceId) reason = 'LootUnavailable';
  if (!reason && !config.authorize({ request, loot })) reason = 'Unauthorized';
  if (!reason && request.quantity !== loot.item.quantity) reason = 'PartialClaimUnsupported';
  if (!reason && loot.reservation && request.now < loot.reservation.expiresAt) reason = 'Reserved';
  if (!reason && loot.status === 'InRaidInventory') reason = 'AlreadyClaimed';
  if (!reason && loot.status !== 'Available' && !(loot.status === 'Reserved' && request.now >= loot.reservation.expiresAt)) reason = 'Unavailable';
  const reservation = deepFreeze({ accepted: !reason, status: reason ? 'Rejected' : 'Reserved', reason, reservationId: reason ? null : `reservation:${request.idempotencyKey}`, lootInstanceId: request.lootInstanceId, participantId: request.participantId, quantity: request.quantity, idempotencyKey: request.idempotencyKey, expiresAt: reason ? null : request.now + duration });
  let lootInstances = state.lootInstances;
  if (!reason) lootInstances = { ...lootInstances, [loot.lootInstanceId]: deepFreeze({ ...loot, status: 'Reserved', reservation }) };
  const operations = { ...state.operations, [request.idempotencyKey]: { digest, reservation } };
  return { state: deepFreeze({ ...state, lootInstances, operations }), reservation };
}

export function commitLootClaim(state, request) {
  const { lootInstanceId, reservationId, inventoryReceipt, now, schemaVersion = SCHEMA_VERSION } = request;
  assertSchemaVersion(state?.schemaVersion, 'loot state');
  assertSchemaVersion(schemaVersion, 'loot claim commit');
  assertNonNegative(now, 'now');
  const operationKey = `commit:${reservationId}`;
  const digest = canonical({ lootInstanceId, reservationId, inventoryReceipt });
  const prior = Object.hasOwn(state.operations, operationKey) ? state.operations[operationKey] : null;
  if (prior) {
    if (prior.digest !== digest) return { state, accepted: false, reason: 'IdempotencyPayloadMismatch', loot: state.lootInstances[lootInstanceId] ?? null };
    return { state, ...prior.result };
  }
  const loot = Object.hasOwn(state.lootInstances, lootInstanceId) ? state.lootInstances[lootInstanceId] : undefined;
  let result;
  let updatedLoot = loot;
  if (!loot || loot.status !== 'Reserved' || loot.reservation?.reservationId !== reservationId) {
    result = { loot: loot ?? null, accepted: false, reason: 'ReservationUnavailable' };
  } else if (now >= loot.reservation.expiresAt) {
    updatedLoot = deepFreeze({ ...loot, status: 'Available', reservation: null, disposition: 'ReservationExpired' });
    result = { loot: updatedLoot, accepted: false, reason: 'ReservationExpired' };
  } else {
    const matches = inventoryReceipt?.accepted === true && inventoryReceipt.idempotencyKey === loot.reservation.idempotencyKey && typeof inventoryReceipt.transferId === 'string';
    if (!matches) {
      updatedLoot = deepFreeze({ ...loot, status: 'Available', reservation: null, disposition: 'TransferRejected' });
      result = { loot: updatedLoot, accepted: false, reason: 'InventoryRejected' };
    } else {
      updatedLoot = deepFreeze({ ...loot, status: 'InRaidInventory', reservation: null, inventoryTransactionId: inventoryReceipt.transferId, claimedBy: loot.reservation.participantId });
      result = { loot: updatedLoot, accepted: true, reason: null };
    }
  }
  const lootInstances = updatedLoot === loot ? state.lootInstances : { ...state.lootInstances, [lootInstanceId]: updatedLoot };
  const nextState = deepFreeze({ ...state, lootInstances, operations: { ...state.operations, [operationKey]: { digest, result: deepFreeze(result) } } });
  return { state: nextState, ...result };
}
export function releaseLootReservation(state, { lootInstanceId, reservationId, now, reason = 'Released', schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(state?.schemaVersion, 'loot state');
  assertSchemaVersion(schemaVersion, 'loot reservation release');
  assertNonNegative(now, 'now');
  const loot = Object.hasOwn(state.lootInstances, lootInstanceId) ? state.lootInstances[lootInstanceId] : undefined;
  if (!loot || loot.status !== 'Reserved' || loot.reservation?.reservationId !== reservationId) return { state, loot: loot ?? null, released: false };
  if (now < loot.reservation.expiresAt && reason === 'expired') return { state, loot, released: false };
  const available = deepFreeze({ ...loot, status: 'Available', reservation: null, disposition: reason });
  return { state: deepFreeze({ ...state, lootInstances: { ...state.lootInstances, [lootInstanceId]: available } }), loot: available, released: true };
}




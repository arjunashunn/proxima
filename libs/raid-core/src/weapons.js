import { SCHEMA_VERSION, assertSchemaVersion, assertId, assertNonNegative, deepFreeze, canonical, requireDuration } from './common.js';

export function createWeaponState({ weaponInstanceId, definitionId, capacity, loadedAmmo, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'weapon state');
  assertId(weaponInstanceId, 'weaponInstanceId');
  assertId(definitionId, 'definitionId');
  if (!Number.isSafeInteger(capacity) || capacity < 0) throw new RangeError('capacity must be a non-negative safe integer');
  if (!Number.isSafeInteger(loadedAmmo) || loadedAmmo < 0 || loadedAmmo > capacity) throw new RangeError('loadedAmmo must be within capacity');
  return deepFreeze({ schemaVersion, weaponInstanceId, definitionId, capacity, loadedAmmo, status: 'Ready', nextFireAt: null, sequence: 0, reload: null, operations: {}, completedReloads: {} });
}

function runOperation(state, key, digest, execute) {
  const prior = Object.hasOwn(state.operations, key) ? state.operations[key] : null;
  if (prior) {
    if (prior.digest !== digest) return { state, receipt: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', idempotencyKey: key }) };
    return { state, receipt: prior.receipt };
  }
  const { nextState, receipt } = execute();
  return { state: deepFreeze({ ...nextState, operations: { ...nextState.operations, [key]: { digest, receipt } } }), receipt };
}

export function fireWeapon(state, request, config) {
  assertSchemaVersion(state?.schemaVersion, 'weapon state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'weapon fire request');
  const fireInterval = requireDuration(config, 'fireInterval', 'weapon fire');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  assertNonNegative(request?.now, 'now');
  const digest = canonical({ request, fireInterval });
  return runOperation(state, request.idempotencyKey, digest, () => {
    let reason = null;
    if (state.status === 'Disabled') reason = 'Disabled';
    else if (state.status === 'Reloading') reason = 'Reloading';
    else if (state.loadedAmmo <= 0) reason = 'Empty';
    else if (state.nextFireAt !== null && request.now < state.nextFireAt) reason = 'Cadence';
    if (reason) return { nextState: state, receipt: deepFreeze({ accepted: false, reason, idempotencyKey: request.idempotencyKey, sequence: state.sequence }) };
    const sequence = state.sequence + 1;
    const nextState = { ...state, loadedAmmo: state.loadedAmmo - 1, nextFireAt: request.now + fireInterval, sequence };
    return { nextState, receipt: deepFreeze({ accepted: true, reason: null, idempotencyKey: request.idempotencyKey, shotId: `shot:${state.weaponInstanceId}:${request.idempotencyKey}`, weaponInstanceId: state.weaponInstanceId, definitionId: state.definitionId, acceptedAt: request.now, sequence, loadedAmmo: nextState.loadedAmmo }) };
  });
}

export function startWeaponReload(state, request, config) {
  assertSchemaVersion(state?.schemaVersion, 'weapon state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'weapon reload request');
  const reloadDuration = requireDuration(config, 'reloadDuration', 'weapon reload');
  if (!Number.isSafeInteger(config.availableReserve) || config.availableReserve < 0) throw new RangeError('availableReserve must be a non-negative safe integer');
  assertId(request?.operationId, 'operationId');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  assertNonNegative(request?.now, 'now');
  const digest = canonical({ request, reloadDuration, availableReserve: config.availableReserve });
  return runOperation(state, request.idempotencyKey, digest, () => {
    let reason = null;
    if (state.status === 'Disabled') reason = 'Disabled';
    else if (state.status === 'Reloading') reason = 'Reloading';
    else if (state.loadedAmmo >= state.capacity) reason = 'Full';
    else if (config.availableReserve === 0) reason = 'NoReserve';
    if (reason) return { nextState: state, receipt: deepFreeze({ accepted: false, reason, idempotencyKey: request.idempotencyKey, operationId: request.operationId }) };
    const reservedAmmo = Math.min(state.capacity - state.loadedAmmo, config.availableReserve);
    const reload = deepFreeze({ operationId: request.operationId, reservedAmmo, startedAt: request.now, completesAt: request.now + reloadDuration });
    const nextState = { ...state, status: 'Reloading', reload, sequence: state.sequence + 1 };
    return { nextState, receipt: deepFreeze({ accepted: true, reason: null, idempotencyKey: request.idempotencyKey, operationId: request.operationId, reservedAmmo, completesAt: reload.completesAt, releaseReservation: false, sequence: nextState.sequence }) };
  });
}

export function completeWeaponReload(state, request) {
  assertSchemaVersion(state?.schemaVersion, 'weapon state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'weapon reload completion');
  assertNonNegative(request?.now, 'now');
  if (Object.hasOwn(state.completedReloads, request.operationId)) return { state, receipt: state.completedReloads[request.operationId] };
  if (state.status !== 'Reloading' || state.reload?.operationId !== request.operationId) return { state, receipt: deepFreeze({ accepted: false, reason: 'OperationUnavailable', operationId: request.operationId }) };
  if (request.now < state.reload.completesAt) return { state, receipt: deepFreeze({ accepted: false, reason: 'NotReady', operationId: request.operationId }) };
  if (request.committed === true && request.committedAmmo !== state.reload.reservedAmmo) throw new Error('Inventory reservation amount mismatch');
  if (request.committed !== true && request.committed !== false) throw new TypeError('committed must be a boolean');
  const loadedAmmo = request.committed ? state.loadedAmmo + request.committedAmmo : state.loadedAmmo;
  if (loadedAmmo > state.capacity) throw new Error('Reload would exceed weapon capacity');
  const sequence = state.sequence + 1;
  const result = deepFreeze({ accepted: request.committed, reason: request.committed ? null : 'ReservationRejected', operationId: request.operationId, loadedAmmo, transferredAmmo: request.committed ? request.committedAmmo : 0, releaseReservation: !request.committed, sequence });
  const nextState = deepFreeze({ ...state, status: 'Ready', reload: null, loadedAmmo, sequence, completedReloads: { ...state.completedReloads, [request.operationId]: result } });
  return { state: nextState, receipt: result };
}

export function cancelWeaponReload(state, request) {
  assertSchemaVersion(state?.schemaVersion, 'weapon state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'weapon reload cancellation');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  return runOperation(state, request.idempotencyKey, canonical(request), () => {
    if (state.status !== 'Reloading' || state.reload?.operationId !== request.operationId) return { nextState: state, receipt: deepFreeze({ accepted: false, reason: 'OperationUnavailable', idempotencyKey: request.idempotencyKey, operationId: request.operationId }) };
    const nextState = { ...state, status: 'Ready', reload: null, sequence: state.sequence + 1 };
    return { nextState, receipt: deepFreeze({ accepted: true, reason: null, idempotencyKey: request.idempotencyKey, operationId: request.operationId, releaseReservation: true, sequence: nextState.sequence }) };
  });
}

export function disableWeapon(state, { idempotencyKey, reason = 'Terminal', schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(state?.schemaVersion, 'weapon state');
  assertSchemaVersion(schemaVersion, 'weapon disable request');
  assertId(idempotencyKey, 'idempotencyKey');
  const prior = Object.hasOwn(state.operations, idempotencyKey) ? state.operations[idempotencyKey] : null;
  const digest = canonical({ idempotencyKey, reason });
  if (prior) {
    if (prior.digest !== digest) return { state, receipt: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', idempotencyKey }) };
    return { state, receipt: prior.receipt };
  }
  const receipt = deepFreeze({ accepted: state.status !== 'Disabled', reason: state.status === 'Disabled' ? 'Disabled' : reason, idempotencyKey, releaseReservation: state.status === 'Reloading', operationId: state.reload?.operationId ?? null });
  const sequence = state.status === 'Disabled' ? state.sequence : state.sequence + 1;
  const nextState = deepFreeze({ ...state, status: 'Disabled', reload: null, sequence, operations: { ...state.operations, [idempotencyKey]: { digest, receipt } } });
  return { state: nextState, receipt };
}



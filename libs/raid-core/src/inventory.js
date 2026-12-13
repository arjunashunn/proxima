import { SCHEMA_VERSION, assertSchemaVersion, assertId, assertPositiveInteger, deepFreeze, clone, canonical, requirePolicyFunction } from './common.js';

export function createInventoryItem({ instanceId, definitionId, quantity = 1, schemaVersion = SCHEMA_VERSION, provenance }) {
  assertSchemaVersion(schemaVersion, 'inventory item');
  assertId(instanceId, 'instanceId');
  assertId(definitionId, 'definitionId');
  assertPositiveInteger(quantity, 'quantity');
  if (!provenance || typeof provenance !== 'object') throw new TypeError('provenance is required');
  const normalized = { ...clone(provenance), source: assertId(provenance.source, 'provenance.source'), raidInstanceId: assertId(provenance.raidInstanceId, 'provenance.raidInstanceId'), history: Array.isArray(provenance.history) ? clone(provenance.history) : [] };
  return deepFreeze({ schemaVersion, instanceId, definitionId, quantity, provenance: normalized });
}

export function createInventoryContainer({ containerId, raidInstanceId, ownerId, containerType, items = [], schemaVersion = SCHEMA_VERSION, stateVersion = 0 }) {
  assertSchemaVersion(schemaVersion, 'inventory container');
  assertId(containerId, 'containerId');
  assertId(raidInstanceId, 'raidInstanceId');
  assertId(ownerId, 'ownerId');
  assertId(containerType, 'containerType');
  if (!Array.isArray(items)) throw new TypeError('items must be an array');
  const normalized = items.map(item => createInventoryItem(item));
  if (new Set(normalized.map(item => item.instanceId)).size !== normalized.length) throw new Error('container item instance IDs must be unique');
  if (!Number.isSafeInteger(stateVersion) || stateVersion < 0) throw new RangeError('stateVersion must be a non-negative safe integer');
  return deepFreeze({ schemaVersion, containerId, raidInstanceId, ownerId, containerType, items: normalized, stateVersion });
}

export function createInventoryState({ containers = [], schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'inventory state');
  if (!Array.isArray(containers)) throw new TypeError('containers must be an array');
  const indexed = Object.create(null);
  const itemIds = new Set();
  for (const container of containers) {
    const normalized = createInventoryContainer(container);
    if (indexed[normalized.containerId]) throw new Error(`Duplicate container: ${normalized.containerId}`);
    for (const item of normalized.items) {
      if (itemIds.has(item.instanceId)) throw new Error(`Item exists in multiple containers: ${item.instanceId}`);
      itemIds.add(item.instanceId);
    }
    indexed[normalized.containerId] = normalized;
  }
  return deepFreeze({ schemaVersion, containers: indexed, operations: {}, participantSequences: {} });
}

function receipt(accepted, reason, request, stateVersion) {
  return deepFreeze({ accepted, reason: reason ?? null, idempotencyKey: request.idempotencyKey, transferId: accepted ? `transfer:${request.idempotencyKey}` : null, stateVersion });
}

export function transferInventoryItem(state, request, policy) {
  assertSchemaVersion(state?.schemaVersion, 'inventory state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'inventory transfer');
  requirePolicyFunction(policy, 'authorize', 'inventory transfer');
  requirePolicyFunction(policy, 'canFit', 'inventory transfer');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  assertId(request?.raidInstanceId, 'raidInstanceId');
  assertId(request?.participantId, 'participantId');
  if (!Number.isSafeInteger(request?.sequence) || request.sequence < 0) throw new RangeError('sequence must be a non-negative safe integer');
  const digest = canonical(request);
  const prior = Object.hasOwn(state.operations, request.idempotencyKey) ? state.operations[request.idempotencyKey] : null;
  if (prior) {
    if (prior.digest !== digest) return { state, receipt: receipt(false, 'IdempotencyPayloadMismatch', request, prior.receipt.stateVersion) };
    return { state, receipt: prior.receipt };
  }
  let reason = null;
  const lastSequence = Object.hasOwn(state.participantSequences, request.participantId) ? state.participantSequences[request.participantId] : -1;
  if (request.sequence <= lastSequence) reason = 'StaleSequence';
  const source = Object.hasOwn(state.containers, request.sourceContainerId) ? state.containers[request.sourceContainerId] : undefined;
  const destination = Object.hasOwn(state.containers, request.destinationContainerId) ? state.containers[request.destinationContainerId] : undefined;
  if (!reason && (!source || !destination)) reason = 'ContainerUnavailable';
  else if (!reason && source.containerId === destination.containerId) reason = 'SameContainer';
  else if (!reason && (source.raidInstanceId !== request.raidInstanceId || destination.raidInstanceId !== request.raidInstanceId)) reason = 'RaidMismatch';
  const itemIndex = source?.items.findIndex(item => item.instanceId === request.itemInstanceId) ?? -1;
  const item = itemIndex >= 0 ? source.items[itemIndex] : null;
  if (!reason && !item) reason = 'ItemUnavailable';
  if (!reason && item.provenance.raidInstanceId !== request.raidInstanceId) reason = 'ProvenanceMismatch';
  if (!reason && request.quantity !== undefined && request.quantity !== item.quantity) reason = 'PartialTransferUnsupported';
  if (!reason && !policy.authorize({ request, source, destination, item })) reason = 'Unauthorized';
  if (!reason && !policy.canFit(destination, item, state.containers)) reason = 'Capacity';
  let nextState = state;
  let stateVersion = Math.max(source?.stateVersion ?? 0, destination?.stateVersion ?? 0);
  if (!reason) {
    const history = [...item.provenance.history, { operationId: request.idempotencyKey, fromContainerId: source.containerId, toContainerId: destination.containerId, participantId: request.participantId, sequence: request.sequence ?? null }];
    const moved = createInventoryItem({ ...item, provenance: { ...item.provenance, history } });
    const nextSource = createInventoryContainer({ ...source, items: source.items.filter((_, index) => index !== itemIndex), stateVersion: source.stateVersion + 1 });
    const nextDestination = createInventoryContainer({ ...destination, items: [...destination.items, moved], stateVersion: destination.stateVersion + 1 });
    stateVersion = Math.max(nextSource.stateVersion, nextDestination.stateVersion);
    nextState = { ...state, containers: { ...state.containers, [source.containerId]: nextSource, [destination.containerId]: nextDestination } };
  }
  const transferReceipt = receipt(!reason, reason, request, stateVersion);
  const operations = { ...nextState.operations, [request.idempotencyKey]: { digest, receipt: transferReceipt } };
  const participantSequences = { ...nextState.participantSequences, [request.participantId]: Math.max(lastSequence, request.sequence) };
  return { state: deepFreeze({ ...nextState, operations, participantSequences }), receipt: transferReceipt };
}






import { randomUUID, timingSafeEqual } from 'node:crypto';
import { createServer as createHttpServer } from 'node:http';
import { createServer as createHttpsServer } from 'node:https';
import { raidCoreResultDigest, raidCoreSnapshotDigest } from '../../settlement/src/index.js';
import { isLocalMissionProviderForStore } from './local-missions.js';
import { loadIconProjection } from './icon-projection.js';
import { createLocalBetaSystems } from './local-beta-systems.js';
import { normalizeShotCompletionRequest } from './local-player-store.js';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const ITEM_INSTANCE_ID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const MODES = new Set(['local-listen-server', 'dedicated-server']);
const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);

class ApiError extends Error {
  constructor(status, code, message, retryable = false) {
    super(message);
    this.status = status;
    this.code = code;
    this.retryable = retryable;
  }
}

function safeEqual(left, right) {
  if (typeof left !== 'string' || typeof right !== 'string') return false;
  const a = Buffer.from(left, 'utf8');
  const b = Buffer.from(right, 'utf8');
  return a.length === b.length && timingSafeEqual(a, b);
}

export function createLocalBearerAuthenticator({ playerToken, serverToken, accountId, characterId }) {
  for (const [name, value] of Object.entries({ playerToken, serverToken, accountId, characterId })) {
    if (typeof value !== 'string' || !value.trim()) throw new TypeError(`${name} is required`);
  }
  if (playerToken.length < 32 || serverToken.length < 32) {
    throw new TypeError('local player and server credentials must be at least 32 characters');
  }
  if (!ID.test(accountId) || !ID.test(characterId)) throw new TypeError('local account and character IDs are invalid');
  if (safeEqual(playerToken, serverToken)) throw new TypeError('player and server credentials must be distinct');

  return Object.freeze({
    mode: 'local-listen-server',
    authenticate(credential) {
      if (safeEqual(credential, playerToken)) {
        return { id: accountId, kind: 'local_player', trusted: true, accountId, characterId };
      }
      if (safeEqual(credential, serverToken)) {
        return {
          id: `local_server:${accountId}`,
          kind: 'local_listen_server',
          trusted: true,
          accountId,
          characterId,
        };
      }
      return null;
    },
  });
}

function requiredPorts({ mode, authenticator, store, missionProvider, admissionProvider,
  profileProvider, settlementService, resultAttestor, deathAuthority, lootCustodyAuthority,
  lossAuthority, securityConsequenceAuthority, tls }) {
  if (!MODES.has(mode)) throw new TypeError('mode must be explicitly local-listen-server or dedicated-server');
  if (typeof authenticator?.authenticate !== 'function') throw new TypeError('an authenticator is required');
  if (authenticator.mode !== mode) throw new TypeError('authenticator mode must exactly match the configured API mode');
  if (mode === 'local-listen-server') {
    if (typeof store?.getProfile !== 'function'
      || typeof store?.saveLoadout !== 'function'
      || typeof store?.recordAdmission !== 'function'
      || typeof store?.getAdmissionByIdempotency !== 'function'
      || typeof store?.getActiveAdmission !== 'function'
      || typeof store?.getCurrentRaidInventory !== 'function'
      || typeof store?.getLootOperation !== 'function'
      || typeof store?.getLootOperationForParticipant !== 'function'
      || typeof store?.prepareLootOperation !== 'function'
      || typeof store?.getLootOperationsForParticipant !== 'function'
      || typeof store?.markLootOperationReconciled !== 'function'
      || typeof store?.getSecurityProbation !== 'function'
      || typeof store?.getSecurityIncidents !== 'function'
      || typeof store?.settleExtraction !== 'function'
      || typeof store?.getCorpseCustody !== 'function'
      || typeof store?.claimNpcCorpseItem !== 'function'
      || typeof store?.openWorldLootSource !== 'function'
      || typeof store?.getWorldLootCustody !== 'function'
      || typeof store?.claimWorldLootItem !== 'function'
      || typeof store?.recordRaidLoss !== 'function') {
      throw new TypeError('local-listen-server mode requires the durable local player store');
    }
    return;
  }
  if (!tls || !Buffer.isBuffer(tls.key) || !Buffer.isBuffer(tls.cert)) {
    throw new TypeError('dedicated-server mode requires TLS key and certificate material');
  }
  if (typeof profileProvider?.getProfile !== 'function'
    || typeof profileProvider?.saveLoadout !== 'function'
    || typeof missionProvider?.getProviderViews !== 'function'
    || typeof missionProvider?.acceptMission !== 'function'
    || typeof admissionProvider?.admit !== 'function'
    || typeof admissionProvider?.getActiveAdmission !== 'function'
    || typeof admissionProvider?.checkExtractionBinding !== 'function'
    || typeof settlementService?.settleExtractedRaid !== 'function'
    || typeof settlementService?.lookupSettlement !== 'function'
    || typeof settlementService?.getInventory !== 'function'
    || typeof resultAttestor?.verify !== 'function'
    || typeof deathAuthority?.recordDeath !== 'function'
    || typeof securityConsequenceAuthority?.getSecurityProbation !== 'function'
    || typeof securityConsequenceAuthority?.getSecurityIncidents !== 'function'
    || typeof lootCustodyAuthority?.getCorpseCustody !== 'function'
    || typeof lootCustodyAuthority?.claimNpcCorpseItem !== 'function'
    || typeof lootCustodyAuthority?.openWorldLootSource !== 'function'
    || typeof lootCustodyAuthority?.getWorldLootCustody !== 'function'
    || typeof lootCustodyAuthority?.claimWorldLootItem !== 'function'
    || typeof lootCustodyAuthority?.getCurrentRaidInventory !== 'function'
    || typeof lootCustodyAuthority?.getLootOperation !== 'function'
    || typeof lootCustodyAuthority?.getLootOperationForParticipant !== 'function'
    || typeof lootCustodyAuthority?.prepareLootOperation !== 'function'
    || typeof lootCustodyAuthority?.getLootOperationsForParticipant !== 'function'
    || typeof lootCustodyAuthority?.markLootOperationReconciled !== 'function'
    || typeof lossAuthority?.recordRaidLoss !== 'function') {
    throw new TypeError('dedicated-server mode requires profile, mission-view/acceptance, admission, death, loot-custody/claim, loss, independent attestation, and settlement providers');
  }
}

function bearer(request) {
  const value = request.headers.authorization;
  const match = typeof value === 'string' ? /^Bearer ([^\s]+)$/.exec(value) : null;
  return match?.[1] ?? null;
}

function principalFor(request, authenticator) {
  const credential = bearer(request);
  if (!credential) throw new ApiError(401, 'UNAUTHENTICATED', 'A bearer credential is required.');
  let principal;
  try {
    principal = authenticator.authenticate(credential);
  } catch {
    throw new ApiError(503, 'AUTHENTICATION_UNAVAILABLE', 'Authentication could not be determined.', true);
  }
  if (!principal || principal.trusted !== true || typeof principal.id !== 'string') {
    throw new ApiError(401, 'UNAUTHENTICATED', 'The bearer credential was not accepted.');
  }
  return { principal, credential };
}

function requirePrincipalKind(principal, allowed, mode) {
  const modeKinds = mode === 'local-listen-server'
    ? ['local_player', 'local_listen_server']
    : ['game_player', 'dedicated_server'];
  if (!modeKinds.includes(principal.kind) || !allowed.includes(principal.kind)) {
    throw new ApiError(403, 'FORBIDDEN', 'This operation is not permitted for this principal.');
  }
}

function send(response, status, body, correlationId) {
  const payload = JSON.stringify(body);
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(payload),
    'Cache-Control': 'no-store',
    'X-Correlation-Id': correlationId,
  });
  response.end(payload);
}

async function readJson(request) {
  if (!/^application\/json(?:\s*;|$)/i.test(request.headers['content-type'] ?? '')) {
    throw new ApiError(415, 'UNSUPPORTED_MEDIA_TYPE', 'Content-Type must be application/json.');
  }
  const parts = [];
  let size = 0;
  for await (const part of request) {
    size += part.length;
    if (size > 1024 * 1024) throw new ApiError(413, 'REQUEST_TOO_LARGE', 'Request body exceeds 1 MiB.');
    parts.push(part);
  }
  try {
    return JSON.parse(Buffer.concat(parts).toString('utf8'));
  } catch {
    throw new ApiError(400, 'INVALID_JSON', 'Request body is not valid JSON.');
  }
}

async function readOptionalJson(request) {
  const hasContentType = /^application\/json(?:\s*;|$)/i.test(request.headers['content-type'] ?? '');
  const contentLength = Number(request.headers['content-length'] ?? 0);
  if (!hasContentType && (!request.headers['transfer-encoding'] && contentLength === 0)) {
    return {};
  }
  return readJson(request);
}

function exactKeys(value, keys) {
  return isRecord(value) && Object.keys(value).length === keys.length
    && Object.keys(value).every((key) => keys.includes(key));
}

function validNpcEquipmentItem(item, raidInstanceId, {
  operationId = null,
  allowTransferHistory = false,
  allowedSources = ['NpcEquipment'],
} = {}) {
  const itemKeys = ['schemaVersion', 'instanceId', 'definitionId', 'quantity', 'provenance'];
  const provenanceKeys = ['raidInstanceId', 'source', 'transferHistory'];
  return exactKeys(item, itemKeys)
    && item.schemaVersion === 1
    && ITEM_INSTANCE_ID.test(item.instanceId ?? '')
    && typeof item.definitionId === 'string' && ID.test(item.definitionId)
    && Number.isSafeInteger(item.quantity) && item.quantity > 0
    && exactKeys(item.provenance, provenanceKeys)
    && item.provenance.raidInstanceId === raidInstanceId
    && allowedSources.includes(item.provenance.source)
    && Array.isArray(item.provenance.transferHistory)
    && item.provenance.transferHistory.length <= 128
    && item.provenance.transferHistory.every((id) => typeof id === 'string' && ITEM_INSTANCE_ID.test(id))
    && new Set(item.provenance.transferHistory).size === item.provenance.transferHistory.length
    && (operationId === null
      ? allowTransferHistory || item.provenance.transferHistory.length === 0
      : item.provenance.transferHistory.at(-1) === operationId);
}

function sameNpcEquipmentItems(left, right) {
  return Array.isArray(left) && Array.isArray(right) && left.length === right.length
    && left.every((item, index) => {
      const expected = right[index];
      return item.schemaVersion === expected.schemaVersion
        && item.instanceId === expected.instanceId
        && item.definitionId === expected.definitionId
        && item.quantity === expected.quantity
        && item.provenance.raidInstanceId === expected.provenance.raidInstanceId
        && item.provenance.source === expected.provenance.source
        && item.provenance.transferHistory.length === expected.provenance.transferHistory.length
        && item.provenance.transferHistory.every((id, historyIndex) =>
          id === expected.provenance.transferHistory[historyIndex]);
    });
}

function validateCorpseProjection(value, raidId, custodyId) {
  const keys = [
    'ok', 'event_id', 'corpse_container_id', 'loot_custody_id', 'raid_instance_id',
    'participant_id', 'snapshot_revision', 'items', 'claim_available', 'state',
  ];
  if (!exactKeys(value, keys) || value.ok !== true
    || typeof value.event_id !== 'string' || !ITEM_INSTANCE_ID.test(value.event_id)
    || !ITEM_INSTANCE_ID.test(value.corpse_container_id ?? '')
    || !ITEM_INSTANCE_ID.test(value.loot_custody_id ?? '')
    || value.loot_custody_id !== custodyId
    || !ITEM_INSTANCE_ID.test(value.raid_instance_id ?? '')
    || typeof value.participant_id !== 'string' || !ID.test(value.participant_id)
    || !Number.isSafeInteger(value.snapshot_revision) || value.snapshot_revision < 1
    || !Array.isArray(value.items) || typeof value.claim_available !== 'boolean'
    || !['EMPTY', 'AVAILABLE', 'CLAIMED'].includes(value.state)
    || value.items.some((item) => !validNpcEquipmentItem(item, value.raid_instance_id))) {
    throw new ApiError(503, 'CORPSE_CUSTODY_INVALID', 'Loot custody provider returned an invalid snapshot.', true);
  }
  if (value.claim_available !== (value.items.length > 0)
    || ((value.state === 'AVAILABLE') !== value.claim_available)) {
    throw new ApiError(503, 'CORPSE_CUSTODY_INVALID', 'Loot custody provider returned inconsistent claim state.', true);
  }
  return { ...value, raid_id: raidId };
}

function validateWorldLootProjection(value, raidId, custodyId = null) {
  const keys = [
    'ok', 'replayed', 'loot_id', 'map_id', 'container_id', 'custody_id', 'loot_custody_id',
    'raid_id', 'raid_instance_id', 'participant_id', 'snapshot_revision', 'items',
    'claim_available', 'state',
  ];
  if (!exactKeys(value, keys) || value.ok !== true || typeof value.replayed !== 'boolean'
    || !ID.test(value.loot_id ?? '') || !ID.test(value.map_id ?? '')
    || !ITEM_INSTANCE_ID.test(value.container_id ?? '')
    || !ITEM_INSTANCE_ID.test(value.custody_id ?? '')
    || value.custody_id !== value.loot_custody_id
    || (custodyId !== null && value.custody_id !== custodyId)
    || value.raid_id !== raidId || !ITEM_INSTANCE_ID.test(value.raid_instance_id ?? '')
    || !ID.test(value.participant_id ?? '')
    || !Number.isSafeInteger(value.snapshot_revision) || value.snapshot_revision < 1
    || !Array.isArray(value.items) || typeof value.claim_available !== 'boolean'
    || !['AVAILABLE', 'CLAIMED'].includes(value.state)
    || value.items.some((item) => !validNpcEquipmentItem(item, value.raid_instance_id, {
      allowedSources: ['WorldLoot'],
    }))) {
    throw new ApiError(503, 'WORLD_LOOT_CUSTODY_INVALID',
      'World-loot provider returned an invalid source snapshot.', true);
  }
  if (value.claim_available !== (value.items.length > 0)
    || (value.state === 'AVAILABLE') !== value.claim_available) {
    throw new ApiError(503, 'WORLD_LOOT_CUSTODY_INVALID',
      'World-loot provider returned inconsistent custody state.', true);
  }
  return value;
}

function validateLootOperationStatus(value, raidId, operationId) {
  if (value?.status === 'Unknown') {
    if (!exactKeys(value, ['ok', 'status', 'operation_id', 'raid_id'])
      || value.ok !== true || value.operation_id !== operationId || value.raid_id !== raidId) {
      throw new ApiError(503, 'LOOT_OPERATION_STATUS_INVALID',
        'Loot-operation authority returned an invalid unknown status.', true);
    }
    return value;
  }
  const keys = [
    'ok', 'status', 'operation_id', 'raid_id', 'raid_instance_id',
    'participant_id', 'source_kind', 'custody_id', 'receipt',
  ];
  const receiptKeys = [
    'ok', 'status', 'replayed', 'operation_id', 'custody_id',
    'source_container_id', 'destination_container_id', 'item', 'committed_custody_revision',
  ];
  if (!exactKeys(value, keys) || value.ok !== true || value.status !== 'Committed'
    || value.operation_id !== operationId || value.raid_id !== raidId
    || !ITEM_INSTANCE_ID.test(value.raid_instance_id ?? '')
    || !ID.test(value.participant_id ?? '')
    || !['NpcEquipment', 'WorldLoot'].includes(value.source_kind)
    || !ITEM_INSTANCE_ID.test(value.custody_id ?? '')
    || !exactKeys(value.receipt, receiptKeys)
    || value.receipt.ok !== true || value.receipt.status !== 'Committed'
    || typeof value.receipt.replayed !== 'boolean'
    || value.receipt.operation_id !== operationId
    || value.receipt.custody_id !== value.custody_id
    || !ITEM_INSTANCE_ID.test(value.receipt.source_container_id ?? '')
    || !ITEM_INSTANCE_ID.test(value.receipt.destination_container_id ?? '')
    || !validNpcEquipmentItem(value.receipt.item, value.raid_instance_id, {
      operationId,
      allowedSources: [value.source_kind],
    })
    || !Number.isSafeInteger(value.receipt.committed_custody_revision)
    || value.receipt.committed_custody_revision < 2) {
    throw new ApiError(503, 'LOOT_OPERATION_STATUS_INVALID',
      'Loot-operation authority returned an invalid committed receipt.', true);
  }
  return value;
}

function validateCurrentRaidInventory(value, raidId) {
  const keys = [
    'ok', 'raid_id', 'raid_instance_id', 'participant_id', 'admission_id',
    'catalog_id', 'catalog_version', 'items',
  ];
  if (!exactKeys(value, keys) || value.ok !== true || value.raid_id !== raidId
    || !ITEM_INSTANCE_ID.test(value.raid_instance_id ?? '')
    || !ID.test(value.participant_id ?? '') || !ID.test(value.admission_id ?? '')
    || !ID.test(value.catalog_id ?? '')
    || !/^\d+\.\d+\.\d+$/.test(value.catalog_version ?? '')
    || !Array.isArray(value.items)
    || value.items.some((item) => !validNpcEquipmentItem(item, item?.provenance?.raidInstanceId, {
      allowTransferHistory: true,
      allowedSources: ['NpcEquipment', 'WorldLoot', 'StarterGrant', 'extraction'],
    }))) {
    throw new ApiError(503, 'CURRENT_RAID_INVENTORY_INVALID',
      'Raid-inventory provider returned an invalid current snapshot.', true);
  }
  return value;
}

function validateLootOperationEnvelope(value, raidId, participantId) {
  const keys = ['ok', 'raid_id', 'raid_instance_id', 'participant_id', 'operations'];
  if (!exactKeys(value, keys) || value.ok !== true || value.raid_id !== raidId
    || !ITEM_INSTANCE_ID.test(value.raid_instance_id ?? '')
    || value.participant_id !== participantId
    || !Array.isArray(value.operations) || value.operations.length > 10000) {
    throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
      'Loot-operation outbox returned an invalid participant snapshot.', true);
  }
  const operationIds = new Set();
  for (const operation of value.operations) {
    const operationKeys = [
      'source_kind', 'custody_id', 'status', 'request', 'receipt', 'mutation_applied',
    ];
    const requestKeys = [
      'schema_version', 'operation_id', 'participant_id', 'expected_revision',
      'source_container_id', 'destination_container_id', 'item',
    ];
    if (!exactKeys(operation, operationKeys)
      || !['NpcEquipment', 'WorldLoot'].includes(operation.source_kind)
      || !ITEM_INSTANCE_ID.test(operation.custody_id ?? '')
      || !['Pending', 'Committed'].includes(operation.status)
      || typeof operation.mutation_applied !== 'boolean'
      || !exactKeys(operation.request, requestKeys)
      || operation.request.schema_version !== 1
      || !ITEM_INSTANCE_ID.test(operation.request.operation_id ?? '')
      || operationIds.has(operation.request.operation_id)
      || operation.request.participant_id !== participantId
      || !Number.isSafeInteger(operation.request.expected_revision)
      || operation.request.expected_revision < 1
      || !ITEM_INSTANCE_ID.test(operation.request.source_container_id ?? '')
      || !ITEM_INSTANCE_ID.test(operation.request.destination_container_id ?? '')
      || !validNpcEquipmentItem(operation.request.item, value.raid_instance_id, {
        operationId: operation.request.operation_id,
        allowedSources: [operation.source_kind],
      })) {
      throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
        'Loot-operation outbox contains an invalid operation.', true);
    }
    operationIds.add(operation.request.operation_id);
    if (operation.status === 'Pending') {
      if (operation.receipt !== null || operation.mutation_applied) {
        throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
          'Pending loot operations cannot contain a receipt or applied marker.', true);
      }
    } else {
      validateLootOperationStatus({
        ok: true,
        status: 'Committed',
        operation_id: operation.request.operation_id,
        raid_id: raidId,
        raid_instance_id: value.raid_instance_id,
        participant_id: participantId,
        source_kind: operation.source_kind,
        custody_id: operation.custody_id,
        receipt: operation.receipt,
      }, raidId, operation.request.operation_id);
    }
  }
  return value;
}

function validateSecurityProbation(value) {
  const baseKeys = [
    'status', 'consequence_id', 'effect', 'source_event_id', 'source_raid_id', 'source_raid_instance_id',
    'started_at', 'recovery_condition', 'cleared_in_raid_instance_id', 'cleared_at',
  ];
  const fullKeys = [...baseKeys, 'active', 'reason', 'recovery_requirement'];
  const hasFull = exactKeys(value, fullKeys);
  if ((!hasFull && !exactKeys(value, baseKeys)) || !['ACTIVE', 'CLEARED'].includes(value.status)
    || value.recovery_condition !== 'SUCCESSFUL_EXTRACTION_IN_LATER_RAID') {
    throw new ApiError(503, 'SECURITY_PROBATION_INVALID',
      'Security-consequence authority returned an invalid probation state.', true);
  }
  const expectedActive = value.status === 'ACTIVE';
  const expectedReason = expectedActive ? 'committed_player_attributed_civilian_death' : null;
  const expectedRequirement = 'distinct_raid_admitted_not_before_latest_death';
  if (hasFull && (value.active !== expectedActive
    || value.reason !== expectedReason
    || value.recovery_requirement !== expectedRequirement)) {
    throw new ApiError(503, 'SECURITY_PROBATION_INVALID',
      'Security-consequence authority returned inconsistent probation metadata.', true);
  }
  const hasSource = value.source_event_id !== null
    && typeof value.consequence_id === 'string' && ID.test(value.consequence_id)
    && typeof value.source_event_id === 'string' && ID.test(value.source_event_id)
    && typeof value.source_raid_id === 'string' && ID.test(value.source_raid_id)
    && ITEM_INSTANCE_ID.test(value.source_raid_instance_id ?? '')
    && typeof value.started_at === 'string' && Number.isFinite(Date.parse(value.started_at));
  if (value.status === 'ACTIVE') {
    if (!hasSource || value.effect !== 'MISSION_ACCEPTANCE_SUSPENDED'
      || value.cleared_in_raid_instance_id !== null || value.cleared_at !== null) {
      throw new ApiError(503, 'SECURITY_PROBATION_INVALID',
        'Active security probation has an invalid source or recovery state.', true);
    }
  } else {
    const neverActivated = value.consequence_id === null && value.source_event_id === null && value.source_raid_id === null
      && value.source_raid_instance_id === null && value.started_at === null
      && value.cleared_in_raid_instance_id === null && value.cleared_at === null;
    const cleared = hasSource && ITEM_INSTANCE_ID.test(value.cleared_in_raid_instance_id ?? '')
      && typeof value.cleared_at === 'string' && Number.isFinite(Date.parse(value.cleared_at))
      && value.cleared_in_raid_instance_id !== value.source_raid_instance_id;
    if (value.effect !== 'NONE' || (!neverActivated && !cleared)) {
      throw new ApiError(503, 'SECURITY_PROBATION_INVALID',
        'Cleared security probation has an invalid recovery record.', true);
    }
  }
  return {
    ...value,
    active: expectedActive,
    reason: expectedReason,
    recovery_requirement: expectedRequirement,
  };
}

function validRaidLossResult(result) {
  const keys = [
    'schemaVersion', 'resultVersion', 'raidInstanceId', 'participantId', 'outcome',
    'reason', 'lootSnapshotRef', 'finalizedSequence', 'idempotencyKey',
  ];
  return exactKeys(result, keys)
    && result.schemaVersion === 1 && result.resultVersion === 1
    && ITEM_INSTANCE_ID.test(result.raidInstanceId ?? '')
    && typeof result.participantId === 'string' && ID.test(result.participantId)
    && ['Killed', 'Abandoned', 'Disconnected'].includes(result.outcome)
    && (result.reason === null || (typeof result.reason === 'string' && result.reason.length <= 256))
    && (result.lootSnapshotRef === '' || (typeof result.lootSnapshotRef === 'string' && ID.test(result.lootSnapshotRef)))
    && Number.isSafeInteger(result.finalizedSequence) && result.finalizedSequence >= 0
    && typeof result.idempotencyKey === 'string' && ID.test(result.idempotencyKey);
}

function validateProfile(value, accountId) {
  const keys = [
    'account_id', 'revision', 'stash', 'slots', 'loadout_items', 'supported_slots',
    'catalog_id', 'catalog_version', 'stash_capacity_slots',
  ];
  const legacyKeys = keys.slice(0, 6);
  const hasCatalogMetadata = exactKeys(value, keys);
  if ((!hasCatalogMetadata && !exactKeys(value, legacyKeys))
    || value.account_id !== accountId
    || !Number.isSafeInteger(value.revision) || value.revision < 0
    || !Array.isArray(value.stash) || !Array.isArray(value.slots)
    || !Array.isArray(value.loadout_items) || !Array.isArray(value.supported_slots)
    || (hasCatalogMetadata && !(
      (value.catalog_id === null && value.catalog_version === null && value.stash_capacity_slots === null)
      || (typeof value.catalog_id === 'string' && ID.test(value.catalog_id)
        && typeof value.catalog_version === 'string' && /^\d+\.\d+\.\d+$/.test(value.catalog_version)
        && Number.isSafeInteger(value.stash_capacity_slots) && value.stash_capacity_slots > 0)))) {
    throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an invalid inventory projection.', true);
  }
  const supported = new Map();
  for (const slot of value.supported_slots) {
    if (!exactKeys(slot, ['slot_id', 'display_name', 'allowed_definition_ids'])
      || typeof slot.slot_id !== 'string' || !ID.test(slot.slot_id)
      || typeof slot.display_name !== 'string' || !slot.display_name.trim()
      || !Array.isArray(slot.allowed_definition_ids)
      || slot.allowed_definition_ids.some((id) => typeof id !== 'string' || !ID.test(id))
      || new Set(slot.allowed_definition_ids).size !== slot.allowed_definition_ids.length
      || supported.has(slot.slot_id)) {
      throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an invalid supported-slot catalog.', true);
    }
    supported.set(slot.slot_id, new Set(slot.allowed_definition_ids));
  }
  const items = new Map();
  for (const item of value.stash) {
    if (!isRecord(item) || !ITEM_INSTANCE_ID.test(item.instance_id ?? '')
      || !ID.test(item.definition_id ?? '') || !Number.isSafeInteger(item.quantity) || item.quantity < 1
      || !ITEM_INSTANCE_ID.test(item.raid_instance_id ?? '') || !isRecord(item.provenance)
      || items.has(item.instance_id)) {
      throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an invalid stash item.', true);
    }
    items.set(item.instance_id, item);
  }
  for (const item of value.loadout_items) {
    if (!isRecord(item) || !ITEM_INSTANCE_ID.test(item.instance_id ?? '')
      || !ID.test(item.definition_id ?? '') || !Number.isSafeInteger(item.quantity) || item.quantity < 1
      || !ITEM_INSTANCE_ID.test(item.raid_instance_id ?? '') || !isRecord(item.provenance)
      || typeof item.slot_id !== 'string' || !supported.has(item.slot_id)) {
      throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an invalid loadout item.', true);
    }
    items.set(item.instance_id, item);
  }
  const assignedSlots = new Set();
  const assignedItems = new Set();
  for (const slot of value.slots) {
    if (!exactKeys(slot, ['slot_id', 'instance_id'])
      || typeof slot.slot_id !== 'string' || !supported.has(slot.slot_id)
      || !ITEM_INSTANCE_ID.test(slot.instance_id ?? '')
      || assignedSlots.has(slot.slot_id) || assignedItems.has(slot.instance_id)) {
      throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an invalid loadout binding.', true);
    }
    const item = items.get(slot.instance_id);
    const allowed = supported.get(slot.slot_id);
    if (!item || (allowed.size > 0 && !allowed.has(item.definition_id))) {
      throw new ApiError(503, 'PROFILE_PROVIDER_INVALID', 'Profile provider returned an unsupported item/slot binding.', true);
    }
    assignedSlots.add(slot.slot_id);
    assignedItems.add(slot.instance_id);
  }
  return value;
}

function parseSlotsRequest(body, supportedSlots) {
  if (!exactKeys(body, ['expected_revision', 'slots'])
    || !Number.isSafeInteger(body.expected_revision) || body.expected_revision < 0
    || !Array.isArray(body.slots) || body.slots.length > 128) {
    throw new ApiError(400, 'INVALID_REQUEST', 'expected_revision and slots are required.');
  }
  const slotIds = new Set();
  const itemIds = new Set();
  for (const slot of body.slots) {
    if (!exactKeys(slot, ['slot_id', 'instance_id'])
      || typeof slot.slot_id !== 'string' || !ID.test(slot.slot_id)
      || typeof slot.instance_id !== 'string' || !ITEM_INSTANCE_ID.test(slot.instance_id)
      || slotIds.has(slot.slot_id) || itemIds.has(slot.instance_id)) {
      throw new ApiError(400, 'INVALID_REQUEST', 'Loadout slots must use an approved slot and canonical item instance ID.');
    }
    if (!supportedSlots.has(slot.slot_id)) {
      throw new ApiError(409, 'UNSUPPORTED_LOADOUT_SLOT', 'No supported equipment slot is configured for this profile.');
    }
    slotIds.add(slot.slot_id);
    itemIds.add(slot.instance_id);
  }
  return body;
}

function validateProviderViews(value) {
  if (!isRecord(value) || typeof value.provider_id !== 'string' || !value.provider_id.trim()
    || !Array.isArray(value.missions)) {
    throw new ApiError(502, 'INVALID_PROVIDER_RESPONSE', 'Mission provider returned an invalid response.', true);
  }
  for (const mission of value.missions) {
    if (!isRecord(mission) || typeof mission.mission_id !== 'string' || !mission.mission_id.trim()
      || typeof mission.provider_id !== 'string' || !mission.provider_id.trim()
      || typeof mission.title !== 'string' || !mission.title.trim()
      || typeof mission.status !== 'string' || !Array.isArray(mission.objectives)) {
      throw new ApiError(502, 'INVALID_PROVIDER_RESPONSE', 'Mission provider returned an invalid mission view.', true);
    }
  }
  return value;
}

function validateAdmissionBinding(value, raidId, principal, gameplayCatalog = null) {
  const baseKeys = [
    'raid_id', 'raid_instance_id', 'participant_id', 'idempotency_key', 'account_id', 'character_id',
    'admission_id', 'map_id', 'map_package',
  ];
  const versionedKeys = [...baseKeys, 'catalog_id', 'catalog_version'];
  const hasCatalog = exactKeys(value, versionedKeys);
  if ((!hasCatalog && !exactKeys(value, baseKeys))
    || (gameplayCatalog && !hasCatalog)
    || value.raid_id !== raidId
    || !baseKeys.slice(0, 8).every((key) => typeof value[key] === 'string' && ID.test(value[key]))
    || !ITEM_INSTANCE_ID.test(value.raid_instance_id)
    || typeof value.map_package !== 'string' || !/^\/Game\/(?:[A-Za-z0-9_]+\/)*[A-Za-z0-9_]+$/.test(value.map_package)
    || (hasCatalog && (value.catalog_id !== gameplayCatalog?.catalogId
      || value.catalog_version !== gameplayCatalog?.catalogVersion))
    || (principal.kind === 'local_listen_server'
      && (value.account_id !== principal.accountId || value.character_id !== principal.characterId))) {
    throw new ApiError(502, 'INVALID_ADMISSION_RESPONSE', 'Admission provider did not return a valid server-bound selection.', true);
  }
  return value;
}

function statusFor(code) {
  if (['INVALID_REQUEST', 'INVALID_JSON', 'UNSUPPORTED_MEDIA_TYPE', 'REQUEST_TOO_LARGE',
    'INVALID_RESULT', 'UNSUPPORTED_SCHEMA_VERSION', 'INVALID_IDEMPOTENCY_KEY',
    'INVALID_DEATH_EVENT', 'INVALID_LOOT_CLAIM', 'INVALID_WORLD_LOOT_REQUEST',
    'INVALID_RAID_LOSS'].includes(code)) return 400;
  if (['UNAUTHENTICATED'].includes(code)) return 401;
  if (['FORBIDDEN', 'IDENTITY_MISMATCH'].includes(code)) return 403;
  if (['RAID_NOT_CONFIGURED', 'MISSION_NOT_FOUND', 'CORPSE_CUSTODY_NOT_FOUND',
    'WORLD_LOOT_SOURCE_NOT_FOUND', 'WORLD_LOOT_CUSTODY_NOT_FOUND',
    'LOOT_OPERATION_NOT_FOUND', 'ADMISSION_NOT_FOUND',
    'ITEM_NOT_FOUND', 'LISTING_NOT_FOUND', 'STATION_NOT_FOUND',
    'RECIPE_NOT_FOUND', 'QUEST_NOT_FOUND', 'TICKET_NOT_FOUND',
    'NOT_FOUND_OR_HIDDEN'].includes(code)) return 404;
  if (['RAID_BINDING_DENIED', 'ATTESTATION_INVALID', 'ATTESTATION_REQUIRED',
    'BINDING_DENIED', 'PARTICIPANT_NOT_ADMITTED'].includes(code)) return 403;
  if (['MISSION_PROVIDER_REJECTED', 'INVALID_PROVIDER_RESPONSE', 'INVALID_ADMISSION_RESPONSE'].includes(code)) return 502;
  if (['ATTESTOR_ABSENT', 'BINDING_AUTHORIZER_ABSENT', 'PERSISTENCE_UNAVAILABLE',
    'LOCAL_LEASE_FENCED',
    'PENDING_SHOT_EFFECT', 'AMMO_PROJECTION_PENDING', 'CUSTODY_REVISION_EXHAUSTED',
    'COMBAT_RECEIVER_UNAVAILABLE', 'COMBAT_RECEIPT_UNVERIFIED', 'COMBAT_RECOVERY_UNAVAILABLE',
    'DEATH_AUTHORITY_UNAVAILABLE', 'CIVILIAN_CONSEQUENCE_UNAVAILABLE',
    'CORPSE_CUSTODY_UNAVAILABLE', 'MISSION_PROGRESS_UNAVAILABLE',
    'ONBOARDING_CONTENT_UNAVAILABLE'].includes(code)) return 503;
  if ([  'STALE_PROFILE_REVISION', 'PROFILE_REVISION_EXHAUSTED', 'IDEMPOTENCY_KEY_CONFLICT', 'DUPLICATE_EXTRACTION',
    'ADMISSION_CONFLICT', 'ITEM_ALREADY_RETAINED', 'ITEM_NOT_OWNED',
  'ADMISSION_IDEMPOTENCY_CONFLICT', 'PARTICIPANT_ALREADY_IN_RAID', 'ACTIVE_ADMISSION_EXISTS', 'PARTICIPANT_IN_RAID',
  'LOADOUT_ITEM_UNAVAILABLE', 'ADMISSION_ALREADY_FINALIZED', 'ITEM_PROVENANCE_INVALID',
  'ITEM_SNAPSHOT_MISMATCH', 'CONFLICTING_RESULT', 'DUPLICATE_RESULT',
  'UNSUPPORTED_LOADOUT_SLOT', 'UNSUPPORTED_LOADOUT_ITEM', 'MISSION_NOT_AVAILABLE',
  'DEATH_EVENT_CONFLICT', 'NPC_ALREADY_DEAD', 'ADMISSION_ALREADY_FINALIZED'].includes(code)) return 409;
  if (['STALE_CORPSE_REVISION', 'CORPSE_CLAIM_UNAVAILABLE', 'CORPSE_ITEM_UNAVAILABLE',
  'CORPSE_ITEM_MISMATCH', 'LOOT_CLAIM_IDEMPOTENCY_CONFLICT',
  'CORPSE_REVISION_EXHAUSTED', 'TERMINAL_OUTCOME_CONFLICT'].includes(code)) return 409;
  if (['STALE_CUSTODY_REVISION', 'WORLD_LOOT_MAP_MISMATCH', 'WORLD_LOOT_IDEMPOTENCY_CONFLICT',
    'WORLD_LOOT_CONTENT_CONFLICT', 'STALE_WORLD_LOOT_REVISION',
    'WORLD_LOOT_CLAIM_UNAVAILABLE', 'LOOT_OPERATION_CONFLICT', 'LOOT_OPERATION_PENDING',
    'LOOT_OPERATION_NOT_REGISTERED',
    'CATALOG_VERSION_CONFLICT', 'STASH_CAPACITY_EXCEEDED', 'STARTER_GRANT_CONFLICT',
    'SECURITY_PROBATION_ACTIVE',
    'NPC_EQUIPMENT_NOT_APPROVED', 'ITEM_DEFINITION_NOT_APPROVED',
    'ITEM_CUSTODY_NOT_FOUND',
    'INSUFFICIENT_CREDITS', 'INSUFFICIENT_MATERIALS', 'INSUFFICIENT_QUANTITY',
    'INSUFFICIENT_FACTION_STANDING', 'MAX_STACK_EXCEEDED', 'ITEM_NOT_IN_STASH',
    'LISTING_NOT_ACTIVE', 'CANNOT_BUY_OWN_LISTING', 'STATION_MAX_LEVEL',
    'STATION_LEVEL_TOO_LOW', 'ITEM_ALREADY_INSURED', 'NO_CLAIMABLE_INSURANCE',
    'QUEST_NOT_ACTIVE', 'QUEST_NOT_COMPLETED', 'QUEST_ALREADY_CLAIMED',
    'CANNOT_ADD_SELF', 'GUILD_NAME_TAKEN'].includes(code)) return 409;
  if (['MISSION_PROVIDER_UNAVAILABLE', 'ADMISSION_PROVIDER_UNAVAILABLE',
    'SETTLEMENT_PROVIDER_UNAVAILABLE', 'AUTHENTICATION_UNAVAILABLE',
    'BINDING_AUTHORIZATION_UNAVAILABLE', 'SERVER_UNAVAILABLE',
  'SECURITY_INCIDENTS_UNAVAILABLE', 'LOSS_AUTHORITY_UNAVAILABLE',
  'WORLD_LOOT_AUTHORITY_UNAVAILABLE', 'WORLD_LOOT_CUSTODY_UNAVAILABLE',
  'WORLD_LOOT_CLAIM_UNAVAILABLE', 'CURRENT_RAID_INVENTORY_UNAVAILABLE',
  'LOOT_OPERATION_STATUS_UNAVAILABLE', 'GAMEPLAY_CATALOG_UNAVAILABLE',
  'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE', 'BETA_SYSTEMS_UNAVAILABLE',
  'MATCHMAKING_UNAVAILABLE',
  'STARTER_GRANT_INVALID', 'WORLD_LOOT_CONTENT_INVALID'].includes(code)) return 503;
  return 500;
}

function apiFailure(error, correlationId) {
  const status = error instanceof ApiError ? error.status : statusFor(error?.code);
  const code = error instanceof ApiError ? error.code : error?.code ?? 'INTERNAL_ERROR';
  const message = error instanceof ApiError ? error.message
    : status < 500 ? 'The request could not be completed.' : 'The service could not complete the request.';
  const retryable = error instanceof ApiError ? error.retryable : status >= 500;
  return { status, body: { error: { code, message, retryable, correlation_id: correlationId } } };
}

export function createGameApiServer(options) {
  const {
    mode, authenticator, store = null, profileProvider = null,
    missionProvider = null, admissionProvider = null,
    settlementService = null, resultAttestor = null, deathAuthority = null,
    lootCustodyAuthority = null, lossAuthority = null, gameplayCatalog = null, tls = null,
    securityConsequenceAuthority = null,
    betaSystems = null,
    iconManifestPath = undefined,
    combatLedger = null, combatRecoveryAnchor = null,
    onHttpError = null,
    reportShotCompletionError = (error, correlationId) => console.error(
      'Shot completion failed', { correlation_id: correlationId, error },
    ),
  } = options ?? {};
  if (typeof reportShotCompletionError !== 'function') throw new TypeError('shot completion error reporter is invalid');
  let iconProjection;
  let iconsLoaded = false;
  const resolvedDeathAuthority = deathAuthority ?? (mode === 'local-listen-server'
    && typeof store?.recordNpcDeath === 'function'
    ? { recordDeath: store.recordNpcDeath.bind(store) }
    : null);
  const resolvedLootCustodyAuthority = lootCustodyAuthority ?? (mode === 'local-listen-server'
    && typeof store?.getCorpseCustody === 'function'
    && typeof store?.claimNpcCorpseItem === 'function'
    && typeof store?.openWorldLootSource === 'function'
    && typeof store?.getWorldLootCustody === 'function'
    && typeof store?.claimWorldLootItem === 'function'
    && typeof store?.getCurrentRaidInventory === 'function'
    && typeof store?.getLootOperation === 'function'
    && typeof store?.getLootOperationForParticipant === 'function'
    && typeof store?.prepareLootOperation === 'function'
    && typeof store?.getLootOperationsForParticipant === 'function'
    && typeof store?.markLootOperationReconciled === 'function'
    ? {
      getCorpseCustody: store.getCorpseCustody.bind(store),
      claimNpcCorpseItem: store.claimNpcCorpseItem.bind(store),
      openWorldLootSource: store.openWorldLootSource.bind(store),
      getWorldLootCustody: store.getWorldLootCustody.bind(store),
      claimWorldLootItem: store.claimWorldLootItem.bind(store),
      getCurrentRaidInventory: store.getCurrentRaidInventory.bind(store),
      getLootOperation: store.getLootOperation.bind(store),
      getLootOperationForParticipant: store.getLootOperationForParticipant.bind(store),
      prepareLootOperation: store.prepareLootOperation.bind(store),
      getLootOperationsForParticipant: store.getLootOperationsForParticipant.bind(store),
      markLootOperationReconciled: store.markLootOperationReconciled.bind(store),
    }
    : null);
  const resolvedLossAuthority = lossAuthority ?? (mode === 'local-listen-server'
    && typeof store?.recordRaidLoss === 'function'
    ? { recordRaidLoss: store.recordRaidLoss.bind(store) }
    : null);
  const resolvedSecurityConsequenceAuthority = securityConsequenceAuthority
    ?? (mode === 'local-listen-server'
      && typeof store?.getSecurityProbation === 'function'
      && typeof store?.getSecurityIncidents === 'function'
      ? {
        getSecurityProbation: ({ accountId }) => store.getSecurityProbation(accountId),
        getSecurityIncidents: ({ accountId }) => store.getSecurityIncidents(accountId),
      }
      : null);
  requiredPorts({
    mode, authenticator, store, profileProvider, missionProvider, admissionProvider,
    settlementService, resultAttestor, deathAuthority: resolvedDeathAuthority,
    lootCustodyAuthority: resolvedLootCustodyAuthority,
    lossAuthority: resolvedLossAuthority,
    securityConsequenceAuthority: resolvedSecurityConsequenceAuthority,
    tls,
  });

  const resolvedBetaSystems = betaSystems ?? (mode === 'local-listen-server'
    && typeof store?.runBetaRead === 'function'
    && typeof store?.runBetaTransaction === 'function'
    ? createLocalBetaSystems({ store, gameplayCatalog })
    : null);

  function requireBetaSystems() {
    if (!resolvedBetaSystems) {
      throw new ApiError(503, 'BETA_SYSTEMS_UNAVAILABLE', 'Live-service beta subsystems are not configured.', true);
    }
    return resolvedBetaSystems;
  }

  function requireAccountPrincipal(request, allowedKinds = ['local_player', 'game_player']) {
    const { principal } = principalFor(request, authenticator);
    requirePrincipalKind(principal, allowedKinds, mode);
    if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
      throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
    }
    return principal;
  }

  function sendBetaResult(response, result, correlationId, statusOnSuccess = 200) {
    if (result?.ok !== true) {
      const code = result?.code ?? 'BETA_SYSTEMS_UNAVAILABLE';
      const status = statusFor(code);
      throw new ApiError(status, code, 'The live-service operation could not be completed.', status >= 500);
    }
    send(response, statusOnSuccess, result, correlationId);
  }

  const handler = async (request, response) => {
    const suppliedId = request.headers['x-correlation-id'];
    const correlationId = typeof suppliedId === 'string' && ID.test(suppliedId) ? suppliedId : randomUUID();
    try {
      const url = new URL(request.url, 'http://localhost');
      if (request.method === 'GET' && url.pathname === '/v1/health/ready') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server'], mode);
        const capabilities = {
          loadout: mode === 'local-listen-server' && typeof store?.getProfile === 'function',
          gameplay_catalog: Boolean(gameplayCatalog?.document),
          mission_provider_views: typeof missionProvider?.getProviderViews === 'function',
          mission_acceptance: mode === 'local-listen-server'
            && isLocalMissionProviderForStore(missionProvider, store)
            && !deathAuthority && !securityConsequenceAuthority,
          raid_admission: typeof admissionProvider?.admit === 'function',
          npc_death_authority: typeof resolvedDeathAuthority?.recordDeath === 'function',
          npc_loot_custody: typeof resolvedLootCustodyAuthority?.getCorpseCustody === 'function',
          npc_loot_claims: typeof resolvedLootCustodyAuthority?.claimNpcCorpseItem === 'function',
          static_world_loot: typeof resolvedLootCustodyAuthority?.openWorldLootSource === 'function'
            && typeof resolvedLootCustodyAuthority?.getWorldLootCustody === 'function'
            && typeof resolvedLootCustodyAuthority?.claimWorldLootItem === 'function',
          loot_claim_recovery: typeof resolvedLootCustodyAuthority?.getLootOperation === 'function'
            && typeof resolvedLootCustodyAuthority?.getLootOperationForParticipant === 'function'
            && typeof resolvedLootCustodyAuthority?.prepareLootOperation === 'function'
            && typeof resolvedLootCustodyAuthority?.getLootOperationsForParticipant === 'function'
            && typeof resolvedLootCustodyAuthority?.markLootOperationReconciled === 'function'
            && typeof resolvedLootCustodyAuthority?.getCurrentRaidInventory === 'function',
          security_probation: typeof resolvedSecurityConsequenceAuthority?.getSecurityProbation === 'function'
            && typeof resolvedSecurityConsequenceAuthority?.getSecurityIncidents === 'function',
          raid_loss_settlement: typeof resolvedLossAuthority?.recordRaidLoss === 'function',
          extraction_settlement: mode === 'local-listen-server'
            ? typeof store?.settleExtraction === 'function'
            : typeof settlementService?.settleExtractedRaid === 'function',
          beta_systems: Boolean(resolvedBetaSystems),
          economy: Boolean(resolvedBetaSystems),
          marketplace: Boolean(resolvedBetaSystems),
          hideout: Boolean(resolvedBetaSystems),
          crafting: Boolean(resolvedBetaSystems),
          insurance: Boolean(resolvedBetaSystems),
          factions: Boolean(resolvedBetaSystems),
          quests: Boolean(resolvedBetaSystems),
          matchmaking: Boolean(resolvedBetaSystems),
          social: Boolean(resolvedBetaSystems),
          voice: Boolean(resolvedBetaSystems),
          world_catalog: Boolean(resolvedBetaSystems),
          telemetry: Boolean(resolvedBetaSystems),
        };
        send(response, 200, { ok: true, mode, beta_systems: Boolean(resolvedBetaSystems), capabilities }, correlationId);
        return;
      }

      const missionAcceptanceMatch = /^\/v1\/missions\/([A-Za-z0-9_.:-]{1,128})\/accept$/.exec(url.pathname);
      if (request.method === 'POST' && missionAcceptanceMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        if (!missionProvider?.acceptMission) {
          throw new ApiError(503, 'MISSION_PROVIDER_UNAVAILABLE', 'Mission acceptance is not configured.', true);
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version', 'idempotency_key', 'expected_account_id'])
          || body.schema_version !== 1
          || typeof body.idempotency_key !== 'string' || !ID.test(body.idempotency_key)
          || typeof body.expected_account_id !== 'string' || !ID.test(body.expected_account_id)) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Mission acceptance requires schema_version, idempotency_key, and expected_account_id.');
        }
        if (body.expected_account_id !== principal.accountId) {
          throw new ApiError(409, 'ACCOUNT_IDENTITY_MISMATCH',
            'Authenticated account changed since mission views were loaded; reload mission views before accepting.');
        }
        if (mode !== 'local-listen-server' || deathAuthority || securityConsequenceAuthority
          || !isLocalMissionProviderForStore(missionProvider, store)) {
          throw new ApiError(503, 'MISSION_ACCEPTANCE_ATOMIC_GATE_UNAVAILABLE',
            'Mission acceptance requires an authority that atomically enforces security probation.', true);
        }
        let result;
        try {
          result = store.acceptMissionWithSecurityGate(principal.accountId, () => missionProvider.acceptMission({
            missionId: missionAcceptanceMatch[1],
            idempotencyKey: body.idempotency_key,
            principal,
          }));
        } catch {
          throw new ApiError(503, 'MISSION_ACCEPTANCE_ATOMIC_GATE_UNAVAILABLE',
            'Mission acceptance could not be serialized with security consequences.', true);
        }
        if (result?.ok !== true) {
          const code = result?.code ?? 'MISSION_PROGRESS_UNAVAILABLE';
          throw new ApiError(statusFor(code), code, 'Mission acceptance could not be completed.', statusFor(code) >= 500);
        }
        send(response, 200, {
          ...result,
          ok: true,
          account_id: principal.accountId,
          mission_id: missionAcceptanceMatch[1],
        }, correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/ammo/pending-effects') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server' || typeof store?.getPendingShotEffects !== 'function') {
          throw new ApiError(503, 'AMMO_AUTHORITY_UNAVAILABLE', 'No local ammo authority is configured.', true);
        }
        const after = url.searchParams.get('after');
        if ([...url.searchParams.keys()].some((key) => key !== 'after')
          || url.searchParams.getAll('after').length > 1 || (after !== null && !ITEM_INSTANCE_ID.test(after))) {
          throw new ApiError(400, 'INVALID_REQUEST', 'The pending-effect cursor is invalid.');
        }
        const result = store.getPendingShotEffects({ principal, after });
        if (result?.ok !== true) {
          const status = statusFor(result?.code);
          throw new ApiError(status, result?.code ?? 'AMMO_AUTHORITY_UNAVAILABLE',
            'Pending shot effects could not be read.', status >= 500);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const combatRecoveryMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/ammo-operations\/([0-9a-f]{32})\/combat-recovery$/.exec(url.pathname);
      if (request.method === 'GET' && combatRecoveryMatch) {
        const { principal, credential } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server' || !['127.0.0.1', '::1', '::ffff:127.0.0.1'].includes(request.socket.remoteAddress)
          || typeof combatLedger?.isOwnerSession !== 'function'
          || typeof combatLedger?.getRecoveryRecord !== 'function'
          || typeof combatRecoveryAnchor?.verifyRecovery !== 'function') {
          throw new ApiError(503, 'COMBAT_RECOVERY_UNAVAILABLE', 'Combat recovery authority is unavailable.', true);
        }
        const raidInstanceId = url.searchParams.get('raid_instance_id');
        if (!ITEM_INSTANCE_ID.test(combatRecoveryMatch[3]) || !ITEM_INSTANCE_ID.test(raidInstanceId ?? '')
          || url.searchParams.getAll('raid_instance_id').length !== 1
          || [...url.searchParams.keys()].some((key) => key !== 'raid_instance_id')) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Exactly one raid_instance_id is required.');
        }
        if (!combatLedger.isOwnerSession(credential)) throw new ApiError(403, 'FORBIDDEN', 'Combat owner does not match.');
        const first = combatLedger.getRecoveryRecord({ operationId: combatRecoveryMatch[3] });
        const binding = first.recovery?.binding;
        if (!first.ok || binding?.raid_id !== combatRecoveryMatch[1] || binding.raid_instance_id !== raidInstanceId
          || binding.participant_id !== combatRecoveryMatch[2] || binding.account_id !== principal.accountId
          || binding.character_id !== principal.characterId) {
          throw new ApiError(404, 'NOT_FOUND', 'Combat recovery record was not found.');
        }
        let anchor;
        try {
          anchor = await combatRecoveryAnchor.verifyRecovery({
            raid_instance_id: raidInstanceId, operation_id: binding.operation_id, effect_id: binding.effect_id,
            recovery_digest: first.recovery_digest, lease_epoch: first.lease_epoch,
          });
        } catch (error) {
          reportShotCompletionError(error, correlationId);
          throw new ApiError(503, 'COMBAT_RECOVERY_UNAVAILABLE', 'Combat recovery anchor failed.', true);
        }
        const anchorKeys = ['schema_version', 'raid_instance_id', 'operation_id', 'effect_id',
          'recovery_digest', 'lease_epoch', 'high_water_revision'];
        if (!exactKeys(anchor, anchorKeys) || anchor.schema_version !== 1
          || anchor.raid_instance_id !== raidInstanceId || anchor.operation_id !== binding.operation_id
          || anchor.effect_id !== binding.effect_id || anchor.recovery_digest !== first.recovery_digest
          || anchor.lease_epoch !== first.lease_epoch
          || !Number.isSafeInteger(anchor.high_water_revision) || anchor.high_water_revision < 1) {
          throw new ApiError(503, 'COMBAT_RECOVERY_UNAVAILABLE', 'Combat recovery high-water proof is unavailable.', true);
        }
        if (!combatLedger.isOwnerSession(credential)) throw new ApiError(403, 'FORBIDDEN', 'Combat owner does not match.');
        const current = combatLedger.getRecoveryRecord({ operationId: binding.operation_id });
        if (!current.ok || current.lease_epoch !== first.lease_epoch || current.recovery_digest !== first.recovery_digest) {
          throw new ApiError(503, 'COMBAT_RECOVERY_UNAVAILABLE', 'Combat recovery changed during verification.', true);
        }
        send(response, 200, { ...current, high_water_revision: anchor.high_water_revision }, correlationId);
        return;
      }

      const effectCompletionMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/ammo-operations\/([0-9a-f]{32})\/effect-completion$/.exec(url.pathname);
      if (request.method === 'POST' && effectCompletionMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server' || typeof store?.completeShotEffect !== 'function') {
          throw new ApiError(503, 'COMBAT_RECEIVER_UNAVAILABLE', 'No local combat authority is configured.', true);
        }
        const body = await readJson(request);
        if (body?.participant_id !== effectCompletionMatch[2] || body?.operation_id !== effectCompletionMatch[3]) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Shot completion does not match the path.');
        }
        try {
          normalizeShotCompletionRequest(body);
        } catch (error) {
          if (error instanceof TypeError) throw new ApiError(400, 'INVALID_REQUEST', 'Shot completion is invalid.');
          throw error;
        }
        let result;
        try {
          result = await store.completeShotEffect({ principal, raidId: effectCompletionMatch[1], request: body });
        } catch (error) {
          reportShotCompletionError(error, correlationId);
          if (error?.code === 'LOCAL_LEASE_FENCED') throw error;
          throw new ApiError(500, 'SHOT_COMPLETION_FAILED', 'Shot completion failed unexpectedly.', true);
        }
        if (result?.ok !== true) {
          const status = statusFor(result?.code);
          throw new ApiError(status, result?.code ?? 'COMBAT_RECEIVER_UNAVAILABLE',
            'Shot effect was not verified.', status >= 500);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const ammoAckMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/ammo-operations\/([0-9a-f]{32})\/projection-ack$/.exec(url.pathname);
      if (request.method === 'POST' && ammoAckMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server') {
          throw new ApiError(503, 'AMMO_AUTHORITY_UNAVAILABLE', 'No dedicated ammo authority is configured.', true);
        }
        const body = await readJson(request);
        if (body?.participant_id !== ammoAckMatch[2] || body?.operation_id !== ammoAckMatch[3]) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Projection acknowledgement does not match the path.');
        }
        let result;
        try {
          result = store.acknowledgeAmmoProjection({ principal, raidId: ammoAckMatch[1], request: body });
        } catch (error) {
          if (error instanceof TypeError) throw new ApiError(400, 'INVALID_REQUEST', 'Projection acknowledgement is invalid.');
          throw error;
        }
        if (result?.ok !== true) {
          const status = statusFor(result?.code);
          throw new ApiError(status, result?.code ?? 'AMMO_AUTHORITY_UNAVAILABLE',
            'Ammo projection was not acknowledged.', status >= 500);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const ammoMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/(ammo-snapshot|ammo-operations)(?:\/([0-9a-f]{32}))?$/.exec(url.pathname);
      if (ammoMatch && ['GET', 'POST'].includes(request.method)) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server') {
          throw new ApiError(503, 'AMMO_AUTHORITY_UNAVAILABLE', 'No dedicated ammo authority is configured.', true);
        }
        const [, raidId, participantId, resource, operationId] = ammoMatch;
        let result;
        if (request.method === 'POST' && resource === 'ammo-operations' && !operationId) {
          const body = await readJson(request);
          if (body?.participant_id !== participantId) {
            throw new ApiError(400, 'INVALID_REQUEST', 'Participant does not match the ammo operation path.');
          }
          try {
            result = store.submitAmmoOperation({ principal, raidId, request: body });
          } catch (error) {
            if (error instanceof TypeError) throw new ApiError(400, 'INVALID_REQUEST', 'Ammo operation is invalid.');
            throw error;
          }
        } else if (request.method === 'GET') {
          const raidInstanceId = url.searchParams.get('raid_instance_id');
          if (!ITEM_INSTANCE_ID.test(raidInstanceId ?? '') || [...url.searchParams.keys()].some((key) => key !== 'raid_instance_id')
            || url.searchParams.getAll('raid_instance_id').length !== 1) {
            throw new ApiError(400, 'INVALID_REQUEST', 'Exactly one raid_instance_id is required.');
          }
          if (resource === 'ammo-snapshot' && !operationId) {
            result = store.getFencedAmmoSnapshot({ principal, raidId, raidInstanceId, participantId });
          } else if (resource === 'ammo-operations') {
            result = store.getAmmoOperations({ principal, raidId, raidInstanceId, participantId, operationId: operationId ?? null });
          } else {
            throw new ApiError(404, 'NOT_FOUND', 'No service endpoint matches this request.');
          }
        } else {
          throw new ApiError(404, 'NOT_FOUND', 'No service endpoint matches this request.');
        }
        if (result?.ok !== true) {
          const status = statusFor(result?.code);
          throw new ApiError(status, result?.code ?? 'AMMO_AUTHORITY_UNAVAILABLE',
            'Ammo authority could not complete the request.', status >= 500);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const currentInventoryMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/inventory$/.exec(url.pathname);
      if (request.method === 'GET' && currentInventoryMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        let result;
        try {
          result = await resolvedLootCustodyAuthority.getCurrentRaidInventory({
            raidId: currentInventoryMatch[1],
            principal,
          });
        } catch {
          throw new ApiError(503, 'CURRENT_RAID_INVENTORY_UNAVAILABLE',
            'Current carried inventory could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'Current carried inventory was not available.', status >= 500);
        }
        send(response, 200, validateCurrentRaidInventory(result, currentInventoryMatch[1]), correlationId);
        return;
      }

      const participantLootOperationsMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/loot-operations$/.exec(url.pathname);
      if (participantLootOperationsMatch && ['GET', 'POST'].includes(request.method)) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const [raidId, participantId] = [participantLootOperationsMatch[1], participantLootOperationsMatch[2]];
        let result;
        let expectedOperationId = null;
        if (request.method === 'POST') {
          const body = await readJson(request);
          const requestKeys = [
            'schema_version', 'operation_id', 'participant_id', 'expected_revision',
            'source_container_id', 'destination_container_id', 'item',
          ];
          if (!exactKeys(body, ['schema_version', 'source_kind', 'custody_id', 'request'])
            || body.schema_version !== 1
            || !['NpcEquipment', 'WorldLoot'].includes(body.source_kind)
            || !ITEM_INSTANCE_ID.test(body.custody_id ?? '')
            || !exactKeys(body.request, requestKeys)
            || body.request.schema_version !== 1
            || !ITEM_INSTANCE_ID.test(body.request.operation_id ?? '')
            || body.request.participant_id !== participantId
            || !Number.isSafeInteger(body.request.expected_revision) || body.request.expected_revision < 1
            || !ITEM_INSTANCE_ID.test(body.request.source_container_id ?? '')
            || !ITEM_INSTANCE_ID.test(body.request.destination_container_id ?? '')
            || !isRecord(body.request.item)
            || !ITEM_INSTANCE_ID.test(body.request.item.provenance?.raidInstanceId ?? '')
            || !validNpcEquipmentItem(body.request.item, body.request.item.provenance.raidInstanceId, {
              operationId: body.request.operation_id,
              allowedSources: [body.source_kind],
            })) {
            throw new ApiError(400, 'INVALID_REQUEST',
              'Loot-operation registration requires an exact claim payload and admitted participant.');
          }
          expectedOperationId = body.request.operation_id;
          try {
            result = await resolvedLootCustodyAuthority.prepareLootOperation({
              raidId,
              participantId,
              sourceKind: body.source_kind,
              custodyId: body.custody_id,
              request: body.request,
              principal,
            });
          } catch {
            throw new ApiError(503, 'LOOT_OPERATION_REGISTRATION_UNAVAILABLE',
              'Loot-operation intent could not be durably registered.', true);
          }
        } else {
          try {
            result = await resolvedLootCustodyAuthority.getLootOperationsForParticipant({
              raidId,
              participantId,
              principal,
            });
          } catch {
            throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_UNAVAILABLE',
              'Participant loot-operation outbox could not be read.', true);
          }
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code,
            'Participant loot-operation outbox request was not completed.', status >= 500);
        }
        if (request.method === 'POST') {
          if (result.raid_id !== undefined
            && (result.raid_id !== raidId || result.participant_id !== participantId)) {
            throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
              'Loot-operation registration returned a different participant binding.', true);
          }
          const operation = result.operation;
          if (!operation || operation.request?.operation_id !== expectedOperationId) {
            throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
              'Loot-operation registration did not return the requested operation.', true);
          }
          result = {
            ok: true,
            raid_id: raidId,
            raid_instance_id: result.raid_instance_id,
            participant_id: participantId,
            operations: [operation],
          };
        }
        send(response, 200, validateLootOperationEnvelope(result, raidId, participantId), correlationId);
        return;
      }

      const reconciledLootOperationMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/loot-operations\/([0-9a-f]{32})\/reconciled$/.exec(url.pathname);
      if (request.method === 'POST' && reconciledLootOperationMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version']) || body.schema_version !== 1) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Reconciled loot operation requires schema_version:1.');
        }
        let result;
        try {
          result = await resolvedLootCustodyAuthority.markLootOperationReconciled({
            raidId: reconciledLootOperationMatch[1],
            participantId: reconciledLootOperationMatch[2],
            operationId: reconciledLootOperationMatch[3],
            principal,
          });
        } catch {
          throw new ApiError(503, 'LOOT_OPERATION_RECONCILIATION_UNAVAILABLE',
            'Loot-operation reconciliation could not be recorded.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code,
            'Loot-operation reconciliation was not accepted.', status >= 500);
        }
        if (result.raid_id !== reconciledLootOperationMatch[1]
          || result.participant_id !== reconciledLootOperationMatch[2]) {
          throw new ApiError(503, 'LOOT_OPERATION_OUTBOX_INVALID',
            'Loot-operation reconciliation returned a different participant binding.', true);
        }
        send(response, 200, validateLootOperationEnvelope({
          ok: true,
          raid_id: result.raid_id,
          raid_instance_id: result.raid_instance_id,
          participant_id: result.participant_id,
          operations: [result.operation],
        }, reconciledLootOperationMatch[1], reconciledLootOperationMatch[2]), correlationId);
        return;
      }

      const participantLootOperationMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/participants\/([A-Za-z0-9_.:-]{1,128})\/loot-operations\/([0-9a-f]{32})$/.exec(url.pathname);
      if (request.method === 'GET' && participantLootOperationMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        let result;
        try {
          result = await resolvedLootCustodyAuthority.getLootOperationForParticipant({
            raidId: participantLootOperationMatch[1],
            participantId: participantLootOperationMatch[2],
            operationId: participantLootOperationMatch[3],
            principal,
          });
        } catch {
          throw new ApiError(503, 'LOOT_OPERATION_STATUS_UNAVAILABLE',
            'Participant loot-operation recovery status could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'Participant loot-operation status is not available.', status >= 500);
        }
        const status = validateLootOperationStatus(
          result,
          participantLootOperationMatch[1],
          participantLootOperationMatch[3],
        );
        if (status.status === 'Committed'
          && status.participant_id !== participantLootOperationMatch[2]) {
          throw new ApiError(503, 'LOOT_OPERATION_STATUS_INVALID',
            'Loot-operation authority returned a receipt for a different participant.', true);
        }
        send(response, 200, status, correlationId);
        return;
      }

      const lootOperationMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/loot-operations\/([0-9a-f]{32})$/.exec(url.pathname);
      if (request.method === 'GET' && lootOperationMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        let result;
        try {
          result = await resolvedLootCustodyAuthority.getLootOperation({
            raidId: lootOperationMatch[1],
            operationId: lootOperationMatch[2],
            principal,
          });
        } catch {
          throw new ApiError(503, 'LOOT_OPERATION_STATUS_UNAVAILABLE',
            'Loot-operation recovery status could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'Loot-operation status is not available.', status >= 500);
        }
        send(response,
          200,
          validateLootOperationStatus(result, lootOperationMatch[1], lootOperationMatch[2]),
          correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/catalog/raids') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        if (!gameplayCatalog?.document || !(gameplayCatalog.raidConfigs instanceof Map)) {
          throw new ApiError(503, 'GAMEPLAY_CATALOG_UNAVAILABLE', 'The validated gameplay catalog is not configured.', true);
        }
        const sourceMaps = Array.isArray(gameplayCatalog.raidMaps) && gameplayCatalog.raidMaps.length > 0
          ? gameplayCatalog.raidMaps
          : (gameplayCatalog.document.missions ?? []).map((entry) => ({
            map_id: entry?.map_id,
            display_name: entry?.title,
            tier: 'Beginning',
            recommended_level: 1,
            size_km: 1.5,
            stories: 3,
            boss_count: 1,
          }));
        if (!Array.isArray(sourceMaps) || sourceMaps.length === 0
          || new Set(sourceMaps.map((entry) => entry?.map_id)).size !== sourceMaps.length
          || sourceMaps.some((entry) => !ID.test(entry?.map_id ?? '') || !gameplayCatalog.raidConfigs.has(entry.map_id)
            || typeof entry.display_name !== 'string' || !entry.display_name.trim() || entry.display_name.length > 256)) {
          throw new ApiError(503, 'GAMEPLAY_CATALOG_UNAVAILABLE', 'The validated raid catalog is incomplete.', true);
        }
        send(response, 200, {
          ok: true, account_id: principal.accountId,
          catalog_id: gameplayCatalog.catalogId, catalog_version: gameplayCatalog.catalogVersion,
          total_maps: sourceMaps.length,
          maps: sourceMaps.map((entry) => ({
            map_id: entry.map_id,
            display_name: entry.display_name,
            tier: entry.tier,
            recommended_level: entry.recommended_level,
            size_km: entry.size_km,
            stories: entry.stories,
            boss_count: entry.boss_count,
          })),
        }, correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/catalog/gameplay') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        if (!gameplayCatalog?.document) {
          throw new ApiError(503, 'GAMEPLAY_CATALOG_UNAVAILABLE',
            'The validated gameplay catalog is not configured.', true);
        }
        const document = gameplayCatalog.document;
        if (!iconsLoaded) {
          iconProjection = loadIconProjection(gameplayCatalog, iconManifestPath);
          iconsLoaded = true;
        }
        send(response, 200, {
          ok: true,
          account_id: principal.accountId,
          catalog_id: document.catalog_id,
          catalog_version: document.catalog_version,
          icon_manifest_id: iconProjection?.id ?? null,
          icon_manifest_version: iconProjection?.version ?? null,
          selected_weapon_slot_id: document.selected_weapon_slot_id,
          stash_capacity_slots: document.stash_capacity_slots,
          items: document.items.map((item) => ({
            definition_id: item.definition_id,
            display_name: item.display_name,
            description: item.description,
            category: item.category,
            max_stack_quantity: item.max_stack_quantity,
            equipment_slot_id: item.equipment_slot_id ?? null,
            icon_key: iconProjection?.keys.get(item.definition_id) ?? null,
            weapon: item.weapon,
          })),
          equipment_slots: document.equipment_slots,
        }, correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/profile/loadout') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        const profileStore = store ?? profileProvider;
        if (!profileStore?.getProfile) {
          throw new ApiError(503, 'PROFILE_PROVIDER_UNAVAILABLE', 'A durable profile store is not configured.', true);
        }
        const profile = validateProfile(
          await profileStore.getProfile(principal.accountId, principal),
          principal.accountId,
        );
        let securityProbation = null;
        if (typeof resolvedSecurityConsequenceAuthority?.getSecurityProbation === 'function') {
          try {
            securityProbation = validateSecurityProbation(
              await resolvedSecurityConsequenceAuthority.getSecurityProbation({
                accountId: principal.accountId,
                principal,
              }),
            );
          } catch (error) {
            if (error instanceof ApiError) throw error;
            throw new ApiError(503, 'SECURITY_INCIDENTS_UNAVAILABLE',
              'Security-probation state could not be loaded for profile view.', true);
          }
        }
        send(response, 200, {
          ok: true,
          ...profile,
          ...(securityProbation ? { security_probation: securityProbation } : {}),
        }, correlationId);
        return;
      }

      if (request.method === 'PUT' && url.pathname === '/v1/profile/loadout') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        const profileStore = store ?? profileProvider;
        if (!profileStore?.saveLoadout) {
          throw new ApiError(503, 'PROFILE_PROVIDER_UNAVAILABLE', 'A durable profile store is not configured.', true);
        }
        const currentProfile = validateProfile(
          await profileStore.getProfile(principal.accountId, principal),
          principal.accountId,
        );
        const supportedSlotDefinitions = new Map(currentProfile.supported_slots.map((slot) => [
          slot.slot_id,
          new Set(slot.allowed_definition_ids),
        ]));
        const supportedSlots = new Set(supportedSlotDefinitions.keys());
        const requestBody = await readJson(request);
        const requestFields = currentProfile.catalog_version
          ? ['expected_revision', 'slots', 'expected_account_id', 'expected_catalog_version']
          : ['expected_revision', 'slots', 'expected_account_id'];
        if (!exactKeys(requestBody, requestFields)
          || typeof requestBody.expected_account_id !== 'string'
          || !ID.test(requestBody.expected_account_id)) {
          throw new ApiError(400, 'INVALID_REQUEST',
            'Loadout update requires the expected profile revision, account identity, and current catalog version.');
        }
        if (requestBody.expected_account_id !== principal.accountId) {
          throw new ApiError(409, 'ACCOUNT_IDENTITY_MISMATCH',
            'Authenticated account changed since the profile was loaded; reload before saving the loadout.');
        }
        if (currentProfile.catalog_version
          && requestBody.expected_catalog_version !== currentProfile.catalog_version) {
          throw new ApiError(409, 'CATALOG_VERSION_CONFLICT',
            'Gameplay catalog changed since the profile was loaded; reload before saving the loadout.');
        }
        const body = parseSlotsRequest({
          expected_revision: requestBody.expected_revision,
          slots: requestBody.slots,
        }, supportedSlots);
        const currentItems = new Map([
          ...currentProfile.stash,
          ...currentProfile.loadout_items,
        ].map((item) => [item.instance_id, item]));
        for (const slot of body.slots) {
          const item = currentItems.get(slot.instance_id);
          const allowed = supportedSlotDefinitions.get(slot.slot_id);
          if (item && allowed.size > 0 && !allowed.has(item.definition_id)) {
            throw new ApiError(409, 'UNSUPPORTED_LOADOUT_ITEM', 'This item definition is not approved for the selected slot.');
          }
        }
        const result = await profileStore.saveLoadout(
          principal.accountId,
          body.expected_revision,
          body.slots,
          principal,
        );
        if (!result.ok) throw new ApiError(409, result.code, 'Loadout update was rejected.');
        const { ok: _ok, ...profileProjection } = result;
        const savedProfile = validateProfile(profileProjection, principal.accountId);
        send(response, 200, { ok: true, ...savedProfile }, correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/missions/provider-views') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        if (!missionProvider?.getProviderViews) {
          throw new ApiError(503, 'MISSION_PROVIDER_UNAVAILABLE', 'No mission provider is configured.', true);
        }
        if (typeof resolvedSecurityConsequenceAuthority?.getSecurityProbation !== 'function') {
          throw new ApiError(503, 'SECURITY_INCIDENTS_UNAVAILABLE',
            'No authoritative security-probation state is configured for mission gating.', true);
        }
        const views = validateProviderViews(await missionProvider.getProviderViews({
          accountId: principal.accountId,
          principal,
        }));
        let probation;
        try {
          probation = validateSecurityProbation(await resolvedSecurityConsequenceAuthority.getSecurityProbation({
            accountId: principal.accountId,
            principal,
          }));
        } catch (error) {
          if (error instanceof ApiError) throw error;
          throw new ApiError(503, 'SECURITY_INCIDENTS_UNAVAILABLE',
            'Security-probation state could not be loaded for mission gating.', true);
        }
        const gatedViews = probation.status === 'ACTIVE'
          ? {
            ...views,
            missions: views.missions.map((mission) => ({
              ...mission,
              available: false,
              unavailable_reason: 'SECURITY_PROBATION_ACTIVE',
            })),
          }
          : views;
        send(response, 200, {
          ...gatedViews,
          ok: true,
          account_id: principal.accountId,
          security_probation: probation,
        }, correlationId);
        return;
      }

      if (request.method === 'GET' && url.pathname === '/v1/profile/security-incidents') {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_player', 'game_player'], mode);
        if (typeof principal.accountId !== 'string' || !ID.test(principal.accountId)) {
          throw new ApiError(401, 'PRINCIPAL_ACCOUNT_MISSING', 'Authenticated account identity is unavailable.');
        }
        if (typeof resolvedSecurityConsequenceAuthority?.getSecurityIncidents !== 'function'
          || typeof resolvedSecurityConsequenceAuthority?.getSecurityProbation !== 'function') {
          throw new ApiError(503, 'SECURITY_INCIDENTS_UNAVAILABLE',
            'No durable security consequence provider is configured.', true);
        }
        let incidents;
        let probation;
        try {
          [incidents, probation] = await Promise.all([
            resolvedSecurityConsequenceAuthority.getSecurityIncidents({
              accountId: principal.accountId,
              principal,
            }),
            resolvedSecurityConsequenceAuthority.getSecurityProbation({
              accountId: principal.accountId,
              principal,
            }),
          ]);
        } catch {
          throw new ApiError(503, 'SECURITY_INCIDENTS_UNAVAILABLE',
            'Security consequence profile could not be loaded.', true);
        }
        if (!Array.isArray(incidents)) {
          throw new ApiError(503, 'SECURITY_INCIDENTS_INVALID',
            'Security incident authority returned an invalid response.', true);
        }
        send(response, 200, {
          ok: true,
          account_id: principal.accountId,
          incidents,
          probation: validateSecurityProbation(probation),
        }, correlationId);
        return;
      }

      const admissionMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/admission$/.exec(url.pathname);
      if (request.method === 'POST' && admissionMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version', 'idempotency_key']) || body.schema_version !== 1
          || typeof body.idempotency_key !== 'string' || !ID.test(body.idempotency_key)) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Admission request requires schema_version and idempotency_key.');
        }
        if (mode === 'local-listen-server') {
          const prior = store.getAdmissionByIdempotency(principal.accountId, body.idempotency_key);
          if (prior?.ok === false) {
            const status = statusFor(prior.code);
            throw new ApiError(status, prior.code, 'Admission recovery is not available.', status >= 500);
          }
          if (prior) {
            if (prior.raid_id !== admissionMatch[1] || prior.character_id !== principal.characterId) {
              throw new ApiError(409, 'ADMISSION_IDEMPOTENCY_CONFLICT', 'Admission key is already bound to another request.');
            }
            send(response, 200, { ok: true, replayed: true, ...prior }, correlationId);
            return;
          }
        }
        if (!admissionProvider?.admit) {
          throw new ApiError(503, 'ADMISSION_PROVIDER_UNAVAILABLE', 'No trusted admission provider is configured.', true);
        }
        let rawBinding;
        try {
          rawBinding = await admissionProvider.admit({
            raidId: admissionMatch[1],
            principal,
            idempotencyKey: body.idempotency_key,
          });
        } catch (error) {
          throw new ApiError(503, error?.code ?? 'ADMISSION_PROVIDER_UNAVAILABLE',
            'Trusted admission could not be determined.', true);
        }
        if (rawBinding?.ok === false) {
          throw new ApiError(statusFor(rawBinding.code), rawBinding.code, 'Admission provider rejected the request.');
        }
        const binding = validateAdmissionBinding(rawBinding, admissionMatch[1], principal, gameplayCatalog);
        if (binding.idempotency_key !== body.idempotency_key) {
          throw new ApiError(502, 'INVALID_ADMISSION_RESPONSE', 'Admission provider did not bind the requested idempotency key.', true);
        }
        if (mode === 'local-listen-server') {
          const result = store.recordAdmission(binding);
          if (!result.ok) {
            const status = statusFor(result.code);
            throw new ApiError(status, result.code, 'Admission could not be completed.', status >= 500);
          }
          send(response, 200, { ok: true, ...result }, correlationId);
        } else {
          send(response, 200, { ok: true, ...binding }, correlationId);
        }
        return;
      }

      const currentAdmissionMatch = /^\/v1\/raids\/active-admission$/.exec(url.pathname);
      const mapAdmissionMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/admission$/.exec(url.pathname);
      if (request.method === 'GET' && (currentAdmissionMatch || mapAdmissionMatch)) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const provider = mode === 'local-listen-server' ? store : admissionProvider;
        if (typeof provider?.getActiveAdmission !== 'function') {
          throw new ApiError(503, 'ADMISSION_PROVIDER_UNAVAILABLE',
            'Active admission recovery is not configured.', true);
        }
        let result;
        try {
          result = await provider.getActiveAdmission({
            principal,
            raidId: mapAdmissionMatch?.[1] ?? null,
          });
        } catch {
          throw new ApiError(503, 'ADMISSION_PROVIDER_UNAVAILABLE',
            'The persisted active admission could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'An active admission could not be recovered.', status >= 500);
        }
        send(response, 200, { ok: true, replayed: true, ...result }, correlationId);
        return;
      }

      const worldLootOpenMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/loot-sources\/([A-Za-z0-9_.:-]{1,128})\/open$/.exec(url.pathname);
      if (request.method === 'POST' && worldLootOpenMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version', 'idempotency_key']) || body.schema_version !== 1
          || typeof body.idempotency_key !== 'string' || !ID.test(body.idempotency_key)) {
          throw new ApiError(400, 'INVALID_REQUEST', 'World-loot opening requires schema_version and idempotency_key.');
        }
        if (!resolvedLootCustodyAuthority?.openWorldLootSource) {
          throw new ApiError(503, 'WORLD_LOOT_AUTHORITY_UNAVAILABLE',
            'No durable world-loot authority is configured.', true);
        }
        let result;
        try {
          result = await resolvedLootCustodyAuthority.openWorldLootSource({
            raidId: worldLootOpenMatch[1],
            lootId: worldLootOpenMatch[2],
            principal,
            idempotencyKey: body.idempotency_key,
          });
        } catch {
          throw new ApiError(503, 'WORLD_LOOT_CUSTODY_UNAVAILABLE',
            'Catalog-backed world loot could not be opened.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'World-loot source was not available.', status >= 500);
        }
        send(response, 200, validateWorldLootProjection(result, worldLootOpenMatch[1]), correlationId);
        return;
      }

      const worldCustodyMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/loot-custodies\/([A-Za-z0-9_.:-]{1,128})(?:\/claims)?$/.exec(url.pathname);
      const isWorldClaimRoute = worldCustodyMatch && url.pathname.endsWith('/claims');
      if (request.method === 'GET' && worldCustodyMatch && !isWorldClaimRoute) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        let result;
        try {
          result = await resolvedLootCustodyAuthority.getWorldLootCustody({
            raidId: worldCustodyMatch[1],
            custodyId: worldCustodyMatch[2],
            principal,
          });
        } catch {
          throw new ApiError(503, 'WORLD_LOOT_CUSTODY_UNAVAILABLE',
            'Durable world-loot custody could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'World-loot custody was not available.', status >= 500);
        }
        send(response, 200,
          validateWorldLootProjection(result, worldCustodyMatch[1], worldCustodyMatch[2]), correlationId);
        return;
      }

      if (request.method === 'POST' && worldCustodyMatch && isWorldClaimRoute) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        const claimFields = [
          'schema_version', 'operation_id', 'participant_id', 'expected_revision',
          'source_container_id', 'destination_container_id', 'item',
        ];
        if (!exactKeys(body, claimFields) || body.schema_version !== 1
          || !ITEM_INSTANCE_ID.test(body.operation_id ?? '')
          || typeof body.participant_id !== 'string' || !ID.test(body.participant_id)
          || !Number.isSafeInteger(body.expected_revision) || body.expected_revision < 1
          || !ITEM_INSTANCE_ID.test(body.source_container_id ?? '')
          || !ITEM_INSTANCE_ID.test(body.destination_container_id ?? '')
          || !isRecord(body.item) || !ITEM_INSTANCE_ID.test(body.item.provenance?.raidInstanceId ?? '')
          || !validNpcEquipmentItem(body.item, body.item.provenance.raidInstanceId, {
            operationId: body.operation_id,
            allowedSources: ['WorldLoot'],
          })) {
          throw new ApiError(400, 'INVALID_REQUEST', 'World-loot claim request is invalid.');
        }
        let result;
        try {
          result = await resolvedLootCustodyAuthority.claimWorldLootItem({
            raidId: worldCustodyMatch[1],
            custodyId: worldCustodyMatch[2],
            principal,
            operationId: body.operation_id,
            participantId: body.participant_id,
            expectedRevision: body.expected_revision,
            sourceContainerId: body.source_container_id,
            destinationContainerId: body.destination_container_id,
            item: body.item,
          });
        } catch {
          throw new ApiError(503, 'WORLD_LOOT_CLAIM_UNAVAILABLE',
            'Durable world-loot transfer could not be committed.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'World-loot claim was rejected.', status >= 500);
        }
        const expectedReceipt = {
          ok: true,
          status: 'Committed',
          replayed: result?.replayed,
          operation_id: body.operation_id,
          custody_id: worldCustodyMatch[2],
          source_container_id: body.source_container_id,
          destination_container_id: body.destination_container_id,
          item: body.item,
          committed_custody_revision: result?.committed_custody_revision,
        };
        if (!exactKeys(result, Object.keys(expectedReceipt))
          || result.ok !== true || result.status !== 'Committed'
          || typeof result.replayed !== 'boolean'
          || result.operation_id !== body.operation_id
          || result.custody_id !== worldCustodyMatch[2]
          || result.source_container_id !== body.source_container_id
          || result.destination_container_id !== body.destination_container_id
          || !validNpcEquipmentItem(result.item, body.item.provenance.raidInstanceId, {
            operationId: body.operation_id,
            allowedSources: ['WorldLoot'],
          })
          || !sameNpcEquipmentItems([result.item], [body.item])
          || !Number.isSafeInteger(result.committed_custody_revision)
          || result.committed_custody_revision <= body.expected_revision) {
          throw new ApiError(503, 'WORLD_LOOT_CLAIM_RECEIPT_INVALID',
            'World-loot provider did not return a matching committed transfer receipt.', true);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const corpseMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/corpses\/([A-Za-z0-9_.:-]{1,128})(?:\/claims)?$/.exec(url.pathname);
      const isClaimRoute = corpseMatch && url.pathname.endsWith('/claims');
      if (request.method === 'GET' && corpseMatch && !isClaimRoute) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        let result;
        try {
          result = await resolvedLootCustodyAuthority.getCorpseCustody({
            raidId: corpseMatch[1],
            custodyId: corpseMatch[2],
            principal,
          });
        } catch {
          throw new ApiError(503, 'CORPSE_CUSTODY_UNAVAILABLE', 'Durable corpse custody could not be read.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          throw new ApiError(statusFor(result.code), result.code, 'Corpse custody was not available.');
        }
        const projection = validateCorpseProjection(result, corpseMatch[1], corpseMatch[2]);
        send(response, 200, projection, correlationId);
        return;
      }

      if (request.method === 'POST' && corpseMatch && isClaimRoute) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        const claimFields = [
          'schema_version', 'operation_id', 'participant_id', 'expected_revision',
          'source_container_id', 'destination_container_id', 'item',
        ];
        if (!exactKeys(body, claimFields) || body.schema_version !== 1
          || !ITEM_INSTANCE_ID.test(body.operation_id ?? '')
          || typeof body.participant_id !== 'string' || !ID.test(body.participant_id)
          || !Number.isSafeInteger(body.expected_revision) || body.expected_revision < 1
          || !ITEM_INSTANCE_ID.test(body.source_container_id ?? '')
          || !ITEM_INSTANCE_ID.test(body.destination_container_id ?? '')
          || !isRecord(body.item) || !ITEM_INSTANCE_ID.test(body.item.provenance?.raidInstanceId ?? '')
          || !validNpcEquipmentItem(body.item, body.item.provenance.raidInstanceId, {
            operationId: body.operation_id,
          })) {
          throw new ApiError(400, 'INVALID_REQUEST', 'NPC loot claim request is invalid.');
        }
        let result;
        try {
          result = await resolvedLootCustodyAuthority.claimNpcCorpseItem({
            raidId: corpseMatch[1],
            custodyId: corpseMatch[2],
            principal,
            operationId: body.operation_id,
            participantId: body.participant_id,
            expectedRevision: body.expected_revision,
            sourceContainerId: body.source_container_id,
            destinationContainerId: body.destination_container_id,
            item: body.item,
          });
        } catch {
          throw new ApiError(503, 'CORPSE_CLAIM_UNAVAILABLE', 'Durable loot transfer could not be committed.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'NPC loot claim was rejected.', status >= 500);
        }
        const expectedReceipt = {
          ok: true,
          status: 'Committed',
          replayed: result?.replayed,
          operation_id: body.operation_id,
          custody_id: corpseMatch[2],
          source_container_id: body.source_container_id,
          destination_container_id: body.destination_container_id,
          item: body.item,
          committed_custody_revision: result?.committed_custody_revision,
        };
        if (!exactKeys(result, Object.keys(expectedReceipt))
          || result.ok !== true || result.status !== 'Committed'
          || typeof result.replayed !== 'boolean'
          || result.operation_id !== body.operation_id
          || result.custody_id !== corpseMatch[2]
          || result.source_container_id !== body.source_container_id
          || result.destination_container_id !== body.destination_container_id
          || !validNpcEquipmentItem(result.item, body.item.provenance.raidInstanceId, {
            operationId: body.operation_id,
          })
          || !sameNpcEquipmentItems([result.item], [body.item])
          || !Number.isSafeInteger(result.committed_custody_revision)
          || result.committed_custody_revision <= body.expected_revision) {
          throw new ApiError(503, 'CORPSE_CLAIM_RECEIPT_INVALID',
            'Loot custody provider did not return a matching committed transfer receipt.', true);
        }
        send(response, 200, result, correlationId);
        return;
      }

      const lossMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/losses$/.exec(url.pathname);
      if (request.method === 'POST' && lossMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version', 'result']) || body.schema_version !== 1
          || !validRaidLossResult(body.result)) {
          throw new ApiError(400, 'INVALID_RAID_LOSS', 'A canonical finalized non-extraction result is required.');
        }
        let result;
        try {
          result = await resolvedLossAuthority.recordRaidLoss({
            raidId: lossMatch[1],
            principal,
            result: body.result,
          });
        } catch {
          throw new ApiError(503, 'LOSS_AUTHORITY_UNAVAILABLE', 'Durable raid loss settlement could not be reached.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'Raid loss was rejected by the durable authority.', status >= 500);
        }
        const receiptKeys = [
          'ok', 'state', 'outcome', 'loss_id', 'replayed', 'account_id',
          'raid_instance_id', 'participant_id', 'lost_item_ids', 'retained_item_ids',
          'retained_inventory',
        ];
        if (!exactKeys(result, receiptKeys) || result.ok !== true
          || result.state !== 'COMMITTED' || result.outcome !== body.result.outcome
          || typeof result.loss_id !== 'string' || !ID.test(result.loss_id)
          || typeof result.replayed !== 'boolean'
          || typeof result.account_id !== 'string' || !ID.test(result.account_id)
          || (mode === 'local-listen-server' && result.account_id !== principal.accountId)
          || result.raid_instance_id !== body.result.raidInstanceId
          || result.participant_id !== body.result.participantId
          || !Array.isArray(result.lost_item_ids)
          || result.lost_item_ids.some((id) => !ITEM_INSTANCE_ID.test(id))
          || new Set(result.lost_item_ids).size !== result.lost_item_ids.length
          || !Array.isArray(result.retained_item_ids) || result.retained_item_ids.length !== 0) {
          throw new ApiError(503, 'LOSS_RECEIPT_INVALID',
            'Loss authority returned an invalid or mismatched terminal receipt.', true);
        }
        const retainedInventory = validateProfile(result.retained_inventory, result.account_id);
        send(response, 200, { ...result, retained_inventory: retainedInventory }, correlationId);
        return;
      }

      const extractionMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/extractions$/.exec(url.pathname);
      const deathMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/deaths$/.exec(url.pathname);
      if (request.method === 'POST' && deathMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        const eventFields = [
          'schema_version', 'event_id', 'raid_instance_id', 'victim',
          'instigator_player_id', 'weapon', 'damage', 'final_damage_source', 'equipment_items',
        ];
        if (!exactKeys(body, eventFields) || body.schema_version !== 1
          || typeof body.event_id !== 'string' || !ITEM_INSTANCE_ID.test(body.event_id)
          || typeof body.raid_instance_id !== 'string' || !ITEM_INSTANCE_ID.test(body.raid_instance_id)
          || !exactKeys(body.victim, ['entity_id', 'role'])
          || typeof body.victim.entity_id !== 'string' || !ITEM_INSTANCE_ID.test(body.victim.entity_id)
          || !['Combatant', 'Civilian'].includes(body.victim.role)
          || (body.instigator_player_id !== null
            && (typeof body.instigator_player_id !== 'string' || !ID.test(body.instigator_player_id)))
          || !exactKeys(body.weapon, ['instance_id', 'definition_id'])
          || typeof body.weapon.instance_id !== 'string' || !ITEM_INSTANCE_ID.test(body.weapon.instance_id)
          || typeof body.weapon.definition_id !== 'string' || !ID.test(body.weapon.definition_id)
          || typeof body.damage !== 'number' || !Number.isFinite(body.damage) || body.damage <= 0
          || typeof body.final_damage_source !== 'string'
          || !body.final_damage_source.trim() || body.final_damage_source.length > 256
          || !Array.isArray(body.equipment_items) || body.equipment_items.length > 128
          || body.equipment_items.some((item) => !validNpcEquipmentItem(item, body.raid_instance_id))
          || (body.victim.role === 'Combatant' && body.equipment_items.length === 0)
          || (body.victim.role === 'Civilian' && body.equipment_items.length !== 0)
          || new Set(body.equipment_items.map((item) => item.instanceId)).size !== body.equipment_items.length) {
          throw new ApiError(400, 'INVALID_REQUEST', 'NPC death event is invalid.');
        }
        if (mode === 'local-listen-server' && body.instigator_player_id === null) {
          throw new ApiError(400, 'INVALID_DEATH_EVENT',
            'Local NPC death consequences require an admitted player instigator.');
        }
        if (!resolvedDeathAuthority?.recordDeath) {
          const code = body.victim.role === 'Civilian'
            ? 'CIVILIAN_CONSEQUENCE_UNAVAILABLE'
            : 'CORPSE_CUSTODY_UNAVAILABLE';
          throw new ApiError(503, code, 'Durable NPC death authority is not configured.', true);
        }
        let result;
        try {
          result = await resolvedDeathAuthority.recordDeath({
            raidId: deathMatch[1],
            principal,
            event: {
              schema_version: body.schema_version,
              event_id: body.event_id,
              raid_instance_id: body.raid_instance_id,
              victim: { ...body.victim },
              instigator_player_id: body.instigator_player_id,
              weapon: { ...body.weapon },
              damage: body.damage,
              final_damage_source: body.final_damage_source,
              equipment_items: structuredClone(body.equipment_items),
            },
          });
        } catch (error) {
          const code = error?.code ?? (body.victim.role === 'Civilian'
            ? 'CIVILIAN_CONSEQUENCE_UNAVAILABLE'
            : 'CORPSE_CUSTODY_UNAVAILABLE');
          throw new ApiError(503, code, 'Durable NPC death authority could not be reached.', true);
        }
        if (result?.ok === false && typeof result.code === 'string') {
          const status = statusFor(result.code);
          throw new ApiError(status, result.code, 'NPC death event was rejected by the durable authority.', status >= 500);
        }
        if (!isRecord(result) || result.ok !== true || result.event_id !== body.event_id
          || typeof result.replayed !== 'boolean'
          || (body.victim.role === 'Civilian'
            ? typeof result.consequence_id !== 'string' || !ID.test(result.consequence_id)
            : !ITEM_INSTANCE_ID.test(result.corpse_container_id ?? '')
              || !ITEM_INSTANCE_ID.test(result.loot_custody_id ?? '')
              || !Number.isSafeInteger(result.snapshot_revision) || result.snapshot_revision < 1
              || result.claim_available !== true
              || !Array.isArray(result.items)
              || result.items.some((item) => !validNpcEquipmentItem(item, body.raid_instance_id))
              || !sameNpcEquipmentItems(result.items, body.equipment_items))) {
          throw new ApiError(503, result?.code ?? 'DEATH_AUTHORITY_UNAVAILABLE',
            'NPC death consequence or loot custody was not durably confirmed.', true);
        }
        send(response, 200, {
          ok: true,
          event_id: result.event_id,
          replayed: result.replayed,
          ...(body.victim.role === 'Civilian'
            ? { consequence_id: result.consequence_id }
            : {
              corpse_container_id: result.corpse_container_id,
              loot_custody_id: result.loot_custody_id,
              items: result.items,
              claim_available: result.claim_available,
              snapshot_revision: result.snapshot_revision,
            }),
        }, correlationId);
        return;
      }

      const extractionStatusMatch = /^\/v1\/raids\/([A-Za-z0-9_.:-]{1,128})\/extraction-status$/.exec(url.pathname);
      if (request.method === 'POST' && extractionStatusMatch) {
        const { principal } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server'], mode);
        if (mode !== 'local-listen-server') {
          throw new ApiError(503, 'SETTLEMENT_STATUS_UNAVAILABLE', 'No authoritative local settlement status is configured.', true);
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schema_version', 'result', 'snapshot']) || body.schema_version !== 1) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Extraction status request schema or fields are invalid.');
        }
        const status = store.getExtractionStatus({
          raidId: extractionStatusMatch[1], principal, result: body.result, snapshot: body.snapshot,
        });
        if (status.ok !== true) {
          throw new ApiError(statusFor(status.code), status.code, 'Extraction request does not match the committed settlement.');
        }
        send(response, 200, status, correlationId);
        return;
      }

      if (request.method === 'POST' && extractionMatch) {
        const { principal, credential } = principalFor(request, authenticator);
        requirePrincipalKind(principal, ['local_listen_server', 'dedicated_server'], mode);
        const body = await readJson(request);
        const expected = mode === 'local-listen-server'
          ? ['schema_version', 'result', 'snapshot']
          : ['schema_version', 'result', 'snapshot', 'attestation'];
        if (!exactKeys(body, expected) || body.schema_version !== 1) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Extraction request schema or fields are invalid.');
        }
        if (body.result?.outcome !== 'Extracted') {
          throw new ApiError(400, 'INVALID_REQUEST', 'Only a finalized extracted outcome can retain loot.');
        }
        if (body.result?.raidInstanceId !== body.snapshot?.raidInstanceId) {
          throw new ApiError(400, 'INVALID_REQUEST', 'Result and snapshot raid bindings differ.');
        }
        let receipt;
        if (mode === 'local-listen-server') {
          receipt = store.settleExtraction({
            raidId: extractionMatch[1],
            principal,
            result: body.result,
            snapshot: body.snapshot,
          });
        } else {
          if (!settlementService?.settleExtractedRaid) {
            throw new ApiError(503, 'SETTLEMENT_PROVIDER_UNAVAILABLE', 'No attested settlement service is configured.', true);
          }
          if (settlementService.atomicAmmoConservation !== true) {
            throw new ApiError(503, 'SETTLEMENT_CONSERVATION_UNAVAILABLE',
              'Dedicated settlement has not confirmed atomic custody and ammo conservation.', true);
          }
          const bindingAllowed = await admissionProvider.checkExtractionBinding({
            raidId: extractionMatch[1],
            raidInstanceId: body.result.raidInstanceId,
            participantId: body.result.participantId,
            principal,
          });
          if (bindingAllowed !== true) {
            throw new ApiError(403, 'RAID_BINDING_DENIED', 'The active raid binding did not authorize this extraction.');
          }
          let claims;
          try {
            claims = resultAttestor.verify(body.attestation);
          } catch {
            claims = null;
          }
          if (claims && typeof claims.then === 'function') claims = null;
          let resultDigest;
          let snapshotDigest;
          try {
            resultDigest = raidCoreResultDigest(body.result);
            snapshotDigest = raidCoreSnapshotDigest(body.snapshot);
          } catch {
            throw new ApiError(400, 'INVALID_REQUEST', 'Raid result or snapshot schema is invalid.');
          }
          if (!isRecord(claims) || claims.verified !== true
            || claims.resultDigest !== resultDigest
            || claims.raidInstanceId !== body.result.raidInstanceId
            || claims.participantId !== body.result.participantId
            || claims.outcome !== body.result.outcome
            || claims.snapshotDigest !== snapshotDigest
            || claims.snapshotVersion !== body.snapshot.snapshotVersion
            || typeof claims.sourceId !== 'string' || !ID.test(claims.sourceId)
            || typeof claims.evidenceId !== 'string' || !ID.test(claims.evidenceId)) {
            throw new ApiError(403, 'ATTESTATION_INVALID', 'Independent raid-result attestation was not accepted.');
          }
          receipt = await settlementService.settleExtractedRaid(credential, {
            raidId: extractionMatch[1],
            result: body.result,
            snapshot: body.snapshot,
            attestation: body.attestation,
          });
          if (receipt?.ok !== true || receipt.state !== 'COMMITTED'
            || typeof receipt.settlement_id !== 'string' || !ID.test(receipt.settlement_id)
            || typeof receipt.replayed !== 'boolean'
            || !Array.isArray(receipt.lost_item_ids)
            || receipt.lost_item_ids.some((id) => typeof id !== 'string' || !ID.test(id))) {
            throw new ApiError(
              statusFor(receipt?.code),
              receipt?.code ?? 'SETTLEMENT_NOT_COMMITTED',
              'Authoritative settlement did not commit.',
              receipt?.code?.endsWith('_UNAVAILABLE') === true,
            );
          }
          const settlement = settlementService.lookupSettlement(receipt.settlement_id);
          if (!settlement || typeof settlement.account_id !== 'string') {
            throw new ApiError(503, 'RETAINED_INVENTORY_UNAVAILABLE', 'The committed settlement could not be read back.', true);
          }
          const inventory = settlementService.getInventory(settlement.account_id);
          const retainedById = new Map(inventory.map((item) => [item.item_id, item]));
          const retainedItemIds = body.snapshot.items.map((item) => item.instanceId);
          const retainedItems = retainedItemIds.map((instanceId, index) => {
            const item = retainedById.get(instanceId);
            const snapshotItem = body.snapshot.items[index];
            if (!item || item.definition_id !== snapshotItem.definitionId
              || item.quantity !== snapshotItem.quantity) return null;
            return {
              instance_id: item.item_id,
              definition_id: item.definition_id,
              quantity: item.quantity,
            };
          });
          if (retainedItems.some((item) => item === null)) {
            throw new ApiError(503, 'RETAINED_INVENTORY_UNAVAILABLE', 'The committed settlement inventory does not contain every extracted item.', true);
          }
          let retainedProfile;
          try {
            retainedProfile = validateProfile(
              await profileProvider.getProfile(settlement.account_id, principal),
              settlement.account_id,
            );
          } catch {
            retainedProfile = null;
          }
          if (!retainedProfile
            || retainedItemIds.some((id) => !retainedProfile.stash.some((item) => item.instance_id === id))) {
            throw new ApiError(503, 'RETAINED_INVENTORY_UNAVAILABLE', 'The committed player profile could not be read back.', true);
          }
          receipt = {
            ok: true,
            settlement_id: receipt.settlement_id,
            replayed: receipt.replayed,
            retained_item_ids: retainedItemIds,
            lost_item_ids: receipt.lost_item_ids,
            retained_inventory: retainedProfile,
          };
        }
        if (receipt?.ok !== true) {
          const status = statusFor(receipt?.code);
          throw new ApiError(status, receipt?.code, 'Extraction was not retained.', status >= 500);
        }
        send(response, 200, receipt, correlationId);
        return;
      }

      // ---------------- AAA Beta Live-Service Routes ----------------
      const queryObj = Object.fromEntries(url.searchParams.entries());

      // Economy & Traders
      if (request.method === 'GET' && url.pathname === '/v1/economy/wallet') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getWallet(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'GET' && (url.pathname === '/v1/economy/traders' || url.pathname === '/v1/traders/catalog')) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getTraders(principal.accountId, queryObj), correlationId);
        return;
      }
      const traderCatalogMatch = /^\/v1\/traders\/([A-Za-z0-9_.:-]{1,128})\/catalog$/.exec(url.pathname);
      if (request.method === 'GET' && traderCatalogMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getTraders(principal.accountId, {
          ...queryObj,
          faction: traderCatalogMatch[1].replace(/^trader\./, ''),
        }), correlationId);
        return;
      }
      const traderBuyMatch = /^\/v1\/traders\/([A-Za-z0-9_.:-]{1,128})\/buy$/.exec(url.pathname);
      if (request.method === 'POST' && (url.pathname === '/v1/economy/buy' || traderBuyMatch)) {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        const normalizedBody = body.definition_id ? body : { ...body, definition_id: body.offer_id };
        sendBetaResult(response, requireBetaSystems().buyItem(principal.accountId, normalizedBody), correlationId);
        return;
      }
      const traderSellMatch = /^\/v1\/traders\/([A-Za-z0-9_.:-]{1,128})\/sell$/.exec(url.pathname);
      if (request.method === 'POST' && (url.pathname === '/v1/economy/sell' || traderSellMatch)) {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().sellItem(principal.accountId, body), correlationId);
        return;
      }

      // Player Marketplace
      if (request.method === 'GET' && url.pathname === '/v1/marketplace/listings') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().listMarketplaceListings(principal.accountId, queryObj), correlationId);
        return;
      }
      if (request.method === 'POST' && url.pathname === '/v1/marketplace/listings') {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().createMarketplaceListing(principal.accountId, body), correlationId, 201);
        return;
      }
      const marketPurchaseMatch = /^\/v1\/marketplace\/listings\/([A-Za-z0-9_.:-]{1,128})\/(purchase|buy)$/.exec(url.pathname);
      if (request.method === 'POST' && marketPurchaseMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().purchaseMarketplaceListing(principal.accountId, marketPurchaseMatch[1]), correlationId);
        return;
      }
      const marketCancelMatch = /^\/v1\/marketplace\/listings\/([A-Za-z0-9_.:-]{1,128})\/cancel$/.exec(url.pathname);
      if (request.method === 'POST' && marketCancelMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().cancelMarketplaceListing(principal.accountId, marketCancelMatch[1]), correlationId);
        return;
      }
      const marketListingMatch = /^\/v1\/marketplace\/listings\/([A-Za-z0-9_.:-]{1,128})$/.exec(url.pathname);
      if (request.method === 'DELETE' && marketListingMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().cancelMarketplaceListing(principal.accountId, marketListingMatch[1]), correlationId);
        return;
      }

      // Hideout & Crafting
      if (request.method === 'GET' && url.pathname === '/v1/hideout/state') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getHideoutState(principal.accountId), correlationId);
        return;
      }
      const hideoutUpgradeMatch = /^\/v1\/hideout\/stations\/([A-Za-z0-9_.:-]{1,128})\/upgrade$/.exec(url.pathname);
      if (request.method === 'POST' && hideoutUpgradeMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().upgradeHideoutStation(principal.accountId, hideoutUpgradeMatch[1]), correlationId);
        return;
      }
      if (request.method === 'GET' && url.pathname === '/v1/crafting/recipes') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getCraftingRecipes(principal.accountId, queryObj), correlationId);
        return;
      }
      const craftRecipeMatch = /^\/v1\/crafting\/recipes\/([A-Za-z0-9_.:-]{1,128})\/craft$/.exec(url.pathname);
      if (request.method === 'POST' && (url.pathname === '/v1/crafting/execute' || craftRecipeMatch)) {
        const principal = requireAccountPrincipal(request);
        const body = craftRecipeMatch ? await readOptionalJson(request) : await readJson(request);
        const payload = craftRecipeMatch ? { ...body, recipe_id: craftRecipeMatch[1] } : body;
        sendBetaResult(response, requireBetaSystems().executeCraft(principal.accountId, payload), correlationId);
        return;
      }

      // Insurance
      if (request.method === 'GET' && url.pathname === '/v1/insurance/policies') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getInsurancePolicies(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'POST' && (url.pathname === '/v1/insurance/insure' || url.pathname === '/v1/insurance/policies')) {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        const normalizedBody = Array.isArray(body.instance_ids)
          ? body
          : Array.isArray(body.item_instance_ids)
            ? { instance_ids: body.item_instance_ids }
            : typeof body.instance_id === 'string'
              ? { instance_ids: [body.instance_id] }
              : body;
        sendBetaResult(response, requireBetaSystems().insureItems(principal.accountId, normalizedBody), correlationId);
        return;
      }
      const insurancePolicyClaimMatch = /^\/v1\/insurance\/policies\/([A-Za-z0-9_.:-]{1,128})\/claim$/.exec(url.pathname);
      if (request.method === 'POST' && (url.pathname === '/v1/insurance/claim' || insurancePolicyClaimMatch)) {
        const principal = requireAccountPrincipal(request);
        const body = await readOptionalJson(request);
        const payload = insurancePolicyClaimMatch ? { policy_ids: [insurancePolicyClaimMatch[1]] } : body;
        sendBetaResult(response, requireBetaSystems().claimInsurance(principal.accountId, payload), correlationId);
        return;
      }

      // Faction Standing & Quests
      if (request.method === 'GET' && (url.pathname === '/v1/factions/standing' || url.pathname === '/v1/factions/standings')) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getFactionStanding(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'GET' && (url.pathname === '/v1/quests/catalog' || url.pathname === '/v1/quests')) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getQuestCatalog(principal.accountId, queryObj), correlationId);
        return;
      }
      const questAcceptMatch = /^\/v1\/quests\/([A-Za-z0-9_.:-]{1,128})\/accept$/.exec(url.pathname);
      if (request.method === 'POST' && questAcceptMatch) {
        const principal = requireAccountPrincipal(request);
        await readOptionalJson(request);
        sendBetaResult(response, requireBetaSystems().acceptQuest(principal.accountId, questAcceptMatch[1]), correlationId);
        return;
      }
      const questProgressMatch = /^\/v1\/quests\/([A-Za-z0-9_.:-]{1,128})\/progress$/.exec(url.pathname);
      if (request.method === 'POST' && questProgressMatch) {
        const principal = requireAccountPrincipal(request, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server']);
        const body = await readOptionalJson(request);
        sendBetaResult(response, requireBetaSystems().progressQuest(principal.accountId, questProgressMatch[1], body), correlationId);
        return;
      }
      const questClaimMatch = /^\/v1\/quests\/([A-Za-z0-9_.:-]{1,128})\/claim$/.exec(url.pathname);
      if (request.method === 'POST' && questClaimMatch) {
        const principal = requireAccountPrincipal(request);
        await readOptionalJson(request);
        sendBetaResult(response, requireBetaSystems().claimQuest(principal.accountId, questClaimMatch[1]), correlationId);
        return;
      }

      // Matchmaking & Dedicated Server Allocation
      if (request.method === 'GET' && url.pathname === '/v1/matchmaking/queue') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().listMatchmakingTickets(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'POST' && (url.pathname === '/v1/matchmaking/queue' || url.pathname === '/v1/matchmaking/tickets')) {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(
          response,
          requireBetaSystems().enqueueMatchmaking(principal.accountId, principal.characterId ?? principal.accountId, body),
          correlationId,
          201,
        );
        return;
      }
      const mmWithdrawMatch = /^\/v1\/matchmaking\/tickets\/([A-Za-z0-9_.:-]{1,128})\/withdraw$/.exec(url.pathname);
      if (request.method === 'POST' && mmWithdrawMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().cancelMatchmakingTicket(principal.accountId, mmWithdrawMatch[1]), correlationId);
        return;
      }
      const mmTicketMatch = /^\/v1\/matchmaking\/tickets\/([A-Za-z0-9_.:-]{1,128})$/.exec(url.pathname);
      if (request.method === 'GET' && mmTicketMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getMatchmakingTicket(principal.accountId, mmTicketMatch[1]), correlationId);
        return;
      }
      if (request.method === 'DELETE' && mmTicketMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().cancelMatchmakingTicket(principal.accountId, mmTicketMatch[1]), correlationId);
        return;
      }

      // Friends & Guilds (Social)
      if (request.method === 'GET' && url.pathname === '/v1/social/overview') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getSocialOverview(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'POST' && url.pathname === '/v1/social/friends') {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().addFriend(principal.accountId, body), correlationId, 201);
        return;
      }
      const socialFriendMatch = /^\/v1\/social\/friends\/([A-Za-z0-9_.:-]{1,128})$/.exec(url.pathname);
      if (request.method === 'DELETE' && socialFriendMatch) {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().removeFriend(principal.accountId, socialFriendMatch[1]), correlationId);
        return;
      }
      if (request.method === 'POST' && url.pathname === '/v1/social/guilds') {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().createGuild(principal.accountId, body), correlationId, 201);
        return;
      }
      const socialGuildMemberMatch = /^\/v1\/social\/guilds\/([A-Za-z0-9_.:-]{1,128})\/members$/.exec(url.pathname);
      if (request.method === 'POST' && socialGuildMemberMatch) {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().addGuildMember(principal.accountId, socialGuildMemberMatch[1], body), correlationId);
        return;
      }

      // Voice Channels
      if (request.method === 'GET' && url.pathname === '/v1/voice/session') {
        const principal = requireAccountPrincipal(request);
        sendBetaResult(response, requireBetaSystems().getVoiceSession(principal.accountId), correlationId);
        return;
      }
      if (request.method === 'POST' && url.pathname === '/v1/voice/channel') {
        const principal = requireAccountPrincipal(request);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().updateVoiceChannel(principal.accountId, body), correlationId);
        return;
      }

      // World Bosses, Dynamic Events & Telemetry
      if (request.method === 'GET' && url.pathname === '/v1/world/bosses') {
        requireAccountPrincipal(request, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server']);
        sendBetaResult(response, requireBetaSystems().getWorldBosses(queryObj), correlationId);
        return;
      }
      if (request.method === 'GET' && url.pathname === '/v1/world/events') {
        requireAccountPrincipal(request, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server']);
        sendBetaResult(response, requireBetaSystems().getWorldEvents(queryObj), correlationId);
        return;
      }
      if (request.method === 'POST' && url.pathname === '/v1/telemetry/events') {
        const principal = requireAccountPrincipal(request, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server']);
        const body = await readJson(request);
        sendBetaResult(response, requireBetaSystems().ingestTelemetryEvents(principal.accountId, body), correlationId, 201);
        return;
      }
      if (request.method === 'GET' && url.pathname === '/v1/telemetry/summary') {
        const principal = requireAccountPrincipal(request, mode === 'local-listen-server'
          ? ['local_player', 'local_listen_server']
          : ['game_player', 'dedicated_server']);
        sendBetaResult(response, requireBetaSystems().getTelemetrySummary(principal.accountId, queryObj), correlationId);
        return;
      }

      throw new ApiError(404, 'NOT_FOUND', 'No service endpoint matches this request.');
    } catch (error) {
      const failure = apiFailure(error, correlationId);
      if (failure.status >= 400 && typeof onHttpError === 'function') {
        try {
          onHttpError({
            status: failure.status,
            method: request.method,
            path: request.url,
            code: failure.body?.error?.code ?? 'UNKNOWN',
            message: failure.body?.error?.message ?? '',
            correlationId,
          });
        } catch {}
      }
      send(response, failure.status, failure.body, correlationId);
    }
  };

  return mode === 'dedicated-server'
    ? createHttpsServer(tls, handler)
    : createHttpServer(handler);
}

export function listenLocalGameApi(server, { host = '127.0.0.1', port } = {}) {
  if (host !== '127.0.0.1' && host !== '::1') {
    throw new TypeError('local-listen-server API must bind to loopback only');
  }
  if (!Number.isInteger(port) || port < 1 || port > 65535) throw new TypeError('a local API port is required');
  return new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, host, () => {
      server.removeListener('error', reject);
      resolve(server.address());
    });
  });
}

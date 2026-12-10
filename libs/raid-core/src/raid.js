import { SCHEMA_VERSION, RAID_RESULT_VERSION, assertSchemaVersion, assertId, assertNonNegative, deepFreeze, canonical, requireDuration, nextSequence } from './common.js';

function extractionContextValid(context) {
  return context?.raidActive === true && context?.participantActive === true && context?.inZone === true;
}

function cancelValue(state, reason) {
  return deepFreeze({ ...state, status: 'Cancelled', reason, sequence: nextSequence(state) });
}

export function createExtractionState({ raidInstanceId, participantId, endpointId, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'extraction');
  return deepFreeze({ schemaVersion, raidInstanceId: assertId(raidInstanceId, 'raidInstanceId'), participantId: assertId(participantId, 'participantId'), endpointId: assertId(endpointId, 'endpointId'), status: 'Inactive', attemptId: null, idempotencyKey: null, startedAt: null, holdStartedAt: null, completedAt: null, reason: null, sequence: 0 });
}

export function startExtraction(state, request, config) {
  assertSchemaVersion(state?.schemaVersion, 'extraction');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'extraction request');
  const holdDuration = requireDuration(config, 'holdDuration', 'extraction');
  assertId(request?.attemptId, 'attemptId');
  assertId(request?.idempotencyKey, 'idempotencyKey');
  assertNonNegative(request?.now, 'now');
  if (['Starting', 'Holding', 'Cancelled'].includes(state.status) && state.attemptId === request.attemptId && state.idempotencyKey === request.idempotencyKey) return state;
  if (state.status === 'Complete') return state;
  if (state.status !== 'Inactive') throw new Error(`Extraction cannot start from ${state.status}`);
  if (!extractionContextValid(request.context)) return deepFreeze({ ...state, status: 'Cancelled', attemptId: request.attemptId, idempotencyKey: request.idempotencyKey, startedAt: request.now, reason: 'Ineligible', sequence: nextSequence(state) });
  return deepFreeze({ ...state, status: 'Starting', attemptId: request.attemptId, idempotencyKey: request.idempotencyKey, startedAt: request.now, holdStartedAt: null, completedAt: null, reason: null, cancelIdempotencyKey: null, holdDuration, sequence: nextSequence(state) });
}

export function advanceExtraction(state, { now, context, schemaVersion = SCHEMA_VERSION }, config) {
  assertSchemaVersion(state?.schemaVersion, 'extraction');
  assertSchemaVersion(schemaVersion, 'extraction request');
  const configuredDuration = requireDuration(config, 'holdDuration', 'extraction');
  assertNonNegative(now, 'now');
  if (['Complete', 'Cancelled', 'Inactive'].includes(state.status)) return state;
  if (!extractionContextValid(context)) return cancelValue(state, 'EligibilityLost');
  const holdDuration = state.holdDuration ?? configuredDuration;
  if (state.status === 'Starting') return deepFreeze({ ...state, status: 'Holding', holdStartedAt: now, sequence: nextSequence(state) });
  if (state.status !== 'Holding') return state;
  if (now < state.holdStartedAt) throw new RangeError('now must not precede hold start');
  if (now - state.holdStartedAt < holdDuration) return state;
  return deepFreeze({ ...state, status: 'Complete', completedAt: now, reason: null, sequence: nextSequence(state) });
}

export function resetExtraction(state) {
  assertSchemaVersion(state?.schemaVersion, 'extraction');
  if (state.status !== 'Cancelled') throw new Error('Only a cancelled extraction can reset to Inactive');
  return deepFreeze({ ...state, status: 'Inactive', attemptId: null, idempotencyKey: null, startedAt: null, holdStartedAt: null, completedAt: null, reason: null, cancelIdempotencyKey: null, sequence: nextSequence(state) });
}
export function cancelExtraction(state, { reason, idempotencyKey, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(state?.schemaVersion, 'extraction');
  assertSchemaVersion(schemaVersion, 'extraction request');
  if (state.status === 'Cancelled' && state.cancelIdempotencyKey === idempotencyKey) return state;
  if (!['Starting', 'Holding'].includes(state.status)) return state;
  if (typeof reason !== 'string' || reason.length === 0) throw new TypeError('reason must be a non-empty string');
  assertId(idempotencyKey, 'idempotencyKey');
  return deepFreeze({ ...cancelValue(state, reason), cancelIdempotencyKey: idempotencyKey });
}

const RAID_TRANSITIONS = Object.freeze({ Creating: ['WaitingPlayers', 'Aborted'], WaitingPlayers: ['Active', 'Aborted'], Active: ['Paused', 'Closing'], Paused: ['Active', 'Closing'], Closing: ['Complete', 'Aborted'], Complete: [], Aborted: [] });

export function createRaidLifecycle({ raidInstanceId, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'raid lifecycle');
  return deepFreeze({ schemaVersion, raidInstanceId: assertId(raidInstanceId, 'raidInstanceId'), phase: 'Creating', sequence: 0, participants: Object.create(null) });
}

export function transitionRaid(state, nextPhase) {
  assertSchemaVersion(state?.schemaVersion, 'raid lifecycle');
  if (!RAID_TRANSITIONS[state.phase]?.includes(nextPhase)) throw new Error(`Invalid raid transition: ${state.phase} -> ${nextPhase}`);
  return deepFreeze({ ...state, phase: nextPhase, sequence: nextSequence(state) });
}


const PARTICIPANT_TRANSITIONS = Object.freeze({
  Reserved: ['Spawning', 'Aborted'],
  Spawning: ['InRaid', 'Aborted'],
  InRaid: ['Extracting', 'Eliminated', 'Abandoned', 'Aborted'],
  Extracting: ['InRaid', 'Extracted', 'Eliminated', 'Abandoned', 'Aborted'],
  Extracted: [],
  Eliminated: [],
  Abandoned: [],
  Aborted: [],
});

export function addRaidParticipant(state, participantId) {
  assertSchemaVersion(state?.schemaVersion, 'raid lifecycle');
  assertId(participantId, 'participantId');
  if (state.phase !== 'WaitingPlayers') throw new Error('Participants can only be added while waiting for players');
  if (Object.hasOwn(state.participants, participantId)) throw new Error(`Participant already exists: ${participantId}`);
  const participant = deepFreeze({ participantId, status: 'Reserved', sequence: 0 });
  return deepFreeze({ ...state, participants: { ...state.participants, [participantId]: participant }, sequence: nextSequence(state) });
}

export function transitionRaidParticipant(state, participantId, nextStatus) {
  assertSchemaVersion(state?.schemaVersion, 'raid lifecycle');
  const participant = Object.hasOwn(state.participants, participantId) ? state.participants[participantId] : undefined;
  if (!participant) throw new Error(`Unknown raid participant: ${participantId}`);
  if (!PARTICIPANT_TRANSITIONS[participant.status]?.includes(nextStatus)) throw new Error(`Invalid participant transition: ${participant.status} -> ${nextStatus}`);
  const updated = deepFreeze({ ...participant, status: nextStatus, sequence: participant.sequence + 1 });
  return deepFreeze({ ...state, participants: { ...state.participants, [participantId]: updated }, sequence: nextSequence(state) });
}
const RAID_OUTCOMES = new Set(['Extracted', 'Killed', 'Abandoned', 'Disconnected', 'Aborted', 'ServerStopped']);

export function buildRaidResult(ledger, input) {
  assertSchemaVersion(ledger?.schemaVersion ?? SCHEMA_VERSION, 'raid result ledger');
  assertSchemaVersion(input?.schemaVersion ?? SCHEMA_VERSION, 'raid result');
  const idempotencyKey = assertId(input?.idempotencyKey, 'idempotencyKey');
  const outcome = input?.outcome;
  if (!RAID_OUTCOMES.has(outcome)) throw new TypeError(`Unsupported raid outcome: ${String(outcome)}`);
  const payload = {
    schemaVersion: SCHEMA_VERSION,
    resultVersion: RAID_RESULT_VERSION,
    raidInstanceId: assertId(input.raidInstanceId, 'raidInstanceId'),
    participantId: assertId(input.participantId, 'participantId'),
    outcome,
    reason: input.reason ?? null,
    lootSnapshotRef: input.lootSnapshotRef ?? null,
    finalizedSequence: input.finalizedSequence,
    idempotencyKey,
  };
  if (payload.reason !== null && typeof payload.reason !== 'string') throw new TypeError('reason must be a string or null');
  if (payload.lootSnapshotRef !== null && typeof payload.lootSnapshotRef !== 'string') throw new TypeError('lootSnapshotRef must be a string or null');
  if (!Number.isSafeInteger(payload.finalizedSequence) || payload.finalizedSequence < 0) throw new RangeError('finalizedSequence must be a non-negative safe integer');
  const digest = canonical(payload);
  const prior = ledger?.entries && Object.hasOwn(ledger.entries, idempotencyKey) ? ledger.entries[idempotencyKey] : null;
  if (prior) {
    if (prior.digest !== digest) throw new Error('Raid result idempotency key payload mismatch');
    return { ledger, result: prior.result };
  }
  const result = deepFreeze(payload);
  const entries = { ...(ledger?.entries ?? {}), [idempotencyKey]: { digest, result } };
  return { ledger: deepFreeze({ schemaVersion: SCHEMA_VERSION, entries }), result };
}






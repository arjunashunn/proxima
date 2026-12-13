import {
  HIDEOUT_SCHEMA_VERSION,
  deepFreeze,
  fail,
  fingerprint,
  identifier,
  integer,
  object,
  referenceList,
  schema,
  validateLimits,
} from './common.js';
import { validateHideoutDefinition, validateHideoutState } from './definition.js';
import { rejectedProgression, replayPriorOperation } from './operations.js';

const REQUEST_FIELDS = [
  'schemaVersion', 'hideoutId', 'ownerId', 'actorId', 'expectedRevision',
  'authorizationVersion', 'definitionRevision', 'evidenceVersion',
  'idempotencyKey', 'upgradeId', 'grantRefs', 'commitmentRefs',
];

function normalizeRequest(input, limits) {
  object(input, 'request', REQUEST_FIELDS);
  schema(input.schemaVersion, 'request');
  return deepFreeze({
    schemaVersion: HIDEOUT_SCHEMA_VERSION,
    hideoutId: identifier(input.hideoutId, 'request.hideoutId', limits),
    ownerId: identifier(input.ownerId, 'request.ownerId', limits),
    actorId: identifier(input.actorId, 'request.actorId', limits),
    expectedRevision: integer(input.expectedRevision, 'request.expectedRevision'),
    authorizationVersion: integer(input.authorizationVersion, 'request.authorizationVersion', 1),
    definitionRevision: integer(input.definitionRevision, 'request.definitionRevision', 1),
    evidenceVersion: integer(input.evidenceVersion, 'request.evidenceVersion'),
    idempotencyKey: identifier(input.idempotencyKey, 'request.idempotencyKey', limits),
    upgradeId: identifier(input.upgradeId, 'request.upgradeId', limits),
    grantRefs: referenceList(input.grantRefs, 'request.grantRefs', limits),
    commitmentRefs: referenceList(input.commitmentRefs, 'request.commitmentRefs', limits),
  });
}

function normalizeAuthority(input, limits) {
  object(input, 'authority', [
    'authenticatedActorId', 'hideoutId', 'ownerId', 'authorizationVersion', 'canManage',
  ]);
  if (typeof input.canManage !== 'boolean') fail('authority.canManage must be boolean');
  return {
    authenticatedActorId: identifier(input.authenticatedActorId, 'authenticatedActorId', limits),
    hideoutId: identifier(input.hideoutId, 'authority.hideoutId', limits),
    ownerId: identifier(input.ownerId, 'authority.ownerId', limits),
    authorizationVersion: integer(input.authorizationVersion, 'authority.authorizationVersion', 1),
    canManage: input.canManage,
  };
}

function isAuthorized(request, authority) {
  return authority.canManage &&
    authority.authenticatedActorId === request.actorId &&
    authority.hideoutId === request.hideoutId &&
    authority.ownerId === request.ownerId &&
    authority.authorizationVersion === request.authorizationVersion;
}

function normalizeEvidence(input, limits) {
  object(input, 'dependencyEvidence', ['ownerId', 'version', 'grantRefs', 'commitmentRefs']);
  return {
    ownerId: identifier(input.ownerId, 'dependencyEvidence.ownerId', limits),
    version: integer(input.version, 'dependencyEvidence.version'),
    grantRefs: referenceList(input.grantRefs, 'dependencyEvidence.grantRefs', limits),
    commitmentRefs: referenceList(input.commitmentRefs, 'dependencyEvidence.commitmentRefs', limits),
  };
}

function sameSet(left, right) {
  return left.length === right.length && left.every((item, index) => item === right[index]);
}

export function prepareFacilityProgression({
  state: rawState,
  definition: rawDefinition,
  request: rawRequest,
  authority: rawAuthority,
  dependencyEvidence: rawEvidence,
  prior,
  limits,
}) {
  validateLimits(limits);
  if (prior === undefined) fail('prior operation lookup result is required');
  const request = normalizeRequest(rawRequest, limits);
  const authority = normalizeAuthority(rawAuthority, limits);
  if (!isAuthorized(request, authority)) {
    return deepFreeze({ status: 'Rejected', reason: 'Unauthorized' });
  }
  const requestFingerprint = fingerprint(request);
  const replay = replayPriorOperation(prior, request, requestFingerprint, limits);
  if (replay) return replay;

  const definition = validateHideoutDefinition(rawDefinition, limits);
  const state = validateHideoutState(rawState, definition, limits);
  const evidence = normalizeEvidence(rawEvidence, limits);
  if (state.hideoutId !== request.hideoutId || state.ownerId !== request.ownerId) {
    return rejectedProgression(request, requestFingerprint, 'HideoutOwnershipMismatch', state.revision);
  }
  if (request.definitionRevision !== definition.revision) {
    return rejectedProgression(request, requestFingerprint, 'DefinitionChanged', state.revision);
  }
  if (request.expectedRevision !== state.revision) {
    return rejectedProgression(request, requestFingerprint, 'StateVersionChanged', state.revision);
  }
  if (evidence.ownerId !== state.ownerId || evidence.version !== request.evidenceVersion) {
    return rejectedProgression(request, requestFingerprint, 'DependencyEvidenceChanged', state.revision);
  }

  const upgrade = definition.upgrades.find(item => item.upgradeId === request.upgradeId);
  if (!upgrade) return rejectedProgression(request, requestFingerprint, 'UnknownUpgrade', state.revision);
  const facilityState = state.facilities.find(item => item.facilityId === upgrade.facilityId);
  const facilityStage = facilityState.stageId;
  if (request.grantRefs.length !== 0 || request.commitmentRefs.length !== 0) {
    if (!sameSet(request.grantRefs, upgrade.requiredGrantRefs) ||
        !sameSet(request.commitmentRefs, upgrade.requiredCommitmentRefs)) {
      return rejectedProgression(request, requestFingerprint, 'DependencySelectionMismatch', state.revision, upgrade, facilityStage);
    }
  } else if (upgrade.requiredGrantRefs.length || upgrade.requiredCommitmentRefs.length) {
    return rejectedProgression(request, requestFingerprint, 'DependencySelectionMismatch', state.revision, upgrade, facilityStage);
  }
  if (!upgrade.requiredGrantRefs.every(ref => evidence.grantRefs.includes(ref)) ||
      !upgrade.requiredCommitmentRefs.every(ref => evidence.commitmentRefs.includes(ref))) {
    return rejectedProgression(request, requestFingerprint, 'PrerequisitesNotMet', state.revision, upgrade, facilityStage);
  }
  if (!upgrade.requiredFacilityStages.every(required =>
    state.facilities.some(item => item.facilityId === required.facilityId && item.stageId === required.stageId))) {
    return rejectedProgression(request, requestFingerprint, 'PrerequisitesNotMet', state.revision, upgrade, facilityStage);
  }
  if (facilityStage !== upgrade.fromStageId) {
    return rejectedProgression(request, requestFingerprint, 'FacilityStageChanged', state.revision, upgrade, facilityStage);
  }

  return deepFreeze({
    status: 'Prepared',
    plan: {
      schemaVersion: HIDEOUT_SCHEMA_VERSION,
      request,
      payloadFingerprint: requestFingerprint,
      stateRevision: state.revision,
      stateFingerprint: fingerprint(state),
      definitionId: definition.definitionId,
      definitionRevision: definition.revision,
      definitionFingerprint: fingerprint(definition),
      evidenceFingerprint: fingerprint(evidence),
      upgradeId: upgrade.upgradeId,
      facilityId: upgrade.facilityId,
      fromStageId: upgrade.fromStageId,
      toStageId: upgrade.toStageId,
      requiredParticipantIds: upgrade.requiredParticipantIds,
    },
  });
}

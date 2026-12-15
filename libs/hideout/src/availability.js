import {
  deepFreeze,
  fail,
  identifier,
  integer,
  object,
  referenceList,
  validateLimits,
} from './common.js';
import { validateHideoutDefinition, validateHideoutState } from './definition.js';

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

function normalizeEvidence(input, limits) {
  object(input, 'dependencyEvidence', ['ownerId', 'version', 'grantRefs', 'commitmentRefs']);
  return {
    ownerId: identifier(input.ownerId, 'dependencyEvidence.ownerId', limits),
    version: integer(input.version, 'dependencyEvidence.version'),
    grantRefs: referenceList(input.grantRefs, 'dependencyEvidence.grantRefs', limits),
    commitmentRefs: referenceList(input.commitmentRefs, 'dependencyEvidence.commitmentRefs', limits),
  };
}

function rejected(reason) {
  return deepFreeze({ status: 'Rejected', reason });
}

/**
 * Lists facility upgrade conditions from trusted, versioned snapshots.
 * This is a read-only explanation, not authorization to execute or commit.
 */
export function listFacilityUpgradeOptions(input) {
  object(input, 'availability request', [
    'state', 'definition', 'authority', 'dependencyEvidence', 'limits',
  ]);
  const {
    state: rawState,
    definition: rawDefinition,
    authority: rawAuthority,
    dependencyEvidence: rawEvidence,
    limits,
  } = input;
  validateLimits(limits);
  const authority = normalizeAuthority(rawAuthority, limits);
  if (!authority.canManage) return rejected('Unauthorized');

  const definition = validateHideoutDefinition(rawDefinition, limits);
  const state = validateHideoutState(rawState, definition, limits);
  if (authority.hideoutId !== state.hideoutId || authority.ownerId !== state.ownerId) {
    return rejected('Unauthorized');
  }

  const evidence = normalizeEvidence(rawEvidence, limits);
  if (evidence.ownerId !== state.ownerId) return rejected('Unauthorized');

  const stageByFacility = new Map(state.facilities.map(({ facilityId, stageId }) => [facilityId, stageId]));
  const grants = new Set(evidence.grantRefs);
  const commitments = new Set(evidence.commitmentRefs);
  const upgrades = definition.upgrades.map(upgrade => {
    const currentStageId = stageByFacility.get(upgrade.facilityId);
    const missingFacilityStages = upgrade.requiredFacilityStages
      .filter(required => stageByFacility.get(required.facilityId) !== required.stageId)
      .map(required => ({
        facilityId: required.facilityId,
        requiredStageId: required.stageId,
        currentStageId: stageByFacility.get(required.facilityId),
      }));
    const missingGrantRefs = upgrade.requiredGrantRefs.filter(ref => !grants.has(ref));
    const missingCommitmentRefs = upgrade.requiredCommitmentRefs.filter(ref => !commitments.has(ref));
    const reasons = [];
    if (currentStageId !== upgrade.fromStageId) reasons.push('FacilityStageUnavailable');
    if (missingFacilityStages.length) reasons.push('PrerequisiteFacilityStageUnavailable');
    if (missingGrantRefs.length) reasons.push('GrantUnavailable');
    if (missingCommitmentRefs.length) reasons.push('CommitmentUnavailable');

    return {
      upgradeId: upgrade.upgradeId,
      facilityId: upgrade.facilityId,
      fromStageId: upgrade.fromStageId,
      toStageId: upgrade.toStageId,
      currentStageId,
      status: reasons.length === 0 ? 'Upgradeable' : 'Restricted',
      reasons,
      missingFacilityStages,
      missingGrantRefs,
      missingCommitmentRefs,
    };
  });

  return deepFreeze({
    status: 'Snapshot',
    hideoutId: state.hideoutId,
    ownerId: state.ownerId,
    authorizationVersion: authority.authorizationVersion,
    stateRevision: state.revision,
    definitionRevision: definition.revision,
    evidenceVersion: evidence.version,
    upgrades,
  });
}

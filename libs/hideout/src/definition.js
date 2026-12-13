import {
  HIDEOUT_SCHEMA_VERSION,
  boundedArray,
  deepFreeze,
  fail,
  identifier,
  integer,
  object,
  referenceList,
  schema,
  validateLimits,
} from './common.js';

const DEFINITION_FIELDS = ['schemaVersion', 'definitionId', 'revision', 'facilities', 'upgrades'];

function normalizeFacilities(value, limits) {
  boundedArray(value, 'facilities', limits.maxFacilities, 1);
  const seen = new Set();
  return value.map((facility, index) => {
    object(facility, `facilities[${index}]`, ['facilityId', 'stages', 'initialStageId']);
    const facilityId = identifier(facility.facilityId, 'facilityId', limits);
    if (seen.has(facilityId)) fail('facility IDs must be unique');
    seen.add(facilityId);
    boundedArray(facility.stages, 'facility stages', limits.maxStagesPerFacility, 1);
    const stages = facility.stages.map((stage, stageIndex) =>
      identifier(stage, `facilities[${index}].stages[${stageIndex}]`, limits));
    if (new Set(stages).size !== stages.length) fail('facility stages must be unique');
    const initialStageId = identifier(facility.initialStageId, 'initialStageId', limits);
    if (!stages.includes(initialStageId)) fail('initialStageId must be a declared stage');
    return { facilityId, stages, initialStageId };
  });
}

function validateAcyclicProgression(upgrades) {
  const edges = new Map();
  for (const upgrade of upgrades) {
    const key = `${upgrade.facilityId}\u0000${upgrade.fromStageId}`;
    const targets = edges.get(key) ?? [];
    targets.push(`${upgrade.facilityId}\u0000${upgrade.toStageId}`);
    edges.set(key, targets);
  }
  const visiting = new Set();
  const visited = new Set();
  const visit = stage => {
    if (visiting.has(stage)) fail('facility progression must not contain cycles');
    if (visited.has(stage)) return;
    visiting.add(stage);
    for (const target of edges.get(stage) ?? []) visit(target);
    visiting.delete(stage);
    visited.add(stage);
  };
  for (const stage of edges.keys()) visit(stage);
}

function validateReachableProgression(facilities, upgrades) {
  const reachable = new Map(facilities.map(facility =>
    [facility.facilityId, new Set([facility.initialStageId])]));
  let changed = true;
  while (changed) {
    changed = false;
    for (const upgrade of upgrades) {
      const currentStages = reachable.get(upgrade.facilityId);
      const prerequisitesReachable = upgrade.requiredFacilityStages.every(prerequisite =>
        reachable.get(prerequisite.facilityId).has(prerequisite.stageId));
      if (currentStages.has(upgrade.fromStageId) && prerequisitesReachable &&
          !currentStages.has(upgrade.toStageId)) {
        currentStages.add(upgrade.toStageId);
        changed = true;
      }
    }
  }
  for (const upgrade of upgrades) {
    if (!reachable.get(upgrade.facilityId).has(upgrade.fromStageId) ||
        !upgrade.requiredFacilityStages.every(prerequisite =>
          reachable.get(prerequisite.facilityId).has(prerequisite.stageId))) {
      fail('upgrade has an unreachable stage or facility prerequisite');
    }
  }
}

function normalizeUpgrades(value, facilities, limits) {
  boundedArray(value, 'upgrades', limits.maxUpgrades);
  const facilityById = new Map(facilities.map(facility => [facility.facilityId, facility]));
  const seen = new Set();
  const upgrades = value.map((upgrade, index) => {
    object(upgrade, `upgrades[${index}]`, [
      'upgradeId', 'facilityId', 'fromStageId', 'toStageId',
      'requiredFacilityStages', 'requiredGrantRefs', 'requiredCommitmentRefs', 'requiredParticipantIds',
    ]);
    const normalized = {
      upgradeId: identifier(upgrade.upgradeId, 'upgradeId', limits),
      facilityId: identifier(upgrade.facilityId, 'upgrade.facilityId', limits),
      fromStageId: identifier(upgrade.fromStageId, 'fromStageId', limits),
      toStageId: identifier(upgrade.toStageId, 'toStageId', limits),
      requiredFacilityStages: [],
      requiredGrantRefs: referenceList(upgrade.requiredGrantRefs, 'requiredGrantRefs', limits),
      requiredCommitmentRefs: referenceList(upgrade.requiredCommitmentRefs, 'requiredCommitmentRefs', limits),
      requiredParticipantIds: referenceList(upgrade.requiredParticipantIds, 'requiredParticipantIds', limits),
    };
    if (seen.has(normalized.upgradeId)) fail('upgrade IDs must be unique');
    seen.add(normalized.upgradeId);
    const facility = facilityById.get(normalized.facilityId);
    if (!facility || !facility.stages.includes(normalized.fromStageId) ||
        !facility.stages.includes(normalized.toStageId) || normalized.fromStageId === normalized.toStageId) {
      fail('upgrade must reference two distinct stages of a declared facility');
    }
    if (!normalized.requiredParticipantIds.includes('hideout')) {
      fail('requiredParticipantIds must include hideout');
    }
    boundedArray(upgrade.requiredFacilityStages, 'requiredFacilityStages', limits.maxPrerequisites);
    const prerequisites = upgrade.requiredFacilityStages.map((prerequisite, prerequisiteIndex) => {
      object(prerequisite, `requiredFacilityStages[${prerequisiteIndex}]`, ['facilityId', 'stageId']);
      const facilityId = identifier(prerequisite.facilityId, 'prerequisite.facilityId', limits);
      const stageId = identifier(prerequisite.stageId, 'prerequisite.stageId', limits);
      const requiredFacility = facilityById.get(facilityId);
      if (!requiredFacility || !requiredFacility.stages.includes(stageId) || facilityId === normalized.facilityId) {
        fail('facility prerequisite must reference a different declared facility and stage');
      }
      return { facilityId, stageId };
    });
    const prerequisiteKeys = prerequisites.map(item => `${item.facilityId}\u0000${item.stageId}`);
    if (new Set(prerequisiteKeys).size !== prerequisiteKeys.length) fail('facility prerequisites must be unique');
    normalized.requiredFacilityStages = prerequisites;
    return normalized;
  });
  validateAcyclicProgression(upgrades);
  validateReachableProgression(facilities, upgrades);
  return upgrades;
}

export function validateHideoutDefinition(input, limits) {
  validateLimits(limits);
  object(input, 'definition', DEFINITION_FIELDS);
  schema(input.schemaVersion, 'definition');
  const definitionId = identifier(input.definitionId, 'definitionId', limits);
  const revision = integer(input.revision, 'definition.revision', 1);
  const facilities = normalizeFacilities(input.facilities, limits);
  const upgrades = normalizeUpgrades(input.upgrades, facilities, limits);
  return deepFreeze({ schemaVersion: HIDEOUT_SCHEMA_VERSION, definitionId, revision, facilities, upgrades });
}

export function createHideoutState({ hideoutId, ownerId, definition: rawDefinition }, limits) {
  validateLimits(limits);
  const definition = validateHideoutDefinition(rawDefinition, limits);
  const facilities = definition.facilities.map(({ facilityId, initialStageId }) => ({
    facilityId,
    stageId: initialStageId,
  }));
  return deepFreeze({
    schemaVersion: HIDEOUT_SCHEMA_VERSION,
    hideoutId: identifier(hideoutId, 'hideoutId', limits),
    ownerId: identifier(ownerId, 'ownerId', limits),
    definitionId: definition.definitionId,
    definitionRevision: definition.revision,
    revision: 0,
    facilities,
  });
}

export function validateHideoutState(input, definition, limits) {
  object(input, 'state', [
    'schemaVersion', 'hideoutId', 'ownerId', 'definitionId', 'definitionRevision', 'revision', 'facilities',
  ]);
  schema(input.schemaVersion, 'state');
  identifier(input.hideoutId, 'state.hideoutId', limits);
  identifier(input.ownerId, 'state.ownerId', limits);
  identifier(input.definitionId, 'state.definitionId', limits);
  integer(input.definitionRevision, 'state.definitionRevision', 1);
  integer(input.revision, 'state.revision');
  if (input.definitionId !== definition.definitionId || input.definitionRevision !== definition.revision) {
    fail('state is pinned to a different hideout definition');
  }
  boundedArray(input.facilities, 'state facilities', limits.maxFacilities, definition.facilities.length);
  if (input.facilities.length !== definition.facilities.length) {
    fail('state facility set does not match the definition');
  }
  const states = new Map();
  for (const [index, facility] of input.facilities.entries()) {
    object(facility, `state.facilities[${index}]`, ['facilityId', 'stageId']);
    const facilityId = identifier(facility.facilityId, 'state facilityId', limits);
    const stageId = identifier(facility.stageId, 'state stageId', limits);
    if (states.has(facilityId)) fail('state facility IDs must be unique');
    states.set(facilityId, stageId);
  }
  for (const facility of definition.facilities) {
    if (!facility.stages.includes(states.get(facility.facilityId))) fail('state contains an unknown facility stage');
  }
  if (definition.facilities.some(facility => !states.has(facility.facilityId))) {
    fail('state is missing a defined facility');
  }
  return deepFreeze({
    schemaVersion: HIDEOUT_SCHEMA_VERSION,
    hideoutId: input.hideoutId,
    ownerId: input.ownerId,
    definitionId: input.definitionId,
    definitionRevision: input.definitionRevision,
    revision: input.revision,
    facilities: input.facilities.map(facility => ({ ...facility })),
  });
}

import { createHideoutState } from '../src/index.js';

export const limits = {
  maxIdLength: 128,
  maxFacilities: 12,
  maxStagesPerFacility: 8,
  maxUpgrades: 32,
  maxPrerequisites: 8,
  maxEvidenceRefs: 16,
};

export const definition = {
  schemaVersion: 1,
  definitionId: 'personal-layout',
  revision: 1,
  facilities: [
    { facilityId: 'return-point', stages: ['closed', 'open'], initialStageId: 'closed' },
    { facilityId: 'locker', stages: ['standard', 'expanded'], initialStageId: 'standard' },
  ],
  upgrades: [
    {
      upgradeId: 'open-return-point',
      facilityId: 'return-point',
      fromStageId: 'closed',
      toStageId: 'open',
      requiredFacilityStages: [],
      requiredGrantRefs: [],
      requiredCommitmentRefs: [],
      requiredParticipantIds: ['hideout'],
    },
    {
      upgradeId: 'expand-locker',
      facilityId: 'locker',
      fromStageId: 'standard',
      toStageId: 'expanded',
      requiredFacilityStages: [{ facilityId: 'return-point', stageId: 'open' }],
      requiredGrantRefs: ['grant-record'],
      requiredCommitmentRefs: ['inventory-commitment'],
      requiredParticipantIds: ['hideout', 'inventory'],
    },
  ],
};

export const createState = () => createHideoutState({
  hideoutId: 'hideout-1',
  ownerId: 'account-1',
  definition,
}, limits);

export const authority = {
  authenticatedActorId: 'account-1',
  hideoutId: 'hideout-1',
  ownerId: 'account-1',
  authorizationVersion: 4,
  canManage: true,
};

export const evidence = {
  ownerId: 'account-1',
  version: 7,
  grantRefs: ['grant-record'],
  commitmentRefs: ['inventory-commitment'],
};

export function request(upgradeId = 'expand-locker', overrides = {}) {
  return {
    schemaVersion: 1,
    hideoutId: 'hideout-1',
    ownerId: 'account-1',
    actorId: 'account-1',
    expectedRevision: 0,
    authorizationVersion: 4,
    definitionRevision: 1,
    evidenceVersion: 7,
    idempotencyKey: `action-${upgradeId}`,
    upgradeId,
    grantRefs: upgradeId === 'expand-locker' ? ['grant-record'] : [],
    commitmentRefs: upgradeId === 'expand-locker' ? ['inventory-commitment'] : [],
    ...overrides,
  };
}

export function transaction(participantIds = ['hideout', 'inventory']) {
  return {
    transactionId: 'transaction-1',
    participants: participantIds.map(participantId => ({
      participantId,
      receiptRef: `${participantId}-receipt`,
    })),
  };
}

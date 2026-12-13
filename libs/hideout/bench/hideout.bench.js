import { performance } from 'node:perf_hooks';
import {
  createHideoutState,
  prepareFacilityProgression,
} from '../src/index.js';

const iterations = Number(process.argv[2]);
if (!Number.isSafeInteger(iterations) || iterations < 1) {
  throw new TypeError('Pass a positive safe-integer iteration count');
}

const limits = {
  maxIdLength: 128,
  maxFacilities: 12,
  maxStagesPerFacility: 8,
  maxUpgrades: 32,
  maxPrerequisites: 8,
  maxEvidenceRefs: 16,
};
const definition = {
  schemaVersion: 1,
  definitionId: 'benchmark-layout',
  revision: 1,
  facilities: [{ facilityId: 'return-point', stages: ['closed', 'open'], initialStageId: 'closed' }],
  upgrades: [{
    upgradeId: 'open-return-point',
    facilityId: 'return-point',
    fromStageId: 'closed',
    toStageId: 'open',
    requiredFacilityStages: [],
    requiredGrantRefs: [],
    requiredCommitmentRefs: [],
    requiredParticipantIds: ['hideout'],
  }],
};
const state = createHideoutState({ hideoutId: 'benchmark-hideout', ownerId: 'benchmark-account', definition }, limits);
const request = {
  schemaVersion: 1,
  hideoutId: 'benchmark-hideout',
  ownerId: 'benchmark-account',
  actorId: 'benchmark-account',
  expectedRevision: 0,
  authorizationVersion: 1,
  definitionRevision: 1,
  evidenceVersion: 0,
  idempotencyKey: 'benchmark-action',
  upgradeId: 'open-return-point',
  grantRefs: [],
  commitmentRefs: [],
};
const authority = {
  authenticatedActorId: 'benchmark-account',
  hideoutId: 'benchmark-hideout',
  ownerId: 'benchmark-account',
  authorizationVersion: 1,
  canManage: true,
};
const dependencyEvidence = { ownerId: 'benchmark-account', version: 0, grantRefs: [], commitmentRefs: [] };
const args = { state, definition, request, authority, dependencyEvidence, prior: null, limits };

const startedAt = performance.now();
for (let index = 0; index < iterations; index += 1) {
  const result = prepareFacilityProgression(args);
  if (result.status !== 'Prepared') throw new Error(`Unexpected result: ${result.status}`);
}
const elapsedMs = performance.now() - startedAt;
console.log(JSON.stringify({
  operation: 'prepareFacilityProgression',
  iterations,
  elapsedMs,
  operationsPerSecond: iterations / (elapsedMs / 1000),
}));

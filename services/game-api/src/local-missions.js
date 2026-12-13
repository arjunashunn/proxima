import { createHash } from 'node:crypto';
import { readdirSync, readFileSync } from 'node:fs';
import { createProgressionService } from '../../progression/src/index.js';
import { createLocalSqliteStore } from '../../progression/src/local-development/sqliteStore.js';
import { createQuestCatalog } from '../../../libs/quest-progression/src/index.js';
import { loadShipboardCatalog } from './shipboard-catalog.js';

const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const localMissionProviders = new WeakMap();

export function isLocalMissionProviderForStore(provider, store) {
  return localMissionProviders.get(provider) === store;
}

function assertCatalogDocument(document) {
  if (!isRecord(document) || document.schema_version !== 1
    || typeof document.provider_id !== 'string' || !ID.test(document.provider_id)
    || !isRecord(document.project) || !Array.isArray(document.goals)
    || !Array.isArray(document.missions) || document.missions.length === 0) {
    throw new TypeError('shipboard mission catalog is invalid');
  }
  const project = document.project;
  const missions = new Map();
  const mapIds = new Set();
  const shipboardLayouts = new Map();
  const layoutsDirectory = new URL('../../../content/ship-layouts/', import.meta.url);
  for (const filename of readdirSync(layoutsDirectory).filter((name) => name.endsWith('.json'))) {
    const layout = JSON.parse(readFileSync(new URL(filename, layoutsDirectory), 'utf8'));
    if (layout?.schema_version !== 1 || typeof layout.area_id !== 'string'
      || typeof layout.map !== 'string' || shipboardLayouts.has(layout.area_id)) {
      throw new TypeError('source-controlled shipboard layout catalog is invalid');
    }
    shipboardLayouts.set(layout.area_id, layout);
  }
  const goalsById = new Map(document.goals.map((goal) => [goal.goal_id, goal]));
  if (goalsById.size !== document.goals.length) throw new TypeError('shipboard mission goals are duplicated');

  for (const mission of document.missions) {
    if (!isRecord(mission) || !ID.test(mission.mission_id ?? '')
      || !ID.test(mission.goal_id ?? '') || !ID.test(mission.objective_id ?? '')
      || !ID.test(mission.area_id ?? '') || !ID.test(mission.map_id ?? '')
      || !/^\/Game\/(?:[A-Za-z0-9_]+\/)*[A-Za-z0-9_]+$/.test(mission.map_package ?? '')
      || !ID.test(mission.event_type ?? '') || typeof mission.title !== 'string' || !mission.title.trim()
      || typeof mission.objective !== 'string' || !mission.objective.trim()
      || missions.has(mission.mission_id) || mapIds.has(mission.map_id)) {
      throw new TypeError('shipboard mission definition is invalid or duplicated');
    }
    const layout = shipboardLayouts.get(mission.area_id);
    if (layout?.map !== mission.map_package
      || mission.map_id !== mission.area_id) {
      throw new TypeError(`shipboard mission ${mission.mission_id} does not match an authored ship layout`);
    }
    const goal = goalsById.get(mission.goal_id);
    if (!isRecord(goal) || goal.objective_id !== mission.objective_id
      || goal.event_type !== mission.event_type) {
      throw new TypeError(`shipboard mission ${mission.mission_id} does not match its quest goal`);
    }
    const extraction = layout.runtime_contracts ?? {};
    const bindings = extraction.extraction_endpoint_ids;
    const markers = (layout.markers ?? []).filter((marker) => marker.kind === 'extraction');
    const catalogExtractions = (document.extractions ?? []).filter((entry) => entry.map_id === mission.map_id);
    const configured = isRecord(bindings) && markers.length === 2
      && new Set(markers.map((marker) => marker.name)).size === markers.length
      && Object.keys(bindings).length === markers.length && catalogExtractions.length === markers.length
      && markers.every((marker) => typeof bindings[marker.name] === 'string'
        && ID.test(bindings[marker.name])
        && catalogExtractions.some((entry) => entry.marker_id === marker.name
          && entry.endpoint_id === bindings[marker.name]
          && entry.radius_cm === extraction.extraction_radius_cm
          && entry.hold_seconds === extraction.extraction_hold_seconds))
      && Number.isFinite(extraction.extraction_radius_cm) && extraction.extraction_radius_cm > 0
      && Number.isFinite(extraction.extraction_hold_seconds) && extraction.extraction_hold_seconds > 0;
    missions.set(mission.mission_id, Object.freeze({
      ...mission,
      available: false,
      unavailable_reason: configured ? 'RUNTIME_AUTHORITY_UNAVAILABLE' : 'EXTRACTION_ENDPOINTS_UNCONFIGURED',
    }));
    mapIds.add(mission.map_id);
  }

  const projects = [{
    projectId: project.project_id,
    version: project.version,
    prerequisiteProjectIds: project.prerequisite_project_ids,
    requiredGoalGroups: project.required_goal_groups,
  }];
  const goals = document.goals.map((goal) => ({
    goalId: goal.goal_id,
    projectId: project.project_id,
    version: goal.version,
    prerequisiteGoalIds: goal.prerequisite_goal_ids,
    objectives: [{
      objectiveId: goal.objective_id,
      requiredCount: goal.required_count,
      eventTypes: [goal.event_type],
      uniqueBy: 'sourceEventId',
      persistenceRule: 'immediate',
    }],
    completionGroups: [[goal.objective_id]],
  }));
  const questCatalog = createQuestCatalog({ schemaVersion: 1, projects, goals });
  return { providerId: document.provider_id, missions, questCatalog };
}

export function createShipboardMissionCatalog(gameplayCatalog) {
  if (!gameplayCatalog?.document) {
    throw new TypeError('a validated source-controlled shipboard catalog is required');
  }
  return assertCatalogDocument(gameplayCatalog.document);
}

export function loadShipboardMissionCatalog(filename) {
  return createShipboardMissionCatalog(loadShipboardCatalog(filename));
}

function stableAcceptanceId(accountId, characterId, missionId, idempotencyKey) {
  const digest = createHash('sha256')
    .update(`${accountId}\u0000${characterId}\u0000${missionId}\u0000${idempotencyKey}`)
    .digest('hex');
  return `acceptance_${digest}`;
}

export function createLocalMissionProvider({
  playerStore,
  progressionDatabasePath,
  localAuthenticator,
  playerToken,
  serverToken,
  catalog,
}) {
  if (typeof playerStore?.getPendingMissionEvents !== 'function'
    || typeof playerStore?.acknowledgeMissionEvent !== 'function'
    || typeof playerStore?.bindMissionEligibilityResolver !== 'function'
    || typeof playerStore?.withMissionProgressLock !== 'function'
    || typeof playerStore?.isMissionProgressLocked !== 'function') {
    throw new TypeError('mission progression requires the local mission-event outbox');
  }
  if (typeof localAuthenticator?.authenticate !== 'function'
    || typeof playerToken !== 'string' || typeof serverToken !== 'string') {
    throw new TypeError('mission progression requires authenticated local credentials');
  }
  const loadedCatalog = catalog ?? loadShipboardMissionCatalog();
  const missionByMap = new Map([...loadedCatalog.missions.values()].map((mission) => [mission.map_id, mission]));
  const verifiedEvidence = new Map();
  const progressionStore = createLocalSqliteStore(progressionDatabasePath);
  const progressionAuthenticator = {
    authenticate(credential) {
      const local = localAuthenticator.authenticate(credential);
      if (!local) return null;
      return {
        ...local,
        trusted: true,
        subjectId: local.accountId,
        scopeId: local.characterId,
        permissions: [],
      };
    },
  };
  const policy = {
    authorize({ action, principal }) {
      if (principal?.kind === 'local_player') return ['ReadProgress', 'AcceptGoal'].includes(action);
      if (principal?.kind === 'local_listen_server') return action === 'RecordEvidence';
      return false;
    },
    verifyServerEvidence({ evidence, principal }) {
      return principal?.kind === 'local_listen_server'
        && verifiedEvidence.get(evidence?.sourceEventId) === JSON.stringify(evidence);
    },
    verifyRaidResult: () => false,
    verifyEntitlementReceipt: () => false,
    verifyReconciliationDecision: () => false,
  };
  const progression = createProgressionService({
    store: progressionStore,
    authenticator: progressionAuthenticator,
    policy,
    catalog: loadedCatalog.questCatalog,
  });
  function readProgressState(accountId, characterId) {
    try {
      return progressionStore.read().getState(accountId, characterId);
    } catch {
      const error = new Error('mission progression persistence is unavailable');
      error.code = 'MISSION_PROGRESS_UNAVAILABLE';
      throw error;
    }
  }
  const unbindEligibility = playerStore.bindMissionEligibilityResolver(({ account_id, character_id, map_id }) => {
    const mission = missionByMap.get(map_id);
    if (!mission) return { state: 'UNMAPPED' };
    const state = readProgressState(account_id, character_id);
    const goal = state?.goals[mission.goal_id];
    if (!goal || goal.status === 'Available' || goal.status === 'Completed') return { state: 'INELIGIBLE' };
    if (goal.status !== 'Active' || !ID.test(goal.acceptanceId ?? '')
      || !Number.isSafeInteger(goal.goalVersion) || goal.goalVersion < 1) {
      throw new Error('mission acceptance state is invalid');
    }
    return {
      state: 'ELIGIBLE',
      goal_id: mission.goal_id,
      goal_version: goal.goalVersion,
      acceptance_id: goal.acceptanceId,
      objective_id: mission.objective_id,
      event_type: mission.event_type,
    };
  });

  function drain(accountId) {
    const events = playerStore.getPendingMissionEvents(accountId);
    for (const event of events) {
      if (['INELIGIBLE', 'UNMAPPED'].includes(event.eligibility_state)) {
        if (!playerStore.acknowledgeMissionEvent(event.event_id)) return false;
        continue;
      }
      if (event.eligibility_state !== 'ELIGIBLE') continue;
      const mission = missionByMap.get(event.map_id);
      if (!mission || !mission.available
        || mission.goal_id !== event.goal_id || mission.objective_id !== event.objective_id
        || mission.event_type !== event.eligibility_event_type) continue;
      const state = readProgressState(event.account_id, event.character_id);
      const goal = state?.goals[event.goal_id];
      if (!goal || goal.acceptanceId !== event.acceptance_id || goal.goalVersion !== event.goal_version) continue;
      const evidence = {
        subjectId: event.account_id,
        scopeId: event.character_id,
        sourceEventId: event.event_id,
        contributionId: event.admission_id,
        raidInstanceId: event.raid_instance_id,
        participantId: event.participant_id,
        eventType: mission.event_type,
        serverSequence: event.server_sequence,
      };
      verifiedEvidence.set(event.event_id, JSON.stringify(evidence));
      const result = progression.recordEvidence(serverToken, {
        goalId: mission.goal_id,
        objectiveId: mission.objective_id,
        evidence,
        idempotencyKey: `mission-evidence:${event.event_id}:${mission.goal_id}`,
      });
      verifiedEvidence.delete(event.event_id);
      if (result.ok !== true || result.receipt?.accepted !== true) return false;
      if (!playerStore.acknowledgeMissionEvent(event.event_id)) return false;
    }
    return true;
  }

  function views(accountId, credential) {
    if (!drain(accountId)) {
      const error = new Error('mission progression persistence is unavailable');
      error.code = 'MISSION_PROGRESS_UNAVAILABLE';
      throw error;
    }
    const progressResult = progression.getProgress(credential);
    if (progressResult.ok !== true) {
      const error = new Error('mission progress could not be read');
      error.code = progressResult.code ?? 'MISSION_PROGRESS_UNAVAILABLE';
      throw error;
    }
    return [...loadedCatalog.missions.values()].map((mission) => {
      const goal = progressResult.progress.goals[mission.goal_id];
      const objective = goal.objectives[mission.objective_id] ?? {
        committedCount: 0,
        provisionalKeys: [],
      };
      return {
        mission_id: mission.mission_id,
        provider_id: loadedCatalog.providerId,
        title: mission.title,
        status: mission.available ? goal.status : 'Unavailable',
        map_id: mission.map_id,
        map_package: mission.map_package,
        available: mission.available,
        unavailable_reason: mission.unavailable_reason,
        objectives: [{
          objective_id: mission.objective_id,
          description: mission.objective,
          committed_count: objective.committedCount ?? 0,
          required_count: loadedCatalog.questCatalog.goals[mission.goal_id].objectives
            .find((entry) => entry.objectiveId === mission.objective_id).requiredCount,
          status: mission.available ? goal.status : 'Unavailable',
        }],
      };
    });
  }

  const provider = Object.freeze({
    async getProviderViews({ accountId, principal }) {
      return {
        provider_id: loadedCatalog.providerId,
        missions: playerStore.withMissionProgressLock(() => views(accountId, playerTokenFor(principal, playerToken))),
      };
    },
    acceptMission({ missionId, idempotencyKey, principal }) {
      if (!playerStore.isMissionProgressLocked()) return { ok: false, code: 'MISSION_PROGRESS_UNAVAILABLE' };
      const mission = [...loadedCatalog.missions.values()].find((item) => item.mission_id === missionId);
      if (!mission) return { ok: false, code: 'MISSION_NOT_FOUND' };
      if (!mission.available) return { ok: false, code: 'MISSION_NOT_AVAILABLE' };
      if (!drain(principal.accountId)) return { ok: false, code: 'MISSION_PROGRESS_UNAVAILABLE' };
      if (playerStore.getPendingMissionEvents(principal.accountId).some((event) =>
        event.map_id === mission.map_id && event.eligibility_state === 'ELIGIBLE')) {
        return { ok: false, code: 'MISSION_PROGRESS_UNAVAILABLE' };
      }
      return progression.acceptGoal(playerTokenFor(principal, playerToken), {
        goalId: mission.goal_id,
        goalVersion: loadedCatalog.questCatalog.goals[mission.goal_id].version,
        acceptanceId: stableAcceptanceId(principal.accountId, principal.characterId, missionId, idempotencyKey),
        idempotencyKey,
      });
    },
    close() {
      unbindEligibility();
      progressionStore.close();
    },
  });
  localMissionProviders.set(provider, playerStore);
  return provider;
}

function playerTokenFor(principal, playerToken) {
  if (principal?.kind !== 'local_player') {
    const error = new Error('authenticated local player identity is required');
    error.code = 'FORBIDDEN';
    throw error;
  }
  return playerToken;
}

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { existsSync, readFileSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createShipboardMissionCatalog } from '../../../services/game-api/src/local-missions.js';
import { createLocalPlayerStore } from '../../../services/game-api/src/local-player-store.js';
import { createLocalRaidAdmissionProvider, loadLocalRaidConfigs } from '../../../services/game-api/src/local-config.js';
import { loadShipboardCatalog } from '../../../services/game-api/src/shipboard-catalog.js';
import {
  acceptQuestGoal,
  createQuestCatalog,
  createQuestProgressState,
  getQuestProgressView,
  recordQuestEvidence,
} from '../../../libs/quest-progression/src/index.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const document = JSON.parse(readFileSync(join(root, 'content', 'game', 'shipboard-catalog.json'), 'utf8'));

test('all ship map selections match native, versioned catalog, layouts and local admission bindings', () => {
  const nativeSource = readFileSync(join(root, 'Source', 'proxima', 'Raid', 'ProximaRaidMapCatalog.cpp'), 'utf8');
  const nativeEntries = [...nativeSource.matchAll(
    /FName\(TEXT\("([^"]+)"\)\),\s*TEXT\("[^"]+"\),\s*TEXT\("([^"]+)"\)/g,
  )].map((match) => [match[1], match[2]]);
  const nativeMaps = new Map(nativeEntries);
  assert.ok(nativeEntries.length === 3 || nativeEntries.length === 12);
  assert.equal(nativeMaps.size, nativeEntries.length);
  const catalog = loadShipboardCatalog();
  const configured = loadLocalRaidConfigs(join(root, 'Config', 'local-raids.json'));
  const health = JSON.parse(readFileSync(join(root, 'content', 'game', 'player-health-policy.json'), 'utf8'));
  assert.equal(health.catalog_id, catalog.catalogId);
  assert.equal(health.catalog_version, catalog.catalogVersion);
  assert.equal(catalog.raidConfigs.size, 12);
  assert.equal(configured.size, 12);
  const provider = createLocalRaidAdmissionProvider(catalog.raidConfigs, {
    catalogId: catalog.catalogId, catalogVersion: catalog.catalogVersion,
  });
  const principal = { kind: 'local_listen_server', accountId: 'player-1', characterId: 'character-1' };
  for (const mission of catalog.document.missions) {
    const layoutPath = join(root, 'content', 'ship-layouts', `${mission.map_id}.json`);
    const npc = catalog.document.npc_providers.find((entry) => entry.npc_provider_id === mission.npc_provider_id);
    if (nativeMaps.has(mission.map_id)) {
      assert.equal(nativeMaps.get(mission.map_id), mission.map_package);
    }
    assert.equal(configured.get(mission.map_id)?.map_id, mission.map_id);
    assert.equal(configured.get(mission.map_id)?.map_package, mission.map_package);
    if (existsSync(layoutPath)) {
      const layout = JSON.parse(readFileSync(layoutPath, 'utf8'));
      assert.equal(layout.map, mission.map_package);
      assert.equal(layout.catalog_reference.catalog_id, catalog.catalogId);
      assert.equal(layout.catalog_reference.catalog_version, catalog.catalogVersion);
    }
    assert.equal(npc?.provider_id, catalog.document.provider_id);
    assert.ok(npc?.mission_ids.includes(mission.mission_id));
    const admission = provider.admit({ raidId: mission.map_id, principal, idempotencyKey: `selection-${mission.map_id}` });
    assert.equal(admission.map_id, mission.map_id);
    assert.equal(admission.map_package, mission.map_package);
    assert.equal(admission.catalog_id, catalog.catalogId);
    assert.equal(admission.catalog_version, catalog.catalogVersion);
  }
  for (const raidId of ['engine_default_planet', 'unknown_map']) {
    assert.equal(provider.admit({ raidId, principal, idempotencyKey: `selection-${raidId}` }).code, 'RAID_NOT_CONFIGURED');
  }
});

function buildMissionCatalogForTest() {
  const layoutBacked = document.missions.filter((m) =>
    existsSync(join(root, 'content', 'ship-layouts', `${m.map_id}.json`)));
  const goalIds = new Set(layoutBacked.map((m) => m.goal_id));
  const layoutDoc = {
    ...document,
    missions: layoutBacked,
    goals: document.goals.filter((g) => goalIds.has(g.goal_id)),
    project: {
      ...document.project,
      required_goal_groups: document.project.required_goal_groups.filter((group) =>
        group.every((id) => goalIds.has(id))),
    },
  };
  const serviceCatalog = createShipboardMissionCatalog({ document: layoutDoc });
  const questCatalog = createQuestCatalog({
    schemaVersion: 1,
    projects: [{
      projectId: document.project.project_id,
      version: document.project.version,
      prerequisiteProjectIds: document.project.prerequisite_project_ids,
      requiredGoalGroups: document.project.required_goal_groups,
    }],
    goals: document.goals.map((goal) => ({
      goalId: goal.goal_id,
      projectId: document.project.project_id,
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
    })),
  });
  return {
    missions: new Map(document.missions.map((m) => [m.mission_id, m])),
    questCatalog: layoutBacked.length === document.missions.length ? serviceCatalog.questCatalog : questCatalog,
  };
}

for (const mission of document.missions) {
test(`${mission.map_id}: committed extraction emits one map-bound event despite replay`, () => {
  const filename = join(root, 'tools', 'content-validator', 'test', `.mission-contract-${randomUUID()}.sqlite`);
  const store = createLocalPlayerStore(filename);
  try {
    const raidInstanceId = '00000000000000000000000000000001';
    const participantId = 'participant-1';
    const principal = { accountId: 'player-1', characterId: 'character-1' };
    const binding = {
      raid_id: mission.map_id, raid_instance_id: raidInstanceId, participant_id: participantId,
      idempotency_key: 'admission-key', account_id: principal.accountId,
      character_id: principal.characterId, admission_id: 'admission-1',
      map_id: mission.map_id, map_package: mission.map_package,
    };
    assert.equal(store.recordAdmission(binding).ok, true);
    const result = {
      schemaVersion: 1, resultVersion: 1, raidInstanceId, participantId,
      outcome: 'Extracted', reason: null, lootSnapshotRef: 'snapshot-1',
      finalizedSequence: 1, idempotencyKey: 'settlement-key',
    };
    const snapshot = {
      schemaVersion: 1, snapshotVersion: 1, reference: result.lootSnapshotRef,
      raidInstanceId, participantId, finalizedSequence: 1, items: [],
    };
    const request = { raidId: mission.map_id, principal, result, snapshot };
    assert.throws(() => store.settleExtraction({
      ...request, result: { ...result, outcome: 'Killed' },
    }), /not an extraction/);
    assert.equal(store.getPendingMissionEvents(principal.accountId).length, 0);
    const committed = store.settleExtraction(request);
    assert.equal(committed.ok, true);
    const retry = store.settleExtraction(request);
    assert.equal(retry.ok, true);
    assert.equal(retry.replayed, true);
    const conflictingRetry = store.settleExtraction({
      ...request, result: { ...result, reason: 'different-retry-payload' },
    });
    assert.equal(conflictingRetry.code, 'IDEMPOTENCY_KEY_CONFLICT');
    const events = store.getPendingMissionEvents(principal.accountId);
    assert.equal(events.length, 1);
    assert.equal(events[0].event_id, committed.settlement_id);
    assert.equal(events[0].map_id, mission.map_id);
    assert.equal(events[0].event_type, 'shipboard.raid.extracted');
  } finally {
    store.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  }
});

test(`${mission.map_id}: accepted goal rejects other areas and credits one matching extraction`, () => {
  const { missions, questCatalog } = buildMissionCatalogForTest();
  const policy = { authorize: () => true, verifyServerEvidence: () => true };
  const evidence = {
    subjectId: 'player-1', scopeId: 'character-1', sourceEventId: 'settlement-1',
    contributionId: 'admission-1', raidInstanceId: 'raid-1', participantId: 'participant-1',
    eventType: mission.event_type, serverSequence: 1,
  };
  let state = createQuestProgressState({ subjectId: evidence.subjectId, scopeId: evidence.scopeId });
  const record = (request) => recordQuestEvidence(state, request, questCatalog, policy);
  const notAccepted = record({ goalId: mission.goal_id, objectiveId: mission.objective_id,
    evidence, idempotencyKey: 'before-acceptance' });
  assert.equal(notAccepted.receipt.reason, 'GoalNotActiveOrDefinitionChanged');
  state = notAccepted.state;
  state = acceptQuestGoal(state, { goalId: mission.goal_id, goalVersion: 1,
    acceptanceId: 'acceptance-1', idempotencyKey: 'accept-1' }, questCatalog, policy).state;
  const deniedReplay = record({ goalId: mission.goal_id, objectiveId: mission.objective_id,
    evidence, idempotencyKey: 'before-acceptance' });
  assert.equal(deniedReplay.receipt.reason, 'GoalNotActiveOrDefinitionChanged');
  assert.equal(deniedReplay.state.revision, state.revision);
  const newEvidence = { ...evidence, sourceEventId: 'settlement-2', serverSequence: 2 };
  for (const other of missions.values()) {
    if (other.map_id === mission.map_id) continue;
    const wrongMap = record({ goalId: mission.goal_id, objectiveId: mission.objective_id,
      evidence: { ...newEvidence, eventType: other.event_type }, idempotencyKey: `wrong-${other.map_id}` });
    assert.equal(wrongMap.receipt.reason, 'EvidenceNotEligible');
    state = wrongMap.state;
  }
  const request = { goalId: mission.goal_id, objectiveId: mission.objective_id,
    evidence: newEvidence, idempotencyKey: 'settlement-2' };
  const completed = record(request);
  assert.equal(completed.receipt.accepted, true);
  assert.ok(completed.receipt.completionId);
  assert.deepEqual(completed.receipt.entitlementIntents, []);
  assert.equal(getQuestProgressView(completed.state, questCatalog).goals[mission.goal_id].status, 'Completed');
  state = completed.state;
  const replay = record(request);
  assert.equal(replay.state.revision, completed.state.revision);
  assert.deepEqual(replay.receipt, completed.receipt);
});
}

test('each mission references its authored map extraction and loot markers', () => {
  const itemIds = new Set(document.items.map((item) => item.definition_id));
  for (const mission of document.missions) {
    const layoutPath = join(root, 'content', 'ship-layouts', `${mission.map_id}.json`);
    const endpoints = document.extractions.filter((entry) => entry.map_id === mission.map_id);
    const sources = document.loot_sources.filter((entry) => entry.map_id === mission.map_id);
    assert.equal(endpoints.length, 2);
    assert.ok(sources.length >= 2);
    for (const source of sources) {
      assert.ok(source.items.every((item) => itemIds.has(item.definition_id)));
    }
    if (existsSync(layoutPath)) {
      const layout = JSON.parse(readFileSync(layoutPath, 'utf8'));
      const markers = new Map(layout.markers.map((marker) => [marker.name, marker.kind]));
      assert.equal(layout.map, mission.map_package);
      for (const endpoint of endpoints) {
        assert.equal(markers.get(endpoint.marker_id), 'extraction');
        assert.equal(layout.runtime_contracts.extraction_endpoint_ids[endpoint.marker_id], endpoint.endpoint_id);
        assert.equal(endpoint.radius_cm, layout.runtime_contracts.extraction_radius_cm);
        assert.equal(endpoint.hold_seconds, layout.runtime_contracts.extraction_hold_seconds);
      }
      for (const source of sources) {
        assert.equal(markers.get(source.marker_id), 'loot');
      }
    }
  }
});

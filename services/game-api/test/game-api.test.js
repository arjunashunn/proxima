import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { DatabaseSync } from 'node:sqlite';
import { createServer } from 'node:net';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { issueLocalSessionLease, revokeLocalSessionLease } from '../src/local-session-issuer.js';
import { loadIconProjection } from '../src/icon-projection.js';
import { loadSecurityProbationPolicy } from '../src/security-probation-policy.js';
import { LocalCombatLedger } from '../src/local-combat-ledger.js';
import { startLocalListenServerFromEnvironment } from '../src/local-config.js';
import {
  createGameApiServer,
  createLocalBearerAuthenticator,
  createLocalPlayerStore,
  createLocalRaidAdmissionProvider,
  createLocalMissionProvider,
  createShipboardMissionCatalog,
  loadShipboardMissionCatalog,
  loadShipboardCatalog,
} from '../src/index.js';

const HERE = dirname(fileURLToPath(import.meta.url));

function testMissionAuthorities(catalog) {
  return {
    readinessAuthority: {
      withReadiness(binding, action) {
        if (!catalog.missions.get(binding.mission_id)?.available) return null;
        const now = Date.now();
        return action({
          schema_version: 1, binding, issued_at_ms: now, expires_at_ms: now + 1000,
          lease_id: 'test-lease', proof: 'test-proof',
        });
      },
      verifyReadiness: () => true,
    },
    missionEvidenceAuthority: { verifyEvidence: () => true },
  };
}

function fixture(t, options = {}) {
  const directory = mkdtempSync(join(HERE, '.game-api-'));
  const filename = join(directory, 'player-state.sqlite');
  const gameplayCatalog = options.gameplayCatalog ?? null;
  const store = createLocalPlayerStore(filename, { catalog: gameplayCatalog });
  const authenticator = createLocalBearerAuthenticator({
    playerToken: 'player-token-that-is-random-and-long-enough-001',
    serverToken: 'server-token-that-is-random-and-long-enough-002',
    accountId: 'account-local',
    characterId: 'character-local',
  });
  const missionProvider = options.withLocalMissions
    ? createLocalMissionProvider({
      playerStore: store,
      progressionDatabasePath: join(directory, 'mission-progress.sqlite'),
      localAuthenticator: authenticator,
      playerToken: PLAYER_TOKEN,
      serverToken: SERVER_TOKEN,
      catalog: options.missionCatalog,
      ...(options.missionCatalog ? testMissionAuthorities(options.missionCatalog) : {}),
    })
    : options.missionProvider ?? null;
  const raidConfigs = new Map([['raid-maintenance', {
    raid_id: 'raid-maintenance',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  }]]);
  const admissionProvider = options.admissionProvider
    ?? createLocalRaidAdmissionProvider(raidConfigs, {
      ids: { next: (kind) => kind === 'raid_instance'
        ? '00000000000000000000000000000001'
        : `${kind}_${kind === 'participant' ? 'player-1' : 'admission-1'}` },
      ...(gameplayCatalog ? {
        catalogId: gameplayCatalog.catalogId,
        catalogVersion: gameplayCatalog.catalogVersion,
      } : {}),
    });
  const server = createGameApiServer({
    mode: 'local-listen-server',
    authenticator,
    store,
    gameplayCatalog,
    admissionProvider,
    missionProvider,
    deathAuthority: options.deathAuthority ?? null,
    iconManifestPath: options.iconManifestPath,
  });
  const cleanup = async () => {
    if (server.listening) await new Promise((resolve) => server.close(resolve));
    try { missionProvider?.close?.(); } catch {}
    try { store.close(); } catch {}
    rmSync(directory, { recursive: true, force: true });
  };
  if (!options.manualCleanup) t.after(cleanup);
  return { directory, filename, store, server, authenticator, cleanup };
}

async function listen(server) {
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  return `http://127.0.0.1:${server.address().port}`;
}

function headers(token, extra = {}) {
  return { Authorization: `Bearer ${token}`, ...extra };
}

const PLAYER_TOKEN = 'player-token-that-is-random-and-long-enough-001';
const SERVER_TOKEN = 'server-token-that-is-random-and-long-enough-002';

test('security probation policy is exact, catalog-bound, and required at startup', async (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-policy-'));
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  const filename = join(directory, 'policy.json');
  const catalog = loadShipboardCatalog();
  const valid = loadSecurityProbationPolicy(undefined, catalog);
  assert.equal(valid.effect, 'MISSION_ACCEPTANCE_SUSPENDED');
  assert.equal(valid.recovery, 'SUCCESSFUL_EXTRACTION_IN_LATER_RAID');
  assert.throws(() => loadSecurityProbationPolicy(join(directory, 'missing.json'), catalog));
  writeFileSync(filename, '{invalid');
  assert.throws(() => loadSecurityProbationPolicy(filename, catalog));
  for (const altered of [
    { ...valid, policy_version: '1.0.1' },
    { ...valid, catalog_id: 'other' },
    { ...valid, catalog_version: '2.0.0' },
    { ...valid, recovery: 'NONE' },
    { ...valid, unexpected: true },
    Object.fromEntries(Object.entries(valid).filter(([key]) => key !== 'trigger')),
  ]) {
    writeFileSync(filename, JSON.stringify(altered));
    assert.throws(() => loadSecurityProbationPolicy(filename, catalog));
  }
  writeFileSync(filename, JSON.stringify(valid));
  assert.throws(() => loadSecurityProbationPolicy(filename, { ...catalog, catalogVersion: '2.0.0' }));
  const env = {
    PROXIMA_SERVICE_MODE: 'local-listen-server',
    PROXIMA_LOCAL_DATABASE_PATH: join(directory, 'state.sqlite'),
    PROXIMA_LOCAL_ACCOUNT_ID: 'account', PROXIMA_LOCAL_CHARACTER_ID: 'character',
    PROXIMA_LOCAL_HOST: '127.0.0.1', PROXIMA_LOCAL_PORT: '23456',
    PROXIMA_LOCAL_PLAYER_TOKEN: PLAYER_TOKEN, PROXIMA_LOCAL_SERVER_TOKEN: SERVER_TOKEN,
    PROXIMA_LOCAL_LEASE_EPOCH: '1',
    PROXIMA_SECURITY_PROBATION_POLICY_PATH: join(directory, 'missing.json'),
  };
  await assert.rejects(startLocalListenServerFromEnvironment({ env }), /security probation policy/);
  const listener = createServer();
  await new Promise((resolve, reject) => {
    listener.once('error', reject);
    listener.listen(0, '127.0.0.1', resolve);
  });
  env.PROXIMA_LOCAL_PORT = String(listener.address().port);
  await new Promise((resolve) => listener.close(resolve));
  env.PROXIMA_SECURITY_PROBATION_POLICY_PATH = filename;
  env.PROXIMA_LOCAL_LEASE_EPOCH = String(issueLocalSessionLease({
    filename: env.PROXIMA_LOCAL_DATABASE_PATH, credential: SERVER_TOKEN,
  }));
  const running = await startLocalListenServerFromEnvironment({ env });
  try {
    const response = await fetch(`http://127.0.0.1:${env.PROXIMA_LOCAL_PORT}/v1/health/ready`, {
      headers: headers(PLAYER_TOKEN),
    });
    assert.equal(response.status, 200);
  } finally {
    await running.close();
  }
});

function extractedResult() {
  return {
    schemaVersion: 1,
    resultVersion: 1,
    raidInstanceId: '00000000000000000000000000000001',
    participantId: 'participant_player-1',
    outcome: 'Extracted',
    reason: null,
    lootSnapshotRef: 'snapshot-1',
    finalizedSequence: 4,
    idempotencyKey: 'extraction-1',
  };
}

function raidLossResult({ outcome = 'Killed', idempotencyKey = 'raid-loss-1' } = {}) {
  return {
    schemaVersion: 1,
    resultVersion: 1,
    raidInstanceId: '00000000000000000000000000000001',
    participantId: 'participant_player-1',
    outcome,
    reason: 'PlayerEliminated',
    lootSnapshotRef: '',
    finalizedSequence: 5,
    idempotencyKey,
  };
}

function extractedSnapshot() {
  return {
    schemaVersion: 1,
    snapshotVersion: 1,
    reference: 'snapshot-1',
    raidInstanceId: '00000000000000000000000000000001',
    participantId: 'participant_player-1',
    finalizedSequence: 4,
    items: [{
      schemaVersion: 1,
      instanceId: '000000000000000000000000000000a1',
      definitionId: 'loot-definition-1',
      quantity: 2,
      provenance: { raidInstanceId: '00000000000000000000000000000001', source: 'extraction' },
    }],
  };
}

test('local HTTP journey durably admits, extracts loot, and returns the full profile', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const initial = await fetch(`${baseUrl}/v1/profile/loadout`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(initial.status, 200);
  assert.deepEqual((await initial.json()).stash, []);

  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'admission-request-1' }),
  });
  assert.equal(admission.status, 200);
  const admissionBody = await admission.json();
  assert.equal(admissionBody.map_package, '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid');
  assert.equal(admissionBody.account_id, 'account-local');
  assert.deepEqual(admissionBody.loadout_items, []);

  const admissionRetry = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'admission-request-1' }),
  });
  assert.equal(admissionRetry.status, 200);
  assert.equal((await admissionRetry.json()).replayed, true);

  const result = extractedResult();
  const snapshot = extractedSnapshot();
  const statusRequest = (token, body = { schema_version: 1, result, snapshot }) =>
    fetch(`${baseUrl}/v1/raids/raid-maintenance/extraction-status`, {
      method: 'POST',
      headers: headers(token, { 'Content-Type': 'application/json' }),
      body: JSON.stringify(body),
    });
  const before = await statusRequest(SERVER_TOKEN);
  assert.deepEqual(await before.json(), { ok: true, state: 'UNKNOWN' });
  assert.equal((await statusRequest(PLAYER_TOKEN)).status, 403);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result, snapshot }),
  });
  assert.equal(extraction.status, 200);
  const receipt = await extraction.json();
  assert.equal(receipt.ok, true);
  assert.equal(receipt.retained_item_ids[0], '000000000000000000000000000000a1');
  assert.equal(receipt.retained_inventory.account_id, 'account-local');
  assert.equal(receipt.retained_inventory.stash[0].definition_id, 'loot-definition-1');

  const status = await statusRequest(SERVER_TOKEN);
  const statusBody = await status.json();
  assert.equal(statusBody.state, 'COMMITTED');
  assert.equal(statusBody.receipt.settlement_id, receipt.settlement_id);
  const mismatch = await statusRequest(SERVER_TOKEN, {
    schema_version: 1, result, snapshot: { ...snapshot, items: [] },
  });
  assert.equal(mismatch.status, 409);
  assert.equal((await mismatch.json()).error.code, 'IDEMPOTENCY_KEY_CONFLICT');
  const restartedStore = createLocalPlayerStore(f.filename);
  try {
    assert.equal(restartedStore.getExtractionStatus({
      raidId: 'raid-maintenance',
      principal: { accountId: 'account-local', characterId: 'character-local' },
      result, snapshot,
    }).receipt.settlement_id, receipt.settlement_id);
  } finally {
    restartedStore.close();
  }

  const replay = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result, snapshot }),
  });
  assert.equal(replay.status, 200);
  const replayReceipt = await replay.json();
  assert.equal(replayReceipt.replayed, true);
  assert.deepEqual(replayReceipt.retained_inventory.stash, receipt.retained_inventory.stash);

  const save = await fetch(`${baseUrl}/v1/profile/loadout`, {
    method: 'PUT',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      expected_revision: receipt.retained_inventory.revision,
      expected_account_id: 'account-local',
      slots: [{ slot_id: 'primary', instance_id: '000000000000000000000000000000a1' }],
    }),
  });
  assert.equal(save.status, 409);
  assert.equal((await save.json()).error.code, 'UNSUPPORTED_LOADOUT_SLOT');

  const stale = await fetch(`${baseUrl}/v1/profile/loadout`, {
    method: 'PUT',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ expected_revision: 0, expected_account_id: 'account-local', slots: [] }),
  });
  assert.equal(stale.status, 409);
  assert.equal((await stale.json()).error.code, 'STALE_PROFILE_REVISION');

  await new Promise((resolve) => f.server.close(resolve));
  f.store.close();
  const reopened = createLocalPlayerStore(f.filename);
  assert.equal(reopened.getProfile('account-local').stash[0].instance_id, '000000000000000000000000000000a1');
  assert.deepEqual(reopened.getProfile('account-local').slots, []);
  reopened.close();
});

test('profile identity is credential-derived and player credentials cannot admit or extract', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const forgedProfile = await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(forgedProfile.status, 200);
  const staleLoadoutIdentity = await fetch(`${baseUrl}/v1/profile/loadout`, {
    method: 'PUT',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      expected_revision: 0,
      expected_account_id: 'changed-account',
      slots: [],
    }),
  });
  assert.equal(staleLoadoutIdentity.status, 409);
  assert.equal((await staleLoadoutIdentity.json()).error.code, 'ACCOUNT_IDENTITY_MISMATCH');
  const putWithIdentityAssertion = await fetch(`${baseUrl}/v1/profile/loadout`, {
    method: 'PUT',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ account_id: 'someone-else', expected_revision: 0, slots: [] }),
  });
  assert.equal(putWithIdentityAssertion.status, 400);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1 }),
  });
  assert.equal(admission.status, 403);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: extractedSnapshot() }),
  });
  assert.equal(extraction.status, 403);
});

test('missing mission provider is an actionable unavailable error, never a fixture view', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const response = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(response.status, 503);
  const body = await response.json();
  assert.equal(body.error.code, 'MISSION_PROVIDER_UNAVAILABLE');
  assert.equal(body.error.retryable, true);
  assert.ok(body.error.correlation_id);
});

test('default local mission provider serves authored views without claiming runtime readiness', async (t) => {
  const f = fixture(t, { withLocalMissions: true });
  const baseUrl = await listen(f.server);
  const response = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  const bodyText = await response.text();
  assert.equal(response.status, 200, bodyText);
  const body = JSON.parse(bodyText);
  assert.equal(body.account_id, 'account-local');
  assert.equal(body.provider_id, 'proxima.shipboard-operations');
  assert.equal(body.missions.length, 12);
  assert.ok(body.missions.every((mission) => mission.status === 'Unavailable'
    && mission.unavailable_reason === 'RUNTIME_AUTHORITY_UNAVAILABLE'));
  const acceptance = await fetch(`${baseUrl}/v1/missions/shipboard-maintenance-bay-return/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'accept-unavailable-mission',
      expected_account_id: 'account-local',
    }),
  });
  assert.equal(acceptance.status, 409);
  assert.equal((await acceptance.json()).error.code, 'MISSION_NOT_AVAILABLE');
});

test('mission catalog rejects mismatched authored extraction binding as unconfigured', () => {
  const document = structuredClone(loadShipboardCatalog().document);
  const extraction = document.extractions.find((entry) => entry.map_id === 'ship_maintenance_bay');
  extraction.endpoint_id = 'ship_maintenance_bay.wrong_endpoint';
  const catalog = createShipboardMissionCatalog({ document });
  assert.equal(catalog.missions.get('shipboard-maintenance-bay-return').unavailable_reason,
    'EXTRACTION_ENDPOINTS_UNCONFIGURED');
  assert.equal(catalog.missions.get('shipboard-maintenance-bay-return').available, false);
});

test('mission views project the authored objective count', async (t) => {
  const document = structuredClone(loadShipboardCatalog().document);
  const mission = document.missions.find((entry) => entry.mission_id === 'shipboard-maintenance-bay-return');
  document.goals.find((entry) => entry.goal_id === mission.goal_id).required_count = 2;
  const f = fixture(t, { withLocalMissions: true, missionCatalog: createShipboardMissionCatalog({ document }) });
  const baseUrl = await listen(f.server);
  const response = await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  const result = await response.json();
  assert.equal(result.missions.find((entry) => entry.mission_id === mission.mission_id).objectives[0].required_count, 2);
});

test('pre-acceptance extraction cannot be granted retroactively or block acceptance', async (t) => {
  const sourceCatalog = loadShipboardMissionCatalog();
  const testCatalog = {
    ...sourceCatalog,
    missions: new Map([...sourceCatalog.missions].map(([id, mission]) => [
      id, { ...mission, available: true, unavailable_reason: null },
    ])),
  };
  const f = fixture(t, { withLocalMissions: true, missionCatalog: testCatalog });
  const baseUrl = await listen(f.server);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'before-accept-admission' }),
  });
  assert.equal(admission.status, 200);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: extractedSnapshot() }),
  });
  assert.equal(extraction.status, 200);
  assert.equal(f.store.getPendingMissionEvents('account-local')[0].eligibility_state, 'INELIGIBLE');
  const acceptance = await fetch(`${baseUrl}/v1/missions/shipboard-maintenance-bay-return/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'accept-after-extraction', expected_account_id: 'account-local' }),
  });
  assert.equal(acceptance.status, 200);
  assert.equal((await acceptance.json()).receipt.accepted, true);
  assert.equal(f.store.getPendingMissionEvents('account-local').length, 0);
  const replay = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: extractedSnapshot() }),
  });
  assert.equal((await replay.json()).replayed, true);
  const views = await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  const mission = (await views.json()).missions.find((entry) => entry.mission_id === 'shipboard-maintenance-bay-return');
  assert.equal(mission.status, 'Active');
  assert.equal(mission.objectives[0].committed_count, 0);
});

test('legacy unknown events are quarantined without blocking or granting later acceptance', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'legacy-admission' }),
  });
  assert.equal(admission.status, 200);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: extractedSnapshot() }),
  });
  assert.equal(extraction.status, 200);
  f.store.close();
  const legacy = new DatabaseSync(f.filename);
  legacy.exec(`DROP TABLE local_mission_event_eligibility;
    DROP TABLE local_session_lease; DROP TABLE local_custody_clock;
    DROP TABLE local_session_credential_history; DROP TABLE local_shot_effect_completions; DROP TABLE local_ammo_operations;
    DROP TABLE local_weapon_magazines; PRAGMA user_version = 12;`);
  legacy.close();
  const migrated = createLocalPlayerStore(f.filename);
  const sourceCatalog = loadShipboardMissionCatalog();
  const catalog = {
    ...sourceCatalog,
    missions: new Map([...sourceCatalog.missions].map(([id, mission]) => [
      id, { ...mission, available: true, unavailable_reason: null },
    ])),
  };
  const provider = createLocalMissionProvider({
    playerStore: migrated, progressionDatabasePath: join(f.directory, 'legacy-progress.sqlite'),
    localAuthenticator: f.authenticator, playerToken: PLAYER_TOKEN, serverToken: SERVER_TOKEN, catalog,
    ...testMissionAuthorities(catalog),
  });
  try {
    assert.equal(migrated.getPendingMissionEvents('account-local')[0].eligibility_state, 'UNKNOWN');
    const principal = f.authenticator.authenticate(PLAYER_TOKEN);
    const result = migrated.acceptMissionWithSecurityGate('account-local', () => provider.acceptMission({
      missionId: 'shipboard-maintenance-bay-return', idempotencyKey: 'legacy-accept', principal,
    }));
    assert.equal(result.ok, true);
    assert.equal(result.receipt.accepted, true);
    assert.equal(migrated.getPendingMissionEvents('account-local').length, 1);
    const views = await provider.getProviderViews({ accountId: 'account-local', principal });
    const mission = views.missions.find((entry) => entry.mission_id === 'shipboard-maintenance-bay-return');
    assert.equal(mission.status, 'Active');
    assert.equal(mission.objectives[0].committed_count, 0);
    assert.equal(migrated.getPendingMissionEvents('account-local')[0].eligibility_state, 'UNKNOWN');
  } finally {
    provider.close();
    migrated.close();
  }
});

test('eligibility resolution is locked and failed reads cannot commit extraction', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'eligibility-lock-admission' }),
  });
  assert.equal(admission.status, 200);
  const other = new DatabaseSync(f.filename);
  other.exec('PRAGMA busy_timeout = 0');
  const unbind = f.store.bindMissionEligibilityResolver(() => {
    assert.throws(() => other.exec('BEGIN IMMEDIATE'), /locked/i);
    throw new Error('progression database unavailable');
  });
  try {
    const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: extractedSnapshot() }),
    });
    assert.equal(extraction.status, 503);
    assert.equal((await extraction.json()).error.code, 'MISSION_PROGRESS_UNAVAILABLE');
    assert.equal(f.store.getPendingMissionEvents('account-local').length, 0);
    assert.equal(f.store.getExtractionStatus({
      raidId: 'raid-maintenance', principal: f.authenticator.authenticate(SERVER_TOKEN),
      result: extractedResult(), snapshot: extractedSnapshot(),
    }).state, 'UNKNOWN');
  } finally {
    unbind();
    other.close();
  }
});

test('shipboard mission catalog persists accepted goals and processes extraction through a durable outbox', async (t) => {
  const sourceCatalog = loadShipboardMissionCatalog();
  const testCatalog = {
    ...sourceCatalog,
    missions: new Map([...sourceCatalog.missions].map(([id, mission]) => [
      id,
      { ...mission, available: true, unavailable_reason: null },
    ])),
  };
  const f = fixture(t, { withLocalMissions: true, missionCatalog: testCatalog });
  const baseUrl = await listen(f.server);
  const missionId = 'shipboard-maintenance-bay-return';
  const before = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  const beforeText = await before.text();
  assert.equal(before.status, 200, beforeText);
  const available = JSON.parse(beforeText).missions.find((mission) => mission.mission_id === missionId);
  assert.equal(available.status, 'Available');
  assert.equal(available.map_id, 'ship_maintenance_bay');

  const staleIdentity = await fetch(`${baseUrl}/v1/missions/${missionId}/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'accept-maintenance-mission',
      expected_account_id: 'changed-account',
    }),
  });
  assert.equal(staleIdentity.status, 409);
  assert.equal((await staleIdentity.json()).error.code, 'ACCOUNT_IDENTITY_MISMATCH');

  const accepted = await fetch(`${baseUrl}/v1/missions/${missionId}/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'accept-maintenance-mission',
      expected_account_id: 'account-local',
    }),
  });
  assert.equal(accepted.status, 200);
  const acceptance = await accepted.json();
  assert.equal(acceptance.account_id, 'account-local');
  assert.equal(acceptance.receipt.accepted, true);

  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'mission-admission-1' }),
  });
  assert.equal(admission.status, 200);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: extractedResult(),
      snapshot: extractedSnapshot(),
    }),
  });
  assert.equal(extraction.status, 200);

  const pendingEvent = f.store.getPendingMissionEvents('account-local')[0];
  assert.equal(pendingEvent.eligibility_state, 'ELIGIBLE');
  assert.equal(pendingEvent.goal_id, 'mission-maintenance-bay-return');
  assert.equal(pendingEvent.goal_version, 1);
  assert.ok(pendingEvent.acceptance_id);
  const maintenanceMission = testCatalog.missions.get(missionId);
  maintenanceMission.available = false;
  await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(f.store.getPendingMissionEvents('account-local').length, 1);
  maintenanceMission.available = true;
  f.store.acknowledgeMissionEvent = () => { throw new Error('simulated crash before outbox acknowledgement'); };
  const interrupted = await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(interrupted.status, 500);
  delete f.store.acknowledgeMissionEvent;
  assert.equal(f.store.getPendingMissionEvents('account-local').length, 1);
  const recoveredStore = createLocalPlayerStore(f.filename);
  const recoveredProvider = createLocalMissionProvider({
    playerStore: recoveredStore,
    progressionDatabasePath: join(f.directory, 'mission-progress.sqlite'),
    localAuthenticator: f.authenticator,
    playerToken: PLAYER_TOKEN,
    serverToken: SERVER_TOKEN,
    catalog: testCatalog,
    ...testMissionAuthorities(testCatalog),
  });
  try {
    const recovered = await recoveredProvider.getProviderViews({
      accountId: 'account-local', principal: f.authenticator.authenticate(PLAYER_TOKEN),
    });
    const recoveredMission = recovered.missions.find((mission) => mission.mission_id === missionId);
    assert.equal(recoveredMission.status, 'Completed');
    assert.equal(recoveredMission.objectives[0].committed_count, 1);
    assert.equal(recoveredStore.getPendingMissionEvents('account-local').length, 0);
  } finally {
    recoveredProvider.close();
    recoveredStore.close();
  }
  const after = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(after.status, 200);
  const completed = (await after.json()).missions.find((mission) => mission.mission_id === missionId);
  assert.equal(completed.status, 'Completed');
  assert.equal(completed.objectives[0].committed_count, 1);
});

test('readiness verifies a mode-matching bearer and reports unavailable capabilities', async (t) => {
  const f = fixture(t);
  const baseUrl = await listen(f.server);
  const missingCredential = await fetch(`${baseUrl}/v1/health/ready`);
  assert.equal(missingCredential.status, 401);
  const response = await fetch(`${baseUrl}/v1/health/ready`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(response.status, 200);
  const body = await response.json();
  assert.equal(body.mode, 'local-listen-server');
  assert.equal(body.capabilities.loadout, true);
  assert.equal(body.capabilities.mission_provider_views, false);
  assert.equal(body.capabilities.raid_admission, true);
  assert.equal(body.capabilities.npc_death_authority, true);
  assert.equal(body.capabilities.npc_loot_custody, true);
  assert.equal(body.capabilities.npc_loot_claims, true);
});

test('local NPC death authority commits corpse equipment and supports durable idempotent claims', async (t) => {
  const gameplayCatalog = loadShipboardCatalog();
  const f = fixture(t, { gameplayCatalog });
  const baseUrl = await listen(f.server);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'admission-request-1' }),
  });
  assert.equal(admission.status, 200);
  const missingEquipmentSnapshot = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      event_id: '10000000000000000000000000000009',
      raid_instance_id: '00000000000000000000000000000001',
      victim: { entity_id: '20000000000000000000000000000009', role: 'Combatant' },
      instigator_player_id: 'participant_player-1',
      weapon: { instance_id: '30000000000000000000000000000001', definition_id: 'rifle-1' },
      damage: 50,
      final_damage_source: 'BallisticHitscan',
    }),
  });
  assert.equal(missingEquipmentSnapshot.status, 400);

  const event = {
    schema_version: 1,
    event_id: '10000000000000000000000000000001',
    raid_instance_id: '00000000000000000000000000000001',
    victim: { entity_id: '20000000000000000000000000000001', role: 'Combatant' },
    instigator_player_id: 'participant_player-1',
    weapon: { instance_id: '30000000000000000000000000000001', definition_id: 'rifle-1' },
    damage: 50,
    final_damage_source: 'BallisticHitscan',
    equipment_items: [{
      schemaVersion: 1,
      instanceId: '40000000000000000000000000000001',
      definitionId: gameplayCatalog.document.encounters[0].weapon_definition_id,
      quantity: 1,
      provenance: {
        raidInstanceId: '00000000000000000000000000000001',
        source: 'NpcEquipment',
        transferHistory: [],
      },
    }],
  };
  const first = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(event),
  });
  assert.equal(first.status, 200);
  const receipt = await first.json();
  assert.equal(receipt.claim_available, true);
  assert.equal(receipt.snapshot_revision, 1);
  assert.match(receipt.corpse_container_id, /^[0-9a-f]{32}$/);
  assert.match(receipt.loot_custody_id, /^[0-9a-f]{32}$/);
  assert.deepEqual(receipt.items, event.equipment_items);
  const replay = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(event),
  });
  assert.equal(replay.status, 200);
  const replayReceipt = await replay.json();
  assert.equal(replayReceipt.replayed, true);
  assert.deepEqual(replayReceipt.items, event.equipment_items);

  const custodyPath = `/v1/raids/raid-maintenance/corpses/${receipt.loot_custody_id}`;
  const initialCustodyResponse = await fetch(`${baseUrl}${custodyPath}`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(initialCustodyResponse.status, 200);
  assert.deepEqual((await initialCustodyResponse.json()).items, event.equipment_items);
  const playerCannotReadCorpse = await fetch(`${baseUrl}${custodyPath}`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(playerCannotReadCorpse.status, 403);

  const operationId = '50000000000000000000000000000001';
  const claimBody = {
    schema_version: 1,
    operation_id: operationId,
    participant_id: 'participant_player-1',
    expected_revision: 1,
    source_container_id: receipt.corpse_container_id,
    destination_container_id: '70000000000000000000000000000001',
    item: {
      ...event.equipment_items[0],
      provenance: {
        ...event.equipment_items[0].provenance,
        transferHistory: [operationId],
      },
    },
  };
  const claimResponse = await fetch(`${baseUrl}${custodyPath}/claims`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(claimBody),
  });
  assert.equal(claimResponse.status, 409);
  assert.equal((await claimResponse.json()).error.code, 'LOOT_OPERATION_NOT_REGISTERED');
  const operationsPath = `${baseUrl}/v1/raids/raid-maintenance/participants/${claimBody.participant_id}/loot-operations`;
  const registerResponse = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      source_kind: 'NpcEquipment',
      custody_id: receipt.loot_custody_id,
      request: claimBody,
    }),
  });
  assert.equal(registerResponse.status, 200, await registerResponse.clone().text());
  const committedResponse = await fetch(`${baseUrl}${custodyPath}/claims`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(claimBody),
  });
  assert.equal(committedResponse.status, 200);
  const claimReceipt = await committedResponse.json();
  assert.equal(claimReceipt.status, 'Committed');
  assert.equal(claimReceipt.committed_custody_revision, 2);
  assert.deepEqual(claimReceipt.item, claimBody.item);
  const unavailableRecovery = await fetch(`${baseUrl}/v1/raids/raid-maintenance/inventory`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(unavailableRecovery.status, 503);
  assert.equal((await unavailableRecovery.json()).error.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');

  const claimedCustodyResponse = await fetch(`${baseUrl}${custodyPath}`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(claimedCustodyResponse.status, 200);
  const claimedCustody = await claimedCustodyResponse.json();
  assert.equal(claimedCustody.snapshot_revision, 2);
  assert.equal(claimedCustody.claim_available, false);
  assert.deepEqual(claimedCustody.items, []);

  const claimReplayResponse = await fetch(`${baseUrl}${custodyPath}/claims`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(claimBody),
  });
  assert.equal(claimReplayResponse.status, 200);
  const claimReplay = await claimReplayResponse.json();
  assert.equal(claimReplay.replayed, true);
  assert.equal(claimReplay.committed_custody_revision, 2);
  const operationPayloadConflict = await fetch(`${baseUrl}${custodyPath}/claims`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      ...claimBody,
      destination_container_id: '70000000000000000000000000000002',
    }),
  });
  assert.equal(operationPayloadConflict.status, 409);
  assert.equal((await operationPayloadConflict.json()).error.code, 'LOOT_OPERATION_CONFLICT');

  const corpseStatus = await fetch(`${baseUrl}/v1/raids/raid-maintenance/loot-operations/${operationId}`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(corpseStatus.status, 200);
  const committedCorpseStatus = await corpseStatus.json();
  assert.equal(committedCorpseStatus.source_kind, 'NpcEquipment');
  const scopedCorpseStatus = await fetch(`${operationsPath}/${operationId}`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(scopedCorpseStatus.status, 200);
  assert.deepEqual(await scopedCorpseStatus.json(), committedCorpseStatus);
  const staleClaimResponse = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      source_kind: 'NpcEquipment',
      custody_id: receipt.loot_custody_id,
      request: {
        ...claimBody,
        operation_id: '50000000000000000000000000000002',
        expected_revision: 1,
        item: {
          ...event.equipment_items[0],
          provenance: {
            ...event.equipment_items[0].provenance,
            transferHistory: ['50000000000000000000000000000002'],
          },
        },
      },
    }),
  });
  assert.equal(staleClaimResponse.status, 409);
  assert.equal((await staleClaimResponse.json()).error.code, 'STALE_CORPSE_REVISION');

  const civilian = {
    ...event,
    event_id: '10000000000000000000000000000002',
    victim: { entity_id: '20000000000000000000000000000002', role: 'Civilian' },
    equipment_items: [],
  };
  const civilianResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(civilian),
  });
  assert.equal(civilianResponse.status, 200);
  const consequence = await civilianResponse.json();
  assert.ok(consequence.consequence_id);
  const incidentResponse = await fetch(`${baseUrl}/v1/profile/security-incidents`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(incidentResponse.status, 200);
  const securityProfile = await incidentResponse.json();
  assert.equal(securityProfile.incidents.length, 1);
  assert.equal(securityProfile.probation.status, 'ACTIVE');
  assert.equal(securityProfile.probation.effect, 'MISSION_ACCEPTANCE_SUSPENDED');
  assert.equal(securityProfile.probation.consequence_id, consequence.consequence_id);
  assert.equal(securityProfile.probation.recovery_condition,
    'SUCCESSFUL_EXTRACTION_IN_LATER_RAID');
  const unauthorizedSecurityProfile = await fetch(`${baseUrl}/v1/profile/security-incidents`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(unauthorizedSecurityProfile.status, 403);
  const conflict = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ ...civilian, damage: 51 }),
  });
  assert.equal(conflict.status, 409);
  assert.equal((await conflict.json()).error.code, 'DEATH_EVENT_CONFLICT');

  const result = {
    ...extractedResult(),
    idempotencyKey: 'corpse-loot-extraction',
  };
  const snapshot = {
    ...extractedSnapshot(),
    items: [claimBody.item],
  };
  const extractionResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result, snapshot }),
  });
  assert.equal(extractionResponse.status, 503);
  assert.equal((await extractionResponse.json()).error.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');
  const omittedWeaponResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result, snapshot: { ...snapshot, items: [] } }),
  });
  assert.equal(omittedWeaponResponse.status, 503);
  assert.equal((await omittedWeaponResponse.json()).error.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');
  assert.equal(f.store.getSecurityProbation('account-local').status, 'ACTIVE');

  await new Promise((resolve) => f.server.close(resolve));
  f.store.close();
  const reopened = createLocalPlayerStore(f.filename, { catalog: gameplayCatalog });
  const recovered = reopened.recordNpcDeath({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    event: civilian,
  });
  assert.equal(recovered.replayed, true);
  assert.equal(recovered.consequence_id, consequence.consequence_id);
  assert.equal(reopened.getSecurityIncidents('account-local').length, 1);
  assert.equal(reopened.getSecurityProbation('account-local').status, 'ACTIVE');
  const recoveredClaim = reopened.claimNpcCorpseItem({
    raidId: 'raid-maintenance',
    custodyId: receipt.loot_custody_id,
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    operationId,
    participantId: claimBody.participant_id,
    expectedRevision: claimBody.expected_revision,
    sourceContainerId: claimBody.source_container_id,
    destinationContainerId: claimBody.destination_container_id,
    item: claimBody.item,
  });
  assert.equal(recoveredClaim.replayed, true);
  assert.equal(recoveredClaim.committed_custody_revision, 2);
  reopened.close();
});

test('civilian probation blocks mission acceptance until successful extraction in a later raid', async (t) => {
  const catalog = loadShipboardMissionCatalog();
  const missionCatalog = {
    ...catalog,
    missions: new Map([...catalog.missions].map(([id, mission]) => [
      id, { ...mission, available: true, unavailable_reason: null },
    ])),
  };
  const f = fixture(t, { withLocalMissions: true, missionCatalog });
  const baseUrl = await listen(f.server);
  const initialProfile = await fetch(`${baseUrl}/v1/profile/security-incidents`, {
    headers: headers(PLAYER_TOKEN),
  });
  const initialProbation = (await initialProfile.json()).probation;
  assert.equal(initialProbation.status, 'CLEARED');
  assert.equal(initialProbation.effect, 'NONE');
  assert.equal(initialProbation.consequence_id, null);
  const activeMissionId = 'shipboard-transit-concourse-return';
  const existingAcceptance = await fetch(`${baseUrl}/v1/missions/${activeMissionId}/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'existing-mission-acceptance',
      expected_account_id: 'account-local',
    }),
  });
  assert.equal(existingAcceptance.status, 200);
  const initialViews = await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  const initialActive = (await initialViews.json()).missions.find((mission) => mission.mission_id === activeMissionId);
  assert.equal(initialActive.status, 'Active');
  const admissionResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'probation-source-admission' }),
  });
  assert.equal(admissionResponse.status, 200);
  const admission = await admissionResponse.json();
  const civilian = {
    schema_version: 1,
    event_id: '11000000000000000000000000000001',
    raid_instance_id: admission.raid_instance_id,
    victim: { entity_id: '22000000000000000000000000000001', role: 'Civilian' },
    instigator_player_id: admission.participant_id,
    weapon: { instance_id: '33000000000000000000000000000001', definition_id: 'test-weapon' },
    damage: 50,
    final_damage_source: 'BallisticHitscan',
    equipment_items: [],
  };
  const unattributed = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ ...civilian, instigator_player_id: null }),
  });
  assert.equal(unattributed.status, 400);
  const unattributedError = (await unattributed.json()).error;
  assert.equal(unattributedError.code, 'INVALID_DEATH_EVENT');
  assert.equal(unattributedError.retryable, false);
  assert.deepEqual(f.store.getSecurityIncidents('account-local'), []);
  assert.equal(f.store.getSecurityProbation('account-local').status, 'CLEARED');
  const deathResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(civilian),
  });
  assert.equal(deathResponse.status, 200, await deathResponse.clone().text());
  const deathReceipt = await deathResponse.json();
  assert.deepEqual(Object.keys(deathReceipt).sort(), ['consequence_id', 'event_id', 'ok', 'replayed']);
  assert.equal(deathReceipt.event_id, civilian.event_id);
  assert.equal(deathReceipt.replayed, false);
  const persisted = new DatabaseSync(f.filename);
  try {
    persisted.prepare('UPDATE local_npc_deaths SET receipt_json = ? WHERE event_id = ?')
      .run(JSON.stringify({ ...deathReceipt, consequence: { status: 'ACTIVE' } }), civilian.event_id);
  } finally {
    persisted.close();
  }
  const legacyReplay = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(civilian),
  });
  assert.equal(legacyReplay.status, 200);
  assert.deepEqual(await legacyReplay.json(), { ...deathReceipt, replayed: true });

  const gatedViewsResponse = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(gatedViewsResponse.status, 200);
  const gatedViews = await gatedViewsResponse.json();
  assert.equal(gatedViews.security_probation.status, 'ACTIVE');
  assert.equal(gatedViews.security_probation.active, true);
  assert.equal(gatedViews.security_probation.consequence_id, deathReceipt.consequence_id);
  assert.equal(gatedViews.security_probation.effect, 'MISSION_ACCEPTANCE_SUSPENDED');
  assert.equal(gatedViews.security_probation.reason, 'committed_player_attributed_civilian_death');
  assert.equal(gatedViews.security_probation.recovery_requirement,
    'distinct_raid_admitted_not_before_latest_death');
  const loadoutDuringProbation = await (await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.deepEqual(loadoutDuringProbation.security_probation, gatedViews.security_probation);
  for (const mission of gatedViews.missions) {
    assert.equal(mission.available, false);
    assert.equal(mission.unavailable_reason, 'SECURITY_PROBATION_ACTIVE');
  }
  const gatedActive = gatedViews.missions.find((mission) => mission.mission_id === activeMissionId);
  assert.equal(gatedActive.status, 'Active');
  assert.deepEqual(gatedActive.objectives, initialActive.objectives);

  const missionUrl = `${baseUrl}/v1/missions/shipboard-maintenance-bay-return/accept`;
  const acceptRequest = () => fetch(missionUrl, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'mission-acceptance-probation',
      expected_account_id: 'account-local',
    }),
  });
  const blocked = await acceptRequest();
  assert.equal(blocked.status, 409);
  assert.equal((await blocked.json()).error.code, 'SECURITY_PROBATION_ACTIVE');

  const sameRaidExtraction = f.store.settleExtraction({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    result: { ...extractedResult(), raidInstanceId: admission.raid_instance_id },
    snapshot: { ...extractedSnapshot(), raidInstanceId: admission.raid_instance_id, items: [] },
  });
  assert.equal(sameRaidExtraction.ok, true);
  assert.equal(f.store.getSecurityProbation('account-local').status, 'ACTIVE');

  const laterRaidInstanceId = '00000000000000000000000000000002';
  const laterAdmission = f.store.recordAdmission({
    raid_id: 'raid-maintenance',
    raid_instance_id: laterRaidInstanceId,
    participant_id: admission.participant_id,
    idempotency_key: 'probation-later-admission',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'probation-later-admission-record',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  });
  assert.equal(laterAdmission.ok, true);
  const secondCivilian = {
    ...civilian,
    event_id: '11000000000000000000000000000002',
    raid_instance_id: laterRaidInstanceId,
    victim: { entity_id: '22000000000000000000000000000002', role: 'Civilian' },
  };
  const secondDeath = f.store.recordNpcDeath({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    event: secondCivilian,
  });
  assert.equal(secondDeath.ok, true);
  const laterExtraction = f.store.settleExtraction({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    result: {
      ...extractedResult(),
      raidInstanceId: laterRaidInstanceId,
      lootSnapshotRef: 'probation-later-snapshot',
      idempotencyKey: 'probation-later-extraction',
    },
    snapshot: {
      ...extractedSnapshot(),
      raidInstanceId: laterRaidInstanceId,
      reference: 'probation-later-snapshot',
      items: [],
    },
  });
  assert.equal(laterExtraction.ok, true);
  assert.equal(f.store.getSecurityProbation('account-local').status, 'ACTIVE');
  assert.equal(f.store.getSecurityProbation('account-local').consequence_id, secondDeath.consequence_id);
  const thirdRaidInstanceId = '00000000000000000000000000000003';
  assert.equal(f.store.recordAdmission({
    raid_id: 'raid-maintenance',
    raid_instance_id: thirdRaidInstanceId,
    participant_id: admission.participant_id,
    idempotency_key: 'probation-third-admission',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'probation-third-admission-record',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  }).ok, true);
  const recoveryResult = {
    ...extractedResult(),
    raidInstanceId: thirdRaidInstanceId,
    lootSnapshotRef: 'probation-recovery-snapshot',
    idempotencyKey: 'probation-recovery-extraction',
  };
  const recoverySnapshot = {
    ...extractedSnapshot(),
    raidInstanceId: thirdRaidInstanceId,
    reference: 'probation-recovery-snapshot',
    items: [],
  };
  const recovery = f.store.settleExtraction({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    result: recoveryResult,
    snapshot: recoverySnapshot,
  });
  assert.equal(recovery.ok, true);
  const recoveryReplay = f.store.settleExtraction({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    result: recoveryResult,
    snapshot: recoverySnapshot,
  });
  assert.equal(recoveryReplay.replayed, true);
  const probation = f.store.getSecurityProbation('account-local');
  assert.equal(probation.status, 'CLEARED');
  assert.equal(probation.effect, 'NONE');
  assert.equal(probation.cleared_in_raid_instance_id, thirdRaidInstanceId);
  const replayDeath = f.store.recordNpcDeath({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    event: civilian,
  });
  assert.equal(replayDeath.replayed, true);
  assert.equal(f.store.getSecurityProbation('account-local').status, 'CLEARED');
  const replayResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(civilian),
  });
  assert.equal(replayResponse.status, 200);
  assert.deepEqual(await replayResponse.json(), { ...deathReceipt, replayed: true });

  const allowed = await acceptRequest();
  assert.equal(allowed.status, 200, await allowed.clone().text());
  assert.equal((await allowed.json()).receipt.accepted, true);
  const recoveredViewsResponse = await fetch(`${baseUrl}/v1/missions/provider-views`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(recoveredViewsResponse.status, 200);
  const recoveredViews = await recoveredViewsResponse.json();
  assert.equal(recoveredViews.security_probation.status, 'CLEARED');
  assert.equal(recoveredViews.missions.find((mission) =>
    mission.mission_id === 'shipboard-maintenance-bay-return').available, true);
});

test('probation view gating preserves mission lifecycle and objective progress', async (t) => {
  const missions = ['Active', 'Completed', 'Unavailable'].map((status, index) => ({
    mission_id: `mission-${index}`,
    provider_id: 'test-provider',
    title: `Mission ${index}`,
    status,
    available: status !== 'Unavailable',
    unavailable_reason: status === 'Unavailable' ? 'RUNTIME_AUTHORITY_UNAVAILABLE' : null,
    objectives: [{ description: 'Objective', committed_count: index, required_count: 2, status }],
  }));
  const f = fixture(t, {
    missionProvider: { async getProviderViews() { return { provider_id: 'test-provider', missions }; } },
  });
  const baseUrl = await listen(f.server);
  const admissionResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'view-gate-admission' }),
  });
  assert.equal(admissionResponse.status, 200);
  const admission = await admissionResponse.json();
  const death = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      event_id: '11000000000000000000000000000005',
      raid_instance_id: admission.raid_instance_id,
      victim: { entity_id: '22000000000000000000000000000005', role: 'Civilian' },
      instigator_player_id: admission.participant_id,
      weapon: { instance_id: '33000000000000000000000000000005', definition_id: 'test-weapon' },
      damage: 50,
      final_damage_source: 'BallisticHitscan',
      equipment_items: [],
    }),
  });
  assert.equal(death.status, 200);
  const response = await fetch(`${baseUrl}/v1/missions/provider-views`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(response.status, 200);
  assert.deepEqual((await response.json()).missions, missions.map((mission) => ({
    ...mission,
    available: false,
    unavailable_reason: 'SECURITY_PROBATION_ACTIVE',
  })));
});

test('external mission acceptance fails closed rather than racing probation', async (t) => {
  let called = false;
  const f = fixture(t, {
    missionProvider: {
      async acceptMission() { called = true; return { ok: true }; },
    },
  });
  const baseUrl = await listen(f.server);
  const response = await fetch(`${baseUrl}/v1/missions/shipboard-maintenance-bay-return/accept`, {
    method: 'POST',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      idempotency_key: 'external-accept',
      expected_account_id: 'account-local',
    }),
  });
  assert.equal(response.status, 503);
  assert.equal((await response.json()).error.code, 'MISSION_ACCEPTANCE_ATOMIC_GATE_UNAVAILABLE');
  assert.equal(called, false);
});

test('probation gate holds the same SQLite write lock used by civilian death commits', (t) => {
  const f = fixture(t);
  const other = new DatabaseSync(f.filename);
  other.exec('PRAGMA busy_timeout = 0');
  try {
    let callbackRan = false;
    const result = f.store.acceptMissionWithSecurityGate('account-local', () => {
      callbackRan = true;
      assert.throws(() => other.exec('BEGIN IMMEDIATE'), /locked/i);
      return { ok: true };
    });
    assert.equal(result.ok, true);
    assert.equal(callbackRan, true);
    other.exec('BEGIN IMMEDIATE');
    let calledWhileLocked = false;
    assert.throws(() => f.store.acceptMissionWithSecurityGate('account-local', () => {
      calledWhileLocked = true;
      return { ok: true };
    }), /locked/i);
    assert.equal(calledWhileLocked, false);
    other.exec('ROLLBACK');
  } finally {
    other.close();
  }
});

test('canonical catalog initializes durable starter loadout and static loot recovery', async (t) => {
  const gameplayCatalog = loadShipboardCatalog();
  const f = fixture(t, { gameplayCatalog });
  const firstGrant = f.store.ensureStarterGrant('account-local');
  const grantReplay = f.store.ensureStarterGrant('account-local');
  assert.equal(firstGrant.ok, true);
  assert.equal(grantReplay.replayed, true);
  assert.deepEqual(grantReplay.items.map((item) => item.instance_id),
    firstGrant.items.map((item) => item.instance_id));

  const baseUrl = await listen(f.server);
  const profileResponse = await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(profileResponse.status, 200);
  const profile = await profileResponse.json();
  assert.equal(profile.catalog_id, gameplayCatalog.catalogId);
  assert.equal(profile.catalog_version, gameplayCatalog.catalogVersion);
  assert.equal(profile.stash_capacity_slots, 20);
  assert.equal(profile.stash.length, 4);
  assert.equal(profile.loadout_items.length, 4);
  assert.equal(profile.supported_slots.length, 4);
  assert.equal(new Set(profile.stash.map((item) => item.instance_id)).size, 4);

  const raidsResponse = await fetch(`${baseUrl}/v1/catalog/raids`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(raidsResponse.status, 200);
  const raidCatalog = await raidsResponse.json();
  assert.equal(raidCatalog.account_id, 'account-local');
  assert.equal(raidCatalog.catalog_id, gameplayCatalog.catalogId);
  assert.equal(raidCatalog.catalog_version, gameplayCatalog.catalogVersion);
  assert.equal(raidCatalog.maps.length, 12);
  const mapIds = raidCatalog.maps.map((entry) => entry.map_id);
  for (const coreMap of ['ship_maintenance_bay', 'ship_reclamation_plant', 'ship_transit_concourse']) {
    assert.ok(mapIds.includes(coreMap));
  }
  assert.ok(raidCatalog.maps.every((entry) => typeof entry.display_name === 'string'
    && typeof entry.tier === 'string'
    && Number.isSafeInteger(entry.recommended_level)
    && typeof entry.size_km === 'number'
    && Number.isSafeInteger(entry.stories)
    && Number.isSafeInteger(entry.boss_count)
    && !Object.hasOwn(entry, 'map_package')));
  assert.equal((await fetch(`${baseUrl}/v1/catalog/raids`, { headers: headers(SERVER_TOKEN) })).status, 403);

  const catalogResponse = await fetch(`${baseUrl}/v1/catalog/gameplay`, {
    headers: headers(PLAYER_TOKEN),
  });
  assert.equal(catalogResponse.status, 200);
  const publicCatalog = await catalogResponse.json();
  assert.equal(publicCatalog.account_id, 'account-local');
  assert.equal(publicCatalog.catalog_version, profile.catalog_version);
  assert.equal(publicCatalog.icon_manifest_id, 'proxima.shipboard.item_icons');
  assert.equal(publicCatalog.icon_manifest_version, '1.2.0');
  assert.equal(publicCatalog.items.length, gameplayCatalog.items.size);
  assert.ok(publicCatalog.items.every((item) => typeof item.icon_key === 'string'
    && /^icon\.shipboard\.[a-z0-9][a-z0-9_]*\.v1$/.test(item.icon_key)));
  assert.equal(new Set(publicCatalog.items.map((item) => item.icon_key)).size, gameplayCatalog.items.size);
  assert.equal(publicCatalog.items.find((item) => item.definition_id
    === 'shipboard.weapon.pressure_rivet_carbine').weapon.rewind_policy, 'none');
  assert.equal(publicCatalog.items.find((item) => item.definition_id
    === 'shipboard.weapon.pressure_rivet_carbine').icon_key, 'icon.shipboard.pressure_rivet_carbine.v1');
  assert.ok(!JSON.stringify(publicCatalog).includes('content/game/icons'));
  assert.ok(!JSON.stringify(publicCatalog).includes('/Game/ShipArt/ItemIcons'));
  assert.equal(profile.security_probation.active, false);
  assert.equal(profile.security_probation.consequence_id, null);
  assert.equal(profile.security_probation.effect, 'NONE');
  assert.equal(profile.security_probation.reason, null);
  assert.equal(profile.security_probation.recovery_requirement,
    'distinct_raid_admitted_not_before_latest_death');

  const admissionResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'catalog-admission-1' }),
  });
  assert.equal(admissionResponse.status, 200);
  const admission = await admissionResponse.json();
  assert.equal(admission.catalog_id, gameplayCatalog.catalogId);
  assert.equal(admission.catalog_version, gameplayCatalog.catalogVersion);
  assert.equal(admission.loadout_items.length, 4);
  assert.ok(admission.loadout_items.every((item) => item.slot_id));
  assert.equal(admission.weapon_state_verified, true);
  assert.equal(admission.magazines.length, 1);
  const starterWeapon = admission.loadout_items.find((entry) => entry.slot_id === 'weapon_primary');
  const starterWeaponDef = gameplayCatalog.items.get(starterWeapon.definition_id);
  assert.deepEqual(admission.magazines[0], {
    weapon_instance_id: starterWeapon.instance_id,
    ammo_definition_id: starterWeaponDef.weapon.ammo_definition_id,
    capacity: starterWeaponDef.weapon.capacity,
    loaded_rounds: starterWeaponDef.weapon.initial_ammo,
    revision: 1,
  });
  const activeAdmission = await fetch(`${baseUrl}/v1/raids/active-admission`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(activeAdmission.status, 200);
  const resumedAdmission = await activeAdmission.json();
  assert.equal(resumedAdmission.raid_instance_id, admission.raid_instance_id);
  assert.equal(resumedAdmission.idempotency_key, 'catalog-admission-1');
  assert.deepEqual(resumedAdmission.loadout_items, admission.loadout_items);
  assert.equal(resumedAdmission.weapon_state_verified, true);
  assert.deepEqual(resumedAdmission.magazines, admission.magazines);

  const mismatchedCatalogSave = await fetch(`${baseUrl}/v1/profile/loadout`, {
    method: 'PUT',
    headers: headers(PLAYER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      expected_revision: profile.revision,
      expected_account_id: 'account-local',
      expected_catalog_version: '0.0.0',
      slots: [],
    }),
  });
  assert.equal(mismatchedCatalogSave.status, 409);
  assert.equal((await mismatchedCatalogSave.json()).error.code, 'CATALOG_VERSION_CONFLICT');

  const lootId = 'shipboard.loot.maintenance_primary_parcel';
  const openPath = `${baseUrl}/v1/raids/raid-maintenance/loot-sources/${lootId}/open`;
  const openBody = { schema_version: 1, idempotency_key: 'world-loot-open-1' };
  const openedResponse = await fetch(openPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(openBody),
  });
  assert.equal(openedResponse.status, 200);
  const opened = await openedResponse.json();
  assert.equal(opened.loot_id, lootId);
  assert.equal(opened.map_id, 'ship_maintenance_bay');
  assert.match(opened.container_id, /^[0-9a-f]{32}$/);
  assert.match(opened.custody_id, /^[0-9a-f]{32}$/);
  assert.match(opened.loot_custody_id, /^[0-9a-f]{32}$/);
  assert.equal(opened.custody_id, opened.loot_custody_id);
  assert.equal(opened.items.length, 3);
  assert.ok(opened.items.every((item) => item.provenance.source === 'WorldLoot'));

  const openReplay = await fetch(openPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(openBody),
  });
  assert.equal(openReplay.status, 200);
  const replayedSource = await openReplay.json();
  assert.equal(replayedSource.replayed, true);
  assert.match(replayedSource.container_id, /^[0-9a-f]{32}$/);
  assert.match(replayedSource.custody_id, /^[0-9a-f]{32}$/);
  assert.match(replayedSource.loot_custody_id, /^[0-9a-f]{32}$/);
  assert.equal(replayedSource.custody_id, replayedSource.loot_custody_id);
  assert.equal(replayedSource.custody_id, opened.custody_id);
  assert.deepEqual(replayedSource.items, opened.items);

  const operationId = 'a1000000000000000000000000000001';
  const item = opened.items[0];
  const unknownOperationId = 'a1000000000000000000000000000002';
  const unknownOperationStatus = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/loot-operations/${unknownOperationId}`,
    { headers: headers(SERVER_TOKEN) },
  );
  assert.equal(unknownOperationStatus.status, 200);
  const unknown = await unknownOperationStatus.json();
  assert.deepEqual(Object.keys(unknown).sort(), ['ok', 'status', 'operation_id', 'raid_id'].sort());
  assert.equal(unknown.status, 'Unknown');
  assert.equal(unknown.operation_id, unknownOperationId);
  assert.equal(unknown.raid_id, 'raid-maintenance');
  const scopedUnknownResponse = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/participants/${admission.participant_id}/loot-operations/${unknownOperationId}`,
    { headers: headers(SERVER_TOKEN) },
  );
  assert.equal(scopedUnknownResponse.status, 200);
  assert.deepEqual(await scopedUnknownResponse.json(), unknown);
  const unadmittedParticipantResponse = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/participants/unadmitted-player/loot-operations/${unknownOperationId}`,
    { headers: headers(SERVER_TOKEN) },
  );
  assert.equal(unadmittedParticipantResponse.status, 403);
  const playerScopedStatusResponse = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/participants/${admission.participant_id}/loot-operations/${unknownOperationId}`,
    { headers: headers(PLAYER_TOKEN) },
  );
  assert.equal(playerScopedStatusResponse.status, 403);
  const claimBody = {
    schema_version: 1,
    operation_id: operationId,
    participant_id: admission.participant_id,
    expected_revision: opened.snapshot_revision,
    source_container_id: opened.container_id,
    destination_container_id: 'a2000000000000000000000000000001',
    item: {
      ...item,
      provenance: {
        ...item.provenance,
        transferHistory: [operationId],
      },
    },
  };
  const operationsPath = `${baseUrl}/v1/raids/raid-maintenance/participants/${admission.participant_id}/loot-operations`;
  const claimPath = `${baseUrl}/v1/raids/raid-maintenance/loot-custodies/${opened.custody_id}/claims`;
  const unregisteredWorldClaim = await fetch(claimPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(claimBody),
  });
  assert.equal(unregisteredWorldClaim.status, 409);
  assert.equal((await unregisteredWorldClaim.json()).error.code, 'LOOT_OPERATION_NOT_REGISTERED');
  const registerBody = {
    schema_version: 1,
    source_kind: 'WorldLoot',
    custody_id: opened.custody_id,
    request: claimBody,
  };
  const registeredResponse = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(registerBody),
  });
  assert.equal(registeredResponse.status, 200, await registeredResponse.clone().text());
  const registered = await registeredResponse.json();
  assert.equal(registered.raid_instance_id, admission.raid_instance_id);
  assert.equal(registered.participant_id, admission.participant_id);
  assert.equal(registered.operations.length, 1);
  assert.deepEqual(Object.keys(registered.operations[0]).sort(), [
    'source_kind', 'custody_id', 'status', 'request', 'receipt', 'mutation_applied',
  ].sort());
  assert.equal(registered.operations[0].status, 'Pending');
  assert.deepEqual(registered.operations[0].request, claimBody);
  assert.equal(registered.operations[0].receipt, null);
  assert.equal(registered.operations[0].mutation_applied, false);
  const pendingStatus = await fetch(`${operationsPath}/${operationId}`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(pendingStatus.status, 409);
  assert.equal((await pendingStatus.json()).error.code, 'LOOT_OPERATION_PENDING');
  const prematureAck = await fetch(`${operationsPath}/${operationId}/reconciled`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1 }),
  });
  assert.equal(prematureAck.status, 409);
  assert.equal((await prematureAck.json()).error.code, 'LOOT_OPERATION_PENDING');

  const registerReplay = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(registerBody),
  });
  assert.equal(registerReplay.status, 200);
  assert.deepEqual((await registerReplay.json()).operations, registered.operations);
  const conflictRegistration = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      ...registerBody,
      request: { ...claimBody, destination_container_id: 'a2000000000000000000000000000002' },
    }),
  });
  assert.equal(conflictRegistration.status, 409);
  assert.equal((await conflictRegistration.json()).error.code, 'LOOT_OPERATION_CONFLICT');
  const discoveredPending = await fetch(operationsPath, { headers: headers(SERVER_TOKEN) });
  assert.equal(discoveredPending.status, 200);
  assert.deepEqual((await discoveredPending.json()).operations, registered.operations);
  const reopenedPending = createLocalPlayerStore(f.filename, { catalog: gameplayCatalog });
  try {
    const persisted = reopenedPending.getLootOperationsForParticipant({
      raidId: 'raid-maintenance',
      participantId: admission.participant_id,
      principal: f.authenticator.authenticate(SERVER_TOKEN),
    });
    assert.deepEqual(persisted.operations, registered.operations);
  } finally {
    reopenedPending.close();
  }
  const playerOutboxResponse = await fetch(operationsPath, { headers: headers(PLAYER_TOKEN) });
  assert.equal(playerOutboxResponse.status, 403);

  const claimResponse = await fetch(claimPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(claimBody),
  });
  assert.equal(claimResponse.status, 200);
  const claimReceipt = await claimResponse.json();
  assert.equal(claimReceipt.committed_custody_revision, 2);
  const registrationAfterCommit = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(registerBody),
  });
  assert.equal(registrationAfterCommit.status, 200);
  const committedRegistration = await registrationAfterCommit.json();
  assert.equal(committedRegistration.operations[0].status, 'Committed');
  assert.deepEqual(committedRegistration.operations[0].receipt, claimReceipt);
  const reopenedCommitted = createLocalPlayerStore(f.filename, { catalog: gameplayCatalog });
  try {
    const persisted = reopenedCommitted.getLootOperationsForParticipant({
      raidId: 'raid-maintenance',
      participantId: admission.participant_id,
      principal: f.authenticator.authenticate(SERVER_TOKEN),
    });
    assert.deepEqual(persisted.operations, committedRegistration.operations);
  } finally {
    reopenedCommitted.close();
  }
  const conflictAfterCommit = await fetch(operationsPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      ...registerBody,
      request: { ...claimBody, destination_container_id: 'a2000000000000000000000000000002' },
    }),
  });
  assert.equal(conflictAfterCommit.status, 409);
  assert.equal((await conflictAfterCommit.json()).error.code, 'LOOT_OPERATION_CONFLICT');

  const operationStatus = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/loot-operations/${operationId}`,
    { headers: headers(SERVER_TOKEN) },
  );
  assert.equal(operationStatus.status, 200);
  const committed = await operationStatus.json();
  assert.deepEqual(Object.keys(committed).sort(), [
    'ok', 'status', 'operation_id', 'raid_id', 'raid_instance_id',
    'participant_id', 'source_kind', 'custody_id', 'receipt',
  ].sort());
  assert.equal(committed.status, 'Committed');
  assert.equal(committed.operation_id, operationId);
  assert.equal(committed.raid_id, 'raid-maintenance');
  assert.equal(committed.raid_instance_id, admission.raid_instance_id);
  assert.equal(committed.participant_id, admission.participant_id);
  assert.equal(committed.source_kind, 'WorldLoot');
  assert.equal(committed.custody_id, opened.custody_id);
  assert.deepEqual(committed.receipt, claimReceipt);
  const participantCommittedResponse = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/participants/${admission.participant_id}/loot-operations/${operationId}`,
    { headers: headers(SERVER_TOKEN) },
  );
  assert.equal(participantCommittedResponse.status, 200);
  assert.deepEqual(await participantCommittedResponse.json(), committed);

  const currentInventory = await fetch(`${baseUrl}/v1/raids/raid-maintenance/inventory`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(currentInventory.status, 200);
  const inventory = await currentInventory.json();
  assert.equal(inventory.raid_instance_id, admission.raid_instance_id);
  assert.equal(inventory.catalog_version, gameplayCatalog.catalogVersion);
  assert.equal(inventory.items.length, 5);
  assert.ok(inventory.items.some((entry) => entry.instanceId === item.instanceId
    && entry.provenance.transferHistory[0] === operationId));
  const reconciledPath = `${operationsPath}/${operationId}/reconciled`;
  const reconciledResponse = await fetch(reconciledPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1 }),
  });
  assert.equal(reconciledResponse.status, 200);
  const reconciled = await reconciledResponse.json();
  assert.equal(reconciled.operations[0].status, 'Committed');
  assert.equal(reconciled.operations[0].mutation_applied, true);
  const reconciliationReplay = await fetch(reconciledPath, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1 }),
  });
  assert.equal(reconciliationReplay.status, 200);
  assert.equal((await reconciliationReplay.json()).operations[0].mutation_applied, true);
});

test('icon projection fails closed for a mismatched catalog manifest', async (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-icons-'));
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  const filename = join(directory, 'icons.json');
  const manifest = JSON.parse(readFileSync(new URL('../../../content/game/icons/icon-manifest.json', import.meta.url), 'utf8'));
  manifest.catalog_version = '99.0.0';
  writeFileSync(filename, JSON.stringify(manifest));
  const f = fixture(t, { gameplayCatalog: loadShipboardCatalog(), iconManifestPath: filename });
  const baseUrl = await listen(f.server);
  const unauthorized = await fetch(`${baseUrl}/v1/catalog/gameplay`, { headers: headers(SERVER_TOKEN) });
  assert.equal(unauthorized.status, 403);
  const response = await fetch(`${baseUrl}/v1/catalog/gameplay`, { headers: headers(PLAYER_TOKEN) });
  assert.equal(response.status, 200);
  const catalog = await response.json();
  assert.equal(catalog.icon_manifest_id, null);
  assert.equal(catalog.icon_manifest_version, null);
  assert.ok(catalog.items.every((item) => item.icon_key === null));
});

test('icon projection rejects missing keys, invalid JSON, and missing manifests', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-icon-invalid-'));
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  const filename = join(directory, 'icons.json');
  const catalog = loadShipboardCatalog();
  const manifest = JSON.parse(readFileSync(new URL('../../../content/game/icons/icon-manifest.json', import.meta.url), 'utf8'));
  delete manifest.assets[0].icon_key;
  writeFileSync(filename, JSON.stringify(manifest));
  assert.equal(loadIconProjection(catalog, filename), null);
  writeFileSync(filename, '{invalid');
  assert.equal(loadIconProjection(catalog, filename), null);
  assert.equal(loadIconProjection(catalog, join(directory, 'absent.json')), null);
});

test('configured death authority receives authenticated stable event identity and must confirm custody', async (t) => {
  const seen = [];
  const f = fixture(t, {
    deathAuthority: {
      async recordDeath(request) {
        seen.push(request);
        return {
          ok: true,
          event_id: request.event.event_id,
          replayed: seen.length > 1,
          corpse_container_id: '80000000000000000000000000000003',
          loot_custody_id: '90000000000000000000000000000003',
          items: request.event.equipment_items,
          claim_available: true,
          snapshot_revision: 1,
        };
      },
    },
  });
  const baseUrl = await listen(f.server);
  const event = {
    schema_version: 1,
    event_id: '10000000000000000000000000000003',
    raid_instance_id: '00000000000000000000000000000001',
    victim: { entity_id: '20000000000000000000000000000003', role: 'Combatant' },
    instigator_player_id: 'participant_player-1',
    weapon: { instance_id: '30000000000000000000000000000001', definition_id: 'rifle-1' },
    damage: 50,
    final_damage_source: 'BallisticHitscan',
    equipment_items: [{
      schemaVersion: 1,
      instanceId: '40000000000000000000000000000003',
      definitionId: 'guard-carbine',
      quantity: 1,
      provenance: {
        raidInstanceId: '00000000000000000000000000000001',
        source: 'NpcEquipment',
        transferHistory: [],
      },
    }],
  };
  const response = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(event),
  });
  assert.equal(response.status, 200);
  const result = await response.json();
  assert.equal(result.event_id, event.event_id);
  assert.equal(result.loot_custody_id, '90000000000000000000000000000003');
  assert.equal(seen[0].principal.kind, 'local_listen_server');
  assert.equal(seen[0].event.instigator_player_id, 'participant_player-1');
});

test('terminal loss fails closed when weapon magazine custody is unknown', async (t) => {
  const gameplayCatalog = loadShipboardCatalog();
  const f = fixture(t, { gameplayCatalog });
  const baseUrl = await listen(f.server);
  const admissionResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'loss-admission-1' }),
  });
  assert.equal(admissionResponse.status, 200);

  const item = {
    schemaVersion: 1,
    instanceId: '40000000000000000000000000000011',
    definitionId: gameplayCatalog.document.encounters[0].weapon_definition_id,
    quantity: 1,
    provenance: {
      raidInstanceId: '00000000000000000000000000000001',
      source: 'NpcEquipment',
      transferHistory: [],
    },
  };
  const deathEvent = {
    schema_version: 1,
    event_id: '10000000000000000000000000000011',
    raid_instance_id: '00000000000000000000000000000001',
    victim: { entity_id: '20000000000000000000000000000011', role: 'Combatant' },
    instigator_player_id: 'participant_player-1',
    weapon: { instance_id: '30000000000000000000000000000011', definition_id: 'test-player-weapon' },
    damage: 50,
    final_damage_source: 'BallisticHitscan',
    equipment_items: [item],
  };
  const deathResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/deaths`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(deathEvent),
  });
  assert.equal(deathResponse.status, 200);
  const corpse = await deathResponse.json();

  const operationId = '50000000000000000000000000000011';
  const claimBody = {
    schema_version: 1,
    operation_id: operationId,
    participant_id: 'participant_player-1',
    expected_revision: 1,
    source_container_id: corpse.corpse_container_id,
    destination_container_id: '70000000000000000000000000000011',
    item: {
      ...item,
      provenance: { ...item.provenance, transferHistory: [operationId] },
    },
  };
  const registered = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/participants/${claimBody.participant_id}/loot-operations`,
    {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        schema_version: 1,
        source_kind: 'NpcEquipment',
        custody_id: corpse.loot_custody_id,
        request: claimBody,
      }),
    },
  );
  assert.equal(registered.status, 200);
  const claimResponse = await fetch(
    `${baseUrl}/v1/raids/raid-maintenance/corpses/${corpse.loot_custody_id}/claims`,
    {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify(claimBody),
    },
  );
  assert.equal(claimResponse.status, 200);

  const request = {
    schema_version: 1,
    result: raidLossResult(),
  };
  const lossResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/losses`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(request),
  });
  assert.equal(lossResponse.status, 503);
  assert.equal((await lossResponse.json()).error.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');

  const replayResponse = await fetch(`${baseUrl}/v1/raids/raid-maintenance/losses`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify(request),
  });
  assert.equal(replayResponse.status, 503);
  assert.equal((await replayResponse.json()).error.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');

  const conflictingOutcome = await fetch(`${baseUrl}/v1/raids/raid-maintenance/losses`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: raidLossResult({ outcome: 'Disconnected' }) }),
  });
  assert.equal(conflictingOutcome.status, 503);

  await new Promise((resolve) => f.server.close(resolve));
  f.store.close();
  const reopened = createLocalPlayerStore(f.filename, { catalog: gameplayCatalog });
  const recovered = reopened.recordRaidLoss({
    raidId: 'raid-maintenance',
    principal: f.authenticator.authenticate(SERVER_TOKEN),
    result: request.result,
  });
  assert.equal(recovered.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');
  assert.equal(reopened.getAdmissionByIdempotency('account-local', 'loss-admission-1').state, 'ADMITTED');
  reopened.close();
});

test('local persistence rejects stale loadouts and mismatched or duplicate extraction events', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-store-'));
  const filename = join(directory, 'player-state.sqlite');
  const store = createLocalPlayerStore(filename);
  t.after(() => {
    store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  const principal = { accountId: 'account-local', characterId: 'character-local', kind: 'local_listen_server' };
  const binding = {
    raid_id: 'raid-maintenance',
    raid_instance_id: '00000000000000000000000000000001',
    participant_id: 'participant_player-1',
    idempotency_key: 'admission-request-1',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'admission-1',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  };
  assert.equal(store.recordAdmission(binding).ok, true);
  assert.equal(store.settleExtraction({
    raidId: 'raid-maintenance', principal, result: extractedResult(), snapshot: extractedSnapshot(),
  }).ok, true);
  assert.equal(store.saveLoadout('account-local', 0, [
    { slot_id: 'primary', instance_id: '000000000000000000000000000000a1' },
  ]).ok, false);
  const conflict = store.settleExtraction({
    raidId: 'raid-maintenance',
    principal,
    result: { ...extractedResult(), reason: 'different payload' },
    snapshot: extractedSnapshot(),
  });
  assert.equal(conflict.code, 'IDEMPOTENCY_KEY_CONFLICT');
});

test('admission fails closed when equipped item categories are unknown', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-custody-'));
  const store = createLocalPlayerStore(join(directory, 'player-state.sqlite'));
  t.after(() => {
    store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  const principal = { accountId: 'account-local', characterId: 'character-local', kind: 'local_listen_server' };
  const firstBinding = {
    raid_id: 'raid-maintenance',
    raid_instance_id: '00000000000000000000000000000001',
    participant_id: 'participant_player-1',
    idempotency_key: 'admission-request-1',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'admission-1',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  };
  assert.equal(store.recordAdmission(firstBinding).ok, true);
  assert.equal(store.settleExtraction({
    raidId: 'raid-maintenance', principal, result: extractedResult(), snapshot: extractedSnapshot(),
  }).ok, true);
  assert.equal(store.saveLoadout('account-local', 1, [
    { slot_id: 'primary', instance_id: '000000000000000000000000000000a1' },
  ]).ok, true);

  const secondBinding = {
    ...firstBinding,
    raid_instance_id: '00000000000000000000000000000002',
    participant_id: 'participant_2',
    idempotency_key: 'admission-request-2',
    admission_id: 'admission-2',
  };
  const admitted = store.recordAdmission(secondBinding);
  assert.equal(admitted.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');
  assert.equal(store.getProfile('account-local').stash.length, 1);
  assert.equal(store.getAdmissionByIdempotency('account-local', 'admission-request-2'), null);
});

test('new unrecognized item categories do not bypass the magazine safety gate', (t) => {
  const catalog = loadShipboardCatalog();
  const items = new Map(catalog.items);
  const definition = items.get('shipboard.medical.seal_patch');
  items.set(definition.definition_id, { ...definition, category: 'future_category' });
  const f = fixture(t, { gameplayCatalog: { ...catalog, items } });
  assert.equal(f.store.ensureStarterGrant('account-local').ok, true);
  const profile = f.store.getProfile('account-local');
  const medicalSlot = profile.slots.find((slot) => slot.slot_id === 'medical');
  assert.equal(f.store.saveLoadout('account-local', profile.revision, [medicalSlot]).ok, true);
  const result = f.store.recordAdmission({
    raid_id: 'raid-maintenance',
    raid_instance_id: '00000000000000000000000000000001',
    participant_id: 'participant_player-1',
    idempotency_key: 'unknown-category-admission',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'unknown-category-record',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
    catalog_id: catalog.catalogId,
    catalog_version: catalog.catalogVersion,
  });
  assert.equal(result.code, 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE');
});

function admitStarterLoadout(t) {
  const catalog = loadShipboardCatalog();
  const f = fixture(t, { gameplayCatalog: catalog });
  assert.equal(f.store.ensureStarterGrant('account-local').ok, true);
  const profile = f.store.getProfile('account-local');
  assert.equal(f.store.saveLoadout('account-local', profile.revision,
    profile.slots.filter((slot) => slot.slot_id !== 'weapon_primary')).ok, true);
  const principal = f.authenticator.authenticate(SERVER_TOKEN);
  const admission = f.store.recordAdmission({
    raid_id: 'raid-maintenance',
    raid_instance_id: '00000000000000000000000000000001',
    participant_id: 'participant_player-1',
    idempotency_key: 'ammo-admission',
    account_id: 'account-local',
    character_id: 'character-local',
    admission_id: 'ammo-admission-record',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
    catalog_id: catalog.catalogId,
    catalog_version: catalog.catalogVersion,
  });
  assert.equal(admission.ok, true);
  const carried = f.store.getCurrentRaidInventory({ raidId: 'raid-maintenance', principal });
  assert.equal(carried.ok, true);
  return { ...f, principal, carried };
}

test('extraction retains only authoritative reduced ammunition and audits it once', (t) => {
  const f = admitStarterLoadout(t);
  const starterItems = loadShipboardCatalog().starterGrant.items;
  const starterAmmo = starterItems.find((entry) => entry.slot_id === 'ammo_reserve');
  const starterMedical = starterItems.find((entry) => entry.slot_id === 'medical');
  const ammo = f.carried.items.find((item) => item.definitionId === starterAmmo.definition_id);
  const medical = f.carried.items.find((item) => item.definitionId === starterMedical.definition_id);
  const startQty = starterAmmo.quantity;
  const reducedQty = startQty - 6;
  assert.equal(ammo.quantity, startQty);
  assert.equal(medical.quantity, starterMedical.quantity);
  const base = { ...extractedSnapshot(), items: structuredClone(f.carried.items) };
  const settle = (snapshot) => f.store.settleExtraction({
    raidId: 'raid-maintenance', principal: f.principal, result: extractedResult(), snapshot,
  });
  const altered = (id, patch) => ({
    ...base,
    items: base.items.map((item) => item.instanceId === id ? { ...item, ...patch } : item),
  });
  assert.equal(settle(altered(ammo.instanceId, { quantity: startQty + 1 })).code, 'ITEM_SNAPSHOT_MISMATCH');
  assert.equal(settle(altered(ammo.instanceId, {
    quantity: reducedQty, provenance: { ...ammo.provenance, source: 'WorldLoot' },
  })).code, 'ITEM_SNAPSHOT_MISMATCH');
  assert.equal(settle(altered(ammo.instanceId, {
    quantity: reducedQty, provenance: { ...ammo.provenance, transferHistory: ['aa000000000000000000000000000001'] },
  })).code, 'ITEM_SNAPSHOT_MISMATCH');
  assert.equal(settle(altered(medical.instanceId, { quantity: 1 })).code, 'ITEM_SNAPSHOT_MISMATCH');
  assert.equal(settle({
    ...base,
    items: [...base.items, {
      ...ammo, instanceId: 'ff000000000000000000000000000001',
      provenance: { ...ammo.provenance, raidInstanceId: extractedResult().raidInstanceId },
    }],
  }).code, 'ITEM_CUSTODY_NOT_FOUND');
  assert.throws(() => settle(altered(ammo.instanceId, { quantity: 0 })), /item is invalid/);
  const reduced = altered(ammo.instanceId, { quantity: reducedQty });
  const first = settle(reduced);
  assert.equal(first.ok, true);
  assert.equal(first.retained_inventory.stash.find((item) => item.instance_id === ammo.instanceId).quantity, reducedQty);
  const replay = settle(reduced);
  assert.equal(replay.replayed, true);
  assert.equal(replay.settlement_id, first.settlement_id);
  assert.equal(replay.retained_inventory.stash.find((item) => item.instance_id === ammo.instanceId).quantity, reducedQty);
  assert.equal(settle(altered(ammo.instanceId, { quantity: reducedQty - 1 })).code, 'IDEMPOTENCY_KEY_CONFLICT');
  const db = new DatabaseSync(f.filename);
  try {
    const records = db.prepare(`SELECT instance_id, previous_quantity, retained_quantity, consumed_quantity
      FROM local_extraction_ammo_consumption WHERE settlement_id = ?`).all(first.settlement_id);
    assert.equal(records.length, 1);
    assert.equal(records[0].instance_id, ammo.instanceId);
    assert.equal(records[0].previous_quantity, startQty);
    assert.equal(records[0].retained_quantity, reducedQty);
    assert.equal(records[0].consumed_quantity, 6);
  } finally {
    db.close();
  }
});

test('empty ammo stack is omitted on extraction and loss never retains ammo', async (t) => {
  const starterAmmoId = loadShipboardCatalog().starterGrant.items.find((entry) => entry.slot_id === 'ammo_reserve').definition_id;
  await t.test('exhausted stack', (child) => {
    const f = admitStarterLoadout(child);
    const ammo = f.carried.items.find((item) => item.definitionId === starterAmmoId);
    const receipt = f.store.settleExtraction({
      raidId: 'raid-maintenance',
      principal: f.principal,
      result: extractedResult(),
      snapshot: { ...extractedSnapshot(), items: f.carried.items.filter((item) => item.instanceId !== ammo.instanceId) },
    });
    assert.equal(receipt.ok, true);
    assert.ok(receipt.lost_item_ids.includes(ammo.instanceId));
    assert.ok(!receipt.retained_inventory.stash.some((item) => item.instance_id === ammo.instanceId));
  });
  await t.test('terminal loss', (child) => {
    const f = admitStarterLoadout(child);
    const ammo = f.carried.items.find((item) => item.definitionId === starterAmmoId);
    const request = { raidId: 'raid-maintenance', principal: f.principal, result: raidLossResult() };
    const loss = f.store.recordRaidLoss(request);
    assert.equal(loss.ok, true);
    assert.ok(loss.lost_item_ids.includes(ammo.instanceId));
    assert.ok(!loss.retained_inventory.stash.some((item) => item.instance_id === ammo.instanceId));
    assert.equal(f.store.recordRaidLoss(request).replayed, true);
  });
});

test('migrates v4 corpse custody schema without losing existing database content', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-migration-'));
  const filename = join(directory, 'player-state.sqlite');
  const legacy = new DatabaseSync(filename);
  legacy.exec(`
    PRAGMA application_id = 1346916689;
    PRAGMA user_version = 4;
    CREATE TABLE local_profiles (account_id TEXT PRIMARY KEY, revision INTEGER, slots_json TEXT);
    CREATE TABLE local_inventory (instance_id TEXT PRIMARY KEY);
    CREATE TABLE local_admissions (idempotency_key TEXT PRIMARY KEY);
    CREATE TABLE local_extractions (settlement_id TEXT PRIMARY KEY);
    CREATE TABLE local_extraction_items (settlement_id TEXT, instance_id TEXT);
    CREATE TABLE local_audit (sequence INTEGER PRIMARY KEY);
    CREATE TABLE local_npc_deaths (event_id TEXT PRIMARY KEY);
    CREATE TABLE local_corpse_custody (
      corpse_container_id TEXT PRIMARY KEY,
      loot_custody_id TEXT NOT NULL UNIQUE,
      event_id TEXT NOT NULL UNIQUE REFERENCES local_npc_deaths(event_id),
      raid_id TEXT NOT NULL,
      raid_instance_id TEXT NOT NULL,
      participant_id TEXT NOT NULL,
      account_id TEXT NOT NULL,
      victim_entity_id TEXT NOT NULL,
      items_json TEXT NOT NULL,
      snapshot_revision INTEGER NOT NULL,
      claim_available INTEGER NOT NULL,
      state TEXT NOT NULL,
      created_at TEXT NOT NULL
    );
    CREATE TABLE local_corpse_claims (
      operation_id TEXT PRIMARY KEY,
      payload_digest TEXT NOT NULL,
      corpse_container_id TEXT NOT NULL REFERENCES local_corpse_custody(corpse_container_id),
      loot_custody_id TEXT NOT NULL,
      raid_id TEXT NOT NULL,
      raid_instance_id TEXT NOT NULL,
      participant_id TEXT NOT NULL,
      account_id TEXT NOT NULL,
      instance_id TEXT NOT NULL,
      receipt_json TEXT NOT NULL,
      created_at TEXT NOT NULL
    );
    CREATE UNIQUE INDEX local_corpse_claims_item ON local_corpse_claims(loot_custody_id, instance_id);
    CREATE TABLE local_security_incidents (consequence_id TEXT PRIMARY KEY);
    CREATE TABLE local_mission_outbox (event_id TEXT PRIMARY KEY);
    INSERT INTO local_npc_deaths(event_id) VALUES ('legacy-death');
    INSERT INTO local_corpse_custody(
      corpse_container_id, loot_custody_id, event_id, raid_id, raid_instance_id,
      participant_id, account_id, victim_entity_id, items_json, claim_available,
      snapshot_revision, state, created_at
    ) VALUES (
      'legacy-corpse', 'legacy-custody', 'legacy-death', 'raid', 'raid-instance',
      'participant', 'account', 'victim', '[]', 0, 1, 'EMPTY', '2026-01-01T00:00:00.000Z'
    );
  `);
  legacy.close();

  const migrated = createLocalPlayerStore(filename);
  migrated.close();
  const verify = new DatabaseSync(filename);
  assert.equal(verify.prepare('PRAGMA user_version').get().user_version, 18);
  assert.equal(verify.prepare(`SELECT snapshot_revision FROM local_corpse_custody
    WHERE corpse_container_id = 'legacy-corpse'`).get().snapshot_revision, 1);
  assert.equal(verify.prepare(`SELECT COUNT(*) AS count FROM local_corpse_claims`).get().count, 0);
  assert.equal(verify.prepare(`SELECT COUNT(*) AS count FROM local_losses`).get().count, 0);
  verify.close();
  t.after(() => rmSync(directory, { recursive: true, force: true }));
});

test('upgrades v11 to preserve prior data and track extraction ammo consumption', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-ammo-migration-'));
  const filename = join(directory, 'player-state.sqlite');
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  const original = createLocalPlayerStore(filename);
  original.close();
  const legacy = new DatabaseSync(filename);
  legacy.exec(`
    DROP TABLE local_extraction_ammo_consumption;
    DROP TABLE local_mission_event_eligibility;
    DROP TABLE local_session_lease;
    DROP TABLE local_custody_clock;
    DROP TABLE local_session_credential_history;
    DROP TABLE local_shot_effect_completions;
    DROP TABLE local_ammo_operations;
    DROP TABLE local_weapon_magazines;
    PRAGMA user_version = 11;
    INSERT INTO local_audit(event, account_id, reference_id, created_at)
      VALUES ('BEFORE_AMMO_MIGRATION', 'account-local', 'existing', '2026-01-01T00:00:00.000Z');
  `);
  legacy.close();
  const upgraded = createLocalPlayerStore(filename);
  upgraded.close();
  const verify = new DatabaseSync(filename);
  try {
    assert.equal(verify.prepare('PRAGMA user_version').get().user_version, 18);
    assert.equal(verify.prepare(`SELECT COUNT(*) AS count FROM local_audit
      WHERE event = 'BEFORE_AMMO_MIGRATION'`).get().count, 1);
    assert.equal(verify.prepare(`SELECT COUNT(*) AS count FROM local_extraction_ammo_consumption`).get().count, 0);
  } finally {
    verify.close();
  }
});

test('upgrades every intermediate ammo and lease schema independently', (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-migration-'));
  t.after(() => rmSync(directory, { recursive: true, force: true }));
  for (const version of [13, 14, 15, 16, 17]) {
    const filename = join(directory, `v${version}.sqlite`);
    createLocalPlayerStore(filename).close();
    const db = new DatabaseSync(filename);
    db.exec('DROP TABLE local_shot_effect_completions;');
    if (version === 17) {
      db.prepare(`INSERT INTO local_ammo_operations
        (operation_id, payload_digest, raid_id, raid_instance_id, participant_id, account_id,
         weapon_instance_id, status, effect_status, effect_id, request_json, receipt_json, created_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, 'COMMITTED', 'PENDING', ?, '{}', '{}', '2026-01-01')`)
        .run('10000000000000000000000000000001', 'a'.repeat(64), 'raid', '10000000000000000000000000000002',
          'participant', 'account', '10000000000000000000000000000003', '10000000000000000000000000000004');
    }
    if (version < 17) {
      for (const column of ['acknowledgement_json', 'acknowledged_digest', 'acknowledged_revision',
        'acknowledged_epoch', 'projection_status']) {
        db.exec(`ALTER TABLE local_ammo_operations DROP COLUMN ${column}`);
      }
    }
    if (version < 16) db.exec('DROP TABLE local_ammo_operations; DROP TABLE local_weapon_magazines;');
    if (version < 15) db.exec('DROP TABLE local_session_credential_history;');
    if (version < 14) db.exec('DROP TABLE local_session_lease; DROP TABLE local_custody_clock;');
    db.exec(`PRAGMA user_version = ${version};`);
    db.close();
    createLocalPlayerStore(filename).close();
    const verify = new DatabaseSync(filename);
    assert.equal(verify.prepare('PRAGMA user_version').get().user_version, 18);
    assert.ok(verify.prepare("SELECT name FROM pragma_table_info('local_ammo_operations') WHERE name = 'acknowledgement_json'").get());
    if (version === 17) {
      assert.equal(verify.prepare("SELECT effect_status FROM local_ammo_operations").get().effect_status, 'PENDING');
      assert.equal(verify.prepare("SELECT count(*) AS count FROM local_shot_effect_completions").get().count, 0);
    }
    verify.close();
  }
});

test('leased ammo operations persist exact replay, rejection, and unresolved shot recovery', async (t) => {
  const f = fixture(t, { manualCleanup: true });
  f.store.close();
  const source = loadShipboardCatalog();
  const items = new Map(source.items);
  const starterWeaponId = source.starterGrant.items.find((entry) => entry.slot_id === 'weapon_primary').definition_id;
  const weaponDefinition = items.get(starterWeaponId);
  items.set(weaponDefinition.definition_id, {
    ...weaponDefinition, weapon: { ...weaponDefinition.weapon, initial_ammo: 2 },
  });
  const catalog = { ...source, items };
  const epoch = issueLocalSessionLease({ filename: f.filename, credential: SERVER_TOKEN });
  const store = createLocalPlayerStore(f.filename, { catalog, session: { epoch, credential: SERVER_TOKEN } });
  const grant = store.ensureStarterGrant('account-local');
  const weapon = grant.items.find((item) => item.slot_id === 'weapon_primary');
  const ammo = grant.items.find((item) => item.slot_id === 'ammo_reserve');
  assert.equal(store.saveLoadout('account-local', store.getProfile('account-local').revision, []).ok, true);
  const admissionProvider = createLocalRaidAdmissionProvider(new Map([['raid-maintenance', {
    raid_id: 'raid-maintenance', map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  }]]), {
    ids: { next: (kind) => kind === 'raid_instance' ? '00000000000000000000000000000001'
      : `${kind}_${kind === 'participant' ? 'player-1' : 'admission-1'}` },
    catalogId: catalog.catalogId, catalogVersion: catalog.catalogVersion,
  });
  const server = createGameApiServer({
    mode: 'local-listen-server', authenticator: f.authenticator, store, gameplayCatalog: catalog, admissionProvider,
  });
  t.after(async () => {
    if (server.listening) await new Promise((resolve) => server.close(resolve));
    try { store.close(); } catch {}
    await f.cleanup();
  });
  const baseUrl = await listen(server);
  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST', headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'ammo-test-admission' }),
  });
  assert.equal(admission.status, 200);
  const db = new DatabaseSync(f.filename);
  db.prepare(`UPDATE local_inventory SET location_kind = 'raid', custody_raid_instance_id = ?
    WHERE instance_id IN (?, ?)`).run('00000000000000000000000000000001', weapon.instance_id, ammo.instance_id);
  db.close();
  const path = `${baseUrl}/v1/raids/raid-maintenance/participants/participant_player-1`;
  const query = '?raid_instance_id=00000000000000000000000000000001';
  const snapshotResponse = await fetch(`${path}/ammo-snapshot${query}`, { headers: headers(SERVER_TOKEN) });
  assert.equal(snapshotResponse.status, 200);
  const initial = (await snapshotResponse.json()).snapshot;
  assert.equal(initial.magazines[0].loaded_rounds, 2);
  assert.equal((await fetch(`${path}/ammo-snapshot${query}`, { headers: headers(PLAYER_TOKEN) })).status, 403);
  const reload = {
    schema_version: 1, operation_id: '00000000000000000000000000000101',
    raid_instance_id: initial.raid_instance_id, participant_id: initial.participant_id,
    weapon_instance_id: weapon.instance_id, lease_epoch: epoch,
    expected_custody_revision: initial.custody_revision,
    expected_magazine_revision: initial.magazines[0].revision,
    kind: 'RELOAD', rounds: 3,
    debits: [{ instance_id: ammo.instance_id, definition_id: ammo.definition_id, expected_quantity: ammo.quantity, quantity: 3 }],
    effect: null,
  };
  const post = (body) => fetch(`${path}/ammo-operations`, {
    method: 'POST', headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }), body: JSON.stringify(body),
  });
  const committed = await (await post(reload)).json();
  assert.equal(committed.status, 'COMMITTED');
  assert.equal(committed.snapshot.magazines[0].loaded_rounds, 5);
  assert.equal(committed.snapshot.items.find((item) => item.instance_id === ammo.instance_id).quantity, ammo.quantity - 3);
  const replay = await (await post(reload)).json();
  assert.equal(replay.replayed, true);
  assert.equal(replay.snapshot.magazines[0].loaded_rounds, 5);
  const rejectedRequest = { ...reload, operation_id: '00000000000000000000000000000102' };
  assert.equal((await post(rejectedRequest)).status, 503);
  const acknowledge = async (receipt) => {
    const current = await (await fetch(`${path}/ammo-snapshot${query}`, { headers: headers(SERVER_TOKEN) })).json();
    const body = {
      schema_version: 1, operation_id: receipt.operation_id, raid_instance_id: initial.raid_instance_id,
      participant_id: initial.participant_id, lease_epoch: epoch, payload_digest: receipt.payload_digest,
      expected_custody_revision: current.snapshot.custody_revision, snapshot_digest: current.snapshot_digest,
    };
    const url = `${path}/ammo-operations/${receipt.operation_id}/projection-ack`;
    const submit = (value) => fetch(url, {
      method: 'POST', headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }), body: JSON.stringify(value),
    });
    const mismatch = await submit({ ...body, snapshot_digest: '0'.repeat(64) });
    assert.equal(mismatch.status, 409);
    assert.equal((await submit({ ...body, expected_custody_revision: body.expected_custody_revision + 1 })).status, 409);
    assert.equal((await submit({ ...body, lease_epoch: epoch + 1 })).status, 503);
    assert.equal((await submit({ ...body, payload_digest: '0'.repeat(64) })).status, 409);
    const response = await submit(body);
    assert.equal(response.status, 200);
    const acknowledgement = await response.json();
    assert.equal(acknowledgement.status, 'ACKNOWLEDGED');
    assert.equal((await (await submit(body)).json()).replayed, true);
    return acknowledgement;
  };
  const reloadAck = await acknowledge(committed);
  assert.equal(reloadAck.snapshot.pending_ammo_projections.length, 0);
  const recoveredReload = await (await fetch(`${path}/ammo-operations/${reload.operation_id}${query}`, {
    headers: headers(SERVER_TOKEN),
  })).json();
  assert.equal(recoveredReload.acknowledgement.status, 'ACKNOWLEDGED');
  const rejected = await (await post(rejectedRequest)).json();
  assert.equal(rejected.status, 'NOT_COMMITTED');
  assert.equal(rejected.reason, 'STALE_CUSTODY_REVISION');
  assert.equal((await (await post(rejectedRequest)).json()).replayed, true);
  const rejectionAck = await acknowledge(rejected);
  const conflict = await post({ ...reload, rounds: 2, debits: [{ ...reload.debits[0], quantity: 2 }] });
  assert.equal(conflict.status, 409);
  const fire = {
    ...reload, operation_id: '00000000000000000000000000000103',
    expected_custody_revision: rejectionAck.snapshot.custody_revision,
    expected_magazine_revision: rejectionAck.snapshot.magazines[0].revision,
    kind: 'FIRE', rounds: 1, debits: [],
    effect: { effect_id: '00000000000000000000000000000104', payload: { shot: 'test-shot' } },
  };
  const fired = await (await post(fire)).json();
  assert.equal(fired.status, 'COMMITTED');
  assert.equal(fired.effect_status, 'PENDING');
  assert.equal(fired.snapshot.magazines[0].loaded_rounds, 4);
  assert.equal(fired.snapshot.pending_effects[0].effect_id, fire.effect.effect_id);
  assert.equal((await (await post(fire)).json()).replayed, true);
  const fireAck = await acknowledge(fired);
  assert.equal(fireAck.effect_status, 'PENDING');
  const targetId = '00000000000000000000000000000801';
  let evidenceMode = 'invalid';
  let baselineHealth = 10;
  const combatSource = {
    async resolveTargetBaseline({ raid_instance_id, target_id }) {
      return { schema_version: 1, raid_instance_id, target_id, entity_kind: 'GUARD',
        initial_health: baselineHealth, max_health: 10, baseline_id: 'encounter-baseline', baseline_digest: 'b'.repeat(64) };
    },
    async getValidatedShot({ binding }) {
      if (evidenceMode === 'throw') throw new Error('evidence source failure');
      if (evidenceMode === 'boolean') return true;
      return { schema_version: 1, binding: evidenceMode === 'invalid' ? { ...binding, effect_id: targetId } : binding,
        outcome: 'HIT', target_id: targetId, damage: evidenceMode === 'lethal' ? 6 : 4,
        evidence_id: `evidence-${evidenceMode === 'reuse' ? fire.effect.effect_id : binding.effect_id}`,
        evidence_digest: 'c'.repeat(64) };
    },
  };
  assert.throws(() => new LocalCombatLedger(f.filename, { session: { epoch, credential: SERVER_TOKEN } }), TypeError);
  const identity = {
    raidId: 'raid-maintenance', raidInstanceId: initial.raid_instance_id,
    participantId: initial.participant_id, operationId: fire.operation_id,
  };
  const target = { raidInstanceId: initial.raid_instance_id, targetId };
  const ledger = new LocalCombatLedger(f.filename, { session: { epoch, credential: SERVER_TOKEN }, evidenceSource: combatSource });
  evidenceMode = 'valid';
  assert.equal((await ledger.applyShot(identity)).code, 'TARGET_BASELINE_UNAVAILABLE');
  assert.equal((await ledger.registerTarget(target)).ok, true);
  assert.equal((await ledger.registerTarget(target)).replayed, true);
  baselineHealth = 9;
  assert.equal((await ledger.registerTarget(target)).code, 'TARGET_BASELINE_CONFLICT');
  baselineHealth = 10;
  evidenceMode = 'invalid';
  assert.equal((await ledger.applyShot(identity)).code, 'SHOT_EVIDENCE_UNVERIFIED');
  evidenceMode = 'boolean';
  assert.equal((await ledger.applyShot(identity)).code, 'SHOT_EVIDENCE_UNVERIFIED');
  assert.equal(ledger.getTarget(target).target.health, 10);
  evidenceMode = 'throw';
  await assert.rejects(ledger.applyShot(identity), /evidence source failure/);
  assert.equal(ledger.getTarget(target).target.health, 10);
  evidenceMode = 'valid';
  const applied = await Promise.all([ledger.applyShot(identity), ledger.applyShot(identity)]);
  assert.deepEqual(applied.map((value) => value.replayed).sort(), [false, true]);
  assert.equal(ledger.getTarget(target).target.health, 6);
  assert.equal(ledger.getTarget(target).target.revision, 2);
  assert.equal(ledger.getShot({ operationId: fire.operation_id }).result.resulting_health, 6);
  ledger.close();
  const pendingPath = `${baseUrl}/v1/ammo/pending-effects`;
  assert.equal((await fetch(pendingPath, { headers: headers(PLAYER_TOKEN) })).status, 403);
  assert.equal((await fetch(`${pendingPath}?after=bad`, { headers: headers(SERVER_TOKEN) })).status, 400);
  assert.equal((await fetch(`${pendingPath}?after=${fire.operation_id}&after=${fire.operation_id}`, {
    headers: headers(SERVER_TOKEN),
  })).status, 400);
  const pending = await (await fetch(pendingPath, { headers: headers(SERVER_TOKEN) })).json();
  assert.equal(pending.lease_epoch, epoch);
  assert.deepEqual(pending.effects, [{
    raid_id: 'raid-maintenance', raid_instance_id: initial.raid_instance_id,
    participant_id: initial.participant_id, operation_id: fire.operation_id,
    effect_id: fire.effect.effect_id, payload_digest: fired.payload_digest, projection_status: 'ACKNOWLEDGED',
  }]);
  assert.equal(pending.next_cursor, null);
  assert.deepEqual((await (await fetch(`${pendingPath}?after=${fire.operation_id}`, {
    headers: headers(SERVER_TOKEN),
  })).json()).effects, []);
  const extraDb = new DatabaseSync(f.filename);
  try {
    const insert = extraDb.prepare(`INSERT INTO local_ammo_operations
      (operation_id, payload_digest, raid_id, raid_instance_id, participant_id, account_id,
       weapon_instance_id, status, effect_status, effect_id, request_json, receipt_json, created_at)
      VALUES (?, ?, ?, ?, ?, ?, ?, 'COMMITTED', 'PENDING', ?, '{}', '{}', '2026-01-01')`);
    extraDb.exec('BEGIN IMMEDIATE');
    for (let i = 1; i <= 101; i++) {
      insert.run(`b${i.toString(16).padStart(31, '0')}`, 'a'.repeat(64), 'raid-maintenance',
        initial.raid_instance_id, initial.participant_id, 'account-local', weapon.instance_id,
        `c${i.toString(16).padStart(31, '0')}`);
    }
    extraDb.exec('COMMIT');
    const firstPage = await (await fetch(pendingPath, { headers: headers(SERVER_TOKEN) })).json();
    assert.equal(firstPage.effects.length, 100);
    const lastPage = await (await fetch(`${pendingPath}?after=${firstPage.next_cursor}`, {
      headers: headers(SERVER_TOKEN),
    })).json();
    assert.equal(lastPage.effects.length, 2);
    assert.equal(lastPage.next_cursor, null);
    assert.equal(new Set([...firstPage.effects, ...lastPage.effects].map((row) => row.operation_id)).size, 102);
  } finally {
    extraDb.exec("DELETE FROM local_ammo_operations WHERE operation_id LIKE 'b%';");
    extraDb.close();
  }
  const next = await post({ ...fire, operation_id: '00000000000000000000000000000105' });
  assert.equal(next.status, 503);
  const settlement = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST', headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, result: extractedResult(), snapshot: { ...extractedSnapshot(), items: [] } }),
  });
  assert.equal(settlement.status, 503);
  assert.equal((await settlement.json()).error.code, 'PENDING_SHOT_EFFECT');
  const completionBody = {
    schema_version: 1, operation_id: fire.operation_id, effect_id: fire.effect.effect_id,
    raid_instance_id: initial.raid_instance_id, participant_id: initial.participant_id,
    lease_epoch: epoch, payload_digest: fired.payload_digest,
  };
  const completionUrl = `${path}/ammo-operations/${fire.operation_id}/effect-completion`;
  const completeHttp = (body, token = SERVER_TOKEN) => fetch(completionUrl, {
    method: 'POST', headers: headers(token, { 'Content-Type': 'application/json' }), body: JSON.stringify(body),
  });
  assert.equal((await completeHttp(completionBody, PLAYER_TOKEN)).status, 403);
  assert.equal((await completeHttp({ ...completionBody, proof: { status: 'COMMITTED' } })).status, 400);
  assert.equal((await completeHttp({ ...completionBody, effect_id: reload.operation_id })).status, 409);
  const unavailable = await completeHttp(completionBody);
  assert.equal(unavailable.status, 503);
  assert.equal((await unavailable.json()).error.code, 'COMBAT_RECEIVER_UNAVAILABLE');
  const nextCredential = 'next-local-server-credential-000000000000000000';
  const nextEpoch = issueLocalSessionLease({ filename: f.filename, credential: nextCredential });
  let receiverMode = 'invalid';
  let resumeVerification;
  let verificationStarted;
  const started = new Promise((resolve) => { verificationStarted = resolve; });
  const receiver = {
    async verifyCommittedEffect({ binding, operation, recovery_lease_epoch }) {
      assert.equal(operation.effect.effect_id, binding.effect_id);
      assert.ok(recovery_lease_epoch >= nextEpoch);
      if (receiverMode === 'throw') throw new TypeError('receiver failed unexpectedly');
      if (receiverMode === 'wait') {
        verificationStarted();
        await new Promise((resolve) => { resumeVerification = resolve; });
      }
      return {
        schema_version: 1, status: 'COMMITTED',
        binding: receiverMode === 'invalid' ? { ...binding, effect_id: reload.operation_id } : binding,
        commit_id: 'combat-commit-1', commit_digest: 'a'.repeat(64),
      };
    },
  };
  const restarted = createLocalPlayerStore(f.filename, {
    catalog, session: { epoch: nextEpoch, credential: nextCredential }, combatReceiver: receiver,
  });
  const principal = f.authenticator.authenticate(SERVER_TOKEN);
  const recoveredLedger = new LocalCombatLedger(f.filename, {
    session: { epoch: nextEpoch, credential: nextCredential }, evidenceSource: combatSource,
  });
  assert.equal(recoveredLedger.getTarget(target).target.health, 6);
  assert.equal((await recoveredLedger.applyShot(identity)).replayed, true);
  assert.equal((await recoveredLedger.registerTarget(target)).replayed, true);
  const completionRequest = { ...completionBody, lease_epoch: nextEpoch };
  try {
    assert.equal(restarted.ensureStarterGrant('account-local').replayed, true);
    const discovered = restarted.getAmmoOperations({
      principal: f.authenticator.authenticate(SERVER_TOKEN), raidId: 'raid-maintenance',
      raidInstanceId: initial.raid_instance_id, participantId: initial.participant_id, operationId: fire.operation_id,
    });
    assert.equal(discovered.state, 'COMMITTED');
    assert.equal(discovered.receipt.effect_status, 'PENDING');
    assert.deepEqual(discovered.request, fire);
    assert.throws(() => store.getProfile('account-local'), { code: 'LOCAL_LEASE_FENCED' });
    assert.throws(() => store.getPendingShotEffects({ principal }), { code: 'LOCAL_LEASE_FENCED' });
    assert.equal(restarted.getPendingShotEffects({ principal }).effects[0].operation_id, fire.operation_id);
    assert.deepEqual(restarted.getPendingShotEffects({
      principal: { ...principal, characterId: 'another-character' },
    }).effects, []);
    assert.deepEqual(restarted.getPendingShotEffects({
      principal: { ...principal, accountId: 'another-account' },
    }).effects, []);
    const complete = (request = completionRequest) => restarted.completeShotEffect({
      principal, raidId: 'raid-maintenance', request,
    });
    assert.equal((await complete()).code, 'COMBAT_RECEIPT_UNVERIFIED');
    receiverMode = 'throw';
    await assert.rejects(complete(), { name: 'TypeError', message: 'receiver failed unexpectedly' });
    const errors = [];
    const throwingServer = createGameApiServer({
      mode: 'local-listen-server', store: restarted, gameplayCatalog: catalog, admissionProvider,
      authenticator: createLocalBearerAuthenticator({
        playerToken: PLAYER_TOKEN, serverToken: nextCredential,
        accountId: 'account-local', characterId: 'character-local',
      }),
      reportShotCompletionError: (error, correlationId) => errors.push({ error, correlationId }),
    });
    try {
      const throwingBase = await listen(throwingServer);
      const response = await fetch(`${throwingBase}/v1/raids/raid-maintenance/participants/${initial.participant_id}`
        + `/ammo-operations/${fire.operation_id}/effect-completion`, {
        method: 'POST', headers: headers(nextCredential, { 'Content-Type': 'application/json' }),
        body: JSON.stringify(completionRequest),
      });
      assert.equal(response.status, 500);
      const failed = await response.json();
      assert.equal(failed.error.code, 'SHOT_COMPLETION_FAILED');
      assert.equal(errors.length, 1);
      assert.equal(errors[0].error.message, 'receiver failed unexpectedly');
      assert.equal(errors[0].correlationId, failed.error.correlation_id);
      assert.equal(restarted.getPendingShotEffects({ principal }).effects[0].effect_id, fire.effect.effect_id);
      assert.throws(() => restarted.settleExtraction({
        raidId: 'raid-maintenance', principal, result: extractedResult(), snapshot: { ...extractedSnapshot(), items: [] },
      }), { code: 'PENDING_SHOT_EFFECT' });
    } finally {
      await new Promise((resolve) => throwingServer.close(resolve));
    }
    assert.equal((await complete({ ...completionRequest, payload_digest: '0'.repeat(64) })).code,
      'IDEMPOTENCY_KEY_CONFLICT');
    assert.equal((await complete({ ...completionRequest, lease_epoch: epoch })).code, 'LOCAL_LEASE_FENCED');
    assert.equal((await restarted.completeShotEffect({
      principal: { ...principal, kind: 'local_player' }, raidId: 'raid-maintenance', request: completionRequest,
    })).code, 'ADMISSION_NOT_FOUND');
    receiverMode = 'wait';
    const inflight = complete();
    await started;
    const lastCredential = 'last-local-server-credential-000000000000000000';
    const lastEpoch = issueLocalSessionLease({ filename: f.filename, credential: lastCredential });
    resumeVerification();
    await assert.rejects(inflight, { code: 'LOCAL_LEASE_FENCED' });
    assert.throws(() => recoveredLedger.getTarget(target), { code: 'LOCAL_LEASE_FENCED' });
    recoveredLedger.close();
    const recovered = createLocalPlayerStore(f.filename, {
      catalog, session: { epoch: lastEpoch, credential: lastCredential }, combatReceiver: receiver,
    });
    try {
      receiverMode = 'valid';
      const request = { ...completionRequest, lease_epoch: lastEpoch };
      const results = await Promise.all([0, 1].map(() => recovered.completeShotEffect({
        principal, raidId: 'raid-maintenance', request,
      })));
      assert.deepEqual(results.map((entry) => entry.replayed).sort(), [false, true]);
      assert.equal(results[0].status, 'COMPLETED');
      assert.equal((await recovered.completeShotEffect({ principal, raidId: 'raid-maintenance', request })).replayed, true);
      const current = recovered.getFencedAmmoSnapshot({
        principal, raidId: 'raid-maintenance', raidInstanceId: initial.raid_instance_id,
        participantId: initial.participant_id,
      });
      assert.deepEqual(current.snapshot.pending_effects, []);
      assert.deepEqual(recovered.getPendingShotEffects({ principal }).effects, []);
      assert.equal(recovered.getAmmoOperations({
        principal, raidId: 'raid-maintenance', raidInstanceId: initial.raid_instance_id,
        participantId: initial.participant_id, operationId: fire.operation_id,
      }).effect_completion.commit_id, 'combat-commit-1');
      const recoveredServer = createGameApiServer({
        mode: 'local-listen-server', store: recovered, gameplayCatalog: catalog, admissionProvider,
        authenticator: createLocalBearerAuthenticator({
          playerToken: PLAYER_TOKEN, serverToken: lastCredential,
          accountId: 'account-local', characterId: 'character-local',
        }),
      });
      try {
        const recoveredBase = await listen(recoveredServer);
        const url = `${recoveredBase}/v1/raids/raid-maintenance/participants/${initial.participant_id}`
          + `/ammo-operations/${fire.operation_id}/effect-completion`;
        const sendCompletion = (token) => fetch(url, {
          method: 'POST', headers: headers(token, { 'Content-Type': 'application/json' }), body: JSON.stringify(request),
        });
        assert.equal((await sendCompletion(SERVER_TOKEN)).status, 401);
        const response = await sendCompletion(lastCredential);
        assert.equal(response.status, 200);
        assert.equal((await response.json()).replayed, true);
      } finally {
        await new Promise((resolve) => recoveredServer.close(resolve));
      }
      const secondFire = {
        ...fire, operation_id: '00000000000000000000000000000106',
        effect: { ...fire.effect, effect_id: '00000000000000000000000000000107' },
        lease_epoch: lastEpoch, expected_custody_revision: current.snapshot.custody_revision,
        expected_magazine_revision: current.snapshot.magazines[0].revision,
      };
      const second = recovered.submitAmmoOperation({ principal, raidId: 'raid-maintenance', request: secondFire });
      assert.equal(second.status, 'COMMITTED');
      const lastLedger = new LocalCombatLedger(f.filename, {
        session: { epoch: lastEpoch, credential: lastCredential }, evidenceSource: combatSource,
      });
      evidenceMode = 'reuse';
      assert.equal((await lastLedger.applyShot({ ...identity, operationId: secondFire.operation_id })).code,
        'SHOT_IDENTITY_CONFLICT');
      assert.equal(lastLedger.getTarget(target).target.health, 6);
      evidenceMode = 'lethal';
      const faultDb = new DatabaseSync(f.filename);
      faultDb.exec(`CREATE TRIGGER test_combat_death_fault BEFORE INSERT ON local_combat_deaths
        BEGIN SELECT RAISE(ABORT, 'injected death failure'); END`);
      await assert.rejects(lastLedger.applyShot({ ...identity, operationId: secondFire.operation_id }),
        /injected death failure/);
      assert.equal(lastLedger.getTarget(target).target.health, 6);
      assert.equal(lastLedger.getShot({ operationId: secondFire.operation_id }).code, 'SHOT_NOT_FOUND');
      faultDb.exec('DROP TRIGGER test_combat_death_fault');
      faultDb.close();
      const lethal = await lastLedger.applyShot({ ...identity, operationId: secondFire.operation_id });
      assert.equal(lethal.resulting_health, 0);
      assert.equal(lethal.health_revision, 3);
      assert.equal(lethal.death_event_id, secondFire.effect.effect_id);
      assert.equal(lastLedger.getShot({ operationId: secondFire.operation_id }).death.death_event_id,
        secondFire.effect.effect_id);
      lastLedger.close();
      const reopenedLedger = new LocalCombatLedger(f.filename, {
        session: { epoch: lastEpoch, credential: lastCredential }, evidenceSource: combatSource,
      });
      assert.equal(reopenedLedger.getTarget(target).target.health, 0);
      assert.equal((await reopenedLedger.applyShot({ ...identity, operationId: secondFire.operation_id })).replayed, true);
      reopenedLedger.close();
      assert.equal(recovered.getPendingShotEffects({ principal }).effects[0].operation_id, secondFire.operation_id);
      assert.equal((await recovered.completeShotEffect({
        principal, raidId: 'raid-maintenance', request: {
          ...request, operation_id: secondFire.operation_id, effect_id: secondFire.effect.effect_id,
          payload_digest: second.payload_digest,
        },
      })).code, 'IDEMPOTENCY_KEY_CONFLICT');
      assert.throws(() => recovered.settleExtraction({
        raidId: 'raid-maintenance', principal, result: extractedResult(), snapshot: { ...extractedSnapshot(), items: [] },
      }), { code: 'PENDING_SHOT_EFFECT' });
      recovered.close();
      const reopened = createLocalPlayerStore(f.filename, { catalog, session: { epoch: lastEpoch, credential: lastCredential } });
      try {
        assert.equal((await reopened.completeShotEffect({ principal, raidId: 'raid-maintenance', request })).replayed, true);
      } finally {
        reopened.close();
      }
    } finally {
      try { recovered.close(); } catch {}
    }
  } finally {
    restarted.close();
  }
});

test('launcher leases fence stale and unleased stores across rotation and restart', (t) => {
  const f = fixture(t);
  const firstCredential = 'first-launcher-server-credential-0000000000000000';
  const secondCredential = 'second-launcher-server-credential-000000000000000';
  const firstEpoch = issueLocalSessionLease({ filename: f.filename, credential: firstCredential });
  assert.equal(firstEpoch, 1);
  assert.throws(() => f.store.getProfile('account-local'), { code: 'LOCAL_LEASE_FENCED' });
  const first = createLocalPlayerStore(f.filename, { session: { epoch: firstEpoch, credential: firstCredential } });
  assert.equal(first.saveLoadout('account-local', 0, []).ok, true);
  assert.throws(() => issueLocalSessionLease({ filename: f.filename, credential: firstCredential }), /fresh/);
  const secondEpoch = issueLocalSessionLease({ filename: f.filename, credential: secondCredential });
  assert.equal(secondEpoch, 2);
  assert.throws(() => issueLocalSessionLease({ filename: f.filename, credential: firstCredential }), /fresh/);
  assert.throws(() => first.saveLoadout('account-local', 1, []), { code: 'LOCAL_LEASE_FENCED' });
  assert.equal(revokeLocalSessionLease({ filename: f.filename, credential: firstCredential, epoch: firstEpoch }), false);
  const second = createLocalPlayerStore(f.filename, { session: { epoch: secondEpoch, credential: secondCredential } });
  assert.equal(second.getProfile('account-local').revision, 1);
  second.close();
  const reopened = createLocalPlayerStore(f.filename, { session: { epoch: secondEpoch, credential: secondCredential } });
  assert.equal(reopened.saveLoadout('account-local', 1, []).ok, true);
  assert.equal(revokeLocalSessionLease({ filename: f.filename, credential: secondCredential, epoch: secondEpoch }), true);
  assert.throws(() => reopened.getProfile('account-local'), { code: 'LOCAL_LEASE_FENCED' });
  reopened.close();
  first.close();
});

test('dedicated mode refuses local credentials and missing TLS/provider authority', () => {
  const localAuthenticator = createLocalBearerAuthenticator({
    playerToken: PLAYER_TOKEN,
    serverToken: SERVER_TOKEN,
    accountId: 'account-local',
    characterId: 'character-local',
  });
  assert.throws(() => createGameApiServer({
    mode: 'dedicated-server',
    authenticator: localAuthenticator,
  }), /authenticator mode/);
  assert.throws(() => createGameApiServer({
    mode: 'dedicated-server',
    authenticator: { mode: 'dedicated-server', authenticate: () => null },
  }), /TLS key and certificate/);
});

test('local authenticator rejects short or shared player/server credentials', () => {
  assert.throws(() => createLocalBearerAuthenticator({
    playerToken: 'short',
    serverToken: SERVER_TOKEN,
    accountId: 'account-local',
    characterId: 'character-local',
  }), /at least 32 characters/);
  assert.throws(() => createLocalBearerAuthenticator({
    playerToken: PLAYER_TOKEN,
    serverToken: PLAYER_TOKEN,
    accountId: 'account-local',
    characterId: 'character-local',
  }), /must be distinct/);
});

test('starter weapon durable magazine tracks fire, reload, extraction, and re-admission across raids', async (t) => {
  const f = fixture(t, { manualCleanup: true });
  f.store.close();
  const catalog = loadShipboardCatalog();
  const epoch = issueLocalSessionLease({ filename: f.filename, credential: SERVER_TOKEN });
  let commitCounter = 0;
  const combatReceiver = {
    async verifyCommittedEffect({ binding }) {
      commitCounter += 1;
      return {
        schema_version: 1,
        status: 'COMMITTED',
        binding,
        commit_id: `starter-shot-commit-${commitCounter}`,
        commit_digest: `${commitCounter}`.padStart(64, 'a'),
      };
    },
  };
  const store = createLocalPlayerStore(f.filename, {
    catalog,
    session: { epoch, credential: SERVER_TOKEN },
    combatReceiver,
  });
  let raidCounter = 0;
  const admissionProvider = createLocalRaidAdmissionProvider(catalog.raidConfigs, {
    ids: {
      next: (kind) => {
        if (kind === 'raid_instance') {
          raidCounter += 1;
          return `${raidCounter}`.padStart(32, '0');
        }
        return `${kind}_${raidCounter}`;
      },
    },
    catalogId: catalog.catalogId,
    catalogVersion: catalog.catalogVersion,
  });
  const server = createGameApiServer({
    mode: 'local-listen-server',
    authenticator: f.authenticator,
    store,
    gameplayCatalog: catalog,
    admissionProvider,
  });
  t.after(async () => {
    if (server.listening) await new Promise((resolve) => server.close(resolve));
    try { store.close(); } catch {}
    await f.cleanup();
  });

  assert.equal(store.ensureStarterGrant('account-local').ok, true);
  const baseUrl = await listen(server);
  const firstAdmitRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'starter-lifecycle-admit-1' }),
  });
  assert.equal(firstAdmitRes.status, 200);
  const firstAdmit = await firstAdmitRes.json();
  assert.equal(firstAdmit.weapon_state_verified, true);
  assert.equal(firstAdmit.loadout_items.length, 4);
  const weapon = firstAdmit.loadout_items.find((entry) => entry.slot_id === 'weapon_primary');
  const reserve = firstAdmit.loadout_items.find((entry) => entry.slot_id === 'ammo_reserve');
  const weaponDef = catalog.items.get(weapon.definition_id);
  const startLoaded = weaponDef.weapon.initial_ammo;
  const startReserve = reserve.quantity;
  assert.deepEqual(firstAdmit.magazines, [{
    weapon_instance_id: weapon.instance_id,
    ammo_definition_id: weaponDef.weapon.ammo_definition_id,
    capacity: weaponDef.weapon.capacity,
    loaded_rounds: startLoaded,
    revision: 1,
  }]);

  const participantBase = `${baseUrl}/v1/raids/ship_maintenance_bay/participants/${firstAdmit.participant_id}`;
  const query = `?raid_instance_id=${firstAdmit.raid_instance_id}`;
  const getSnapshot = async () => {
    const res = await fetch(`${participantBase}/ammo-snapshot${query}`, { headers: headers(SERVER_TOKEN) });
    assert.equal(res.status, 200);
    return res.json();
  };
  const ackProjection = async (receipt) => {
    const snap = await getSnapshot();
    const res = await fetch(`${participantBase}/ammo-operations/${receipt.operation_id}/projection-ack`, {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        schema_version: 1,
        operation_id: receipt.operation_id,
        raid_instance_id: firstAdmit.raid_instance_id,
        participant_id: firstAdmit.participant_id,
        lease_epoch: epoch,
        payload_digest: receipt.payload_digest,
        expected_custody_revision: snap.snapshot.custody_revision,
        snapshot_digest: snap.snapshot_digest,
      }),
    });
    assert.equal(res.status, 200);
    return res.json();
  };
  const fireOne = async (opId, effectId) => {
    const snap = await getSnapshot();
    const res = await fetch(`${participantBase}/ammo-operations`, {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        schema_version: 1,
        operation_id: opId,
        raid_instance_id: firstAdmit.raid_instance_id,
        participant_id: firstAdmit.participant_id,
        weapon_instance_id: weapon.instance_id,
        lease_epoch: epoch,
        expected_custody_revision: snap.snapshot.custody_revision,
        expected_magazine_revision: snap.snapshot.magazines[0].revision,
        kind: 'FIRE',
        rounds: 1,
        debits: [],
        effect: { effect_id: effectId, payload: { shot: opId } },
      }),
    });
    assert.equal(res.status, 200);
    const receipt = await res.json();
    assert.equal(receipt.status, 'COMMITTED');
    await ackProjection(receipt);
    const completeRes = await fetch(`${participantBase}/ammo-operations/${opId}/effect-completion`, {
      method: 'POST',
      headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        schema_version: 1,
        operation_id: opId,
        effect_id: effectId,
        raid_instance_id: firstAdmit.raid_instance_id,
        participant_id: firstAdmit.participant_id,
        lease_epoch: epoch,
        payload_digest: receipt.payload_digest,
      }),
    });
    assert.equal(completeRes.status, 200);
    return receipt;
  };

  // Fire 2 rounds: startLoaded -> startLoaded - 2, startReserve unchanged
  await fireOne('b1000000000000000000000000000001', 'c1000000000000000000000000000001');
  await fireOne('b1000000000000000000000000000002', 'c1000000000000000000000000000002');
  let snap = await getSnapshot();
  assert.equal(snap.snapshot.magazines[0].loaded_rounds, startLoaded - 2);
  assert.equal(snap.snapshot.items.find((entry) => entry.instance_id === reserve.instance_id).quantity, startReserve);

  // Reload 2 rounds from reserve: startLoaded - 2 -> startLoaded, startReserve -> startReserve - 2
  const reloadRes = await fetch(`${participantBase}/ammo-operations`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      operation_id: 'b1000000000000000000000000000003',
      raid_instance_id: firstAdmit.raid_instance_id,
      participant_id: firstAdmit.participant_id,
      weapon_instance_id: weapon.instance_id,
      lease_epoch: epoch,
      expected_custody_revision: snap.snapshot.custody_revision,
      expected_magazine_revision: snap.snapshot.magazines[0].revision,
      kind: 'RELOAD',
      rounds: 2,
      debits: [{
        instance_id: reserve.instance_id,
        definition_id: reserve.definition_id,
        expected_quantity: startReserve,
        quantity: 2,
      }],
      effect: null,
    }),
  });
  assert.equal(reloadRes.status, 200);
  const reloadReceipt = await reloadRes.json();
  assert.equal(reloadReceipt.status, 'COMMITTED');
  await ackProjection(reloadReceipt);

  // Fire 1 more round: startLoaded -> startLoaded - 1, startReserve - 2 reserve
  await fireOne('b1000000000000000000000000000004', 'c1000000000000000000000000000004');
  snap = await getSnapshot();
  assert.equal(snap.snapshot.magazines[0].loaded_rounds, startLoaded - 1);
  assert.equal(snap.snapshot.items.find((entry) => entry.instance_id === reserve.instance_id).quantity, startReserve - 2);

  const carriedRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/inventory`, {
    headers: headers(SERVER_TOKEN),
  });
  assert.equal(carriedRes.status, 200);
  const carried = await carriedRes.json();
  assert.equal(carried.items.find((entry) => entry.instanceId === reserve.instance_id).quantity, startReserve - 2);

  // Rogue ad-hoc reserve debit at extraction while carrying weapon must fail closed
  const rogueExtract = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: {
        schemaVersion: 1, resultVersion: 1,
        raidInstanceId: firstAdmit.raid_instance_id,
        participantId: firstAdmit.participant_id,
        outcome: 'Extracted', reason: null,
        lootSnapshotRef: 'starter-lifecycle-snap-rogue',
        finalizedSequence: 1, idempotencyKey: 'starter-lifecycle-extract-rogue',
      },
      snapshot: {
        schemaVersion: 1, snapshotVersion: 1,
        reference: 'starter-lifecycle-snap-rogue',
        raidInstanceId: firstAdmit.raid_instance_id,
        participantId: firstAdmit.participant_id,
        finalizedSequence: 1,
        items: carried.items.map((entry) => entry.instanceId === reserve.instance_id
          ? { ...entry, quantity: 10 } : entry),
      },
    }),
  });
  assert.equal(rogueExtract.status, 409);
  assert.equal((await rogueExtract.json()).error.code, 'ITEM_SNAPSHOT_MISMATCH');

  // Authoritative extraction with exact remaining reserve + weapon succeeds
  const extractRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: {
        schemaVersion: 1, resultVersion: 1,
        raidInstanceId: firstAdmit.raid_instance_id,
        participantId: firstAdmit.participant_id,
        outcome: 'Extracted', reason: null,
        lootSnapshotRef: 'starter-lifecycle-snap-1',
        finalizedSequence: 1, idempotencyKey: 'starter-lifecycle-extract-1',
      },
      snapshot: {
        schemaVersion: 1, snapshotVersion: 1,
        reference: 'starter-lifecycle-snap-1',
        raidInstanceId: firstAdmit.raid_instance_id,
        participantId: firstAdmit.participant_id,
        finalizedSequence: 1,
        items: carried.items,
      },
    }),
  });
  assert.equal(extractRes.status, 200);
  const extracted = await extractRes.json();
  assert.equal(extracted.retained_inventory.stash.find((entry) => entry.instance_id === reserve.instance_id).quantity, startReserve - 2);

  // Re-admission into a second raid preserves remaining loaded rounds (no free refill) and reserve
  const secondAdmitRes = await fetch(`${baseUrl}/v1/raids/ship_transit_concourse/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'starter-lifecycle-admit-2' }),
  });
  assert.equal(secondAdmitRes.status, 200);
  const secondAdmit = await secondAdmitRes.json();
  assert.equal(secondAdmit.weapon_state_verified, true);
  assert.equal(secondAdmit.magazines.length, 1);
  assert.equal(secondAdmit.magazines[0].weapon_instance_id, weapon.instance_id);
  assert.equal(secondAdmit.magazines[0].loaded_rounds, startLoaded - 1);
  assert.equal(secondAdmit.loadout_items.find((entry) => entry.slot_id === 'ammo_reserve').quantity, startReserve - 2);
});

test('emergency re-supply recovers players wiped out with zero weapons and never triggers during active raid custody', async (t) => {
  const catalog = loadShipboardCatalog();
  let raidCounter = 0;
  const admissionProvider = createLocalRaidAdmissionProvider(new Map([['raid-maintenance', {
    raid_id: 'raid-maintenance',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  }]]), {
    ids: {
      next: (kind) => {
        if (kind === 'raid_instance') {
          raidCounter += 1;
          return `${raidCounter}`.padStart(32, '0');
        }
        return `${kind}_${raidCounter}`;
      },
    },
    catalogId: catalog.catalogId,
    catalogVersion: catalog.catalogVersion,
  });
  const f = fixture(t, { gameplayCatalog: catalog, admissionProvider });
  assert.equal(f.store.ensureStarterGrant('account-local').ok, true);
  const baseUrl = await listen(f.server);

  // Admit full starter kit into raid -> items are in active raid custody, stash is empty
  const firstAdmitRes = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'emergency-resupply-admit-1' }),
  });
  assert.equal(firstAdmitRes.status, 200);
  const firstAdmit = await firstAdmitRes.json();
  assert.equal(firstAdmit.loadout_items.length, 4);

  // Fetching profile during active raid custody MUST NOT issue emergency resupply
  const duringRaidProfile = await (await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.equal(duringRaidProfile.stash.length, 0);
  assert.equal(f.store.ensureEmergencyResupply('account-local').issued, false);

  // Disconnect / loss wipes all 4 starter items
  const lossRes = await fetch(`${baseUrl}/v1/raids/raid-maintenance/losses`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: {
        ...raidLossResult({
          outcome: 'Disconnected',
          idempotencyKey: 'emergency-resupply-loss-1',
        }),
        raidInstanceId: firstAdmit.raid_instance_id,
        participantId: firstAdmit.participant_id,
      },
    }),
  });
  assert.equal(lossRes.status, 200);
  const lossReceipt = await lossRes.json();
  assert.equal(lossReceipt.lost_item_ids.length, 4);
  // Loss receipt itself must still accurately report empty retained inventory
  assert.equal(lossReceipt.retained_inventory.stash.length, 0);
  assert.equal(lossReceipt.retained_inventory.slots.length, 0);

  // Fetching profile after wipeout automatically issues a free Emergency Re-Supply Kit
  const recoveredProfile = await (await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.equal(recoveredProfile.stash.length, catalog.starterGrant.items.length);
  assert.equal(recoveredProfile.slots.length, catalog.starterGrant.items.length);
  const primarySlot = recoveredProfile.loadout_items.find((item) => item.slot_id === 'weapon_primary');
  assert.ok(primarySlot, 'expected weapon_primary to be re-issued and equipped');
  assert.equal(primarySlot.location.kind, 'account');

  // Subsequent profile fetch does not duplicate the re-supply kit
  const secondProfile = await (await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.equal(secondProfile.stash.length, recoveredProfile.stash.length);

  // Player can immediately enter a fresh raid with verified weapon magazine authority
  const secondAdmitRes = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'emergency-resupply-admit-2' }),
  });
  assert.equal(secondAdmitRes.status, 200);
  const secondAdmit = await secondAdmitRes.json();
  assert.equal(secondAdmit.weapon_state_verified, true);
  assert.equal(secondAdmit.magazines.length, 1);
  assert.equal(secondAdmit.magazines[0].weapon_instance_id, primarySlot.instance_id);
});

test('orphaned unactivated raid custody recovers cleanly across local session restart without bypassing active raids', async (t) => {
  const directory = mkdtempSync(join(HERE, '.game-api-orphan-'));
  const filename = join(directory, 'local-player.sqlite');
  const raidsConfig = join(directory, 'local-raids.json');
  const catalog = loadShipboardCatalog();
  writeFileSync(raidsConfig, JSON.stringify({
    schema_version: 1,
    raids: [...catalog.raidConfigs.values()],
  }));
  const firstToken = 'orphan-first-server-credential-000000000000000000';
  const secondToken = 'orphan-second-server-credential-00000000000000000';
  const playerToken = 'orphan-player-credential-000000000000000000000000';
  const firstEpoch = issueLocalSessionLease({ filename, credential: firstToken });
  const nextFreePort = () => new Promise((resolve, reject) => {
    const probe = createServer();
    probe.once('error', reject);
    probe.listen(0, '127.0.0.1', () => {
      const { port } = probe.address();
      probe.close(() => resolve(port));
    });
  });
  const envBase = {
    PROXIMA_SERVICE_MODE: 'local-listen-server',
    PROXIMA_LOCAL_DATABASE_PATH: filename,
    PROXIMA_LOCAL_HOST: '127.0.0.1',
    PROXIMA_LOCAL_PLAYER_TOKEN: playerToken,
    PROXIMA_LOCAL_ACCOUNT_ID: 'account-orphan',
    PROXIMA_LOCAL_CHARACTER_ID: 'character-orphan',
    PROXIMA_LOCAL_RAID_CONFIG_PATH: raidsConfig,
    PROXIMA_LOG_HTTP_ERRORS: '1',
  };

  let running = await startLocalListenServerFromEnvironment({
    env: {
      ...envBase,
      PROXIMA_LOCAL_PORT: String(await nextFreePort()),
      PROXIMA_LOCAL_SERVER_TOKEN: firstToken,
      PROXIMA_LOCAL_LEASE_EPOCH: String(firstEpoch),
    },
  });
  t.after(async () => {
    try { await running?.close(); } catch {}
    rmSync(directory, { recursive: true, force: true });
  });

  const baseUrl1 = `http://127.0.0.1:${running.address.port}`;
  // Admit a raid and open a world loot source (exact real-world failure: RAID_ADMITTED + WORLD_LOOT_CUSTODY_COMMITTED, zero claims/shots)
  const admit1Res = await fetch(`${baseUrl1}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: headers(firstToken, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'orphan-admit-1' }),
  });
  assert.equal(admit1Res.status, 200);
  const admit1 = await admit1Res.json();
  assert.equal(admit1.loadout_items.length, 4);

  const openWorldLoot = await fetch(
    `${baseUrl1}/v1/raids/ship_maintenance_bay/loot-sources/shipboard.loot.maintenance_primary_parcel/open`,
    {
      method: 'POST',
      headers: headers(firstToken, { 'Content-Type': 'application/json' }),
      body: JSON.stringify({
        schema_version: 1,
        idempotency_key: 'orphan-world-loot-1',
      }),
    },
  );
  assert.equal(openWorldLoot.status, 200);

  // Confirm all 4 items are currently stranded in raid custody
  const strandedProfile = await (await fetch(`${baseUrl1}/v1/profile/loadout`, {
    headers: headers(playerToken),
  })).json();
  assert.equal(strandedProfile.stash.length, 0);
  assert.ok(strandedProfile.loadout_items.every((item) => item.location.kind === 'raid'));

  // Simulate process crash + launcher restart with a fresh lease epoch and port
  await running.close();
  running = null;
  const secondEpoch = issueLocalSessionLease({ filename, credential: secondToken });
  running = await startLocalListenServerFromEnvironment({
    env: {
      ...envBase,
      PROXIMA_LOCAL_PORT: String(await nextFreePort()),
      PROXIMA_LOCAL_SERVER_TOKEN: secondToken,
      PROXIMA_LOCAL_LEASE_EPOCH: String(secondEpoch),
    },
  });
  const baseUrl2 = `http://127.0.0.1:${running.address.port}`;

  // All 4 items must now be recovered back to stash & equipped slots
  const recoveredProfile = await (await fetch(`${baseUrl2}/v1/profile/loadout`, {
    headers: headers(playerToken),
  })).json();
  assert.equal(recoveredProfile.stash.length, 4);
  assert.equal(recoveredProfile.loadout_items.length, 4);
  assert.ok(recoveredProfile.loadout_items.every((item) => item.location.kind === 'account'));
  assert.deepEqual(
    recoveredProfile.stash.map((item) => item.instance_id).sort(),
    admit1.loadout_items.map((item) => item.instance_id).sort(),
  );

  // Verify audit trail recorded ORPHANED_RAID_CUSTODY_RECOVERED
  const auditDb = new DatabaseSync(filename);
  try {
    const auditRow = auditDb.prepare(
      `SELECT event, reference_id FROM local_audit WHERE event = 'ORPHANED_RAID_CUSTODY_RECOVERED'`,
    ).get();
    assert.equal(auditRow?.reference_id, admit1.raid_instance_id);
  } finally {
    auditDb.close();
  }

  // Player can immediately admit into a fresh raid after recovery
  const admit2Res = await fetch(`${baseUrl2}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: headers(secondToken, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'orphan-admit-2' }),
  });
  assert.equal(admit2Res.status, 200);
  const admit2 = await admit2Res.json();
  assert.equal(admit2.weapon_state_verified, true);

  // If a raid HAS committed ammo activity, recoverOrphanedLocalRaidCustody must skip it
  const weapon = admit2.loadout_items.find((item) => item.slot_id === 'weapon_primary');
  const snap = running.store.getFencedAmmoSnapshot({
    principal: { kind: 'local_listen_server', accountId: 'account-orphan', characterId: 'character-orphan' },
    raidId: 'ship_maintenance_bay',
    raidInstanceId: admit2.raid_instance_id,
    participantId: admit2.participant_id,
  }).snapshot;
  const fired = running.store.submitAmmoOperation({
    principal: { kind: 'local_listen_server', accountId: 'account-orphan', characterId: 'character-orphan' },
    raidId: 'ship_maintenance_bay',
    request: {
      schema_version: 1,
      operation_id: 'd1000000000000000000000000000001',
      raid_instance_id: admit2.raid_instance_id,
      participant_id: admit2.participant_id,
      weapon_instance_id: weapon.instance_id,
      lease_epoch: secondEpoch,
      expected_custody_revision: snap.custody_revision,
      expected_magazine_revision: snap.magazines[0].revision,
      kind: 'FIRE',
      rounds: 1,
      debits: [],
      effect: { effect_id: 'e1000000000000000000000000000001', payload: { shot: 'orphan-skip' } },
    },
  });
  assert.equal(fired.status, 'COMMITTED');
  const skipped = running.store.recoverOrphanedLocalRaidCustody('account-orphan');
  assert.equal(skipped.recovered, false);
  assert.deepEqual(skipped.skipped_raid_instance_ids, [admit2.raid_instance_id]);
});

test('Helios Arc starter grant, legacy migration, Traders/Marketplace alignment, and admission/extraction lifecycle', async (t) => {
  const heliosCatalog = loadShipboardCatalog();
  const legacyCatalog = Object.freeze({
    ...heliosCatalog,
    starterGrant: Object.freeze({
      grant_id: heliosCatalog.starterGrant.grant_id,
      items: [
        { slot_id: 'weapon_primary', definition_id: 'shipboard.weapon.pressure_rivet_carbine', quantity: 1 },
        { slot_id: 'ammo_reserve', definition_id: 'shipboard.ammo.captive_bolt_round', quantity: 18 },
        { slot_id: 'utility', definition_id: 'shipboard.equipment.handlamp', quantity: 1 },
        { slot_id: 'medical', definition_id: 'shipboard.medical.seal_patch', quantity: 2 },
      ],
    }),
  });

  // 1. Existing local DB starts with legacy pressure_rivet_carbine starter grant
  const directory = mkdtempSync(join(HERE, '.game-api-helios-'));
  const filename = join(directory, 'local-player.sqlite');
  let store = null;
  let server = null;
  t.after(async () => {
    if (server?.listening) {
      server.closeAllConnections?.();
      await new Promise((resolve) => server.close(resolve));
    }
    try { store?.close(); } catch {}
    rmSync(directory, { recursive: true, force: true });
  });

  const legacyStore = createLocalPlayerStore(filename, { catalog: legacyCatalog });
  assert.equal(legacyStore.ensureStarterGrant('account-local').ok, true);
  // Seed a stale legacy marketplace listing #1 so we verify automatic refresh to Helios Arc
  legacyStore.runBetaTransaction((db) => {
    db.exec(`CREATE TABLE IF NOT EXISTS beta_marketplace_listings (
      listing_id TEXT PRIMARY KEY,
      seller_account_id TEXT NOT NULL,
      item_instance_id TEXT,
      definition_id TEXT NOT NULL,
      display_name TEXT NOT NULL,
      category TEXT NOT NULL,
      quantity INTEGER NOT NULL CHECK(quantity > 0),
      unit_price INTEGER NOT NULL CHECK(unit_price > 0),
      total_price INTEGER NOT NULL CHECK(total_price > 0),
      listing_fee INTEGER NOT NULL CHECK(listing_fee >= 0),
      status TEXT NOT NULL CHECK(status IN ('ACTIVE', 'SOLD', 'CANCELLED')),
      buyer_account_id TEXT,
      escrow_provenance_json TEXT,
      created_at TEXT NOT NULL,
      updated_at TEXT NOT NULL
    ) STRICT;`);
    const now = new Date().toISOString();
    db.prepare(`INSERT INTO beta_marketplace_listings(
      listing_id, seller_account_id, item_instance_id, definition_id, display_name,
      category, quantity, unit_price, total_price, listing_fee, status,
      buyer_account_id, escrow_provenance_json, created_at, updated_at
    ) VALUES ('mkt_seed_001', 'shipboard_exchange', NULL, 'shipboard.weapon.pressure_rivet_carbine',
      'Pressure Rivet Carbine', 'weapon', 1, 3800, 3800, 0, 'ACTIVE', NULL, NULL, ?, ?)`).run(now, now);
  });
  legacyStore.close();

  // 2. Reopen under Helios Arc catalog -> upgrades starter kit without STARTER_GRANT_CONFLICT
  store = createLocalPlayerStore(filename, { catalog: heliosCatalog });
  const migration = store.ensureStarterGrant('account-local');
  assert.equal(migration.ok, true);
  assert.equal(migration.migrated, true);
  const authenticator = createLocalBearerAuthenticator({
    playerToken: PLAYER_TOKEN,
    serverToken: SERVER_TOKEN,
    accountId: 'account-local',
    characterId: 'character-local',
  });
  const admissionProvider = createLocalRaidAdmissionProvider(heliosCatalog.raidConfigs, {
    catalogId: heliosCatalog.catalogId,
    catalogVersion: heliosCatalog.catalogVersion,
  });
  server = createGameApiServer({
    mode: 'local-listen-server',
    authenticator,
    store,
    gameplayCatalog: heliosCatalog,
    admissionProvider,
  });
  const baseUrl = await listen(server);

  // Profile now has helios.weapon.ar7c equipped in weapon_primary
  const profile = await (await fetch(`${baseUrl}/v1/profile/loadout`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  const primary = profile.loadout_items.find((item) => item.slot_id === 'weapon_primary');
  assert.equal(primary?.definition_id, 'helios.weapon.ar7c');
  const ammoSlot = profile.loadout_items.find((item) => item.slot_id === 'ammo_reserve');
  assert.equal(ammoSlot?.definition_id, 'helios.ammo.556x45_fmj');

  // Traders & Marketplace lead with Helios Arc equipment (9 weapons, 7 calibers, armor, helmets, headsets)
  const traders = await (await fetch(`${baseUrl}/v1/economy/traders?page=1&page_size=30`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.equal(traders.items[0].definition_id, 'helios.weapon.ar7c');
  const traderIds = new Set(traders.items.map((item) => item.definition_id));
  for (const requiredId of [
    'helios.weapon.ar7c', 'helios.weapon.br47', 'helios.weapon.kx9', 'helios.weapon.mcs12',
    'helios.weapon.dm1_762', 'helios.weapon.lr9s', 'helios.weapon.hmg556', 'helios.weapon.cp9', 'helios.weapon.cp45',
    'helios.ammo.556x45_fmj', 'helios.ammo.762x39_fmj', 'helios.ammo.762x51_fmj',
    'helios.ammo.9x19_fmj', 'helios.ammo.45acp_fmj', 'helios.ammo.338lm_match', 'helios.ammo.12ga_buck',
    'helios.armor.light_rig', 'helios.armor.medium_carrier', 'helios.armor.heavy_carrier',
    'helios.helmet.base_bump', 'helios.helmet.tactical_ballistic', 'helios.helmet.heavy_enforcer',
    'helios.headset.ear_plugs', 'helios.headset.passive_earmuff',
    'helios.headset.electronic_earmuff', 'helios.headset.comms_headset',
  ]) {
    assert.ok(traderIds.has(requiredId), `expected Traders page 1 to include ${requiredId}`);
  }

  const marketplace = await (await fetch(`${baseUrl}/v1/marketplace/listings?page=1&page_size=30`, {
    headers: headers(PLAYER_TOKEN),
  })).json();
  assert.equal(marketplace.listings[0].definition_id, 'helios.weapon.ar7c');
  assert.equal(
    marketplace.listings.some((l) => l.definition_id === 'shipboard.weapon.pressure_rivet_carbine'),
    false,
    'legacy pressure_rivet_carbine must not appear in featured marketplace seed listings',
  );

  // Full admission & extraction round-trip with helios.weapon.ar7c
  const admitRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/admission`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'helios-admit-1' }),
  });
  assert.equal(admitRes.status, 200);
  const admission = await admitRes.json();
  assert.equal(admission.weapon_state_verified, true);
  assert.deepEqual(admission.magazines, [{
    weapon_instance_id: primary.instance_id,
    ammo_definition_id: 'helios.ammo.556x45_fmj',
    capacity: 30,
    loaded_rounds: 30,
    revision: 1,
  }]);

  const carried = await (await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/inventory`, {
    headers: headers(SERVER_TOKEN),
  })).json();
  assert.ok(carried.items.some((item) => item.definitionId === 'helios.weapon.ar7c'));

  const extractRes = await fetch(`${baseUrl}/v1/raids/ship_maintenance_bay/extractions`, {
    method: 'POST',
    headers: headers(SERVER_TOKEN, { 'Content-Type': 'application/json' }),
    body: JSON.stringify({
      schema_version: 1,
      result: {
        schemaVersion: 1,
        resultVersion: 1,
        raidInstanceId: admission.raid_instance_id,
        participantId: admission.participant_id,
        outcome: 'Extracted',
        reason: null,
        lootSnapshotRef: 'helios-extract-snap-1',
        finalizedSequence: 1,
        idempotencyKey: 'helios-extract-1',
      },
      snapshot: {
        schemaVersion: 1,
        snapshotVersion: 1,
        reference: 'helios-extract-snap-1',
        raidInstanceId: admission.raid_instance_id,
        participantId: admission.participant_id,
        finalizedSequence: 1,
        items: carried.items,
      },
    }),
  });
  assert.equal(extractRes.status, 200);
  const extracted = await extractRes.json();
  assert.equal(extracted.ok, true);
  assert.ok(extracted.retained_item_ids.includes(primary.instance_id));
});

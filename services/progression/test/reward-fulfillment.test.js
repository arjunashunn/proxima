import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { mkdirSync, readFileSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import test from 'node:test';
import { createLocalSqliteStore as createEconomyStore } from '../../economy/src/local-development/sqliteStore.js';
import { createEconomyService } from '../../economy/src/service.js';
import { createLocalSqliteStore as createInventoryStore } from '../../inventory/src/sqlite-store.js';
import { createInventoryService } from '../../inventory/src/service.js';
import {
  createGameApiServer,
  createLocalBearerAuthenticator,
  createLocalMissionProvider,
  createLocalPlayerStore,
  createLocalRaidAdmissionProvider,
  loadShipboardCatalog,
  loadShipboardMissionCatalog,
} from '../../game-api/src/index.js';
import { bindQuestRewardReferences, createQuestRewardCatalog } from '../src/reward-catalog.js';
import { createQuestRewardFulfillmentService } from '../src/reward-fulfillment.js';
import { createLocalQuestRewardOwnerStore } from '../src/local-development/rewardOwnerSqliteStore.js';
import { createProgressionService } from '../src/index.js';
import { createLocalSqliteStore as createProgressionStore } from '../src/local-development/sqliteStore.js';

const subjectId = 'player-1';
const scopeId = 'character-1';
const accountId = 'account-1';
const goalId = 'mission-reclamation-plant-return';
const eventType = 'shipboard.extraction.reclamation_plant';
const economyAuthorityId = 'quest-economy-authority';
const inventoryAuthorityId = 'quest-inventory-authority';
const permission = (principal, name) => principal.permissions.includes(name);
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort()
      .map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const sha256 = (value) => createHash('sha256').update(value, 'utf8').digest('hex');
const catalogDocument = JSON.parse(readFileSync(new URL('../content/provisional-reward-catalog.json', import.meta.url)));
const gameplayCatalog = loadShipboardCatalog();
const missionCatalog = loadShipboardMissionCatalog();
const rewardCatalog = createQuestRewardCatalog(catalogDocument, {
  supportedInventoryDefinitionIds: gameplayCatalog.document.items.map((item) => item.definition_id),
});
const catalog = bindQuestRewardReferences(missionCatalog.questCatalog, rewardCatalog);
const testDirectory = dirname(fileURLToPath(import.meta.url));

function createRewardStoreAdapter(store, failInventoryCommit) {
  return {
    read: () => store.read(),
    transaction(callback) {
      return store.transaction((tx) => callback({
        ...tx,
        markGrantVerified(entitlementId, authorityReceipt) {
          if (failInventoryCommit() && authorityReceipt.kind === 'inventory_item') {
            failInventoryCommit(false);
            throw new Error('injected reward-ledger write failure');
          }
          return tx.markGrantVerified(entitlementId, authorityReceipt);
        },
      }));
    },
  };
}

test('real local services reconcile a committed inventory grant after reward-ledger failure and restart', async (t) => {
  const suffix = randomUUID();
  const files = {
    progression: join('services', 'progression', 'test', `.reward-progression-${suffix}.sqlite`),
    reward: join('services', 'progression', 'test', `.reward-owner-${suffix}.sqlite`),
    economy: join('services', 'progression', 'test', `.reward-economy-${suffix}.sqlite`),
    inventory: join('services', 'progression', 'test', `.reward-inventory-${suffix}.sqlite`),
  };
  const stores = [];
  t.after(() => {
    for (const store of stores) {
      try { store.close(); } catch {}
    }
    for (const filename of Object.values(files)) rmSync(filename, { force: true });
  });

  let failInventoryCommit = true;
  let rewardOwner;
  let progressionStore;
  let rewardStore;
  let economyStore;
  let inventoryStore;
  let progression;
  let economy;
  let inventory;

  function makeProgression() {
    progressionStore = createProgressionStore(files.progression);
    stores.push(progressionStore);
    progression = createProgressionService({
      store: progressionStore,
      catalog,
      authenticator: {
        authenticate(token) {
          const principals = {
            'player-token': {
              id: 'player-service', kind: 'player', trusted: true, subjectId, scopeId,
              permissions: ['quest.play'],
            },
            'raid-token': {
              id: 'raid-evidence-authority', kind: 'raid_evidence_service', trusted: true,
              subjectId, scopeId, permissions: ['quest.record-evidence'],
            },
            'progression-worker-token': {
              id: 'quest-reward-worker', kind: 'quest_reward_service', trusted: true,
              subjectId, scopeId, permissions: ['quest.read-outbox', 'quest.apply-receipt'],
            },
          };
          return principals[token] ?? null;
        },
      },
      policy: {
        authorize({ action, principal }) {
          if (action === 'ReadProgress' || action === 'AcceptGoal') return principal.kind === 'player';
          if (action === 'RecordEvidence') return principal.kind === 'raid_evidence_service';
          if (action === 'ReadEntitlementOutbox' || action === 'ApplyEntitlementReceipt') {
            return principal.kind === 'quest_reward_service';
          }
          return false;
        },
        verifyServerEvidence({ evidence, principal }) {
          return principal.kind === 'raid_evidence_service'
            && evidence.sourceEventId === 'verified-extraction-event'
            && evidence.eventType === eventType;
        },
        verifyRaidResult: () => false,
        verifyEntitlementReceipt: ({ receipt, subjectId: receiptSubject, scopeId: receiptScope }) =>
          receiptSubject === subjectId && receiptScope === scopeId
          && rewardOwner?.verifyReceipt(receipt) === true,
        verifyReconciliationDecision: () => false,
      },
    });
  }

  function makeAuthorities() {
    economyStore = createEconomyStore(files.economy);
    stores.push(economyStore);
    economy = createEconomyService({
      store: economyStore,
      authenticator: {
        authenticate(token) {
          return token === 'economy-token' ? {
            id: economyAuthorityId, kind: 'quest_reward_service', trusted: true,
            permissions: ['economy.issue'],
          } : null;
        },
      },
      authorizer: {
        authorize: (request) => ({ allowed: rewardOwner?.authorizeEconomyOperation(request) === true }),
      },
      clock: { now: () => '2025-01-01T00:00:00.000Z' },
      currencies: rewardCatalog.currencies,
      policies: rewardCatalog.policies,
    });

    inventoryStore = createInventoryStore(files.inventory);
    stores.push(inventoryStore);
    inventory = createInventoryService({
      store: inventoryStore,
      authority: {
        authenticate(token) {
          return token === 'inventory-token'
            ? { id: inventoryAuthorityId, trusted: true }
            : null;
        },
        authorize: ({ principal, action, account_id }) => ({
          allowed: principal.id === inventoryAuthorityId
            && ['ADMIT_ITEM', 'READ_ACCOUNT_INVENTORY'].includes(action) && account_id === accountId,
        }),
      },
      verifier: {
        verifyItemAdmission: (request) =>
          rewardOwner?.verifyInventoryAdmission(request) ?? { verified: false },
        verifyLocationTransition: () => ({ verified: false }),
      },
      clock: { now: () => '2025-01-01T00:00:00.000Z' },
    });
  }

  function makeRewardOwner() {
    const rawStore = createLocalQuestRewardOwnerStore(files.reward);
    stores.push(rawStore);
    const store = createRewardStoreAdapter(rawStore, (value) => {
      if (value !== undefined) failInventoryCommit = value;
      return failInventoryCommit;
    });
    rewardStore = store;
    rewardOwner = createQuestRewardFulfillmentService({
      store,
      authenticator: {
        authenticate(token) {
          return token === 'reward-worker-token' ? {
            id: 'reward-worker', kind: 'quest_reward_service', trusted: true,
            subjectId, scopeId, permissions: ['quest.fulfill'],
          } : null;
        },
      },
      policy: {
        authorize: ({ action, principal }) =>
          action === 'FulfillQuestEntitlements' && principal.id === 'reward-worker',
      },
      progression,
      progressionCredentialFor: (principal) =>
        principal.subjectId === subjectId && principal.scopeId === scopeId
          ? 'progression-worker-token' : null,
      economy,
      economyCredentialFor: () => 'economy-token',
      inventory,
      inventoryCredentialFor: () => 'inventory-token',
      verifyInventoryReceipt: ({ authorityId, receipt, request }) => {
        if (authorityId !== inventoryAuthorityId) return false;
        const operation = inventoryStore.read().getOperation(request.idempotency_key);
        const expectedDigest = sha256(canonical({
          operation_type: 'ADMIT_ITEM',
          principal_id: inventoryAuthorityId,
          account_id: request.account_id,
          payload: request,
        }));
        const verified = operation?.status === 'ACCEPTED'
          && operation.operation_type === 'ADMIT_ITEM'
          && operation.operation_id === receipt.operation_id
          && operation.payload_digest === expectedDigest
          && operation.result?.item?.instance_id === request.item.instance_id
          && operation.result?.item?.definition_id === request.item.definition_id
          && operation.result?.item?.quantity === request.item.quantity;
        return verified;
      },
      resolveAccount: ({ subjectId: requestedSubject, scopeId: requestedScope }) =>
        requestedSubject === subjectId && requestedScope === scopeId ? accountId : null,
      rewardCatalog,
      economyAuthorityId,
      inventoryAuthorityId,
    });
  }

  makeProgression();
  makeAuthorities();
  makeRewardOwner();

  const accepted = progression.acceptGoal('player-token', {
    goalId,
    goalVersion: catalog.goals[goalId].version,
    acceptanceId: 'accept-reclamation-1',
    idempotencyKey: 'accept-reclamation-1',
  });
  assert.equal(accepted.ok, true);
  const evidence = {
    sourceEventId: 'verified-extraction-event',
    contributionId: 'verified-extraction-contribution',
    raidInstanceId: 'raid-instance-1',
    participantId: 'participant-1',
    eventType,
    subjectId,
    scopeId,
    serverSequence: 1,
  };
  const completed = progression.recordEvidence('raid-token', {
    goalId,
    objectiveId: 'reclamation-plant-extraction',
    evidence,
    idempotencyKey: 'record-reclamation-extraction-1',
  });
  assert.equal(completed.ok, true);
  assert.equal(completed.receipt.accepted, true);
  assert.equal(completed.receipt.entitlementIntents.length, 2);

  const firstAttempt = await rewardOwner.fulfillPending('reward-worker-token');
  assert.equal(firstAttempt.ok, false);
  assert.equal(firstAttempt.results.filter((result) => result.ok).length, 1);
  const interrupted = firstAttempt.results.find((result) => result.code === 'REWARD_LEDGER_UNAVAILABLE');
  assert.ok(interrupted, JSON.stringify(firstAttempt.results));
  assert.equal(economy.getBalance(accountId, 'credits'), 200);
  assert.equal((await inventory.getAccountInventory('inventory-token', accountId)).length, 1);
  assert.equal(progression.getPendingEntitlementIntents('progression-worker-token').intents.length, 1);
  assert.equal(rewardStore.read().getByEntitlement(interrupted.entitlementId).grantStatus, 'PENDING');

  for (const store of [progressionStore, rewardStore, economyStore, inventoryStore]) {
    try { store.close(); } catch {}
  }
  rewardOwner = undefined;
  makeProgression();
  makeAuthorities();
  makeRewardOwner();

  const recovered = await rewardOwner.fulfillPending('reward-worker-token');
  assert.equal(recovered.ok, true);
  assert.equal(recovered.results.length, 1);
  assert.equal(recovered.results[0].ok, true);
  assert.equal(recovered.results[0].receipt.authorityReceipt.kind, 'inventory_item');
  assert.equal(recovered.results[0].receipt.goalId, goalId);
  assert.equal(recovered.results[0].receipt.completionId, completed.receipt.completionId);
  assert.equal(recovered.results[0].receipt.subjectId, subjectId);
  assert.equal(recovered.results[0].receipt.scopeId, scopeId);
  assert.equal(recovered.results[0].receipt.idempotencyKey.length > 0, true);

  assert.equal(economy.getBalance(accountId, 'credits'), 200);
  const owned = await inventory.getAccountInventory('inventory-token', accountId);
  assert.equal(owned.length, 1);
  assert.equal(owned[0].definition_id, 'shipboard.salvage.recovered_lithium_cell');
  assert.equal(progression.getPendingEntitlementIntents('progression-worker-token').intents.length, 0);

  const receipt = rewardOwner.getReceipt(recovered.results[0].receipt.receiptRef);
  assert.deepEqual(receipt, recovered.results[0].receipt);
  assert.equal(rewardOwner.verifyReceipt(receipt), true);
  assert.equal(rewardOwner.verifyReceipt({ ...receipt, goalId: 'mission-transit-concourse-return' }), false);
  assert.equal(rewardOwner.verifyReceipt({ ...receipt, accepted: false }), false);
});

test('real reward owner receipt is applied through the game-api mission provider port', async (t) => {
  const suffix = randomUUID();
  const directory = join(testDirectory, `.reward-mission-${suffix}`);
  mkdirSync(directory);
  const token = {
    player: 'player-token-that-is-random-and-long-enough-001',
    server: 'server-token-that-is-random-and-long-enough-002',
  };
  const playerFile = join(directory, 'player.sqlite');
  const progressionFile = join(directory, 'mission-progress.sqlite');
  const ownerFile = join(directory, 'reward-owner.sqlite');
  const economyFile = join(directory, 'economy.sqlite');
  const inventoryFile = join(directory, 'inventory.sqlite');
  let server;
  let missionProvider;
  let playerStore;
  let rewardStore;
  let economyStore;
  let inventoryStore;
  let rewardOwner;

  t.after(async () => {
    if (server?.listening) await new Promise((resolve) => server.close(resolve));
    try { missionProvider?.close(); } catch {}
    try { playerStore?.close(); } catch {}
    try { rewardStore?.close(); } catch {}
    try { economyStore?.close(); } catch {}
    try { inventoryStore?.close(); } catch {}
    rmSync(directory, { recursive: true, force: true });
  });

  const loadedMissions = loadShipboardMissionCatalog();
  const missionCatalog = {
    ...loadedMissions,
    missions: new Map([...loadedMissions.missions].map(([id, mission]) => [
      id, { ...mission, available: true, unavailable_reason: null },
    ])),
    questCatalog: bindQuestRewardReferences(loadedMissions.questCatalog, rewardCatalog),
  };
  const gameplay = loadShipboardCatalog();
  playerStore = createLocalPlayerStore(playerFile, { catalog: gameplay });
  const authenticator = createLocalBearerAuthenticator({
    playerToken: token.player,
    serverToken: token.server,
    accountId: 'account-local',
    characterId: 'character-local',
  });
  const readinessAuthority = {
    withReadiness(binding, action) {
      if (!missionCatalog.missions.get(binding.mission_id)?.available) return null;
      const now = Date.now();
      return action({
        schema_version: 1,
        binding,
        issued_at_ms: now,
        expires_at_ms: now + 1000,
        lease_id: 'test-mission-lease',
        proof: 'test-only-readiness-proof',
      });
    },
    verifyReadiness: () => true,
  };
  const missionEvidenceAuthority = { verifyEvidence: () => true };
  const rewardReceiptAuthority = {
    getReceipt: (receiptRef) => rewardOwner?.getReceipt(receiptRef) ?? null,
    verifyReceipt: (receipt) => rewardOwner?.verifyReceipt(receipt) === true,
  };
  missionProvider = createLocalMissionProvider({
    playerStore,
    progressionDatabasePath: progressionFile,
    localAuthenticator: authenticator,
    playerToken: token.player,
    serverToken: token.server,
    catalog: missionCatalog,
    readinessAuthority,
    missionEvidenceAuthority,
    rewardReceiptAuthority,
  });
  const admissionProvider = createLocalRaidAdmissionProvider(new Map([['raid-maintenance', {
    raid_id: 'raid-maintenance',
    map_id: 'ship_maintenance_bay',
    map_package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid',
  }]]), {
    ids: {
      next: (kind) => kind === 'raid_instance'
        ? '00000000000000000000000000000001'
        : `${kind}_${kind === 'participant' ? 'player-1' : 'admission-1'}`,
    },
    catalogId: gameplay.catalogId,
    catalogVersion: gameplay.catalogVersion,
  });
  server = createGameApiServer({
    mode: 'local-listen-server',
    authenticator,
    store: playerStore,
    gameplayCatalog: gameplay,
    admissionProvider,
    missionProvider,
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  const baseUrl = `http://127.0.0.1:${server.address().port}`;

  const playerPrincipal = authenticator.authenticate(token.player);
  const accepted = playerStore.acceptMissionWithSecurityGate('account-local', () =>
    missionProvider.acceptMission({
      missionId: 'shipboard-maintenance-bay-return',
      idempotencyKey: 'accept-reward-mission',
      principal: playerPrincipal,
    }));
  assert.equal(accepted.ok, true);

  const admission = await fetch(`${baseUrl}/v1/raids/raid-maintenance/admission`, {
    method: 'POST',
    headers: {
      Authorization: `Bearer ${token.server}`,
      'Content-Type': 'application/json',
    },
    body: JSON.stringify({ schema_version: 1, idempotency_key: 'reward-mission-admission' }),
  });
  assert.equal(admission.status, 200);
  const extraction = await fetch(`${baseUrl}/v1/raids/raid-maintenance/extractions`, {
    method: 'POST',
    headers: {
      Authorization: `Bearer ${token.server}`,
      'Content-Type': 'application/json',
    },
    body: JSON.stringify({
      schema_version: 1,
      result: {
        schemaVersion: 1,
        resultVersion: 1,
        raidInstanceId: '00000000000000000000000000000001',
        participantId: 'participant_player-1',
        outcome: 'Extracted',
        reason: null,
        lootSnapshotRef: 'mission-snapshot-1',
        finalizedSequence: 4,
        idempotencyKey: 'reward-mission-extraction',
      },
      snapshot: {
        schemaVersion: 1,
        snapshotVersion: 1,
        reference: 'mission-snapshot-1',
        raidInstanceId: '00000000000000000000000000000001',
        participantId: 'participant_player-1',
        finalizedSequence: 4,
        items: [],
      },
    }),
  });
  assert.equal(extraction.status, 200, await extraction.text());

  await missionProvider.getProviderViews({ accountId: 'account-local', principal: playerPrincipal });
  const pending = missionProvider.rewardProgression.getPendingEntitlementIntents(token.server);
  assert.equal(pending.ok, true);
  assert.equal(pending.intents.length, 1);
  assert.equal(pending.intents[0].goalId, 'mission-maintenance-bay-return');
  assert.equal(
    missionProvider.rewardProgression.getPendingEntitlementIntents(token.player).code,
    'FORBIDDEN',
  );

  economyStore = createEconomyStore(economyFile);
  inventoryStore = createInventoryStore(inventoryFile);
  const economy = createEconomyService({
    store: economyStore,
    authenticator: {
      authenticate: (credential) => credential === 'mission-economy-token'
        ? {
          id: economyAuthorityId, kind: 'quest_reward_service', trusted: true,
          permissions: ['economy.issue'],
        } : null,
    },
    authorizer: {
      authorize: (request) => ({
        allowed: rewardOwner?.authorizeEconomyOperation(request) === true,
      }),
    },
    clock: { now: () => '2025-01-02T00:00:00.000Z' },
    currencies: rewardCatalog.currencies,
    policies: rewardCatalog.policies,
  });
  const inventory = createInventoryService({
    store: inventoryStore,
    authority: {
      authenticate: (credential) => credential === 'mission-inventory-token'
        ? { id: inventoryAuthorityId, trusted: true } : null,
      authorize: ({ principal, action, account_id }) => ({
        allowed: principal.id === inventoryAuthorityId
          && ['ADMIT_ITEM', 'READ_ACCOUNT_INVENTORY'].includes(action)
          && account_id === 'account-local',
      }),
    },
    verifier: {
      verifyItemAdmission: (request) =>
        rewardOwner?.verifyInventoryAdmission(request) ?? { verified: false },
      verifyLocationTransition: () => ({ verified: false }),
    },
    clock: { now: () => '2025-01-02T00:00:00.000Z' },
  });
  rewardStore = createLocalQuestRewardOwnerStore(ownerFile);
  rewardOwner = createQuestRewardFulfillmentService({
    store: rewardStore,
    authenticator: {
      authenticate: (credential) => credential === 'mission-reward-worker-token'
        ? {
          id: 'mission-reward-worker', kind: 'quest_reward_service', trusted: true,
          subjectId: 'account-local', scopeId: 'character-local', permissions: ['quest.fulfill'],
        } : null,
    },
    policy: {
      authorize: ({ action, principal }) =>
        action === 'FulfillQuestEntitlements' && principal.id === 'mission-reward-worker',
    },
    progression: missionProvider.rewardProgression,
    progressionCredentialFor: (principal) =>
      principal.subjectId === 'account-local' && principal.scopeId === 'character-local'
        ? token.server : null,
    economy,
    economyCredentialFor: () => 'mission-economy-token',
    inventory,
    inventoryCredentialFor: () => 'mission-inventory-token',
    verifyInventoryReceipt: () => false,
    resolveAccount: ({ subjectId: requestedSubject, scopeId: requestedScope }) =>
      requestedSubject === 'account-local' && requestedScope === 'character-local'
        ? 'account-local' : null,
    rewardCatalog,
    economyAuthorityId,
    inventoryAuthorityId,
  });

  const fulfilled = await rewardOwner.fulfillPending('mission-reward-worker-token');
  assert.equal(fulfilled.ok, true);
  assert.equal(fulfilled.results.length, 1);
  assert.equal(fulfilled.results[0].receipt.authorityReceipt.kind, 'currency');
  assert.equal(fulfilled.results[0].receipt.goalId, pending.intents[0].goalId);
  assert.equal(rewardOwner.verifyReceipt(fulfilled.results[0].receipt), true);
  assert.equal(missionProvider.rewardProgression.getPendingEntitlementIntents(token.server).intents.length, 0);
  assert.equal(economy.getBalance('account-local', 'credits'), 125);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { randomUUID } from 'node:crypto';
import { createEconomyService } from '../../../services/economy/src/service.js';
import { createLocalSqliteStore as createEconomySqliteStore } from '../../../services/economy/src/local-development/sqliteStore.js';
import {
  createHideoutCurrencyBridge,
  createHideoutState,
  createLocalSqliteStore,
} from '../src/index.js';
import { definition as baseDefinition, evidence, limits } from '../support/fixtures.js';

const packageDirectory = fileURLToPath(new URL('..', import.meta.url));

function fixture(t) {
  const directory = join(packageDirectory, `.bridge-test-${randomUUID()}`);
  mkdirSync(directory);
  const stores = [];
  t.after(() => {
    for (const store of stores) store.close();
    rmSync(directory, { recursive: true, force: true });
  });
  return {
    filename: name => join(directory, name),
    openHideout: () => {
      const store = createLocalSqliteStore(join(directory, 'hideout.sqlite'));
      stores.push(store);
      return store;
    },
    openEconomy: () => {
      const store = createEconomySqliteStore(join(directory, 'economy.sqlite'));
      stores.push(store);
      return store;
    },
  };
}

function economyDefinition() {
  const value = structuredClone(baseDefinition);
  value.revision = 2;
  for (const upgrade of value.upgrades) {
    upgrade.requiredParticipantIds = ['economy', 'hideout'];
    upgrade.requiredGrantRefs = [];
    upgrade.requiredCommitmentRefs = [];
  }
  return value;
}

function initialState(definition) {
  const state = createHideoutState({
    hideoutId: 'hideout-1',
    ownerId: 'account-1',
    definition,
  }, limits);
  return {
    ...state,
    facilities: [
      { facilityId: 'return-point', stageId: 'open' },
      { facilityId: 'locker', stageId: 'standard' },
    ],
  };
}

function economyService(store, getHideoutStore) {
  return createEconomyService({
    store,
    authenticator: {
      authenticate: credential => ({
        'economy-secret': {
          id: 'hideout-service',
          kind: 'hideout_service',
          trusted: true,
          permissions: ['economy.spend'],
        },
        'reward-secret': {
          id: 'test-reward-service',
          kind: 'reward_service',
          trusted: true,
          permissions: ['economy.issue'],
        },
      })[credential] ?? null,
    },
    authorizer: {
      authorize: ({ principal, operation }) => {
        if (operation.direction === 'CREDIT') {
          return { allowed: principal.kind === 'reward_service' &&
            operation.source_reference === 'test:funding' };
        }
        const key = operation.source_reference.startsWith('hideout:')
          ? operation.source_reference.slice('hideout:'.length) : null;
        const pending = key && getHideoutStore().getOperation(key);
        const request = pending?.economyRequest;
        return { allowed: principal.kind === 'hideout_service' &&
          pending?.status === 'Pending' &&
          request?.account_id === operation.account_id &&
          request?.currency_id === operation.currency_id &&
          request?.policy_id === operation.policy_id &&
          request?.policy_revision === operation.policy_revision &&
          request?.amount_minor === operation.amount_minor &&
          request?.source_reference === operation.source_reference };
      },
    },
    clock: { now: () => '2026-01-01T00:00:00.000Z' },
    currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
    policies: [
      {
        policy_id: 'test-funding', revision: 'r1', direction: 'CREDIT', currency_id: 'credits',
        max_amount_minor: 500, permission: 'economy.issue', allowed_principal_kinds: ['reward_service'],
      },
      {
        policy_id: 'hideout-upgrade', revision: 'r1', direction: 'DEBIT', currency_id: 'credits',
        max_amount_minor: 100, permission: 'economy.spend', allowed_principal_kinds: ['hideout_service'],
      },
    ],
  });
}

function bridge({ store, economy, definition, chargeProvider } = {}) {
  return createHideoutCurrencyBridge({
    store,
    authenticator: {
      authenticate: credential => ({
        'player-secret': { id: 'actor-1', kind: 'player', trusted: true },
        'reconciler-secret': { id: 'reconciler-1', kind: 'hideout_reconciler_service', trusted: true },
      })[credential] ?? null,
    },
    authorizer: {
      authorize: ({ principal, hideoutId }) => principal.kind === 'player'
        ? {
          allowed: true,
          hideoutId,
          ownerId: 'account-1',
          authorizationVersion: 4,
        }
        : { allowed: false },
    },
    economy,
    economyCredential: 'economy-secret',
    economyPrincipalId: 'hideout-service',
    definitionProvider: async (definitionId, revision) =>
      definition.definitionId === definitionId && definition.revision === revision ? definition : null,
    dependencyEvidenceProvider: async ({ ownerId }) => ({ ...evidence, ownerId }),
    economyChargeProvider: chargeProvider ?? (async () => ({
      currency_id: 'credits',
      policy_id: 'hideout-upgrade',
      policy_revision: 'r1',
      amount_minor: 25,
    })),
    limits,
    clock: { now: () => '2026-01-01T00:00:00.000Z' },
    reconcilerPrincipalKind: 'hideout_reconciler_service',
  });
}

function action(overrides = {}) {
  return {
    schemaVersion: 1,
    hideoutId: 'hideout-1',
    upgradeId: 'expand-locker',
    expectedRevision: 0,
    idempotencyKey: 'upgrade-locker-1',
    ...overrides,
  };
}

test('authenticated upgrade debits Economy and commits hideout state with durable replay', async t => {
  const file = fixture(t);
  const definition = economyDefinition();
  const hideoutStore = file.openHideout();
  hideoutStore.createInitialState(initialState(definition));
  const economyStore = file.openEconomy();
  const economy = economyService(economyStore, () => hideoutStore);
  economy.apply('reward-secret', {
    schema_version: '1',
    idempotency_key: 'fund-hideout-owner',
    account_id: 'account-1',
    currency_id: 'credits',
    policy_id: 'test-funding',
    policy_revision: 'r1',
    amount_minor: 100,
    source_reference: 'test:funding',
  });

  const service = bridge({ store: hideoutStore, economy, definition });
  const result = await service.submitUpgrade('player-secret', action());
  assert.equal(result.status, 'Committed');
  assert.equal(result.receipt.status, 'Committed');
  assert.equal(hideoutStore.getState('hideout-1').facilities[1].stageId, 'expanded');
  assert.equal(economy.getBalance('account-1', 'credits'), 75);
  assert.deepEqual(economy.ledger('account-1', 'credits').map(entry => entry.direction), ['CREDIT', 'DEBIT']);
  assert.equal(hideoutStore.verifyAuditChain(), true);
  assert.equal(economy.verifyAuditChain(), true);

  const replay = await service.submitUpgrade('player-secret', action());
  assert.equal(replay.status, 'Replay');
  assert.deepEqual(replay.receipt, result.receipt);
  assert.equal(economy.getBalance('account-1', 'credits'), 75);
  assert.equal(hideoutStore.getState('hideout-1').revision, 1);
  assert.equal((await service.submitUpgrade('player-secret', action({ expectedRevision: 1 }))).reason,
    'IdempotencyPayloadMismatch');
});

test('serializes the same idempotency key across separate SQLite connections', async t => {
  const file = fixture(t);
  const definition = economyDefinition();
  const firstStore = file.openHideout();
  firstStore.createInitialState(initialState(definition));
  const secondStore = file.openHideout();
  const economyStore = file.openEconomy();
  const economy = economyService(economyStore, () => firstStore);
  economy.apply('reward-secret', {
    schema_version: '1',
    idempotency_key: 'fund-concurrent-owner',
    account_id: 'account-1',
    currency_id: 'credits',
    policy_id: 'test-funding',
    policy_revision: 'r1',
    amount_minor: 100,
    source_reference: 'test:funding',
  });
  const firstService = bridge({ store: firstStore, economy, definition });
  const secondService = bridge({ store: secondStore, economy, definition });
  const results = await Promise.all([
    firstService.submitUpgrade('player-secret', action({ idempotencyKey: 'concurrent-upgrade' })),
    secondService.submitUpgrade('player-secret', action({ idempotencyKey: 'concurrent-upgrade' })),
  ]);
  assert.ok(results.every(result => ['Committed', 'Replay', 'Pending'].includes(result.status)));
  assert.equal(firstStore.getState('hideout-1').revision, 1);
  assert.equal((await secondService.submitUpgrade(
    'player-secret',
    action({ idempotencyKey: 'concurrent-upgrade' }),
  )).status, 'Replay');
  assert.equal(economy.getBalance('account-1', 'credits'), 75);
  assert.equal(economy.ledger('account-1', 'credits').filter(entry => entry.direction === 'DEBIT').length, 1);
  assert.equal(firstStore.verifyAuditChain(), true);
});

test('recovers a debit committed before hideout acknowledgement loss without a second debit', async t => {
  const file = fixture(t);
  const definition = economyDefinition();
  let hideoutStore = file.openHideout();
  hideoutStore.createInitialState(initialState(definition));
  let economyStore = file.openEconomy();
  let economy = economyService(economyStore, () => hideoutStore);
  economy.apply('reward-secret', {
    schema_version: '1',
    idempotency_key: 'fund-recovery-owner',
    account_id: 'account-1',
    currency_id: 'credits',
    policy_id: 'test-funding',
    policy_revision: 'r1',
    amount_minor: 100,
    source_reference: 'test:funding',
  });
  let failAfterDebit = true;
  const interruptedEconomy = {
    apply: async (...args) => {
      const receipt = economy.apply(...args);
      if (failAfterDebit) {
        failAfterDebit = false;
        throw new Error('simulated process loss after durable debit');
      }
      return receipt;
    },
  };
  const firstService = bridge({ store: hideoutStore, economy: interruptedEconomy, definition });
  assert.deepEqual(await firstService.submitUpgrade('player-secret', action()), {
    status: 'Pending',
    reason: 'OutcomeUncertain',
  });
  assert.equal(hideoutStore.getState('hideout-1').facilities[1].stageId, 'standard');
  assert.equal(hideoutStore.getOperation('upgrade-locker-1').status, 'Pending');
  assert.equal(economy.getBalance('account-1', 'credits'), 75);

  hideoutStore.close();
  economyStore.close();
  hideoutStore = file.openHideout();
  economyStore = file.openEconomy();
  economy = economyService(economyStore, () => hideoutStore);
  const recoveredService = bridge({ store: hideoutStore, economy, definition });
  const recovered = await recoveredService.reconcilePending('reconciler-secret');
  assert.equal(recovered.status, 'Reconciled');
  assert.deepEqual(recovered.results, [{
    idempotencyKey: 'upgrade-locker-1',
    status: 'Committed',
    reason: null,
  }]);
  assert.equal(hideoutStore.getState('hideout-1').facilities[1].stageId, 'expanded');
  assert.equal(hideoutStore.getState('hideout-1').revision, 1);
  assert.equal(hideoutStore.getOperation('upgrade-locker-1').status, 'Committed');
  assert.equal(economy.getBalance('account-1', 'credits'), 75);
  assert.deepEqual(economy.ledger('account-1', 'credits').map(entry => entry.direction), ['CREDIT', 'DEBIT']);
  assert.equal(hideoutStore.verifyAuditChain(), true);
  assert.equal(economy.verifyAuditChain(), true);
  assert.equal((await recoveredService.submitUpgrade('player-secret', action())).status, 'Replay');
});

test('persists insufficient-funds rejection and gates missing inventory authority', async t => {
  const file = fixture(t);
  const definition = economyDefinition();
  const hideoutStore = file.openHideout();
  hideoutStore.createInitialState(initialState(definition));
  const economyStore = file.openEconomy();
  const economy = economyService(economyStore, () => hideoutStore);
  const service = bridge({ store: hideoutStore, economy, definition });
  const rejected = await service.submitUpgrade('player-secret', action());
  assert.equal(rejected.status, 'Rejected');
  assert.equal(rejected.reason, 'InsufficientFunds');
  assert.equal(hideoutStore.getOperation('upgrade-locker-1').status, 'Rejected');
  assert.equal(hideoutStore.getState('hideout-1').revision, 0);
  assert.equal((await service.submitUpgrade('player-secret', action())).status, 'Replay');
  assert.equal(economy.ledger().length, 0);

  const inventoryBoundDefinition = structuredClone(definition);
  inventoryBoundDefinition.upgrades.find(item => item.upgradeId === 'expand-locker')
    .requiredParticipantIds = ['hideout', 'inventory'];
  const secondStore = file.openHideout();
  secondStore.createInitialState({
    ...initialState(inventoryBoundDefinition),
    hideoutId: 'hideout-2',
  });
  const gatedService = bridge({
    store: secondStore,
    economy,
    definition: inventoryBoundDefinition,
  });
  const gated = await gatedService.submitUpgrade('player-secret', action({
    hideoutId: 'hideout-2',
    idempotencyKey: 'upgrade-inventory-bound',
  }));
  assert.deepEqual(gated, { status: 'Unavailable', reason: 'RequiredParticipantUnavailable' });
  assert.equal(secondStore.getState('hideout-2').revision, 0);
  assert.equal(secondStore.getOperation('upgrade-inventory-bound'), null);

  const externallyBoundDefinition = structuredClone(definition);
  externallyBoundDefinition.upgrades.find(item => item.upgradeId === 'expand-locker')
    .requiredGrantRefs = ['grant-record'];
  const thirdStore = file.openHideout();
  thirdStore.createInitialState({
    ...initialState(externallyBoundDefinition),
    hideoutId: 'hideout-3',
  });
  const externalGate = bridge({
    store: thirdStore,
    economy,
    definition: externallyBoundDefinition,
  });
  assert.deepEqual(await externalGate.submitUpgrade('player-secret', action({
    hideoutId: 'hideout-3',
    idempotencyKey: 'upgrade-external-prereq',
  })), { status: 'Unavailable', reason: 'ExternalDependencyUnavailable' });
  assert.equal(thirdStore.getOperation('upgrade-external-prereq'), null);
  assert.equal(thirdStore.getState('hideout-3').revision, 0);
});

test('requires authentication and scopes state reads and recovery credentials', async t => {
  const file = fixture(t);
  const definition = economyDefinition();
  const hideoutStore = file.openHideout();
  hideoutStore.createInitialState(initialState(definition));
  const economyStore = file.openEconomy();
  const economy = economyService(economyStore, () => hideoutStore);
  const service = bridge({ store: hideoutStore, economy, definition });

  assert.deepEqual(await service.submitUpgrade('missing', action()), {
    status: 'Rejected',
    reason: 'Unauthorized',
  });
  assert.equal((await service.getState('missing', 'hideout-1')).reason, 'Unauthorized');
  assert.equal((await service.reconcilePending('player-secret')).reason, 'Unauthorized');
  assert.equal(hideoutStore.getOperation('upgrade-locker-1'), null);
});

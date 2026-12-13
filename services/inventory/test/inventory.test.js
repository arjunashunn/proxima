import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { DatabaseSync } from 'node:sqlite';
import { createInventoryService, createLocalSqliteStore } from '../src/index.js';

const testDirectory = fileURLToPath(new URL('.', import.meta.url));

function fixtureAuthority(accounts = ['acct-1']) {
  const allowed = new Set(accounts);
  return {
    authenticate: async (credential) => credential === 'trusted'
      ? { id: 'inventory-test-authority', trusted: true }
      : null,
    authorize: async ({ principal, account_id }) => ({
      allowed: principal.id === 'inventory-test-authority' && allowed.has(account_id),
    }),
  };
}

function fixtureVerifier() {
  return {
    verifyItemAdmission: async ({ account_id, item, source_reference }) => ({
      verified: source_reference?.issuer === 'fixture-authority'
        && source_reference?.grant_id === `grant-${item.instance_id}`,
      account_id,
      item: structuredClone(item),
    }),
    verifyLocationTransition: async ({ receipt, expected }) => ({
      verified: receipt?.transition_id
        === `transition-${expected.instance_id}-${expected.expected_revision}`,
      ...structuredClone(expected),
    }),
  };
}

function makeHarness(t, { filename = join(testDirectory, `inventory-test-${randomUUID()}.sqlite`), authority, verifier } = {}) {
  const stores = new Set();
  const resolvedAuthority = authority ?? fixtureAuthority();
  const resolvedVerifier = verifier ?? fixtureVerifier();
  const store = createLocalSqliteStore(filename);
  stores.add(store);
  t.after(() => {
    for (const candidate of stores) {
      try { candidate.close(); } catch {}
    }
    for (const suffix of ['', '-shm', '-wal']) rmSync(`${filename}${suffix}`, { force: true });
  });
  const service = createInventoryService({
    store,
    authority: resolvedAuthority,
    verifier: resolvedVerifier,
    clock: { now: () => '2026-01-02T03:04:05.000Z' },
  });
  return {
    filename,
    service,
    store,
    stores,
    reopen() {
      const reopened = createLocalSqliteStore(filename);
      stores.add(reopened);
      return reopened;
    },
    secondConnection() {
      const secondStore = createLocalSqliteStore(filename);
      stores.add(secondStore);
      return createInventoryService({
        store: secondStore,
        authority: resolvedAuthority,
        verifier: resolvedVerifier,
        clock: { now: () => '2026-01-02T03:04:05.000Z' },
      });
    },
  };
}

function admission(key, instanceId = 'item-1', accountId = 'acct-1') {
  return {
    schema_version: '1',
    idempotency_key: key,
    account_id: accountId,
    item: { instance_id: instanceId, definition_id: 'definition-1', quantity: 1 },
    source_reference: { issuer: 'fixture-authority', grant_id: `grant-${instanceId}` },
  };
}

function custody(key, revision, toLocation, instanceId = 'item-1', receiptRevision = revision) {
  return {
    schema_version: '1',
    idempotency_key: key,
    account_id: 'acct-1',
    instance_id: instanceId,
    expected_revision: revision,
    to_location: toLocation,
    verifier_receipt: { transition_id: `transition-${instanceId}-${receiptRevision}` },
  };
}

function marketplaceReserve(item, operationSuffix = 'a', listingSuffix = 'b') {
  const operationId = `mkt_${operationSuffix.repeat(40)}`;
  const listingId = `lst_${listingSuffix.repeat(40)}`;
  return {
    operation_id: operationId,
    idempotency_key: `${operationId}:custody`,
    seller_account_id: 'acct-1',
    listing_id: listingId,
    asset: {
      definition_id: item.definition_id,
      instance_id: item.instance_id,
      ownership_revision: item.ownership_revision,
    },
    quantity: item.quantity,
  };
}

test('requires authority and verifier ports and rejects unauthenticated access', async (t) => {
  const { service, store } = makeHarness(t);
  assert.throws(() => createInventoryService({ store, verifier: fixtureVerifier() }), /authority/);
  assert.throws(() => createInventoryService({ store, authority: fixtureAuthority() }), /verifier/);
  await assert.rejects(service.getAccountInventory('unknown', 'acct-1'), /AUTHENTICATION_FAILED/);
  assert.deepEqual(store.read().listAudit(), []);
});

test('admits only verifier-bound items and records explicit ownership and account location', async (t) => {
  const { service, store } = makeHarness(t);
  const response = await service.admitItem('trusted', admission('admit-1'));

  assert.equal(response.accepted, true);
  assert.equal(response.item.owner_account_id, 'acct-1');
  assert.deepEqual(response.item.location, { kind: 'account' });
  assert.equal(response.item.revision, 1);
  assert.equal(Object.hasOwn(response.item, 'source_digest'), false);
  assert.equal(store.read().listItems('acct-1').length, 1);
  assert.equal(store.read().listItems('acct-2').length, 0);

  const rejected = await service.admitItem('trusted', {
    ...admission('admit-unverified', 'item-2'),
    source_reference: { issuer: 'untrusted', grant_id: 'forged' },
  });
  assert.equal(rejected.accepted, false);
  assert.equal(rejected.code, 'ADMISSION_NOT_VERIFIED');
  assert.equal(store.read().getItem('item-2'), undefined);
});

test('persists custody location transitions without changing ownership', async (t) => {
  const { service, store } = makeHarness(t);
  await service.admitItem('trusted', admission('admit-1'));

  const holdRequest = custody(
    'custody-1', 1, { kind: 'custody', custody_id: 'custody-ref-1', purpose: 'listing' },
  );
  const held = await service.recordCustodyTransition('trusted', holdRequest);
  const heldReplay = await service.recordCustodyTransition('trusted', holdRequest);
  assert.equal(held.accepted, true);
  assert.equal(heldReplay.replayed, true);
  assert.equal(heldReplay.operation_id, held.operation_id);
  assert.equal(held.item.owner_account_id, 'acct-1');
  assert.deepEqual(held.item.location, {
    kind: 'custody',
    custody_id: 'custody-ref-1',
    purpose: 'listing',
  });
  assert.equal(held.item.revision, 2);

  const secondCustody = await service.recordCustodyTransition(
    'trusted',
    custody('custody-switch', 2, { kind: 'custody', custody_id: 'custody-ref-2', purpose: 'listing' }),
  );
  assert.equal(secondCustody.accepted, false);
  assert.equal(secondCustody.code, 'UNSUPPORTED_LOCATION_TRANSITION');

  const released = await service.recordCustodyTransition(
    'trusted',
    custody('custody-2', 2, { kind: 'account' }),
  );
  assert.equal(released.accepted, true);
  assert.equal(released.item.owner_account_id, 'acct-1');
  assert.deepEqual(released.item.location, { kind: 'account' });
  assert.equal(released.item.revision, 3);
  assert.equal(store.read().listAudit().length, 4);
});

test('same-key replays are stable and changed payloads cannot replace the original', async (t) => {
  const { service, store } = makeHarness(t);
  const request = admission('admit-replay');
  const first = await service.admitItem('trusted', request);
  const replay = await service.admitItem('trusted', request);
  assert.equal(replay.accepted, true);
  assert.equal(replay.replayed, true);
  assert.equal(replay.operation_id, first.operation_id);

  const mismatch = await service.admitItem('trusted', admission('admit-replay', 'other-item'));
  assert.equal(mismatch.accepted, false);
  assert.equal(mismatch.code, 'IDEMPOTENCY_PAYLOAD_MISMATCH');
  assert.equal(store.read().getItem('other-item'), undefined);
  assert.equal(store.read().listOperations().length, 1);
  assert.equal(store.read().listAudit().length, 1);
});

test('concurrent identical admissions commit once and return the original result', async (t) => {
  const { service, store, secondConnection } = makeHarness(t);
  const concurrentService = secondConnection();
  const request = admission('admit-concurrent');
  const [first, second] = await Promise.all([
    service.admitItem('trusted', request),
    concurrentService.admitItem('trusted', request),
  ]);
  assert.equal(first.accepted, true);
  assert.equal(second.accepted, true);
  assert.equal([first.replayed, second.replayed].filter(Boolean).length, 1);
  assert.equal(store.read().listItems('acct-1').length, 1);
  assert.equal(store.read().listOperations().length, 1);
  assert.equal(store.read().listAudit().length, 1);
});

test('concurrent claims for one instance cannot create duplicate ownership', async (t) => {
  const { service, store, secondConnection } = makeHarness(t);
  const concurrentService = secondConnection();
  const [first, second] = await Promise.all([
    service.admitItem('trusted', admission('admit-race-a')),
    concurrentService.admitItem('trusted', admission('admit-race-b')),
  ]);
  assert.equal([first, second].filter((result) => result.accepted).length, 1);
  assert.equal([first, second].filter((result) => result.code === 'ITEM_ALREADY_OWNED').length, 1);
  assert.equal(store.read().listItems('acct-1').length, 1);
  assert.equal(store.read().listAudit().length, 2);
});

test('concurrent location updates use revision checks and reject the stale transition', async (t) => {
  const { service, store, secondConnection } = makeHarness(t);
  const concurrentService = secondConnection();
  await service.admitItem('trusted', admission('admit-1'));
  const [first, second] = await Promise.all([
    concurrentService.recordCustodyTransition('trusted', custody(
      'custody-race-a', 1, { kind: 'custody', custody_id: 'custody-a', purpose: 'listing' },
    )),
    service.recordCustodyTransition('trusted', custody(
      'custody-race-b', 1, { kind: 'custody', custody_id: 'custody-b', purpose: 'listing' },
    )),
  ]);
  assert.equal([first, second].filter((result) => result.accepted).length, 1);
  assert.equal([first, second].filter((result) => result.code === 'STALE_REVISION').length, 1);
  assert.equal(store.read().getItem('item-1').revision, 2);
  assert.equal(store.read().listAudit().length, 3);
});

test('custody verifier must bind receipt to the exact transition and stale revisions fail', async (t) => {
  const { service } = makeHarness(t);
  await service.admitItem('trusted', admission('admit-1'));

  const forged = await service.recordCustodyTransition('trusted', custody(
    'custody-forged', 1, { kind: 'custody', custody_id: 'custody-a', purpose: 'listing' }, 'item-1', 9,
  ));
  assert.equal(forged.accepted, false);
  assert.equal(forged.code, 'TRANSITION_NOT_VERIFIED');

  const stale = await service.recordCustodyTransition(
    'trusted',
    custody('custody-stale', 9, { kind: 'custody', custody_id: 'custody-a', purpose: 'listing' }),
  );
  assert.equal(stale.accepted, false);
  assert.equal(stale.code, 'STALE_REVISION');
});

test('a positive verifier result bound to the wrong account or destination is rejected', async (t) => {
  const accountVerifier = fixtureVerifier();
  accountVerifier.verifyItemAdmission = async ({ item }) => ({
    verified: true,
    account_id: 'acct-other',
    item: structuredClone(item),
  });
  const { service: accountService, store: accountStore } = makeHarness(t, { verifier: accountVerifier });
  const admissionResult = await accountService.admitItem('trusted', admission('admit-wrong-binding'));
  assert.equal(admissionResult.accepted, false);
  assert.equal(admissionResult.code, 'ADMISSION_NOT_VERIFIED');
  assert.equal(accountStore.read().getItem('item-1'), undefined);

  const locationVerifier = fixtureVerifier();
  locationVerifier.verifyLocationTransition = async ({ expected }) => ({
    verified: true,
    ...structuredClone(expected),
    to_location: { kind: 'account' },
  });
  const { service: locationService, store: locationStore } = makeHarness(t, { verifier: locationVerifier });
  await locationService.admitItem('trusted', admission('admit-location-bind'));
  const wronglyBound = await locationService.recordCustodyTransition(
    'trusted',
    custody('custody-wrong-binding', 1, {
      kind: 'custody',
      custody_id: 'custody-bound',
      purpose: 'listing',
    }),
  );
  assert.equal(wronglyBound.accepted, false);
  assert.equal(wronglyBound.code, 'TRANSITION_NOT_VERIFIED');
  assert.deepEqual(locationStore.read().getItem('item-1').location, { kind: 'account' });
});

test('marketplace custody atomically reserves and releases the exact owned item', async (t) => {
  const { service, store, reopen } = makeHarness(t);
  const admitted = await service.admitItem('trusted', admission('admit-marketplace'));
  const adapter = service.createMarketplaceCustodyAdapter('trusted');
  const reserveRequest = marketplaceReserve(admitted.item);

  const reserved = await adapter.reserveForMarketplace(reserveRequest);
  assert.deepEqual(await adapter.reserveForMarketplace(reserveRequest), reserved);
  assert.equal(reserved.status, 'COMMITTED');
  assert.equal(Object.keys(reserved).sort().join(','), [
    'asset_definition_id', 'asset_instance_id', 'custody_id', 'listing_id',
    'operation_id', 'ownership_revision', 'quantity', 'seller_account_id', 'status',
  ].sort().join(','));
  assert.equal(await adapter.verifyCustodyReceipt(reserved, {
    operation_id: reserveRequest.operation_id,
    listing_id: reserveRequest.listing_id,
    seller_account_id: reserveRequest.seller_account_id,
    asset: reserveRequest.asset,
    quantity: reserveRequest.quantity,
  }), true);
  assert.equal(await adapter.verifyCustodyReceipt({ ...reserved, asset_instance_id: 'forged' }, {
    operation_id: reserveRequest.operation_id,
    listing_id: reserveRequest.listing_id,
    seller_account_id: reserveRequest.seller_account_id,
    asset: reserveRequest.asset,
    quantity: reserveRequest.quantity,
  }), false);

  const held = await service.getAccountInventory('trusted', 'acct-1');
  assert.equal(held.length, 1);
  assert.equal(held[0].owner_account_id, 'acct-1');
  assert.equal(held[0].location.kind, 'custody');
  assert.equal(held[0].location.custody_id, reserved.custody_id);
  assert.equal(held[0].revision, 2);

  const genericRelease = await service.recordCustodyTransition('trusted', custody(
    'generic-market-release', 2, { kind: 'account' },
  ));
  assert.equal(genericRelease.accepted, false);
  assert.equal(genericRelease.code, 'MARKETPLACE_RELEASE_REQUIRED');

  store.close();
  const reopened = reopen();
  const restartedService = createInventoryService({
    store: reopened,
    authority: fixtureAuthority(),
    verifier: fixtureVerifier(),
    clock: { now: () => '2026-01-02T03:04:05.000Z' },
  });
  const restartedAdapter = restartedService.createMarketplaceCustodyAdapter('trusted');
  assert.equal(await restartedAdapter.verifyCustodyReceipt(reserved, {
    operation_id: reserveRequest.operation_id,
    listing_id: reserveRequest.listing_id,
    seller_account_id: reserveRequest.seller_account_id,
    asset: reserveRequest.asset,
    quantity: reserveRequest.quantity,
  }), true);

  const releaseOperationId = `mkt_${'c'.repeat(40)}`;
  const releaseRequest = {
    operation_id: releaseOperationId,
    idempotency_key: `${releaseOperationId}:release`,
    listing_id: reserveRequest.listing_id,
    custody_id: reserved.custody_id,
    seller_account_id: reserveRequest.seller_account_id,
    quantity: reserveRequest.quantity,
  };
  const released = await restartedAdapter.releaseMarketplaceCustody(releaseRequest);
  assert.equal(released.status, 'COMMITTED');
  assert.equal(await restartedAdapter.verifyReleaseReceipt(released, {
    operation_id: releaseRequest.operation_id,
    listing_id: releaseRequest.listing_id,
    custody_id: releaseRequest.custody_id,
    seller_account_id: releaseRequest.seller_account_id,
    quantity: releaseRequest.quantity,
  }), true);
  assert.equal(await restartedAdapter.verifyReleaseReceipt({ ...released, custody_id: 'forged' }, {
    operation_id: releaseRequest.operation_id,
    listing_id: releaseRequest.listing_id,
    custody_id: releaseRequest.custody_id,
    seller_account_id: releaseRequest.seller_account_id,
    quantity: releaseRequest.quantity,
  }), false);
  assert.deepEqual(await restartedAdapter.releaseMarketplaceCustody(releaseRequest), released);

  const accountItems = await restartedService.getAccountInventory('trusted', 'acct-1');
  assert.equal(accountItems[0].owner_account_id, 'acct-1');
  assert.deepEqual(accountItems[0].location, { kind: 'account' });
  assert.equal(accountItems[0].revision, 3);
  assert.notEqual(accountItems[0].ownership_revision, admitted.item.ownership_revision);
  assert.equal(reopened.read().listMarketplaceOperations().length, 2);

  const relistedRequest = marketplaceReserve(accountItems[0], 'e', 'f');
  const relistedReceipt = await restartedAdapter.reserveForMarketplace(relistedRequest);
  assert.equal(relistedReceipt.status, 'COMMITTED');
  assert.equal(await restartedAdapter.verifyReleaseReceipt(released, {
    operation_id: releaseRequest.operation_id,
    listing_id: releaseRequest.listing_id,
    custody_id: releaseRequest.custody_id,
    seller_account_id: releaseRequest.seller_account_id,
    quantity: releaseRequest.quantity,
  }), true);
});

test('marketplace reservation cannot invent or release an unowned item', async (t) => {
  const { service, store } = makeHarness(t);
  const adapter = service.createMarketplaceCustodyAdapter('trusted');
  const missingItem = {
    instance_id: 'not-admitted',
    definition_id: 'definition-1',
    quantity: 1,
    ownership_revision: 'invrev-not-admitted',
  };
  const request = marketplaceReserve(missingItem, '9', 'a');
  const rejected = await adapter.reserveForMarketplace(request);
  assert.equal(rejected.status, 'REJECTED');
  assert.equal(await adapter.verifyCustodyReceipt(rejected, {
    operation_id: request.operation_id,
    listing_id: request.listing_id,
    seller_account_id: request.seller_account_id,
    asset: request.asset,
    quantity: request.quantity,
  }), false);
  assert.equal(store.read().getItem(missingItem.instance_id), undefined);
  assert.deepEqual(await service.getAccountInventory('trusted', 'acct-1'), []);

  const releaseOperationId = `mkt_${'b'.repeat(40)}`;
  const releaseRequest = {
    operation_id: releaseOperationId,
    idempotency_key: `${releaseOperationId}:release`,
    listing_id: request.listing_id,
    custody_id: rejected.custody_id,
    seller_account_id: request.seller_account_id,
    quantity: request.quantity,
  };
  const rejectedRelease = await adapter.releaseMarketplaceCustody(releaseRequest);
  assert.equal(rejectedRelease.status, 'REJECTED');
  assert.deepEqual(await adapter.releaseMarketplaceCustody(releaseRequest), rejectedRelease);
  assert.equal(store.read().listMarketplaceOperations().length, 2);
});

test('marketplace custody rejects stale, foreign, duplicate, and unauthenticated claims', async (t) => {
  const authority = fixtureAuthority(['acct-1', 'acct-2']);
  const { service, store, secondConnection } = makeHarness(t, { authority });
  const admitted = await service.admitItem('trusted', admission('admit-market-race'));
  const firstAdapter = service.createMarketplaceCustodyAdapter('trusted');
  const secondAdapter = secondConnection().createMarketplaceCustodyAdapter('trusted');
  const staleBeforeReserve = marketplaceReserve(admitted.item, '1', '2');
  staleBeforeReserve.asset.ownership_revision = 'stale-revision';
  const staleResult = await firstAdapter.reserveForMarketplace(staleBeforeReserve);
  assert.equal(staleResult.status, 'REJECTED');
  assert.equal(await firstAdapter.verifyCustodyReceipt(staleResult, {
    operation_id: staleBeforeReserve.operation_id,
    listing_id: staleBeforeReserve.listing_id,
    seller_account_id: staleBeforeReserve.seller_account_id,
    asset: staleBeforeReserve.asset,
    quantity: staleBeforeReserve.quantity,
  }), false);
  const firstRequest = marketplaceReserve(admitted.item, 'd', 'e');
  const secondRequest = marketplaceReserve(admitted.item, 'f', 'a');

  const [first, second] = await Promise.all([
    firstAdapter.reserveForMarketplace(firstRequest),
    secondAdapter.reserveForMarketplace(secondRequest),
  ]);
  assert.equal([first, second].filter((receipt) => receipt.status === 'COMMITTED').length, 1);
  assert.equal([first, second].filter((receipt) => receipt.status === 'REJECTED').length, 1);
  assert.equal((await service.getAccountInventory('trusted', 'acct-1'))[0].location.kind, 'custody');
  const winningAdapter = first.status === 'COMMITTED' ? firstAdapter : secondAdapter;
  const winningRequest = first.status === 'COMMITTED' ? firstRequest : secondRequest;
  const winnerReceipt = first.status === 'COMMITTED' ? first : second;
  const [replayA, replayB] = await Promise.all([
    winningAdapter.reserveForMarketplace(winningRequest),
    winningAdapter.reserveForMarketplace(winningRequest),
  ]);
  assert.deepEqual(replayA, winnerReceipt);
  assert.deepEqual(replayB, winnerReceipt);

  const unauthenticated = service.createMarketplaceCustodyAdapter('unknown');
  const unauthenticatedRequest = marketplaceReserve(admitted.item, '3', '4');
  await assert.rejects(unauthenticated.reserveForMarketplace(unauthenticatedRequest),
    /AUTHENTICATION_FAILED/);
  const foreignRequest = { ...marketplaceReserve(admitted.item, '5', '6'), seller_account_id: 'acct-2' };
  const foreignResult = await firstAdapter.reserveForMarketplace(foreignRequest);
  assert.equal(foreignResult.status, 'REJECTED');
  assert.equal(store.read().getMarketplaceCustodyByListing(unauthenticatedRequest.listing_id), undefined);
  assert.equal(store.read().getMarketplaceCustodyByListing(foreignRequest.listing_id), undefined);
});

test('marketplace custody writes roll back together on transaction failure', async (t) => {
  const { service, store, filename } = makeHarness(t);
  const admitted = await service.admitItem('trusted', admission('admit-rollback'));
  const failingStore = {
    read: () => store.read(),
    transaction(callback) {
      return store.transaction((tx) => callback(new Proxy(tx, {
        get(target, property) {
          if (property === 'putMarketplaceOperation') return (...args) => {
            target.putMarketplaceOperation(...args);
            throw new Error('forced local write failure');
          };
          const value = Reflect.get(target, property);
          return typeof value === 'function' ? value.bind(target) : value;
        },
      })));
    },
  };
  const failingService = createInventoryService({
    store: failingStore,
    authority: fixtureAuthority(),
    verifier: fixtureVerifier(),
    clock: { now: () => '2026-01-02T03:04:05.000Z' },
  });
  const request = marketplaceReserve(admitted.item, '7', '8');
  await assert.rejects(
    failingService.createMarketplaceCustodyAdapter('trusted').reserveForMarketplace(request),
    /forced local write failure/,
  );
  assert.equal(store.read().getItem('item-1').location.kind, 'account');
  assert.equal(store.read().listMarketplaceOperations().length, 0);
  assert.equal(store.read().getMarketplaceCustodyByListing(request.listing_id), undefined);
  assert.equal(store.read().listAudit().length, 1);

  const committed = await service.createMarketplaceCustodyAdapter('trusted').reserveForMarketplace(request);
  assert.equal(committed.status, 'COMMITTED');
  assert.equal(store.read().getItem('item-1').location.kind, 'custody');
  const releaseOperationId = `mkt_${'9'.repeat(40)}`;
  const releaseRequest = {
    operation_id: releaseOperationId,
    idempotency_key: `${releaseOperationId}:release`,
    listing_id: request.listing_id,
    custody_id: committed.custody_id,
    seller_account_id: request.seller_account_id,
    quantity: request.quantity,
  };
  await assert.rejects(
    failingService.createMarketplaceCustodyAdapter('trusted').releaseMarketplaceCustody(releaseRequest),
    /forced local write failure/,
  );
  assert.equal(store.read().getItem('item-1').location.kind, 'custody');
  assert.equal(store.read().getMarketplaceCustodyByListing(request.listing_id).state, 'HELD');
  assert.equal(store.read().listMarketplaceOperations().length, 1);
  const released = await service.createMarketplaceCustodyAdapter('trusted').releaseMarketplaceCustody(releaseRequest);
  assert.equal(released.status, 'COMMITTED');
  assert.equal(store.read().getItem('item-1').location.kind, 'account');
  assert.equal(filename.endsWith('.sqlite'), true);
});

test('local SQLite upgrades the prior inventory schema without losing account items', async (t) => {
  const { service, store, filename, reopen } = makeHarness(t);
  await service.admitItem('trusted', admission('admit-schema-upgrade'));
  store.close();
  const legacyDb = new DatabaseSync(filename);
  legacyDb.exec(`DROP INDEX inventory_marketplace_by_instance;
    DROP TABLE inventory_marketplace_operations;
    DROP TABLE inventory_marketplace_reservations;
    DROP TABLE inventory_marketplace_deliveries;
    PRAGMA user_version = 1`);
  legacyDb.close();

  const upgraded = reopen();
  assert.equal(upgraded.read().listItems('acct-1').length, 1);
  assert.deepEqual(upgraded.read().listMarketplaceOperations(), []);
});

test('authorization scopes reads and writes to the requested account', async (t) => {
  const authority = fixtureAuthority(['acct-1']);
  const { service, store } = makeHarness(t, { authority });
  await assert.rejects(service.getAccountInventory('trusted', 'acct-2'), /AUTHORIZATION_FAILED/);
  await assert.rejects(service.admitItem('trusted', admission('admit-other', 'item-2', 'acct-2')), /AUTHORIZATION_FAILED/);
  assert.deepEqual(store.read().listOperations(), []);
});

test('verified receipts and operation outcomes survive close and reopen', async (t) => {
  const { service, store, reopen } = makeHarness(t);
  const request = admission('admit-reopen');
  const first = await service.admitItem('trusted', request);
  store.close();

  let verifierCalls = 0;
  const reopened = reopen();
  const resumed = createInventoryService({
    store: reopened,
    authority: fixtureAuthority(),
    verifier: {
      verifyItemAdmission: async () => { verifierCalls += 1; throw new Error('must not re-verify replay'); },
      verifyLocationTransition: async () => { throw new Error('unexpected'); },
    },
    clock: { now: () => '2026-01-02T03:04:05.000Z' },
  });
  const replay = await resumed.admitItem('trusted', request);
  assert.equal(replay.operation_id, first.operation_id);
  assert.equal(replay.replayed, true);
  assert.equal(verifierCalls, 0);
  assert.equal((await resumed.getAccountInventory('trusted', 'acct-1')).length, 1);
});

test('verifier outages fail closed without persisting an apparent success', async (t) => {
  const verifier = {
    verifyItemAdmission: async () => { throw new Error('unavailable'); },
    verifyLocationTransition: async () => { throw new Error('unavailable'); },
  };
  const { service, store } = makeHarness(t, { verifier });
  await assert.rejects(service.admitItem('trusted', admission('admit-outage')), /ITEM_ADMISSION_VERIFICATION_UNAVAILABLE/);
  assert.equal(store.read().getItem('item-1'), undefined);
  assert.deepEqual(store.read().listOperations(), []);
  assert.deepEqual(store.read().listAudit(), []);
});

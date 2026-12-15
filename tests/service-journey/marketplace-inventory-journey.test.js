import assert from 'node:assert/strict';
import test from 'node:test';
import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { createInventoryService, createLocalSqliteStore as createInventorySqliteStore } from '../../services/inventory/src/index.js';
import { createLocalSqliteStore as createEconomySqliteStore } from '../../services/economy/src/index.js';
import { createLocalAtomicSaleStore, createMarketplaceService, createLocalSqliteStore as createMarketplaceSqliteStore } from '../../services/marketplace/src/index.js';

const directoryFor = () => join(dirname(fileURLToPath(import.meta.url)), `.marketplace-inventory-${randomUUID()}`);
const clock = { now: () => '2026-12-10T00:00:00.000Z' };
const sellerAccountId = 'seller_journey';
const buyerAccountId = 'buyer_journey';
const inventorySourceCredential = 'journey-test-source';
const marketplaceInventoryCredential = 'journey-marketplace-service';

const marketplacePrincipals = {
  'journey-seller': {
    trusted: true, id: sellerAccountId, kind: 'player', permissions: ['marketplace.list', 'marketplace.cancel', 'marketplace.search'],
  },
  'journey-buyer': {
    trusted: true, id: buyerAccountId, kind: 'player', permissions: ['marketplace.purchase', 'marketplace.search'],
  },
};

function createInventoryAuthority() {
  return {
    authenticate(credential) {
      if (credential === inventorySourceCredential) {
        return { id: 'journey_source', trusted: true };
      }
      if (credential === marketplaceInventoryCredential) {
        return { id: 'journey_marketplace', trusted: true };
      }
      return null;
    },
    authorize({ principal, action, account_id: accountId }) {
      const allowed = principal.id === 'journey_source'
        ? accountId === sellerAccountId && ['ADMIT_ITEM', 'READ_ACCOUNT_INVENTORY'].includes(action)
        : principal.id === 'journey_marketplace' && accountId === sellerAccountId
          && ['MARKETPLACE_RESERVE_CUSTODY', 'MARKETPLACE_RELEASE_CUSTODY'].includes(action);
      return { allowed };
    },
  };
}

function createAdmissionVerifier() {
  return {
    verifyItemAdmission({ account_id: accountId, item, source_reference: source }) {
      return {
        verified: source?.issuer === 'journey-test-only'
          && source?.grant_id === `fixture:${accountId}:${item.instance_id}`,
        account_id: accountId,
        item: structuredClone(item),
      };
    },
    verifyLocationTransition() {
      return { verified: false };
    },
  };
}

function createMarketplacePorts() {
  return {
    authenticator: {
      authenticate: (credential) => marketplacePrincipals[credential] ?? null,
    },
    authorizer: {
      authorize({ principal, action }) {
        const allowed = principal.id === sellerAccountId
          ? ['marketplace.list', 'marketplace.cancel', 'marketplace.search'].includes(action)
          : principal.id === buyerAccountId
            && ['marketplace.purchase', 'marketplace.search'].includes(action);
        return { allowed };
      },
    },
  };
}

function createFiles(t) {
  const directory = directoryFor();
  mkdirSync(directory);
  const opened = new Set();
  const open = (factory) => {
    const store = factory();
    opened.add(store);
    return store;
  };
  const close = (store) => {
    if (opened.delete(store)) store.close();
  };
  t.after(() => {
    for (const store of opened) {
      try { store.close(); } catch {}
    }
    rmSync(directory, { recursive: true, force: true });
  });
  return {
    openInventory: () => open(() => createInventorySqliteStore(join(directory, 'inventory.sqlite'))),
    openMarketplace: () => open(() => createMarketplaceSqliteStore(join(directory, 'marketplace.sqlite'))),
    initializeEconomy: () => {
      const store = createEconomySqliteStore(join(directory, 'economy.sqlite'));
      store.close();
    },
    openShared: (migrate = false) => open(() => createLocalAtomicSaleStore(join(directory, 'shared.sqlite'), {
      ...(migrate ? { legacyFiles: {
        inventory: join(directory, 'inventory.sqlite'),
        marketplace: join(directory, 'marketplace.sqlite'),
        economy: join(directory, 'economy.sqlite'),
      } } : {}),
      custodyRelease: {
        credential: marketplaceInventoryCredential, clock,
        authority: {
          authenticate: (credential) => credential === marketplaceInventoryCredential
            ? { trusted: true, id: 'journey_marketplace', kind: 'service', permissions: ['marketplace.release'] }
            : null,
          authorize: ({ principal, action, operation, listing }) => ({
            allowed: principal.id === 'journey_marketplace' && action === 'marketplace.release'
              && operation.operation_type === 'LISTING_CANCEL' && operation.status === 'PENDING_CANCELLATION'
              && operation.authority_id === sellerAccountId && operation.listing_id === listing.listing_id
              && listing.seller_account_id === sellerAccountId && listing.state === 'PENDING_CANCELLATION',
          }),
        },
      },
    })),
    close,
  };
}

function composeInventory(store) {
  return createInventoryService({
    store,
    authority: createInventoryAuthority(),
    verifier: createAdmissionVerifier(),
    clock,
  });
}

function composeMarketplace(store, inventory) {
  return createMarketplaceService({
    store,
    ...createMarketplacePorts(),
    clock,
    currencies: ['credits'],
    ...(inventory ? { inventory } : {}),
  });
}

function listingRequest(item, idempotencyKey = 'journey-listing-1') {
  return {
    schema_version: '1',
    idempotency_key: idempotencyKey,
    asset: {
      definition_id: item.definition_id,
      instance_id: item.instance_id,
      ownership_revision: item.ownership_revision,
    },
    quantity: item.quantity,
    currency_id: 'credits',
    unit_price_minor: 125,
    expires_at: null,
  };
}

function reserveRequest(operation, listing) {
  return {
    operation_id: operation.operation_id,
    idempotency_key: `${operation.operation_id}:custody`,
    seller_account_id: listing.seller_account_id,
    listing_id: listing.listing_id,
    asset: structuredClone(listing.asset),
    quantity: listing.quantity,
  };
}

function cancellationRequest(listing, idempotencyKey = 'journey-cancel-1') {
  return {
    schema_version: '1',
    idempotency_key: idempotencyKey,
    listing_id: listing.listing_id,
    state_revision: listing.state_revision,
  };
}

test('legacy custody migrates to shared authority for release, relisting and pending purchase', async (t) => {
  const files = createFiles(t);
  let inventoryStore = files.openInventory();
  let marketplaceStore = files.openMarketplace();
  let inventoryService = composeInventory(inventoryStore);
  let marketplace = composeMarketplace(marketplaceStore);

  const admitted = await inventoryService.admitItem(inventorySourceCredential, {
    schema_version: '1',
    idempotency_key: 'journey-source-admission',
    account_id: sellerAccountId,
    item: { instance_id: 'journey_item_1', definition_id: 'journey_definition_1', quantity: 1 },
    source_reference: {
      issuer: 'journey-test-only',
      grant_id: `fixture:${sellerAccountId}:journey_item_1`,
    },
  });
  assert.equal(admitted.accepted, true);
  assert.deepEqual(admitted.item.location, { kind: 'account' });
  const request = listingRequest(admitted.item);

  const pendingListing = await marketplace.createListing('journey-seller', request);
  assert.equal(pendingListing.ok, false);
  assert.equal(pendingListing.status, 'PENDING_CUSTODY');
  assert.equal((await marketplace.search('journey-buyer')).listings.length, 0);
  assert.equal(marketplaceStore.read().getListing(pendingListing.listing.listing_id).state, 'PENDING_CUSTODY');
  const createOperation = marketplaceStore.read().getOperation(request.idempotency_key);

  const reserveInput = reserveRequest(createOperation, marketplaceStore.read().getListing(createOperation.listing_id));
  await assert.rejects(
    composeInventory(inventoryStore).createMarketplaceCustodyAdapter('unknown-credential')
      .reserveForMarketplace(reserveInput),
    /AUTHENTICATION_FAILED/,
  );
  assert.equal(inventoryStore.read().getItem(admitted.item.instance_id).location.kind, 'account');
  assert.equal(inventoryStore.read().listMarketplaceOperations().length, 0);

  assert.equal((await marketplace.retryPending('journey-buyer', pendingListing.operation_id)).code, 'FORBIDDEN');
  assert.equal(marketplaceStore.read().getListing(pendingListing.listing.listing_id).state, 'PENDING_CUSTODY');

  files.close(inventoryStore);
  files.close(marketplaceStore);
  inventoryStore = files.openInventory();
  marketplaceStore = files.openMarketplace();
  inventoryService = composeInventory(inventoryStore);
  const adapter = inventoryService.createMarketplaceCustodyAdapter(marketplaceInventoryCredential);
  marketplace = composeMarketplace(marketplaceStore, adapter);

  const active = await marketplace.retryPending('journey-seller', pendingListing.operation_id);
  assert.equal(active.ok, true);
  assert.equal(active.status, 'ACTIVE');
  assert.equal(active.replayed, true);
  assert.equal((await marketplace.search('journey-buyer')).listings.length, 1);
  const heldItem = inventoryStore.read().getItem(admitted.item.instance_id);
  assert.equal(heldItem.owner_account_id, sellerAccountId);
  assert.deepEqual(heldItem.location, {
    kind: 'custody',
    custody_id: marketplaceStore.read().getListing(active.listing.listing_id).custody_id,
    purpose: 'marketplace',
  });
  assert.equal(heldItem.revision, 2);

  const reserveReceipt = await adapter.reserveForMarketplace(reserveInput);
  assert.deepEqual(reserveReceipt, await adapter.reserveForMarketplace(reserveInput));
  assert.equal(inventoryStore.read().listMarketplaceOperations().length, 1);
  assert.equal(await adapter.verifyCustodyReceipt(reserveReceipt, {
    operation_id: createOperation.operation_id,
    listing_id: createOperation.listing_id,
    seller_account_id: sellerAccountId,
    asset: { ...createOperation.payload.asset, ownership_revision: 'stale_revision' },
    quantity: 1,
  }), false);
  const changedReserve = await adapter.reserveForMarketplace({ ...reserveInput, quantity: 2 });
  assert.equal(changedReserve.status, 'REJECTED');
  assert.equal(await adapter.verifyCustodyReceipt(changedReserve, {
    operation_id: createOperation.operation_id,
    listing_id: createOperation.listing_id,
    seller_account_id: sellerAccountId,
    asset: createOperation.payload.asset,
    quantity: 1,
  }), false);
  assert.equal(inventoryStore.read().listMarketplaceOperations().length, 1);
  assert.equal((await marketplace.createListing('journey-seller', request)).replayed, true);

  assert.equal((await marketplace.cancelListing('journey-buyer', cancellationRequest(
    marketplaceStore.read().getListing(active.listing.listing_id),
  ))).code, 'FORBIDDEN');
  assert.equal(marketplaceStore.read().getListing(active.listing.listing_id).state, 'ACTIVE');

  marketplace = composeMarketplace(marketplaceStore);
  const cancelInput = cancellationRequest(marketplaceStore.read().getListing(active.listing.listing_id));
  const pendingCancellation = await marketplace.cancelListing('journey-seller', cancelInput);
  assert.equal(pendingCancellation.ok, false);
  assert.equal(pendingCancellation.status, 'PENDING_CANCELLATION');
  assert.equal((await marketplace.search('journey-buyer')).listings.length, 0);
  assert.equal((await marketplace.cancelListing('journey-seller', cancelInput)).replayed, true);
  assert.equal((await marketplace.retryPending('journey-buyer', pendingCancellation.operation_id)).code, 'FORBIDDEN');

  files.close(inventoryStore);
  files.close(marketplaceStore);
  inventoryStore = files.openInventory();
  marketplaceStore = files.openMarketplace();
  inventoryService = composeInventory(inventoryStore);
  const reopenedAdapter = inventoryService.createMarketplaceCustodyAdapter(marketplaceInventoryCredential);
  marketplace = composeMarketplace(marketplaceStore, reopenedAdapter);
  const unfenced = await marketplace.retryPending('journey-seller', pendingCancellation.operation_id);
  assert.equal(unfenced.ok, false);
  assert.equal(unfenced.status, 'PENDING_CANCELLATION');
  assert.equal(unfenced.operation_id, pendingCancellation.operation_id);
  assert.equal(inventoryStore.read().getItem(admitted.item.instance_id).location.kind, 'custody');
  assert.equal(inventoryStore.read().listMarketplaceOperations().length, 1);
  files.close(inventoryStore);
  files.close(marketplaceStore);
  files.initializeEconomy();
  let shared = files.openShared(true);
  inventoryStore = shared.stores.inventory;
  marketplaceStore = shared.stores.marketplace;
  inventoryService = composeInventory(inventoryStore);
  const sharedAdapter = inventoryService.createMarketplaceCustodyAdapter(marketplaceInventoryCredential);
  marketplace = composeMarketplace(marketplaceStore, sharedAdapter);
  const cancelled = await marketplace.retryPending('journey-seller', pendingCancellation.operation_id);
  assert.equal(cancelled.ok, true);
  assert.equal(cancelled.status, 'CANCELLED');
  assert.equal(cancelled.operation_id, pendingCancellation.operation_id);
  assert.equal((await marketplace.retryPending('journey-seller', pendingCancellation.operation_id)).status, 'CANCELLED');
  assert.equal(marketplaceStore.read().getListing(active.listing.listing_id).state, 'CANCELLED');
  const releasedItem = inventoryStore.read().getItem(admitted.item.instance_id);
  assert.equal(releasedItem.owner_account_id, sellerAccountId);
  assert.deepEqual(releasedItem.location, { kind: 'account' });
  assert.equal(releasedItem.revision, 3);
  assert.equal(inventoryStore.read().listMarketplaceOperations().length, 2);
  assert.equal(await sharedAdapter.verifyCustodyReceipt(reserveReceipt, {
    operation_id: createOperation.operation_id,
    listing_id: createOperation.listing_id,
    seller_account_id: sellerAccountId,
    asset: createOperation.payload.asset,
    quantity: 1,
  }), false);

  const [relistedAsset] = await inventoryService.getAccountInventory(inventorySourceCredential, sellerAccountId);
  const relistedRequest = listingRequest(relistedAsset, 'journey-listing-2');
  const relisted = await marketplace.createListing('journey-seller', relistedRequest);
  assert.equal(relisted.status, 'ACTIVE', JSON.stringify(relisted));
  const purchaseRequest = {
    schema_version: '1',
    idempotency_key: 'journey-purchase-1',
    listing_id: relisted.listing.listing_id,
    state_revision: relisted.listing.state_revision,
    quantity: 1,
  };
  const pendingPurchase = await marketplace.purchase('journey-buyer', purchaseRequest);
  assert.equal(pendingPurchase.ok, false);
  assert.equal(pendingPurchase.status, 'PENDING_SETTLEMENT');
  assert.equal(pendingPurchase.code, 'ATOMIC_SETTLEMENT_UNAVAILABLE');
  assert.equal(marketplaceStore.read().getListing(relisted.listing.listing_id).state, 'PURCHASE_PENDING');
  assert.equal((await marketplace.search('journey-buyer')).listings.length, 0);
  const purchaseReplay = await marketplace.purchase('journey-buyer', purchaseRequest);
  assert.equal(purchaseReplay.ok, false);
  assert.equal(purchaseReplay.status, 'PENDING_SETTLEMENT');
  assert.equal(purchaseReplay.replayed, true);
  const purchaseRetry = await marketplace.retryPending('journey-buyer', pendingPurchase.operation_id);
  assert.equal(purchaseRetry.ok, false);
  assert.equal(purchaseRetry.status, 'PENDING_SETTLEMENT');
  assert.equal((await marketplace.retryPending('journey-seller', pendingPurchase.operation_id)).code, 'FORBIDDEN');
  assert.equal(marketplaceStore.read().getOperation(purchaseRequest.idempotency_key).status, 'PENDING_SETTLEMENT');
  assert.equal(marketplaceStore.read().getListing(relisted.listing.listing_id).state, 'PURCHASE_PENDING');
  assert.deepEqual(await marketplace.purchase('journey-buyer', { ...purchaseRequest, quantity: 2 }), {
    ok: false,
    code: 'IDEMPOTENCY_KEY_CONFLICT',
  });

  files.close(shared);
  shared = files.openShared();
  inventoryStore = shared.stores.inventory;
  marketplaceStore = shared.stores.marketplace;
  inventoryService = composeInventory(inventoryStore);
  marketplace = composeMarketplace(
    marketplaceStore,
    inventoryService.createMarketplaceCustodyAdapter(marketplaceInventoryCredential),
  );
  assert.equal(marketplaceStore.read().getOperation(purchaseRequest.idempotency_key).status, 'PENDING_SETTLEMENT');
  assert.equal(marketplaceStore.read().getListing(relisted.listing.listing_id).state, 'PURCHASE_PENDING');
  assert.equal((await marketplace.retryPending('journey-buyer', pendingPurchase.operation_id)).status, 'PENDING_SETTLEMENT');
  assert.equal(inventoryStore.read().getItem(admitted.item.instance_id).location.kind, 'custody');
});

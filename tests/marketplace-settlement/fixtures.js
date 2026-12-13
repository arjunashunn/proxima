import assert from 'node:assert/strict';
import { mkdirSync, rmSync } from 'node:fs';
import { randomUUID } from 'node:crypto';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createInventoryService, createLocalSqliteStore as inventoryStore } from '../../services/inventory/src/index.js';
import { createMarketplaceService, createLocalSqliteStore as marketplaceStore } from '../../services/marketplace/src/index.js';
import { createEconomyService, createLocalSqliteStore as economyStore } from '../../services/economy/src/index.js';

export const clock = { now: () => '2026-12-12T00:00:00.000Z' };
export const fundingRequest = {
  schema_version: '1', idempotency_key: 'verified-funding', account_id: 'buyer',
  currency_id: 'credits', policy_id: 'fixture-grant', policy_revision: '1',
  amount_minor: 500, source_reference: 'fixture:verified-funding',
};
export const admissionRequest = {
  schema_version: '1', idempotency_key: 'verified-admission', account_id: 'seller',
  item: { instance_id: 'owned-item', definition_id: 'item-definition', quantity: 1 },
  source_reference: { issuer: 'test-only', grant_id: 'verified-admission' },
};

export function composeMarketplace(store, inventory, extra = {}) {
  return createMarketplaceService({
    store, clock, currencies: ['credits'], inventory,
    authenticator: {
      authenticate(credential) {
        if (!['seller', 'buyer', 'other-buyer'].includes(credential)) return null;
        return { trusted: true, id: credential, kind: 'player', permissions: [] };
      },
    },
    authorizer: {
      authorize: ({ principal, action }) => ({
        allowed: action === 'marketplace.search' || (principal.id === 'seller'
          ? ['marketplace.list', 'marketplace.cancel'].includes(action)
          : action === 'marketplace.purchase'),
      }),
    },
    ...extra,
  });
}

export function fixture(t) {
  const directory = join(dirname(fileURLToPath(import.meta.url)), `.stores-${randomUUID()}`);
  mkdirSync(directory);
  const files = Object.fromEntries(['inventory', 'economy', 'marketplace']
    .map((name) => [name, join(directory, `${name}.sqlite`)]));
  const openStores = new Set();
  const open = (name) => {
    const store = { inventory: inventoryStore, economy: economyStore, marketplace: marketplaceStore }[name](files[name]);
    openStores.add(store);
    return store;
  };
  const closeAll = () => {
    for (const store of openStores) store.close();
    openStores.clear();
  };
  t.after(() => { closeAll(); rmSync(directory, { recursive: true, force: true }); });

  function reopen() {
    const stores = Object.fromEntries(Object.keys(files).map((name) => [name, open(name)]));
    const inventory = createInventoryService({
      store: stores.inventory, clock,
      authority: {
        authenticate: (credential) => ['source', 'marketplace-service', 'buyer'].includes(credential)
          ? { trusted: true, id: credential } : null,
        authorize: ({ principal, action, account_id }) => ({
          allowed: account_id === 'seller' && (principal.id === 'source'
            ? ['ADMIT_ITEM', 'READ_ACCOUNT_INVENTORY'].includes(action)
            : principal.id === 'marketplace-service'
              && ['MARKETPLACE_RESERVE_CUSTODY', 'MARKETPLACE_RELEASE_CUSTODY'].includes(action)),
        }),
      },
      verifier: {
        verifyItemAdmission: ({ account_id, item, source_reference }) => ({
          verified: account_id === admissionRequest.account_id
            && JSON.stringify(item) === JSON.stringify(admissionRequest.item)
            && JSON.stringify(source_reference) === JSON.stringify(admissionRequest.source_reference),
          account_id, item,
        }),
        verifyLocationTransition: () => ({ verified: false }),
      },
    });
    const economy = createEconomyService({
      store: stores.economy, clock,
      currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
      policies: [{
        policy_id: 'fixture-grant', revision: '1', direction: 'CREDIT', currency_id: 'credits',
        max_amount_minor: 500, permission: 'economy.issue', allowed_principal_kinds: ['source'],
      }],
      authenticator: {
        authenticate: (credential) => ['source', 'buyer'].includes(credential)
          ? { trusted: true, id: credential, kind: credential === 'source' ? 'source' : 'player',
            permissions: ['economy.issue'] } : null,
      },
      authorizer: {
        authorize: ({ principal, operation }) => ({
          allowed: principal.id === 'source' && operation.account_id === fundingRequest.account_id
            && operation.source_reference === fundingRequest.source_reference
            && operation.amount_minor === fundingRequest.amount_minor,
        }),
      },
    });
    const adapter = inventory.createMarketplaceCustodyAdapter('marketplace-service');
    return { stores, inventory, economy, adapter, marketplace: composeMarketplace(stores.marketplace, adapter) };
  }
  return { files, reopen, closeAll };
}

export async function admitAndFund(context) {
  const admission = await context.inventory.admitItem('source', admissionRequest);
  assert.equal(admission.accepted, true);
  assert.equal(context.economy.apply('source', fundingRequest).ok, true);
  return {
    schema_version: '1', idempotency_key: 'listing',
    asset: { instance_id: admission.item.instance_id, definition_id: admission.item.definition_id,
      ownership_revision: admission.item.ownership_revision },
    quantity: 1, currency_id: 'credits', unit_price_minor: 125, expires_at: null,
  };
}

export const purchaseRequest = (listing, key = 'purchase') => ({
  schema_version: '1', idempotency_key: key, listing_id: listing.listing_id,
  state_revision: listing.state_revision, quantity: 1,
});

export function assertUnsettled(context, listingId) {
  assert.equal(context.economy.getBalance('buyer', 'credits'), 500);
  assert.equal(context.economy.getBalance('seller', 'credits'), 0);
  assert.equal(context.economy.ledger().length, 1);
  const item = context.stores.inventory.read().getItem('owned-item');
  assert.equal(item.owner_account_id, 'seller');
  assert.equal(item.location.kind, 'custody');
  assert.equal(context.stores.inventory.read().getMarketplaceCustodyByListing(listingId).state, 'HELD');
  assert.equal(context.stores.marketplace.read().getListing(listingId).state, 'PURCHASE_PENDING');
}

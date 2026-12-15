import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createLocalAtomicSaleStore, createMarketplaceService, createLocalSqliteStore as marketplaceStore } from '../../services/marketplace/src/index.js';
import { createInventoryService, createLocalSqliteStore as inventoryStore } from '../../services/inventory/src/index.js';
import { createEconomyService, createLocalSqliteStore as economyStore, canonicalize, sha256 } from '../../services/economy/src/index.js';
import { clock } from './fixtures.js';

const players = ['seller', 'buyer', 'other-buyer'];

export function economyConfig(stores) {
  return {
    clock, currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
    policies: [{ policy_id: 'verified-grant', revision: '1', direction: 'CREDIT', currency_id: 'credits',
      max_amount_minor: 500, permission: 'economy.issue', allowed_principal_kinds: ['source_service'] }],
    transferPolicies: [{ policy_id: 'sale-payment', revision: '1', currency_id: 'credits',
      max_amount_minor: 500, permission: 'economy.transfer', allowed_principal_kinds: ['sale_service'] }],
    authenticator: {
      authenticate(credential) {
        if (!['source', 'sale-service', ...players].includes(credential)) return null;
        return { trusted: true, id: credential, kind: credential === 'source' ? 'source_service'
          : credential === 'sale-service' ? 'sale_service' : 'player',
        permissions: ['economy.issue', 'economy.transfer'] };
      },
    },
    authorizer: {
      authorize({ principal, operation }) {
        if (operation.operation_type !== 'TRANSFER') {
          return { allowed: principal.id === 'source' && players.includes(operation.account_id)
            && operation.source_reference === `fixture:verified-fund:${operation.account_id}` };
        }
        const operationId = operation.source_reference.replace(/^marketplace:/, '');
        const purchase = stores.marketplace.read().getOperationById(operationId);
        const listing = purchase && stores.marketplace.read().getListing(purchase.listing_id);
        return { allowed: principal.id === 'sale-service' && operation.source_reference === `marketplace:${operationId}`
          && purchase?.operation_type === 'PURCHASE' && purchase.status === 'PENDING_SETTLEMENT'
          && listing?.state === 'PURCHASE_PENDING' && operation.from_account_id === purchase.authority_id
          && operation.to_account_id === listing.seller_account_id && operation.currency_id === listing.currency_id
          && operation.amount_minor === listing.quantity * listing.unit_price_minor };
      },
    },
  };
}

export function saleConfig(stores, overrides = {}) {
  return {
    credential: 'sale-service', economyCredential: 'sale-service', economy: economyConfig(stores),
    transferPolicy: { policy_id: 'sale-payment', policy_revision: '1' }, clock,
    authority: {
      authenticate: (credential) => credential === 'sale-service'
        ? { trusted: true, id: credential, kind: 'sale_service', permissions: ['marketplace.settle'] } : null,
      authorize: ({ principal, transaction, operation, listing }) => ({
        allowed: principal.id === 'sale-service' && operation.operation_type === 'PURCHASE'
          && transaction.buyer_account_id === operation.authority_id && transaction.seller_account_id === listing.seller_account_id,
      }),
    },
    ...overrides,
  };
}

export function custodyReleaseConfig() {
  return {
    credential: 'release-service', clock,
    authority: {
      authenticate: (credential) => credential === 'release-service'
        ? { trusted: true, id: credential, kind: 'service', permissions: ['marketplace.release'] } : null,
      authorize: ({ principal, action, operation, listing }) => ({
        allowed: principal.id === 'release-service' && action === 'marketplace.release'
          && operation.listing_id === listing.listing_id && listing.seller_account_id === 'seller'
          && ((operation.operation_type === 'LISTING_CANCEL' && operation.status === 'PENDING_CANCELLATION'
            && operation.authority_id === listing.seller_account_id && listing.state === 'PENDING_CANCELLATION')
            || (operation.operation_type === 'LISTING_EXPIRE' && operation.status === 'PENDING_EXPIRY'
              && listing.state === 'PENDING_EXPIRY')),
      }),
    },
  };
}

export function compose(stores, ports = {}) {
  const inventory = createInventoryService({
    store: stores.inventory, clock,
    authority: {
      authenticate: (credential) => ['source', 'inventory-market', ...players].includes(credential)
        ? { trusted: true, id: credential } : null,
      authorize({ principal, action, account_id, payload }) {
        if (action === 'READ_ACCOUNT_INVENTORY') return { allowed: principal.id === account_id };
        if (action === 'ADMIT_ITEM') return { allowed: principal.id === 'source' && account_id === 'seller' };
        const operation = stores.marketplace.read().getOperationById(payload.operation_id);
        const listing = operation && stores.marketplace.read().getListing(operation.listing_id);
        return { allowed: principal.id === 'inventory-market' && listing?.seller_account_id === account_id
          && payload.listing_id === listing.listing_id && (action === 'MARKETPLACE_RESERVE_CUSTODY'
            ? operation.operation_type === 'LISTING_CREATE' && operation.status === 'PENDING_CUSTODY'
            : action === 'MARKETPLACE_RELEASE_CUSTODY'
              && ['LISTING_CANCEL', 'LISTING_EXPIRE'].includes(operation.operation_type)
              && ['PENDING_CANCELLATION', 'PENDING_EXPIRY'].includes(operation.status)) };
      },
    },
    verifier: {
      verifyItemAdmission: ({ account_id, item, source_reference }) => ({
        verified: account_id === 'seller' && source_reference?.issuer === 'fixture-only'
          && source_reference?.grant_id === `verified:${account_id}:${item.instance_id}`,
        account_id, item,
      }),
      verifyLocationTransition: () => ({ verified: false }),
    },
  });
  const marketplace = createMarketplaceService({
    store: stores.marketplace, clock, currencies: ['credits'],
    inventory: inventory.createMarketplaceCustodyAdapter('inventory-market'),
    authenticator: { authenticate: (credential) => players.includes(credential)
      ? { trusted: true, id: credential, kind: 'player', permissions: [] } : null },
    authorizer: { authorize: ({ action }) => ({
      allowed: ['marketplace.list', 'marketplace.purchase', 'marketplace.cancel', 'marketplace.search'].includes(action),
    }) },
    ...ports,
  });
  return { stores, inventory, marketplace, economy: createEconomyService({ ...economyConfig(stores), store: stores.economy }) };
}

export function openSale(filename, overrides = {}) {
  const bundle = createLocalAtomicSaleStore(filename);
  const ports = bundle.createSettlementAdapter(saleConfig(bundle.stores, overrides));
  return { bundle, ports, ...compose(bundle.stores, ports) };
}

export function saleFixture(t) {
  const directory = join(dirname(fileURLToPath(import.meta.url)), `.sale-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'authority.sqlite');
  const legacyFiles = Object.fromEntries(['inventory', 'economy', 'marketplace']
    .map((name) => [name, join(directory, `${name}.sqlite`)]));
  const opened = new Set();
  const track = (store) => { opened.add(store); return store; };
  const closeAll = () => { for (const store of opened) store.close(); opened.clear(); };
  t.after(() => { closeAll(); rmSync(directory, { recursive: true, force: true }); });
  return {
    filename, legacyFiles, closeAll,
    open(overrides = {}, migration = false) {
      const bundle = track(createLocalAtomicSaleStore(filename, {
        custodyRelease: custodyReleaseConfig(), ...(migration ? { legacyFiles } : {}),
      }));
      const ports = bundle.createSettlementAdapter(saleConfig(bundle.stores, overrides));
      return { bundle, ports, ...compose(bundle.stores, ports) };
    },
    openLegacy() {
      const stores = Object.fromEntries(Object.entries({ inventory: inventoryStore, economy: economyStore, marketplace: marketplaceStore })
        .map(([name, factory]) => [name, track(factory(legacyFiles[name]))]));
      return compose(stores);
    },
  };
}

export function fund(context, account_id = 'buyer', amount_minor = 500) {
  return context.economy.apply('source', { schema_version: '1', idempotency_key: `fund:${account_id}`,
    account_id, currency_id: 'credits', policy_id: 'verified-grant', policy_revision: '1',
    amount_minor, source_reference: `fixture:verified-fund:${account_id}` });
}

export async function listOwnedItem(context, instance_id = 'sale-item') {
  const admission = await context.inventory.admitItem('source', { schema_version: '1',
    idempotency_key: `admit:${instance_id}`, account_id: 'seller',
    item: { instance_id, definition_id: 'definition', quantity: 1 },
    source_reference: { issuer: 'fixture-only', grant_id: `verified:seller:${instance_id}` } });
  if (!admission.accepted) throw new Error('fixture admission failed');
  return context.marketplace.createListing('seller', {
    schema_version: '1', idempotency_key: `list:${instance_id}`,
    asset: { definition_id: 'definition', instance_id, ownership_revision: admission.item.ownership_revision },
    quantity: 1, currency_id: 'credits', unit_price_minor: 125, expires_at: null,
  });
}

export const buy = (listing, idempotency_key = 'sale-purchase') => ({
  schema_version: '1', idempotency_key, listing_id: listing.listing_id, state_revision: listing.state_revision, quantity: 1,
});

export function pendingTransaction(context, operationId) {
  const operation = context.stores.marketplace.read().getOperationById(operationId);
  const listing = context.stores.marketplace.read().getListing(operation.listing_id);
  const transaction = { operation_id: operationId, idempotency_key: `${operationId}:settlement`,
    listing_id: listing.listing_id, listing_revision: operation.detail.state_revision,
    buyer_account_id: operation.authority_id, seller_account_id: listing.seller_account_id,
    custody_id: listing.custody_id, asset: listing.asset, quantity: listing.quantity,
    currency_id: listing.currency_id, unit_price_minor: listing.unit_price_minor,
    total_price_minor: listing.quantity * listing.unit_price_minor };
  return { ...transaction, transaction_digest: sha256(canonicalize(transaction)) };
}

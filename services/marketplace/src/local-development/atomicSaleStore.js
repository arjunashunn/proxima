import { DatabaseSync } from 'node:sqlite';
import { existsSync, realpathSync, statSync } from 'node:fs';
import { resolve } from 'node:path';
import { createLocalSqliteStore as inventoryStore, LOCAL_INVENTORY_SCHEMA } from '../../../inventory/src/sqlite-store.js';
import { createLocalSqliteStore as economyStore, LOCAL_ECONOMY_SCHEMA } from '../../../economy/src/local-development/sqliteStore.js';
import { createEconomyService, canonicalize, sha256 } from '../../../economy/src/service.js';
import { createLocalSqliteStore as marketplaceStore, LOCAL_MARKETPLACE_SCHEMA } from './sqliteStore.js';

const APPLICATION_ID = 1396788293;
const VERSION = 1;
const META = `CREATE TABLE local_service_versions (
  service TEXT PRIMARY KEY,
  version INTEGER NOT NULL CHECK(version > 0)
) STRICT`;
const schemas = { inventory: LOCAL_INVENTORY_SCHEMA, economy: LOCAL_ECONOMY_SCHEMA, marketplace: LOCAL_MARKETPLACE_SCHEMA };
const factories = { inventory: inventoryStore, economy: economyStore, marketplace: marketplaceStore };
const validId = (value) => typeof value === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(value);
const normalize = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const same = (a, b) => canonicalize(a) === canonicalize(b);
const transactionFields = ['operation_id', 'idempotency_key', 'listing_id', 'listing_revision',
  'buyer_account_id', 'seller_account_id', 'custody_id', 'asset', 'quantity', 'currency_id',
  'unit_price_minor', 'total_price_minor', 'transaction_digest'];
const dataObject = (value, fields) => value && [Object.prototype, null].includes(Object.getPrototypeOf(value))
  && Reflect.ownKeys(value).length === fields.length
  && fields.every((key) => Object.hasOwn(Object.getOwnPropertyDescriptor(value, key) ?? {}, 'value'));
const validTransactionShape = (value) => dataObject(value, transactionFields)
  && dataObject(value.asset, ['definition_id', 'instance_id', 'ownership_revision']);
const filenameOf = (filename) => {
  if (typeof filename !== 'string' || !filename.trim() || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('a persistent local SQLite filename is required');
  }
  return existsSync(filename) ? realpathSync(filename) : resolve(filename);
};

function expectedTransaction(operation, listing) {
  const transaction = {
    operation_id: operation.operation_id, idempotency_key: `${operation.operation_id}:settlement`,
    listing_id: listing.listing_id, listing_revision: operation.detail.state_revision,
    buyer_account_id: operation.authority_id, seller_account_id: listing.seller_account_id,
    custody_id: listing.custody_id, asset: structuredClone(listing.asset), quantity: listing.quantity,
    currency_id: listing.currency_id, unit_price_minor: listing.unit_price_minor,
    total_price_minor: listing.quantity * listing.unit_price_minor,
  };
  return { ...transaction, transaction_digest: sha256(canonicalize(transaction)) };
}

function saleReceipt(operation, transaction) {
  return {
    status: operation.status === 'COMMITTED' ? 'COMMITTED' : 'REJECTED', atomic: true,
    settlement_id: operation.detail.settlement_id, transaction_digest: transaction.transaction_digest,
    operation_id: transaction.operation_id, listing_id: transaction.listing_id,
    buyer_account_id: transaction.buyer_account_id, seller_account_id: transaction.seller_account_id,
    custody_id: transaction.custody_id, quantity: transaction.quantity,
    currency_id: transaction.currency_id, total_price_minor: transaction.total_price_minor,
  };
}

// Trusted in-process composition only. All service views use this one connection.
export function createLocalAtomicSaleStore(filename, { legacyFiles, busyTimeoutMs = 10000, custodyRelease } = {}) {
  filename = filenameOf(filename);
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
    throw new TypeError('invalid SQLite busy timeout');
  }
  if (custodyRelease !== undefined && (typeof custodyRelease?.authority?.authenticate !== 'function'
    || typeof custodyRelease?.authority?.authorize !== 'function'
    || typeof custodyRelease?.clock?.now !== 'function')) {
    throw new TypeError('explicit authenticated custody release dependencies are required');
  }
  const db = new DatabaseSync(filename, { allowExtension: false });
  let closed = false;
  let active = false;
  let writable = false;
  let inSale = false;
  let inRelease = false;
  let saleIntent;
  let salePolicy;
  let rollbackOnly = false;
  let stores;
  const validators = new Map();
  const ensureOpen = () => { if (closed) throw new Error('local atomic sale store is closed'); };
  const synchronous = (callback, ...args) => {
    if (typeof callback !== 'function' || callback.constructor?.name === 'AsyncFunction') {
      throw new TypeError('shared transaction callback must be synchronous');
    }
    const result = callback(...args);
    if (result && typeof result.then === 'function') {
      if (result instanceof Promise) result.catch(() => {});
      throw new TypeError('shared transaction callback must be synchronous');
    }
    return result;
  };

  function validate() {
    if (db.prepare('PRAGMA application_id').get().application_id !== APPLICATION_ID
      || db.prepare('PRAGMA user_version').get().user_version !== VERSION
      || db.prepare('PRAGMA synchronous').get().synchronous !== 2) throw new Error('invalid local shared sale store');
    const expected = new Map([['local_service_versions', META]]);
    for (const schema of Object.values(schemas)) for (const sql of schema.statements) {
      expected.set(/^CREATE (?:TABLE|INDEX|TRIGGER) (\w+)/.exec(sql)[1], sql);
    }
    const objects = db.prepare("SELECT name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
    if (objects.length !== expected.size || objects.some((row) => normalize(row.sql ?? '') !== normalize(expected.get(row.name) ?? ''))) {
      throw new Error('invalid local shared sale schema');
    }
    const versions = db.prepare('SELECT service, version FROM local_service_versions').all();
    if (versions.length !== 3 || versions.some((row) => schemas[row.service]?.version !== row.version)) {
      throw new Error('invalid local shared sale versions');
    }
    for (const validator of validators.values()) validator();
    const market = stores.marketplace.read();
    const inventory = stores.inventory.read();
    const economy = stores.economy.read();
    const deliveries = inventory.listMarketplaceDeliveries();
    for (const delivery of deliveries) {
      const operation = market.getOperationById(delivery.operation_id);
      const listing = market.getListing(delivery.listing_id);
      const transfer = economy.getOperation(`${delivery.operation_id}:settlement`);
      if (!operation || !listing || !transfer || operation.operation_type !== 'PURCHASE'
        || operation.status !== 'COMMITTED' || listing.state !== 'SOLD'
        || operation.authority_id !== delivery.account_id || listing.seller_account_id !== delivery.seller_account_id
        || listing.asset.instance_id !== delivery.instance_id || listing.asset.definition_id !== delivery.definition_id
        || listing.quantity !== delivery.quantity || listing.custody_id !== delivery.custody_id
        || transfer.operation_type !== 'TRANSFER' || transfer.status !== 'COMMITTED'
        || transfer.from_account_id !== delivery.account_id || transfer.to_account_id !== delivery.seller_account_id
        || transfer.amount_minor !== listing.quantity * listing.unit_price_minor
        || transfer.currency_id !== listing.currency_id || transfer.source_reference !== `marketplace:${operation.operation_id}`
        || transfer.operation_id !== delivery.settlement_id || operation.detail.settlement_id !== delivery.settlement_id
        || operation.detail.transaction_digest !== delivery.transaction_digest
        || expectedTransaction(operation, listing).transaction_digest !== delivery.transaction_digest
        || delivery.currency_id !== transfer.currency_id || delivery.total_price_minor !== transfer.amount_minor) {
        throw new Error('inconsistent atomic sale ownership/currency/workflow');
      }
    }
    for (const listing of market.listListings()) {
      if (listing.state === 'SOLD' && !deliveries.some((delivery) => delivery.listing_id === listing.listing_id)) {
        throw new Error('sold listing without atomic delivery');
      }
      if (['CANCELLED', 'EXPIRED'].includes(listing.state)) {
        const reservation = inventory.getMarketplaceCustodyByListing(listing.listing_id);
        const release = reservation && inventory.getMarketplaceOperationById(reservation.release_operation_id);
        const operation = release && market.getOperationById(release.operation_id);
        if (!reservation || reservation.state !== 'RELEASED' || !release || release.status !== 'COMMITTED'
          || release.operation_type !== 'MARKETPLACE_RELEASE' || release.listing_id !== listing.listing_id
          || release.custody_id !== listing.custody_id || release.account_id !== listing.seller_account_id
          || release.quantity !== listing.quantity || !operation || operation.listing_id !== listing.listing_id
          || operation.operation_type !== (listing.state === 'EXPIRED' ? 'LISTING_EXPIRE' : 'LISTING_CANCEL')
          || operation.status !== listing.state) throw new Error('terminal listing without matching custody release');
      }
    }
    for (const row of db.prepare("SELECT record FROM marketplace_operations WHERE status = 'COMMITTED'").all()) {
      const operation = JSON.parse(row.record);
      if (operation.operation_type === 'PURCHASE' && !inventory.getMarketplaceDelivery(operation.operation_id)) {
        throw new Error('committed purchase without atomic delivery');
      }
    }
  }

  function transaction(callback, write = true) {
    ensureOpen();
    if (active) {
      try {
        if (write && !writable) throw new Error('cannot write in a shared read transaction');
        return synchronous(callback);
      } catch (error) { rollbackOnly = true; throw error; }
    }
    let begun = false;
    active = true;
    writable = write;
    rollbackOnly = false;
    try {
      db.exec(write ? 'BEGIN IMMEDIATE' : 'BEGIN');
      begun = true;
      validate();
      const result = synchronous(callback);
      if (rollbackOnly) throw new Error('shared transaction aborted by a nested failure');
      if (write) validate();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      if (begun) {
        try { db.exec('ROLLBACK'); }
        catch { closed = true; try { db.close(); } catch {} }
      }
      throw error;
    } finally {
      active = false; writable = false; inSale = false; inRelease = false; saleIntent = undefined; salePolicy = undefined; rollbackOnly = false;
    }
  }

  const shared = {
    database: db, transaction, synchronous,
    register: (name, validator) => validators.set(name, validator),
    version: (name) => db.prepare('SELECT version FROM local_service_versions WHERE service = ?').get(name)?.version,
    saleActive(binding) {
      if (!active || !writable || !inSale || !saleIntent) return false;
      if (binding?.operation_type === 'MARKETPLACE_DELIVER') {
        return binding.operation_id === saleIntent.operation_id && binding.listing_id === saleIntent.listing_id
          && binding.account_id === saleIntent.buyer_account_id && binding.seller_account_id === saleIntent.seller_account_id
          && binding.custody_id === saleIntent.custody_id && binding.instance_id === saleIntent.asset.instance_id
          && binding.definition_id === saleIntent.asset.definition_id && binding.quantity === saleIntent.quantity
          && binding.currency_id === saleIntent.currency_id && binding.total_price_minor === saleIntent.total_price_minor
          && binding.transaction_digest === saleIntent.transaction_digest;
      }
      if (!binding || binding.currency_id !== saleIntent.currency_id || binding.amount_minor !== saleIntent.total_price_minor
        || binding.source_reference !== `marketplace:${saleIntent.operation_id}`
        || binding.policy_id !== salePolicy.policy_id || binding.policy_revision !== salePolicy.policy_revision) return false;
      if (binding.operation_type === 'TRANSFER') {
        return binding.idempotency_key === saleIntent.idempotency_key
          && binding.from_account_id === saleIntent.buyer_account_id && binding.to_account_id === saleIntent.seller_account_id;
      }
      return ['DEBIT', 'CREDIT'].includes(binding.direction)
        && binding.account_id === (binding.direction === 'DEBIT' ? saleIntent.buyer_account_id : saleIntent.seller_account_id)
        && binding.idempotency_key === `xfer_${sha256(saleIntent.idempotency_key)}:${binding.direction.toLowerCase()}`;
    },
  };

  try {
    db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}; PRAGMA foreign_keys = ON; PRAGMA trusted_schema = OFF; PRAGMA synchronous = FULL`);
    const newStore = db.prepare('PRAGMA application_id').get().application_id === 0
      && db.prepare('PRAGMA user_version').get().user_version === 0
      && db.prepare("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all().length === 0;
    let sources;
    if (newStore) {
      db.exec('PRAGMA journal_mode = DELETE');
      if (legacyFiles) {
        if (!legacyFiles || Object.keys(legacyFiles).sort().join('|') !== 'economy|inventory|marketplace') {
          throw new TypeError('all three authoritative legacy files are required');
        }
        sources = Object.fromEntries(Object.entries(legacyFiles).map(([name, path]) => {
          if (!existsSync(path)) throw new Error('legacy authority file does not exist');
          return [name, filenameOf(path)];
        }));
        if (new Set([filename, ...Object.values(sources)].map((path) => path.toLowerCase())).size !== 4) {
          throw new Error('shared and legacy authority files must be distinct');
        }
        const fileIds = [filename, ...Object.values(sources)].map((path) => {
          const stat = statSync(path, { bigint: true });
          return `${stat.dev}:${stat.ino}`;
        });
        if (new Set(fileIds).size !== 4) throw new Error('shared and legacy authority files must not be hard-linked');
        for (const [name, path] of Object.entries(sources)) {
          const source = factories[name](path);
          source.close();
          db.prepare(`ATTACH DATABASE ? AS legacy_${name}`).run(path);
          const mode = db.prepare(`PRAGMA legacy_${name}.journal_mode = DELETE`).get().journal_mode;
          if (mode !== 'delete') throw new Error('legacy migration requires rollback journals');
          db.exec(`PRAGMA legacy_${name}.synchronous = FULL`);
        }
      }
    }
    db.exec('BEGIN IMMEDIATE');
    active = true;
    writable = true;
    if (newStore) {
      db.exec(META);
      for (const [name, schema] of Object.entries(schemas)) {
        for (const sql of schema.statements.filter((sql) => sql.startsWith('CREATE TABLE '))) db.exec(sql);
        db.prepare('INSERT INTO local_service_versions VALUES (?, ?)').run(name, schema.version);
        if (sources) {
          // Copy parent records before their children; foreign keys are deferred.
          for (const sql of schema.statements.filter((sql) => sql.startsWith('CREATE TABLE '))) {
            const table = /^CREATE TABLE (\w+)/.exec(sql)[1];
            db.exec(`INSERT INTO ${table} SELECT * FROM legacy_${name}.${table}`);
          }
          db.exec(`CREATE TABLE legacy_${name}.local_store_redirect (destination TEXT NOT NULL) STRICT`);
          db.prepare(`INSERT INTO legacy_${name}.local_store_redirect VALUES (?)`).run(filename);
        }
        for (const sql of schema.statements.filter((sql) => !sql.startsWith('CREATE TABLE '))) db.exec(sql);
      }
      db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
    } else {
      const versions = db.prepare('SELECT service, version FROM local_service_versions').all();
      const marketVersion = versions.find((entry) => entry.service === 'marketplace')?.version;
      if (marketVersion === 1 && schemas.marketplace.version === 2) {
        if (db.prepare('PRAGMA application_id').get().application_id !== APPLICATION_ID
          || db.prepare('PRAGMA user_version').get().user_version !== VERSION
          || db.prepare('PRAGMA synchronous').get().synchronous !== 2
          || versions.length !== 3
          || versions.some((entry) => entry.service !== 'marketplace'
            && schemas[entry.service]?.version !== entry.version)) {
          throw new Error('invalid local shared sale store migration source');
        }
        const cursorTable = schemas.marketplace.statements.find((sql) =>
          sql.startsWith('CREATE TABLE marketplace_expiry_sweep_cursors'));
        const expected = new Map([['local_service_versions', META]]);
        for (const schema of Object.values(schemas)) for (const sql of schema.statements) {
          if (sql === cursorTable) continue;
          expected.set(/^CREATE (?:TABLE|INDEX|TRIGGER) (\w+)/.exec(sql)[1], sql);
        }
        const objects = db.prepare("SELECT name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
        if (objects.length !== expected.size || objects.some((row) =>
          normalize(row.sql ?? '') !== normalize(expected.get(row.name) ?? ''))) {
          throw new Error('invalid local shared sale store migration source');
        }
        db.exec(cursorTable);
        db.prepare("UPDATE local_service_versions SET version = 2 WHERE service = 'marketplace'").run();
      }
    }
    stores = Object.fromEntries(Object.entries(factories).map(([name, factory]) => [name, factory(filename, { shared })]));
    const inventoryTransaction = stores.inventory.transaction.bind(stores.inventory);
    stores.inventory.transaction = (callback) => inventoryTransaction((tx) => synchronous(callback, {
      ...tx,
      putItem(item) {
        const old = tx.getItem(item.instance_id);
        if (!inRelease && old?.location?.kind === 'custody' && old.location.purpose === 'marketplace'
          && !same(old.location, item.location)) throw new Error('shared custody release authority required');
        return tx.putItem(item);
      },
      putMarketplaceCustody(reservation) {
        if (!inRelease && reservation.state === 'RELEASED') throw new Error('shared custody release authority required');
        return tx.putMarketplaceCustody(reservation);
      },
      putMarketplaceOperation(operation) {
        if (!inRelease && operation.operation_type === 'MARKETPLACE_RELEASE') {
          throw new Error('shared custody release authority required');
        }
        return tx.putMarketplaceOperation(operation);
      },
    }));
    for (const method of ['transaction', 'expiryTransaction']) {
      const marketTransaction = stores.marketplace[method].bind(stores.marketplace);
      stores.marketplace[method] = (callback) => marketTransaction((tx) => synchronous(callback, {
        ...tx,
        putListing(listing) {
          if (!inRelease && ['CANCELLED', 'EXPIRED'].includes(listing.state)) {
            throw new Error('shared custody release authority required');
          }
          return tx.putListing(listing);
        },
        putOperation(operation) {
          if (!inRelease && ['LISTING_CANCEL', 'LISTING_EXPIRE'].includes(operation.operation_type)
            && ['CANCELLED', 'EXPIRED'].includes(operation.status)) {
            throw new Error('shared custody release authority required');
          }
          return tx.putOperation(operation);
        },
      }));
    }
    if (custodyRelease) stores.marketplace.completeCustodyRelease = completeCustodyRelease;
    validate();
    db.exec('COMMIT');
    active = false;
    writable = false;
    if (sources) for (const name of Object.keys(sources)) db.exec(`DETACH DATABASE legacy_${name}`);
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch {}
    try { db.close(); } catch {}
    throw error;
  }

  async function completeCustodyRelease(operationId) {
    if (!validId(operationId)) throw new Error('INVALID_RELEASE_INTENT');
    const authenticated = await custodyRelease.authority.authenticate(custodyRelease.credential);
    if (!authenticated || authenticated.trusted !== true || !validId(authenticated.id)
      || !validId(authenticated.kind)
      || !(authenticated.kind === 'service' || authenticated.kind.endsWith('_service'))
      || !Array.isArray(authenticated.permissions) || !authenticated.permissions.every(validId)
      || !authenticated.permissions.includes('marketplace.release')) throw new Error('AUTHENTICATION_FAILED');
    const principal = structuredClone(authenticated);
    return transaction(() => {
      const market = stores.marketplace.read();
      const operation = market.getOperationById(operationId);
      const listing = operation && market.getListing(operation.listing_id);
      if (!operation || !listing || !['LISTING_CANCEL', 'LISTING_EXPIRE'].includes(operation.operation_type)) {
        throw new Error('INVALID_RELEASE_INTENT');
      }
      const expiry = operation.operation_type === 'LISTING_EXPIRE';
      const pending = expiry ? 'PENDING_EXPIRY' : 'PENDING_CANCELLATION';
      const terminal = expiry ? 'EXPIRED' : 'CANCELLED';
      const decision = synchronous(custodyRelease.authority.authorize.bind(custodyRelease.authority), {
        principal, action: 'marketplace.release', operation: structuredClone(operation), listing: structuredClone(listing),
      });
      if (!decision || Reflect.ownKeys(decision).length !== 1 || decision.allowed !== true) throw new Error('AUTHORIZATION_FAILED');
      if (operation.status === terminal && listing.state === terminal) return;
      if (operation.status !== pending || listing.state !== pending
        || listing.state_revision !== operation.payload.state_revision + 1
        || (!expiry && operation.authority_id !== listing.seller_account_id)) throw new Error('RELEASE_NOT_PENDING');
      const at = custodyRelease.clock.now();
      if (typeof at !== 'string' || !Number.isFinite(Date.parse(at)) || new Date(at).toISOString() !== at) {
        throw new Error('invalid release clock');
      }
      const request = {
        operation_id: operation.operation_id, idempotency_key: `${operation.operation_id}:release`,
        listing_id: listing.listing_id, custody_id: listing.custody_id,
        seller_account_id: listing.seller_account_id, quantity: listing.quantity,
      };
      inRelease = true;
      try {
        stores.inventory.transaction((tx) => {
          const reservation = tx.getMarketplaceCustodyByListing(listing.listing_id);
          const item = tx.getItem(listing.asset.instance_id);
          const prior = tx.getMarketplaceOperation(request.idempotency_key);
          if (!reservation || !item || reservation.custody_id !== listing.custody_id
            || reservation.owner_account_id !== listing.seller_account_id
            || reservation.instance_id !== listing.asset.instance_id
            || reservation.definition_id !== listing.asset.definition_id
            || reservation.ownership_revision !== listing.asset.ownership_revision
            || reservation.quantity !== listing.quantity || item.owner_account_id !== listing.seller_account_id
            || item.definition_id !== listing.asset.definition_id || item.quantity !== listing.quantity) {
            throw new Error('CUSTODY_MISMATCH');
          }
          if (prior) {
            if (prior.status !== 'COMMITTED' || prior.operation_type !== 'MARKETPLACE_RELEASE'
              || prior.operation_id !== operation.operation_id || prior.listing_id !== listing.listing_id
              || prior.account_id !== listing.seller_account_id || prior.custody_id !== listing.custody_id
              || prior.quantity !== listing.quantity || reservation.state !== 'RELEASED'
              || reservation.release_operation_id !== operation.operation_id
              || reservation.release_idempotency_key !== request.idempotency_key
              || item.location.kind !== 'account') throw new Error('RELEASE_CONFLICT');
            return;
          }
          if (reservation.state !== 'HELD' || item.location.kind !== 'custody'
            || item.location.purpose !== 'marketplace' || item.location.custody_id !== listing.custody_id) {
            throw new Error('CUSTODY_MISMATCH');
          }
          const released = { ...item, location: { kind: 'account' }, revision: item.revision + 1, updated_at: at };
          const receipt = { status: 'COMMITTED', operation_id: request.operation_id,
            listing_id: request.listing_id, custody_id: request.custody_id,
            seller_account_id: request.seller_account_id, quantity: request.quantity };
          const release = {
            schema_version: '1', operation_id: request.operation_id, idempotency_key: request.idempotency_key,
            payload_digest: sha256(canonicalize({ operation_type: 'MARKETPLACE_RELEASE', principal_id: principal.id, request })),
            operation_type: 'MARKETPLACE_RELEASE', listing_id: listing.listing_id, account_id: listing.seller_account_id,
            instance_id: reservation.instance_id, definition_id: reservation.definition_id,
            ownership_revision: reservation.ownership_revision, custody_id: listing.custody_id,
            quantity: listing.quantity, status: 'COMMITTED', code: null, item: released, receipt, created_at: at,
          };
          tx.putItem(released);
          tx.putMarketplaceCustody({ ...reservation, state: 'RELEASED', release_operation_id: operation.operation_id,
            release_idempotency_key: request.idempotency_key, updated_at: at });
          tx.putMarketplaceOperation(release);
          tx.appendAudit({ event: 'MARKETPLACE_CUSTODY_RELEASED', operation_id: release.operation_id,
            idempotency_key: release.idempotency_key, payload_digest: release.payload_digest,
            account_id: release.account_id, instance_id: release.instance_id, status: release.status,
            code: null, revision: released.revision, at });
        });
        stores.marketplace.transaction((tx) => {
          const completed = { ...operation, status: terminal, code: null, updated_at: at };
          tx.putOperation(completed);
          tx.putListing({ ...listing, state: terminal, state_revision: listing.state_revision + 1 });
          tx.appendAudit({ at, event: `MARKETPLACE_LISTING_${terminal}`, operation_id: completed.operation_id,
            operation_type: completed.operation_type, status: completed.status, listing_id: completed.listing_id,
            authority_id: completed.authority_id, code: null });
        });
      } finally { inRelease = false; }
    });
  }

  function createSettlementAdapter({ credential, authority, economy: economyConfig, economyCredential, transferPolicy, clock }) {
    if (typeof authority?.authenticate !== 'function' || typeof authority?.authorize !== 'function'
      || typeof clock?.now !== 'function' || !dataObject(transferPolicy, ['policy_id', 'policy_revision'])
      || !validId(transferPolicy?.policy_id)
      || !validId(transferPolicy?.policy_revision)) throw new TypeError('explicit authenticated sale dependencies are required');
    transferPolicy = Object.freeze({ ...transferPolicy });
    const economy = createEconomyService({ ...economyConfig, store: stores.economy });

    function verifyReceipt(receipt, supplied) {
      try {
        if (!validTransactionShape(supplied)) return false;
        return transaction(() => {
          const operation = stores.marketplace.read().getOperationById(supplied.operation_id);
          const listing = operation && stores.marketplace.read().getListing(operation.listing_id);
          if (!operation || !listing || !['COMMITTED', 'REJECTED'].includes(operation.status)
            || !operation.detail.settlement_id || !same(expectedTransaction(operation, listing), supplied)
            || operation.detail.transaction_digest !== supplied.transaction_digest) return false;
          return same(receipt, saleReceipt(operation, supplied));
        }, false);
      } catch { return false; }
    }

    async function settleAtomically(supplied) {
      if (!validTransactionShape(supplied)) throw new Error('SALE_INTENT_MISMATCH');
      const authenticated = await authority.authenticate(credential);
      if (!authenticated || authenticated.trusted !== true || !validId(authenticated.id)
        || !validId(authenticated.kind)
        || !(authenticated.kind === 'service' || (typeof authenticated.kind === 'string' && authenticated.kind.endsWith('_service')))
        || !Array.isArray(authenticated.permissions) || !authenticated.permissions.every(validId)
        || !authenticated.permissions.includes('marketplace.settle')) {
        throw new Error('AUTHENTICATION_FAILED');
      }
      const principal = structuredClone(authenticated);
      return transaction(() => {
        const market = stores.marketplace.read();
        const operation = market.getOperationById(supplied?.operation_id);
        const listing = operation && market.getListing(operation.listing_id);
        if (!operation || !listing || operation.operation_type !== 'PURCHASE'
          || operation.authority_id === listing.seller_account_id) throw new Error('INVALID_SALE_INTENT');
        const expected = expectedTransaction(operation, listing);
        if (!same(supplied, expected)) throw new Error('SALE_INTENT_MISMATCH');
        const decision = synchronous(authority.authorize.bind(authority), {
          principal, action: 'marketplace.settle', transaction: structuredClone(expected),
          operation: structuredClone(operation), listing: structuredClone(listing),
        });
        if (!decision || Reflect.ownKeys(decision).length !== 1 || decision.allowed !== true) throw new Error('AUTHORIZATION_FAILED');
        if (['COMMITTED', 'REJECTED'].includes(operation.status)) {
          if (operation.detail.transaction_digest !== expected.transaction_digest || !operation.detail.settlement_id) {
            throw new Error('SALE_NOT_SETTLED');
          }
          return saleReceipt(operation, expected);
        }
        if (operation.status !== 'PENDING_SETTLEMENT' || listing.state !== 'PURCHASE_PENDING'
          || listing.state_revision !== operation.detail.state_revision + 1
          || operation.payload.quantity !== listing.quantity
          || operation.payload.state_revision !== operation.detail.state_revision) throw new Error('SALE_NOT_PENDING');
        const reservation = stores.inventory.read().getMarketplaceCustodyByListing(listing.listing_id);
        const item = stores.inventory.read().getItem(listing.asset.instance_id);
        if (!reservation || reservation.state !== 'HELD' || !item
          || reservation.custody_id !== listing.custody_id || reservation.owner_account_id !== listing.seller_account_id
          || reservation.instance_id !== listing.asset.instance_id || reservation.definition_id !== listing.asset.definition_id
          || reservation.ownership_revision !== listing.asset.ownership_revision || reservation.quantity !== listing.quantity
          || item.owner_account_id !== listing.seller_account_id || item.quantity !== listing.quantity
          || item.definition_id !== listing.asset.definition_id || item.location.kind !== 'custody'
          || item.location.purpose !== 'marketplace' || item.location.custody_id !== listing.custody_id) {
          throw new Error('CUSTODY_MISMATCH');
        }
        const at = clock.now();
        if (typeof at !== 'string' || !Number.isFinite(Date.parse(at)) || new Date(at).toISOString() !== at) {
          throw new Error('invalid sale clock');
        }
        saleIntent = expected;
        salePolicy = transferPolicy;
        inSale = true;
        try {
          if (stores.economy.read().getOperation(expected.idempotency_key)) {
            throw new Error('CURRENCY_INTENT_ALREADY_USED_OUTSIDE_SALE');
          }
          const transfer = economy.transfer(economyCredential, {
            schema_version: '1', idempotency_key: expected.idempotency_key,
            from_account_id: operation.authority_id, to_account_id: listing.seller_account_id,
            currency_id: listing.currency_id, policy_id: transferPolicy.policy_id,
            policy_revision: transferPolicy.policy_revision, amount_minor: expected.total_price_minor,
            source_reference: `marketplace:${operation.operation_id}`,
          });
          if (!['COMMITTED', 'REJECTED'].includes(transfer.status)) throw new Error('CURRENCY_AUTHORIZATION_FAILED');
          if (transfer.status === 'COMMITTED') {
            const payload = { schema_version: '1', operation_id: operation.operation_id,
              idempotency_key: `${operation.operation_id}:delivery`, operation_type: 'MARKETPLACE_DELIVER',
              listing_id: listing.listing_id, account_id: operation.authority_id,
              seller_account_id: listing.seller_account_id, instance_id: item.instance_id,
              definition_id: item.definition_id, quantity: item.quantity, custody_id: listing.custody_id,
              settlement_id: transfer.operation_id, transaction_digest: expected.transaction_digest,
              currency_id: listing.currency_id, total_price_minor: expected.total_price_minor };
            stores.inventory.transaction((tx) => tx.deliverMarketplaceItem({
              ...payload, payload_digest: sha256(canonicalize(payload)), status: 'COMMITTED', code: null,
              created_at: at, item: { ...item, owner_account_id: operation.authority_id,
                location: { kind: 'account' }, revision: item.revision + 1, updated_at: at },
            }));
          }
          const committed = transfer.status === 'COMMITTED';
          const final = { ...operation, status: committed ? 'COMMITTED' : 'REJECTED',
            code: committed ? null : 'SETTLEMENT_REJECTED', updated_at: at,
            detail: { ...operation.detail, settlement_id: transfer.operation_id,
              transaction_digest: expected.transaction_digest, currency_code: transfer.code } };
          stores.marketplace.transaction((tx) => {
            tx.putOperation(final);
            tx.putListing({ ...listing, state: committed ? 'SOLD' : 'ACTIVE', state_revision: listing.state_revision + 1 });
            tx.appendAudit({ at, event: committed ? 'MARKETPLACE_PURCHASE_COMMITTED' : 'MARKETPLACE_PURCHASE_REJECTED',
              operation_id: final.operation_id, operation_type: final.operation_type, status: final.status,
              listing_id: final.listing_id, authority_id: final.authority_id, code: final.code });
          });
          return saleReceipt(final, expected);
        } finally { inSale = false; saleIntent = undefined; salePolicy = undefined; }
      });
    }
    return Object.freeze({ settlement: Object.freeze({ settleAtomically }), settlementVerifier: Object.freeze({ verifyReceipt }) });
  }

  return Object.freeze({
    stores: Object.freeze(stores), createSettlementAdapter,
    close() {
      if (active) throw new Error('cannot close shared sale store during transaction');
      if (!closed) { for (const store of Object.values(stores)) store.close(); db.close(); closed = true; }
    },
  });
}

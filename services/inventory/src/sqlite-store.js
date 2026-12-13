import { DatabaseSync } from 'node:sqlite';
import { createHash } from 'node:crypto';
import { INVENTORY_SCHEMA_VERSION } from './service.js';

const APPLICATION_ID = 1296648273;
const VERSION = 3;
const BASE_TABLES = [
  `CREATE TABLE inventory_items (
    instance_id TEXT PRIMARY KEY,
    owner_account_id TEXT NOT NULL,
    location_kind TEXT NOT NULL CHECK(location_kind IN ('account', 'custody')),
    custody_id TEXT,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.instance_id') IS instance_id),
    CHECK(json_extract(record, '$.owner_account_id') IS owner_account_id),
    CHECK(json_extract(record, '$.location.kind') IS location_kind),
    CHECK((location_kind = 'account' AND custody_id IS NULL
      AND json_type(record, '$.location.custody_id') IS NULL)
      OR (location_kind = 'custody' AND custody_id IS NOT NULL
      AND json_extract(record, '$.location.custody_id') IS custody_id))
  ) STRICT`,
  `CREATE TABLE inventory_operations (
    idempotency_key TEXT PRIMARY KEY,
    operation_id TEXT NOT NULL UNIQUE,
    payload_digest TEXT NOT NULL CHECK(length(payload_digest) = 64 AND payload_digest NOT GLOB '*[^a-f0-9]*'),
    operation_type TEXT NOT NULL CHECK(operation_type IN ('ADMIT_ITEM', 'RECORD_CUSTODY_TRANSITION')),
    account_id TEXT NOT NULL,
    instance_id TEXT NOT NULL,
    status TEXT NOT NULL CHECK(status IN ('ACCEPTED', 'REJECTED')),
    code TEXT,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.payload_digest') IS payload_digest),
    CHECK(json_extract(record, '$.operation_type') IS operation_type),
    CHECK(json_extract(record, '$.account_id') IS account_id),
    CHECK(json_extract(record, '$.instance_id') IS instance_id),
    CHECK(json_extract(record, '$.status') IS status),
    CHECK(json_extract(record, '$.code') IS code)
  ) STRICT`,
  `CREATE TABLE inventory_audit (
    sequence INTEGER PRIMARY KEY CHECK(sequence > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.sequence') IS sequence)
  ) STRICT`,
  `CREATE INDEX inventory_items_by_owner ON inventory_items(owner_account_id, instance_id)`,
  `CREATE INDEX inventory_items_by_custody ON inventory_items(custody_id, instance_id)`,
  `CREATE TRIGGER inventory_audit_no_update BEFORE UPDATE ON inventory_audit BEGIN SELECT RAISE(ABORT, 'inventory audit is append-only'); END`,
  `CREATE TRIGGER inventory_audit_no_delete BEFORE DELETE ON inventory_audit BEGIN SELECT RAISE(ABORT, 'inventory audit is append-only'); END`,
];
const V2_MARKETPLACE_TABLES = [
  `CREATE TABLE inventory_marketplace_reservations (
    listing_id TEXT PRIMARY KEY,
    custody_id TEXT NOT NULL UNIQUE,
    reserve_operation_id TEXT NOT NULL UNIQUE,
    reserve_idempotency_key TEXT NOT NULL UNIQUE,
    owner_account_id TEXT NOT NULL,
    instance_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('HELD', 'RELEASED')),
    release_operation_id TEXT UNIQUE,
    release_idempotency_key TEXT UNIQUE,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.listing_id') IS listing_id),
    CHECK(json_extract(record, '$.custody_id') IS custody_id),
    CHECK(json_extract(record, '$.reserve_operation_id') IS reserve_operation_id),
    CHECK(json_extract(record, '$.reserve_idempotency_key') IS reserve_idempotency_key),
    CHECK(json_extract(record, '$.owner_account_id') IS owner_account_id),
    CHECK(json_extract(record, '$.instance_id') IS instance_id),
    CHECK(json_extract(record, '$.state') IS state),
    CHECK(json_extract(record, '$.release_operation_id') IS release_operation_id),
    CHECK(json_extract(record, '$.release_idempotency_key') IS release_idempotency_key),
    CHECK((state = 'HELD' AND release_operation_id IS NULL AND release_idempotency_key IS NULL)
      OR (state = 'RELEASED' AND release_operation_id IS NOT NULL AND release_idempotency_key IS NOT NULL))
  ) STRICT`,
  `CREATE TABLE inventory_marketplace_operations (
    operation_id TEXT PRIMARY KEY,
    idempotency_key TEXT NOT NULL UNIQUE,
    payload_digest TEXT NOT NULL CHECK(length(payload_digest) = 64 AND payload_digest NOT GLOB '*[^a-f0-9]*'),
    operation_type TEXT NOT NULL CHECK(operation_type IN ('MARKETPLACE_RESERVE', 'MARKETPLACE_RELEASE')),
    status TEXT NOT NULL CHECK(status IN ('COMMITTED', 'REJECTED')),
    listing_id TEXT NOT NULL,
    owner_account_id TEXT NOT NULL,
    instance_id TEXT,
    custody_id TEXT NOT NULL,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.payload_digest') IS payload_digest),
    CHECK(json_extract(record, '$.operation_type') IS operation_type),
    CHECK(json_extract(record, '$.status') IS status),
    CHECK(json_extract(record, '$.listing_id') IS listing_id),
    CHECK(json_extract(record, '$.account_id') IS owner_account_id),
    CHECK(json_extract(record, '$.instance_id') IS instance_id),
    CHECK(json_extract(record, '$.custody_id') IS custody_id)
  ) STRICT`,
  `CREATE INDEX inventory_marketplace_by_instance ON inventory_marketplace_reservations(instance_id, state)`,
  `CREATE TRIGGER inventory_marketplace_reservation_insert_only_held
    BEFORE INSERT ON inventory_marketplace_reservations
    WHEN NEW.state != 'HELD' OR NEW.release_operation_id IS NOT NULL OR NEW.release_idempotency_key IS NOT NULL
    BEGIN SELECT RAISE(ABORT, 'marketplace reservations must begin held'); END`,
  `CREATE TRIGGER inventory_marketplace_reservation_release_once
    BEFORE UPDATE ON inventory_marketplace_reservations
    WHEN OLD.state != 'HELD' OR NEW.state != 'RELEASED'
      OR NEW.listing_id IS NOT OLD.listing_id OR NEW.custody_id IS NOT OLD.custody_id
      OR NEW.reserve_operation_id IS NOT OLD.reserve_operation_id
      OR NEW.reserve_idempotency_key IS NOT OLD.reserve_idempotency_key
      OR NEW.owner_account_id IS NOT OLD.owner_account_id OR NEW.instance_id IS NOT OLD.instance_id
      OR json_extract(NEW.record, '$.definition_id') IS NOT json_extract(OLD.record, '$.definition_id')
      OR json_extract(NEW.record, '$.ownership_revision') IS NOT json_extract(OLD.record, '$.ownership_revision')
      OR json_extract(NEW.record, '$.quantity') IS NOT json_extract(OLD.record, '$.quantity')
      OR json_extract(NEW.record, '$.created_at') IS NOT json_extract(OLD.record, '$.created_at')
      OR NEW.release_operation_id IS NULL OR NEW.release_idempotency_key IS NULL
      OR NEW.record IS OLD.record
    BEGIN SELECT RAISE(ABORT, 'marketplace reservation may only be released once'); END`,
  `CREATE TRIGGER inventory_marketplace_reservation_no_delete
    BEFORE DELETE ON inventory_marketplace_reservations
    BEGIN SELECT RAISE(ABORT, 'marketplace reservations are append-only'); END`,
  `CREATE TRIGGER inventory_marketplace_operation_no_update
    BEFORE UPDATE ON inventory_marketplace_operations
    BEGIN SELECT RAISE(ABORT, 'marketplace custody operations are append-only'); END`,
  `CREATE TRIGGER inventory_marketplace_operation_no_delete
    BEFORE DELETE ON inventory_marketplace_operations
    BEGIN SELECT RAISE(ABORT, 'marketplace custody operations are append-only'); END`,
];
const MARKETPLACE_TABLES = V2_MARKETPLACE_TABLES.map((sql) => sql
  .replace("state IN ('HELD', 'RELEASED')", "state IN ('HELD', 'RELEASED', 'DELIVERED')")
  .replace("state = 'RELEASED' AND release_operation_id", "state IN ('RELEASED', 'DELIVERED') AND release_operation_id")
  .replace("NEW.state != 'RELEASED'", "NEW.state NOT IN ('RELEASED', 'DELIVERED')"));
const DELIVERY_TABLES = [
  `CREATE TABLE inventory_marketplace_deliveries (
    operation_id TEXT PRIMARY KEY,
    idempotency_key TEXT NOT NULL UNIQUE,
    listing_id TEXT NOT NULL UNIQUE,
    settlement_id TEXT NOT NULL UNIQUE,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.listing_id') IS listing_id),
    CHECK(json_extract(record, '$.settlement_id') IS settlement_id)
  ) STRICT`,
  `CREATE TRIGGER inventory_delivery_no_update BEFORE UPDATE ON inventory_marketplace_deliveries BEGIN SELECT RAISE(ABORT, 'inventory deliveries are append-only'); END`,
  `CREATE TRIGGER inventory_delivery_no_delete BEFORE DELETE ON inventory_marketplace_deliveries BEGIN SELECT RAISE(ABORT, 'inventory deliveries are append-only'); END`,
];
const TABLES = [...BASE_TABLES, ...MARKETPLACE_TABLES, ...DELIVERY_TABLES];
export const LOCAL_INVENTORY_SCHEMA = Object.freeze({ version: VERSION, statements: Object.freeze(TABLES) });

const normalizeSql = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const encode = (value) => JSON.stringify(value);
const digest = (value) => createHash('sha256').update(value).digest('hex');
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value !== null && typeof value === 'object') {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const validId = (value) => typeof value === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(value);
const validHash = (value) => typeof value === 'string' && /^[a-f0-9]{64}$/.test(value);
const decode = (row) => row === undefined ? undefined : JSON.parse(row.record);
const corrupt = () => { throw new Error('invalid or corrupt local inventory store'); };
const same = (left, right) => canonical(left) === canonical(right);

function validLocation(location) {
  if (!location || typeof location !== 'object' || Array.isArray(location)) return false;
  if (location.kind === 'account') return same(location, { kind: 'account' });
  return location.kind === 'custody' && validId(location.custody_id)
    && validId(location.purpose) && same(location, {
      kind: 'custody',
      custody_id: location.custody_id,
      purpose: location.purpose,
    });
}

function validItem(item) {
  const fields = [
    'instance_id', 'definition_id', 'quantity', 'owner_account_id', 'location', 'revision',
    'source_digest', 'admission_operation_id', 'updated_at',
  ].sort();
  return item && Object.keys(item).sort().join('|') === fields.join('|') && validId(item.instance_id)
    && validId(item.definition_id) && validId(item.owner_account_id)
    && Number.isSafeInteger(item.quantity) && item.quantity > 0
    && validLocation(item.location) && Number.isSafeInteger(item.revision) && item.revision > 0
    && validHash(item.source_digest) && validId(item.admission_operation_id)
    && typeof item.updated_at === 'string' && Number.isFinite(Date.parse(item.updated_at))
    && new Date(item.updated_at).toISOString() === item.updated_at;
}

function validOperation(operation) {
  const fields = [
    'schema_version', 'operation_id', 'idempotency_key', 'payload_digest', 'operation_type',
    'account_id', 'instance_id', 'status', 'code', 'result', 'created_at',
  ].sort();
  return operation && operation.schema_version === INVENTORY_SCHEMA_VERSION
    && validId(operation.operation_id) && validId(operation.idempotency_key)
    && validHash(operation.payload_digest)
    && ['ADMIT_ITEM', 'RECORD_CUSTODY_TRANSITION'].includes(operation.operation_type)
    && validId(operation.account_id) && validId(operation.instance_id)
    && ['ACCEPTED', 'REJECTED'].includes(operation.status)
    && (operation.code === null || typeof operation.code === 'string')
    && (operation.status === 'ACCEPTED' ? operation.code === null
      : typeof operation.code === 'string' && operation.code.length > 0)
    && operation.result && Object.keys(operation).sort().join('|') === fields.join('|')
    && Object.keys(operation.result).sort().join('|') === 'item'
    && (operation.result.item === null || (validItem(operation.result.item)
      && operation.result.item.instance_id === operation.instance_id
      && operation.result.item.owner_account_id === operation.account_id))
    && typeof operation.created_at === 'string' && Number.isFinite(Date.parse(operation.created_at))
    && new Date(operation.created_at).toISOString() === operation.created_at;
}

function validMarketplaceOperation(operation) {
  const fields = [
    'schema_version', 'operation_id', 'idempotency_key', 'payload_digest', 'operation_type',
    'listing_id', 'account_id', 'instance_id', 'definition_id', 'ownership_revision',
    'custody_id', 'quantity', 'status', 'code', 'item', 'receipt', 'created_at',
  ].sort();
  const reserve = operation?.operation_type === 'MARKETPLACE_RESERVE';
  const noReleaseBinding = !reserve && operation?.operation_type === 'MARKETPLACE_RELEASE'
    && operation?.status === 'REJECTED' && operation?.item === null
    && operation?.instance_id === null && operation?.definition_id === null
    && operation?.ownership_revision === null;
  if (!operation || operation.schema_version !== INVENTORY_SCHEMA_VERSION
    || Object.keys(operation).sort().join('|') !== fields.join('|')
    || !validId(operation.operation_id) || !validId(operation.idempotency_key)
    || !validHash(operation.payload_digest)
    || !['MARKETPLACE_RESERVE', 'MARKETPLACE_RELEASE'].includes(operation.operation_type)
    || !validId(operation.listing_id) || !validId(operation.account_id)
    || (!noReleaseBinding && (!validId(operation.instance_id) || !validId(operation.definition_id)
      || !validId(operation.ownership_revision))) || !validId(operation.custody_id)
    || !Number.isSafeInteger(operation.quantity) || operation.quantity < 1
    || !['COMMITTED', 'REJECTED'].includes(operation.status)
    || (operation.status === 'COMMITTED' ? operation.code !== null
      : typeof operation.code !== 'string' || operation.code.length === 0)
    || typeof operation.created_at !== 'string' || !Number.isFinite(Date.parse(operation.created_at))
    || new Date(operation.created_at).toISOString() !== operation.created_at
    || !objectRecord(operation.receipt)) return false;

  const receiptFields = reserve
    ? ['status', 'custody_id', 'operation_id', 'listing_id', 'seller_account_id',
      'asset_definition_id', 'asset_instance_id', 'ownership_revision', 'quantity']
    : ['status', 'operation_id', 'listing_id', 'custody_id', 'seller_account_id', 'quantity'];
  const receipt = operation.receipt;
  if (Object.keys(receipt).sort().join('|') !== receiptFields.sort().join('|')
    || receipt.status !== operation.status || receipt.operation_id !== operation.operation_id
    || receipt.listing_id !== operation.listing_id || receipt.custody_id !== operation.custody_id
    || receipt.seller_account_id !== operation.account_id || receipt.quantity !== operation.quantity) return false;
  if (reserve && (receipt.asset_definition_id !== operation.definition_id
    || receipt.asset_instance_id !== operation.instance_id
    || receipt.ownership_revision !== operation.ownership_revision)) return false;
  if (operation.status === 'REJECTED') return operation.item === null;
  if (noReleaseBinding || !validId(operation.instance_id)
    || !validId(operation.definition_id) || !validId(operation.ownership_revision)) return false;
  if (!validItem(operation.item) || operation.item.instance_id !== operation.instance_id
    || operation.item.owner_account_id !== operation.account_id
    || operation.item.definition_id !== operation.definition_id
    || operation.item.quantity !== operation.quantity) return false;
  return reserve
    ? operation.item.location.kind === 'custody'
      && operation.item.location.custody_id === operation.custody_id
      && operation.item.location.purpose === 'marketplace'
    : operation.item.location.kind === 'account';
}

function objectRecord(value) {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function validMarketplaceReservation(reservation) {
  const fields = [
    'listing_id', 'custody_id', 'reserve_operation_id', 'reserve_idempotency_key',
    'owner_account_id', 'instance_id', 'definition_id', 'ownership_revision',
    'quantity', 'state', 'release_operation_id', 'release_idempotency_key',
    'created_at', 'updated_at',
  ].sort();
  return reservation && Object.keys(reservation).sort().join('|') === fields.join('|')
    && validId(reservation.listing_id) && validId(reservation.custody_id)
    && validId(reservation.reserve_operation_id) && validId(reservation.reserve_idempotency_key)
    && validId(reservation.owner_account_id) && validId(reservation.instance_id)
    && validId(reservation.definition_id) && validId(reservation.ownership_revision)
    && Number.isSafeInteger(reservation.quantity) && reservation.quantity > 0
    && ['HELD', 'RELEASED', 'DELIVERED'].includes(reservation.state)
    && (reservation.state === 'HELD'
      ? reservation.release_operation_id === null && reservation.release_idempotency_key === null
      : validId(reservation.release_operation_id) && validId(reservation.release_idempotency_key))
    && typeof reservation.created_at === 'string' && Number.isFinite(Date.parse(reservation.created_at))
    && new Date(reservation.created_at).toISOString() === reservation.created_at
    && typeof reservation.updated_at === 'string' && Number.isFinite(Date.parse(reservation.updated_at))
    && new Date(reservation.updated_at).toISOString() === reservation.updated_at;
}

function validDelivery(operation) {
  const fields = ['schema_version', 'operation_id', 'idempotency_key', 'payload_digest',
    'operation_type', 'listing_id', 'account_id', 'seller_account_id', 'instance_id',
    'definition_id', 'quantity', 'custody_id', 'settlement_id', 'transaction_digest',
    'currency_id', 'total_price_minor', 'status', 'code', 'item', 'created_at'].sort();
  if (!operation || !same(Object.keys(operation).sort(), fields)
    || operation.schema_version !== '1' || operation.operation_type !== 'MARKETPLACE_DELIVER'
    || operation.status !== 'COMMITTED' || operation.code !== null
    || !['operation_id', 'idempotency_key', 'listing_id', 'account_id', 'seller_account_id',
      'instance_id', 'definition_id', 'custody_id', 'settlement_id', 'currency_id'].every((key) => validId(operation[key]))
    || operation.account_id === operation.seller_account_id
    || operation.idempotency_key !== `${operation.operation_id}:delivery`
    || !validHash(operation.payload_digest) || !validHash(operation.transaction_digest)
    || !Number.isSafeInteger(operation.quantity) || operation.quantity < 1
    || !Number.isSafeInteger(operation.total_price_minor) || operation.total_price_minor < 1
    || !validItem(operation.item) || operation.item.location.kind !== 'account'
    || operation.item.owner_account_id !== operation.account_id
    || operation.item.instance_id !== operation.instance_id
    || operation.item.definition_id !== operation.definition_id || operation.item.quantity !== operation.quantity
    || operation.created_at !== operation.item.updated_at) return false;
  const { payload_digest, item, status, code, created_at, ...payload } = operation;
  return digest(canonical(payload)) === payload_digest;
}

export function createLocalSqliteStore(filename, { busyTimeoutMs = 1000, shared } = {}) {
  if (typeof filename !== 'string' || !filename.trim()
    || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('filename must name a persistent local SQLite file');
  }
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
    throw new TypeError('invalid SQLite busy timeout');
  }

  const db = shared?.database ?? new DatabaseSync(filename, { allowExtension: false });
  let closed = false;
  let active = false;
  const all = (sql, ...args) => db.prepare(sql).all(...args);
  const one = (sql, ...args) => db.prepare(sql).get(...args);
  const run = (sql, ...args) => db.prepare(sql).run(...args);
  const ensureOpen = () => { if (closed) throw new Error('local inventory store is closed'); };
  const rollback = () => {
    try { db.exec('ROLLBACK'); }
    catch {
      closed = true;
      try { db.close(); } catch {}
    }
  };

  function checkSchema(expectedVersion = VERSION) {
    const applicationId = shared ? APPLICATION_ID : one('PRAGMA application_id').application_id;
    const version = shared ? shared.version('inventory') : one('PRAGMA user_version').user_version;
    const objects = all(`SELECT type, name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'
      ${shared ? "AND name LIKE 'inventory_%'" : ''} ORDER BY type, name`);
    const schema = expectedVersion === 1 ? BASE_TABLES
      : expectedVersion === 2 ? [...BASE_TABLES, ...V2_MARKETPLACE_TABLES] : TABLES;
    const expected = schema.map((sql) => {
      const match = /^CREATE (TABLE|INDEX|TRIGGER) ([A-Za-z0-9_]+)/i.exec(sql);
      return { type: match[1].toLowerCase(), name: match[2].toLowerCase(), sql: normalizeSql(sql) };
    }).sort((a, b) => a.type.localeCompare(b.type) || a.name.localeCompare(b.name));
    if (applicationId !== APPLICATION_ID || version !== expectedVersion || objects.length !== expected.length
      || objects.some((object, index) => object.type !== expected[index].type
        || object.name !== expected[index].name || normalizeSql(object.sql ?? '') !== expected[index].sql)) corrupt();
  }

  function validate(expectedVersion = VERSION) {
    checkSchema(expectedVersion);
    const integrity = all('PRAGMA integrity_check');
    if (integrity.length !== 1 || integrity[0].integrity_check !== 'ok') corrupt();

    const operations = new Map();
    const orderedOperations = [];
    for (const row of all('SELECT idempotency_key, operation_id, payload_digest, operation_type, account_id, instance_id, status, code, record FROM inventory_operations ORDER BY rowid')) {
      const operation = JSON.parse(row.record);
      if (!validOperation(operation) || row.idempotency_key !== operation.idempotency_key
        || row.operation_id !== operation.operation_id || row.payload_digest !== operation.payload_digest
        || row.operation_type !== operation.operation_type || row.account_id !== operation.account_id
        || row.instance_id !== operation.instance_id || row.status !== operation.status
        || row.code !== operation.code || operations.has(operation.operation_id)) corrupt();
      operations.set(operation.operation_id, operation);
      orderedOperations.push(operation);
    }
    const marketplaceOperations = new Map();
    const deliveries = new Map();
    if (expectedVersion >= 3) {
      for (const row of all('SELECT * FROM inventory_marketplace_deliveries')) {
        const operation = decode(row);
        if (!validDelivery(operation) || row.operation_id !== operation.operation_id
          || row.idempotency_key !== operation.idempotency_key || row.listing_id !== operation.listing_id
          || row.settlement_id !== operation.settlement_id || operations.has(operation.operation_id)) corrupt();
        deliveries.set(operation.operation_id, operation);
      }
    }
    if (expectedVersion >= 2) {
      for (const row of all(`SELECT operation_id, idempotency_key, payload_digest, operation_type, status,
        listing_id, owner_account_id, instance_id, custody_id, record
        FROM inventory_marketplace_operations ORDER BY rowid`)) {
        const operation = JSON.parse(row.record);
        if (!validMarketplaceOperation(operation) || row.operation_id !== operation.operation_id
          || row.idempotency_key !== operation.idempotency_key || row.payload_digest !== operation.payload_digest
          || row.operation_type !== operation.operation_type || row.status !== operation.status
          || row.listing_id !== operation.listing_id || row.owner_account_id !== operation.account_id
          || row.instance_id !== operation.instance_id || row.custody_id !== operation.custody_id
          || operations.has(operation.operation_id) || deliveries.has(operation.operation_id)
          || marketplaceOperations.has(operation.operation_id)) corrupt();
        marketplaceOperations.set(operation.operation_id, operation);
      }
    }

    let previousHash = 'GENESIS';
    let sequence = 0;
    const audited = new Set();
    const latestItems = new Map();
    for (const row of all('SELECT sequence, record FROM inventory_audit ORDER BY sequence')) {
      const entry = JSON.parse(row.record);
      const { hash, ...body } = entry;
      const auditFields = [
        'event', 'operation_id', 'idempotency_key', 'payload_digest', 'account_id',
        'instance_id', 'status', 'code', 'revision', 'at', 'sequence', 'prev_hash',
      ].sort();
      if (row.sequence !== ++sequence || body.sequence !== sequence || body.prev_hash !== previousHash
        || Object.keys(body).sort().join('|') !== auditFields.join('|')
        || Object.keys(entry).sort().join('|') !== [...auditFields, 'hash'].sort().join('|')
        || !validId(body.operation_id) || !validId(body.idempotency_key)
        || !validHash(body.payload_digest) || typeof body.event !== 'string'
        || ![
          'ITEM_ADMITTED', 'ITEM_ADMISSION_REJECTED', 'CUSTODY_LOCATION_RECORDED',
          'CUSTODY_TRANSITION_REJECTED', 'MARKETPLACE_CUSTODY_RESERVED',
          'MARKETPLACE_CUSTODY_RESERVATION_REJECTED', 'MARKETPLACE_CUSTODY_RELEASED',
          'MARKETPLACE_CUSTODY_RELEASE_REJECTED',
          'MARKETPLACE_ITEM_DELIVERED',
        ].includes(body.event)
        || !validId(body.account_id)
        || !(validId(body.instance_id)
          || (body.instance_id === null && body.event === 'MARKETPLACE_CUSTODY_RELEASE_REJECTED'))
        || !['ACCEPTED', 'COMMITTED', 'REJECTED'].includes(body.status)
        || (body.code !== null && typeof body.code !== 'string')
        || (body.revision !== null && (!Number.isSafeInteger(body.revision) || body.revision < 1))
        || typeof body.at !== 'string' || !Number.isFinite(Date.parse(body.at))
        || new Date(body.at).toISOString() !== body.at || !validHash(hash)
        || digest(canonical(body)) !== hash || audited.has(body.operation_id)) corrupt();
      const operation = operations.get(body.operation_id) ?? marketplaceOperations.get(body.operation_id)
        ?? deliveries.get(body.operation_id);
      if (!operation || operation.idempotency_key !== body.idempotency_key
        || operation.payload_digest !== body.payload_digest
        || (operation.account_id ?? operation.owner_account_id) !== body.account_id
        || operation.instance_id !== body.instance_id || operation.status !== body.status
        || operation.code !== body.code || operation.created_at !== body.at
        || (((operation.result?.item ?? operation.item)?.revision ?? null) !== body.revision)) corrupt();
      if (deliveries.has(body.operation_id)) {
        if (body.event !== 'MARKETPLACE_ITEM_DELIVERED') corrupt();
      } else if (marketplaceOperations.has(body.operation_id)) {
        const isReserve = operation.operation_type === 'MARKETPLACE_RESERVE';
        const expectedEvent = operation.status === 'COMMITTED'
          ? (isReserve ? 'MARKETPLACE_CUSTODY_RESERVED' : 'MARKETPLACE_CUSTODY_RELEASED')
          : (isReserve ? 'MARKETPLACE_CUSTODY_RESERVATION_REJECTED' : 'MARKETPLACE_CUSTODY_RELEASE_REJECTED');
        if (body.event !== expectedEvent) corrupt();
      } else if (operation.operation_type === 'ADMIT_ITEM'
        ? body.event !== (operation.status === 'ACCEPTED' ? 'ITEM_ADMITTED' : 'ITEM_ADMISSION_REJECTED')
        : body.event !== (operation.status === 'ACCEPTED' ? 'CUSTODY_LOCATION_RECORDED' : 'CUSTODY_TRANSITION_REJECTED')) corrupt();

      const committed = marketplaceOperations.has(body.operation_id) || deliveries.has(body.operation_id)
        ? operation.status === 'COMMITTED' : operation.status === 'ACCEPTED';
      if (committed) {
        const item = operation.result?.item ?? operation.item;
        if (!item) corrupt();
        if (operation.operation_type === 'ADMIT_ITEM') {
          if (item.revision !== 1 || item.location.kind !== 'account'
            || item.admission_operation_id !== operation.operation_id || latestItems.has(item.instance_id)) corrupt();
        } else if (operation.operation_type === 'RECORD_CUSTODY_TRANSITION') {
          const previous = latestItems.get(item.instance_id);
          if (!previous || item.revision !== previous.revision + 1
            || item.owner_account_id !== previous.owner_account_id
            || item.definition_id !== previous.definition_id || item.quantity !== previous.quantity
            || item.source_digest !== previous.source_digest
            || item.admission_operation_id !== previous.admission_operation_id
            || item.location.kind === previous.location.kind
            || same(item.location, previous.location)) corrupt();
        } else if (deliveries.has(body.operation_id)) {
          const previous = latestItems.get(item.instance_id);
          if (!previous || item.revision !== previous.revision + 1
            || previous.owner_account_id !== operation.seller_account_id
            || item.owner_account_id !== operation.account_id
            || item.definition_id !== previous.definition_id || item.quantity !== previous.quantity
            || item.source_digest !== previous.source_digest
            || item.admission_operation_id !== previous.admission_operation_id
            || previous.location.kind !== 'custody' || previous.location.purpose !== 'marketplace'
            || previous.location.custody_id !== operation.custody_id || item.location.kind !== 'account') corrupt();
        } else {
          const previous = latestItems.get(item.instance_id);
          if (!previous || item.revision !== previous.revision + 1
            || item.owner_account_id !== previous.owner_account_id
            || item.definition_id !== previous.definition_id || item.quantity !== previous.quantity
            || item.source_digest !== previous.source_digest
            || item.admission_operation_id !== previous.admission_operation_id) corrupt();
          if (operation.operation_type === 'MARKETPLACE_RESERVE') {
            if (previous.location.kind !== 'account' || item.location.kind !== 'custody'
              || item.location.custody_id !== operation.custody_id
              || item.location.purpose !== 'marketplace') corrupt();
          } else if (previous.location.kind !== 'custody'
            || previous.location.purpose !== 'marketplace' || previous.location.custody_id !== operation.custody_id
            || item.location.kind !== 'account') corrupt();
        }
        latestItems.set(item.instance_id, item);
      } else if (marketplaceOperations.has(body.operation_id)
        ? operation.item !== null
        : operation.operation_type === 'ADMIT_ITEM' && operation.result.item !== null) {
        corrupt();
      }
      audited.add(body.operation_id);
      previousHash = hash;
    }
    if (audited.size !== operations.size + marketplaceOperations.size + deliveries.size) corrupt();

    const storedItems = all('SELECT instance_id, owner_account_id, location_kind, custody_id, record FROM inventory_items ORDER BY instance_id');
    if (storedItems.length !== latestItems.size) corrupt();
    for (const row of storedItems) {
      const item = JSON.parse(row.record);
      const latest = latestItems.get(row.instance_id);
      if (!validItem(item) || !latest || !same(item, latest)
        || row.owner_account_id !== item.owner_account_id || row.location_kind !== item.location.kind
        || row.custody_id !== (item.location.kind === 'custody' ? item.location.custody_id : null)) corrupt();
    }
    for (const operation of orderedOperations) {
      if (operation.operation_type === 'RECORD_CUSTODY_TRANSITION' && operation.status === 'REJECTED'
        && operation.result.item && latestItems.get(operation.instance_id)?.revision < operation.result.item.revision) corrupt();
    }
    if (expectedVersion >= 2) {
      const reservations = new Map();
      for (const row of all('SELECT listing_id, custody_id, reserve_operation_id, reserve_idempotency_key, owner_account_id, instance_id, state, release_operation_id, release_idempotency_key, record FROM inventory_marketplace_reservations ORDER BY rowid')) {
        const reservation = JSON.parse(row.record);
        if (!validMarketplaceReservation(reservation)
          || row.listing_id !== reservation.listing_id || row.custody_id !== reservation.custody_id
          || row.reserve_operation_id !== reservation.reserve_operation_id
          || row.reserve_idempotency_key !== reservation.reserve_idempotency_key
          || row.owner_account_id !== reservation.owner_account_id || row.instance_id !== reservation.instance_id
          || row.state !== reservation.state || row.release_operation_id !== reservation.release_operation_id
          || row.release_idempotency_key !== reservation.release_idempotency_key
          || reservations.has(reservation.listing_id)) corrupt();
        const reserve = marketplaceOperations.get(reservation.reserve_operation_id);
        if (!reserve || reserve.operation_type !== 'MARKETPLACE_RESERVE' || reserve.status !== 'COMMITTED'
          || reserve.listing_id !== reservation.listing_id || reserve.custody_id !== reservation.custody_id
          || reserve.account_id !== reservation.owner_account_id || reserve.instance_id !== reservation.instance_id
          || reserve.definition_id !== reservation.definition_id
          || reserve.ownership_revision !== reservation.ownership_revision || reserve.quantity !== reservation.quantity
          || reserve.idempotency_key !== reservation.reserve_idempotency_key) corrupt();
        const item = latestItems.get(reservation.instance_id);
        if (!item) corrupt();
        if (reservation.state === 'HELD') {
          if (item.owner_account_id !== reservation.owner_account_id
            || item.location.kind !== 'custody' || item.location.purpose !== 'marketplace'
            || item.location.custody_id !== reservation.custody_id) corrupt();
        } else if (reservation.state === 'DELIVERED') {
          const delivery = deliveries.get(reservation.release_operation_id);
          if (!delivery || delivery.listing_id !== reservation.listing_id
            || delivery.custody_id !== reservation.custody_id || delivery.seller_account_id !== reservation.owner_account_id
            || delivery.instance_id !== reservation.instance_id || delivery.quantity !== reservation.quantity
            || delivery.idempotency_key !== reservation.release_idempotency_key) corrupt();
        } else {
          const release = marketplaceOperations.get(reservation.release_operation_id);
          if (!release || release.operation_type !== 'MARKETPLACE_RELEASE' || release.status !== 'COMMITTED'
            || release.listing_id !== reservation.listing_id || release.custody_id !== reservation.custody_id
            || release.account_id !== reservation.owner_account_id || release.instance_id !== reservation.instance_id
            || release.idempotency_key !== reservation.release_idempotency_key
            || release.item?.location.kind !== 'account') corrupt();
        }
        reservations.set(reservation.listing_id, reservation);
      }
      for (const operation of marketplaceOperations.values()) {
        const reservation = reservations.get(operation.listing_id);
        if (operation.operation_type === 'MARKETPLACE_RESERVE' && operation.status === 'COMMITTED'
          && (!reservation || reservation.reserve_operation_id !== operation.operation_id)) corrupt();
        if (operation.operation_type === 'MARKETPLACE_RELEASE' && operation.status === 'COMMITTED'
          && (!reservation || reservation.release_operation_id !== operation.operation_id)) corrupt();
      }
      for (const delivery of deliveries.values()) {
        const reservation = reservations.get(delivery.listing_id);
        if (!reservation || reservation.state !== 'DELIVERED'
          || reservation.release_operation_id !== delivery.operation_id) corrupt();
      }
    }
  }

  function view(writable, valid = () => true) {
    const check = () => {
      ensureOpen();
      if (!valid()) throw new Error('transaction view expired');
    };
    const read = (fn) => (...args) => { check(); return fn(...args); };
    const write = (fn) => read((...args) => {
      if (!writable) throw new Error('read-only store view');
      return fn(...args);
    });
    const getItem = (instanceId) => decode(one('SELECT record FROM inventory_items WHERE instance_id = ?', instanceId));
    const getOperation = (key) => decode(one('SELECT record FROM inventory_operations WHERE idempotency_key = ?', key));
    const getMarketplaceOperation = (key) =>
      decode(one('SELECT record FROM inventory_marketplace_operations WHERE idempotency_key = ?', key));
    const getMarketplaceCustodyByListing = (listingId) =>
      decode(one('SELECT record FROM inventory_marketplace_reservations WHERE listing_id = ?', listingId));
    const getMarketplaceCustodyById = (custodyId) =>
      decode(one('SELECT record FROM inventory_marketplace_reservations WHERE custody_id = ?', custodyId));
    return {
      getMarketplaceDelivery: read((id) =>
        decode(one('SELECT record FROM inventory_marketplace_deliveries WHERE operation_id = ?', id))),
      listMarketplaceDeliveries: read(() =>
        all('SELECT record FROM inventory_marketplace_deliveries ORDER BY rowid').map(decode)),
      deliverMarketplaceItem: write((operation) => {
        if (!shared?.saleActive(operation) || !validDelivery(operation)) throw new Error('shared authenticated sale transaction required');
        const old = getItem(operation.instance_id);
        const reservation = getMarketplaceCustodyByListing(operation.listing_id);
        const item = operation.item;
        if (!old || !reservation || reservation.state !== 'HELD'
          || reservation.owner_account_id !== operation.seller_account_id
          || reservation.instance_id !== item.instance_id || reservation.definition_id !== item.definition_id
          || reservation.quantity !== item.quantity || reservation.custody_id !== operation.custody_id
          || old.owner_account_id !== operation.seller_account_id
          || old.location.kind !== 'custody' || old.location.purpose !== 'marketplace'
          || old.location.custody_id !== operation.custody_id || item.revision !== old.revision + 1
          || item.source_digest !== old.source_digest || item.admission_operation_id !== old.admission_operation_id
          || item.definition_id !== old.definition_id || item.quantity !== old.quantity) corrupt();
        run('INSERT INTO inventory_marketplace_deliveries VALUES (?, ?, ?, ?, ?)',
          operation.operation_id, operation.idempotency_key, operation.listing_id, operation.settlement_id, encode(operation));
        run(`UPDATE inventory_items SET owner_account_id = ?, location_kind = 'account', custody_id = NULL,
          record = ? WHERE instance_id = ? AND owner_account_id = ? AND custody_id = ?`,
        item.owner_account_id, encode(item), item.instance_id, old.owner_account_id, operation.custody_id);
        const delivered = { ...reservation, state: 'DELIVERED', release_operation_id: operation.operation_id,
          release_idempotency_key: operation.idempotency_key, updated_at: operation.created_at };
        run(`UPDATE inventory_marketplace_reservations SET state = 'DELIVERED',
          release_operation_id = ?, release_idempotency_key = ?, record = ? WHERE listing_id = ? AND state = 'HELD'`,
        operation.operation_id, operation.idempotency_key, encode(delivered), operation.listing_id);
        const last = one('SELECT sequence, record FROM inventory_audit ORDER BY sequence DESC LIMIT 1');
        const body = { event: 'MARKETPLACE_ITEM_DELIVERED', operation_id: operation.operation_id,
          idempotency_key: operation.idempotency_key, payload_digest: operation.payload_digest,
          account_id: operation.account_id, instance_id: operation.instance_id, status: 'COMMITTED',
          code: null, revision: item.revision, at: operation.created_at,
          sequence: (last?.sequence ?? 0) + 1, prev_hash: last ? decode(last).hash : 'GENESIS' };
        run('INSERT INTO inventory_audit VALUES (?, ?)', body.sequence, encode({ ...body, hash: digest(canonical(body)) }));
      }),
      getItem: read(getItem),
      listItems: read((accountId) =>
        all('SELECT record FROM inventory_items WHERE owner_account_id = ? ORDER BY instance_id', accountId).map(decode)),
      getOperation: read(getOperation),
      listOperations: read(() => all('SELECT record FROM inventory_operations ORDER BY rowid').map(decode)),
      listAudit: read(() => all('SELECT record FROM inventory_audit ORDER BY sequence').map(decode)),
      getMarketplaceOperation: read(getMarketplaceOperation),
      getMarketplaceOperationById: read((operationId) =>
        decode(one('SELECT record FROM inventory_marketplace_operations WHERE operation_id = ?', operationId))),
      listMarketplaceOperations: read(() =>
        all('SELECT record FROM inventory_marketplace_operations ORDER BY rowid').map(decode)),
      getMarketplaceCustodyByListing: read(getMarketplaceCustodyByListing),
      getMarketplaceCustodyById: read(getMarketplaceCustodyById),
      putItem: write((item) => {
        if (!validItem(item)) corrupt();
        const old = getItem(item.instance_id);
        if (!old) {
          if (item.revision !== 1 || item.location.kind !== 'account'
            || !validId(item.admission_operation_id)) corrupt();
          run(`INSERT INTO inventory_items(instance_id, owner_account_id, location_kind, custody_id, record)
            VALUES (?, ?, ?, ?, ?)`,
          item.instance_id, item.owner_account_id, item.location.kind,
          item.location.kind === 'custody' ? item.location.custody_id : null, encode(item));
          return;
        }
        if (item.revision !== old.revision + 1 || item.owner_account_id !== old.owner_account_id
          || item.definition_id !== old.definition_id || item.quantity !== old.quantity
          || item.source_digest !== old.source_digest
          || item.admission_operation_id !== old.admission_operation_id
          || same(item.location, old.location)) corrupt();
        run(`UPDATE inventory_items SET location_kind = ?, custody_id = ?, record = ?
          WHERE instance_id = ? AND owner_account_id = ? AND location_kind = ?`,
        item.location.kind, item.location.kind === 'custody' ? item.location.custody_id : null,
        encode(item), item.instance_id, old.owner_account_id, old.location.kind);
      }),
      putOperation: write((operation) => {
        if (!validOperation(operation)) corrupt();
        run(`INSERT INTO inventory_operations(
          idempotency_key, operation_id, payload_digest, operation_type, account_id,
          instance_id, status, code, record
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`,
        operation.idempotency_key, operation.operation_id, operation.payload_digest,
        operation.operation_type, operation.account_id, operation.instance_id,
        operation.status, operation.code, encode(operation));
      }),
      putMarketplaceCustody: write((reservation) => {
        if (!validMarketplaceReservation(reservation)) corrupt();
        const old = getMarketplaceCustodyByListing(reservation.listing_id);
        if (!old) {
          if (reservation.state !== 'HELD' || reservation.release_operation_id !== null
            || reservation.release_idempotency_key !== null) corrupt();
          run(`INSERT INTO inventory_marketplace_reservations(
            listing_id, custody_id, reserve_operation_id, reserve_idempotency_key,
            owner_account_id, instance_id, state, release_operation_id, release_idempotency_key, record
          ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
          reservation.listing_id, reservation.custody_id, reservation.reserve_operation_id,
          reservation.reserve_idempotency_key, reservation.owner_account_id, reservation.instance_id,
          reservation.state, reservation.release_operation_id, reservation.release_idempotency_key,
          encode(reservation));
          return;
        }
        const immutableFields = [
          'listing_id', 'custody_id', 'reserve_operation_id', 'reserve_idempotency_key',
          'owner_account_id', 'instance_id', 'definition_id', 'ownership_revision', 'quantity', 'created_at',
        ];
        if (old.state !== 'HELD' || reservation.state !== 'RELEASED'
          || immutableFields.some((field) => old[field] !== reservation[field])
          || !validId(reservation.release_operation_id) || !validId(reservation.release_idempotency_key)) corrupt();
        run(`UPDATE inventory_marketplace_reservations SET state = ?, release_operation_id = ?,
          release_idempotency_key = ?, record = ? WHERE listing_id = ? AND state = 'HELD'`,
        reservation.state, reservation.release_operation_id, reservation.release_idempotency_key,
        encode(reservation), reservation.listing_id);
      }),
      putMarketplaceOperation: write((operation) => {
        if (!validMarketplaceOperation(operation)) corrupt();
        run(`INSERT INTO inventory_marketplace_operations(
          operation_id, idempotency_key, payload_digest, operation_type, status,
          listing_id, owner_account_id, instance_id, custody_id, record
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`,
        operation.operation_id, operation.idempotency_key, operation.payload_digest,
        operation.operation_type, operation.status, operation.listing_id,
        operation.account_id, operation.instance_id, operation.custody_id, encode(operation));
      }),
      appendAudit: write((entry) => {
        const last = one('SELECT sequence, record FROM inventory_audit ORDER BY sequence DESC LIMIT 1');
        const previous = last ? JSON.parse(last.record).hash : 'GENESIS';
        const body = { ...entry, sequence: (last?.sequence ?? 0) + 1, prev_hash: previous };
        run('INSERT INTO inventory_audit(sequence, record) VALUES (?, ?)',
          body.sequence, encode({ ...body, hash: digest(canonical(body)) }));
      }),
    };
  }

  if (shared) {
    shared.register('inventory', validate);
  } else try {
    db.exec(`PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = ${busyTimeoutMs}; BEGIN IMMEDIATE`);
    const version = one('PRAGMA user_version').user_version;
    if (version === 0) {
      if (all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").length) corrupt();
      for (const statement of TABLES) db.exec(statement);
      db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
    } else if (version === 1 || version === 2) {
      validate(version);
      if (version === 1) {
        for (const statement of MARKETPLACE_TABLES) db.exec(statement);
      } else {
        const reservations = all('SELECT * FROM inventory_marketplace_reservations');
        for (const statement of V2_MARKETPLACE_TABLES.filter((sql) => /^CREATE TRIGGER inventory_marketplace_reservation_/.test(sql))) {
          db.exec(`DROP TRIGGER ${/^CREATE TRIGGER (\w+)/.exec(statement)[1]}`);
        }
        db.exec('DROP INDEX inventory_marketplace_by_instance; DROP TABLE inventory_marketplace_reservations');
        for (const statement of MARKETPLACE_TABLES.filter((sql) =>
          /^CREATE TABLE inventory_marketplace_reservations|^CREATE INDEX inventory_marketplace_by_instance|^CREATE TRIGGER inventory_marketplace_reservation_/.test(sql))) db.exec(statement);
        for (const row of reservations) run('INSERT INTO inventory_marketplace_reservations VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)',
          row.listing_id, row.custody_id, row.reserve_operation_id, row.reserve_idempotency_key,
          row.owner_account_id, row.instance_id, 'HELD', null, null,
          encode({ ...decode(row), state: 'HELD', release_operation_id: null, release_idempotency_key: null }));
        for (const row of reservations.filter((row) => row.state === 'RELEASED')) run(
          `UPDATE inventory_marketplace_reservations SET state = ?, release_operation_id = ?, release_idempotency_key = ?, record = ? WHERE listing_id = ?`,
          row.state, row.release_operation_id, row.release_idempotency_key, row.record, row.listing_id);
      }
      for (const statement of DELIVERY_TABLES) db.exec(statement);
      db.exec(`PRAGMA user_version = ${VERSION}`);
    }
    validate();
    db.exec('COMMIT');
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch {}
    db.close();
    throw error;
  }

  return {
    transaction(callback) {
      ensureOpen();
      if (shared) return shared.transaction(() => {
        let live = true;
        try { return shared.synchronous(callback, view(true, () => live)); }
        finally { live = false; }
      });
      if (active) throw new Error('nested inventory transactions are unsupported');
      if (typeof callback !== 'function') throw new TypeError('transaction callback is required');
      active = true;
      let valid = true;
      try {
        db.exec('BEGIN IMMEDIATE');
        const result = callback(view(true, () => valid));
        if (result && typeof result.then === 'function') throw new TypeError('inventory transaction callback must be synchronous');
        validate();
        db.exec('COMMIT');
        return result;
      } catch (error) {
        rollback();
        throw error;
      } finally {
        valid = false;
        active = false;
      }
    },
    read() {
      ensureOpen();
      if (!shared) checkSchema();
      return view(false);
    },
    close() {
      if (closed) return;
      if (active) throw new Error('cannot close inventory store during a transaction');
      if (!shared) db.close();
      closed = true;
    },
  };
}

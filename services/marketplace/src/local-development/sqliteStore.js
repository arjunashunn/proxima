import { DatabaseSync } from 'node:sqlite';
import { createHash } from 'node:crypto';

const APPLICATION_ID = 1297040460;
const VERSION = 2;
const SWEEP_CURSOR_TABLE = `CREATE TABLE marketplace_expiry_sweep_cursors (
  authority_id TEXT PRIMARY KEY,
  cursor_listing_id TEXT NOT NULL,
  updated_at TEXT NOT NULL
) STRICT`;
const TABLES = [
  `CREATE TABLE marketplace_listings (
    listing_id TEXT PRIMARY KEY,
    state TEXT NOT NULL CHECK(state IN (
      'PENDING_CUSTODY', 'ACTIVE', 'PURCHASE_PENDING', 'PENDING_CANCELLATION',
      'PENDING_EXPIRY', 'SOLD', 'CANCELLED', 'EXPIRED'
    )),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.listing_id') IS listing_id),
    CHECK(json_extract(record, '$.state') IS state)
  ) STRICT`,
  `CREATE TABLE marketplace_operations (
    idempotency_key TEXT PRIMARY KEY,
    operation_id TEXT NOT NULL UNIQUE,
    payload_digest TEXT NOT NULL CHECK(length(payload_digest) = 64 AND payload_digest NOT GLOB '*[^a-f0-9]*'),
    operation_type TEXT NOT NULL CHECK(operation_type IN ('LISTING_CREATE', 'LISTING_CANCEL', 'LISTING_EXPIRE', 'PURCHASE')),
    status TEXT NOT NULL CHECK(status IN (
      'PENDING_CUSTODY', 'ACTIVE', 'PENDING_SETTLEMENT', 'COMMITTED', 'REJECTED',
      'PENDING_CANCELLATION', 'CANCELLED', 'PENDING_EXPIRY', 'EXPIRED'
    )),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.payload_digest') IS payload_digest),
    CHECK(json_extract(record, '$.operation_type') IS operation_type),
    CHECK(json_extract(record, '$.status') IS status)
  ) STRICT`,
  `CREATE TABLE marketplace_audit (
    sequence INTEGER PRIMARY KEY CHECK(sequence > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.sequence') IS sequence)
  ) STRICT`,
  SWEEP_CURSOR_TABLE,
  `CREATE INDEX marketplace_listing_state ON marketplace_listings(state, listing_id)`,
  `CREATE TRIGGER marketplace_audit_no_update BEFORE UPDATE ON marketplace_audit BEGIN SELECT RAISE(ABORT, 'marketplace audit is append-only'); END`,
  `CREATE TRIGGER marketplace_audit_no_delete BEFORE DELETE ON marketplace_audit BEGIN SELECT RAISE(ABORT, 'marketplace audit is append-only'); END`,
];
export const LOCAL_MARKETPLACE_SCHEMA = Object.freeze({ version: VERSION, statements: Object.freeze(TABLES) });

const normalizeSql = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const expectedObjects = (statements) => statements.map((sql) => {
  const match = /^CREATE (TABLE|INDEX|TRIGGER) ([A-Za-z0-9_]+)/i.exec(sql);
  return { type: match[1].toLowerCase(), name: match[2].toLowerCase(), sql: normalizeSql(sql) };
}).sort((a, b) => a.type.localeCompare(b.type) || a.name.localeCompare(b.name));
const encode = (value) => JSON.stringify(value);
const digest = (value) => createHash('sha256').update(value).digest('hex');
const sha256Canonical = (value) => digest(canonical(value));
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value !== null && typeof value === 'object') {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const decode = (row) => row === undefined ? undefined : JSON.parse(row.record);
const corrupt = () => { throw new Error('invalid or corrupt local marketplace store'); };
const validId = (value) => typeof value === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(value);

const OPERATION_TRANSITIONS = {
  PENDING_CUSTODY: ['ACTIVE'],
  PENDING_SETTLEMENT: ['COMMITTED', 'REJECTED'],
  PENDING_CANCELLATION: ['CANCELLED'],
  PENDING_EXPIRY: ['EXPIRED'],
  ACTIVE: [],
  COMMITTED: [],
  REJECTED: [],
  CANCELLED: [],
  EXPIRED: [],
};
const LISTING_TRANSITIONS = {
  PENDING_CUSTODY: ['ACTIVE'],
  ACTIVE: ['PURCHASE_PENDING', 'PENDING_CANCELLATION', 'PENDING_EXPIRY'],
  PURCHASE_PENDING: ['SOLD', 'ACTIVE'],
  PENDING_CANCELLATION: ['CANCELLED'],
  PENDING_EXPIRY: ['EXPIRED'],
  SOLD: [],
  CANCELLED: [],
  EXPIRED: [],
};

function assertRecord(record) {
  const fields = [
    'schema_version', 'operation_id', 'idempotency_key', 'payload_digest', 'operation_type',
    'authority_id', 'payload', 'listing_id', 'status', 'code', 'detail', 'created_at', 'updated_at',
  ].sort();
  if (!record || record.schema_version !== '1' || !validId(record.operation_id)
    || !validId(record.idempotency_key) || !validId(record.authority_id)
    || !validId(record.listing_id) || !/^[a-f0-9]{64}$/.test(record.payload_digest)
    || !Object.hasOwn(OPERATION_TRANSITIONS, record.status) || !record.payload
    || !['LISTING_CREATE', 'LISTING_CANCEL', 'LISTING_EXPIRE', 'PURCHASE'].includes(record.operation_type)
    || canonical(Object.keys(record).sort()) !== canonical(fields)
    || (record.operation_type === 'LISTING_CREATE' && !['PENDING_CUSTODY', 'ACTIVE'].includes(record.status))
    || (record.operation_type === 'LISTING_CANCEL' && !['PENDING_CANCELLATION', 'CANCELLED'].includes(record.status))
    || (record.operation_type === 'LISTING_EXPIRE' && !['PENDING_EXPIRY', 'EXPIRED'].includes(record.status))
    || (record.operation_type === 'PURCHASE' && !['PENDING_SETTLEMENT', 'COMMITTED', 'REJECTED'].includes(record.status))
    || !record.detail || typeof record.detail !== 'object' || Array.isArray(record.detail)
    || (record.code !== null && typeof record.code !== 'string')
    || sha256Canonical(record.payload) !== record.payload_digest
    || (record.payload.authority_id ?? record.payload.buyer_account_id) !== record.authority_id
    || typeof record.created_at !== 'string' || !Number.isFinite(Date.parse(record.created_at))
    || new Date(record.created_at).toISOString() !== record.created_at
    || typeof record.updated_at !== 'string' || !Number.isFinite(Date.parse(record.updated_at))
    || new Date(record.updated_at).toISOString() !== record.updated_at) corrupt();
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
  const ensureOpen = () => { if (closed) throw new Error('local marketplace store is closed'); };
  const rollback = () => {
    try { db.exec('ROLLBACK'); }
    catch {
      closed = true;
      try { db.close(); } catch {}
    }
  };

  function checkSchema() {
    const applicationId = shared ? APPLICATION_ID : one('PRAGMA application_id').application_id;
    const version = shared ? shared.version('marketplace') : one('PRAGMA user_version').user_version;
    const objects = all(`SELECT type, name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'
      ${shared ? "AND name LIKE 'marketplace_%'" : ''} ORDER BY type, name`);
    const expected = expectedObjects(TABLES);
    if (applicationId !== APPLICATION_ID || version !== VERSION || objects.length !== expected.length
      || objects.some((object, index) => object.type !== expected[index].type
        || object.name !== expected[index].name || normalizeSql(object.sql ?? '') !== expected[index].sql)) corrupt();
  }

  function assertListing(row) {
      const listing = JSON.parse(row.record);
      if (!validId(row.listing_id) || listing.schema_version !== '1' || listing.listing_id !== row.listing_id
        || listing.state !== row.state || !Object.hasOwn(LISTING_TRANSITIONS, row.state)
        || !validId(listing.seller_account_id) || !validId(listing.asset?.definition_id)
        || !validId(listing.asset?.instance_id) || !validId(listing.asset?.ownership_revision)
        || !Number.isSafeInteger(listing.quantity) || listing.quantity < 0
        || !validId(listing.currency_id) || !Number.isSafeInteger(listing.unit_price_minor)
        || listing.unit_price_minor < 1 || !Number.isSafeInteger(listing.state_revision)
        || listing.state_revision < 1 || (listing.custody_id !== null && !validId(listing.custody_id))
        || (listing.expires_at !== null && (typeof listing.expires_at !== 'string'
          || !Number.isFinite(Date.parse(listing.expires_at))
          || new Date(listing.expires_at).toISOString() !== listing.expires_at))
        || (listing.state !== 'PENDING_CUSTODY' && !listing.custody_id)
        || (listing.state === 'PENDING_CUSTODY' && listing.custody_id !== null)
        || !Number.isSafeInteger(listing.quantity * listing.unit_price_minor)
        || typeof listing.created_at !== 'string' || !Number.isFinite(Date.parse(listing.created_at))
        || new Date(listing.created_at).toISOString() !== listing.created_at
        || (listing.state === 'SOLD' && listing.quantity < 1)) corrupt();
      return listing;
  }

  function assertOperation(row, listing) {
      const operation = JSON.parse(row.record);
      assertRecord(operation);
      if (row.idempotency_key !== operation.idempotency_key || row.operation_id !== operation.operation_id
        || row.payload_digest !== operation.payload_digest || row.operation_type !== operation.operation_type
        || row.status !== operation.status
        || row.operation_id !== `mkt_${digest(`${operation.operation_type}|${operation.idempotency_key}|${operation.payload_digest}`).slice(0, 40)}`) corrupt();
      if (!listing) corrupt();
      if (operation.operation_type === 'LISTING_CREATE'
        && (operation.payload.asset?.definition_id !== listing.asset.definition_id
          || operation.payload.asset?.instance_id !== listing.asset.instance_id
          || operation.payload.asset?.ownership_revision !== listing.asset.ownership_revision
          || operation.payload.quantity !== listing.quantity
          || operation.payload.currency_id !== listing.currency_id
          || operation.payload.unit_price_minor !== listing.unit_price_minor
          || operation.payload.expires_at !== listing.expires_at
          || operation.payload.authority_id !== listing.seller_account_id
          || listing.listing_id !== `lst_${digest(operation.operation_id).slice(0, 40)}`)) corrupt();
      if (operation.operation_type === 'PURCHASE'
        && (operation.payload.listing_id !== listing.listing_id
          || operation.payload.buyer_account_id !== operation.authority_id)) corrupt();
      if ((operation.operation_type === 'LISTING_CANCEL' || operation.operation_type === 'LISTING_EXPIRE')
        && (operation.payload.listing_id !== listing.listing_id
          || operation.payload.authority_id !== operation.authority_id
          || operation.payload.kind !== (operation.operation_type === 'LISTING_CANCEL' ? 'cancel' : 'expire'))) corrupt();
      return operation;
  }

  function validate() {
    checkSchema();
    const integrity = all('PRAGMA integrity_check');
    if (integrity.length !== 1 || integrity[0].integrity_check !== 'ok') corrupt();

    const listings = new Map();
    for (const row of all('SELECT listing_id, state, record FROM marketplace_listings ORDER BY listing_id')) {
      listings.set(row.listing_id, assertListing(row));
    }
    for (const cursor of all('SELECT authority_id, cursor_listing_id, updated_at FROM marketplace_expiry_sweep_cursors')) {
      if (!validId(cursor.authority_id) || !validId(cursor.cursor_listing_id)
        || !listings.has(cursor.cursor_listing_id) || typeof cursor.updated_at !== 'string'
        || !Number.isFinite(Date.parse(cursor.updated_at))
        || new Date(cursor.updated_at).toISOString() !== cursor.updated_at) corrupt();
    }
    const operationsById = new Map();
    const operationsByKey = new Map();
    for (const row of all('SELECT idempotency_key, operation_id, payload_digest, operation_type, status, record FROM marketplace_operations ORDER BY idempotency_key')) {
      const operation = assertOperation(row, listings.get(JSON.parse(row.record).listing_id));
      operationsById.set(row.operation_id, operation);
      operationsByKey.set(row.idempotency_key, operation);
    }

    let previous = 'GENESIS';
    let sequence = 0;
    const auditedOperations = new Map();
    const listingStates = new Map();
    for (const row of all('SELECT sequence, record FROM marketplace_audit ORDER BY sequence')) {
      const entry = JSON.parse(row.record);
      const { hash, ...body } = entry;
      if (row.sequence !== ++sequence || body.sequence !== sequence || body.previous_hash !== previous
        || !/^[a-f0-9]{64}$/.test(hash) || digest(encode(body)) !== hash) corrupt();
      if (body.operation_id) {
        const operation = operationsById.get(body.operation_id);
        if (!operation || body.operation_type !== operation.operation_type
          || body.listing_id !== operation.listing_id || body.authority_id !== operation.authority_id
          || !Object.hasOwn(OPERATION_TRANSITIONS, body.status)) corrupt();
        const prior = auditedOperations.get(body.operation_id);
        const state = listingStates.get(body.listing_id);
        const advance = (expected, next) => {
          if (!state || state.state !== expected) corrupt();
          state.state = next;
          state.revision++;
        };
        if (operation.operation_type === 'LISTING_CREATE') {
          if (!prior && body.status === 'PENDING_CUSTODY' && body.event === 'MARKETPLACE_LISTING_REQUESTED') {
            if (state) corrupt();
            listingStates.set(body.listing_id, { state: 'PENDING_CUSTODY', revision: 1, custodyId: null });
          } else if (prior === 'PENDING_CUSTODY' && body.status === 'ACTIVE'
            && body.event === 'MARKETPLACE_LISTING_ACTIVATED') {
            if (!validId(operation.detail.custody_id)) corrupt();
            advance('PENDING_CUSTODY', 'ACTIVE');
            state.custodyId = operation.detail.custody_id;
          } else corrupt();
        } else if (operation.operation_type === 'PURCHASE') {
          if (!prior && body.status === 'PENDING_SETTLEMENT' && body.event === 'MARKETPLACE_PURCHASE_REQUESTED') {
            if (!state || operation.payload.state_revision !== state.revision) corrupt();
            advance('ACTIVE', 'PURCHASE_PENDING');
            state.pendingOperation = operation.operation_id;
          } else if (!prior && body.status === 'REJECTED' && body.event === 'MARKETPLACE_PURCHASE_REJECTED') {
            if (!state) corrupt();
          } else if (prior === 'PENDING_SETTLEMENT'
            && ['REJECTED', 'COMMITTED'].includes(body.status)
            && body.event === `MARKETPLACE_PURCHASE_${body.status}`) {
            if (!state || state.pendingOperation !== operation.operation_id) corrupt();
            advance('PURCHASE_PENDING', body.status === 'REJECTED' ? 'ACTIVE' : 'SOLD');
            delete state.pendingOperation;
          } else corrupt();
        } else {
          const expiry = operation.operation_type === 'LISTING_EXPIRE';
          const pending = expiry ? 'PENDING_EXPIRY' : 'PENDING_CANCELLATION';
          const terminal = expiry ? 'EXPIRED' : 'CANCELLED';
          const requested = `MARKETPLACE_LISTING_${expiry ? 'EXPIRE' : 'CANCEL'}_REQUESTED`;
          if (!prior && body.status === pending && body.event === requested) {
            const listing = listings.get(body.listing_id);
            if (!state || operation.payload.state_revision !== state.revision
              || (!expiry && operation.authority_id !== listing.seller_account_id)
              || (expiry && (!listing.expires_at || Date.parse(operation.created_at) < Date.parse(listing.expires_at)))) corrupt();
            advance('ACTIVE', pending);
            state.pendingOperation = operation.operation_id;
          } else if (prior === pending && body.status === terminal
            && body.event === `MARKETPLACE_LISTING_${terminal}`) {
            if (!state || state.pendingOperation !== operation.operation_id) corrupt();
            advance(pending, terminal);
            delete state.pendingOperation;
          } else corrupt();
        }
        auditedOperations.set(body.operation_id, body.status);
      }
      previous = hash;
    }
    if (operationsByKey.size !== operationsById.size
      || auditedOperations.size !== operationsById.size
      || [...operationsById.values()].some((operation) => auditedOperations.get(operation.operation_id) !== operation.status)) {
      corrupt();
    }
    if (listingStates.size !== listings.size) corrupt();
    for (const [id, listing] of listings) {
      const state = listingStates.get(id);
      if (!state || state.state !== listing.state || state.revision !== listing.state_revision
        || state.custodyId !== listing.custody_id) corrupt();
    }
  }

  function view(writable, valid = () => true) {
    const check = () => {
      ensureOpen();
      if (!valid()) throw new Error('marketplace transaction view expired');
    };
    const read = (fn) => (...args) => { check(); return fn(...args); };
    const write = (fn) => read((...args) => {
      if (!writable) throw new Error('read-only marketplace store view');
      return fn(...args);
    });
    const appendAudit = (entry) => {
      const last = one('SELECT sequence, record FROM marketplace_audit ORDER BY sequence DESC LIMIT 1');
      const previous = last ? decode(last).hash : 'GENESIS';
      const body = { sequence: (last ? decode(last).sequence : 0) + 1, ...entry, previous_hash: previous };
      run('INSERT INTO marketplace_audit VALUES (?, ?)', body.sequence, encode({ ...body, hash: digest(encode(body)) }));
    };
    const listingById = (id) => {
      const row = one('SELECT listing_id, state, record FROM marketplace_listings WHERE listing_id = ?', id);
      return decode(row);
    };
    const operationBy = (column, value) => {
      const row = one(`SELECT idempotency_key, operation_id, payload_digest, operation_type, status, record
        FROM marketplace_operations WHERE ${column} = ?`, value);
      return decode(row);
    };
    return {
      getListing: read(listingById),
      listListings: read(() => all('SELECT record FROM marketplace_listings ORDER BY listing_id').map(decode)),
      listListingsPage: read((afterListingId, limit, throughListingId = null) => all(
        `SELECT listing_id, state, record FROM marketplace_listings
         WHERE listing_id > ? AND listing_id <= ? ORDER BY listing_id LIMIT ?`,
        afterListingId ?? '', throughListingId ?? '\uffff', limit,
      ).map(decode)),
      getExpirySweepCursor: read((authorityId) => {
        const cursor = one('SELECT cursor_listing_id, updated_at FROM marketplace_expiry_sweep_cursors WHERE authority_id = ?', authorityId);
        return cursor?.cursor_listing_id ?? null;
      }),
      setExpirySweepCursor: write((authorityId, cursorListingId, updatedAt) => {
        if (!validId(authorityId) || !validId(cursorListingId)
          || !one('SELECT 1 FROM marketplace_listings WHERE listing_id = ?', cursorListingId)
          || typeof updatedAt !== 'string' || !Number.isFinite(Date.parse(updatedAt))
          || new Date(updatedAt).toISOString() !== updatedAt) corrupt();
        run(`INSERT INTO marketplace_expiry_sweep_cursors
          (authority_id, cursor_listing_id, updated_at) VALUES (?, ?, ?)
          ON CONFLICT(authority_id) DO UPDATE SET
            cursor_listing_id = excluded.cursor_listing_id, updated_at = excluded.updated_at`,
        authorityId, cursorListingId, updatedAt);
      }),
      getOperation: read((key) => operationBy('idempotency_key', key)),
      getOperationById: read((id) => operationBy('operation_id', id)),
      putListing: write((listing) => {
        const existing = listingById(listing.listing_id);
        if (existing) {
          const immutableBefore = {
            seller_account_id: existing.seller_account_id, asset: existing.asset, quantity: existing.quantity,
            currency_id: existing.currency_id, unit_price_minor: existing.unit_price_minor,
            expires_at: existing.expires_at, created_at: existing.created_at,
          };
          const immutableAfter = {
            seller_account_id: listing.seller_account_id, asset: listing.asset, quantity: listing.quantity,
            currency_id: listing.currency_id, unit_price_minor: listing.unit_price_minor,
            expires_at: listing.expires_at, created_at: listing.created_at,
          };
          if (canonical(immutableBefore) !== canonical(immutableAfter)
            || !LISTING_TRANSITIONS[existing.state]?.includes(listing.state)
            || listing.state_revision !== existing.state_revision + 1) {
            throw new Error('invalid marketplace listing transition');
          }
          run('UPDATE marketplace_listings SET state = ?, record = ? WHERE listing_id = ?',
            listing.state, encode(listing), listing.listing_id);
        } else {
          if (listing.state !== 'PENDING_CUSTODY' || listing.state_revision !== 1) {
            throw new Error('marketplace listing must begin pending custody');
          }
          run('INSERT INTO marketplace_listings VALUES (?, ?, ?)', listing.listing_id, listing.state, encode(listing));
        }
      }),
      putOperation: write((operation) => {
        assertRecord(operation);
        const existing = operationBy('idempotency_key', operation.idempotency_key);
        if (existing) {
          if (existing.operation_id !== operation.operation_id || existing.payload_digest !== operation.payload_digest
            || existing.operation_type !== operation.operation_type || existing.authority_id !== operation.authority_id
            || !OPERATION_TRANSITIONS[existing.status]?.includes(operation.status)) {
            throw new Error('invalid marketplace operation transition');
          }
          run(`UPDATE marketplace_operations SET status = ?, record = ? WHERE idempotency_key = ?`,
            operation.status, encode(operation), operation.idempotency_key);
        } else {
          run('INSERT INTO marketplace_operations VALUES (?, ?, ?, ?, ?, ?)',
            operation.idempotency_key, operation.operation_id, operation.payload_digest,
            operation.operation_type, operation.status, encode(operation));
        }
      }),
      appendAudit: write(appendAudit),
      listAudit: read(() => all('SELECT record FROM marketplace_audit ORDER BY sequence').map(decode)),
    };
  }

  function transaction(callback, writeTransaction = true) {
    ensureOpen();
    if (shared) return shared.transaction(() => {
      let live = true;
      try { return shared.synchronous(callback, view(writeTransaction, () => live)); }
      finally { live = false; }
    }, writeTransaction);
    if (active) throw new Error('nested marketplace transactions are not supported');
    if (typeof callback !== 'function' || callback.constructor?.name === 'AsyncFunction') {
      throw new TypeError('marketplace transaction callback must be synchronous');
    }
    active = true;
    let begun = false;
    let live = true;
    try {
      db.exec(writeTransaction ? 'BEGIN IMMEDIATE' : 'BEGIN');
      begun = true;
      validate();
      const result = callback(view(writeTransaction, () => live));
      live = false;
      if (result && typeof result.then === 'function') {
        if (result instanceof Promise) result.catch(() => {});
        throw new TypeError('marketplace transaction callback must be synchronous');
      }
      if (writeTransaction) validate();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      if (begun) rollback();
      throw error;
    } finally {
      live = false;
      active = false;
    }
  }

  if (shared) {
    shared.register('marketplace', validate);
  } else try {
    db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}; PRAGMA foreign_keys = ON; PRAGMA trusted_schema = OFF; PRAGMA synchronous = FULL; PRAGMA journal_mode = WAL`);
    const quickCheck = all('PRAGMA quick_check');
    if (quickCheck.length !== 1 || quickCheck[0].quick_check !== 'ok') corrupt();
    db.exec('BEGIN IMMEDIATE');
    try {
      const applicationId = one('PRAGMA application_id').application_id;
      const version = one('PRAGMA user_version').user_version;
      const objects = all("SELECT type, name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%' ORDER BY type, name");
      if (applicationId === 0 && version === 0 && objects.length === 0) {
        for (const statement of TABLES) db.exec(statement);
        db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
      } else if (applicationId === APPLICATION_ID && version === 1) {
        const existing = expectedObjects(TABLES.filter((statement) => statement !== SWEEP_CURSOR_TABLE));
        if (objects.length !== existing.length || objects.some((object, index) =>
          object.type !== existing[index].type || object.name !== existing[index].name
            || normalizeSql(object.sql ?? '') !== existing[index].sql)) corrupt();
        db.exec(SWEEP_CURSOR_TABLE);
        db.exec(`PRAGMA user_version = ${VERSION}`);
      }
      validate();
      db.exec('COMMIT');
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  } catch (error) {
    try { db.close(); } catch {}
    throw error;
  }

  return {
    transaction(callback) { return transaction(callback, true); },
    expiryTransaction(callback) {
      return transaction((tx) => callback({
        getListing: tx.getListing, getOperation: tx.getOperation,
        putListing: tx.putListing, putOperation: tx.putOperation, appendAudit: tx.appendAudit,
      }), true);
    },
    getExpiryListing(id) {
      return transaction((tx) => tx.getListing(id), false);
    },
    readExpirySweepPage(authorityId, limit) {
      if (!validId(authorityId) || !Number.isSafeInteger(limit) || limit < 1 || limit > 100) {
        throw new TypeError('invalid expiry sweep page request');
      }
      return transaction((tx) => {
        const cursorListingId = tx.getExpirySweepCursor(authorityId);
        const listings = tx.listListingsPage(cursorListingId, limit);
        if (cursorListingId && listings.length < limit) {
          listings.push(...tx.listListingsPage(null, limit - listings.length, cursorListingId));
        }
        return { cursor_listing_id: cursorListingId, listings };
      }, false);
    },
    advanceExpirySweepCursor(authorityId, cursorListingId, updatedAt) {
      return transaction((tx) => tx.setExpirySweepCursor(authorityId, cursorListingId, updatedAt), true);
    },
    read() {
      return transaction((tx) => {
        const listings = tx.listListings();
        const operations = all('SELECT idempotency_key, record FROM marketplace_operations');
        const operationsById = all('SELECT operation_id, record FROM marketplace_operations');
        const audit = tx.listAudit();
        const copy = (value) => structuredClone(value);
        return {
          getListing: (id) => copy(listings.find((listing) => listing.listing_id === id)),
          listListings: () => copy(listings),
          getOperation: (key) => copy(operations.find((row) => row.idempotency_key === key)
            ? JSON.parse(operations.find((row) => row.idempotency_key === key).record) : undefined),
          getOperationById: (id) => copy(operationsById.find((row) => row.operation_id === id)
            ? JSON.parse(operationsById.find((row) => row.operation_id === id).record) : undefined),
          listAudit: () => copy(audit),
        };
      }, false);
    },
    close() {
      if (active) throw new Error('cannot close local marketplace store during a transaction');
      if (!closed) { if (!shared) db.close(); closed = true; }
    },
  };
}

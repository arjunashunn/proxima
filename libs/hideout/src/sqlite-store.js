import { createHash } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import {
  fail,
  fingerprint,
  identifier,
  integer,
  object,
  schema,
} from './common.js';

const APPLICATION_ID = 1212761157;
const SCHEMA_VERSION = 1;
const HIDEOUT_SCHEMA_VERSION = 1;
const TABLES = [
  `CREATE TABLE hideout_instances (
    hideout_id TEXT PRIMARY KEY NOT NULL,
    owner_id TEXT NOT NULL,
    revision INTEGER NOT NULL CHECK(revision >= 0),
    record TEXT NOT NULL
  ) STRICT`,
  `CREATE TABLE hideout_operations (
    idempotency_key TEXT PRIMARY KEY NOT NULL,
    hideout_id TEXT NOT NULL,
    payload_fingerprint TEXT NOT NULL CHECK(length(payload_fingerprint) = 64),
    status TEXT NOT NULL CHECK(status IN ('Pending', 'Committed', 'Rejected')),
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL,
    record TEXT NOT NULL
  ) STRICT`,
  `CREATE UNIQUE INDEX hideout_one_pending_operation
    ON hideout_operations(hideout_id) WHERE status = 'Pending'`,
  `CREATE TABLE hideout_operation_events (
    sequence INTEGER PRIMARY KEY NOT NULL,
    event_hash TEXT NOT NULL UNIQUE,
    record TEXT NOT NULL
  ) STRICT`,
  `CREATE TRIGGER hideout_operation_events_no_update
    BEFORE UPDATE ON hideout_operation_events BEGIN SELECT RAISE(ABORT, 'hideout event is immutable'); END`,
  `CREATE TRIGGER hideout_operation_events_no_delete
    BEFORE DELETE ON hideout_operation_events BEGIN SELECT RAISE(ABORT, 'hideout event is immutable'); END`,
  `CREATE TRIGGER hideout_operation_final_immutable
    BEFORE UPDATE ON hideout_operations
    WHEN OLD.status != 'Pending' OR NEW.status = 'Pending'
    BEGIN SELECT RAISE(ABORT, 'hideout final operation is immutable'); END`,
];
const SCHEMA_OBJECTS = new Set([
  'hideout_instances',
  'hideout_operations',
  'hideout_one_pending_operation',
  'hideout_operation_events',
  'hideout_operation_events_no_update',
  'hideout_operation_events_no_delete',
  'hideout_operation_final_immutable',
]);

const STATE_FIELDS = [
  'schemaVersion', 'hideoutId', 'ownerId', 'definitionId', 'definitionRevision', 'revision', 'facilities',
];
const OPERATION_FIELDS = [
  'schemaVersion', 'idempotencyKey', 'hideoutId', 'ownerId', 'actorId', 'action',
  'actionFingerprint', 'status', 'receipt', 'request', 'authority', 'definition',
  'dependencyEvidence', 'plan', 'charge', 'economyRequest', 'expectedRevision',
  'createdAt', 'updatedAt',
];

function digest(value) {
  return createHash('sha256').update(value).digest('hex');
}

function decode(text, label) {
  try {
    return JSON.parse(text);
  } catch {
    fail(`${label} contains invalid JSON`);
  }
}

function validateStateRecord(state) {
  object(state, 'hideout state', STATE_FIELDS);
  identifier(state.hideoutId, 'state.hideoutId', { maxIdLength: 128 });
  identifier(state.ownerId, 'state.ownerId', { maxIdLength: 128 });
  identifier(state.definitionId, 'state.definitionId', { maxIdLength: 128 });
  schema(state.schemaVersion, 'state');
  if (state.schemaVersion !== HIDEOUT_SCHEMA_VERSION) fail('state has an unsupported schema version');
  integer(state.definitionRevision, 'state.definitionRevision', 1);
  integer(state.revision, 'state.revision');
  if (!Array.isArray(state.facilities)) fail('state.facilities must be an array');
  for (const [index, facility] of state.facilities.entries()) {
    object(facility, `state.facilities[${index}]`, ['facilityId', 'stageId']);
    identifier(facility.facilityId, `state.facilities[${index}].facilityId`, { maxIdLength: 128 });
    identifier(facility.stageId, `state.facilities[${index}].stageId`, { maxIdLength: 128 });
  }
  return structuredClone(state);
}

function validateOperationRecord(operation) {
  object(operation, 'hideout operation', OPERATION_FIELDS);
  if (operation.schemaVersion !== 1) fail('operation has an unsupported schema version');
  for (const field of ['idempotencyKey', 'hideoutId', 'ownerId', 'actorId']) {
    identifier(operation[field], `operation.${field}`, { maxIdLength: 128 });
  }
  if (typeof operation.actionFingerprint !== 'string' || !/^[a-f0-9]{64}$/.test(operation.actionFingerprint)) {
    fail('operation.actionFingerprint must be a SHA-256 digest');
  }
  if (!['Pending', 'Committed', 'Rejected'].includes(operation.status)) fail('operation has an unsupported status');
  integer(operation.expectedRevision, 'operation.expectedRevision');
  for (const field of ['createdAt', 'updatedAt']) {
    if (typeof operation[field] !== 'string' || !Number.isFinite(Date.parse(operation[field]))) {
      fail(`operation.${field} must be a timestamp`);
    }
  }
  object(operation.action, 'operation.action', [
    'schemaVersion', 'hideoutId', 'upgradeId', 'expectedRevision', 'idempotencyKey',
  ]);
  object(operation.request, 'operation.request', [
    'schemaVersion', 'hideoutId', 'ownerId', 'actorId', 'expectedRevision',
    'authorizationVersion', 'definitionRevision', 'evidenceVersion',
    'idempotencyKey', 'upgradeId', 'grantRefs', 'commitmentRefs',
  ]);
  if (operation.status === 'Pending' && operation.receipt !== null) fail('pending operation cannot have a receipt');
  if (operation.status !== 'Pending' && !operation.receipt) fail('final operation requires a receipt');
  if (fingerprint({ actorId: operation.actorId, action: operation.action }) !== operation.actionFingerprint ||
      operation.action.hideoutId !== operation.hideoutId ||
      operation.action.idempotencyKey !== operation.idempotencyKey ||
      operation.action.expectedRevision !== operation.expectedRevision ||
      operation.request.hideoutId !== operation.hideoutId ||
      operation.request.ownerId !== operation.ownerId ||
      operation.request.actorId !== operation.actorId ||
      operation.request.idempotencyKey !== operation.idempotencyKey ||
      operation.request.expectedRevision !== operation.expectedRevision) {
    fail('operation action is inconsistent');
  }
  return structuredClone(operation);
}

function eventHash(body) {
  return fingerprint(body);
}

export function createLocalSqliteStore(filename, { busyTimeoutMs = 1000 } = {}) {
  if (typeof filename !== 'string' || !filename.trim()
    || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('a persistent local SQLite filename is required');
  }
  integer(busyTimeoutMs, 'busyTimeoutMs', 0);
  const db = new DatabaseSync(filename);
  let closed = false;
  let active = false;

  const one = (sql, ...args) => db.prepare(sql).get(...args);
  const all = (sql, ...args) => db.prepare(sql).all(...args);
  const run = (sql, ...args) => db.prepare(sql).run(...args);
  const ensureOpen = () => {
    if (closed) throw new Error('hideout store is closed');
  };
  const readStateRow = (hideoutId) => one(
    'SELECT owner_id, revision, record FROM hideout_instances WHERE hideout_id = ?',
    hideoutId,
  );
  const readOperationRow = (key) => one(
    'SELECT idempotency_key, hideout_id, payload_fingerprint, status, created_at, updated_at, record FROM hideout_operations WHERE idempotency_key = ?',
    key,
  );
  const parseOperation = (row) => {
    if (!row) return null;
    const operation = validateOperationRecord(decode(row.record, 'operation'));
    if (operation.idempotencyKey !== row.idempotency_key ||
        operation.hideoutId !== row.hideout_id ||
        operation.status !== row.status ||
        operation.createdAt !== row.created_at ||
        operation.updatedAt !== row.updated_at) fail('operation columns do not match its record');
    return operation;
  };
  const parseState = (row, hideoutId) => {
    if (!row) return null;
    const state = validateStateRecord(decode(row.record, 'hideout state'));
    if (state.hideoutId !== hideoutId || state.ownerId !== row.owner_id || state.revision !== row.revision) {
      fail('hideout state columns do not match its record');
    }
    return state;
  };

  function validateAudit() {
    let previousHash = 'GENESIS';
    let sequence = 0;
    for (const row of all('SELECT sequence, event_hash, record FROM hideout_operation_events ORDER BY sequence')) {
      const event = decode(row.record, 'hideout event');
      const { hash, ...body } = event;
      if (row.sequence !== ++sequence || hash !== row.event_hash ||
          body.sequence !== sequence || body.previousHash !== previousHash ||
          eventHash(body) !== hash) fail('hideout event chain is invalid');
      previousHash = hash;
    }
    return true;
  }

  function validate() {
    ensureOpen();
    if (one('PRAGMA integrity_check').integrity_check !== 'ok') fail('hideout database integrity check failed');
    for (const row of all('SELECT hideout_id, owner_id, revision, record FROM hideout_instances ORDER BY hideout_id')) {
      parseState(row, row.hideout_id);
    }
    for (const row of all(`SELECT idempotency_key, hideout_id, payload_fingerprint, status,
      created_at, updated_at, record FROM hideout_operations ORDER BY created_at, idempotency_key`)) {
      const operation = parseOperation(row);
      const fingerprint = operation.plan?.payloadFingerprint ?? operation.receipt?.payloadFingerprint;
      if (typeof fingerprint !== 'string' || fingerprint !== row.payload_fingerprint) {
        fail('operation payload fingerprint is inconsistent');
      }
    }
    return validateAudit();
  }

  function appendEvent(event, operation, stateRevision) {
    const last = one('SELECT sequence, event_hash FROM hideout_operation_events ORDER BY sequence DESC LIMIT 1');
    const body = {
      sequence: (last?.sequence ?? 0) + 1,
      event,
      hideoutId: operation.hideoutId,
      idempotencyKey: operation.idempotencyKey,
      payloadFingerprint: operation.plan?.payloadFingerprint ?? operation.receipt?.payloadFingerprint ?? null,
      stateRevision,
      at: operation.updatedAt,
      previousHash: last?.event_hash ?? 'GENESIS',
    };
    const hash = eventHash(body);
    run('INSERT INTO hideout_operation_events(sequence, event_hash, record) VALUES (?, ?, ?)',
      body.sequence, hash, JSON.stringify({ ...body, hash }));
  }

  function transaction(callback) {
    ensureOpen();
    if (active) throw new Error('nested hideout transactions are unsupported');
    if (typeof callback !== 'function' || callback.constructor?.name === 'AsyncFunction') {
      throw new TypeError('hideout store transaction callback must be synchronous');
    }
    active = true;
    try {
      db.exec('BEGIN IMMEDIATE');
      const result = callback();
      if (result && typeof result.then === 'function') throw new TypeError('hideout store transaction callback must be synchronous');
      validate();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      throw error;
    } finally {
      active = false;
    }
  }

  function pendingForHideout(hideoutId) {
    return one(
      "SELECT idempotency_key, hideout_id, payload_fingerprint, status, created_at, updated_at, record FROM hideout_operations WHERE hideout_id = ? AND status = 'Pending'",
      hideoutId,
    );
  }

  function recordOperation(operation, { allowPending }) {
    const normalized = validateOperationRecord(operation);
    const rowFingerprint = normalized.plan?.payloadFingerprint ?? normalized.receipt?.payloadFingerprint;
    if (typeof rowFingerprint !== 'string' || !/^[a-f0-9]{64}$/.test(rowFingerprint)) {
      fail('operation must bind a domain payload fingerprint');
    }
    return transaction(() => {
      const existing = parseOperation(readOperationRow(normalized.idempotencyKey));
      if (existing) return existing.actionFingerprint === normalized.actionFingerprint
        ? { kind: 'existing', operation: existing }
        : { kind: 'conflict' };
      if (pendingForHideout(normalized.hideoutId)) return { kind: 'busy' };
      const current = parseState(readStateRow(normalized.hideoutId), normalized.hideoutId);
      if (allowPending ? normalized.status !== 'Pending' : normalized.status !== 'Rejected') {
        fail('invalid new operation status');
      }
      if (!current || current.ownerId !== normalized.ownerId ||
          (allowPending && current.revision !== normalized.expectedRevision)) return { kind: 'stale' };
      run(`INSERT INTO hideout_operations(
        idempotency_key, hideout_id, payload_fingerprint, status, created_at, updated_at, record
      ) VALUES (?, ?, ?, ?, ?, ?, ?)`,
      normalized.idempotencyKey, normalized.hideoutId, rowFingerprint, normalized.status,
      normalized.createdAt, normalized.updatedAt, JSON.stringify(normalized));
      appendEvent(normalized.status === 'Pending' ? 'HIDEOUT_UPGRADE_PENDING' : 'HIDEOUT_UPGRADE_REJECTED',
        normalized, current.revision);
      return { kind: 'created', operation: normalized };
    });
  }

  const version = one('PRAGMA user_version').user_version;
  const applicationId = one('PRAGMA application_id').application_id;
  let journalMode;
  if (version === 0) {
    if ((applicationId !== 0 && applicationId !== APPLICATION_ID) ||
        all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").length) {
      db.close();
      throw new Error('refusing to initialize an unrecognized SQLite database');
    }
    try {
      db.exec(`PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = ${busyTimeoutMs}`);
      journalMode = db.prepare('PRAGMA journal_mode = WAL').get().journal_mode;
    } catch (error) {
      db.close();
      throw error;
    }
    try {
      db.exec('BEGIN IMMEDIATE');
      for (const statement of TABLES) db.exec(statement);
      db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${SCHEMA_VERSION}; COMMIT`);
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      db.close();
      throw error;
    }
  } else if (version !== SCHEMA_VERSION || applicationId !== APPLICATION_ID) {
    db.close();
    throw new Error('unsupported or unrecognized hideout SQLite database');
  } else {
    const schemaObjects = all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'")
      .map(row => row.name);
    if (schemaObjects.length !== SCHEMA_OBJECTS.size ||
        schemaObjects.some(name => !SCHEMA_OBJECTS.has(name))) {
      db.close();
      throw new Error('hideout SQLite schema is invalid');
    }
    try {
      db.exec(`PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = ${busyTimeoutMs}`);
      journalMode = db.prepare('PRAGMA journal_mode = WAL').get().journal_mode;
    } catch (error) {
      db.close();
      throw error;
    }
  }
  if (one('PRAGMA synchronous').synchronous !== 2) {
    db.close();
    throw new Error('hideout SQLite store requires synchronous=FULL');
  }
  const schemaObjects = all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'")
    .map(row => row.name);
  if (journalMode !== 'wal' || schemaObjects.length !== SCHEMA_OBJECTS.size ||
      schemaObjects.some(name => !SCHEMA_OBJECTS.has(name))) {
    db.close();
    throw new Error('hideout SQLite schema or journal mode is invalid');
  }
  try {
    validate();
  } catch (error) {
    db.close();
    throw error;
  }

  return Object.freeze({
    createInitialState(state) {
      const normalized = validateStateRecord(state);
      return transaction(() => {
        if (readStateRow(normalized.hideoutId)) throw new Error('hideout state already exists');
        run('INSERT INTO hideout_instances(hideout_id, owner_id, revision, record) VALUES (?, ?, ?, ?)',
          normalized.hideoutId, normalized.ownerId, normalized.revision, JSON.stringify(normalized));
        const event = {
          sequence: (one('SELECT COALESCE(MAX(sequence), 0) + 1 AS next FROM hideout_operation_events')).next,
          event: 'HIDEOUT_INITIALIZED',
          hideoutId: normalized.hideoutId,
          idempotencyKey: null,
          payloadFingerprint: fingerprint(normalized),
          stateRevision: normalized.revision,
          at: new Date().toISOString(),
          previousHash: one('SELECT event_hash FROM hideout_operation_events ORDER BY sequence DESC LIMIT 1')?.event_hash ?? 'GENESIS',
        };
        const hash = eventHash(event);
        run('INSERT INTO hideout_operation_events(sequence, event_hash, record) VALUES (?, ?, ?)',
          event.sequence, hash, JSON.stringify({ ...event, hash }));
        return structuredClone(normalized);
      });
    },
    getState(hideoutId) {
      ensureOpen();
      identifier(hideoutId, 'hideoutId', { maxIdLength: 128 });
      return parseState(readStateRow(hideoutId), hideoutId);
    },
    getOperation(idempotencyKey) {
      ensureOpen();
      identifier(idempotencyKey, 'idempotencyKey', { maxIdLength: 128 });
      return parseOperation(readOperationRow(idempotencyKey));
    },
    listPending({ afterIdempotencyKey = '', limit = 100 } = {}) {
      ensureOpen();
      if (typeof afterIdempotencyKey !== 'string') fail('afterIdempotencyKey must be a string');
      if (afterIdempotencyKey !== '') identifier(afterIdempotencyKey, 'afterIdempotencyKey', { maxIdLength: 128 });
      integer(limit, 'limit', 1);
      if (limit > 100) fail('limit exceeds the recovery bound');
      return all(`SELECT idempotency_key, hideout_id, payload_fingerprint, status, created_at, updated_at, record
        FROM hideout_operations WHERE status = 'Pending' AND idempotency_key > ?
        ORDER BY idempotency_key LIMIT ?`, afterIdempotencyKey, limit)
        .map(parseOperation);
    },
    recordRejected: (operation) => recordOperation(operation, { allowPending: false }),
    createPending: (operation) => recordOperation(operation, { allowPending: true }),
    completePending(operation, nextState, receipt, updatedAt) {
      const finalOperation = validateOperationRecord({
        ...operation, status: 'Committed', receipt: structuredClone(receipt), updatedAt,
      });
      const state = validateStateRecord(nextState);
      return transaction(() => {
        const stored = parseOperation(readOperationRow(operation.idempotencyKey));
        if (!stored || stored.status !== 'Pending' ||
            stored.actionFingerprint !== operation.actionFingerprint) return { kind: 'conflict' };
        const current = parseState(readStateRow(stored.hideoutId), stored.hideoutId);
        if (!current || current.ownerId !== stored.ownerId ||
            current.revision !== stored.expectedRevision || state.ownerId !== stored.ownerId ||
            state.hideoutId !== stored.hideoutId || state.revision !== stored.expectedRevision + 1) {
          return { kind: 'stale' };
        }
        const rowFingerprint = finalOperation.plan?.payloadFingerprint ?? receipt.payloadFingerprint;
        if (rowFingerprint !== receipt.payloadFingerprint) fail('receipt does not match pending plan');
        run('UPDATE hideout_instances SET revision = ?, record = ? WHERE hideout_id = ? AND revision = ?',
          state.revision, JSON.stringify(state), state.hideoutId, current.revision);
        run(`UPDATE hideout_operations SET payload_fingerprint = ?, status = 'Committed',
          updated_at = ?, record = ? WHERE idempotency_key = ? AND status = 'Pending'`,
        rowFingerprint, updatedAt, JSON.stringify(finalOperation), operation.idempotencyKey);
        appendEvent('HIDEOUT_UPGRADE_COMMITTED', finalOperation, state.revision);
        return { kind: 'committed', operation: finalOperation, state };
      });
    },
    rejectPending(operation, receipt, updatedAt) {
      const finalOperation = validateOperationRecord({
        ...operation, status: 'Rejected', receipt: structuredClone(receipt), updatedAt,
      });
      return transaction(() => {
        const stored = parseOperation(readOperationRow(operation.idempotencyKey));
        if (!stored || stored.status !== 'Pending' ||
            stored.actionFingerprint !== operation.actionFingerprint) return { kind: 'conflict' };
        const current = parseState(readStateRow(stored.hideoutId), stored.hideoutId);
        if (!current || current.ownerId !== stored.ownerId ||
            current.revision !== stored.expectedRevision) return { kind: 'stale' };
        const rowFingerprint = finalOperation.plan?.payloadFingerprint ?? receipt.payloadFingerprint;
        if (rowFingerprint !== receipt.payloadFingerprint) fail('receipt does not match pending plan');
        run(`UPDATE hideout_operations SET payload_fingerprint = ?, status = 'Rejected',
          updated_at = ?, record = ? WHERE idempotency_key = ? AND status = 'Pending'`,
        rowFingerprint, updatedAt, JSON.stringify(finalOperation), operation.idempotencyKey);
        appendEvent('HIDEOUT_UPGRADE_REJECTED', finalOperation, current.revision);
        return { kind: 'rejected', operation: finalOperation };
      });
    },
    verifyAuditChain() {
      ensureOpen();
      try {
        validateAudit();
        return true;
      } catch {
        return false;
      }
    },
    close() {
      if (closed) return;
      if (active) throw new Error('cannot close hideout store during a transaction');
      db.close();
      closed = true;
    },
  });
}

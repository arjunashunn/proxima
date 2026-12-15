import { DatabaseSync } from 'node:sqlite';

const APPLICATION_ID = 1364218439;
const SCHEMA_VERSION = 1;
const schema = [
  `CREATE TABLE quest_progress (
    subject_id TEXT NOT NULL CHECK(length(subject_id) BETWEEN 1 AND 256),
    scope_id TEXT NOT NULL CHECK(length(scope_id) BETWEEN 1 AND 256),
    revision INTEGER NOT NULL CHECK(revision > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    PRIMARY KEY(subject_id, scope_id),
    CHECK(json_extract(record, '$.subjectId') IS subject_id),
    CHECK(json_extract(record, '$.scopeId') IS scope_id),
    CHECK(json_extract(record, '$.revision') IS revision),
    CHECK(json_extract(record, '$.schemaVersion') IS 1)
  ) STRICT`,
  `CREATE TABLE entitlement_outbox (
    entitlement_id TEXT PRIMARY KEY CHECK(length(entitlement_id) BETWEEN 1 AND 2048),
    idempotency_key TEXT NOT NULL UNIQUE CHECK(length(idempotency_key) BETWEEN 1 AND 2048),
    subject_id TEXT NOT NULL,
    scope_id TEXT NOT NULL,
    status TEXT NOT NULL CHECK(status IN ('PENDING', 'DELIVERED')),
    receipt_ref TEXT,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    FOREIGN KEY(subject_id, scope_id) REFERENCES quest_progress(subject_id, scope_id)
      DEFERRABLE INITIALLY DEFERRED,
    CHECK(json_extract(record, '$.entitlementId') IS entitlement_id),
    CHECK(json_extract(record, '$.idempotencyKey') IS idempotency_key),
    CHECK((status = 'PENDING' AND receipt_ref IS NULL)
      OR (status = 'DELIVERED' AND length(receipt_ref) BETWEEN 1 AND 2048))
  ) STRICT`,
];

const normalize = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const encode = (value) => JSON.stringify(value);
const decode = (record) => JSON.parse(record);
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort()
      .map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const invalid = () => { throw new Error('invalid or corrupt local progression store'); };
const nonempty = (value) => typeof value === 'string' && value.trim().length > 0;
const decodeRow = (row) => row === undefined ? undefined : decode(row.record);

function assertProgressState(row, state) {
  if (!nonempty(row.subject_id) || !nonempty(row.scope_id)
    || !Number.isSafeInteger(row.revision) || row.revision < 1
    || state.schemaVersion !== 1 || state.subjectId !== row.subject_id
    || state.scopeId !== row.scope_id || state.revision !== row.revision
    || !state.goals || typeof state.goals !== 'object' || Array.isArray(state.goals)
    || !state.idempotency || typeof state.idempotency !== 'object' || Array.isArray(state.idempotency)
    || !state.appliedRaidResults || typeof state.appliedRaidResults !== 'object'
    || Array.isArray(state.appliedRaidResults)
    || !state.evidenceUses || typeof state.evidenceUses !== 'object' || Array.isArray(state.evidenceUses)) {
    invalid();
  }
  return state;
}

function entitlementIndex(states) {
  const index = new Map();
  for (const state of states.values()) {
    for (const [goalId, goal] of Object.entries(state.goals)) {
      for (const [entitlementId, entitlement] of Object.entries(goal.entitlements ?? {})) {
        const key = `${state.subjectId}\u0000${state.scopeId}\u0000${entitlementId}`;
        if (index.has(key) || entitlement.entitlementId !== entitlementId
          || !nonempty(entitlement.reference) || !nonempty(entitlement.idempotencyKey)
          || ((entitlement.goalId !== undefined || entitlement.completionId !== undefined)
            && (entitlement.goalId !== goalId || entitlement.completionId !== goal.completionId))
          || !['Pending', 'Delivered'].includes(entitlement.status)
          || (entitlement.status === 'Pending' && entitlement.receiptRef !== null)
          || (entitlement.status === 'Delivered' && !nonempty(entitlement.receiptRef))) invalid();
        index.set(key, { state, goalId, ...entitlement });
      }
    }
  }
  return index;
}

export function createLocalSqliteStore(filename, { busyTimeoutMs = 1000 } = {}) {
  if (typeof filename !== 'string' || !filename.trim()
    || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('filename must name a persistent local SQLite file');
  }
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
    throw new TypeError('invalid SQLite busy timeout');
  }
  const db = new DatabaseSync(filename, { allowExtension: false });
  let closed = false;
  let active = false;
  const all = (sql, ...args) => db.prepare(sql).all(...args);
  const one = (sql, ...args) => db.prepare(sql).get(...args);
  const run = (sql, ...args) => db.prepare(sql).run(...args);
  const ensureOpen = () => { if (closed) throw new Error('local progression store is closed'); };
  const rollback = () => {
    try { db.exec('ROLLBACK'); }
    catch {
      closed = true;
      try { db.close(); } catch {}
    }
  };

  function checkSchema() {
    const objects = all("SELECT type, name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%' ORDER BY type, name");
    const expected = schema.map((statement) => {
      const match = /^CREATE TABLE ([A-Za-z0-9_]+)/i.exec(statement);
      return { type: 'table', name: match[1].toLowerCase(), sql: normalize(statement) };
    }).sort((left, right) => left.name.localeCompare(right.name));
    if (one('PRAGMA application_id').application_id !== APPLICATION_ID
      || one('PRAGMA user_version').user_version !== SCHEMA_VERSION
      || objects.length !== expected.length
      || objects.some((object, index) => object.type !== expected[index].type
        || object.name !== expected[index].name
        || normalize(object.sql ?? '') !== expected[index].sql)) invalid();
  }

  function validate() {
    checkSchema();
    const integrity = all('PRAGMA integrity_check');
    if (integrity.length !== 1 || integrity[0].integrity_check !== 'ok'
      || all('PRAGMA foreign_key_check').length) invalid();
    const states = new Map();
    for (const row of all('SELECT * FROM quest_progress ORDER BY subject_id, scope_id')) {
      const state = assertProgressState(row, decodeRow(row));
      states.set(`${row.subject_id}\u0000${row.scope_id}`, state);
    }
    const expected = entitlementIndex(states);
    const found = new Set();
    for (const row of all('SELECT * FROM entitlement_outbox ORDER BY entitlement_id')) {
      const intent = decodeRow(row);
      const key = `${row.subject_id}\u0000${row.scope_id}\u0000${row.entitlement_id}`;
      const owner = expected.get(key);
      if (!owner || found.has(key) || intent.entitlementId !== row.entitlement_id
        || intent.idempotencyKey !== row.idempotency_key
        || intent.reference !== owner.reference
        || row.idempotency_key !== owner.idempotencyKey
        || (owner.status === 'Pending'
          ? row.status !== 'PENDING' || row.receipt_ref !== null
          : row.status !== 'DELIVERED' || row.receipt_ref !== owner.receiptRef)) invalid();
      found.add(key);
    }
    if (found.size !== expected.size) invalid();
  }

  function view(writable, valid = () => true, snapshot = null) {
    const check = () => {
      if (!snapshot) ensureOpen();
      if (!valid()) throw new Error('progression transaction view expired');
    };
    const read = (fn) => (...args) => { check(); return fn(...args); };
    const write = (fn) => read((...args) => {
      if (!writable) throw new Error('read-only progression store view');
      return fn(...args);
    });
    const getState = (subjectId, scopeId) => {
      if (snapshot) return snapshot.states.get(`${subjectId}\u0000${scopeId}`);
      return decodeRow(one('SELECT record FROM quest_progress WHERE subject_id = ? AND scope_id = ?', subjectId, scopeId));
    };
    const pending = (subjectId, scopeId) => {
      if (snapshot) return snapshot.outbox
        .filter((entry) => entry.subjectId === subjectId && entry.scopeId === scopeId && entry.status === 'PENDING')
        .map((entry) => ({ ...entry.intent, subjectId: entry.subjectId, scopeId: entry.scopeId }));
      return all(`SELECT entitlement_id, subject_id, scope_id, record FROM entitlement_outbox
        WHERE subject_id = ? AND scope_id = ? AND status = 'PENDING' ORDER BY entitlement_id`, subjectId, scopeId)
        .map((row) => ({ ...decodeRow(row), subjectId: row.subject_id, scopeId: row.scope_id }));
    };

    return {
      getState: read(getState),
      listPendingOutbox: read(pending),
      putState: write((subjectId, scopeId, expectedRevision, state) => {
        if (state.subjectId !== subjectId || state.scopeId !== scopeId
          || !Number.isSafeInteger(expectedRevision) || expectedRevision < 0
          || state.revision !== expectedRevision + 1) invalid();
        const current = one('SELECT revision FROM quest_progress WHERE subject_id = ? AND scope_id = ?', subjectId, scopeId);
        if ((current?.revision ?? 0) !== expectedRevision) {
          throw new Error('quest progress revision conflict');
        }
        run(`INSERT INTO quest_progress(subject_id, scope_id, revision, record) VALUES (?, ?, ?, ?)
          ON CONFLICT(subject_id, scope_id) DO UPDATE SET revision = excluded.revision, record = excluded.record`,
        subjectId, scopeId, state.revision, encode(state));
      }),
      putOutbox: write((subjectId, scopeId, intent) => {
        if (!nonempty(intent?.entitlementId) || !nonempty(intent?.idempotencyKey)
          || !nonempty(intent?.reference) || intent.status !== 'Pending' || intent.receiptRef !== null) invalid();
        const old = one('SELECT subject_id, scope_id, record FROM entitlement_outbox WHERE entitlement_id = ?',
          intent.entitlementId);
        if (old) {
          if (old.subject_id !== subjectId || old.scope_id !== scopeId
            || canonical(decodeRow(old)) !== canonical(intent)) {
            throw new Error('entitlement outbox key conflict');
          }
          return;
        }
        run(`INSERT INTO entitlement_outbox
          (entitlement_id, idempotency_key, subject_id, scope_id, status, receipt_ref, record)
          VALUES (?, ?, ?, ?, 'PENDING', NULL, ?)`,
        intent.entitlementId, intent.idempotencyKey, subjectId, scopeId, encode(intent));
      }),
      markOutboxDelivered: write((entitlementId, receiptRef) => {
        if (!nonempty(entitlementId) || !nonempty(receiptRef)) invalid();
        const row = one('SELECT status, receipt_ref FROM entitlement_outbox WHERE entitlement_id = ?', entitlementId);
        if (!row) throw new Error('entitlement outbox entry not found');
        if (row.status === 'DELIVERED') {
          if (row.receipt_ref !== receiptRef) throw new Error('conflicting entitlement receipt');
          return;
        }
        run(`UPDATE entitlement_outbox SET status = 'DELIVERED', receipt_ref = ?
          WHERE entitlement_id = ? AND status = 'PENDING'`, receiptRef, entitlementId);
      }),
    };
  }

  try {
    db.exec(`PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = ${busyTimeoutMs}; BEGIN IMMEDIATE`);
    const version = one('PRAGMA user_version').user_version;
    const applicationId = one('PRAGMA application_id').application_id;
    if (version === 0 && applicationId === 0) {
      if (all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").length) invalid();
      for (const statement of schema) db.exec(statement);
      db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${SCHEMA_VERSION}`);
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
      if (active) throw new Error('nested progression transactions are unsupported');
      if (typeof callback !== 'function') throw new TypeError('transaction callback is required');
      db.exec('BEGIN IMMEDIATE');
      active = true;
      try {
        validate();
        const result = callback(view(true, () => active));
        if (result && typeof result.then === 'function') {
          throw new TypeError('asynchronous progression transactions are unsupported');
        }
        validate();
        db.exec('COMMIT');
        active = false;
        return result;
      } catch (error) {
        rollback();
        active = false;
        throw error;
      }
    },
    read() {
      ensureOpen();
      if (active) throw new Error('cannot open a progression read during a transaction');
      db.exec('BEGIN');
      try {
        validate();
        const states = new Map();
        for (const row of all('SELECT * FROM quest_progress ORDER BY subject_id, scope_id')) {
          states.set(`${row.subject_id}\u0000${row.scope_id}`, decodeRow(row));
        }
        const outbox = all('SELECT * FROM entitlement_outbox ORDER BY entitlement_id').map((row) => ({
          subjectId: row.subject_id,
          scopeId: row.scope_id,
          status: row.status,
          intent: decodeRow(row),
        }));
        db.exec('COMMIT');
        return view(false, () => true, { states, outbox });
      } catch (error) {
        rollback();
        throw error;
      }
    },
    close() {
      if (closed) return;
      if (active) throw new Error('cannot close progression store during a transaction');
      db.close();
      closed = true;
    },
  };
}

import { createHash, randomUUID } from 'node:crypto';
import { createRequire } from 'node:module';
import { serialize, deserialize } from 'node:v8';
import { validateConfig } from '../config.js';
import { createQueueState } from '../queue.js';
import { createServerState } from '../servers.js';
import { createAllocationState } from '../allocations.js';

const require = createRequire(import.meta.url);
const APPLICATION_ID = 1296912689;
const VERSION = 1;
const METADATA = `CREATE TABLE mm_metadata (
  id INTEGER PRIMARY KEY CHECK(id = 1),
  state BLOB NOT NULL,
  state_hash TEXT NOT NULL,
  config TEXT NOT NULL,
  instance_id TEXT NOT NULL,
  first_sequence INTEGER NOT NULL CHECK(first_sequence >= 1),
  next_sequence INTEGER NOT NULL CHECK(next_sequence >= 1),
  metadata_hash TEXT NOT NULL
) STRICT`;
const OUTBOX = `CREATE TABLE mm_outbox (
  sequence INTEGER PRIMARY KEY CHECK(sequence >= 1),
  payload BLOB NOT NULL,
  payload_hash TEXT NOT NULL
) STRICT`;
export const LOCAL_MATCHMAKING_SCHEMA = Object.freeze({
  version: VERSION, statements: Object.freeze([METADATA, OUTBOX])
});
const CONFIG_KEYS = [
  'supportedSchemaVersions', 'supportedRaidConfigVersions', 'supportedPolicyVersions',
  'minPartySize', 'maxPartySize', 'queueTicketTtlMs', 'reservationTtlMs', 'admissionTtlMs',
  'activeLeaseTtlMs', 'grantTtlMs', 'heartbeatTimeoutMs', 'drainDeadlineMs'
];
const clone = (value) => deserialize(serialize(value));
const hash = (value) => createHash('sha256').update(value).digest('hex');
const hashMetadata = (stateHash, config, instanceId, first, next) =>
  hash(JSON.stringify([stateHash, config, instanceId, first, next]));
const canonicalConfig = (config) => {
  const c = validateConfig(config);
  return JSON.stringify(CONFIG_KEYS.map((key) => [key, c[key]]));
};
const normalSql = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();

function assertSynchronous(value) {
  if (value !== null && (typeof value === 'object' || typeof value === 'function') && typeof value.then === 'function') {
    Promise.resolve(value).catch(() => {});
    throw new TypeError('transaction and publisher callbacks must be synchronous');
  }
}

function validateState(state) {
  if (!state || typeof state !== 'object' || !Number.isSafeInteger(state.sequence) || state.sequence < 0) {
    throw new Error('invalid matchmaking state');
  }
  for (const [section, keys] of [
    ['queue', ['tickets', 'privateData', 'byKey', 'activeByAccount']],
    ['servers', ['servers', 'epochs']],
    ['allocations', ['allocations', 'byKey', 'grants', 'confirmations']]
  ]) {
    if (!state[section] || keys.some((key) => !(state[section][key] instanceof Map))) {
      throw new Error(`invalid matchmaking ${section} state`);
    }
  }
  for (const privateTicket of state.queue.privateData.values()) {
    if (!privateTicket || typeof privateTicket !== 'object'
      || !(privateTicket.sessions instanceof Map)
      || !(privateTicket.revisions instanceof Map)
      || (privateTicket.cancellationKeys !== undefined && !(privateTicket.cancellationKeys instanceof Map))
      || (privateTicket.withdrawalKeys !== undefined && !(privateTicket.withdrawalKeys instanceof Map))) {
      throw new Error('corrupt matchmaking queue private state');
    }
  }
}

function decode(blob, digest, what) {
  if (!(blob instanceof Uint8Array) || typeof digest !== 'string' || hash(blob) !== digest) {
    throw new Error(`corrupt ${what}`);
  }
  try {
    return deserialize(blob);
  } catch {
    throw new Error(`corrupt ${what}`);
  }
}

/**
 * Local-development, single-file SQLite authority. Each operation reads under
 * BEGIN IMMEDIATE and commits the complete aggregate and outbox atomically.
 */
export function createSqliteMatchmakingStore({ filename, config, busyTimeoutMs = 5000, shared }) {
  if (typeof filename !== 'string' || !filename || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('filename must name a local SQLite file');
  }
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0) throw new TypeError('invalid busy timeout');
  if (shared && (!shared.database || typeof shared.transaction !== 'function'
    || typeof shared.register !== 'function' || typeof shared.version !== 'function')) {
    throw new TypeError('invalid trusted shared transaction coordinator');
  }
  const expectedConfig = canonicalConfig(config);
  const { DatabaseSync } = require('node:sqlite');
  const db = shared?.database ?? new DatabaseSync(filename, { allowExtension: false });
  let busy = false;
  let closed = false;

  function exclusive(fn) {
    if (closed) throw new Error('SQLite matchmaking store is closed');
    if (busy) throw new Error('SQLite matchmaking store is already in use');
    busy = true;
    try { return fn(); } finally { busy = false; }
  }

  function transaction(fn, write = true) {
    if (shared) return shared.transaction(fn, write);
    db.exec(write ? 'BEGIN IMMEDIATE' : 'BEGIN');
    try {
      const result = fn();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  function checkSchema() {
    const app = shared ? APPLICATION_ID : db.prepare('PRAGMA application_id').get().application_id;
    const version = shared ? shared.version('matchmaking') : db.prepare('PRAGMA user_version').get().user_version;
    if (app !== APPLICATION_ID || version !== VERSION) throw new Error('unknown SQLite matchmaking schema');
    const objects = db.prepare(shared
      ? "SELECT name, type, sql FROM sqlite_schema WHERE name IN ('mm_metadata', 'mm_outbox') ORDER BY name"
      : "SELECT name, type, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%' ORDER BY name").all();
    if (objects.length !== 2 ||
        objects[0].name !== 'mm_metadata' || objects[0].type !== 'table' || normalSql(objects[0].sql ?? '') !== normalSql(METADATA) ||
        objects[1].name !== 'mm_outbox' || objects[1].type !== 'table' || normalSql(objects[1].sql ?? '') !== normalSql(OUTBOX)) {
      throw new Error('unknown SQLite matchmaking schema');
    }
  }

  function metadata() {
    checkSchema();
    const rows = db.prepare('SELECT * FROM mm_metadata').all();
    if (rows.length !== 1 || rows[0].id !== 1) throw new Error('corrupt matchmaking metadata');
    const row = rows[0];
    if (row.config !== expectedConfig) throw new Error('matchmaking configuration mismatch');
    if (typeof row.instance_id !== 'string' || !/^[0-9a-f-]{36}$/.test(row.instance_id) ||
        !Number.isSafeInteger(row.first_sequence) || row.first_sequence < 1 ||
        !Number.isSafeInteger(row.next_sequence) || row.next_sequence < 1 ||
        row.first_sequence > row.next_sequence ||
        row.metadata_hash !== hashMetadata(row.state_hash, row.config, row.instance_id, row.first_sequence, row.next_sequence)) {
      throw new Error('corrupt matchmaking metadata');
    }
    loadState(row);
    const pending = db.prepare('SELECT * FROM mm_outbox ORDER BY sequence').all();
    if (pending.length !== row.next_sequence - row.first_sequence) throw new Error('corrupt matchmaking outbox');
    for (let i = 0; i < pending.length; i++) {
      if (pending[i].sequence !== row.first_sequence + i) throw new Error('corrupt matchmaking outbox');
      decodeEvent(pending[i], row);
    }
    return row;
  }

  function loadState(row) {
    const state = decode(row.state, row.state_hash, 'matchmaking state');
    validateState(state);
    return state;
  }

  function decodeEvent(row, meta) {
    if (!Number.isSafeInteger(row.sequence) || row.sequence < 1 || row.sequence >= meta.next_sequence) {
      throw new Error('corrupt matchmaking outbox');
    }
    return {
      eventId: `${meta.instance_id}:${row.sequence}`,
      sequence: row.sequence,
      event: decode(row.payload, row.payload_hash, 'matchmaking outbox')
    };
  }

  try {
    if (!shared) db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}; PRAGMA trusted_schema = OFF; PRAGMA synchronous = FULL`);
    const check = db.prepare('PRAGMA quick_check').all();
    if (check.length !== 1 || check[0].quick_check !== 'ok') throw new Error('corrupt SQLite matchmaking database');
    transaction(() => {
      const app = shared ? APPLICATION_ID : db.prepare('PRAGMA application_id').get().application_id;
      const version = shared ? shared.version('matchmaking') : db.prepare('PRAGMA user_version').get().user_version;
      const objects = shared ? [] : db.prepare("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
      const initialize = shared
        ? (checkSchema(), shared.initializeMatchmaking === true)
        : app === 0 && version === 0 && objects.length === 0;
      if (initialize) {
        if (shared && (db.prepare('SELECT COUNT(*) AS count FROM mm_outbox').get().count !== 0
          || db.prepare('SELECT COUNT(*) AS count FROM mm_metadata').get().count !== 0)) {
          throw new Error('matchmaking state already initialized or corrupt');
        }
        if (!shared) db.exec(`${METADATA}; ${OUTBOX}; PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
        const state = serialize({
          sequence: 0, queue: createQueueState(), servers: createServerState(), allocations: createAllocationState()
        });
        const stateHash = hash(state);
        const instanceId = randomUUID();
        db.prepare('INSERT INTO mm_metadata VALUES (1, ?, ?, ?, ?, 1, 1, ?)')
          .run(state, stateHash, expectedConfig, instanceId, hashMetadata(stateHash, expectedConfig, instanceId, 1, 1));
      }
      const row = metadata();
      loadState(row);
      for (const event of db.prepare('SELECT * FROM mm_outbox ORDER BY sequence').all()) decodeEvent(event, row);
    });
    if (shared) shared.register('matchmaking', metadata);
  } catch (error) {
    if (!shared) db.close();
    throw error;
  }

  return {
    assertConfig(value) {
      if (canonicalConfig(value) !== expectedConfig) throw new Error('matchmaking configuration mismatch');
      return exclusive(() => transaction(() => { loadState(metadata()); }, false));
    },
    read() {
      return exclusive(() => transaction(() => loadState(metadata()), false));
    },
    pendingEvents() {
      return exclusive(() => transaction(() => {
        const row = metadata();
        return db.prepare('SELECT * FROM mm_outbox ORDER BY sequence').all().map((entry) => decodeEvent(entry, row));
      }, false));
    },
    transact(callback) {
      if (typeof callback !== 'function') throw new TypeError('transaction callback must be a function');
      return exclusive(() => transaction(() => {
        const row = metadata();
        const state = loadState(row);
        const staged = [];
        let active = true;
        const emit = (event) => {
          if (!active) throw new Error('transaction is no longer active');
          staged.push(serialize(event));
        };
        try {
          const result = callback({ state, emit });
          assertSynchronous(result);
          active = false;
          validateState(state);
          const encoded = serialize(state);
          const copiedResult = clone(result);
          let sequence = row.next_sequence;
          const insert = db.prepare('INSERT INTO mm_outbox VALUES (?, ?, ?)');
          for (const event of staged) {
            if (!Number.isSafeInteger(sequence) || sequence >= Number.MAX_SAFE_INTEGER) throw new RangeError('event sequence exhausted');
            insert.run(sequence++, event, hash(event));
          }
          const stateHash = hash(encoded);
          db.prepare('UPDATE mm_metadata SET state = ?, state_hash = ?, next_sequence = ?, metadata_hash = ? WHERE id = 1')
            .run(encoded, stateHash, sequence, hashMetadata(stateHash, row.config, row.instance_id, row.first_sequence, sequence));
          return copiedResult;
        } finally {
          active = false;
        }
      }));
    },
    publish(publisher, { limit = Infinity } = {}) {
      if (typeof publisher !== 'function') throw new TypeError('publisher must be a function');
      if (limit !== Infinity && (!Number.isSafeInteger(limit) || limit < 0)) throw new TypeError('limit must be a non-negative integer');
      return exclusive(() => {
        let count = 0;
        while (count < limit) {
          const delivered = transaction(() => {
            const meta = metadata();
            const row = db.prepare('SELECT * FROM mm_outbox ORDER BY sequence LIMIT 1').get();
            if (!row) return false;
            const result = publisher(decodeEvent(row, meta));
            assertSynchronous(result);
            db.prepare('DELETE FROM mm_outbox WHERE sequence = ?').run(row.sequence);
            const first = meta.first_sequence + 1;
            db.prepare('UPDATE mm_metadata SET first_sequence = ?, metadata_hash = ? WHERE id = 1')
              .run(first, hashMetadata(meta.state_hash, meta.config, meta.instance_id, first, meta.next_sequence));
            return true;
          });
          if (!delivered) break;
          count++;
        }
        return count;
      });
    },
    close() {
      return exclusive(() => { if (!shared) db.close(); closed = true; });
    }
  };
}

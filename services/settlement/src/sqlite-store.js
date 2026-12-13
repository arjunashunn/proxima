import { DatabaseSync } from 'node:sqlite';
import { sha256 } from './adapters.js';
import { STATES, validateResult } from './service.js';

// Local development only. These tables are not a production storage decision.
const schema = Object.freeze([
  `CREATE TABLE settlements (
    id TEXT PRIMARY KEY, key TEXT NOT NULL UNIQUE, participant TEXT NOT NULL UNIQUE,
    digest TEXT NOT NULL CHECK(length(digest) = 64 AND digest NOT GLOB '*[^a-f0-9]*'),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.settlement_id') IS id),
    CHECK(json_extract(record, '$.idempotency_key') IS key),
    CHECK(json_extract(record, '$.payload_digest') IS digest),
    CHECK(json_extract(record, '$.result_schema_version') IS '1'),
    CHECK(json_extract(record, '$.state') IN ('PENDING', 'COMMITTED', 'REJECTED', 'RECONCILING', 'REVERSED')),
    CHECK(json_type(record, '$.loot') IS 'array')
  ) STRICT`,
  `CREATE TABLE idempotency (
    key TEXT PRIMARY KEY, settlement TEXT NOT NULL UNIQUE,
    digest TEXT NOT NULL CHECK(length(digest) = 64 AND digest NOT GLOB '*[^a-f0-9]*'),
    FOREIGN KEY(settlement) REFERENCES settlements(id) DEFERRABLE INITIALLY DEFERRED
  ) STRICT`,
  `CREATE TABLE participants (
    key TEXT PRIMARY KEY, settlement TEXT NOT NULL UNIQUE,
    FOREIGN KEY(settlement) REFERENCES settlements(id) DEFERRABLE INITIALLY DEFERRED
  ) STRICT`,
  `CREATE TABLE inventory (
    item TEXT PRIMARY KEY, account TEXT NOT NULL, settlement TEXT NOT NULL,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.item_id') IS item),
    CHECK(json_extract(record, '$.settlement_id') IS settlement),
    CHECK(json_type(record, '$.definition_id') IS 'text'),
    CHECK(json_type(record, '$.quantity') IS 'integer'
      AND json_extract(record, '$.quantity') BETWEEN 1 AND 9007199254740991),
    FOREIGN KEY(settlement) REFERENCES settlements(id) DEFERRABLE INITIALLY DEFERRED
  ) STRICT`,
  `CREATE TABLE quarantine (
    seq INTEGER PRIMARY KEY CHECK(seq > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_type(record, '$.reason') IS 'text' AND json_type(record, '$.at') IS 'text')
  ) STRICT`,
  `CREATE TABLE audit (
    seq INTEGER PRIMARY KEY CHECK(seq > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.seq') IS seq),
    CHECK(json_type(record, '$.event') IS 'text' AND json_type(record, '$.at') IS 'text')
  ) STRICT`,
]);
export const LOCAL_SETTLEMENT_SCHEMA = Object.freeze({ version: 1, statements: schema });
const id = (v) => typeof v === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(v);
const digest = (v) => typeof v === 'string' && /^[a-f0-9]{64}$/.test(v);
const json = (v) => JSON.stringify(v);
const invalid = () => { throw new Error('invalid or corrupt local settlement store'); };
const decode = (row) => row === undefined ? undefined : JSON.parse(row.record);

export function createLocalSqliteStore(filename, { shared } = {}) {
  if (typeof filename !== 'string' || !filename.trim() || filename === ':memory:') {
    throw new TypeError('a local database filename is required');
  }
  if (shared && (!shared.database || typeof shared.transaction !== 'function'
    || typeof shared.register !== 'function' || typeof shared.version !== 'function')) {
    throw new TypeError('invalid trusted shared transaction coordinator');
  }
  const db = shared?.database ?? new DatabaseSync(filename);
  let closed = false;
  let active = false;
  const all = (sql, ...args) => db.prepare(sql).all(...args);
  const one = (sql, ...args) => db.prepare(sql).get(...args);
  const run = (sql, ...args) => db.prepare(sql).run(...args);
  const ensureOpen = () => { if (closed) throw new Error('local settlement store is closed'); };
  const rollback = () => {
    try { db.exec('ROLLBACK'); }
    catch {
      // Do not reuse a connection whose transactional outcome is uncertain.
      closed = true;
      try { db.close(); } catch {}
    }
  };

  function validate() {
    if ((shared ? shared.version('settlement') : one('PRAGMA user_version').user_version) !== 1
      || one('PRAGMA integrity_check').integrity_check !== 'ok'
      || all('PRAGMA foreign_key_check').length) invalid();
    const objects = shared
      ? all("SELECT sql FROM sqlite_master WHERE name IN ('settlements', 'idempotency', 'participants', 'inventory', 'quarantine', 'audit') ORDER BY name")
      : all("SELECT sql FROM sqlite_master WHERE name NOT LIKE 'sqlite_%' ORDER BY name");
    if (objects.length !== schema.length
      || objects.some((o) => !schema.includes(o.sql))) invalid();
    const settlements = new Map();
    for (const row of all('SELECT * FROM settlements')) {
      const s = decode(row);
      if (!id(s.settlement_id) || s.settlement_id !== row.id || s.idempotency_key !== row.key
        || `${s.raid_instance_id}|${s.account_id}` !== row.participant
        || !digest(s.payload_digest) || s.payload_digest !== row.digest
        || s.result_schema_version !== '1' || !STATES.includes(s.state)
        || typeof s.created_at !== 'string' || typeof s.updated_at !== 'string'
        || (s.reason !== null && typeof s.reason !== 'string')
        || validateResult({ ...s, schema_version: s.result_schema_version }).length) invalid();
      settlements.set(row.id, s);
    }
    const keys = all('SELECT * FROM idempotency');
    const participants = all('SELECT * FROM participants');
    if (keys.length !== settlements.size || participants.length !== settlements.size) invalid();
    for (const k of keys) {
      const s = settlements.get(k.settlement);
      if (!s || k.key !== s.idempotency_key || k.digest !== s.payload_digest) invalid();
    }
    for (const p of participants) {
      const s = settlements.get(p.settlement);
      if (!s || p.key !== `${s.raid_instance_id}|${s.account_id}`) invalid();
    }
    const expected = new Map();
    for (const s of settlements.values()) {
      if (s.state !== 'COMMITTED') continue;
      for (const item of s.loot) {
        if (expected.has(item.item_id)) invalid();
        expected.set(item.item_id, { ...item, account_id: s.account_id, settlement_id: s.settlement_id });
      }
    }
    const inventory = all('SELECT * FROM inventory');
    if (inventory.length !== expected.size) invalid();
    for (const row of inventory) {
      const item = decode(row);
      const e = expected.get(row.item);
      if (!e || row.account !== e.account_id || row.settlement !== e.settlement_id
        || item.item_id !== row.item || item.definition_id !== e.definition_id
        || item.quantity !== e.quantity || item.settlement_id !== e.settlement_id) invalid();
    }
    let prev = 'GENESIS';
    let seq = 0;
    const received = new Set();
    const finalized = new Set();
    for (const row of all('SELECT * FROM audit ORDER BY seq')) {
      const { hash, ...body } = decode(row);
      if (row.seq !== ++seq || body.seq !== seq || body.prev_hash !== prev
        || typeof body.event !== 'string' || typeof body.at !== 'string'
        || !digest(hash) || sha256(json(body)) !== hash) invalid();
      if (body.event === 'SETTLEMENT_RECEIVED' || body.event === 'SETTLEMENT_COMMITTED'
        || (body.event === 'SETTLEMENT_REJECTED' && body.settlement_id && body.code === 'ITEM_ALREADY_OWNED')) {
        const s = settlements.get(body.settlement_id);
        if (!s || s.payload_digest !== body.payload_digest || s.idempotency_key !== body.idempotency_key) invalid();
        const seen = body.event === 'SETTLEMENT_RECEIVED' ? received : finalized;
        if (seen.has(s.settlement_id) || (seen === finalized && !received.has(s.settlement_id))) invalid();
        if (body.event === 'SETTLEMENT_COMMITTED' && s.state !== 'COMMITTED') invalid();
        if (body.event === 'SETTLEMENT_REJECTED' && (s.state !== 'REJECTED' || s.reason !== body.code)) invalid();
        seen.add(s.settlement_id);
      }
      prev = hash;
    }
    if (received.size !== settlements.size
      || [...settlements.values()].some((s) => ['COMMITTED', 'REJECTED'].includes(s.state)
        && !finalized.has(s.settlement_id))) invalid();
    seq = 0;
    for (const row of all('SELECT * FROM quarantine ORDER BY seq')) {
      const entry = decode(row);
      if (row.seq !== ++seq || typeof entry.reason !== 'string' || typeof entry.at !== 'string') invalid();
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
    return {
      getIdempotency: read((key) => {
        const r = one('SELECT * FROM idempotency WHERE key = ?', key);
        return r && { payload_digest: r.digest, settlement_id: r.settlement };
      }),
      putIdempotency: write((key, rec) => {
        if (!id(key) || !id(rec.settlement_id) || !digest(rec.payload_digest)) invalid();
        run('INSERT INTO idempotency VALUES (?, ?, ?)', key, rec.settlement_id, rec.payload_digest);
      }),
      getSettlement: read((key) => decode(one('SELECT record FROM settlements WHERE id = ?', key))),
      putSettlement: write((rec) => run('INSERT INTO settlements VALUES (?, ?, ?, ?, ?)',
        rec.settlement_id, rec.idempotency_key, `${rec.raid_instance_id}|${rec.account_id}`, rec.payload_digest, json(rec))),
      findByParticipant: read((key) => one('SELECT settlement FROM participants WHERE key = ?', key)?.settlement),
      bindParticipant: write((key, settlement) => run('INSERT INTO participants VALUES (?, ?)', key, settlement)),
      getInventory: read((account) => all('SELECT record FROM inventory WHERE account = ? ORDER BY rowid', account).map(decode)),
      itemOwner: read((item) => one('SELECT account FROM inventory WHERE item = ?', item)?.account),
      grantItems: write((account, items, settlement) => {
        if (!id(account) || !id(settlement)) invalid();
        for (const item of items) run('INSERT INTO inventory VALUES (?, ?, ?, ?)',
          item.item_id, account, settlement, json({ ...item, settlement_id: settlement }));
      }),
      quarantine: write((entry) => run('INSERT INTO quarantine(record) VALUES (?)', json(entry))),
      appendAudit: write((entry) => {
        const last = one('SELECT * FROM audit ORDER BY seq DESC LIMIT 1');
        const body = { ...entry, seq: (last?.seq ?? 0) + 1, prev_hash: last ? decode(last).hash : 'GENESIS' };
        run('INSERT INTO audit VALUES (?, ?)', body.seq, json({ ...body, hash: sha256(json(body)) }));
      }),
      listSettlements: read(() => all('SELECT record FROM settlements ORDER BY rowid').map(decode)),
      listInventories: read(() => {
        const accounts = new Map();
        for (const row of all('SELECT account, record FROM inventory ORDER BY rowid')) {
          if (!accounts.has(row.account)) accounts.set(row.account, []);
          accounts.get(row.account).push(decode(row));
        }
        return [...accounts];
      }),
      listQuarantine: read(() => all('SELECT record FROM quarantine ORDER BY seq').map(decode)),
      listAudit: read(() => all('SELECT record FROM audit ORDER BY seq').map(decode)),
    };
  }

  if (shared) {
    shared.transaction(() => validate(), false);
    shared.register('settlement', validate);
  } else {
    try {
      db.exec('PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL; PRAGMA busy_timeout = 1000; BEGIN IMMEDIATE');
      const version = one('PRAGMA user_version').user_version;
      if (version === 0) {
        if (all('SELECT name FROM sqlite_master').length) invalid();
        for (const statement of schema) db.exec(statement);
        db.exec('PRAGMA user_version = 1');
      }
      validate();
      db.exec('COMMIT');
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      db.close();
      throw error;
    }
  }

  function snapshot() {
    validate();
    const current = view(false);
    const settlements = current.listSettlements();
    const inventories = current.listInventories();
    const quarantine = current.listQuarantine();
    const audit = current.listAudit();
    const keys = all('SELECT * FROM idempotency');
    const participants = all('SELECT * FROM participants');
    const clone = (value) => structuredClone(value);
    return {
      getSettlement: (key) => clone(settlements.find((s) => s.settlement_id === key)),
      getIdempotency: (key) => {
        const r = keys.find((k) => k.key === key);
        return r && { payload_digest: r.digest, settlement_id: r.settlement };
      },
      findByParticipant: (key) => participants.find((p) => p.key === key)?.settlement,
      getInventory: (account) => clone(inventories.find(([a]) => a === account)?.[1] ?? []),
      itemOwner: (item) => inventories.find(([, items]) => items.some((i) => i.item_id === item))?.[0],
      listSettlements: () => clone(settlements),
      listInventories: () => clone(inventories),
      listQuarantine: () => clone(quarantine),
      listAudit: () => clone(audit),
    };
  }

  return {
    transaction(fn) {
      ensureOpen();
      if (active) throw new Error('nested transactions are not supported');
      if (typeof fn !== 'function' || fn.constructor?.name === 'AsyncFunction') {
        throw new TypeError('transaction callback must be synchronous');
      }
      active = true;
      let live = true;
      let begun = false;
      try {
        if (shared) {
          return shared.transaction(() => {
            validate();
            const result = fn(view(true, () => live));
            live = false;
            if (result && typeof result.then === 'function') {
              if (result instanceof Promise) result.catch(() => {});
              throw new TypeError('transaction callback must be synchronous');
            }
            validate();
            return result;
          });
        }
        db.exec('BEGIN IMMEDIATE');
        begun = true;
        validate();
        const result = fn(view(true, () => live));
        live = false;
        if (result && typeof result.then === 'function') {
          if (result instanceof Promise) result.catch(() => {});
          throw new TypeError('transaction callback must be synchronous');
        }
        validate();
        db.exec('COMMIT');
        return result;
      } catch (error) {
        if (begun) rollback();
        throw error;
      } finally {
        live = false;
        active = false;
      }
    },
    read() {
      ensureOpen();
      if (active) throw new Error('use the transaction view inside transactions');
      if (shared) return shared.transaction(snapshot, false);
      db.exec('BEGIN');
      try {
        const result = snapshot();
        db.exec('COMMIT');
        return result;
      } catch (error) {
        rollback();
        throw error;
      }
    },
    close() {
      if (active) throw new Error('cannot close during a transaction');
      if (!closed) { if (!shared) db.close(); closed = true; }
    },
  };
}

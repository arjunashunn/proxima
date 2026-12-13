import { DatabaseSync } from 'node:sqlite';
import { canonicalize, sha256, transferLeg } from '../service.js';

const APPLICATION_ID = 1162037327;
const VERSION = 2;
const MAX_MINOR = Number.MAX_SAFE_INTEGER;
const BASE_TABLES = [
  `CREATE TABLE economy_operations (
    idempotency_key TEXT PRIMARY KEY,
    operation_id TEXT NOT NULL UNIQUE,
    payload_digest TEXT NOT NULL CHECK(length(payload_digest) = 64 AND payload_digest NOT GLOB '*[^a-f0-9]*'),
    status TEXT NOT NULL CHECK(status IN ('COMMITTED', 'REJECTED')),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.payload_digest') IS payload_digest),
    CHECK(json_extract(record, '$.status') IS status)
  ) STRICT`,
  `CREATE TABLE economy_ledger (
    sequence INTEGER PRIMARY KEY CHECK(sequence > 0),
    operation_id TEXT NOT NULL UNIQUE,
    account_id TEXT NOT NULL,
    currency_id TEXT NOT NULL,
    direction TEXT NOT NULL CHECK(direction IN ('CREDIT', 'DEBIT')),
    amount_minor INTEGER NOT NULL CHECK(amount_minor BETWEEN 1 AND ${MAX_MINOR}),
    balance_after_minor INTEGER NOT NULL CHECK(balance_after_minor BETWEEN 0 AND ${MAX_MINOR}),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    FOREIGN KEY(operation_id) REFERENCES economy_operations(operation_id) DEFERRABLE INITIALLY DEFERRED,
    CHECK(json_extract(record, '$.operation_id') IS operation_id),
    CHECK(json_extract(record, '$.account_id') IS account_id),
    CHECK(json_extract(record, '$.currency_id') IS currency_id),
    CHECK(json_extract(record, '$.direction') IS direction),
    CHECK(json_extract(record, '$.amount_minor') IS amount_minor),
    CHECK(json_extract(record, '$.balance_after_minor') IS balance_after_minor)
  ) STRICT`,
  `CREATE TABLE economy_balances (
    account_id TEXT NOT NULL,
    currency_id TEXT NOT NULL,
    balance_minor INTEGER NOT NULL CHECK(balance_minor BETWEEN 0 AND ${MAX_MINOR}),
    PRIMARY KEY(account_id, currency_id)
  ) STRICT`,
  `CREATE TABLE economy_audit (
    sequence INTEGER PRIMARY KEY CHECK(sequence > 0),
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.sequence') IS sequence)
  ) STRICT`,
  `CREATE TRIGGER economy_ledger_no_update BEFORE UPDATE ON economy_ledger BEGIN SELECT RAISE(ABORT, 'economy ledger is append-only'); END`,
  `CREATE TRIGGER economy_ledger_no_delete BEFORE DELETE ON economy_ledger BEGIN SELECT RAISE(ABORT, 'economy ledger is append-only'); END`,
  `CREATE TRIGGER economy_operations_no_update BEFORE UPDATE ON economy_operations BEGIN SELECT RAISE(ABORT, 'economy operations are append-only'); END`,
  `CREATE TRIGGER economy_operations_no_delete BEFORE DELETE ON economy_operations BEGIN SELECT RAISE(ABORT, 'economy operations are append-only'); END`,
  `CREATE TRIGGER economy_audit_no_update BEFORE UPDATE ON economy_audit BEGIN SELECT RAISE(ABORT, 'economy audit is append-only'); END`,
  `CREATE TRIGGER economy_audit_no_delete BEFORE DELETE ON economy_audit BEGIN SELECT RAISE(ABORT, 'economy audit is append-only'); END`,
];
const TRANSFER_TABLES = [
  `CREATE TABLE economy_transfers (
    idempotency_key TEXT PRIMARY KEY,
    operation_id TEXT NOT NULL UNIQUE,
    record TEXT NOT NULL CHECK(json_valid(record) AND json_type(record) = 'object'),
    CHECK(json_extract(record, '$.idempotency_key') IS idempotency_key),
    CHECK(json_extract(record, '$.operation_id') IS operation_id)
  ) STRICT`,
  `CREATE TRIGGER economy_transfers_no_update BEFORE UPDATE ON economy_transfers BEGIN SELECT RAISE(ABORT, 'economy transfers are append-only'); END`,
  `CREATE TRIGGER economy_transfers_no_delete BEFORE DELETE ON economy_transfers BEGIN SELECT RAISE(ABORT, 'economy transfers are append-only'); END`,
];
const TABLES = [...BASE_TABLES, ...TRANSFER_TABLES];
export const LOCAL_ECONOMY_SCHEMA = Object.freeze({ version: VERSION, statements: Object.freeze(TABLES) });

const normalizeSql = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const encode = (value) => JSON.stringify(value);
const decode = (row) => row === undefined ? undefined : JSON.parse(row.record);
const failCorrupt = () => { throw new Error('invalid or corrupt local economy store'); };
const validId = (value) => typeof value === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(value);
const digest = (value) => typeof value === 'string' && /^[a-f0-9]{64}$/.test(value);
const keyOf = (accountId, currencyId) => `${accountId}\u0000${currencyId}`;

export function createLocalSqliteStore(filename, { busyTimeoutMs = 1000, shared } = {}) {
  if (typeof filename !== 'string' || !filename.trim() || filename === ':memory:' || filename.startsWith('file:')) {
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
  const ensureOpen = () => { if (closed) throw new Error('local economy store is closed'); };
  const rollback = () => {
    try { db.exec('ROLLBACK'); }
    catch {
      closed = true;
      try { db.close(); } catch {}
    }
  };

  function checkSchema(expectedVersion = VERSION) {
    const applicationId = shared ? APPLICATION_ID : one('PRAGMA application_id').application_id;
    const version = shared ? shared.version('economy') : one('PRAGMA user_version').user_version;
    const objects = all(`SELECT type, name, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'
      ${shared ? "AND name LIKE 'economy_%'" : ''} ORDER BY type, name`);
    const expected = (expectedVersion === 1 ? BASE_TABLES : TABLES).map((sql) => {
      const match = /^CREATE (TABLE|TRIGGER) ([A-Za-z0-9_]+)/i.exec(sql);
      return { type: match[1].toLowerCase(), name: match[2].toLowerCase(), sql: normalizeSql(sql) };
    }).sort((a, b) => a.type.localeCompare(b.type) || a.name.localeCompare(b.name));
    if (applicationId !== APPLICATION_ID || version !== expectedVersion || objects.length !== expected.length
      || objects.some((object, index) => object.type !== expected[index].type
        || object.name !== expected[index].name || normalizeSql(object.sql ?? '') !== expected[index].sql)) {
      failCorrupt();
    }
  }

  function validate(expectedVersion = VERSION) {
    checkSchema(expectedVersion);
    const integrity = all('PRAGMA integrity_check');
    if (integrity.length !== 1 || integrity[0].integrity_check !== 'ok'
      || all('PRAGMA foreign_key_check').length) failCorrupt();

    const operations = new Map();
    const operationsById = new Map();
    for (const row of all('SELECT * FROM economy_operations ORDER BY idempotency_key')) {
      const operation = decode(row);
      if (!validId(row.idempotency_key) || !digest(row.payload_digest)
        || !['COMMITTED', 'REJECTED'].includes(row.status)
        || operation.schema_version !== '1'
        || operation.idempotency_key !== row.idempotency_key || operation.operation_id !== row.operation_id
        || operation.payload_digest !== row.payload_digest || operation.status !== row.status
        || !validId(operation.operation_id) || !validId(operation.account_id)
        || !validId(operation.currency_id) || !validId(operation.authority_id)
        || !Number.isSafeInteger(operation.amount_minor) || operation.amount_minor < 1
        || !Number.isSafeInteger(operation.balance_minor) || operation.balance_minor < 0
        || !['CREDIT', 'DEBIT'].includes(operation.direction)
        || typeof operation.policy_id !== 'string' || typeof operation.policy_revision !== 'string'
        || typeof operation.source_reference !== 'string'
        || typeof operation.created_at !== 'string' || !Number.isFinite(Date.parse(operation.created_at))
        || new Date(operation.created_at).toISOString() !== operation.created_at
        || (operation.status === 'COMMITTED' && operation.code !== null)
        || (operation.status === 'REJECTED' && !['INSUFFICIENT_FUNDS', 'BALANCE_LIMIT_EXCEEDED'].includes(operation.code))) failCorrupt();
      const payload = {
        schema_version: operation.schema_version,
        idempotency_key: operation.idempotency_key,
        account_id: operation.account_id,
        currency_id: operation.currency_id,
        policy_id: operation.policy_id,
        policy_revision: operation.policy_revision,
        direction: operation.direction,
        amount_minor: operation.amount_minor,
        source_reference: operation.source_reference,
        authority_id: operation.authority_id,
      };
      const operationKeys = [
        'schema_version', 'operation_id', 'idempotency_key', 'payload_digest', 'account_id',
        'currency_id', 'policy_id', 'policy_revision', 'direction', 'amount_minor',
        'source_reference', 'authority_id', 'created_at', 'status', 'code', 'balance_minor',
      ].sort();
      if (canonicalize(Object.keys(operation).sort()) !== canonicalize(operationKeys)
        || sha256(canonicalize(payload)) !== operation.payload_digest
        || operation.operation_id !== `eco_${sha256(`${operation.idempotency_key}|${operation.payload_digest}`).slice(0, 40)}`) {
        failCorrupt();
      }
      operations.set(row.idempotency_key, operation);
      operationsById.set(row.operation_id, operation);
    }

    const expectedBalances = new Map();
    const ledgerOperationIds = new Set();
    let sequence = 0;
    for (const row of all('SELECT * FROM economy_ledger ORDER BY sequence')) {
      const entry = decode(row);
      const operation = operationsById.get(row.operation_id);
      const expectedEntry = operation && {
        sequence: row.sequence,
        operation_id: operation.operation_id,
        account_id: operation.account_id,
        currency_id: operation.currency_id,
        direction: operation.direction,
        amount_minor: operation.amount_minor,
        balance_after_minor: operation.balance_minor,
        source_reference: operation.source_reference,
        policy_id: operation.policy_id,
        policy_revision: operation.policy_revision,
        authority_id: operation.authority_id,
        created_at: operation.created_at,
      };
      if (row.sequence !== ++sequence || !operation || operation.status !== 'COMMITTED'
        || ledgerOperationIds.has(row.operation_id)
        || canonicalize(entry) !== canonicalize(expectedEntry)
        || entry.operation_id !== row.operation_id || row.account_id !== operation.account_id
        || row.currency_id !== operation.currency_id || row.direction !== operation.direction
        || row.amount_minor !== operation.amount_minor
        || row.balance_after_minor !== operation.balance_minor
        || entry.source_reference !== operation.source_reference
        || entry.policy_id !== operation.policy_id || entry.policy_revision !== operation.policy_revision
        || entry.authority_id !== operation.authority_id || entry.created_at !== operation.created_at
        || !['CREDIT', 'DEBIT'].includes(row.direction)) failCorrupt();
      ledgerOperationIds.add(row.operation_id);
      const key = keyOf(row.account_id, row.currency_id);
      const before = expectedBalances.get(key) ?? 0;
      const after = row.direction === 'CREDIT' ? before + row.amount_minor : before - row.amount_minor;
      if (!Number.isSafeInteger(after) || after < 0 || after !== row.balance_after_minor) failCorrupt();
      expectedBalances.set(key, after);
    }
    for (const operation of operations.values()) {
      if ((operation.status === 'COMMITTED') !== ledgerOperationIds.has(operation.operation_id)) failCorrupt();
    }
    const balanceRows = all('SELECT * FROM economy_balances');
    if (balanceRows.length !== expectedBalances.size) failCorrupt();
    for (const row of balanceRows) {
      if (expectedBalances.get(keyOf(row.account_id, row.currency_id)) !== row.balance_minor) failCorrupt();
    }

    const transfers = new Map();
    if (expectedVersion >= 2) {
      for (const row of all('SELECT * FROM economy_transfers')) {
        const transfer = decode(row);
        const fields = ['schema_version', 'idempotency_key', 'from_account_id', 'to_account_id',
          'currency_id', 'policy_id', 'policy_revision', 'amount_minor', 'source_reference',
          'authority_id', 'operation_type', 'payload_digest', 'operation_id', 'status', 'code',
          'created_at', 'from_balance_minor', 'to_balance_minor'].sort();
        const { payload_digest, operation_id, status, code, created_at,
          from_balance_minor, to_balance_minor, ...payload } = transfer;
        if (canonicalize(Object.keys(transfer).sort()) !== canonicalize(fields)
          || transfer.schema_version !== '1' || transfer.operation_type !== 'TRANSFER'
          || row.idempotency_key !== transfer.idempotency_key || row.operation_id !== operation_id
          || !validId(transfer.idempotency_key)
          || !validId(transfer.from_account_id) || !validId(transfer.to_account_id)
          || transfer.from_account_id === transfer.to_account_id
          || !validId(transfer.currency_id) || !validId(transfer.authority_id)
          || !validId(transfer.policy_id) || !validId(transfer.policy_revision)
          || typeof transfer.source_reference !== 'string' || !transfer.source_reference.trim()
          || !Number.isSafeInteger(transfer.amount_minor) || transfer.amount_minor < 1
          || !Number.isSafeInteger(from_balance_minor) || from_balance_minor < 0
          || !Number.isSafeInteger(to_balance_minor) || to_balance_minor < 0
          || typeof created_at !== 'string' || !Number.isFinite(Date.parse(created_at))
          || new Date(created_at).toISOString() !== created_at
          || sha256(canonicalize(payload)) !== payload_digest
          || operation_id !== `xfer_${sha256(`${transfer.idempotency_key}|${payload_digest}`).slice(0, 40)}`
          || !['COMMITTED', 'REJECTED'].includes(status)
          || (status === 'COMMITTED' ? code !== null
            : !['INSUFFICIENT_FUNDS', 'BALANCE_LIMIT_EXCEEDED'].includes(code))
          || operations.has(transfer.idempotency_key)) failCorrupt();
        for (const direction of ['DEBIT', 'CREDIT']) {
          const leg = transferLeg(transfer, direction);
          const existing = operations.get(leg.idempotency_key);
          if (status === 'COMMITTED' ? canonicalize(existing) !== canonicalize(leg) : existing !== undefined) failCorrupt();
        }
        transfers.set(operation_id, transfer);
      }
      // Both legs must be adjacent in the authoritative ledger, debit first.
      const ledger = all('SELECT operation_id FROM economy_ledger ORDER BY sequence');
      for (const transfer of transfers.values()) {
        if (transfer.status !== 'COMMITTED') continue;
        const debit = transferLeg(transfer, 'DEBIT');
        const credit = transferLeg(transfer, 'CREDIT');
        const index = ledger.findIndex((row) => row.operation_id === debit.operation_id);
        if (index < 0 || ledger[index + 1]?.operation_id !== credit.operation_id) failCorrupt();
      }
    }
    let previous = 'GENESIS';
    sequence = 0;
    const audits = all('SELECT * FROM economy_audit ORDER BY sequence');
    const operationAudits = new Set();
    const transferAudits = new Set();
    for (const row of audits) {
      const record = decode(row);
      const { hash, ...body } = record;
      if (row.sequence !== ++sequence || body.sequence !== sequence || body.previous_hash !== previous
        || !digest(hash) || sha256(encode(body)) !== hash) failCorrupt();
      if (body.event === 'ECONOMY_OPERATION_COMMITTED' || body.event === 'ECONOMY_OPERATION_REJECTED') {
        const operation = operationsById.get(body.operation_id);
        const expectedEvent = operation?.status === 'COMMITTED'
          ? 'ECONOMY_OPERATION_COMMITTED' : 'ECONOMY_OPERATION_REJECTED';
        if (!operation || operationAudits.has(body.operation_id) || body.event !== expectedEvent
          || body.idempotency_key !== operation.idempotency_key
          || body.authority_id !== operation.authority_id) failCorrupt();
        operationAudits.add(body.operation_id);
      }
      if (body.event === 'ECONOMY_TRANSFER_COMMITTED' || body.event === 'ECONOMY_TRANSFER_REJECTED') {
        const transfer = transfers.get(body.operation_id);
        if (!transfer || transferAudits.has(body.operation_id)
          || body.event !== `ECONOMY_TRANSFER_${transfer.status}`
          || canonicalize(body.transfer) !== canonicalize(transfer)
          || body.at !== transfer.created_at) failCorrupt();
        transferAudits.add(body.operation_id);
      }
      previous = hash;
    }
    if (operationAudits.size !== operations.size) failCorrupt();
    if (transferAudits.size !== transfers.size) failCorrupt();
  }

  function view(writable, valid = () => true) {
    const check = () => {
      ensureOpen();
      if (!valid()) throw new Error('economy transaction view expired');
    };
    const read = (fn) => (...args) => { check(); return fn(...args); };
    const write = (fn) => read((...args) => {
      if (!writable) throw new Error('read-only economy store view');
      return fn(...args);
    });
    const appendAudit = (entry) => {
      const last = one('SELECT record FROM economy_audit ORDER BY sequence DESC LIMIT 1');
      const previous = last ? decode(last).hash : 'GENESIS';
      const body = { sequence: (last ? decode(last).sequence : 0) + 1, ...entry, previous_hash: previous };
      run('INSERT INTO economy_audit VALUES (?, ?)', body.sequence, encode({ ...body, hash: sha256(encode(body)) }));
    };
    const commitCommitted = (operation, entry, balanceMinor, audit) => {
      if (shared && operation.source_reference.startsWith('marketplace:') && !shared.saleActive(operation)) {
        throw new Error('marketplace currency requires shared authenticated sale transaction');
      }
      run('INSERT INTO economy_operations VALUES (?, ?, ?, ?, ?)',
        operation.idempotency_key, operation.operation_id, operation.payload_digest, operation.status, encode(operation));
      const sequence = one('SELECT COALESCE(MAX(sequence), 0) + 1 AS next FROM economy_ledger').next;
      run('INSERT INTO economy_ledger VALUES (?, ?, ?, ?, ?, ?, ?, ?)',
        sequence, entry.operation_id, entry.account_id, entry.currency_id, entry.direction,
        entry.amount_minor, entry.balance_after_minor, encode({ sequence, ...entry }));
      run(`INSERT INTO economy_balances VALUES (?, ?, ?)
        ON CONFLICT(account_id, currency_id) DO UPDATE SET balance_minor = excluded.balance_minor`,
      operation.account_id, operation.currency_id, balanceMinor);
      appendAudit(audit);
    };
    return {
      getOperation: read((key) => decode(one('SELECT record FROM economy_operations WHERE idempotency_key = ?', key))
        ?? decode(one('SELECT record FROM economy_transfers WHERE idempotency_key = ?', key))),
      getBalance: read((accountId, currencyId) => one(
        'SELECT balance_minor FROM economy_balances WHERE account_id = ? AND currency_id = ?', accountId, currencyId,
      )?.balance_minor ?? 0),
      commitRejected: write((operation, audit) => {
        run('INSERT INTO economy_operations VALUES (?, ?, ?, ?, ?)',
          operation.idempotency_key, operation.operation_id, operation.payload_digest, operation.status, encode(operation));
        appendAudit(audit);
      }),
      commitCommitted: write(commitCommitted),
      commitTransfer: write((transfer) => {
        if (shared && transfer.source_reference.startsWith('marketplace:') && !shared.saleActive(transfer)) {
          throw new Error('marketplace currency requires shared authenticated sale transaction');
        }
        run('INSERT INTO economy_transfers VALUES (?, ?, ?)', transfer.idempotency_key, transfer.operation_id, encode(transfer));
        if (transfer.status === 'COMMITTED') {
          for (const direction of ['DEBIT', 'CREDIT']) {
            const leg = transferLeg(transfer, direction);
            const { schema_version, idempotency_key, payload_digest, status, code, balance_minor, ...entry } = leg;
            commitCommitted(leg, { ...entry, balance_after_minor: balance_minor }, balance_minor, {
              at: transfer.created_at, event: 'ECONOMY_OPERATION_COMMITTED',
              operation_id: leg.operation_id, idempotency_key: leg.idempotency_key, authority_id: leg.authority_id,
            });
          }
        }
        appendAudit({ at: transfer.created_at, event: `ECONOMY_TRANSFER_${transfer.status}`, operation_id: transfer.operation_id,
          transfer });
      }),
      appendAudit: write(appendAudit),
      listLedger: read(({ accountId, currencyId } = {}) => {
        let rows = all('SELECT record FROM economy_ledger ORDER BY sequence');
        if (accountId !== undefined) rows = rows.filter((row) => JSON.parse(row.record).account_id === accountId);
        if (currencyId !== undefined) rows = rows.filter((row) => JSON.parse(row.record).currency_id === currencyId);
        return rows.map(decode);
      }),
      listAudit: read(() => all('SELECT record FROM economy_audit ORDER BY sequence').map(decode)),
    };
  }

  function transaction(callback, write = true) {
    ensureOpen();
    if (shared) return shared.transaction(() => {
      let live = true;
      try { return shared.synchronous(callback, view(write, () => live)); }
      finally { live = false; }
    }, write);
    if (active) throw new Error('nested economy transactions are not supported');
    if (typeof callback !== 'function' || callback.constructor?.name === 'AsyncFunction') {
      throw new TypeError('economy transaction callback must be synchronous');
    }
    active = true;
    let begun = false;
    let live = true;
    try {
      db.exec(write ? 'BEGIN IMMEDIATE' : 'BEGIN');
      begun = true;
      validate();
      const result = callback(view(write, () => live));
      live = false;
      if (result && typeof result.then === 'function') {
        if (result instanceof Promise) result.catch(() => {});
        throw new TypeError('economy transaction callback must be synchronous');
      }
      if (write) validate();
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
    shared.register('economy', validate);
  } else try {
    db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}; PRAGMA foreign_keys = ON; PRAGMA trusted_schema = OFF; PRAGMA synchronous = FULL`);
    const quickCheck = all('PRAGMA quick_check');
    if (quickCheck.length !== 1 || quickCheck[0].quick_check !== 'ok') failCorrupt();
    db.exec('BEGIN IMMEDIATE');
    try {
      const applicationId = one('PRAGMA application_id').application_id;
      const version = one('PRAGMA user_version').user_version;
      const objects = all("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'");
      if (applicationId === 0 && version === 0 && objects.length === 0) {
        for (const statement of TABLES) db.exec(statement);
        db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
      } else if (applicationId === APPLICATION_ID && version === 1) {
        validate(1);
        for (const statement of TRANSFER_TABLES) db.exec(statement);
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
    read() {
      return transaction((tx) => {
        const balances = all('SELECT account_id, currency_id, balance_minor FROM economy_balances');
        const operations = all('SELECT idempotency_key, record FROM economy_operations UNION ALL SELECT idempotency_key, record FROM economy_transfers');
        const ledger = tx.listLedger();
        const audit = tx.listAudit();
        const clone = (value) => structuredClone(value);
        return {
          getOperation: (key) => {
            const row = operations.find((item) => item.idempotency_key === key);
            return row ? clone(JSON.parse(row.record)) : undefined;
          },
          getBalance: (accountId, currencyId) => balances.find((item) =>
            item.account_id === accountId && item.currency_id === currencyId)?.balance_minor ?? 0,
          listLedger: ({ accountId, currencyId } = {}) => clone(ledger.filter((entry) =>
            (accountId === undefined || entry.account_id === accountId)
            && (currencyId === undefined || entry.currency_id === currencyId))),
          listAudit: () => clone(audit),
        };
      }, false);
    },
    close() {
      if (active) throw new Error('cannot close local economy store during a transaction');
      if (!closed) { if (!shared) db.close(); closed = true; }
    },
  };
}

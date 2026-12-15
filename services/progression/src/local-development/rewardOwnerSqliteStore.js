import { createHash } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';

const APPLICATION_ID = 1364218440;
const SCHEMA_VERSION = 1;
const schema = [
  `CREATE TABLE quest_reward_ledger (
    entitlement_id TEXT PRIMARY KEY CHECK(length(entitlement_id) BETWEEN 1 AND 2048),
    payload_digest TEXT NOT NULL CHECK(length(payload_digest) = 64 AND payload_digest NOT GLOB '*[^a-f0-9]*'),
    status TEXT NOT NULL CHECK(status IN ('PENDING', 'DELIVERED')),
    receipt_ref TEXT UNIQUE,
    receipt_json TEXT,
    record_json TEXT NOT NULL CHECK(json_valid(record_json) AND json_type(record_json) = 'object'),
    CHECK(json_extract(record_json, '$.intent.entitlementId') IS entitlement_id),
    CHECK((status = 'PENDING' AND receipt_ref IS NULL AND receipt_json IS NULL)
      OR (status = 'DELIVERED' AND receipt_ref IS NOT NULL AND receipt_json IS NOT NULL))
  ) STRICT`,
  `CREATE TABLE quest_reward_outbox (
    entitlement_id TEXT PRIMARY KEY REFERENCES quest_reward_ledger(entitlement_id),
    source_reference TEXT NOT NULL UNIQUE,
    idempotency_key TEXT NOT NULL UNIQUE,
    status TEXT NOT NULL CHECK(status IN ('PENDING', 'VERIFIED', 'DELIVERED')),
    authority_receipt_json TEXT,
    request_json TEXT NOT NULL CHECK(json_valid(request_json) AND json_type(request_json) = 'object'),
    CHECK((status = 'PENDING' AND authority_receipt_json IS NULL)
      OR (status IN ('VERIFIED', 'DELIVERED') AND authority_receipt_json IS NOT NULL))
  ) STRICT`,
];

const encode = (value) => JSON.stringify(value);
const decode = (value) => JSON.parse(value);
const sha256 = (value) => createHash('sha256').update(value, 'utf8').digest('hex');
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort()
      .map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const nonempty = (value) => typeof value === 'string' && value.trim().length > 0;
const invalid = () => { throw new Error('invalid or corrupt local quest reward store'); };
const normalizedSql = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();

function assertPlan(plan) {
  if (!plan || typeof plan !== 'object' || Array.isArray(plan)
    || !plan.intent || typeof plan.intent !== 'object'
    || !nonempty(plan.intent.entitlementId) || !nonempty(plan.intent.subjectId)
    || !nonempty(plan.intent.scopeId) || !nonempty(plan.intent.goalId)
    || !nonempty(plan.intent.completionId) || !nonempty(plan.intent.reference)
    || !nonempty(plan.intent.idempotencyKey)
    || !nonempty(plan.accountId) || !nonempty(plan.payloadDigest)
    || !nonempty(plan.catalogId) || !nonempty(plan.catalogVersion)
    || !plan.definition || typeof plan.definition !== 'object'
    || !nonempty(plan.definition.revision)
    || !nonempty(plan.receiptRef) || !plan.grant || typeof plan.grant !== 'object'
    || !nonempty(plan.grant.sourceReference) || !nonempty(plan.grant.idempotencyKey)
    || !plan.grant.request || typeof plan.grant.request !== 'object'
    || sha256(canonical({
      catalogId: plan.catalogId,
      catalogVersion: plan.catalogVersion,
      definition: plan.definition,
      intent: plan.intent,
      accountId: plan.accountId,
      grant: plan.grant,
      receiptRef: plan.receiptRef,
    })) !== plan.payloadDigest) invalid();

  const definitionDigest = sha256(canonical({
    catalogId: plan.catalogId,
    catalogVersion: plan.catalogVersion,
    definition: plan.definition,
  }));
  const prefix = sha256(`${plan.intent.entitlementId}|${definitionDigest}`);
  const receiptRef = `quest-reward-${prefix.slice(0, 40)}`;
  if (plan.receiptRef !== receiptRef) invalid();
  if (plan.definition.kind === 'currency') {
    const sourceReference = `quest-entitlement-${sha256(plan.intent.entitlementId)}`;
    const idempotencyKey = `quest-economy-${prefix.slice(0, 40)}`;
    const request = {
      schema_version: '1',
      idempotency_key: idempotencyKey,
      account_id: plan.accountId,
      currency_id: plan.definition.currency_id,
      policy_id: plan.definition.policy_id,
      policy_revision: plan.definition.policy_revision,
      amount_minor: plan.definition.amount_minor,
      source_reference: sourceReference,
    };
    if (plan.grant.kind !== 'currency' || plan.grant.sourceReference !== sourceReference
      || plan.grant.idempotencyKey !== idempotencyKey
      || canonical(plan.grant.request) !== canonical(request)) invalid();
  } else if (plan.definition.kind === 'inventory_item') {
    const idempotencyKey = `quest-inventory-${prefix.slice(0, 40)}`;
    const sourceReference = {
      issuer: 'proxima.quest-progression',
      entitlement_id: plan.intent.entitlementId,
      subject_id: plan.intent.subjectId,
      scope_id: plan.intent.scopeId,
      goal_id: plan.intent.goalId,
      completion_id: plan.intent.completionId,
      reference: plan.intent.reference,
      intent_idempotency_key: plan.intent.idempotencyKey,
      reward_catalog_id: plan.catalogId,
      reward_catalog_version: plan.catalogVersion,
      reward_definition_revision: plan.definition.revision,
    };
    const request = {
      schema_version: '1',
      idempotency_key: idempotencyKey,
      account_id: plan.accountId,
      item: {
        instance_id: sha256(`quest-reward-item|${prefix}`).slice(0, 32),
        definition_id: plan.definition.definition_id,
        quantity: plan.definition.quantity,
      },
      source_reference: sourceReference,
    };
    if (plan.grant.kind !== 'inventory_item'
      || plan.grant.sourceReference !== `quest-inventory-source-${sha256(plan.intent.entitlementId)}`
      || plan.grant.idempotencyKey !== idempotencyKey
      || canonical(plan.grant.request) !== canonical(request)) invalid();
  } else {
    invalid();
  }
}

function decodeEntry(ledgerRow, outboxRow) {
  if (!ledgerRow || !outboxRow || ledgerRow.entitlement_id !== outboxRow.entitlement_id) invalid();
  const plan = decode(ledgerRow.record_json);
  assertPlan(plan);
  const request = decode(outboxRow.request_json);
  const authorityReceipt = outboxRow.authority_receipt_json === null
    ? null : decode(outboxRow.authority_receipt_json);
  const receipt = ledgerRow.receipt_json === null ? null : decode(ledgerRow.receipt_json);
  if (authorityReceipt) {
    const grant = authorityReceipt.grant;
    if (!grant || typeof grant !== 'object' || Array.isArray(grant)) invalid();
    if (authorityReceipt.kind === 'currency') {
      if (!nonempty(authorityReceipt.operationId)
        || grant.accountId !== plan.accountId
        || grant.currencyId !== plan.definition.currency_id
        || grant.amountMinor !== plan.definition.amount_minor
        || grant.policyId !== plan.definition.policy_id
        || grant.policyRevision !== plan.definition.policy_revision
        || grant.sourceReference !== plan.grant.request.source_reference
        || !Number.isSafeInteger(grant.balanceAfterMinor)
        || grant.balanceAfterMinor < grant.amountMinor
        || !nonempty(grant.authorityId)) invalid();
    } else if (authorityReceipt.kind === 'inventory_item') {
      if (!nonempty(authorityReceipt.operationId)
        || grant.accountId !== plan.accountId
        || grant.instanceId !== plan.grant.request.item.instance_id
        || grant.definitionId !== plan.definition.definition_id
        || grant.quantity !== plan.definition.quantity || grant.revision !== 1
        || !nonempty(grant.ownershipRevision)
        || canonical(grant.location) !== canonical({ kind: 'account' })
        || !nonempty(grant.authorityId)) invalid();
    } else {
      invalid();
    }
  }
  const expectedReceipt = {
    accepted: true,
    entitlementId: plan.intent.entitlementId,
    receiptRef: plan.receiptRef,
    subjectId: plan.intent.subjectId,
    scopeId: plan.intent.scopeId,
    goalId: plan.intent.goalId,
    completionId: plan.intent.completionId,
    reference: plan.intent.reference,
    idempotencyKey: plan.intent.idempotencyKey,
    rewardCatalogId: plan.catalogId,
    rewardCatalogVersion: plan.catalogVersion,
    rewardDefinitionRevision: plan.definition.revision,
    payloadDigest: plan.payloadDigest,
    authorityReceipt,
  };
  if (plan.intent.entitlementId !== ledgerRow.entitlement_id
    || plan.payloadDigest !== ledgerRow.payload_digest
    || outboxRow.source_reference !== plan.grant.sourceReference
    || outboxRow.idempotency_key !== plan.grant.idempotencyKey
    || canonical(request) !== canonical(plan.grant.request)
    || (outboxRow.status === 'PENDING' && authorityReceipt !== null)
    || (outboxRow.status !== 'PENDING' && authorityReceipt === null)
    || (ledgerRow.status === 'PENDING' && (receipt !== null || outboxRow.status === 'DELIVERED'))
    || (ledgerRow.status === 'DELIVERED'
      && (!receipt || canonical(receipt) !== canonical(expectedReceipt)
        || receipt.receiptRef !== ledgerRow.receipt_ref
        || outboxRow.status !== 'DELIVERED'))) invalid();
  return {
    ...plan,
    status: ledgerRow.status,
    grantStatus: outboxRow.status,
    authorityReceipt,
    receipt,
  };
}

export function createLocalQuestRewardOwnerStore(filename, { busyTimeoutMs = 1000 } = {}) {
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
  const ensureOpen = () => { if (closed) throw new Error('local quest reward store is closed'); };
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
      return { type: 'table', name: match[1].toLowerCase(), sql: normalizedSql(statement) };
    }).sort((left, right) => left.name.localeCompare(right.name));
    if (one('PRAGMA application_id').application_id !== APPLICATION_ID
      || one('PRAGMA user_version').user_version !== SCHEMA_VERSION
      || objects.length !== expected.length
      || objects.some((object, index) => object.type !== expected[index].type
        || object.name !== expected[index].name
        || normalizedSql(object.sql ?? '') !== expected[index].sql)) invalid();
  }

  function validate() {
    checkSchema();
    const integrity = all('PRAGMA integrity_check');
    if (integrity.length !== 1 || integrity[0].integrity_check !== 'ok'
      || all('PRAGMA foreign_key_check').length) invalid();
    const ledger = all('SELECT * FROM quest_reward_ledger ORDER BY entitlement_id');
    const outbox = all('SELECT * FROM quest_reward_outbox ORDER BY entitlement_id');
    if (ledger.length !== outbox.length) invalid();
    for (let index = 0; index < ledger.length; index += 1) {
      decodeEntry(ledger[index], outbox[index]);
    }
  }

  function lookup(sql, ...args) {
    const row = one(sql, ...args);
    if (!row) return null;
    const outbox = one('SELECT * FROM quest_reward_outbox WHERE entitlement_id = ?', row.entitlement_id);
    return decodeEntry(row, outbox);
  }

  function view(writable, valid = () => true, snapshot = null) {
    const check = () => {
      if (!snapshot) ensureOpen();
      if (!valid()) throw new Error('quest reward transaction view expired');
    };
    const read = (fn) => (...args) => { check(); return fn(...args); };
    const write = (fn) => read((...args) => {
      if (!writable) throw new Error('read-only quest reward store view');
      return fn(...args);
    });
    const getByEntitlement = (entitlementId) => snapshot
      ? snapshot.get(entitlementId) ?? null
      : lookup('SELECT * FROM quest_reward_ledger WHERE entitlement_id = ?', entitlementId);
    const getByReceiptRef = (receiptRef) => snapshot
      ? [...snapshot.values()].find((entry) => entry.receipt?.receiptRef === receiptRef) ?? null
      : lookup('SELECT * FROM quest_reward_ledger WHERE receipt_ref = ?', receiptRef);
    const getBySourceReference = (sourceReference) => snapshot
      ? [...snapshot.values()].find((entry) => entry.grant.sourceReference === sourceReference) ?? null
      : lookup('SELECT * FROM quest_reward_ledger WHERE entitlement_id = (SELECT entitlement_id FROM quest_reward_outbox WHERE source_reference = ?)',
        sourceReference);

    return {
      getByEntitlement: read(getByEntitlement),
      getByReceiptRef: read(getByReceiptRef),
      getBySourceReference: read(getBySourceReference),
      prepare: write((plan) => {
        assertPlan(plan);
        const existing = getByEntitlement(plan.intent.entitlementId);
        if (existing) {
          if (existing.payloadDigest !== plan.payloadDigest) throw new Error('quest reward plan conflict');
          return existing;
        }
        run(`INSERT INTO quest_reward_ledger
          (entitlement_id, payload_digest, status, receipt_ref, receipt_json, record_json)
          VALUES (?, ?, 'PENDING', NULL, NULL, ?)`,
        plan.intent.entitlementId, plan.payloadDigest, encode(plan));
        run(`INSERT INTO quest_reward_outbox
          (entitlement_id, source_reference, idempotency_key, status, authority_receipt_json, request_json)
          VALUES (?, ?, ?, 'PENDING', NULL, ?)`,
        plan.intent.entitlementId, plan.grant.sourceReference, plan.grant.idempotencyKey,
        encode(plan.grant.request));
        return getByEntitlement(plan.intent.entitlementId);
      }),
      markGrantVerified: write((entitlementId, authorityReceipt) => {
        if (!nonempty(entitlementId) || !authorityReceipt
          || !['currency', 'inventory_item'].includes(authorityReceipt.kind)) invalid();
        const existing = getByEntitlement(entitlementId);
        if (!existing) throw new Error('quest reward intent not prepared');
        if (existing.grantStatus !== 'PENDING') {
          if (canonical(existing.authorityReceipt) !== canonical(authorityReceipt)) {
            throw new Error('conflicting quest reward authority receipt');
          }
          return existing;
        }
        run(`UPDATE quest_reward_outbox
          SET status = 'VERIFIED', authority_receipt_json = ?
          WHERE entitlement_id = ? AND status = 'PENDING'`,
        encode(authorityReceipt), entitlementId);
        return getByEntitlement(entitlementId);
      }),
      complete: write((entitlementId, receipt) => {
        if (!nonempty(entitlementId) || !receipt || receipt.accepted !== true
          || receipt.entitlementId !== entitlementId || !nonempty(receipt.receiptRef)) invalid();
        const existing = getByEntitlement(entitlementId);
        if (!existing) throw new Error('quest reward intent not prepared');
        if (existing.status === 'DELIVERED') {
          if (canonical(existing.receipt) !== canonical(receipt)) {
            throw new Error('conflicting quest reward receipt');
          }
          return existing;
        }
        if (existing.grantStatus !== 'VERIFIED') throw new Error('quest reward grant is not verified');
        run(`UPDATE quest_reward_ledger
          SET status = 'DELIVERED', receipt_ref = ?, receipt_json = ?
          WHERE entitlement_id = ? AND status = 'PENDING'`,
        receipt.receiptRef, encode(receipt), entitlementId);
        run(`UPDATE quest_reward_outbox SET status = 'DELIVERED'
          WHERE entitlement_id = ? AND status = 'VERIFIED'`, entitlementId);
        return getByEntitlement(entitlementId);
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
      if (active) throw new Error('nested quest reward transactions are unsupported');
      if (typeof callback !== 'function') throw new TypeError('transaction callback is required');
      db.exec('BEGIN IMMEDIATE');
      active = true;
      try {
        validate();
        const result = callback(view(true, () => active));
        if (result && typeof result.then === 'function') {
          throw new TypeError('asynchronous quest reward transactions are unsupported');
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
      if (active) throw new Error('cannot open a quest reward read during a transaction');
      db.exec('BEGIN');
      try {
        validate();
        const entries = new Map();
        for (const row of all('SELECT * FROM quest_reward_ledger ORDER BY entitlement_id')) {
          const outbox = one('SELECT * FROM quest_reward_outbox WHERE entitlement_id = ?', row.entitlement_id);
          entries.set(row.entitlement_id, decodeEntry(row, outbox));
        }
        db.exec('COMMIT');
        return view(false, () => true, entries);
      } catch (error) {
        rollback();
        throw error;
      }
    },
    close() {
      if (closed) return;
      if (active) throw new Error('cannot close quest reward store during a transaction');
      db.close();
      closed = true;
    },
  };
}

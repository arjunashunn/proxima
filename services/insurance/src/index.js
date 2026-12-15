import { createHash } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const validId = value => typeof value === 'string' && ID.test(value);
const hash = value => createHash('sha256').update(value).digest('hex');
const canonical = value => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort().map(key => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
};
const exact = (value, fields) => value && typeof value === 'object' && !Array.isArray(value)
  && [Object.prototype, null].includes(Object.getPrototypeOf(value))
  && Reflect.ownKeys(value).length === fields.length
  && fields.every(key => Object.hasOwn(value, key)
    && Object.hasOwn(Object.getOwnPropertyDescriptor(value, key), 'value'));
const fingerprint = value => hash(canonical(value));
const policyId = key => `ins_${hash(key).slice(0, 40)}`;
const pending = (reason, policy_id) => ({ status: 'PENDING', reason, ...(policy_id ? { policy_id } : {}) });
const copy = value => structuredClone(value);

function requestInput(input) {
  if (!exact(input, ['idempotency_key', 'instance_id', 'expected_revision'])
    || !validId(input.idempotency_key) || !validId(input.instance_id)
    || !Number.isSafeInteger(input.expected_revision) || input.expected_revision < 1) {
    throw new TypeError('invalid insurance request');
  }
  return { idempotency_key: input.idempotency_key, instance_id: input.instance_id,
    expected_revision: input.expected_revision };
}

function quoteInput(quote) {
  if (!exact(quote, ['currency_id', 'policy_id', 'policy_revision', 'amount_minor'])
    || !validId(quote.currency_id) || !validId(quote.policy_id) || !validId(quote.policy_revision)
    || quote.policy_revision.length > 64
    || !Number.isSafeInteger(quote.amount_minor) || quote.amount_minor < 1) {
    throw new TypeError('invalid insurance premium');
  }
  return copy(quote);
}

function validEconomyReceipt(receipt, request, authorityId) {
  const digest = fingerprint({ ...request, direction: 'DEBIT', authority_id: authorityId });
  return exact(receipt, ['ok', 'replayed', 'operation_id', 'status', 'code', 'account_id',
    'currency_id', 'amount_minor', 'balance_minor', 'policy_id', 'policy_revision', 'payload_digest'])
    && receipt.operation_id === `eco_${hash(`${request.idempotency_key}|${digest}`).slice(0, 40)}`
    && receipt.payload_digest === digest && receipt.account_id === request.account_id
    && receipt.currency_id === request.currency_id && receipt.amount_minor === request.amount_minor
    && receipt.policy_id === request.policy_id && receipt.policy_revision === request.policy_revision
    && typeof receipt.replayed === 'boolean' && Number.isSafeInteger(receipt.balance_minor)
    && receipt.balance_minor >= 0
    && ((receipt.status === 'COMMITTED' && receipt.ok === true && receipt.code === null)
      || (receipt.status === 'REJECTED' && receipt.ok === false && validId(receipt.code)));
}

// The database stores the outbox before any participant is called. A participant must
// deduplicate by policy_id and independently verify its own durable receipts.
export function createInsuranceService({ filename, authenticator, authorizer, quote,
  custody, economy, economyVerifier, economyCredential, economyPrincipalId }) {
  if (typeof filename !== 'string' || !filename.trim() || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('persistent insurance filename required');
  }
  if (typeof authenticator?.authenticate !== 'function' || typeof authorizer?.authorize !== 'function'
    || typeof quote !== 'function' || typeof economy?.apply !== 'function'
    || typeof economyVerifier?.verify !== 'function'
    || typeof economyCredential !== 'string' || !economyCredential || !validId(economyPrincipalId)
    || ['reserve', 'verifyReservation', 'release', 'verifyRelease', 'resolve', 'verifyResolution']
      .some(method => typeof custody?.[method] !== 'function')) {
    throw new TypeError('authenticated economy, quote, and authoritative custody ports required');
  }
  const db = new DatabaseSync(filename, { allowExtension: false });
  try {
    db.exec('PRAGMA busy_timeout = 5000; PRAGMA foreign_keys = ON; PRAGMA synchronous = FULL;');
    db.exec('BEGIN IMMEDIATE');
    const app = db.prepare('PRAGMA application_id').get().application_id;
    const version = db.prepare('PRAGMA user_version').get().user_version;
    if (app === 0 && version === 0
      && db.prepare("SELECT count(*) AS n FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").get().n === 0) {
      db.exec(`
        CREATE TABLE insurance_policies (
          policy_id TEXT PRIMARY KEY, request_key TEXT NOT NULL UNIQUE,
          request_digest TEXT NOT NULL, account_id TEXT NOT NULL, actor_id TEXT NOT NULL,
          instance_id TEXT NOT NULL, request_json TEXT NOT NULL CHECK(json_valid(request_json)),
          premium_json TEXT NOT NULL CHECK(json_valid(premium_json)),
          state TEXT NOT NULL CHECK(state IN ('RESERVING','CHARGING','RELEASING','ACTIVE','RETURNED','FORFEITED','REJECTED')),
          reservation_json TEXT CHECK(reservation_json IS NULL OR json_valid(reservation_json)),
          economy_json TEXT CHECK(economy_json IS NULL OR json_valid(economy_json)),
          resolution_json TEXT CHECK(resolution_json IS NULL OR json_valid(resolution_json))
        ) STRICT;
        CREATE UNIQUE INDEX insurance_live_item ON insurance_policies(instance_id)
          WHERE state IN ('RESERVING','CHARGING','RELEASING','ACTIVE');
        PRAGMA application_id = 1346982739; PRAGMA user_version = 1;
      `);
    } else if (app !== 1346982739 || version !== 1) {
      throw new Error('unrecognized insurance database');
    }
    if (db.prepare('PRAGMA quick_check').get().quick_check !== 'ok') throw new Error('corrupt insurance database');
    db.exec('COMMIT');
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch { /* no transaction */ }
    db.close();
    throw error;
  }
  let closed = false;
  const get = id => db.prepare('SELECT * FROM insurance_policies WHERE policy_id = ?').get(id);
  const view = row => ({
    policy_id: row.policy_id, account_id: row.account_id, instance_id: row.instance_id,
    state: row.state,
    ...(row.resolution_json ? { resolution: JSON.parse(row.resolution_json) } : {}),
  });
  const transition = (id, from, to, column, value) => {
    const allowed = { reservation_json: 1, economy_json: 1, resolution_json: 1 };
    if (!allowed[column]) throw new Error('invalid insurance transition');
    db.prepare(`UPDATE insurance_policies SET state = ?, ${column} = ? WHERE policy_id = ? AND state = ?`)
      .run(to, JSON.stringify(value), id, from);
  };
  const charge = row => {
    const premium = JSON.parse(row.premium_json);
    return { schema_version: '1', idempotency_key: `${row.policy_id}:premium`,
      account_id: row.account_id, ...premium, source_reference: `insurance:${row.policy_id}` };
  };
  const participant = row => ({ policy_id: row.policy_id, account_id: row.account_id,
    instance_id: row.instance_id, expected_revision: JSON.parse(row.request_json).expected_revision });

  async function principalFor(credential, action, accountId) {
    try {
      const principal = await authenticator.authenticate(credential);
      if (!principal || principal.trusted !== true || !validId(principal.id)
        || !validId(principal.kind) || (action === 'ISSUE' && principal.account_id !== accountId)) return null;
      const decision = await authorizer.authorize({ principal: copy(principal), action, account_id: accountId });
      return decision?.allowed === true ? principal : null;
    } catch { return null; }
  }

  async function advance(id, resolve) {
    for (let steps = 0; steps < 5; steps++) {
      const row = get(id);
      if (!row) return { status: 'NOT_FOUND' };
      const subject = participant(row);
      if (row.state === 'RESERVING') {
        let receipt;
        try {
          receipt = await custody.reserve(copy(subject));
          if (!receipt || await custody.verifyReservation(copy(subject), copy(receipt)) !== true) {
            return pending('RESERVATION_UNVERIFIED', id);
          }
        } catch { return pending('RESERVATION_UNAVAILABLE', id); }
        transition(id, 'RESERVING', 'CHARGING', 'reservation_json', receipt);
      } else if (row.state === 'CHARGING') {
        try {
          if (await custody.verifyReservation(copy(subject), JSON.parse(row.reservation_json)) !== true) {
            return pending('RESERVATION_UNVERIFIED', id);
          }
        } catch { return pending('RESERVATION_UNAVAILABLE', id); }
        let receipt;
        try { receipt = await economy.apply(economyCredential, charge(row)); }
        catch { return pending('PREMIUM_UNCERTAIN', id); }
        if (!validEconomyReceipt(receipt, charge(row), economyPrincipalId)) {
          const current = get(id);
          if (current.state !== 'CHARGING') continue;
          return pending('PREMIUM_UNVERIFIED', id);
        }
        try {
          if (await economyVerifier.verify({ request: charge(row), receipt: copy(receipt) }) !== true) {
            return pending('PREMIUM_UNVERIFIED', id);
          }
        } catch { return pending('PREMIUM_VERIFICATION_UNAVAILABLE', id); }
        transition(id, 'CHARGING', receipt.status === 'COMMITTED' ? 'ACTIVE' : 'RELEASING', 'economy_json', receipt);
      } else if (row.state === 'RELEASING') {
        const premiumReceipt = JSON.parse(row.economy_json);
        try {
          if (!validEconomyReceipt(premiumReceipt, charge(row), economyPrincipalId)
            || premiumReceipt.status !== 'REJECTED'
            || await economyVerifier.verify({ request: charge(row), receipt: copy(premiumReceipt) }) !== true) {
            return pending('PREMIUM_UNVERIFIED', id);
          }
        } catch { return pending('PREMIUM_VERIFICATION_UNAVAILABLE', id); }
        let receipt;
        try {
          receipt = await custody.release(copy(subject), JSON.parse(row.reservation_json));
          if (!receipt || await custody.verifyRelease(copy(subject), copy(receipt)) !== true) {
            return pending('RELEASE_UNVERIFIED', id);
          }
        } catch { return pending('RELEASE_UNAVAILABLE', id); }
        transition(id, 'RELEASING', 'REJECTED', 'resolution_json', receipt);
      } else if (row.state === 'ACTIVE' && resolve) {
        let receipt;
        try {
          receipt = await custody.resolve(copy(subject), JSON.parse(row.reservation_json));
          if (!exact(receipt, ['state', 'policy_id', 'account_id', 'instance_id', 'raid_instance_id', 'evidence_id'])
            || !['RETURNED', 'FORFEITED'].includes(receipt.state)
            || receipt.policy_id !== subject.policy_id || receipt.account_id !== subject.account_id
            || receipt.instance_id !== subject.instance_id || !validId(receipt.raid_instance_id)
            || !validId(receipt.evidence_id)
            || await custody.verifyResolution(copy(subject), copy(receipt)) !== true) {
            return pending('RESOLUTION_UNVERIFIED', id);
          }
        } catch { return pending('RESOLUTION_UNAVAILABLE', id); }
        transition(id, 'ACTIVE', receipt.state, 'resolution_json', receipt);
      } else return { status: row.state, policy: view(row) };
    }
    return pending('RETRY_REQUIRED', id);
  }

  return Object.freeze({
    async issue(credential, input) {
      const request = requestInput(input);
      let raw;
      try { raw = await authenticator.authenticate(credential); } catch { return { status: 'UNAUTHORIZED' }; }
      if (!raw || !validId(raw.account_id)) return { status: 'UNAUTHORIZED' };
      const principal = await principalFor(credential, 'ISSUE', raw.account_id);
      if (!principal || principal.id !== raw.id) return { status: 'UNAUTHORIZED' };
      const requestDigest = fingerprint({ request, account_id: principal.account_id, actor_id: principal.id });
      const id = policyId(request.idempotency_key);
      let row = get(id);
      if (row && row.request_digest !== requestDigest) return { status: 'IDEMPOTENCY_CONFLICT' };
      if (!row) {
        let premium;
        try { premium = quoteInput(await quote({ account_id: principal.account_id, instance_id: request.instance_id })); }
        catch { return pending('QUOTE_UNAVAILABLE'); }
        try {
          db.prepare(`INSERT INTO insurance_policies(policy_id, request_key, request_digest, account_id, actor_id,
            instance_id, request_json, premium_json, state) VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'RESERVING')`)
            .run(id, request.idempotency_key, requestDigest, principal.account_id, principal.id, request.instance_id,
              JSON.stringify(request), JSON.stringify(premium));
        } catch (error) {
          row = get(id);
          if (!row) {
            if (error.code === 'ERR_SQLITE_ERROR' && /UNIQUE constraint failed/.test(error.message)) {
              return { status: 'ITEM_ALREADY_COVERED' };
            }
            throw error;
          }
          if (row.request_digest !== requestDigest) return { status: 'IDEMPOTENCY_CONFLICT' };
        }
      }
      return advance(id, false);
    },
    async reconcile(credential, id) {
      if (!validId(id)) throw new TypeError('invalid policy id');
      const row = get(id);
      if (!row) return { status: 'NOT_FOUND' };
      if (!await principalFor(credential, 'RECONCILE', row.account_id)) return { status: 'UNAUTHORIZED' };
      return advance(id, true);
    },
    async listPending(credential, accountId) {
      if (!validId(accountId)) throw new TypeError('invalid account id');
      if (!await principalFor(credential, 'RECONCILE', accountId)) return { status: 'UNAUTHORIZED' };
      return { status: 'OK', policies: db.prepare(`SELECT * FROM insurance_policies
        WHERE account_id = ? AND state IN ('RESERVING','CHARGING','RELEASING','ACTIVE')
        ORDER BY policy_id`).all(accountId).map(view) };
    },
    // Install only in Economy's trusted composition; never expose over a player API.
    authorizePremium({ principal, operation }) {
      if (principal?.id !== economyPrincipalId || operation?.direction !== 'DEBIT'
        || typeof operation.source_reference !== 'string'
        || !operation.source_reference.startsWith('insurance:')) return { allowed: false };
      const row = get(operation.source_reference.slice('insurance:'.length));
      if (!row || row.state !== 'CHARGING') return { allowed: false };
      const expected = charge(row);
      const keys = ['schema_version', 'idempotency_key', 'account_id', 'currency_id', 'policy_id',
        'policy_revision', 'amount_minor', 'source_reference'];
      return { allowed: keys.every(key => operation[key] === expected[key]) };
    },
    close() { if (!closed) { db.close(); closed = true; } },
  });
}

import { sha256 } from './adapters.js';

export const SUPPORTED_SCHEMA_VERSIONS = Object.freeze(['1']);
export const SUBMIT_PERMISSION = 'raid.result.submit';
export const OUTCOMES = Object.freeze(['EXTRACTED', 'DIED', 'MISSING']);
export const STATES = Object.freeze(['PENDING', 'COMMITTED', 'REJECTED', 'RECONCILING', 'REVERSED']);

const isId = (v) => typeof v === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(v);

export function canonicalize(v) {
  if (Array.isArray(v)) return `[${v.map(canonicalize).join(',')}]`;
  if (v && typeof v === 'object') {
    return `{${Object.keys(v).sort().map((k) => `${JSON.stringify(k)}:${canonicalize(v[k])}`).join(',')}}`;
  }
  return JSON.stringify(v);
}

export function validateResult(r) {
  const errors = [];
  if (!r || typeof r !== 'object' || Array.isArray(r)) return ['result must be an object'];
  for (const f of ['raid_id', 'raid_instance_id', 'account_id', 'character_id', 'server_id', 'idempotency_key']) {
    if (!isId(r[f])) errors.push(`${f} invalid`);
  }
  if (!OUTCOMES.includes(r.outcome)) errors.push('outcome invalid');
  if (!Number.isSafeInteger(r.server_sequence) || r.server_sequence < 0) errors.push('server_sequence invalid');
  if (!Array.isArray(r.loot)) errors.push('loot must be an array');
  else {
    const seen = new Set();
    for (const it of r.loot) {
      if (!it || !isId(it.item_id) || !isId(it.definition_id)
        || !Number.isSafeInteger(it.quantity) || it.quantity < 1) errors.push('loot item invalid');
      else if (seen.has(it.item_id)) errors.push(`duplicate loot item ${it.item_id}`);
      else seen.add(it.item_id);
    }
    if (r.outcome !== 'EXTRACTED' && r.loot.length > 0) errors.push('loot only valid for EXTRACTED outcome');
  }
  return errors;
}

export function createSettlementService({ store, clock, ids, authenticator, supportedVersions = SUPPORTED_SCHEMA_VERSIONS }) {
  for (const [n, p] of Object.entries({ store, clock, ids, authenticator })) {
    if (!p) throw new Error(`missing port: ${n}`);
  }

  const audit = (tx, event, fields) => tx.appendAudit({ at: clock.now(), event, ...fields });

  const reject = (code, detail, auditFields) => {
    store.transaction((tx) => audit(tx, 'SETTLEMENT_REJECTED', { code, ...auditFields }));
    return { ok: false, code, detail };
  };

  const receipt = (rec, replayed) => ({
    ok: true,
    replayed,
    settlement_id: rec.settlement_id,
    state: rec.state,
    reason: rec.reason ?? null,
    payload_digest: rec.payload_digest,
  });

  function settleRaidResult(credential, result, idempotencyKey) {
    const principal = authenticator.authenticate(credential);
    if (!principal) return reject('UNAUTHENTICATED', 'submitter not authenticated', { submitter: null });
    const sub = principal.id;
    if (principal.trusted !== true || principal.kind !== 'dedicated_server'
      || !Array.isArray(principal.permissions) || !principal.permissions.includes(SUBMIT_PERMISSION)) {
      return reject('FORBIDDEN', 'submitter not trusted to submit results', { submitter: sub });
    }
    if (!isId(idempotencyKey)) return reject('INVALID_IDEMPOTENCY_KEY', 'idempotency key required', { submitter: sub });
    const version = result && typeof result === 'object' ? result.schema_version : undefined;
    if (typeof version !== 'string' || !supportedVersions.includes(version)) {
      return reject('UNSUPPORTED_SCHEMA_VERSION', 'unknown schema version', { submitter: sub, idempotency_key: idempotencyKey, schema_version: String(version) });
    }
    const errors = validateResult(result);
    if (errors.length) return reject('INVALID_RESULT', errors.join('; '), { submitter: sub, idempotency_key: idempotencyKey });
    if (result.idempotency_key !== idempotencyKey) {
      return reject('IDEMPOTENCY_KEY_MISMATCH', 'key does not match result', { submitter: sub, idempotency_key: idempotencyKey });
    }
    if (result.server_id !== sub) {
      return reject('IDENTITY_MISMATCH', 'result server_id differs from authenticated submitter', { submitter: sub, idempotency_key: idempotencyKey });
    }

    const { idempotency_key: _k, ...payload } = result;
    const digest = sha256(canonicalize(payload));
    const pkey = `${result.raid_instance_id}|${result.account_id}`;

    return store.transaction((tx) => {
      const base = { submitter: sub, idempotency_key: idempotencyKey, payload_digest: digest };
      const prior = tx.getIdempotency(idempotencyKey);
      if (prior) {
        if (prior.payload_digest === digest) {
          audit(tx, 'SETTLEMENT_REPLAYED', { ...base, settlement_id: prior.settlement_id });
          return receipt(tx.getSettlement(prior.settlement_id), true);
        }
        tx.quarantine({ at: clock.now(), reason: 'IDEMPOTENCY_KEY_CONFLICT', ...base, original_digest: prior.payload_digest, settlement_id: prior.settlement_id });
        audit(tx, 'SETTLEMENT_QUARANTINED', { ...base, code: 'CONFLICTING_RESULT', settlement_id: prior.settlement_id });
        return { ok: false, code: 'CONFLICTING_RESULT', detail: 'idempotency key already bound to a different payload' };
      }
      const boundId = tx.findByParticipant(pkey);
      if (boundId) {
        const bound = tx.getSettlement(boundId);
        const conflicting = bound.payload_digest !== digest;
        if (conflicting) {
          tx.quarantine({ at: clock.now(), reason: 'PARTICIPANT_RESULT_CONFLICT', ...base, original_digest: bound.payload_digest, settlement_id: boundId });
        }
        audit(tx, conflicting ? 'SETTLEMENT_QUARANTINED' : 'SETTLEMENT_REJECTED', { ...base, code: 'DUPLICATE_RESULT', settlement_id: boundId });
        return { ok: false, code: 'DUPLICATE_RESULT', detail: 'participant already has a result for this raid instance' };
      }

      const settlementId = ids.next('stl');
      const rec = {
        settlement_id: settlementId,
        idempotency_key: idempotencyKey,
        payload_digest: digest,
        result_schema_version: version,
        raid_id: result.raid_id,
        raid_instance_id: result.raid_instance_id,
        account_id: result.account_id,
        character_id: result.character_id,
        server_id: result.server_id,
        server_sequence: result.server_sequence,
        outcome: result.outcome,
        loot: result.loot,
        state: 'PENDING',
        reason: null,
        created_at: clock.now(),
        updated_at: null,
      };
      tx.putIdempotency(idempotencyKey, { payload_digest: digest, settlement_id: settlementId });
      tx.bindParticipant(pkey, settlementId);
      audit(tx, 'SETTLEMENT_RECEIVED', { ...base, settlement_id: settlementId });

      const owned = result.loot.find((it) => tx.itemOwner(it.item_id) !== undefined);
      if (owned) {
        rec.state = 'REJECTED';
        rec.reason = 'ITEM_ALREADY_OWNED';
        tx.quarantine({ at: clock.now(), reason: 'ITEM_ALREADY_OWNED', ...base, settlement_id: settlementId, item_id: owned.item_id });
      } else {
        if (result.loot.length) tx.grantItems(result.account_id, result.loot, settlementId);
        rec.state = 'COMMITTED';
      }
      rec.updated_at = clock.now();
      tx.putSettlement(rec);
      audit(tx, rec.state === 'COMMITTED' ? 'SETTLEMENT_COMMITTED' : 'SETTLEMENT_REJECTED', { ...base, settlement_id: settlementId, code: rec.reason });
      return receipt(rec, false);
    });
  }

  function lookupSettlement(settlementId) {
    return store.read().getSettlement(settlementId) ?? null;
  }

  // Deterministic: no clock/ids, sorted output, digest over the canonical body.
  function reconcile() {
    const tx = store.read();
    const settlements = tx.listSettlements().sort((a, b) => (a.settlement_id < b.settlement_id ? -1 : 1));
    const inventories = new Map(tx.listInventories());
    const counts = Object.fromEntries(STATES.map((s) => [s, 0]));
    const discrepancies = [];
    const expectedItems = new Map();

    for (const s of settlements) {
      counts[s.state] = (counts[s.state] ?? 0) + 1;
      if (s.state === 'PENDING' || s.state === 'RECONCILING') {
        discrepancies.push({ settlement_id: s.settlement_id, type: 'UNRESOLVED_STATE', state: s.state });
      }
      if (s.state === 'COMMITTED') {
        for (const it of s.loot) expectedItems.set(it.item_id, { account_id: s.account_id, settlement_id: s.settlement_id, quantity: it.quantity });
      }
    }
    const actualItems = new Map();
    for (const [accountId, items] of inventories) {
      for (const it of items) actualItems.set(it.item_id, { account_id: accountId, settlement_id: it.settlement_id, quantity: it.quantity });
    }
    for (const [itemId, e] of expectedItems) {
      const a = actualItems.get(itemId);
      if (!a) discrepancies.push({ settlement_id: e.settlement_id, type: 'MISSING_GRANT', item_id: itemId });
      else if (a.account_id !== e.account_id || a.quantity !== e.quantity) {
        discrepancies.push({ settlement_id: e.settlement_id, type: 'GRANT_MISMATCH', item_id: itemId });
      }
    }
    for (const [itemId, a] of actualItems) {
      if (!expectedItems.has(itemId)) discrepancies.push({ settlement_id: a.settlement_id ?? null, type: 'UNSETTLED_ITEM', item_id: itemId });
    }
    discrepancies.sort((x, y) => canonicalize(x) < canonicalize(y) ? -1 : 1);

    const body = {
      totals: { settlements: settlements.length, ...counts, quarantined: tx.listQuarantine().length, audit_entries: tx.listAudit().length },
      settlements: settlements.map((s) => ({ settlement_id: s.settlement_id, state: s.state, reason: s.reason, payload_digest: s.payload_digest })),
      discrepancies,
      consistent: discrepancies.length === 0,
    };
    return { ...body, report_digest: sha256(canonicalize(body)) };
  }

  function verifyAuditChain() {
    let prev = 'GENESIS';
    for (const e of store.read().listAudit()) {
      const { hash, ...body } = e;
      if (body.prev_hash !== prev || sha256(JSON.stringify(body)) !== hash) return false;
      prev = hash;
    }
    return true;
  }

  return {
    settleRaidResult,
    lookupSettlement,
    reconcile,
    verifyAuditChain,
    auditLog: () => store.read().listAudit(),
    quarantined: () => store.read().listQuarantine(),
    // Read-only projection; no write path to inventory is exposed.
    getInventory: (accountId) => store.read().getInventory(accountId),
  };
}

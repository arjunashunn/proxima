import { createHash } from 'node:crypto';

// Ports (duck-typed contracts):
//   Clock:       { now(): string }                       ISO-8601 UTC
//   IdGenerator: { next(prefix): string }
//   Authenticator: { authenticate(credential): Principal | null }
//     Principal = { id, kind: 'dedicated_server' | ..., trusted: boolean, permissions: string[],
//       serverLeaseVersion?: positive safe integer, serverCredentialId?: string }
//     Lease and credential identity must be attested by the authenticator, not the result.
//   Store: { transaction(fn(tx)) } where tx exposes idempotency, settlement, participant,
//     inventory, quarantine and audit operations. The settlement service is the only writer
//     of inventory (grantItems).

export const systemClock = { now: () => new Date().toISOString() };

export function sequentialIds(start = 1) {
  let n = start;
  return { next: (prefix) => `${prefix}_${String(n++).padStart(8, '0')}` };
}

export function fixedClock(startMs = Date.UTC(2026, 0, 1), stepMs = 1000) {
  let t = startMs;
  return { now: () => { const v = new Date(t).toISOString(); t += stepMs; return v; } };
}

// Allow-list authenticator; entries map an opaque credential to a principal.
export function staticAuthenticator(entries) {
  const map = new Map(Object.entries(entries));
  return {
    authenticate(credential) {
      if (typeof credential !== 'string' || !map.has(credential)) return null;
      return map.get(credential);
    },
  };
}

const clone = (v) => (v === undefined ? undefined : structuredClone(v));

export function sha256(text) {
  return createHash('sha256').update(text).digest('hex');
}

// In-memory store. Transactions run on a working copy and commit only on success.
export function createInMemoryStore() {
  let state = {
    idempotency: new Map(),
    settlements: new Map(),
    participants: new Map(),
    inventory: new Map(),
    itemOwners: new Map(),
    quarantine: [],
    audit: [],
  };

  const copy = (s) => ({
    idempotency: new Map([...s.idempotency].map(([k, v]) => [k, clone(v)])),
    settlements: new Map([...s.settlements].map(([k, v]) => [k, clone(v)])),
    participants: new Map(s.participants),
    inventory: new Map([...s.inventory].map(([k, v]) => [k, clone(v)])),
    itemOwners: new Map(s.itemOwners),
    quarantine: clone(s.quarantine),
    audit: clone(s.audit),
  });

  const view = (s) => ({
    getIdempotency: (key) => clone(s.idempotency.get(key)),
    putIdempotency: (key, rec) => { s.idempotency.set(key, clone(rec)); },
    getSettlement: (id) => clone(s.settlements.get(id)),
    putSettlement: (rec) => { s.settlements.set(rec.settlement_id, clone(rec)); },
    findByParticipant: (pkey) => s.participants.get(pkey),
    bindParticipant: (pkey, settlementId) => { s.participants.set(pkey, settlementId); },
    getInventory: (accountId) => clone(s.inventory.get(accountId) ?? []),
    itemOwner: (itemId) => s.itemOwners.get(itemId),
    grantItems: (accountId, items, settlementId) => {
      const inv = s.inventory.get(accountId) ?? [];
      for (const it of items) {
        if (s.itemOwners.has(it.item_id)) throw new Error(`item already owned: ${it.item_id}`);
        inv.push({ ...clone(it), settlement_id: settlementId });
        s.itemOwners.set(it.item_id, accountId);
      }
      s.inventory.set(accountId, inv);
    },
    quarantine: (entry) => { s.quarantine.push(clone(entry)); },
    appendAudit: (entry) => {
      const prev = s.audit.length ? s.audit[s.audit.length - 1].hash : 'GENESIS';
      const body = { seq: s.audit.length + 1, ...entry, prev_hash: prev };
      s.audit.push({ ...body, hash: sha256(JSON.stringify(body)) });
    },
    listSettlements: () => [...s.settlements.values()].map(clone),
    listInventories: () => [...s.inventory].map(([a, v]) => [a, clone(v)]),
    listQuarantine: () => clone(s.quarantine),
    listAudit: () => clone(s.audit),
  });

  return {
    transaction(fn) {
      const work = copy(state);
      const result = fn(view(work));
      state = work;
      return result;
    },
    read: () => view(state),
  };
}

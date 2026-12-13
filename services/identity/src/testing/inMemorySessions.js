import { isDeepStrictEqual } from 'node:util';

/**
 * TEST ONLY. Process-local, synchronous, non-reentrant fixture; no durable/distributed guarantees.
 * No provider verification or session issuance. Seed records must come from test fixtures.
 */
export class InMemoryTestSessions {
  #sessions = new Map();
  #grants = new Map();

  setSession(record) { this.#sessions.set(record.sessionId, structuredClone(record)); }
  resolve(sessionId) { return structuredClone(this.#sessions.get(sessionId) ?? null); }
  revokeSession(sessionId) {
    const s = this.#sessions.get(sessionId);
    if (s) s.sessionState = 'REVOKED';
  }
  revokeGrant(grantId) {
    const g = this.#grants.get(grantId);
    if (g) g.revoked = true;
  }
  registerGrant(claims) {
    if (this.#grants.has(claims.grantId)) return false;
    this.#grants.set(claims.grantId, { claims: structuredClone(claims), used: false, revoked: false });
    return true;
  }
  consumeGrant({ claims, now }) {
    const deny = (reason) => ({ ok: false, reason });
    const g = this.#grants.get(claims.grantId);
    if (!g || !isDeepStrictEqual(g.claims, claims)) return deny('GRANT_INVALID');
    if (g.revoked) return deny('GRANT_REVOKED');
    if (g.used) return deny('GRANT_REPLAYED');
    if (!Number.isSafeInteger(now) || now < claims.issuedAt) return deny('GRANT_INVALID');
    if (now >= claims.expiresAt) return deny('GRANT_EXPIRED');
    const s = this.#sessions.get(claims.sessionId);
    if (!s || s.sessionState === 'REVOKED') return deny('SESSION_REVOKED');
    if (now >= s.expiresAt || s.sessionState === 'EXPIRED') return deny('SESSION_EXPIRED');
    if (s.accountState === 'SUSPENDED') return deny('ACCOUNT_SUSPENDED');
    if (s.schemaVersion !== 1 || s.sessionState !== 'ACTIVE' || s.accountState !== 'ACTIVE' ||
        !Number.isSafeInteger(s.expiresAt) || s.accountId !== claims.accountId ||
        s.characterId !== claims.characterId || s.partyId !== claims.partyId ||
        s.identityRevision !== claims.identityRevision || !s.permissions?.includes('raid:admit')) {
      return deny('IDENTITY_MISMATCH');
    }
    g.used = true;
    return { ok: true };
  }
}

export const SCHEMA_VERSION = 1;
const PURPOSE = 'raid:admit';
const DOMAIN = 'proxima:raid-admission:v1:';
const BINDINGS = [
  'accountId', 'characterId', 'sessionId', 'partyId', 'allocationId',
  'raidInstanceId', 'participantId', 'serverId', 'serverAudience', 'leaseVersion',
  'raidConfigVersion', 'matchmakingPolicyVersion'
];
const CLAIM_KEYS = [
  'schemaVersion', 'grantId', ...BINDINGS, 'identityRevision', 'permissions',
  'issuedAt', 'expiresAt'
];
const ID_KINDS = {
  accountId: 'account', characterId: 'character', sessionId: 'session',
  partyId: 'party', allocationId: 'allocation', raidInstanceId: 'raid',
  participantId: 'participant', serverId: 'server', grantId: 'grant'
};
const object = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
const text = (v) => typeof v === 'string' && v.length > 0 && v.length <= 512 && v.trim() === v;
const time = (v) => Number.isSafeInteger(v) && v >= 0;
const revision = (v) => text(v) || (Number.isSafeInteger(v) && v >= 0);
const reject = (reason) => { throw new IdentityError(reason); };

class IdentityError extends Error {
  constructor(reason) { super(reason); this.reason = reason; }
}

function createSessionCore({ provider, sessions, clock, ids } = {}) {
  for (const [port, methods] of [
    [sessions, ['resolve']], [clock, ['now']], [ids, ['validate']]
  ]) {
    if (methods.some((method) => typeof port?.[method] !== 'function')) {
      throw new TypeError('All documented session identity ports are required');
    }
  }
  if (provider && typeof provider.verify !== 'function') {
    throw new TypeError('All documented session identity ports are required');
  }
  function run(fn) {
    try { return fn(); }
    catch (error) {
      return { ok: false, reason: error instanceof IdentityError ? error.reason : 'IDENTITY_UNAVAILABLE' };
    }
  }
  function now() {
    const value = clock.now();
    if (!time(value)) reject('IDENTITY_UNAVAILABLE');
    return value;
  }
  function schema(value) {
    if (value !== SCHEMA_VERSION) reject('SCHEMA_UNSUPPORTED');
  }
  function id(field, value, nullable = false) {
    if (nullable && value === null) return;
    if (!text(value) || ids.validate(ID_KINDS[field], value) !== true) reject('IDENTITY_MISMATCH');
  }
  function session(sessionId, at) {
    id('sessionId', sessionId);
    const s = sessions.resolve(sessionId);
    if (!object(s)) reject('SESSION_INVALID');
    schema(s.schemaVersion);
    if (s.sessionId !== sessionId) reject('IDENTITY_MISMATCH');
    if (s.sessionState === 'REVOKED') reject('SESSION_REVOKED');
    if (s.sessionState === 'EXPIRED' || (time(s.expiresAt) && s.expiresAt <= at)) reject('SESSION_EXPIRED');
    if (s.sessionState !== 'ACTIVE' || !time(s.expiresAt)) reject('SESSION_INVALID');
    if (s.accountState === 'SUSPENDED') reject('ACCOUNT_SUSPENDED');
    if (s.accountState !== 'ACTIVE') reject('NOT_AUTHORIZED');
    id('accountId', s.accountId);
    id('characterId', s.characterId);
    id('partyId', s.partyId, true);
    if (!revision(s.identityRevision) || !Array.isArray(s.permissions) ||
        !s.permissions.every(text) || !Array.isArray(s.roles) || !s.roles.every(text)) reject('SESSION_INVALID');
    return structuredClone(s);
  }
  function participant(s, expected) {
    if (s.accountId !== expected.accountId) reject('IDENTITY_MISMATCH');
    if (s.characterId !== expected.characterId) reject('CHARACTER_NOT_OWNED');
    if ('partyId' in expected && s.partyId !== expected.partyId) reject('PARTY_NOT_AUTHORIZED');
  }
  function validateProviderEvidence(evidence) {
    return run(() => {
      if (!object(evidence) || evidence.ok !== true) reject('PROVIDER_UNVERIFIED');
      schema(evidence.schemaVersion);
      if (!text(evidence.issuer) || !text(evidence.subject) ||
          !(evidence.tenant === null || text(evidence.tenant)) || !time(evidence.expiresAt)) reject('PROVIDER_UNVERIFIED');
      const at = now();
      if (evidence.expiresAt <= at) reject('PROVIDER_EXPIRED');
      const s = session(evidence.sessionId, at);
      if (!object(s.providerIdentity) || s.providerIdentity.issuer !== evidence.issuer ||
          s.providerIdentity.subject !== evidence.subject || s.providerIdentity.tenant !== evidence.tenant) {
        reject('IDENTITY_MISMATCH');
      }
      return {
        ok: true,
        principal: {
          schemaVersion: SCHEMA_VERSION, accountId: s.accountId, characterId: s.characterId,
          sessionId: s.sessionId, partyId: s.partyId, permissions: [...s.permissions],
          roles: [...s.roles], accountState: s.accountState,
          sessionExpiresAt: Math.min(s.expiresAt, evidence.expiresAt), identityRevision: s.identityRevision
        }
      };
    });
  }
  const publicApi = {
    ...(provider ? {
      validateProviderIdentity(credential) {
        return run(() => validateProviderEvidenceValue(provider.verify(credential)));
      }
    } : {}),

    // Directly matches matchmaking's synchronous identity port, NOT a public authentication endpoint.
    validateParticipant(expected) {
      return run(() => {
        if (!object(expected)) reject('IDENTITY_MISMATCH');
        id('accountId', expected.accountId);
        id('characterId', expected.characterId);
        const s = session(expected.sessionId, now());
        participant(s, expected);
        if (!s.permissions.includes(PURPOSE)) reject('NOT_AUTHORIZED');
        return { ok: true, identityRevision: s.identityRevision };
      });
    }
  };
  function validateProviderEvidenceValue(evidence) {
    const result = validateProviderEvidence(evidence);
    if (!result.ok) reject(result.reason);
    return result;
  }
  return { publicApi, run, now, schema, id, session, participant, validateProviderEvidence };
}

/** Validation only: no admission issuer, signer, grant registry, or allocation authority. */
export function createSessionIdentity(options) {
  if (typeof options?.provider?.verify !== 'function') {
    throw new TypeError('All documented session identity ports are required');
  }
  return createSessionCore(options).publicApi;
}

/**
 * OIDC login boundary. A verified provider subject can only create an application
 * session through the explicitly supplied, existing-account-aware session adapter.
 */
export function createOidcSessionIdentity({ verifier, sessions, clock, ids } = {}) {
  if (typeof verifier?.verify !== 'function' ||
      typeof sessions?.createAuthenticatedSession !== 'function') {
    throw new TypeError('OIDC verifier and authenticated-session creation ports are required');
  }
  const core = createSessionCore({ sessions, clock, ids });
  return {
    validateParticipant: core.publicApi.validateParticipant,
    async authenticateProviderToken(request) {
      try {
        if (!object(request) || Object.keys(request).length !== 2 ||
            !Object.hasOwn(request, 'token') || !Object.hasOwn(request, 'expectedNonce')) {
          reject('PROVIDER_UNVERIFIED');
        }
        const evidence = await verifier.verify(request);
        if (!object(evidence) || evidence.ok !== true || !text(evidence.issuer) ||
            !text(evidence.subject) || !(evidence.tenant === null || text(evidence.tenant)) ||
            !time(evidence.expiresAt)) reject('PROVIDER_UNVERIFIED');
        const sessionId = await sessions.createAuthenticatedSession({
          issuer: evidence.issuer, subject: evidence.subject, tenant: evidence.tenant,
          providerExpiresAt: evidence.expiresAt
        });
        if (!text(sessionId)) reject('IDENTITY_MISMATCH');
        return core.validateProviderEvidence({ ...evidence, sessionId });
      } catch (error) {
        const allowed = ['PROVIDER_UNVERIFIED', 'PROVIDER_REPLAYED', 'PROVIDER_EXPIRED',
          'IDENTITY_MISMATCH', 'SESSION_EXPIRED', 'SESSION_REVOKED', 'ACCOUNT_SUSPENDED',
          'NOT_AUTHORIZED', 'SCHEMA_UNSUPPORTED'];
        return {
          ok: false,
          reason: allowed.includes(error?.reason) ? error.reason :
            error instanceof IdentityError ? error.reason : 'IDENTITY_UNAVAILABLE'
        };
      }
    }
  };
}

export { createOidcProviderVerifier } from './oidcProvider.js';

/**
 * Standalone claim prototype retained for compatibility; do not compose this issuer with matchmaking.
 */
export function createIdentity({ provider, sessions, allocations, signer, clock, ids, config } = {}) {
  if (typeof provider?.verify !== 'function') {
    throw new TypeError('All documented session identity ports are required');
  }
  const core = createSessionCore({ provider, sessions, clock, ids });
  for (const [port, methods] of [
    [sessions, ['registerGrant', 'consumeGrant']], [allocations, ['resolveAdmission']],
    [signer, ['sign', 'verify']], [ids, ['next']]
  ]) {
    if (methods.some((method) => typeof port?.[method] !== 'function')) {
      throw new TypeError('All documented identity admission ports are required');
    }
  }
  if (!object(config) || !Number.isSafeInteger(config.maxGrantTtlMs) || config.maxGrantTtlMs <= 0 ||
      !Array.isArray(config.supportedRaidConfigVersions) || !config.supportedRaidConfigVersions.length ||
      !Array.isArray(config.supportedPolicyVersions) || !config.supportedPolicyVersions.length ||
      !config.supportedRaidConfigVersions.every(revision) || !config.supportedPolicyVersions.every(revision)) {
    throw new TypeError('Explicit positive grant TTL and supported version lists are required');
  }
  const cfg = structuredClone(config);
  const { run, now, schema, id, session, participant } = core;

  function binding(value) {
    if (!object(value)) reject('GRANT_INVALID');
    for (const field of BINDINGS) {
      if (ID_KINDS[field]) id(field, value[field], field === 'partyId');
    }
    if (!text(value.serverAudience) || !Number.isSafeInteger(value.leaseVersion) || value.leaseVersion <= 0) {
      reject('SERVER_MISMATCH');
    }
    if (!cfg.supportedRaidConfigVersions.includes(value.raidConfigVersion) ||
        !cfg.supportedPolicyVersions.includes(value.matchmakingPolicyVersion)) reject('CONFIGURATION_MISMATCH');
  }
  function admission(value, s, at) {
    if (!s.permissions.includes(PURPOSE)) reject('NOT_AUTHORIZED');
    participant(s, value);
    const a = allocations.resolveAdmission(structuredClone(value));
    if (!object(a)) reject('ALLOCATION_INVALID');
    schema(a.schemaVersion);
    if (a.state === 'EXPIRED' || (time(a.expiresAt) && a.expiresAt <= at)) reject('ALLOCATION_EXPIRED');
    if (a.state === 'RELEASED') reject('ALLOCATION_RELEASED');
    if (a.state !== 'ADMISSION_PENDING' || !time(a.expiresAt)) reject('RAID_NOT_ACCEPTING');
    for (const field of BINDINGS) {
      if (a[field] !== value[field]) reject(field.startsWith('server') || field === 'leaseVersion'
        ? 'SERVER_MISMATCH' : 'IDENTITY_MISMATCH');
    }
    if (a.identityRevision !== s.identityRevision) reject('IDENTITY_MISMATCH');
    return a.expiresAt;
  }
  function claim(value) {
    if (!object(value)) reject('GRANT_INVALID');
    schema(value.schemaVersion);
    if (Object.keys(value).length !== CLAIM_KEYS.length ||
        CLAIM_KEYS.some((key) => !Object.hasOwn(value, key))) reject('GRANT_INVALID');
    binding(value);
    id('grantId', value.grantId);
    if (!revision(value.identityRevision) || !Array.isArray(value.permissions) ||
        value.permissions.length !== 1 || value.permissions[0] !== PURPOSE ||
        !time(value.issuedAt) || !time(value.expiresAt) || value.expiresAt <= value.issuedAt ||
        value.expiresAt - value.issuedAt > cfg.maxGrantTtlMs) reject('GRANT_INVALID');
  }
  return {
    ...core.publicApi,
    issueAdmissionClaim(request) {
      return run(() => {
        if (!object(request)) reject('GRANT_INVALID');
        schema(request.schemaVersion);
        binding(request);
        if (!Number.isSafeInteger(request.ttlMs) || request.ttlMs <= 0 ||
            request.ttlMs > cfg.maxGrantTtlMs) reject('GRANT_INVALID');
        const at = now();
        const s = session(request.sessionId, at);
        const allocationExpiry = admission(request, s, at);
        const claims = {
          schemaVersion: SCHEMA_VERSION, grantId: ids.next('grant'),
          ...Object.fromEntries(BINDINGS.map((field) => [field, request[field]])),
          identityRevision: s.identityRevision, permissions: [PURPOSE], issuedAt: at,
          expiresAt: Math.min(at + request.ttlMs, s.expiresAt, allocationExpiry)
        };
        claim(claims);
        const body = Buffer.from(JSON.stringify(claims)).toString('base64url');
        const signature = signer.sign(DOMAIN + body);
        if (!text(signature) || !/^[A-Za-z0-9_-]+$/.test(signature)) reject('GRANT_INVALID');
        if (claims.expiresAt <= now()) reject('GRANT_EXPIRED');
        if (sessions.registerGrant(structuredClone(claims)) !== true) reject('GRANT_INVALID');
        return { ok: true, token: `${body}.${signature}`, expiresAt: claims.expiresAt };
      });
    },

    verifyAdmissionClaim(request) {
      return run(() => {
        if (!object(request) || typeof request.token !== 'string') reject('GRANT_INVALID');
        if (request.token.length > 16384) reject('GRANT_INVALID');
        schema(request.schemaVersion);
        binding(request);
        const parts = request.token.split('.');
        if (parts.length !== 2 || parts.some((part) => !/^[A-Za-z0-9_-]+$/.test(part))) reject('GRANT_INVALID');
        if (signer.verify(DOMAIN + parts[0], parts[1]) !== true) reject('GRANT_INVALID');
        const bytes = Buffer.from(parts[0], 'base64url');
        if (bytes.toString('base64url') !== parts[0]) reject('GRANT_INVALID');
        let claims;
        try { claims = JSON.parse(bytes.toString('utf8')); }
        catch { reject('GRANT_INVALID'); }
        claim(claims);
        for (const field of BINDINGS) {
          if (claims[field] !== request[field]) reject(field.startsWith('server') || field === 'leaseVersion'
            ? 'SERVER_MISMATCH' : 'IDENTITY_MISMATCH');
        }
        const at = now();
        if (claims.issuedAt > at) reject('GRANT_INVALID');
        if (claims.expiresAt <= at) reject('GRANT_EXPIRED');
        const s = session(claims.sessionId, at);
        if (s.identityRevision !== claims.identityRevision) reject('IDENTITY_MISMATCH');
        admission(claims, s, at);
        const consumed = sessions.consumeGrant({ claims: structuredClone(claims), now: now() });
        if (!object(consumed) || consumed.ok !== true) {
          const allowed = ['GRANT_REPLAYED', 'GRANT_REVOKED', 'GRANT_EXPIRED', 'SESSION_REVOKED',
            'SESSION_EXPIRED', 'IDENTITY_MISMATCH', 'ACCOUNT_SUSPENDED'];
          reject(allowed.includes(consumed?.reason) ? consumed.reason : 'GRANT_INVALID');
        }
        return { ok: true, claims };
      });
    }
  };
}

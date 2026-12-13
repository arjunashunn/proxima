import { createLocalJWKSet, errors, jwtVerify } from 'jose';

const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const text = (value, max = 512) => typeof value === 'string' &&
  value.length > 0 && value.length <= max && value.trim() === value;
const ALLOWED_ALGORITHMS = new Set(['RS256', 'PS256', 'ES256']);
const PRIVATE_JWK_FIELDS = ['d', 'p', 'q', 'dp', 'dq', 'qi', 'oth', 'k'];

class OidcVerificationError extends Error {
  constructor(reason) {
    super(reason);
    this.reason = reason;
  }
}

function invalid() {
  throw new OidcVerificationError('PROVIDER_UNVERIFIED');
}

function isTokenValidationError(error) {
  const expected = [
    errors.JWTClaimValidationFailed,
    errors.JWTExpired,
    errors.JWTInvalid,
    errors.JWSInvalid,
    errors.JWSSignatureVerificationFailed,
    errors.JWKSNoMatchingKey,
    errors.JOSEAlgNotAllowed,
    errors.JOSENotSupported
  ];
  return expected.some((ErrorType) => typeof ErrorType === 'function' && error instanceof ErrorType);
}

function unavailable() {
  throw new OidcVerificationError('IDENTITY_UNAVAILABLE');
}

function validateJwks(jwks, algorithms) {
  if (!object(jwks) || !Array.isArray(jwks.keys) || jwks.keys.length === 0 || jwks.keys.length > 32) {
    throw new TypeError('An explicit public signing JWKS is required');
  }
  const kids = new Set();
  for (const key of jwks.keys) {
    if (!object(key) || !text(key.kid, 256) || kids.has(key.kid) ||
        key.use !== 'sig' || !ALLOWED_ALGORITHMS.has(key.alg) || !algorithms.includes(key.alg) ||
        (key.key_ops !== undefined &&
          (!Array.isArray(key.key_ops) || key.key_ops.length !== 1 || key.key_ops[0] !== 'verify')) ||
        PRIVATE_JWK_FIELDS.some((field) => Object.hasOwn(key, field))) {
      throw new TypeError('JWKS must contain unique public signing keys with explicit algorithms');
    }
    if ((key.alg === 'RS256' || key.alg === 'PS256') && key.kty === 'RSA') {
      let modulus;
      try { modulus = Buffer.from(key.n, 'base64url'); } catch { modulus = Buffer.alloc(0); }
      if (typeof key.n !== 'string' || modulus.length < 256) {
        throw new TypeError('RSA signing keys must be at least 2048 bits');
      }
    } else if (key.alg === 'ES256' && key.kty === 'EC' && key.crv === 'P-256' &&
        typeof key.x === 'string' && typeof key.y === 'string' &&
        Buffer.from(key.x, 'base64url').length === 32 && Buffer.from(key.y, 'base64url').length === 32) {
      // Supported curve and coordinate sizes are pinned to ES256.
    } else {
      throw new TypeError('JWKS key type must match its configured asymmetric algorithm');
    }
    kids.add(key.kid);
  }
  return createLocalJWKSet(structuredClone(jwks));
}

/**
 * Verifies OIDC ID tokens against operator-provisioned public JWKS data.
 * It deliberately performs no discovery or network fetch; key refresh and provider
 * metadata approval belong to the deployment configuration process.
 */
export function createOidcProviderVerifier({ config, clock, nonceStore } = {}) {
  const required = ['issuer', 'audience', 'algorithms', 'jwks', 'maxTokenAgeSeconds',
    'clockToleranceSeconds', 'tenantClaim'];
  if (!object(config) || required.some((key) => !Object.hasOwn(config, key)) ||
      !text(config.issuer) || !text(config.audience) || !Array.isArray(config.algorithms) ||
      config.algorithms.length === 0 || !config.algorithms.every((alg) =>
        ALLOWED_ALGORITHMS.has(alg)) || new Set(config.algorithms).size !== config.algorithms.length ||
      !Number.isSafeInteger(config.maxTokenAgeSeconds) || config.maxTokenAgeSeconds <= 0 ||
      config.maxTokenAgeSeconds > 86400 || !Number.isSafeInteger(config.clockToleranceSeconds) ||
      config.clockToleranceSeconds < 0 || config.clockToleranceSeconds > 120 ||
      !(config.tenantClaim === null || text(config.tenantClaim, 128))) {
    throw new TypeError('Explicit OIDC issuer, audience, algorithms, time policy, and tenant policy are required');
  }
  let issuerUrl;
  try { issuerUrl = new URL(config.issuer); } catch { throw new TypeError('OIDC issuer must be an HTTPS URL'); }
  if (issuerUrl.protocol !== 'https:' || issuerUrl.username || issuerUrl.password ||
      issuerUrl.search || issuerUrl.hash) {
    throw new TypeError('OIDC issuer must be an HTTPS URL without credentials, query, or fragment');
  }
  if (typeof clock?.now !== 'function' || typeof nonceStore?.consume !== 'function') {
    throw new TypeError('A trusted clock and atomic OIDC nonce-consumption port are required');
  }
  const trusted = structuredClone(config);
  const keySet = validateJwks(trusted.jwks, trusted.algorithms);
  const issuer = trusted.issuer;
  const audience = trusted.audience;
  const algorithms = [...trusted.algorithms];
  const tenantClaim = trusted.tenantClaim;

  return Object.freeze({
    async verify(request) {
      if (!object(request) || Object.keys(request).length !== 2 ||
          !Object.hasOwn(request, 'token') || !Object.hasOwn(request, 'expectedNonce') ||
          typeof request.token !== 'string' || request.token.length === 0 ||
          request.token.length > 16384 || !text(request.expectedNonce)) invalid();
      let now;
      try { now = clock.now(); } catch { unavailable(); }
      if (!Number.isSafeInteger(now) || now < 0) unavailable();

      let verified;
      try {
        verified = await jwtVerify(request.token, keySet, {
          issuer,
          audience,
          algorithms,
          clockTolerance: trusted.clockToleranceSeconds,
          currentDate: new Date(now),
          maxTokenAge: `${trusted.maxTokenAgeSeconds}s`,
          requiredClaims: ['iss', 'sub', 'aud', 'exp', 'iat', 'nonce']
        });
      } catch (error) {
        if (isTokenValidationError(error)) invalid();
        throw error;
      }
      const { payload, protectedHeader } = verified;
      if (!text(protectedHeader.kid, 256) ||
          (protectedHeader.typ !== undefined &&
            (typeof protectedHeader.typ !== 'string' || protectedHeader.typ.toLowerCase() !== 'jwt')) ||
          !text(payload.sub) || !text(payload.nonce) || payload.nonce !== request.expectedNonce ||
          !Number.isFinite(payload.exp) || !Number.isFinite(payload.iat) ||
          payload.iat > now / 1000 + trusted.clockToleranceSeconds ||
          (payload.nbf !== undefined && !Number.isFinite(payload.nbf))) invalid();
      if (Array.isArray(payload.aud) && payload.aud.length > 1 && payload.azp !== audience) invalid();
      if (payload.azp !== undefined && payload.azp !== audience) invalid();
      const tenant = tenantClaim === null ? null : payload[tenantClaim];
      if (!(tenant === null || text(tenant))) invalid();

      let consumed;
      try {
        consumed = await nonceStore.consume({ issuer, nonce: request.expectedNonce });
      } catch {
        unavailable();
      }
      if (consumed !== true) throw new OidcVerificationError('PROVIDER_REPLAYED');
      return {
        ok: true, schemaVersion: 1, issuer, subject: payload.sub, tenant,
        expiresAt: Math.floor(payload.exp * 1000)
      };
    }
  });
}

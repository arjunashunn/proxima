import test from 'node:test';
import assert from 'node:assert/strict';
import { generateKeyPairSync } from 'node:crypto';
import { SignJWT } from 'jose';
import { createOidcProviderVerifier, createOidcSessionIdentity } from '../src/index.js';
import { fixture } from '../test-support/helpers.js';

const issuer = 'https://identity.example.test';
const audience = 'proxima-client';
const subject = 'stable-provider-subject';
const tenant = 'tenant-test';
const { privateKey, publicKey } = generateKeyPairSync('rsa', { modulusLength: 2048 });
const { privateKey: otherPrivateKey, publicKey: otherPublicKey } =
  generateKeyPairSync('rsa', { modulusLength: 2048 });

function jwkFor(key, kid) {
  return { ...key.export({ format: 'jwk' }), kid, alg: 'RS256', use: 'sig', key_ops: ['verify'] };
}
const jwks = { keys: [jwkFor(publicKey, 'key-one'), jwkFor(otherPublicKey, 'key-two')] };

function harness({
  keys = jwks, nonceValues = ['nonce-one'], subjectValue = subject,
  verifierClock, nonceStore
} = {}) {
  const f = fixture();
  f.session.providerIdentity = { issuer, subject, tenant };
  f.sessions.setSession(f.session);
  const acceptedNonces = new Set(nonceValues);
  const consumedNonces = new Set();
  let sessionCreationCount = 0;
  const replayStore = nonceStore ?? {
    consume({ issuer: requestIssuer, nonce }) {
      if (requestIssuer !== issuer || !acceptedNonces.has(nonce) || consumedNonces.has(nonce)) return false;
      consumedNonces.add(nonce);
      return true;
    }
  };
  const verifier = createOidcProviderVerifier({
    config: {
      issuer, audience, algorithms: ['RS256'], jwks: keys,
      maxTokenAgeSeconds: 300, clockToleranceSeconds: 0, tenantClaim: 'tid'
    },
    clock: verifierClock ?? f.clock,
    nonceStore: replayStore
  });
  const identity = createOidcSessionIdentity({
    verifier, sessions: {
      resolve: (sessionId) => f.sessions.resolve(sessionId),
      async createAuthenticatedSession(link) {
        if (link.issuer !== issuer || link.subject !== subject || link.tenant !== tenant ||
            link.providerExpiresAt <= f.clock.now()) return null;
        sessionCreationCount += 1;
        return f.session.sessionId;
      }
    }, clock: f.clock, ids: f.ports.ids
  });
  return {
    f, identity, verifier, consumedNonces,
    sessionCreationCount: () => sessionCreationCount, subjectValue
  };
}

async function token({
  key = privateKey, kid = 'key-one', alg = 'RS256', issuerValue = issuer,
  audienceValue = audience, subjectValue = subject, nonce = 'nonce-one',
  issuedAt = 1, expiresAt = 60, notBefore = 1, tenantValue = tenant,
  azp, typ = 'JWT', include = []
} = {}) {
  const claims = {
    iss: issuerValue, aud: audienceValue, sub: subjectValue, iat: issuedAt,
    exp: expiresAt, nbf: notBefore, nonce, tid: tenantValue
  };
  if (azp !== undefined) claims.azp = azp;
  for (const claim of include) delete claims[claim];
  return new SignJWT(claims).setProtectedHeader({ alg, kid, typ }).sign(key);
}

test('OIDC token verification creates a canonical session only for the linked stable subject', async () => {
  const h = harness();
  const idToken = await token();
  const result = await h.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' });
  assert.equal(result.ok, true);
  assert.equal(result.principal.accountId, h.f.session.accountId);
  assert.equal(result.principal.sessionId, h.f.session.sessionId);
  assert.equal(result.principal.sessionExpiresAt, h.f.session.expiresAt);
  assert.equal(JSON.stringify(result).includes(subject), false);
  assert.equal(h.consumedNonces.has('nonce-one'), true);
  assert.equal(h.sessionCreationCount(), 1);
});

test('provider token replay is rejected before a second application session is created', async () => {
  const h = harness();
  const idToken = await token();
  assert.equal((await h.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' })).ok, true);
  assert.deepEqual(await h.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' }),
    { ok: false, reason: 'PROVIDER_REPLAYED' });
  assert.equal(h.sessionCreationCount(), 1);
});

test('signature, issuer, audience, key selection, subject, time, and nonce failures deny login', async () => {
  const wrongKeyToken = await token({ key: otherPrivateKey, kid: 'key-one' });
  const invalidCases = [
    [await token({ key: otherPrivateKey, kid: 'unknown-key' }), 'nonce-one'],
    [await token({ issuerValue: 'https://attacker.example' }), 'nonce-one'],
    [await token({ audienceValue: 'different-client' }), 'nonce-one'],
    [await token({ expiresAt: 1 }), 'nonce-one'],
    [await token({ notBefore: 2 }), 'nonce-one'],
    [await token({ subjectValue: '' }), 'nonce-one'],
    [await token({ include: ['sub'] }), 'nonce-one'],
    [await token({ nonce: 'another-nonce' }), 'nonce-one'],
    [await token({ issuedAt: 10 }), 'nonce-one'],
    [await token({ typ: 3 }), 'nonce-one'],
    [await token({ audienceValue: [audience, 'other-client'] }), 'nonce-one'],
    [wrongKeyToken, 'nonce-one']
  ];
  for (const [idToken, expectedNonce] of invalidCases) {
    const h = harness();
    assert.deepEqual(await h.identity.authenticateProviderToken({ token: idToken, expectedNonce }),
      { ok: false, reason: 'PROVIDER_UNVERIFIED' });
    assert.equal(h.sessionCreationCount(), 0);
    assert.equal(h.consumedNonces.size, 0);
  }
});

test('multi-audience ID tokens require the configured authorized party', async () => {
  const idToken = await token({ audienceValue: [audience, 'other-client'], azp: 'other-client' });
  const h = harness();
  assert.deepEqual(await h.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' }),
    { ok: false, reason: 'PROVIDER_UNVERIFIED' });
  assert.equal(h.sessionCreationCount(), 0);
});

test('unlinked provider subjects cannot create accounts or application sessions', async () => {
  const h = harness();
  const idToken = await token({ subjectValue: 'unlinked-subject' });
  assert.deepEqual(await h.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' }),
    { ok: false, reason: 'IDENTITY_MISMATCH' });
  assert.equal(h.sessionCreationCount(), 0);
});

test('OIDC verifier requires explicit asymmetric trust, trusted clock, and replay store', () => {
  const f = fixture();
  const required = {
    issuer, audience, algorithms: ['RS256'], jwks,
    maxTokenAgeSeconds: 300, clockToleranceSeconds: 0, tenantClaim: 'tid'
  };
  assert.throws(() => createOidcProviderVerifier({
    config: { ...required, algorithms: ['HS256'] }, clock: f.clock, nonceStore: { consume: () => true }
  }), TypeError);
  assert.throws(() => createOidcProviderVerifier({
    config: { ...required, jwks: { keys: [{ ...jwkFor(publicKey, 'private-key'), d: 'private' }] } },
    clock: f.clock, nonceStore: { consume: () => true }
  }), TypeError);
  assert.throws(() => createOidcProviderVerifier({
    config: { issuer, audience }, clock: f.clock, nonceStore: { consume: () => true }
  }), TypeError);
  assert.throws(() => createOidcProviderVerifier({
    config: required, clock: f.clock
  }), TypeError);
  assert.throws(() => createOidcSessionIdentity(), TypeError);
});

test('clock and nonce-store outages are unavailable, not invalid-token decisions', async () => {
  const idToken = await token();
  const clockOutage = harness({
    verifierClock: { now() { throw new Error('clock offline'); } }
  });
  await assert.rejects(
    () => clockOutage.verifier.verify({ token: idToken, expectedNonce: 'nonce-one' }),
    (error) => error.reason === 'IDENTITY_UNAVAILABLE'
  );
  assert.deepEqual(
    await clockOutage.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' }),
    { ok: false, reason: 'IDENTITY_UNAVAILABLE' }
  );
  assert.equal(clockOutage.sessionCreationCount(), 0);

  const nonceStoreOutage = harness({
    nonceStore: { async consume() { throw new Error('nonce store offline'); } }
  });
  await assert.rejects(
    () => nonceStoreOutage.verifier.verify({ token: idToken, expectedNonce: 'nonce-one' }),
    (error) => error.reason === 'IDENTITY_UNAVAILABLE'
  );
  assert.deepEqual(
    await nonceStoreOutage.identity.authenticateProviderToken({ token: idToken, expectedNonce: 'nonce-one' }),
    { ok: false, reason: 'IDENTITY_UNAVAILABLE' }
  );
  assert.equal(nonceStoreOutage.sessionCreationCount(), 0);
});

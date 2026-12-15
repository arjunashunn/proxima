import test from 'node:test';
import assert from 'node:assert/strict';
import { createSessionIdentity } from '../../identity/src/index.js';
import { createSocialHttpServer } from '../src/http-api.js';
import { createSocialIdentityAdapter } from '../src/identity-adapter.js';
import { createSocialService } from '../src/index.js';
import { makeFixture } from './fixtures.js';

test('social requests use current verified identity and reject a revoked session', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store } = service(filename);
  const ids = { validate: (_kind, value) => /^[a-z0-9-]+$/.test(value) };
  const sessions = new Map(['a', 'b'].map((suffix) => [`session-${suffix}`, {
    schemaVersion: 1, sessionId: `session-${suffix}`, sessionState: 'ACTIVE',
    accountId: `account-${suffix}`, accountState: 'ACTIVE', characterId: `character-${suffix}`,
    partyId: null, identityRevision: 1, permissions: [], roles: [], expiresAt: 2000,
    providerIdentity: { issuer: 'issuer', subject: `subject-${suffix}`, tenant: null },
  }]));
  const identity = createSessionIdentity({
    provider: {
      verify: (token) => {
        const suffix = token === 'verified-a' ? 'a' : token === 'verified-b' ? 'b' : null;
        return suffix && {
          ok: true, schemaVersion: 1, issuer: 'issuer', subject: `subject-${suffix}`,
          tenant: null, sessionId: `session-${suffix}`, expiresAt: 2000,
        };
      },
    },
    sessions: { resolve: (id) => sessions.get(id) },
    clock: { now: () => 1000 },
    ids,
  });
  const social = createSocialService({
    store,
    identity: createSocialIdentityAdapter({ sessionIdentity: identity, ids }),
    authorization: { authorize: () => true },
    clock: { now: () => 1000 },
  });
  assert.equal((await social.createFriendRequest('verified-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'request-1',
  })).state, 'PENDING');
  assert.equal((await social.listFriendRequests('verified-b', { direction: 'INCOMING' })).requests.length, 1);
  assert.equal((await social.listFriends('account-a')).error.code, 'UNAUTHENTICATED');
  const server = createSocialHttpServer({
    social, mode: 'local-development', onError: (error) => { throw error; },
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  try {
    const friends = () => fetch(`http://127.0.0.1:${server.address().port}/v1/friends`, {
      headers: { Authorization: 'Bearer verified-b' },
    });
    assert.equal((await friends()).status, 200);
    sessions.get('session-b').sessionState = 'REVOKED';
    assert.equal((await friends()).status, 401);
  } finally {
    await new Promise((resolve, reject) => server.close((error) => error ? reject(error) : resolve()));
  }
});

test('identity adapter surfaces unavailable or malformed identity services', () => {
  const ids = { validate: () => true };
  const unavailable = createSocialIdentityAdapter({
    ids, sessionIdentity: { validateProviderIdentity: () => ({ ok: false, reason: 'IDENTITY_UNAVAILABLE' }) },
  });
  assert.throws(() => unavailable.authenticate('credential'), /identity service unavailable/);
  const invalid = createSocialIdentityAdapter({
    ids, sessionIdentity: { validateProviderIdentity: () => Promise.resolve({ ok: true }) },
  });
  assert.throws(() => invalid.authenticate('credential'), /invalid synchronous response/);
  const invalidIds = createSocialIdentityAdapter({
    ids: { validate: () => Promise.resolve(true) },
    sessionIdentity: { validateProviderIdentity: () => ({ ok: true, principal: { accountId: 'account-a' } }) },
  });
  assert.throws(() => invalidIds.authenticate('credential'), /must return a boolean/);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { createHmac, randomBytes, timingSafeEqual } from 'node:crypto';
import { join } from 'node:path';
import { createSessionIdentity } from '../../identity/src/index.js';
import { LocalDevelopmentSqliteSessions } from '../../identity/src/local-development/sqliteSessions.js';
import { startLocalSocial } from '../src/index.js';
import { makeFixture } from './fixtures.js';

const clock = { now: () => 1_800_000_000_000 };
const ids = { validate: (_kind, id) => typeof id === 'string' && /^[a-z0-9_-]+$/.test(id) };

function providerAndTokens() {
  const key = randomBytes(32);
  const sign = (data) => createHmac('sha256', key).update(data).digest('base64url');
  const token = (suffix) => {
    const body = Buffer.from(JSON.stringify({
      sessionId: `session-${suffix}`, subject: `subject-${suffix}`,
    })).toString('base64url');
    return `${body}.${sign(body)}`;
  };
  return {
    token,
    provider: {
      verify(credential) {
        if (typeof credential !== 'string') return null;
        const parts = credential.split('.');
        if (parts.length !== 2) return null;
        const actual = Buffer.from(parts[1]);
        const expected = Buffer.from(sign(parts[0]));
        if (actual.length !== expected.length || !timingSafeEqual(actual, expected)) return null;
        const payload = JSON.parse(Buffer.from(parts[0], 'base64url').toString('utf8'));
        return {
          ok: true, schemaVersion: 1, issuer: 'test-issuer', subject: payload.subject,
          tenant: null, sessionId: payload.sessionId, expiresAt: clock.now() + 100_000,
        };
      },
    },
  };
}

function seedSessions(filename) {
  const sessions = new LocalDevelopmentSqliteSessions({ filename, clock });
  for (const suffix of ['a', 'b']) {
    sessions.setSession({
      schemaVersion: 1, sessionId: `session-${suffix}`, accountId: `account-${suffix}`,
      characterId: `character-${suffix}`, partyId: null, sessionState: 'ACTIVE',
      accountState: 'ACTIVE', expiresAt: clock.now() + 100_000, identityRevision: 1,
      permissions: ['social:use'], roles: [],
      providerIdentity: { issuer: 'test-issuer', subject: `subject-${suffix}`, tenant: null },
    });
  }
  sessions.close();
}

function config(directory, socialDatabase, overrides = {}) {
  const { token, provider } = providerAndTokens();
  const identityDatabase = join(directory, 'identity.sqlite');
  seedSessions(identityDatabase);
  return {
    token,
    options: {
      acknowledge: 'local-only-non-atomic-revocation',
      identityDatabase, socialDatabase, createSessionIdentity, provider, ids, clock,
      authorization: { authorize: ({ principal }) => principal.permissions.includes('social:use') },
      accountEligibility: { canReceive: ({ targetAccountId }) => targetAccountId === 'account-b' },
      onError: () => {}, port: 0, ...overrides,
    },
  };
}

async function post(base, token, body, path = '/v1/friends/requests') {
  const response = await fetch(`${base}${path}`, {
    method: 'POST',
    headers: { Authorization: `Bearer ${token}`, 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  return { status: response.status, body: await response.json() };
}

test('local launcher requires explicit trusted ports and an initialized identity database', async (t) => {
  const { directory, filename } = await makeFixture(t);
  const { options } = config(directory, filename);
  await assert.rejects(startLocalSocial({ ...options, acknowledge: undefined }), /local-only startup/);
  await assert.rejects(startLocalSocial({ ...options, accountEligibility: undefined }), /account eligibility/);
  await assert.rejects(startLocalSocial({ ...options, provider: undefined }), /provider or providerFactory/);
  await assert.rejects(startLocalSocial({ ...options, providerFactory: () => options.provider }), /exactly one/);
  await assert.rejects(startLocalSocial({ ...options, identityDatabase: join(directory, 'missing.sqlite') }));
});

test('provider factory receives launcher-owned durable sessions', async (t) => {
  const { directory, filename } = await makeFixture(t);
  const { token, options } = config(directory, filename);
  const existingProvider = options.provider;
  const app = await startLocalSocial({
    ...options,
    provider: undefined,
    providerFactory: ({ sessions }) => ({
      verify: (credential) => {
        assert.equal(sessions.resolve('session-a').accountId, 'account-a');
        return existingProvider.verify(credential);
      },
    }),
  });
  try {
    const base = `http://${app.address.address}:${app.address.port}`;
    assert.equal((await post(base, token('a'), {
      recipientAccountId: 'account-b', idempotencyKey: 'factory-request',
    })).body.state, 'PENDING');
  } finally {
    await app.close();
  }
});

test('local launcher validates issued identity bearers and sees cross-connection revocation', async (t) => {
  const { directory, filename } = await makeFixture(t);
  const identityDatabase = join(directory, 'identity.sqlite');
  const provisioner = new LocalDevelopmentSqliteSessions({ filename: identityDatabase, clock });
  let token;
  try {
    assert.equal(provisioner.createLocalAccount({
      username: 'test-user', password: 'local-test-password',
      accountId: 'account-a', characterId: 'character-a', partyId: null,
      permissions: ['social:use'], roles: [],
    }).ok, true);
    assert.equal(provisioner.createLocalAccount({
      username: 'test-recipient', password: 'other-test-password',
      accountId: 'account-b', characterId: 'character-b', partyId: null,
      permissions: ['social:use'], roles: [],
    }).ok, true);
    const issued = provisioner.createLocalSession({
      username: 'test-user', password: 'local-test-password',
    }, { ttlMs: 100_000 });
    assert.equal(issued.ok, true);
    token = issued.token;
  } finally {
    provisioner.close();
  }
  let privacyAllows = false;
  const app = await startLocalSocial({
    acknowledge: 'local-only-non-atomic-revocation',
    identityDatabase, socialDatabase: filename, createSessionIdentity, ids, clock,
    providerFactory: ({ sessions }) => ({ verify: (bearer) => sessions.verifyLocalBearer(bearer) }),
    authorization: { authorize: ({ principal }) => principal.permissions.includes('social:use') },
    accountEligibilityFactory: ({ sessions }) => ({
      canReceive: ({ targetAccountId }) =>
        sessions.isLocalAccountActive(targetAccountId) && privacyAllows,
    }),
    onError: () => {}, port: 0,
  });
  const url = `http://${app.address.address}:${app.address.port}/v1/friends`;
  const get = (credential) => fetch(url, { headers: { Authorization: `Bearer ${credential}` } });
  try {
    assert.equal((await get('account-a')).status, 401);
    assert.equal((await get(token)).status, 200);
    const base = `http://${app.address.address}:${app.address.port}`;
    assert.equal((await post(base, token, {
      recipientAccountId: 'not-an-account', idempotencyKey: 'absent-target',
    })).status, 404);
    assert.equal((await post(base, token, {
      recipientAccountId: 'account-b', idempotencyKey: 'private-target',
    })).status, 404);
    privacyAllows = true;
    assert.equal((await post(base, token, {
      recipientAccountId: 'account-b', idempotencyKey: 'eligible-target',
    })).body.state, 'PENDING');
    const revoker = new LocalDevelopmentSqliteSessions({ filename: identityDatabase, clock });
    try {
      assert.equal(revoker.disableLocalAccount('test-recipient'), true);
      assert.equal((await post(base, token, {
        recipientAccountId: 'account-b', idempotencyKey: 'disabled-target',
      })).status, 404);
      assert.equal(revoker.revokeLocalBearer(token), true);
    } finally { revoker.close(); }
    assert.equal((await get(token)).status, 401);
  } finally {
    await app.close();
  }
});

test('local launcher uses signed evidence, durable sessions and privacy-safe eligibility', async (t) => {
  const { directory, filename } = await makeFixture(t);
  const seen = [];
  const { token, options } = config(directory, filename, {
    authorization: { authorize: (request) => {
      seen.push(request.principal);
      return request.principal.sessionId === 'session-a' && request.principal.permissions.includes('social:use');
    } },
  });
  const app = await startLocalSocial(options);
  const base = `http://${app.address.address}:${app.address.port}`;
  const body = { recipientAccountId: 'account-b', idempotencyKey: 'request' };
  try {
    assert.equal(app.address.address, '127.0.0.1');
    assert.equal((await post(base, 'account-a', body)).status, 401);
    assert.equal((await post(base, token('a'), {
      recipientAccountId: 'not-an-account', idempotencyKey: 'hidden',
    })).body.error.code, 'NOT_FOUND_OR_HIDDEN');
    const guild = await post(base, token('a'), {
      name: 'Crew', idempotencyKey: 'create-guild',
    }, '/v1/guilds');
    assert.equal(guild.status, 200);
    const deniedInvite = await post(base, token('a'), {
      guildId: guild.body.guildId, accountId: 'not-an-account', idempotencyKey: 'hidden-invite',
    }, '/v1/guilds/invitations');
    assert.equal(deniedInvite.status, 404);
    assert.equal(deniedInvite.body.error.code, 'NOT_FOUND_OR_HIDDEN');
    assert.equal((await post(base, token('a'), body)).body.state, 'PENDING');
    assert.equal(seen.at(-1).sessionId, 'session-a');
    assert.equal(seen.at(-1).identityRevision, 1);
    assert.equal(JSON.stringify(seen).includes(token('a')), false);
    const sessions = new LocalDevelopmentSqliteSessions({ filename: options.identityDatabase, clock });
    try { assert.equal(sessions.revokeSession('session-a'), true); } finally { sessions.close(); }
    assert.equal((await post(base, token('a'), body)).status, 401);
  } finally {
    await app.close();
  }
});

test('separate session storage cannot fence in-flight authorization against revocation', async (t) => {
  const { directory, filename } = await makeFixture(t);
  let release;
  let entered;
  const waiting = new Promise((resolve) => { release = resolve; });
  const policyEntered = new Promise((resolve) => { entered = resolve; });
  const { token, options } = config(directory, filename, {
    authorization: { authorize: async () => { entered(); await waiting; return true; } },
  });
  const app = await startLocalSocial(options);
  try {
    const base = `http://${app.address.address}:${app.address.port}`;
    const request = post(base, token('a'), { recipientAccountId: 'account-b', idempotencyKey: 'race' });
    await policyEntered;
    const sessions = new LocalDevelopmentSqliteSessions({ filename: options.identityDatabase, clock });
    try { sessions.revokeSession('session-a'); } finally { sessions.close(); }
    release();
    assert.equal((await request).body.state, 'PENDING');
    assert.equal((await post(base, token('a'), {
      recipientAccountId: 'account-b', idempotencyKey: 'after-revoke',
    })).status, 401);
  } finally {
    release();
    await app.close();
  }
});

test('external policy changes cannot fence an already approved in-flight mutation', async (t) => {
  const { directory, filename } = await makeFixture(t);
  let release;
  let entered;
  let allowed = true;
  let first = true;
  const waiting = new Promise((resolve) => { release = resolve; });
  const policyEntered = new Promise((resolve) => { entered = resolve; });
  const { token, options } = config(directory, filename, {
    authorization: { authorize: async () => {
      const snapshot = allowed;
      if (first) {
        first = false;
        entered();
        await waiting;
      }
      return snapshot;
    } },
  });
  const app = await startLocalSocial(options);
  try {
    const base = `http://${app.address.address}:${app.address.port}`;
    const request = post(base, token('a'), { recipientAccountId: 'account-b', idempotencyKey: 'policy-race' });
    await policyEntered;
    allowed = false;
    release();
    assert.equal((await request).body.state, 'PENDING');
    assert.equal((await post(base, token('a'), {
      recipientAccountId: 'account-b', idempotencyKey: 'after-policy-change',
    })).status, 403);
  } finally {
    release();
    await app.close();
  }
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { request as httpRequest } from 'node:http';
import { once } from 'node:events';
import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  createRaidVoiceAuthorization, createRaidVoicePairAuthorization, createVoiceControls, createVoiceHttpServer
} from '../src/index.js';
import {
  LocalSocialStore, createSocialService, createLocalVoicePairCheck, createLocalVoicePrivacyDecision
} from '../../social/src/index.js';
import { createSessionIdentity } from '../../identity/src/index.js';
import { InMemoryTestSessions } from '../../identity/src/testing/inMemorySessions.js';
import {
  ManualClock, MockGameServer, SequentialIds, createHmacSigner, createMatchmaking
} from '../../matchmaking/src/index.js';

function fixture(twoPlayers = false) {
  const clock = new ManualClock(1000);
  const sessions = new InMemoryTestSessions();
  const base = {
    schemaVersion: 1, accountId: 'account_1', characterId: 'character_1',
    sessionId: 'session_1', partyId: twoPlayers ? 'party_1' : null, sessionState: 'ACTIVE',
    accountState: 'ACTIVE', expiresAt: 50000, identityRevision: 7,
    permissions: ['raid:admit'], roles: [],
    providerIdentity: { issuer: 'issuer', subject: 'subject', tenant: null }
  };
  sessions.setSession(base);
  if (twoPlayers) sessions.setSession({
    ...base, accountId: 'account_2', characterId: 'character_2', sessionId: 'session_2',
    providerIdentity: { issuer: 'issuer', subject: 'subject_2', tenant: null }
  });
  const identity = createSessionIdentity({
    clock, sessions,
    ids: { validate: (kind, id) => typeof id === 'string' && id.startsWith(`${kind}_`) },
    provider: {
      verify: (credential) => {
        const second = twoPlayers && credential === 'valid-token-2';
        return credential === 'valid-token' || second
          ? { ok: true, schemaVersion: 1, issuer: 'issuer', subject: second ? 'subject_2' : 'subject',
              tenant: null, sessionId: second ? 'session_2' : 'session_1', expiresAt: 50000 }
          : { ok: false };
      }
    }
  });
  const config = {
    supportedSchemaVersions: [1], supportedRaidConfigVersions: ['raid'],
    supportedPolicyVersions: ['policy'], minPartySize: 1, maxPartySize: 2,
    queueTicketTtlMs: 10000, reservationTtlMs: 5000, admissionTtlMs: 5000,
    activeLeaseTtlMs: null, grantTtlMs: 4000, heartbeatTimeoutMs: 10000,
    drainDeadlineMs: 10000
  };
  const matchmaking = createMatchmaking({
    config, clock, identity, ids: new SequentialIds(),
    signer: createHmacSigner('local-test-signing-key-only'),
    serverAuth: { verify: ({ credential }) => credential === 'server-credential' }
  });
  const server = new MockGameServer({
    matchmaking, serverId: 'server-1', credential: 'server-credential',
    raidConfigVersions: ['raid'], policyVersions: ['policy']
  });
  server.start();
  server.reportReady();
  matchmaking.queue.createTicket({
    schemaVersion: 1, requesterAccountId: 'account_1', requesterCharacterId: 'character_1',
    partyId: base.partyId, partyLeaderAccountId: 'account_1',
    roster: [{ accountId: 'account_1', characterId: 'character_1',
      sessionId: 'session_1', readiness: 'READY' }, ...(twoPlayers ? [{
        accountId: 'account_2', characterId: 'character_2', sessionId: 'session_2', readiness: 'READY'
      }] : [])],
    raidConfigVersion: 'raid', idempotencyKey: 'queue'
  });
  const allocation = matchmaking.matchNext({ schemaVersion: 1, matchmakingPolicyVersion: 'policy' });
  server.acceptAllocation(allocation.allocationId);
  const grant = matchmaking.allocations.issueAdmissionGrant({
    allocationId: allocation.allocationId, accountId: 'account_1', sessionId: 'session_1'
  });
  assert.equal(server.admit({ token: grant.token, sessionId: 'session_1' }).ok, true);
  if (twoPlayers) {
    const secondGrant = matchmaking.allocations.issueAdmissionGrant({
      allocationId: allocation.allocationId, accountId: 'account_2', sessionId: 'session_2'
    });
    assert.equal(server.admit({ token: secondGrant.token, sessionId: 'session_2' }).ok, true);
  }
  let connected = true;
  let allowed = true;
  const authorization = createRaidVoiceAuthorization({
    identity, matchmaking, clock,
    // Test-only stand-ins: the existing mock server does not bind authenticated connections.
    admission: { isConnected: (b) => connected && b.sessionId === 'session_1' &&
      b.serverId === 'server-1' && b.leaseVersion === server.leaseVersion },
    policy: { mayJoin: () => allowed }
  });
  const request = { credential: 'valid-token', allocationId: allocation.allocationId };
  return {
    authorization, request, sessions, base, server, matchmaking, clock, identity,
    disconnect: () => { connected = false; },
    suspend: () => { allowed = false; }
  };
}

const unavailable = { ok: false, code: 'VOICE_UNAVAILABLE' };

test('real identity and allocation are revalidated; no transport grant or roster is returned', () => {
  const f = fixture();
  assert.deepEqual(f.authorization.check(f.request), { ok: true, transport: 'UNAVAILABLE' });
  assert.deepEqual(f.authorization.check({ ...f.request, credential: 'forged' }), unavailable);
  assert.deepEqual(f.authorization.check({ ...f.request, allocationId: 'wrong' }), unavailable);
  assert.deepEqual(f.authorization.check(null), unavailable);
  f.sessions.revokeSession('session_1');
  assert.deepEqual(f.authorization.check(f.request), unavailable);
});

test('revision changes, disconnect, policy revocation and raid termination fail closed', () => {
  for (const action of [
    (f) => f.sessions.setSession({ ...f.base, identityRevision: 8 }),
    (f) => f.sessions.setSession({ ...f.base, permissions: [] }),
    (f) => f.disconnect(),
    (f) => f.suspend(),
    (f) => f.server.finishAndReset(),
    (f) => f.server.start(),
    (f) => f.clock.advance(50000)
  ]) {
    const f = fixture();
    assert.equal(f.authorization.check(f.request).ok, true);
    action(f);
    assert.deepEqual(f.authorization.check(f.request), unavailable);
  }
});

test('missing and nonliteral authority responses never authorize', () => {
  assert.throws(() => createRaidVoiceAuthorization({}), TypeError);
  const f = fixture();
  const check = (admission, policy) => createRaidVoiceAuthorization({
    identity: { validateProviderIdentity: () => { throw new Error('offline'); } },
    matchmaking: f.matchmaking, admission, policy, clock: f.clock
  }).check(f.request);
  assert.deepEqual(check({ isConnected: () => true }, { mayJoin: () => true }), unavailable);
  const checkPort = (admission, policy) => createRaidVoiceAuthorization({
    identity: {
      validateProviderIdentity: () => ({
        ok: true, principal: { ...f.base, sessionExpiresAt: f.base.expiresAt }
      })
    },
    matchmaking: f.matchmaking, admission, policy, clock: f.clock
  }).check(f.request);
  assert.deepEqual(checkPort({ isConnected: () => Promise.resolve(true) }, { mayJoin: () => true }), unavailable);
  assert.deepEqual(checkPort({ isConnected: () => true }, { mayJoin: () => ({ ok: true }) }), unavailable);
});

test('consent, mute and reconnect clear sending intent while media stays unavailable', () => {
  const controls = createVoiceControls();
  assert.equal(controls.join({ ok: true, transport: 'UNAVAILABLE' }, false), 'PERMISSION_DENIED');
  assert.equal(controls.join({ ok: true, transport: 'UNAVAILABLE' }, true), 'AUTHORIZED_TRANSPORT_UNAVAILABLE');
  controls.setSelfMuted(false);
  controls.setPushToTalk(true);
  assert.equal(controls.snapshot().pushToTalk, false);
  controls.setDeviceGranted(true);
  controls.setSendConsent(true);
  controls.setReceiveConsent(true);
  controls.setPushToTalk(true);
  controls.setParticipantMuted('account_2', true);
  controls.setDeafened(true);
  assert.deepEqual(controls.snapshot(), {
    state: 'AUTHORIZED_TRANSPORT_UNAVAILABLE', selfMuted: false, deafened: true,
    deviceGranted: true, sendConsent: true, receiveConsent: true, pushToTalk: true,
    mutedParticipants: ['account_2'], sending: false, receiving: false
  });
  controls.setSelfMuted(true);
  assert.equal(controls.snapshot().pushToTalk, false);
  controls.disconnect();
  assert.equal(controls.snapshot().sendConsent, false);
  assert.equal(controls.snapshot().receiveConsent, false);
  assert.equal(controls.snapshot().deviceGranted, false);
  assert.equal(controls.snapshot().state, 'TRANSPORT_FAILED');
  controls.join({ ok: true, transport: 'UNAVAILABLE' }, true);
  controls.setPushToTalk(true);
  assert.equal(controls.snapshot().pushToTalk, false);
  assert.deepEqual(controls.snapshot().mutedParticipants, ['account_2']);
  controls.setDeviceGranted(true);
  controls.setSendConsent(true);
  controls.setSelfMuted(false);
  controls.setPushToTalk(true);
  assert.equal(controls.reconcile(unavailable), 'PERMISSION_DENIED');
  assert.equal(controls.snapshot().pushToTalk, false);
  assert.equal(controls.snapshot().sendConsent, false);
  assert.equal(controls.reconcile({ ok: true, transport: 'UNAVAILABLE' }), 'PERMISSION_DENIED');
  controls.leave();
  assert.equal(controls.snapshot().state, 'LEFT');
});

test('local HTTP check authenticates each request and never issues media access', async (t) => {
  const f = fixture();
  const server = createVoiceHttpServer({ authorization: f.authorization, mode: 'local-development' });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  t.after(() => new Promise((resolve) => server.close(resolve)));
  const send = (body, credential = 'valid-token', path = '/v1/voice/raid/check') =>
    new Promise((resolve, reject) => {
      const request = httpRequest({
        host: '127.0.0.1', port: server.address().port, method: 'POST', path,
        headers: { 'content-type': 'application/json',
          ...(credential ? { authorization: `Bearer ${credential}` } : {}) }
      }, (response) => {
        let value = '';
        response.setEncoding('utf8');
        response.on('data', (part) => { value += part; });
        response.on('end', () => resolve({
          status: response.statusCode, headers: response.headers, body: JSON.parse(value)
        }));
      });
      request.on('error', reject);
      request.end(JSON.stringify(body));
    });
  const body = { allocationId: f.request.allocationId, channelConsent: true };
  const ok = await send(body);
  assert.equal(ok.status, 200);
  assert.equal(ok.headers['cache-control'], 'no-store');
  assert.deepEqual(ok.body, { ok: true, transport: 'UNAVAILABLE' });
  assert.equal((await send(body, '')).status, 401);
  assert.equal((await send({ ...body, channelConsent: false })).status, 400);
  assert.equal((await send({ ...body, accountId: 'account_1' })).status, 400);
  assert.equal((await send({ ...body, allocationId: 'x'.repeat(5000) })).status, 400);
  const unauthorized = await send(body, 'forged');
  const missing = await send({ ...body, allocationId: 'unknown' });
  assert.equal(unauthorized.status, 404);
  assert.deepEqual(unauthorized.body, missing.body);
  assert.equal((await send(body, 'valid-token', '/v1/voice/raid/check?x=1')).status, 404);
  f.sessions.revokeSession('session_1');
  assert.deepEqual((await send(body)).body, unauthorized.body);
});

test('HTTP server requires explicit safe transport and an authorizer', () => {
  assert.throws(() => createVoiceHttpServer({}), TypeError);
  assert.throws(() => createVoiceHttpServer({ authorization: { check() {} } }), TypeError);
  assert.throws(() => createVoiceHttpServer({
    authorization: { check() {} }, mode: 'tls'
  }), TypeError);
});

function pairFixture(t, pairPrivacy = { check: () => ({ allowed: true }) }, provided) {
  const f = provided ?? fixture(true);
  const current = new Map([
    ['listener', { connectionId: 'listener', credential: 'valid-token',
      allocationId: f.request.allocationId, state: 'CONNECTED' }],
    ['speaker', { connectionId: 'speaker', credential: 'valid-token-2',
      allocationId: f.request.allocationId, state: 'CONNECTED' }]
  ]);
  let event;
  let send = true;
  let receive = true;
  const options = {
    identity: f.identity, matchmaking: f.matchmaking, clock: f.clock,
    connections: { resolve: (id) => structuredClone(current.get(id)) },
    admission: { isConnected: (b) => {
      const connection = current.get(b.sessionId === 'session_1' ? 'listener' : 'speaker');
      return connection?.state === 'CONNECTED' && connection.allocationId === b.allocationId &&
        b.serverId === 'server-1' && b.leaseVersion === f.server.leaseVersion;
    } },
    policy: { mayJoin: () => true },
    consent: { maySend: () => send, mayReceive: () => receive },
    pairPrivacy,
    lifecycle: { subscribe: (listener) => {
      event = listener;
      return () => { event = undefined; };
    } }
  };
  const gate = createRaidVoicePairAuthorization(options);
  t.after(() => gate.close());
  return {
    ...f, gate, options, current, request: { listenerConnectionId: 'listener', speakerConnectionId: 'speaker' },
    emit: () => event?.(),
    setSend: (value) => { send = value; }, setReceive: (value) => { receive = value; }
  };
}

test('pair gate binds both current identities and consent, never client-supplied accounts', (t) => {
  const f = pairFixture(t);
  assert.deepEqual(f.gate.check(f.request), { ok: true, transport: 'UNAVAILABLE' });
  assert.deepEqual(f.gate.check({ ...f.request, accountId: 'account_1' }), unavailable);
  assert.deepEqual(f.gate.check({ ...f.request, speakerConnectionId: 'listener' }), unavailable);
  f.setSend(false);
  assert.deepEqual(f.gate.check(f.request), unavailable);
  f.setSend(true);
  f.setReceive(false);
  assert.deepEqual(f.gate.check(f.request), unavailable);
  f.setReceive(true);
  f.current.get('speaker').state = 'DISCONNECTED';
  f.emit();
  assert.deepEqual(f.gate.check(f.request), unavailable);
  f.current.get('speaker').state = 'CONNECTED';
  assert.equal(f.gate.check(f.request).ok, true);
  f.sessions.revokeSession('session_2');
  f.emit();
  assert.deepEqual(f.gate.check(f.request), unavailable);
});

test('pair gate rejects lifecycle changes during decision, lease loss and shutdown', (t) => {
  let f;
  let interrupt = false;
  f = pairFixture(t, { check: () => {
    if (interrupt) f.emit();
    return { allowed: true };
  } });
  interrupt = true;
  assert.deepEqual(f.gate.check(f.request), unavailable);
  interrupt = false;
  assert.equal(f.gate.check(f.request).ok, true);
  f.server.start();
  f.emit();
  assert.deepEqual(f.gate.check(f.request), unavailable);
  f.gate.close();
  assert.deepEqual(f.gate.check(f.request), unavailable);
});

test('pair checks revalidate speaker expiry, restrictions, context and allocation termination', (t) => {
  for (const change of [
    (f) => f.clock.advance(50000),
    (f) => f.sessions.setSession({ ...f.sessions.resolve('session_2'), accountState: 'SUSPENDED' }),
    (f) => f.current.get('speaker').allocationId = 'other-allocation',
    (f) => f.server.finishAndReset()
  ]) {
    const f = pairFixture(t);
    assert.equal(f.gate.check(f.request).ok, true);
    change(f);
    assert.deepEqual(f.gate.check(f.request), unavailable);
  }
});

test('consent revoked during pair evaluation is rechecked, not reused', (t) => {
  let f;
  f = pairFixture(t, { check: () => {
    f.setReceive(false);
    return { allowed: true };
  } });
  assert.deepEqual(f.gate.check(f.request), unavailable);
});

test('pair gate mandates social policy and denies unavailable/asynchronous authorities', (t) => {
  const f = pairFixture(t);
  assert.throws(() => createRaidVoicePairAuthorization({ ...f.options, pairPrivacy: undefined }), TypeError);
  for (const pairPrivacy of [
    { check: () => ({ allowed: false }) },
    { check: () => { throw new Error('social unavailable'); } },
    { check: () => Promise.reject(new Error('async is unsupported')) }
  ]) {
    const gate = createRaidVoicePairAuthorization({ ...f.options, pairPrivacy });
    t.after(() => gate.close());
    assert.deepEqual(gate.check(f.request), unavailable);
  }
});

test('real social pair policy blocks either direction and reflects unblock without stale success', async (t) => {
  const directory = join(fileURLToPath(new URL('.', import.meta.url)), `.voice-social-${randomUUID()}`);
  mkdirSync(directory);
  const filename = join(directory, 'social.sqlite');
  let store;
  let decision;
  t.after(() => {
    decision?.close();
    store?.close();
    rmSync(directory, { recursive: true, force: true });
  });
  store = new LocalSocialStore({ filename });
  const social = createSocialService({
    store,
    identity: {
      authenticate: (accountId) => ({ ok: true, principal: { accountId } }),
      validateAccountId: (accountId) => /^account_[12]$/.test(accountId)
    },
    authorization: { authorize: () => true },
    clock: { now: () => 1000 }
  });
  const f = fixture(true);
  decision = createLocalVoicePrivacyDecision({
    filename,
    serviceAuthorization: { authorize: ({ serviceContext, binding }) =>
      serviceContext === 'trusted-server-test-only' && binding.serverId === 'server-1' &&
      binding.leaseVersion === f.server.leaseVersion },
    privacyPolicy: { mayCommunicate: () => true }
  });
  let socialAvailable = true;
  const pairPrivacy = createLocalVoicePairCheck({
    decision, serviceContext: 'trusted-server-test-only',
    assignment: { resolve: () => {
      if (!socialAvailable) throw new Error('assignment unavailable');
      const a = f.matchmaking.allocations.getAllocation(f.request.allocationId);
      return { allocationId: a.allocationId, ...a.serverAssignment, state: a.state };
    } },
    onError: () => {}
  });
  // Use one actual matchmaking authority for both the voice bindings and the social resolver.
  const voice = pairFixture(t, pairPrivacy, f);
  assert.equal(voice.gate.check(voice.request).ok, true);
  for (const [actor, target] of [['account_2', 'account_1'], ['account_1', 'account_2']]) {
    const block = await social.blockAccount(actor, { accountId: target, idempotencyKey: `block-${actor}` });
    assert.equal(block.ok, true);
    voice.emit();
    assert.deepEqual(voice.gate.check(voice.request), unavailable);
    await social.unblockAccount(actor, { accountId: target, idempotencyKey: `unblock-${actor}` });
    voice.emit();
    assert.equal(voice.gate.check(voice.request).ok, true);
  }
  socialAvailable = false;
  assert.deepEqual(voice.gate.check(voice.request), unavailable);
});

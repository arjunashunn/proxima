import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { resolve } from 'node:path';
import { createMatchmakingHttpServer, createSqliteMatchmakingStore, createSqlitePartyAuthority, createTransactionalMatchmaking, createHmacSigner, SCHEMA_VERSION } from '../src/index.js';
import { setup, TEST_CONFIG } from './helpers.js';

const PLAYER_TOKEN = 'player-token-value-with-at-least-32-characters';
const PARTY_MEMBER_TOKEN = 'party-member-token-with-at-least-32-characters';
const PARTY_MEMBER_TWO_TOKEN = 'party-member-two-token-at-least-32-characters';
const SERVER_TOKEN = 'server-token-value-with-at-least-32-characters';

function authenticator(playerPartyId = 'party-a') {
  return {
    authenticate(credential) {
      if (credential === PLAYER_TOKEN) {
        return {
          trusted: true,
          id: 'player-a1',
          kind: 'game_player',
          accountId: 'a1',
          characterId: 'c1',
          sessionId: 's-a1',
          partyId: null,
        };
      }
      if (credential === PARTY_MEMBER_TOKEN) {
        return {
          trusted: true,
          id: 'player-a1',
          kind: 'game_player',
          accountId: 'a1',
          characterId: 'c1',
          sessionId: 's-a1',
          partyId: playerPartyId,
        };
      }
      if (credential === PARTY_MEMBER_TWO_TOKEN) {
        return {
          trusted: true,
          id: 'player-a2',
          kind: 'game_player',
          accountId: 'a2',
          characterId: 'c2',
          sessionId: 's-a2',
          partyId: playerPartyId,
        };
      }
      if (credential === SERVER_TOKEN) {
        return {
          trusted: true,
          id: 'server-s1',
          kind: 'dedicated_server',
          serverId: 's1',
          leaseVersion: 1,
        };
      }
      return null;
    },
  };
}

async function listen(server) {
  await new Promise((resolveListen, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', () => {
      server.removeListener('error', reject);
      resolveListen();
    });
  });
  return `http://127.0.0.1:${server.address().port}`;
}

async function close(server) {
  if (server.listening) {
    if (typeof server.closeAllConnections === 'function') server.closeAllConnections();
    await new Promise((resolveClose) => server.close(resolveClose));
  }
}

async function request(origin, { method = 'GET', token, path, body } = {}) {
  const response = await fetch(origin + path, {
    method,
    headers: {
      ...(token ? { Authorization: `Bearer ${token}` } : {}),
      ...(body ? { 'Content-Type': 'application/json' } : {}),
    },
    body: body ? JSON.stringify(body) : undefined,
  });
  return { status: response.status, ...(await response.json()) };
}

test('authenticated HTTP boundary creates, reads, and withdraws a solo ticket', async (t) => {
  const f = setup();
  f.readyServer('s1');
  const server = createMatchmakingHttpServer({
    matchmaking: f.mm,
    authenticator: authenticator(),
  });
  t.after(() => close(server));
  const origin = await listen(server);

  const created = await request(origin, {
    method: 'POST',
    token: PLAYER_TOKEN,
    path: '/v1/matchmaking/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'http-ticket-1' },
  });
  assert.equal(created.status, 200);
  assert.equal(created.ticket.state, 'QUEUED');
  const ticketId = created.ticket.queueTicketId;

  assert.equal((await request(origin, {
    token: PLAYER_TOKEN,
    path: `/v1/matchmaking/tickets/${ticketId}`,
  })).ticket.queueTicketId, ticketId);

  const withdrawn = await request(origin, {
    method: 'POST',
    token: PLAYER_TOKEN,
    path: `/v1/matchmaking/tickets/${ticketId}/withdraw`,
    body: { schemaVersion: SCHEMA_VERSION, idempotencyKey: 'http-withdraw-1' },
  });
  assert.equal(withdrawn.status, 200);
  assert.equal(withdrawn.ticket.state, 'CANCELLED');
  assert.equal(withdrawn.ticket.terminalReason, 'PARTY_WITHDRAWAL');

  const unauthenticated = await request(origin, { path: `/v1/matchmaking/tickets/${ticketId}` });
  assert.equal(unauthenticated.status, 401);
  assert.equal(unauthenticated.code, 'UNAUTHENTICATED');
});

test('authenticated HTTP boundary creates party tickets from a fresh trusted roster authority', async (t) => {
  const f = setup();
  f.readyServer('s1');
  let resolutions = 0;
  let partyState = {
    partyId: 'party-a',
    leaderAccountId: 'a1',
    roster: [
      { accountId: 'a1', characterId: 'c1', sessionId: 's-a1', readiness: 'READY' },
      { accountId: 'a2', characterId: 'c2', sessionId: 's-a2', readiness: 'READY' },
    ],
  };
  const partyAuthority = {
    resolveParty({ partyId, principal }) {
      resolutions++;
      if (partyId !== 'party-a' || principal.accountId !== 'a1') return { ok: false, code: 'PARTY_NOT_AUTHORIZED' };
      return partyState;
    },
  };
  const server = createMatchmakingHttpServer({
    matchmaking: f.mm,
    authenticator: authenticator(),
    partyAuthority,
  });
  t.after(() => close(server));
  const origin = await listen(server);

  const created = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: '/v1/matchmaking/parties/party-a/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'party-http-1' },
  });
  assert.equal(created.status, 200);
  assert.equal(created.ticket.participantRoster.length, 2);
  assert.deepEqual(created.ticket.participantRoster.map((member) => member.accountId), ['a1', 'a2']);
  assert.equal(resolutions, 1);

  const forged = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: '/v1/matchmaking/parties/party-a/tickets',
    body: {
      schemaVersion: SCHEMA_VERSION,
      raidConfigVersion: 'rc1',
      idempotencyKey: 'party-http-forged',
      roster: [{ accountId: 'a9', characterId: 'c9', sessionId: 's-a9', readiness: 'READY' }],
    },
  });
  assert.equal(forged.status, 400);
  assert.equal(resolutions, 1);

  partyState = { ...partyState, roster: [{ accountId: 'a1', characterId: 'c1', sessionId: 's-a1', readiness: 'NOT_READY' }] };
  const noReady = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: '/v1/matchmaking/parties/party-a/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'party-http-not-ready' },
  });
  assert.equal(noReady.status, 502);
  assert.equal(noReady.code, 'INVALID_PARTY_AUTHORITY_RESPONSE');
  assert.equal(resolutions, 2);

  partyAuthority.resolveParty = async () => partyState;
  const unavailable = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: '/v1/matchmaking/parties/party-a/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'party-http-async' },
  });
  assert.equal(unavailable.status, 503);
  assert.equal(unavailable.code, 'PARTY_AUTHORITY_UNAVAILABLE');

  const memberTwoRead = await request(origin, {
    token: PARTY_MEMBER_TWO_TOKEN,
    path: `/v1/matchmaking/tickets/${created.ticket.queueTicketId}`,
  });
  assert.equal(memberTwoRead.status, 200);
});

test('durable party authority is writable and consented through HTTP and survives reopen', async (t) => {
  const filename = resolve('test', `.party-http-${randomUUID()}.db`);
  const sessions = new Map([
    ['s-a1', { accountId: 'a1', characterId: 'c1', sessionId: 's-a1', sessionState: 'ACTIVE', identityRevision: 1 }],
    ['s-a2', { accountId: 'a2', characterId: 'c2', sessionId: 's-a2', sessionState: 'ACTIVE', identityRevision: 1 }],
  ]);
  const identity = {
    resolveSession: (sessionId) => sessions.get(sessionId) ? { ...sessions.get(sessionId) } : null,
    resolveParticipant: ({ accountId, characterId, sessionId }) => {
      const session = sessions.get(sessionId);
      return session && session.accountId === accountId && session.characterId === characterId
        && session.sessionState === 'ACTIVE'
        ? { ok: true, identityRevision: session.identityRevision }
        : { ok: false, reason: 'IDENTITY_INVALID' };
    },
  };
  let partyAuthority = createSqlitePartyAuthority({
    filename,
    identity,
    clock: { now: () => 1000 },
    ids: { next: (prefix) => `${prefix}-${randomUUID()}` },
  });
  const f = setup();
  f.readyServer('s1');
  let server = createMatchmakingHttpServer({
    matchmaking: f.mm,
    authenticator: authenticator(),
    partyAuthority,
  });
  const origin = await listen(server);

  const created = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: '/v1/matchmaking/parties',
    body: { schemaVersion: SCHEMA_VERSION, idempotencyKey: 'durable-party-create' },
  });
  assert.equal(created.status, 200);
  const partyId = created.party.partyId;

  const invited = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: `/v1/matchmaking/parties/${partyId}/invitations`,
    body: { schemaVersion: SCHEMA_VERSION, targetSessionId: 's-a2', idempotencyKey: 'durable-party-invite' },
  });
  assert.equal(invited.status, 200);

  const wrongConsent = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: `/v1/matchmaking/invitations/${invited.invitation.invitationId}/accept`,
    body: { schemaVersion: SCHEMA_VERSION, idempotencyKey: 'wrong-consent' },
  });
  assert.equal(wrongConsent.status, 403);

  const accepted = await request(origin, {
    method: 'POST',
    token: PARTY_MEMBER_TWO_TOKEN,
    path: `/v1/matchmaking/invitations/${invited.invitation.invitationId}/accept`,
    body: { schemaVersion: SCHEMA_VERSION, idempotencyKey: 'durable-party-accept' },
  });
  assert.equal(accepted.status, 200);
  assert.equal(accepted.invitation.state, 'ACCEPTED');

  await close(server);
  partyAuthority.close();
  partyAuthority = createSqlitePartyAuthority({
    filename,
    identity,
    clock: { now: () => 1000 },
    ids: { next: (prefix) => `${prefix}-${randomUUID()}` },
  });
  server = createMatchmakingHttpServer({
    matchmaking: f.mm,
    authenticator: authenticator(partyId),
    partyAuthority,
  });
  const reopenedOrigin = await listen(server);
  const queued = await request(reopenedOrigin, {
    method: 'POST',
    token: PARTY_MEMBER_TOKEN,
    path: `/v1/matchmaking/parties/${partyId}/tickets`,
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'durable-party-ticket' },
  });
  assert.equal(queued.status, 200);
  assert.equal(queued.ticket.participantRoster.length, 2);

  const recovered = await request(reopenedOrigin, {
    token: PARTY_MEMBER_TWO_TOKEN,
    path: `/v1/matchmaking/tickets/${queued.ticket.queueTicketId}`,
  });
  assert.equal(recovered.status, 200);

  await close(server);
  partyAuthority.close();
  for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
});

test('authenticated server boundary accepts, grants, validates, and confirms a fenced allocation', async (t) => {
  const f = setup({}, {
    serverAuth: { verify: ({ credential }) => credential === 'good-cred' || credential === SERVER_TOKEN },
  });
  f.readyServer('s1');
  const ticket = f.mm.queue.createTicket(f.ticketReq());
  const allocation = f.alloc(ticket.queueTicketId);
  const server = createMatchmakingHttpServer({
    matchmaking: f.mm,
    authenticator: authenticator(),
  });
  t.after(() => close(server));
  const origin = await listen(server);

  const accepted = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: `/v1/matchmaking/allocations/${allocation.allocationId}/accept`,
    body: { schemaVersion: SCHEMA_VERSION },
  });
  assert.equal(accepted.status, 200);
  assert.equal(accepted.allocation.state, 'ADMISSION_PENDING');

  const granted = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: `/v1/matchmaking/allocations/${allocation.allocationId}/grants`,
    body: { accountId: 'a1', sessionId: 's-a1' },
  });
  assert.equal(granted.status, 200);

  const validated = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: `/v1/matchmaking/allocations/${allocation.allocationId}/admissions/validate`,
    body: { token: granted.grant.token, sessionId: 's-a1' },
  });
  assert.equal(validated.status, 200);
  assert.equal(validated.ok, true);

  const confirmed = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: `/v1/matchmaking/allocations/${allocation.allocationId}/admissions/confirm`,
    body: { accountId: 'a1', result: 'ACCEPTED', reason: 'READY', idempotencyKey: 'confirm-http-1' },
  });
  assert.equal(confirmed.status, 200);
  assert.equal(confirmed.allocation.state, 'ACTIVE');

  const heartbeat = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: '/v1/matchmaking/servers/s1/leases/1/heartbeat',
    body: {
      schemaVersion: SCHEMA_VERSION,
      sequence: 2,
      processState: 'ALLOCATED',
      healthState: 'HEALTHY',
      allocationId: allocation.allocationId,
    },
  });
  assert.equal(heartbeat.status, 200);
  assert.equal(heartbeat.server.allocationId, allocation.allocationId);

  const wrongLease = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: '/v1/matchmaking/servers/s1/leases/2/disconnect',
    body: {
      allocationId: allocation.allocationId,
      reason: 'SERVER_DISCONNECT',
      idempotencyKey: 'disconnect-wrong-lease',
    },
  });
  assert.equal(wrongLease.status, 403);
  assert.equal(wrongLease.code, 'FORBIDDEN');

  const disconnected = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: '/v1/matchmaking/servers/s1/leases/1/disconnect',
    body: {
      allocationId: allocation.allocationId,
      reason: 'SERVER_DISCONNECT',
      idempotencyKey: 'disconnect-http-1',
    },
  });
  assert.equal(disconnected.status, 200);
  assert.equal(disconnected.allocation.state, 'RELEASED');
  assert.equal(disconnected.allocation.terminalReason, 'RECONCILIATION_REQUIRED');
});

test('server and player principals cannot use each other transport operations', async (t) => {
  const f = setup();
  f.readyServer('s1');
  const server = createMatchmakingHttpServer({ matchmaking: f.mm, authenticator: authenticator() });
  t.after(() => close(server));
  const origin = await listen(server);

  const playerServerRoute = await request(origin, {
    method: 'POST',
    token: PLAYER_TOKEN,
    path: '/v1/matchmaking/allocations/al-missing/accept',
    body: { schemaVersion: SCHEMA_VERSION },
  });
  assert.equal(playerServerRoute.status, 403);

  const serverPlayerRoute = await request(origin, {
    method: 'POST',
    token: SERVER_TOKEN,
    path: '/v1/matchmaking/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'bad' },
  });
  assert.equal(serverPlayerRoute.status, 403);
});

test('HTTP ticket state survives SQLite reopen', async (t) => {
  const filename = resolve('test', `.matchmaking-http-${randomUUID()}.db`);
  const store = createSqliteMatchmakingStore({ filename, config: TEST_CONFIG });
  let f = setup({}, { signer: createHmacSigner('local-test-key'), ids: { next: (prefix) => `${prefix}-${randomUUID()}` }, },
    ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store }));
  const firstServer = createMatchmakingHttpServer({ matchmaking: f.mm, authenticator: authenticator() });
  t.after(() => close(firstServer));
  const origin = await listen(firstServer);
  const created = await request(origin, {
    method: 'POST',
    token: PLAYER_TOKEN,
    path: '/v1/matchmaking/tickets',
    body: { schemaVersion: SCHEMA_VERSION, raidConfigVersion: 'rc1', idempotencyKey: 'durable-http-ticket' },
  });
  assert.equal(created.status, 200);
  const ticketId = created.ticket.queueTicketId;
  await close(firstServer);
  store.close();

  const reopenedStore = createSqliteMatchmakingStore({ filename, config: TEST_CONFIG });
  f = setup({}, { signer: createHmacSigner('local-test-key'), ids: { next: (prefix) => `${prefix}-${randomUUID()}` }, },
    ({ events, ...options }) => createTransactionalMatchmaking({ ...options, store: reopenedStore }));
  const reopenedServer = createMatchmakingHttpServer({ matchmaking: f.mm, authenticator: authenticator() });
  t.after(async () => {
    await close(reopenedServer);
    reopenedStore.close();
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
  const reopenedOrigin = await listen(reopenedServer);
  const recovered = await request(reopenedOrigin, { token: PLAYER_TOKEN, path: `/v1/matchmaking/tickets/${ticketId}` });
  assert.equal(recovered.status, 200);
  assert.equal(recovered.ticket.queueTicketId, ticketId);
  assert.equal(recovered.ticket.state, 'QUEUED');
});

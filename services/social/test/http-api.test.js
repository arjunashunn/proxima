import test from 'node:test';
import assert from 'node:assert/strict';
import { createSocialHttpServer } from '../src/http-api.js';
import { makeFixture } from './fixtures.js';

async function listen(t, social, errors = []) {
  const server = createSocialHttpServer({
    social, mode: 'local-development', onError: (error) => errors.push(error),
  });
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  t.after(() => new Promise((resolve, reject) => server.close((error) => error ? reject(error) : resolve())));
  return `http://127.0.0.1:${server.address().port}`;
}

async function send(base, path, token, body) {
  const response = await fetch(`${base}${path}`, {
    method: body === undefined ? 'GET' : 'POST',
    headers: {
      ...(token ? { Authorization: `Bearer ${token}` } : {}),
      ...(body === undefined ? {} : { 'Content-Type': 'application/json' }),
    },
    ...(body === undefined ? {} : { body: JSON.stringify(body) }),
  });
  return { status: response.status, body: await response.json() };
}

test('authenticated HTTP friends journey preserves identity, permissions and idempotency', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const errors = [];
  const base = await listen(t, social, errors);

  assert.equal((await send(base, '/v1/friends', null)).status, 401);
  const input = { recipientAccountId: 'account-b', idempotencyKey: 'request-1' };
  const sent = await send(base, '/v1/friends/requests', 'account-a', input);
  assert.equal(sent.status, 200);
  assert.equal(sent.body.state, 'PENDING');
  assert.deepEqual((await send(base, '/v1/friends/requests', 'account-a', input)).body, sent.body);
  const accept = { requestId: sent.body.requestId, response: 'ACCEPT', idempotencyKey: 'accept-1' };
  assert.equal((await send(base, '/v1/friends/requests/respond', 'account-c', accept)).status, 404);
  assert.equal((await send(base, '/v1/friends/requests/respond', 'account-b', accept)).body.state, 'ACCEPTED');
  assert.equal((await send(base, '/v1/friends', 'account-a')).body.friends[0].accountId, 'account-b');
  assert.equal((await send(base, '/v1/friends/block', 'account-a', {
    accountId: 'account-b', idempotencyKey: 'block-1',
  })).body.state, 'BLOCKED');
  assert.deepEqual((await send(base, '/v1/friends', 'account-b')).body.friends, []);
  const blocked = await send(base, '/v1/friends/requests', 'account-b', {
    recipientAccountId: 'account-a', idempotencyKey: 'blocked-request',
  });
  assert.equal(blocked.status, 404);
  assert.equal(blocked.body.error.code, 'NOT_FOUND_OR_HIDDEN');
  assert.deepEqual(errors, []);
});

test('HTTP transport rejects malformed requests and reports unexpected failures privately', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const errors = [];
  const base = await listen(t, { ...social, listFriends: async () => { throw new Error('private failure'); } }, errors);
  const get = await send(base, '/v1/friends', 'account-a');
  assert.equal(get.status, 500);
  assert.deepEqual(get.body, { ok: false, error: { code: 'INTERNAL_ERROR' } });
  assert.equal(errors.length, 1);
  assert.equal(errors[0].message, 'private failure');
  const endpoint = `${base}/v1/friends/requests`;
  const request = (body, contentType = 'application/json') => fetch(endpoint, {
    method: 'POST', headers: { Authorization: 'Bearer account-a', 'Content-Type': contentType }, body,
  });
  assert.equal((await request('{')).status, 400);
  assert.equal((await request('{}', 'text/plain')).status, 415);
  assert.equal((await request(JSON.stringify({ value: 'x'.repeat(8192) }))).status, 413);
  assert.equal((await send(base, '/v1/unknown', 'account-a')).status, 404);
  assert.deepEqual(errors.map((error) => error.message), ['private failure']);
});

test('guild HTTP routes enforce invitations and consensual ownership transfer', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const errors = [];
  const base = await listen(t, social, errors);
  const guild = await send(base, '/v1/guilds', 'account-a', {
    name: 'Crew', idempotencyKey: 'guild-create',
  });
  assert.equal(guild.status, 200);
  const guildId = guild.body.guildId;
  assert.equal((await send(base, '/v1/guilds/leave', 'account-a', {
    guildId, idempotencyKey: 'owner-leave',
  })).status, 409);
  const invite = await send(base, '/v1/guilds/invitations', 'account-a', {
    guildId, accountId: 'account-b', idempotencyKey: 'invite',
  });
  const invitation = { invitationId: invite.body.invitationId, response: 'ACCEPT', idempotencyKey: 'accept' };
  assert.equal((await send(base, '/v1/guilds/invitations/respond', 'account-c', invitation)).status, 404);
  assert.equal((await send(base, '/v1/guilds/invitations/respond', 'account-b', invitation)).body.state, 'ACCEPTED');
  const transfer = await send(base, '/v1/guilds/transfers', 'account-a', {
    guildId, accountId: 'account-b', idempotencyKey: 'propose',
  });
  assert.equal((await send(base, '/v1/guilds/transfers/respond', 'account-b', {
    transferId: transfer.body.transferId, response: 'ACCEPT', idempotencyKey: 'transfer',
  })).body.state, 'ACCEPTED');
  assert.equal((await send(base, '/v1/guilds/disband', 'account-a', {
    guildId, idempotencyKey: 'former-owner',
  })).status, 404);
  assert.equal((await send(base, '/v1/guilds/disband', 'account-b', {
    guildId, idempotencyKey: 'disband',
  })).body.state, 'DISBANDED');
  assert.deepEqual(errors, []);
});

test('HTTP transport requires an explicit secure configuration', () => {
  const social = Object.fromEntries([
    'createFriendRequest', 'respondToFriendRequest', 'withdrawFriendRequest', 'removeFriend',
    'blockAccount', 'unblockAccount', 'listFriendRequests', 'listFriends',
    'createGuild', 'inviteGuildMember', 'respondToGuildInvitation', 'cancelGuildInvitation',
    'leaveGuild', 'removeGuildMember', 'listGuildMembers', 'proposeGuildTransfer',
    'respondToGuildTransfer', 'cancelGuildTransfer', 'disbandGuild', 'listGuilds',
    'listGuildInvitations', 'listGuildTransfers',
  ].map((name) => [name, () => {}]));
  assert.throws(() => createSocialHttpServer({ social, onError() {} }), /explicit transport mode/);
  assert.throws(() => createSocialHttpServer({ social, mode: 'tls', onError() {} }), /TLS mode/);
  assert.throws(() => createSocialHttpServer({ social, mode: 'local-development' }), /error reporter/);
});

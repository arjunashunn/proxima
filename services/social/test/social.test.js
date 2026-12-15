import test from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { LocalSocialStore } from '../src/index.js';
import { makeFixture, runWorker } from './fixtures.js';

test('authenticated friend lifecycle supports request, acceptance, removal, and block', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);

  const sent = await social.createFriendRequest('account-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'send-1',
  });
  assert.equal(sent.ok, true);
  assert.equal(sent.state, 'PENDING');

  const duplicateReverse = await social.createFriendRequest('account-b', {
    recipientAccountId: 'account-a', idempotencyKey: 'send-reverse',
  });
  assert.equal(duplicateReverse.requestId, sent.requestId);
  assert.equal(duplicateReverse.requesterAccountId, 'account-a');
  assert.deepEqual(JSON.parse(JSON.stringify(
    (await social.listFriendRequests('account-b', { direction: 'INCOMING' })).requests,
  )), [
    { requestId: sent.requestId, accountId: 'account-a', createdAt: sent.createdAt },
  ]);

  const accepted = await social.respondToFriendRequest('account-b', {
    requestId: sent.requestId, response: 'ACCEPT', idempotencyKey: 'accept-1',
  });
  assert.equal(accepted.state, 'ACCEPTED');
  assert.equal((await social.listFriends('account-a')).friends[0].accountId, 'account-b');
  assert.equal((await social.listFriends('account-b')).friends[0].accountId, 'account-a');

  const removed = await social.removeFriend('account-a', {
    friendAccountId: 'account-b', idempotencyKey: 'remove-1',
  });
  assert.equal(removed.state, 'REMOVED');
  assert.deepEqual(await social.removeFriend('account-a', {
    friendAccountId: 'account-b', idempotencyKey: 'remove-1',
  }), removed);
  assert.deepEqual((await social.listFriends('account-a')).friends, []);
  assert.deepEqual((await social.listFriends('account-b')).friends, []);

  const blocked = await social.blockAccount('account-a', {
    accountId: 'account-b', idempotencyKey: 'block-1',
  });
  assert.equal(blocked.state, 'BLOCKED');
  const deniedRequest = await social.createFriendRequest('account-b', {
    recipientAccountId: 'account-a', idempotencyKey: 'blocked-request',
  });
  assert.deepEqual(deniedRequest, { ok: false, error: { code: 'BLOCKED' } });

  assert.equal((await social.unblockAccount('account-a', {
    accountId: 'account-b', idempotencyKey: 'unblock-1',
  })).state, 'UNBLOCKED');
  assert.deepEqual((await social.listFriends('account-a')).friends, []);
  assert.equal((await social.createFriendRequest('account-b', {
    recipientAccountId: 'account-a', idempotencyKey: 'after-unblock',
  })).state, 'PENDING');
  store.close();
});

test('decline and requester withdrawal are authenticated terminal transitions', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const declinedRequest = await social.createFriendRequest('account-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'decline-create',
  });
  assert.equal((await social.respondToFriendRequest('account-b', {
    requestId: declinedRequest.requestId, response: 'DECLINE', idempotencyKey: 'decline',
  })).state, 'DECLINED');
  assert.deepEqual(await social.respondToFriendRequest('account-a', {
    requestId: declinedRequest.requestId, response: 'ACCEPT', idempotencyKey: 'wrong-recipient',
  }), { ok: false, error: { code: 'NOT_FOUND_OR_HIDDEN' } });

  const withdrawnRequest = await social.createFriendRequest('account-a', {
    recipientAccountId: 'account-c', idempotencyKey: 'withdraw-create',
  });
  assert.equal((await social.withdrawFriendRequest('account-a', {
    requestId: withdrawnRequest.requestId, idempotencyKey: 'withdraw',
  })).state, 'WITHDRAWN');
  assert.deepEqual((await social.listFriendRequests('account-c', { direction: 'INCOMING' })).requests, []);
  store.close();
});

test('blocking an active friend removes the relationship without restoring it on unblock', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const request = await social.createFriendRequest('account-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'block-active-request',
  });
  await social.respondToFriendRequest('account-b', {
    requestId: request.requestId, response: 'ACCEPT', idempotencyKey: 'block-active-accept',
  });
  assert.equal((await social.listFriends('account-a')).friends.length, 1);
  assert.equal((await social.blockAccount('account-a', {
    accountId: 'account-b', idempotencyKey: 'block-active',
  })).state, 'BLOCKED');
  assert.deepEqual((await social.listFriends('account-a')).friends, []);
  await social.unblockAccount('account-a', {
    accountId: 'account-b', idempotencyKey: 'unblock-active',
  });
  assert.deepEqual((await social.listFriends('account-a')).friends, []);
  store.close();
});

test('identity and authorization are mandatory and fail closed', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  assert.deepEqual(await social.listFriends(null), {
    ok: false, error: { code: 'UNAUTHENTICATED' },
  });
  const { store: denyStore, social: forbidden } = service(filename, { deny: true });
  assert.deepEqual(await forbidden.createFriendRequest('account-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'denied',
  }), { ok: false, error: { code: 'FORBIDDEN' } });
  assert.equal((await social.createFriendRequest('account-a', {
    recipientAccountId: 'account-a', idempotencyKey: 'self',
  })).error.code, 'INVALID_ARGUMENT');
  store.close();
  denyStore.close();
});

test('committed state and idempotent response survive close and reopen', async (t) => {
  const { filename, service } = await makeFixture(t);
  let fixture = service(filename);
  const original = await fixture.social.createFriendRequest('account-a', {
    recipientAccountId: 'account-b', idempotencyKey: 'durable-request',
  });
  const accepted = await fixture.social.respondToFriendRequest('account-b', {
    requestId: original.requestId, response: 'ACCEPT', idempotencyKey: 'durable-accept',
  });
  fixture.store.close();

  fixture = service(filename, { offset: 100 });
  assert.deepEqual(await fixture.social.respondToFriendRequest('account-b', {
    requestId: original.requestId, response: 'ACCEPT', idempotencyKey: 'durable-accept',
  }), accepted);
  assert.equal((await fixture.social.listFriends('account-a')).friends[0].accountId, 'account-b');
  assert.deepEqual(await fixture.social.createFriendRequest('account-a', {
    recipientAccountId: 'account-c', idempotencyKey: 'durable-request',
  }), { ok: false, error: { code: 'CONFLICT' } });
  fixture.store.close();
});

test('local adapter refuses to adopt an unmarked existing SQLite database', async (t) => {
  const { filename } = await makeFixture(t);
  const unrelated = new DatabaseSync(filename);
  unrelated.exec('CREATE TABLE unrelated_records (value TEXT)');
  unrelated.close();
  assert.throws(() => new LocalSocialStore({ filename }), /unmarked database/);
});

test('independent SQLite connections serialize concurrent pair requests and accepts', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const sendResults = await Promise.all([
    runWorker({
      filename, action: 'send', accountId: 'account-a', recipientAccountId: 'account-b',
      idempotencyKey: 'worker-send-a',
    }),
    runWorker({
      filename, action: 'send', accountId: 'account-b', recipientAccountId: 'account-a',
      idempotencyKey: 'worker-send-b',
    }),
  ]);
  assert.ok(sendResults.every((result) => result.ok && result.state === 'PENDING'));
  assert.equal(sendResults[0].requestId, sendResults[1].requestId);
  const requests = await Promise.all([
    social.listFriendRequests('account-a', { direction: 'INCOMING' }),
    social.listFriendRequests('account-a', { direction: 'OUTGOING' }),
  ]);
  const request = requests.flatMap((result) => result.requests);
  assert.equal(request.length, 1);

  const acceptedBy = sendResults[0].recipientAccountId;
  const requestId = sendResults[0].requestId;
  const acceptResults = await Promise.all([
    runWorker({
      filename, action: 'accept', accountId: acceptedBy, requestId,
      idempotencyKey: 'worker-accept-a',
    }),
    runWorker({
      filename, action: 'accept', accountId: acceptedBy, requestId,
      idempotencyKey: 'worker-accept-b',
    }),
  ]);
  assert.ok(acceptResults.every((result) => result.ok && result.state === 'ACCEPTED'));
  assert.equal(acceptResults[0].relationshipId, acceptResults[1].relationshipId);
  assert.equal((await social.listFriends(acceptedBy)).friends.length, 1);
  store.close();
});

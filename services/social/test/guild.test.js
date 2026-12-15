import test from 'node:test';
import assert from 'node:assert/strict';
import { DatabaseSync } from 'node:sqlite';
import { createSocialService, unexpectedErrorResponse } from '../src/index.js';
import { makeFixture, runWorker } from './fixtures.js';

async function setupGuild(social) {
  return social.createGuild('owner', { name: 'Crew', idempotencyKey: 'guild-create' });
}

async function addMember(social, guildId, account, suffix = account) {
  const invite = await social.inviteGuildMember('owner', {
    guildId, accountId: account, idempotencyKey: `invite-${suffix}`,
  });
  assert.equal(invite.ok, true);
  const accepted = await social.respondToGuildInvitation(account, {
    invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: `accept-${suffix}`,
  });
  assert.equal(accepted.state, 'ACCEPTED');
  return invite;
}

test('guild invitations require owner authority and recipient consent; roles protect ownership', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const guild = await setupGuild(social);
  assert.equal(guild.role, 'OWNER');
  assert.deepEqual(await setupGuild(social), guild);
  assert.equal((await social.createGuild('owner', { name: 'Other', idempotencyKey: 'guild-create' })).error.code, 'CONFLICT');
  assert.equal((await social.listGuildMembers('stranger', { guildId: guild.guildId })).error.code, 'NOT_FOUND_OR_HIDDEN');
  const invite = await social.inviteGuildMember('owner', {
    guildId: guild.guildId, accountId: 'member', idempotencyKey: 'invite',
  });
  assert.equal((await social.listGuildInvitations('member')).invitations[0].invitationId, invite.invitationId);
  assert.equal((await social.respondToGuildInvitation('stranger', {
    invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: 'steal',
  })).error.code, 'NOT_FOUND_OR_HIDDEN');
  assert.equal((await social.listGuilds('member')).guilds.length, 0);
  const accepted = await social.respondToGuildInvitation('member', {
    invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: 'accept',
  });
  assert.equal(accepted.state, 'ACCEPTED');
  assert.deepEqual(await social.respondToGuildInvitation('member', {
    invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: 'accept',
  }), accepted);
  assert.deepEqual((await social.listGuildMembers('member', { guildId: guild.guildId })).members, [
    { accountId: 'owner', role: 'OWNER' }, { accountId: 'member', role: 'MEMBER' },
  ]);
  assert.equal((await social.inviteGuildMember('member', {
    guildId: guild.guildId, accountId: 'stranger', idempotencyKey: 'bad-invite',
  })).error.code, 'NOT_FOUND_OR_HIDDEN');
  assert.equal((await social.leaveGuild('owner', { guildId: guild.guildId, idempotencyKey: 'owner-leave' })).error.code,
    'OWNER_MUST_TRANSFER_OR_DISBAND');
  assert.equal((await social.removeGuildMember('member', {
    guildId: guild.guildId, accountId: 'owner', idempotencyKey: 'bad-remove',
  })).error.code, 'NOT_FOUND_OR_HIDDEN');
  assert.equal((await social.leaveGuild('member', { guildId: guild.guildId, idempotencyKey: 'leave' })).state, 'LEFT');
  assert.equal((await social.listGuilds('member')).guilds.length, 0);
  assert.equal((await social.disbandGuild('owner', { guildId: guild.guildId, idempotencyKey: 'disband' })).state, 'DISBANDED');
});

test('transfer requires target consent, invalidates old invites, survives restart, and retains one owner', async (t) => {
  const { filename, service } = await makeFixture(t);
  let { store, social } = service(filename);
  const guild = await setupGuild(social);
  await addMember(social, guild.guildId, 'member');
  const oldInvite = await social.inviteGuildMember('owner', {
    guildId: guild.guildId, accountId: 'outsider', idempotencyKey: 'old-invite',
  });
  const offer = await social.proposeGuildTransfer('owner', {
    guildId: guild.guildId, accountId: 'member', idempotencyKey: 'offer',
  });
  assert.equal((await social.listGuildTransfers('member')).transfers[0].transferId, offer.transferId);
  assert.equal((await social.respondToGuildTransfer('outsider', {
    transferId: offer.transferId, response: 'ACCEPT', idempotencyKey: 'steal-transfer',
  })).error.code, 'NOT_FOUND_OR_HIDDEN');
  const done = await social.respondToGuildTransfer('member', {
    transferId: offer.transferId, response: 'ACCEPT', idempotencyKey: 'transfer-accept',
  });
  store.close();
  ({ store, social } = service(filename, { offset: 100 }));
  assert.deepEqual(await social.respondToGuildTransfer('member', {
    transferId: offer.transferId, response: 'ACCEPT', idempotencyKey: 'transfer-accept',
  }), done);
  assert.deepEqual((await social.listGuildMembers('member', { guildId: guild.guildId })).members, [
    { accountId: 'member', role: 'OWNER' }, { accountId: 'owner', role: 'MEMBER' },
  ]);
  assert.deepEqual((await social.listGuildInvitations('outsider')).invitations, []);
  assert.equal((await social.respondToGuildInvitation('outsider', {
    invitationId: oldInvite.invitationId, response: 'ACCEPT', idempotencyKey: 'stale',
  })).error.code, 'INVALID_STATE');
  assert.equal((await social.removeGuildMember('member', {
    guildId: guild.guildId, accountId: 'owner', idempotencyKey: 'remove-former-owner',
  })).state, 'REMOVED');
});

test('block cancels pending offers and filters private member views', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const { guildId } = await setupGuild(social);
  await addMember(social, guildId, 'member');
  await addMember(social, guildId, 'other');
  const offer = await social.proposeGuildTransfer('owner', { guildId, accountId: 'member', idempotencyKey: 'offer' });
  await social.blockAccount('member', { accountId: 'owner', idempotencyKey: 'block-owner' });
  assert.deepEqual((await social.listGuilds('member')).guilds, []);
  assert.deepEqual((await social.listGuildTransfers('member')).transfers, []);
  await social.unblockAccount('member', { accountId: 'owner', idempotencyKey: 'unblock-owner' });
  assert.equal((await social.respondToGuildTransfer('member', {
    transferId: offer.transferId, response: 'ACCEPT', idempotencyKey: 'stale-offer',
  })).error.code, 'INVALID_STATE');
  await social.blockAccount('member', { accountId: 'other', idempotencyKey: 'block-other' });
  assert.deepEqual((await social.listGuildMembers('member', { guildId })).members, [
    { accountId: 'owner', role: 'OWNER' }, { accountId: 'member', role: 'MEMBER' },
  ]);
  const invite = await social.inviteGuildMember('owner', { guildId, accountId: 'outsider', idempotencyKey: 'invite-out' });
  await social.blockAccount('owner', { accountId: 'outsider', idempotencyKey: 'block-out' });
  await social.unblockAccount('owner', { accountId: 'outsider', idempotencyKey: 'unblock-out' });
  assert.equal((await social.respondToGuildInvitation('outsider', {
    invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: 'stale-invite',
  })).error.code, 'INVALID_STATE');
});

test('decline, cancellation, and member removal close stale offers', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const { guildId } = await setupGuild(social);
  let invite = await social.inviteGuildMember('owner', { guildId, accountId: 'member', idempotencyKey: 'i1' });
  assert.equal((await social.respondToGuildInvitation('member', {
    invitationId: invite.invitationId, response: 'DECLINE', idempotencyKey: 'decline',
  })).state, 'DECLINED');
  invite = await social.inviteGuildMember('owner', { guildId, accountId: 'member', idempotencyKey: 'i2' });
  assert.equal((await social.cancelGuildInvitation('owner', {
    invitationId: invite.invitationId, idempotencyKey: 'cancel',
  })).state, 'CANCELLED');
  await addMember(social, guildId, 'member', 'third');
  let transfer = await social.proposeGuildTransfer('owner', { guildId, accountId: 'member', idempotencyKey: 't1' });
  assert.equal((await social.cancelGuildTransfer('owner', { transferId: transfer.transferId, idempotencyKey: 'tc' })).state, 'CANCELLED');
  transfer = await social.proposeGuildTransfer('owner', { guildId, accountId: 'member', idempotencyKey: 't2' });
  assert.equal((await social.removeGuildMember('owner', { guildId, accountId: 'member', idempotencyKey: 'remove' })).state, 'REMOVED');
  assert.equal((await social.respondToGuildTransfer('member', {
    transferId: transfer.transferId, response: 'ACCEPT', idempotencyKey: 'late',
  })).error.code, 'INVALID_STATE');
});

test('racing removal and transfer acceptance cannot leave an ownerless guild', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store, social } = service(filename);
  const { guildId } = await setupGuild(social);
  await addMember(social, guildId, 'member');
  const offer = await social.proposeGuildTransfer('owner', { guildId, accountId: 'member', idempotencyKey: 'race-offer' });
  const results = await Promise.all([
    runWorker({ filename, accountId: 'owner', method: 'removeGuildMember',
      input: { guildId, accountId: 'member', idempotencyKey: 'race-remove' } }),
    runWorker({ filename, accountId: 'member', method: 'respondToGuildTransfer',
      input: { transferId: offer.transferId, response: 'ACCEPT', idempotencyKey: 'race-accept' } }),
  ]);
  assert.equal(results.filter((result) => result.ok).length, 1);
  const owners = (await Promise.all(['owner', 'member'].map((account) => social.listGuilds(account))))
    .flatMap((result) => result.guilds).filter((guild) => guild.role === 'OWNER');
  assert.equal(owners.length, 1);
});

test('concurrent retries accept one invitation and persist the same receipt', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const { guildId } = await setupGuild(social);
  const invite = await social.inviteGuildMember('owner', {
    guildId, accountId: 'member', idempotencyKey: 'race-invite',
  });
  const worker = {
    filename, accountId: 'member', method: 'respondToGuildInvitation',
    input: { invitationId: invite.invitationId, response: 'ACCEPT', idempotencyKey: 'same-accept' },
  };
  const [first, second] = await Promise.all([runWorker(worker), runWorker(worker)]);
  assert.equal(first.state, 'ACCEPTED');
  assert.deepEqual(first, second);
  assert.equal((await social.listGuildMembers('owner', { guildId })).members.length, 2);
});

test('v1 databases migrate transactionally and retain friend and idempotency records', async (t) => {
  const { filename, service } = await makeFixture(t);
  let fixture = service(filename);
  const request = await fixture.social.createFriendRequest('owner', {
    recipientAccountId: 'member', idempotencyKey: 'friend-before-migration',
  });
  fixture.store.close();
  const db = new DatabaseSync(filename);
  db.exec(`DROP TABLE guild_transfers; DROP TABLE guild_invitations;
    DROP TABLE guild_members; DROP TABLE guilds; PRAGMA user_version = 1`);
  db.close();
  fixture = service(filename);
  assert.deepEqual(await fixture.social.createFriendRequest('owner', {
    recipientAccountId: 'member', idempotencyKey: 'friend-before-migration',
  }), request);
  assert.equal((await setupGuild(fixture.social)).ok, true);
});

test('unexpected identity, policy, and store exceptions propagate; transport can sanitize', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { store } = service(filename);
  const broken = new Error('sensitive backend details');
  const identity = {
    authenticate: async () => ({ ok: true, principal: { accountId: 'owner' } }),
    validateAccountId: async () => true,
  };
  const authorization = { authorize: async () => true };
  const make = (overrides = {}) => createSocialService({
    store, identity, authorization, clock: { now: () => 1_800_000_000_000 }, ...overrides,
  });
  await assert.rejects(make({ identity: { ...identity, authenticate: async () => { throw broken; } } }).listGuilds('x'),
    (error) => error === broken);
  await assert.rejects(make({ identity: { ...identity, validateAccountId: async () => { throw broken; } } }).listGuilds('x'),
    (error) => error === broken);
  await assert.rejects(make({ authorization: { authorize: async () => { throw broken; } } }).listGuilds('x'),
    (error) => error === broken);
  store.close();
  await assert.rejects(make().listGuilds('x'));
  assert.deepEqual(unexpectedErrorResponse(), { ok: false, error: { code: 'INTERNAL_ERROR' } });
});

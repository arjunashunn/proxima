import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { resolve } from 'node:path';
import { createSqlitePartyAuthority, ManualClock, SequentialIds } from '../src/index.js';

function database(t) {
  const filename = resolve('test', `.party-authority-${randomUUID()}.db`);
  return filename;
}

function cleanup(t, filename) {
  t.after(() => {
    for (const suffix of ['', '-journal', '-wal', '-shm']) rmSync(filename + suffix, { force: true });
  });
}

function identityFixture() {
  const sessions = new Map([
    ['s-a1', { accountId: 'a1', characterId: 'c1', sessionId: 's-a1', sessionState: 'ACTIVE', identityRevision: 1 }],
    ['s-a2', { accountId: 'a2', characterId: 'c2', sessionId: 's-a2', sessionState: 'ACTIVE', identityRevision: 1 }],
  ]);
  return {
    sessions,
    identity: {
      resolveSession(sessionId) {
        return sessions.get(sessionId) ? { ...sessions.get(sessionId) } : null;
      },
      resolveParticipant({ accountId, characterId, sessionId }) {
        const session = sessions.get(sessionId);
        if (!session || session.accountId !== accountId || session.characterId !== characterId
          || session.sessionState !== 'ACTIVE') return { ok: false, reason: 'IDENTITY_INVALID' };
        return { ok: true, identityRevision: session.identityRevision };
      },
    },
  };
}

const principal = (accountId) => ({
  trusted: true,
  kind: 'game_player',
  id: `player-${accountId}`,
  accountId,
  characterId: accountId === 'a1' ? 'c1' : 'c2',
  sessionId: `s-${accountId}`,
});

function open(filename, identity) {
  return createSqlitePartyAuthority({
    filename,
    identity,
    clock: new ManualClock(1000),
    ids: new SequentialIds(),
  });
}

test('durable party invitation requires target consent and canonical session binding', (t) => {
  const filename = database(t);
  const fixture = identityFixture();
  const party = open(filename, fixture.identity);

  const created = party.createParty({ principal: principal('a1'), idempotencyKey: 'create-1' });
  assert.equal(created.ok, true);
  const partyId = created.partyId;
  assert.equal(created.revision, 1);

  const invited = party.inviteMember({
    partyId,
    principal: principal('a1'),
    targetSessionId: 's-a2',
    idempotencyKey: 'invite-1',
  });
  assert.equal(invited.ok, true);
  assert.equal(invited.state, 'PENDING');

  assert.equal(party.inviteMember({
    partyId,
    principal: principal('a1'),
    targetSessionId: 'wrong',
    idempotencyKey: 'invite-wrong',
  }).code, 'IDENTITY_INVALID');

  const accepted = party.respondToInvitation({
    invitationId: invited.invitationId,
    principal: principal('a2'),
    response: 'ACCEPT',
    idempotencyKey: 'accept-1',
  });
  assert.equal(accepted.ok, true);
  assert.equal(accepted.state, 'ACCEPTED');

  const resolved = party.resolveParty({ partyId, principal: principal('a2') });
  assert.equal(resolved.ok, true);
  assert.deepEqual(resolved.roster.map((member) => member.accountId), ['a1', 'a2']);
  assert.equal(resolved.revision, 3);

  fixture.sessions.get('s-a2').identityRevision = 2;
  assert.equal(party.resolveParty({ partyId, principal: principal('a2') }).code, 'IDENTITY_INVALID');
  fixture.sessions.get('s-a2').identityRevision = 1;
  party.close();
  cleanup(t, filename);
});

test('party readiness and leader changes use monotonic persisted revisions', (t) => {
  const filename = database(t);
  const fixture = identityFixture();
  const party = open(filename, fixture.identity);
  const created = party.createParty({ principal: principal('a1'), idempotencyKey: 'create-2' });
  const invited = party.inviteMember({
    partyId: created.partyId,
    principal: principal('a1'),
    targetSessionId: 's-a2',
    idempotencyKey: 'invite-2',
  });
  assert.equal(party.respondToInvitation({
    invitationId: invited.invitationId,
    principal: principal('a2'),
    response: 'ACCEPT',
    idempotencyKey: 'accept-2',
  }).ok, true);

  assert.equal(party.updateReadiness({
    partyId: created.partyId,
    principal: principal('a2'),
    state: 'NOT_READY',
    revision: 2,
    idempotencyKey: 'readiness-2',
  }).state, 'NOT_READY');
  assert.equal(party.updateReadiness({
    partyId: created.partyId,
    principal: principal('a2'),
    state: 'READY',
    revision: 2,
    idempotencyKey: 'readiness-stale',
  }).code, 'STALE_REVISION');
  assert.equal(party.updateReadiness({
    partyId: created.partyId,
    principal: principal('a2'),
    state: 'READY',
    revision: 3,
    idempotencyKey: 'readiness-3',
  }).partyRevision, 5);

  assert.equal(party.changeLeader({
    partyId: created.partyId,
    principal: principal('a1'),
    targetAccountId: 'a2',
    targetCharacterId: 'c2',
    idempotencyKey: 'leader-1',
  }).leaderAccountId, 'a2');
  assert.equal(party.changeLeader({
    partyId: created.partyId,
    principal: principal('a1'),
    targetAccountId: 'a2',
    targetCharacterId: 'c2',
    idempotencyKey: 'leader-forbidden',
  }).code, 'FORBIDDEN');
  party.close();
  cleanup(t, filename);
});

test('cross-connection invitation consent and reopen preserve authority state', (t) => {
  const filename = database(t);
  const fixture = identityFixture();
  const first = open(filename, fixture.identity);
  const second = open(filename, fixture.identity);
  const created = first.createParty({ principal: principal('a1'), idempotencyKey: 'create-race' });
  const invited = first.inviteMember({
    partyId: created.partyId,
    principal: principal('a1'),
    targetSessionId: 's-a2',
    idempotencyKey: 'invite-race',
  });

  const left = second.respondToInvitation({
    invitationId: invited.invitationId,
    principal: principal('a2'),
    response: 'ACCEPT',
    idempotencyKey: 'accept-race',
  });
  const right = first.respondToInvitation({
    invitationId: invited.invitationId,
    principal: principal('a2'),
    response: 'ACCEPT',
    idempotencyKey: 'accept-race',
  });
  assert.equal(left.ok, true);
  assert.deepEqual(right, left);

  first.close();
  second.close();
  const reopened = open(filename, fixture.identity);
  const resolved = reopened.resolveParty({ partyId: created.partyId, principal: principal('a2') });
  assert.equal(resolved.ok, true);
  assert.equal(resolved.revision, 3);
  reopened.close();
  cleanup(t, filename);
});

test('party retries require the original fresh session and identical request', (t) => {
  const filename = database(t);
  const fixture = identityFixture();
  const party = open(filename, fixture.identity);
  t.after(() => party.close());
  cleanup(t, filename);
  const created = party.createParty({ principal: principal('a1'), idempotencyKey: 'create' });
  const invite = { partyId: created.partyId, principal: principal('a1'), targetSessionId: 's-a2', idempotencyKey: 'invite' };
  const invitation = party.inviteMember(invite);
  assert.deepEqual(party.inviteMember(invite), invitation);
  assert.equal(party.inviteMember({ ...invite, targetSessionId: 's-a1' }).code, 'IDEMPOTENCY_CONFLICT');
  assert.equal(party.inviteMember({ ...invite, principal: principal('a2') }).code, 'FORBIDDEN');

  const accept = { invitationId: invitation.invitationId, principal: principal('a2'), response: 'ACCEPT', idempotencyKey: 'response' };
  const accepted = party.respondToInvitation(accept);
  assert.deepEqual(party.respondToInvitation(accept), accepted);
  assert.equal(party.respondToInvitation({ ...accept, principal: principal('a1') }).code, 'FORBIDDEN');
  assert.equal(party.respondToInvitation({ ...accept, response: 'DECLINE' }).code, 'IDEMPOTENCY_CONFLICT');
  assert.equal(party.respondToInvitation({ ...accept, response: 'DECLINE', idempotencyKey: 'other' }).code, 'INVITATION_STATE_INVALID');

  const readiness = { partyId: created.partyId, principal: principal('a2'), state: 'NOT_READY', revision: 2, idempotencyKey: 'ready' };
  const updated = party.updateReadiness(readiness);
  assert.deepEqual(party.updateReadiness(readiness), updated);
  assert.equal(party.updateReadiness({ ...readiness, state: 'READY' }).code, 'IDEMPOTENCY_CONFLICT');
  fixture.sessions.set('s-other', { accountId: 'a2', characterId: 'c2', sessionId: 's-other', sessionState: 'ACTIVE', identityRevision: 1 });
  assert.equal(party.updateReadiness({ ...readiness, principal: { ...principal('a2'), sessionId: 's-other' } }).code, 'IDENTITY_INVALID');
  fixture.sessions.get('s-a2').sessionState = 'REVOKED';
  assert.equal(party.respondToInvitation(accept).code, 'IDENTITY_INVALID');
  assert.equal(party.updateReadiness(readiness).code, 'IDENTITY_INVALID');
});

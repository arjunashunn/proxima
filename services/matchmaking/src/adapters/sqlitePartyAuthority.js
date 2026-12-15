import { createRequire } from 'node:module';
import { randomUUID } from 'node:crypto';

const require = createRequire(import.meta.url);
const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const STATE = 'ACTIVE';

const SCHEMA = `
CREATE TABLE mp_party_metadata (
  id INTEGER PRIMARY KEY CHECK(id = 1),
  schema_version INTEGER NOT NULL CHECK(schema_version = 1),
  next_party_revision INTEGER NOT NULL CHECK(next_party_revision >= 1)
) STRICT;
CREATE TABLE mp_parties (
  party_id TEXT PRIMARY KEY,
  leader_account_id TEXT NOT NULL,
  leader_character_id TEXT NOT NULL,
  state TEXT NOT NULL CHECK(state IN ('ACTIVE','DISBANDED')),
  revision INTEGER NOT NULL CHECK(revision >= 1)
) STRICT;
CREATE TABLE mp_party_members (
  party_id TEXT NOT NULL,
  account_id TEXT NOT NULL,
  character_id TEXT NOT NULL,
  session_id TEXT NOT NULL,
  identity_revision TEXT NOT NULL,
  readiness TEXT NOT NULL CHECK(readiness IN ('READY','NOT_READY','INELIGIBLE')),
  member_revision INTEGER NOT NULL CHECK(member_revision >= 1),
  joined_revision INTEGER NOT NULL CHECK(joined_revision >= 1),
  PRIMARY KEY (party_id, account_id),
  UNIQUE (party_id, character_id),
  UNIQUE (party_id, session_id)
) STRICT;
CREATE TABLE mp_party_invitations (
  invitation_id TEXT PRIMARY KEY,
  party_id TEXT NOT NULL,
  target_account_id TEXT NOT NULL,
  target_character_id TEXT NOT NULL,
  target_session_id TEXT NOT NULL,
  target_identity_revision TEXT NOT NULL,
  state TEXT NOT NULL CHECK(state IN ('PENDING','ACCEPTED','DECLINED','CANCELLED','EXPIRED')),
  revision INTEGER NOT NULL CHECK(revision >= 1),
  idempotency_key TEXT NOT NULL,
  UNIQUE (party_id, idempotency_key)
) STRICT;
CREATE TABLE mp_party_receipts (
  scope TEXT NOT NULL,
  idempotency_key TEXT NOT NULL,
  payload TEXT NOT NULL,
  PRIMARY KEY (scope, idempotency_key)
) STRICT;
`;

function principalOk(principal) {
  return principal?.trusted === true
    && principal.kind === 'game_player'
    && ID.test(principal.accountId ?? '')
    && ID.test(principal.characterId ?? '')
    && ID.test(principal.sessionId ?? '');
}

function partyState(row) {
  return { partyId: row.party_id, leaderAccountId: row.leader_account_id,
    leaderCharacterId: row.leader_character_id, state: row.state, revision: row.revision };
}

export function createSqlitePartyAuthority({ filename, identity, clock, ids, busyTimeoutMs = 5000 } = {}) {
  if (typeof filename !== 'string' || !filename || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('filename must name a local SQLite party authority file');
  }
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0) throw new TypeError('invalid busy timeout');
  if (!identity || typeof identity.resolveSession !== 'function'
    || typeof identity.resolveParticipant !== 'function') {
    throw new TypeError('fresh synchronous identity session and participant resolvers are required');
  }
  if (typeof clock?.now !== 'function') throw new TypeError('clock.now is required');
  if (typeof ids?.next !== 'function') throw new TypeError('ids.next is required');

  const { DatabaseSync } = require('node:sqlite');
  const db = new DatabaseSync(filename, { allowExtension: false });
  db.exec('PRAGMA busy_timeout = ' + busyTimeoutMs);
  db.exec('PRAGMA trusted_schema = OFF');
  db.exec('PRAGMA synchronous = FULL');

  let busy = false;
  let closed = false;

  function exclusive(fn) {
    if (closed) throw new Error('PARTY_AUTHORITY_CLOSED');
    if (busy) throw new Error('PARTY_AUTHORITY_BUSY');
    busy = true;
    try { return fn(); } finally { busy = false; }
  }

  function transaction(fn) {
    db.exec('BEGIN IMMEDIATE');
    try {
      const result = fn();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      try { db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  function deny(code, message) {
    return { ok: false, code, message };
  }

  function literalIdentity(value) {
    if (!value || typeof value !== 'object') return null;
    if (value.ok !== true || typeof value.identityRevision !== 'string' && !Number.isSafeInteger(value.identityRevision)) return null;
    return String(value.identityRevision);
  }

  function freshPrincipal(principal, partyId = null) {
    if (!principalOk(principal)) return null;
    let session;
    try {
      session = identity.resolveSession(principal.sessionId);
    } catch {
      return null;
    }
    if (!session || session.accountId !== principal.accountId
      || session.characterId !== principal.characterId
      || session.sessionId !== principal.sessionId
      || session.sessionState !== 'ACTIVE') return null;
    let result;
    try {
      result = identity.resolveParticipant({
        accountId: principal.accountId,
        characterId: principal.characterId,
        sessionId: principal.sessionId,
        partyId,
      });
    } catch {
      return null;
    }
    const revision = literalIdentity(result);
    return revision === null ? null : {
      accountId: principal.accountId,
      characterId: principal.characterId,
      sessionId: principal.sessionId,
      identityRevision: revision,
    };
  }

  function freshMember(partyId, row) {
    let result;
    try {
      result = identity.resolveParticipant({
        accountId: row.account_id,
        characterId: row.character_id,
        sessionId: row.session_id,
        partyId,
      });
    } catch {
      return false;
    }
    const revision = literalIdentity(result);
    return revision === row.identity_revision;
  }

  function bumpParty(partyId) {
    const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(partyId);
    if (!party) throw new Error('PARTY_NOT_FOUND');
    if (!Number.isSafeInteger(party.revision) || party.revision >= Number.MAX_SAFE_INTEGER) throw new Error('PARTY_REVISION_EXHAUSTED');
    const revision = party.revision + 1;
    db.prepare('UPDATE mp_parties SET revision = ? WHERE party_id = ?').run(revision, partyId);
    const meta = db.prepare('SELECT next_party_revision FROM mp_party_metadata WHERE id = 1').get();
    if (!Number.isSafeInteger(meta.next_party_revision) || meta.next_party_revision >= Number.MAX_SAFE_INTEGER) throw new Error('PARTY_REVISION_EXHAUSTED');
    db.prepare('UPDATE mp_party_metadata SET next_party_revision = next_party_revision + 1 WHERE id = 1').run();
    return revision;
  }

  function receipt(scope, key, member, request) {
    const stored = db.prepare('SELECT payload FROM mp_party_receipts WHERE scope = ? AND idempotency_key = ?')
      .get(scope, key)?.payload;
    if (!stored) return null;
    const value = JSON.parse(stored);
    if (value.version !== 1 || JSON.stringify(value.member) !== JSON.stringify(member)
      || JSON.stringify(value.request) !== JSON.stringify(request)) {
      return deny('IDEMPOTENCY_CONFLICT', 'idempotency key does not match the authenticated request');
    }
    return value.result;
  }

  function saveReceipt(scope, key, member, request, result) {
    db.prepare('INSERT INTO mp_party_receipts (scope, idempotency_key, payload) VALUES (?, ?, ?)')
      .run(scope, key, JSON.stringify({ version: 1, member, request, result }));
  }

  function matchesMember(row, member) {
    return row && row.account_id === member.accountId && row.character_id === member.characterId
      && row.session_id === member.sessionId && row.identity_revision === member.identityRevision;
  }

  try {
    db.exec(SCHEMA);
    db.prepare('INSERT INTO mp_party_metadata (id, schema_version, next_party_revision) VALUES (1, 1, 1)')
      .run();
  } catch (error) {
    if (!/already exists|table .* already exists/i.test(error.message)) throw error;
    const meta = db.prepare('SELECT * FROM mp_party_metadata').get();
    if (!meta || meta.id !== 1 || meta.schema_version !== 1) throw new Error('unknown SQLite party authority schema');
  }

  const authority = {
    createParty({ principal, idempotencyKey } = {}) {
      if (!ID.test(idempotencyKey ?? '') || !principalOk(principal)) return deny('UNAUTHENTICATED', 'authenticated game player required');
      return exclusive(() => transaction(() => {
        const scope = `create:${principal.accountId}`;
        const member = freshPrincipal(principal, null);
        if (!member) return deny('IDENTITY_INVALID', 'fresh session binding required');
        const request = {};
        const prior = receipt(scope, idempotencyKey, member, request);
        if (prior) return prior;
        const partyId = ids.next('party');
        if (!ID.test(partyId)) throw new Error('invalid party ID');
        db.prepare('INSERT INTO mp_parties VALUES (?, ?, ?, ?, ?)').run(
          partyId, member.accountId, member.characterId, 'ACTIVE', 1);
        db.prepare(`INSERT INTO mp_party_members
          (party_id, account_id, character_id, session_id, identity_revision, readiness, member_revision, joined_revision)
          VALUES (?, ?, ?, ?, ?, 'READY', 1, 1)`)
          .run(partyId, member.accountId, member.characterId, member.sessionId, member.identityRevision);
          const result = {
            ok: true,
            partyId,
            leaderAccountId: member.accountId,
            leaderCharacterId: member.characterId,
            state: 'ACTIVE',
            revision: 1,
            roster: [{
              accountId: member.accountId,
              characterId: member.characterId,
              sessionId: member.sessionId,
              readiness: 'READY',
              identityRevision: member.identityRevision,
              memberRevision: 1,
            }],
          };
        saveReceipt(scope, idempotencyKey, member, request, result);
        return result;
      }));
    },

    inviteMember({ partyId, principal, targetSessionId, idempotencyKey } = {}) {
      if (!ID.test(partyId ?? '') || !ID.test(targetSessionId ?? '') || !ID.test(idempotencyKey ?? '')) {
        return deny('INVALID_REQUEST', 'party, target session and idempotency key required');
      }
      return exclusive(() => transaction(() => {
        const member = freshPrincipal(principal, partyId);
        if (!member) return deny('IDENTITY_INVALID', 'fresh party session binding required');
        const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(partyId);
        if (!party || party.state !== 'ACTIVE') return deny('PARTY_NOT_FOUND', 'party unavailable');
        if (party.leader_account_id !== member.accountId) return deny('FORBIDDEN', 'only the leader may invite');
        const leader = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? AND account_id = ?').get(partyId, member.accountId);
        if (!matchesMember(leader, member)) return deny('FORBIDDEN', 'current party session required');
        const scope = `invite:${partyId}`;
        const request = { targetSessionId };
        const prior = receipt(scope, idempotencyKey, member, request);
        if (prior) return prior;
        let targetSession;
        try {
          targetSession = identity.resolveSession(targetSessionId);
        } catch {
          return deny('IDENTITY_UNAVAILABLE', 'target session could not be determined');
        }
        if (!targetSession || targetSession.sessionId !== targetSessionId
          || !ID.test(targetSession.accountId ?? '') || !ID.test(targetSession.characterId ?? '')
          || targetSession.sessionState !== 'ACTIVE') {
          return deny('IDENTITY_INVALID', 'target session is not active');
        }
        let targetIdentity;
        try {
          targetIdentity = identity.resolveParticipant({
            accountId: targetSession.accountId,
            characterId: targetSession.characterId,
            sessionId: targetSessionId,
            partyId: null,
          });
        } catch {
          return deny('IDENTITY_UNAVAILABLE', 'target identity could not be determined');
        }
        const targetRevision = literalIdentity(targetIdentity);
        if (targetRevision === null) return deny('IDENTITY_INVALID', 'target participant is invalid');
        const existing = db.prepare('SELECT 1 FROM mp_party_members WHERE party_id = ? AND account_id = ?')
          .get(partyId, targetSession.accountId);
        if (existing) return deny('PARTY_MEMBER_EXISTS', 'target is already a member');
        const invitationId = ids.next('invitation');
        if (!ID.test(invitationId)) throw new Error('invalid invitation ID');
        const revision = bumpParty(partyId);
        db.prepare(`INSERT INTO mp_party_invitations
          (invitation_id, party_id, target_account_id, target_character_id, target_session_id,
           target_identity_revision, state, revision, idempotency_key)
          VALUES (?, ?, ?, ?, ?, ?, 'PENDING', ?, ?)`)
          .run(invitationId, partyId, targetSession.accountId, targetSession.characterId,
            targetSessionId, targetRevision, revision, idempotencyKey);
        const result = { ok: true, invitationId, partyId, state: 'PENDING', partyRevision: revision };
        saveReceipt(scope, idempotencyKey, member, request, result);
        return result;
      }));
    },

    respondToInvitation({ invitationId, principal, response, idempotencyKey } = {}) {
      if (!ID.test(invitationId ?? '') || !['ACCEPT','DECLINE'].includes(response)
        || !ID.test(idempotencyKey ?? '')) return deny('INVALID_REQUEST', 'valid invitation response required');
      return exclusive(() => transaction(() => {
        const invitation = db.prepare('SELECT * FROM mp_party_invitations WHERE invitation_id = ?').get(invitationId);
        if (!invitation) return deny('INVITATION_NOT_FOUND', 'invitation unavailable');
        const member = freshPrincipal(principal, null);
        if (!member) return deny('IDENTITY_INVALID', 'fresh session binding required');
        if (member.accountId !== invitation.target_account_id
          || member.characterId !== invitation.target_character_id
          || member.sessionId !== invitation.target_session_id
          || member.identityRevision !== invitation.target_identity_revision) {
          return deny('FORBIDDEN', 'authenticated target member required');
        }
        const scope = `invitation:${invitationId}`;
        const request = { response };
        const prior = receipt(scope, idempotencyKey, member, request);
        if (prior) return prior;
        if (invitation.state !== 'PENDING') {
          if (invitation.state !== (response === 'ACCEPT' ? 'ACCEPTED' : 'DECLINED')) {
            return deny('INVITATION_STATE_INVALID', 'invitation was already decided');
          }
          const replay = { ok: true, replayed: true, invitationId, state: invitation.state, partyRevision: invitation.revision };
          saveReceipt(scope, idempotencyKey, member, request, replay);
          return replay;
        }
        const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(invitation.party_id);
        if (!party || party.state !== 'ACTIVE') return deny('PARTY_NOT_FOUND', 'party unavailable');
        const revision = bumpParty(invitation.party_id);
        const state = response === 'ACCEPT' ? 'ACCEPTED' : 'DECLINED';
        db.prepare('UPDATE mp_party_invitations SET state = ?, revision = ? WHERE invitation_id = ?')
          .run(state, revision, invitationId);
        if (response === 'ACCEPT') {
          db.prepare(`INSERT INTO mp_party_members
            (party_id, account_id, character_id, session_id, identity_revision, readiness, member_revision, joined_revision)
            VALUES (?, ?, ?, ?, ?, 'READY', 1, ?)`)
            .run(invitation.party_id, member.accountId, member.characterId, member.sessionId,
              member.identityRevision, revision);
        }
        const result = { ok: true, replayed: false, invitationId, state, partyRevision: revision };
        saveReceipt(scope, idempotencyKey, member, request, result);
        return result;
      }));
    },

    updateReadiness({ partyId, principal, state, revision, idempotencyKey } = {}) {
      if (!ID.test(partyId ?? '') || !['READY','NOT_READY','INELIGIBLE'].includes(state)
        || !Number.isSafeInteger(revision) || revision < 1 || !ID.test(idempotencyKey ?? '')) {
        return deny('INVALID_REQUEST', 'valid readiness update required');
      }
      return exclusive(() => transaction(() => {
        const scope = `readiness:${partyId}:${principal?.accountId ?? 'unknown'}`;
        const fresh = freshPrincipal(principal, partyId);
        if (!fresh) return deny('IDENTITY_INVALID', 'fresh party session binding required');
        const row = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? AND account_id = ?')
          .get(partyId, fresh.accountId);
        if (!row) return deny('FORBIDDEN', 'not a party member');
        if (!matchesMember(row, fresh)) return deny('IDENTITY_INVALID', 'current party session binding required');
        const request = { state, revision };
        const prior = receipt(scope, idempotencyKey, fresh, request);
        if (prior) return prior;
        if (!Number.isSafeInteger(row.member_revision) || revision <= row.member_revision) {
          return deny('STALE_REVISION', 'stale member readiness revision');
        }
        const partyRevision = bumpParty(partyId);
        db.prepare('UPDATE mp_party_members SET readiness = ?, member_revision = ? WHERE party_id = ? AND account_id = ?')
          .run(state, revision, partyId, fresh.accountId);
        const result = { ok: true, partyId, accountId: fresh.accountId, state, memberRevision: revision, partyRevision };
        saveReceipt(scope, idempotencyKey, fresh, request, result);
        return result;
      }));
    },

    changeLeader({ partyId, principal, targetAccountId, targetCharacterId, idempotencyKey } = {}) {
      if (!ID.test(partyId ?? '') || !ID.test(targetAccountId ?? '') || !ID.test(targetCharacterId ?? '')
        || !ID.test(idempotencyKey ?? '')) return deny('INVALID_REQUEST', 'valid leader transfer required');
      return exclusive(() => transaction(() => {
        const scope = `leader:${partyId}`;
        const fresh = freshPrincipal(principal, partyId);
        if (!fresh) return deny('IDENTITY_INVALID', 'fresh party session binding required');
        const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(partyId);
        if (!party || party.state !== 'ACTIVE') return deny('PARTY_NOT_FOUND', 'party unavailable');
        if (party.leader_account_id !== fresh.accountId) return deny('FORBIDDEN', 'only the current leader may transfer');
        const leader = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? AND account_id = ?').get(partyId, fresh.accountId);
        if (!matchesMember(leader, fresh)) return deny('FORBIDDEN', 'current party session required');
        const request = { targetAccountId, targetCharacterId };
        const prior = receipt(scope, idempotencyKey, fresh, request);
        if (prior) return prior;
        const target = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? AND account_id = ? AND character_id = ?')
          .get(partyId, targetAccountId, targetCharacterId);
        if (!target) return deny('PARTY_MEMBER_NOT_FOUND', 'target is not a party member');
        if (!freshMember(partyId, target)) return deny('IDENTITY_INVALID', 'target session is no longer valid');
        if (target.readiness !== 'READY') return deny('PARTY_INELIGIBLE', 'target is not ready');
        const partyRevision = bumpParty(partyId);
        db.prepare('UPDATE mp_parties SET leader_account_id = ?, leader_character_id = ? WHERE party_id = ?')
          .run(targetAccountId, targetCharacterId, partyId);
        const result = { ok: true, partyId, leaderAccountId: targetAccountId,
          leaderCharacterId: targetCharacterId, partyRevision };
        saveReceipt(scope, idempotencyKey, fresh, request, result);
        return result;
      }));
    },

    leaveParty({ partyId, principal, idempotencyKey } = {}) {
      if (!ID.test(partyId ?? '') || !ID.test(idempotencyKey ?? '')) return deny('INVALID_REQUEST', 'valid party leave required');
      return exclusive(() => transaction(() => {
        const scope = `leave:${partyId}:${principal?.accountId ?? 'unknown'}`;
        const fresh = freshPrincipal(principal, partyId);
        if (!fresh) return deny('IDENTITY_INVALID', 'fresh party session binding required');
        const request = {};
        const prior = receipt(scope, idempotencyKey, fresh, request);
        if (prior) return prior;
        const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(partyId);
        if (!party || party.state !== 'ACTIVE') return deny('PARTY_NOT_FOUND', 'party unavailable');
        const member = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? AND account_id = ?')
          .get(partyId, fresh.accountId);
        if (!member) return deny('FORBIDDEN', 'not a party member');
        if (!matchesMember(member, fresh)) return deny('IDENTITY_INVALID', 'current party session binding required');
        if (party.leader_account_id === fresh.accountId) return deny('LEADER_MUST_TRANSFER', 'leader must transfer or disband');
        db.prepare('DELETE FROM mp_party_members WHERE party_id = ? AND account_id = ?')
          .run(partyId, fresh.accountId);
        db.prepare("UPDATE mp_party_invitations SET state = 'CANCELLED', revision = ? WHERE party_id = ? AND target_account_id = ? AND state = 'PENDING'")
          .run(bumpParty(partyId), partyId, fresh.accountId);
        const partyRevision = bumpParty(partyId);
        const result = { ok: true, partyId, accountId: fresh.accountId, partyRevision };
        saveReceipt(scope, idempotencyKey, fresh, request, result);
        return result;
      }));
    },

    resolveParty({ partyId, principal } = {}) {
      if (!ID.test(partyId ?? '') || !principalOk(principal)) return deny('UNAUTHENTICATED', 'authenticated party member required');
      return exclusive(() => transaction(() => {
        const fresh = freshPrincipal(principal, partyId);
        if (!fresh) return deny('IDENTITY_INVALID', 'fresh party session binding required');
        const party = db.prepare('SELECT * FROM mp_parties WHERE party_id = ?').get(partyId);
        if (!party || party.state !== 'ACTIVE') return deny('PARTY_NOT_FOUND', 'party unavailable');
        const requester = db.prepare('SELECT 1 FROM mp_party_members WHERE party_id = ? AND account_id = ? AND character_id = ? AND session_id = ?')
          .get(partyId, fresh.accountId, fresh.characterId, fresh.sessionId);
        if (!requester) return deny('FORBIDDEN', 'not a party member');
        const rows = db.prepare('SELECT * FROM mp_party_members WHERE party_id = ? ORDER BY joined_revision, account_id').all(partyId);
        const roster = [];
        for (const row of rows) {
          if (!freshMember(partyId, row)) return deny('IDENTITY_INVALID', 'party member session is no longer valid');
          roster.push({
            accountId: row.account_id,
            characterId: row.character_id,
            sessionId: row.session_id,
            readiness: row.readiness,
            identityRevision: row.identity_revision,
            memberRevision: row.member_revision,
          });
        }
        return { ok: true, partyId, leaderAccountId: party.leader_account_id,
          leaderCharacterId: party.leader_character_id, state: party.state,
          revision: party.revision, roster };
      }));
    },

    close() {
      if (closed) return;
      return exclusive(() => { db.close(); closed = true; });
    },
  };

  return Object.freeze(authority);
}

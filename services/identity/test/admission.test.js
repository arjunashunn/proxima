import test from 'node:test';
import assert from 'node:assert/strict';
import { fixture, rewriteToken, testSigner } from '../test-support/helpers.js';

test('audience-bound claim verifies once across service instances sharing the session port', () => {
  const f = fixture();
  const issued = f.issue();
  assert.equal(issued.ok, true);
  const other = fixture(f.ports);
  const accepted = other.redeem(issued.token);
  assert.equal(accepted.ok, true);
  assert.equal(accepted.claims.participantId, f.binding.participantId);
  assert.deepEqual(accepted.claims.permissions, ['raid:admit']);
  assert.deepEqual(f.redeem(issued.token), { ok: false, reason: 'GRANT_REPLAYED' });
});

test('grant TTL is explicit and clamped to the session and current allocation expiry', () => {
  const f = fixture();
  for (const ttlMs of [0, -1, null, Infinity, 2001]) {
    assert.deepEqual(f.issue({ ttlMs }), { ok: false, reason: 'GRANT_INVALID' });
  }
  f.sessions.setSession({ ...f.session, expiresAt: 1600 });
  f.allocation.expiresAt = 1400;
  const issued = f.issue();
  assert.equal(issued.expiresAt, 1400);
  f.clock.value = 1400;
  assert.deepEqual(f.redeem(issued.token), { ok: false, reason: 'GRANT_EXPIRED' });
});

test('every expected binding is checked before consumption; rejection does not burn the grant', () => {
  for (const [field, value] of Object.entries({
    accountId: 'account_other', characterId: 'character_other', sessionId: 'session_other',
    partyId: 'party_other', allocationId: 'allocation_other', raidInstanceId: 'raid_other',
    participantId: 'participant_other', serverId: 'server_other', serverAudience: 'other-server',
    leaseVersion: 2, raidConfigVersion: 'raid-v2', matchmakingPolicyVersion: 'policy-v2'
  })) {
    const f = fixture();
    const issued = f.issue();
    assert.equal(f.redeem(issued.token, { [field]: value }).ok, false, field);
    assert.equal(f.redeem(issued.token).ok, true, field);
  }
});

test('signature, envelope, payload shape, schema and purpose validation fail closed', () => {
  const f = fixture();
  const issued = f.issue();
  const bad = [undefined, null, {}, '', 'bad', `${issued.token}.extra`, `!${issued.token}`,
    issued.token.replace(/.$/, '!'),
    `${issued.token.split('.')[0]}.${testSigner.sign('different signed message')}`];
  for (const token of bad) assert.equal(f.redeem(token).ok, false);
  for (const change of [
    (c) => { c.schemaVersion = 2; }, (c) => { c.permissions = ['admin']; },
    (c) => { delete c.expiresAt; }, (c) => { c.expiresAt = null; },
    (c) => { c.issuedAt = 1001; }, (c) => { c.expiresAt = 1000; },
    (c) => { c.expiresAt = 9000; }, (c) => { c.unrecognized = true; },
    (c) => { c.characterId = 'not-canonical'; }
  ]) assert.equal(f.redeem(rewriteToken(issued.token, change)).ok, false);
  const body = Buffer.from('{}').toString('base64url');
  assert.deepEqual(f.redeem(`${body}.${testSigner.sign(body)}`), { ok: false, reason: 'GRANT_INVALID' });
  for (const value of ['null', '[]', '"not an object"', 'broken json']) {
    const encoded = Buffer.from(value).toString('base64url');
    assert.deepEqual(f.redeem(`${encoded}.${testSigner.sign('proxima:raid-admission:v1:' + encoded)}`),
      { ok: false, reason: 'GRANT_INVALID' });
  }
  assert.equal(f.redeem(issued.token).ok, true);
});

test('session expiry, revocation, revision change and suspension invalidate previously issued grants', () => {
  for (const [change, reason] of [
    [{ sessionState: 'REVOKED' }, 'SESSION_REVOKED'], [{ expiresAt: 1000 }, 'SESSION_EXPIRED'],
    [{ accountState: 'SUSPENDED' }, 'ACCOUNT_SUSPENDED'], [{ identityRevision: 2 }, 'IDENTITY_MISMATCH'],
    [{ characterId: 'character_other' }, 'CHARACTER_NOT_OWNED'], [{ permissions: [] }, 'NOT_AUTHORIZED']
  ]) {
    const f = fixture();
    const issued = f.issue();
    f.sessions.setSession({ ...f.session, ...change });
    assert.deepEqual(f.redeem(issued.token), { ok: false, reason });
  }
});

test('allocation is revalidated at issuance and redemption, including current server lease', () => {
  for (const [change, reason] of [
    [{ state: 'RELEASED' }, 'ALLOCATION_RELEASED'], [{ state: 'EXPIRED' }, 'ALLOCATION_EXPIRED'],
    [{ state: 'ACTIVE' }, 'RAID_NOT_ACCEPTING'], [{ state: 'FAILED' }, 'RAID_NOT_ACCEPTING'],
    [{ expiresAt: 1000 }, 'ALLOCATION_EXPIRED'], [{ expiresAt: null }, 'RAID_NOT_ACCEPTING'],
    [{ schemaVersion: 2 }, 'SCHEMA_UNSUPPORTED'], [{ leaseVersion: 2 }, 'SERVER_MISMATCH'],
    [{ identityRevision: 2 }, 'IDENTITY_MISMATCH'], [{ participantId: 'participant_other' }, 'IDENTITY_MISMATCH']
  ]) {
    const f = fixture();
    const issued = f.issue();
    Object.assign(f.allocation, change);
    assert.deepEqual(f.redeem(issued.token), { ok: false, reason });
    assert.deepEqual(f.issue(), { ok: false, reason });
  }
});

test('unknown, revoked, changed and colliding grants fail closed in the replay port', () => {
  const f = fixture();
  const issued = f.issue();
  const claims = JSON.parse(Buffer.from(issued.token.split('.')[0], 'base64url'));
  assert.deepEqual(f.redeem(rewriteToken(issued.token, (c) => { c.grantId = 'grant_unknown'; })),
    { ok: false, reason: 'GRANT_INVALID' });
  assert.deepEqual(f.redeem(rewriteToken(issued.token, (c) => { c.expiresAt -= 1; })),
    { ok: false, reason: 'GRANT_INVALID' });
  f.sessions.revokeGrant(claims.grantId);
  assert.deepEqual(f.redeem(issued.token), { ok: false, reason: 'GRANT_REVOKED' });
  const collision = fixture({ ids: { ...f.ports.ids, next: () => 'grant_same' } });
  assert.equal(collision.issue().ok, true);
  assert.deepEqual(collision.issue(), { ok: false, reason: 'GRANT_INVALID' });
});

test('unavailable and truthy non-boolean cryptographic ports never authorize', () => {
  for (const verify of [() => 'true', () => Promise.resolve(true), () => { throw Error('crypto offline'); }]) {
    const f = fixture({ signer: { ...testSigner, verify } });
    assert.equal(f.redeem(f.issue().token).ok, false);
  }
  const f = fixture({ allocations: { resolveAdmission() { throw Error('offline'); } } });
  assert.deepEqual(f.issue(), { ok: false, reason: 'IDENTITY_UNAVAILABLE' });
  const clock = fixture({ clock: { now: () => NaN } });
  assert.deepEqual(clock.issue(), { ok: false, reason: 'IDENTITY_UNAVAILABLE' });
});

test('unsupported request versions and incomplete bindings cannot issue or consume a grant', () => {
  const f = fixture();
  const issued = f.issue();
  for (const changes of [
    { schemaVersion: 2 }, { raidConfigVersion: 'unknown' }, { matchmakingPolicyVersion: 'unknown' },
    { partyId: undefined }, { participantId: undefined }, { raidInstanceId: undefined },
    { serverAudience: '' }, { leaseVersion: null }
  ]) {
    assert.equal(f.issue(changes).ok, false);
    assert.equal(f.redeem(issued.token, changes).ok, false);
  }
  assert.equal(f.redeem(issued.token).ok, true);
});

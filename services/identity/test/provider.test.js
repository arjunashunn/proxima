import test from 'node:test';
import assert from 'node:assert/strict';
import { createIdentity, createSessionIdentity } from '../src/index.js';
import { fixture } from '../test-support/helpers.js';

test('provider-verified identity resolves canonical principal without leaking provider data', () => {
  const f = fixture();
  const result = f.identity.validateProviderIdentity('test-only-evidence');
  assert.equal(result.ok, true);
  assert.equal(result.principal.accountId, f.session.accountId);
  assert.equal(result.principal.sessionExpiresAt, 9000);
  assert.equal(JSON.stringify(result).includes('test-subject'), false);
  result.principal.permissions.push('admin');
  assert.deepEqual(f.sessions.resolve(f.session.sessionId).permissions, ['raid:admit']);
  assert.deepEqual(f.identity.validateParticipant(f.binding), { ok: true, identityRevision: 1 });
});

test('validation-only Identity shares canonical checks without admission dependencies', () => {
  const f = fixture();
  const identity = createSessionIdentity({
    provider: f.ports.provider,
    sessions: { resolve: (id) => f.sessions.resolve(id) },
    clock: f.clock,
    ids: { validate: f.ports.ids.validate }
  });
  assert.deepEqual(Object.keys(identity).sort(), ['validateParticipant', 'validateProviderIdentity']);
  assert.deepEqual(identity.validateParticipant(f.binding), f.identity.validateParticipant(f.binding));
  assert.deepEqual(identity.validateProviderIdentity('test'), f.identity.validateProviderIdentity('test'));
  f.sessions.revokeSession(f.session.sessionId);
  assert.deepEqual(identity.validateParticipant(f.binding), { ok: false, reason: 'SESSION_REVOKED' });
});

test('provider result must be verified, versioned, fresh, and exactly session-bound', () => {
  for (const [change, reason] of [
    [{ ok: false }, 'PROVIDER_UNVERIFIED'], [{ ok: 'true' }, 'PROVIDER_UNVERIFIED'],
    [{ schemaVersion: 2 }, 'SCHEMA_UNSUPPORTED'], [{ expiresAt: 1000 }, 'PROVIDER_EXPIRED'],
    [{ expiresAt: null }, 'PROVIDER_UNVERIFIED'], [{ issuer: 'different' }, 'IDENTITY_MISMATCH'],
    [{ tenant: 'different' }, 'IDENTITY_MISMATCH'], [{ subject: 'different' }, 'IDENTITY_MISMATCH']
  ]) {
    const f = fixture();
    Object.assign(f.evidence, change);
    assert.deepEqual(f.identity.validateProviderIdentity({ verified: true }), { ok: false, reason });
  }
});

test('sessions reject revoked, expired, suspended, unknown, malformed and unsupported state', () => {
  for (const [change, reason] of [
    [{ sessionState: 'REVOKED' }, 'SESSION_REVOKED'],
    [{ expiresAt: 1000 }, 'SESSION_EXPIRED'], [{ expiresAt: null }, 'SESSION_INVALID'],
    [{ sessionState: 'REFRESHING' }, 'SESSION_INVALID'], [{ accountState: 'SUSPENDED' }, 'ACCOUNT_SUSPENDED'],
    [{ accountState: 'DELETED' }, 'NOT_AUTHORIZED'], [{ schemaVersion: 7 }, 'SCHEMA_UNSUPPORTED'],
    [{ accountId: 'provider-subject' }, 'IDENTITY_MISMATCH'], [{ permissions: [] }, 'NOT_AUTHORIZED'],
    [{ identityRevision: null }, 'SESSION_INVALID']
  ]) {
    const f = fixture();
    f.sessions.setSession({ ...f.session, ...change });
    assert.deepEqual(f.identity.validateParticipant(f.binding), { ok: false, reason });
    assert.equal(f.issue().ok, false);
  }
  const f = fixture();
  assert.deepEqual(f.identity.validateParticipant({ ...f.binding, sessionId: 'session_missing' }),
    { ok: false, reason: 'SESSION_INVALID' });
});

test('account, character and party mismatches cannot establish participant eligibility', () => {
  const f = fixture();
  for (const [change, reason] of [
    [{ accountId: 'account_other' }, 'IDENTITY_MISMATCH'],
    [{ characterId: 'character_other' }, 'CHARACTER_NOT_OWNED'],
    [{ partyId: 'party_other' }, 'PARTY_NOT_AUTHORIZED']
  ]) assert.deepEqual(f.identity.validateParticipant({ ...f.binding, ...change }), { ok: false, reason });
});

test('ports are mandatory and asynchronous or unavailable evidence fails closed', () => {
  assert.throws(() => createIdentity(), TypeError);
  const base = fixture().ports;
  assert.throws(() => createIdentity({ ...base, config: { ...base.config, maxGrantTtlMs: null } }), TypeError);
  for (const provider of [
    { verify() { throw new Error('private outage details'); } },
    { verify: () => Promise.resolve({ ok: true }) },
    { verify: () => ({ ok: true }) }
  ]) {
    const f = fixture({ provider });
    const result = f.identity.validateProviderIdentity('test');
    assert.equal(result.ok, false);
    assert.equal(JSON.stringify(result).includes('private'), false);
  }
  const outage = fixture({ sessions: { resolve() { throw Error('offline'); },
    registerGrant: () => true, consumeGrant: () => ({ ok: true }) } });
  assert.deepEqual(outage.identity.validateParticipant(outage.binding),
    { ok: false, reason: 'IDENTITY_UNAVAILABLE' });
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { fixture } from '../test-support/helpers.js';

test('atomic consumption checks revocation that occurs after the earlier session resolution', () => {
  const base = fixture();
  const sessions = {
    resolve: (id) => base.sessions.resolve(id),
    registerGrant: (claims) => base.sessions.registerGrant(claims),
    consumeGrant(input) {
      base.sessions.revokeSession(input.claims.sessionId);
      return base.sessions.consumeGrant(input);
    }
  };
  const f = fixture({ ...base.ports, sessions });
  assert.deepEqual(f.redeem(f.issue().token), { ok: false, reason: 'SESSION_REVOKED' });
});

test('consumption resamples time and rejects a grant expiring after preliminary checks', () => {
  const base = fixture();
  let advance = false;
  const clock = { now() {
    if (advance) return 2000;
    return 1000;
  } };
  const allocations = { resolveAdmission() {
    if (advance === false && redeeming) advance = true;
    return base.allocation;
  } };
  let redeeming = false;
  const f = fixture({ ...base.ports, clock, allocations });
  const issued = f.issue();
  redeeming = true;
  assert.deepEqual(f.redeem(issued.token), { ok: false, reason: 'GRANT_EXPIRED' });
});

test('unavailable or non-authoritative replay storage cannot return success', () => {
  const base = fixture();
  for (const consumeGrant of [
    () => undefined, () => ({ ok: 'yes' }), () => Promise.resolve({ ok: true }),
    () => { throw Error('storage outage'); }
  ]) {
    const sessions = {
      resolve: (id) => base.sessions.resolve(id),
      registerGrant: (claims) => base.sessions.registerGrant(claims),
      consumeGrant
    };
    const f = fixture({ ...base.ports, sessions });
    assert.equal(f.redeem(f.issue().token).ok, false);
  }
});

test('grant registration must persist before a usable token is returned', () => {
  const base = fixture();
  for (const registerGrant of [
    () => false, () => 'true', () => Promise.resolve(true), () => { throw Error('storage outage'); }
  ]) {
    const f = fixture({ ...base.ports, sessions: {
      resolve: (id) => base.sessions.resolve(id), registerGrant,
      consumeGrant: (input) => base.sessions.consumeGrant(input)
    } });
    const result = f.issue();
    assert.equal(result.ok, false);
    assert.equal(Object.hasOwn(result, 'token'), false);
  }
});

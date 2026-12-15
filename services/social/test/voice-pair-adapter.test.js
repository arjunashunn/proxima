import test from 'node:test';
import assert from 'node:assert/strict';
import { createLocalVoicePairCheck, createLocalVoicePrivacyDecision } from '../src/index.js';
import { makeFixture } from './fixtures.js';

const request = { allocationId: 'raid-allocation', accountId: 'listener', peerAccountId: 'speaker' };
const active = {
  allocationId: 'raid-allocation', serverId: 'raid-server', leaseVersion: 4, state: 'ACTIVE',
};

test('voice pair adapter rechecks trusted assignment and fresh bidirectional blocks', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const errors = [];
  let assignment = active;
  const decision = createLocalVoicePrivacyDecision({
    filename,
    serviceAuthorization: {
      authorize: ({ serviceContext, binding }) =>
        serviceContext === 'server-credential' && binding.serverId === 'raid-server'
        && binding.leaseVersion === 4,
    },
    privacyPolicy: { mayCommunicate: () => true },
  });
  const checker = createLocalVoicePairCheck({
    decision, serviceContext: 'server-credential',
    assignment: { resolve: () => assignment },
    onError: (error) => errors.push(error),
  });
  try {
    assert.deepEqual(checker.check(request), { allowed: true });
    await social.blockAccount('speaker', { accountId: 'listener', idempotencyKey: 'speaker-block' });
    assert.deepEqual(checker.check(request), { allowed: false });
    await social.unblockAccount('speaker', { accountId: 'listener', idempotencyKey: 'speaker-unblock' });
    assert.deepEqual(checker.check(request), { allowed: true });
    assignment = { ...active, leaseVersion: 5 };
    assert.deepEqual(checker.check(request), { allowed: false });
    assignment = { ...active, state: 'RELEASED' };
    assert.deepEqual(checker.check(request), { allowed: false });
    assignment = { ...active, allocationId: 'other' };
    assert.deepEqual(checker.check(request), { allowed: false });
    assert.deepEqual(errors, []);
  } finally {
    decision.close();
  }
});

test('voice pair adapter denies malformed, failed, asynchronous and unavailable dependencies', () => {
  const errors = [];
  let current = active;
  let decision = true;
  const checker = createLocalVoicePairCheck({
    serviceContext: 'trusted-server',
    assignment: { resolve: () => {
      if (current instanceof Error) throw current;
      return current;
    } },
    decision: { mayCommunicate: () => decision },
    onError: (error) => errors.push(error),
  });
  assert.deepEqual(checker.check({ ...request, peerAccountId: 'listener' }), { allowed: false });
  assert.deepEqual(checker.check({ ...request, unexpected: 'x' }), { allowed: false });
  current = null;
  assert.deepEqual(checker.check(request), { allowed: false });
  current = Promise.resolve(active);
  assert.deepEqual(checker.check(request), { allowed: false });
  current = new Error('private assignment failure');
  assert.deepEqual(checker.check(request), { allowed: false });
  current = active;
  decision = { allowed: true };
  assert.deepEqual(checker.check(request), { allowed: false });
  decision = Promise.resolve(true);
  assert.deepEqual(checker.check(request), { allowed: false });
  assert.equal(errors.length, 4);
  assert.throws(() => createLocalVoicePairCheck({
    serviceContext: 'trusted-server', assignment: { resolve: () => active },
    decision: { mayCommunicate: () => true },
  }), /required/);
});

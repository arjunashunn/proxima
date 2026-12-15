import test from 'node:test';
import assert from 'node:assert/strict';
import { createLocalVoicePrivacyDecision } from '../src/index.js';
import { makeFixture } from './fixtures.js';

const binding = Object.freeze({
  allocationId: 'allocation-1', serverId: 'server-1', leaseVersion: 1,
  accountIdA: 'account-a', accountIdB: 'account-b',
});

test('fresh backend pair decision tracks blocks across connections and reopen', async (t) => {
  const { filename, service } = await makeFixture(t);
  const { social } = service(filename);
  const other = service(filename);
  let privacyAllowed = true;
  const options = {
    filename,
    serviceAuthorization: { authorize: ({ serviceContext }) => serviceContext === 'trusted-server' },
    privacyPolicy: { mayCommunicate: () => privacyAllowed },
  };
  let port = createLocalVoicePrivacyDecision(options);
  const check = (scope = binding) => port.mayCommunicate({ serviceContext: 'trusted-server', binding: scope });
  try {
    assert.equal(check(), true);
    assert.equal((await social.blockAccount('account-a', {
      accountId: 'account-b', idempotencyKey: 'block-a',
    })).ok, true);
    assert.equal(check(), false);
    const reverse = { ...binding, accountIdA: 'account-b', accountIdB: 'account-a' };
    assert.equal(check(reverse), false);
    await other.social.blockAccount('account-b', { accountId: 'account-a', idempotencyKey: 'block-b' });
    await social.unblockAccount('account-a', { accountId: 'account-b', idempotencyKey: 'unblock-a' });
    assert.equal(check(), false);
    await other.social.unblockAccount('account-b', { accountId: 'account-a', idempotencyKey: 'unblock-b' });
    assert.equal(check(), true);
    privacyAllowed = false;
    assert.equal(check(), false);
    port.close();
    port = createLocalVoicePrivacyDecision(options);
    privacyAllowed = true;
    assert.equal(check(), true);
    await other.social.blockAccount('account-b', { accountId: 'account-a', idempotencyKey: 'block-after-reopen' });
    assert.equal(check(), false);
  } finally {
    port.close();
  }
});

test('server and privacy ports are mandatory and fail closed without leaking block state', async (t) => {
  const { filename, service } = await makeFixture(t);
  service(filename);
  assert.throws(() => createLocalVoicePrivacyDecision({ filename }), /required/);
  let policyCalls = 0;
  let mode = 'allow';
  const port = createLocalVoicePrivacyDecision({
    filename,
    serviceAuthorization: {
      authorize: ({ serviceContext, binding: request }) =>
        serviceContext === 'trusted-server' && request.allocationId === 'allocation-1',
    },
    privacyPolicy: {
      mayCommunicate: () => {
        policyCalls += 1;
        if (mode === 'throw') throw new Error('private policy error');
        if (mode === 'async') return Promise.resolve(true);
        return mode === 'allow';
      },
    },
  });
  try {
    assert.equal(port.mayCommunicate({ serviceContext: 'untrusted', binding }), false);
    assert.equal(port.mayCommunicate({ serviceContext: 'trusted-server', binding: {
      ...binding, accountIdB: binding.accountIdA,
    } }), false);
    assert.equal(port.mayCommunicate({ serviceContext: 'trusted-server', binding: {
      ...binding, extra: true,
    } }), false);
    assert.equal(policyCalls, 0);
    mode = 'deny';
    assert.equal(port.mayCommunicate({ serviceContext: 'trusted-server', binding }), false);
    mode = 'throw';
    assert.throws(() => port.mayCommunicate({ serviceContext: 'trusted-server', binding }), /private policy error/);
    mode = 'async';
    assert.throws(() => port.mayCommunicate({ serviceContext: 'trusted-server', binding }), /must be synchronous/);
  } finally {
    port.close();
  }
});

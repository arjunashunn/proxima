import test from 'node:test';
import assert from 'node:assert/strict';
import {
  createInMemoryStore, createSettlementService, fixedClock, sequentialIds, staticAuthenticator, SUBMIT_PERMISSION,
} from '../src/index.js';

const authenticator = staticAuthenticator({
  cred: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] },
});

const result = (over = {}) => ({
  schema_version: '1', raid_id: 'raid-a', raid_instance_id: 'ri-1', account_id: 'acc-1', character_id: 'chr-1',
  server_id: 'srv-1', server_sequence: 1, outcome: 'EXTRACTED', idempotency_key: 'key-1',
  loot: [{ item_id: 'it-1', definition_id: 'def', quantity: 1 }], ...over,
});

const build = (opts) => createSettlementService({
  store: createInMemoryStore(), clock: fixedClock(), ids: sequentialIds(), authenticator, ...opts,
});

// Test double for an allocation-backed authorizer supplied by a composition layer.
const assigned = new Set(['raid-a|ri-1|srv-1|acc-1|chr-1']);
const authorizer = (calls = []) => ({
  authorize(b) {
    calls.push(b);
    const k = [b.raid_id, b.raid_instance_id, b.server_id, b.account_id, b.character_id].join('|');
    return { allowed: assigned.has(k) };
  },
});

test('absent authorizer fails closed by default', () => {
  const svc = build();
  const r = svc.settleRaidResult('cred', result(), 'key-1');
  assert.equal(r.code, 'BINDING_AUTHORIZER_ABSENT');
  assert.equal(svc.getInventory('acc-1').length, 0);
  assert.equal(svc.reconcile().totals.settlements, 0);
});

test('opt-in local prototype mode settles and marks the audit entry unverified', () => {
  const svc = build({ allowUnboundLocalPrototype: true });
  assert.equal(svc.settleRaidResult('cred', result(), 'key-1').state, 'COMMITTED');
  assert.ok(svc.auditLog().some((e) => e.binding === 'UNVERIFIED_LOCAL_PROTOTYPE'));
  assert.equal(build({ allowUnboundLocalPrototype: 'true' }).settleRaidResult('cred', result(), 'key-1').code, 'BINDING_AUTHORIZER_ABSENT');
});

test('legitimate binding settles and replays idempotently', () => {
  const calls = [];
  const svc = build({ bindingAuthorizer: authorizer(calls) });
  const a = svc.settleRaidResult('cred', result(), 'key-1');
  const b = svc.settleRaidResult('cred', result(), 'key-1');
  assert.equal(a.state, 'COMMITTED');
  assert.equal(b.replayed, true);
  assert.equal(b.settlement_id, a.settlement_id);
  assert.equal(svc.getInventory('acc-1').length, 1);
  assert.deepEqual(Object.keys(calls[0]).sort(), ['account_id', 'character_id', 'raid_id', 'raid_instance_id', 'server_id']);
});

test('mismatched raid, participant or character is denied without writes', () => {
  const svc = build({ bindingAuthorizer: authorizer() });
  const cases = [{ raid_instance_id: 'ri-2' }, { raid_id: 'raid-b' }, { account_id: 'acc-2' }, { character_id: 'chr-2' }];
  for (const [i, c] of cases.entries()) {
    const key = `key-${i}`;
    assert.equal(svc.settleRaidResult('cred', result({ ...c, idempotency_key: key }), key).code, 'BINDING_DENIED');
  }
  assert.equal(svc.reconcile().totals.settlements, 0);
  assert.equal(svc.auditLog().filter((e) => e.code === 'BINDING_DENIED').length, cases.length);
});

test('denied, malformed and throwing authorizers all fail closed', () => {
  const impls = [
    [{ authorize: () => ({ allowed: false }) }, 'BINDING_DENIED'],
    [{ authorize: () => true }, 'BINDING_DENIED'],
    [{ authorize: () => ({ allowed: 'yes' }) }, 'BINDING_DENIED'],
    [{ authorize: () => undefined }, 'BINDING_DENIED'],
    [{ authorize: () => { throw new Error('matchmaking down'); } }, 'BINDING_AUTHORIZATION_UNAVAILABLE'],
    [{}, 'BINDING_AUTHORIZATION_UNAVAILABLE'],
  ];
  for (const [bindingAuthorizer, code] of impls) {
    const svc = build({ bindingAuthorizer, allowUnboundLocalPrototype: true });
    assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, code);
    assert.equal(svc.getInventory('acc-1').length, 0);
  }
});

test('authorization is checked after authentication and before replay', () => {
  let allow = true;
  const svc = build({ bindingAuthorizer: { authorize: () => ({ allowed: allow }) } });
  assert.equal(svc.settleRaidResult('bogus', result(), 'key-1').code, 'UNAUTHENTICATED');
  assert.equal(svc.settleRaidResult('cred', result(), 'key-1').state, 'COMMITTED');
  allow = false;
  assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_DENIED');
});

test('binding authorization receives only the authenticator-attested lease, including on replay', () => {
  let currentLease = 2;
  const seen = [];
  const svc = build({
    authenticator: staticAuthenticator({
      old: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: 1 },
      current: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: 2 },
    }),
    bindingAuthorizer: {
      authorize(binding, context) {
        seen.push(context);
        return { allowed: binding.server_id === 'srv-1' && context.serverLeaseVersion === currentLease };
      },
    },
  });
  assert.equal(svc.settleRaidResult('old', result({ serverLeaseVersion: 2 }), 'key-1').code, 'BINDING_DENIED');
  assert.equal(svc.settleRaidResult('current', result(), 'key-1').state, 'COMMITTED');
  currentLease = 3;
  assert.equal(svc.settleRaidResult('current', result(), 'key-1').code, 'BINDING_DENIED');
  assert.deepEqual(seen, [{ serverLeaseVersion: 1 }, { serverLeaseVersion: 2 }, { serverLeaseVersion: 2 }]);
  assert.equal(svc.getInventory('acc-1').length, 1);
});

test('missing or malformed attested leases cannot satisfy a lease-aware authorizer', () => {
  for (const lease of [undefined, null, 0, -1, 1.5, '2', Number.MAX_SAFE_INTEGER + 1]) {
    const svc = build({
      authenticator: staticAuthenticator({
        cred: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: lease },
      }),
      bindingAuthorizer: { authorize: (_, context) => ({ allowed: context.serverLeaseVersion !== null }) },
    });
    assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_DENIED');
    assert.equal(svc.getInventory('acc-1').length, 0);
  }
});

test('transaction-bound authorization uses only authenticated credential and lease claims and rechecks replay', () => {
  const calls = [];
  let allowed = true;
  const svc = build({
    authenticator: staticAuthenticator({
      cred: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: 4, serverCredentialId: 'credential-4' },
    }),
    transactionBindingAuthorizer: {
      authorize(binding, context) {
        calls.push({ binding, context });
        return { allowed };
      },
    },
  });
  const proposal = result({ serverCredentialId: 'forged', serverLeaseVersion: 99 });
  assert.equal(svc.settleRaidResult('cred', proposal, 'key-1').state, 'COMMITTED');
  assert.equal(svc.settleRaidResult('cred', proposal, 'key-1').replayed, true);
  assert.equal(calls.length, 4);
  assert.deepEqual(calls[0].context, { serverLeaseVersion: 4, serverCredentialId: 'credential-4' });
  allowed = false;
  assert.equal(svc.settleRaidResult('cred', proposal, 'key-1').code, 'BINDING_DENIED');
});

test('transaction-bound authorizer fails closed without attested claims or on unavailable checks', () => {
  const principal = { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION] };
  for (const claims of [{}, { serverLeaseVersion: 1 }, { serverCredentialId: 'credential' }, { serverLeaseVersion: '1', serverCredentialId: 'credential' }]) {
    let called = false;
    const svc = build({
      authenticator: staticAuthenticator({ cred: { ...principal, ...claims } }),
      transactionBindingAuthorizer: { authorize: () => { called = true; return { allowed: true }; } },
      allowUnboundLocalPrototype: true,
    });
    assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_DENIED');
    assert.equal(called, false);
    assert.equal(svc.getInventory('acc-1').length, 0);
  }
  for (const authorize of [() => { throw new Error('offline'); }, () => Promise.reject(new Error('offline'))]) {
    const svc = build({
      authenticator: staticAuthenticator({ cred: { ...principal, serverLeaseVersion: 1, serverCredentialId: 'credential' } }),
      transactionBindingAuthorizer: { authorize },
    });
    assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_AUTHORIZATION_UNAVAILABLE');
    assert.equal(svc.getInventory('acc-1').length, 0);
  }
  assert.throws(() => build({ bindingAuthorizer: authorizer(), transactionBindingAuthorizer: authorizer() }), /only one/);
});

test('a binding change during settlement rolls back the complete transaction', () => {
  let valid = true;
  const svc = build({
    authenticator: staticAuthenticator({
      cred: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: 1, serverCredentialId: 'credential' },
    }),
    transactionBindingAuthorizer: { authorize: () => ({ allowed: valid }) },
    ids: { next: () => { valid = false; return 'stl-1'; } },
  });
  assert.equal(svc.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_DENIED');
  assert.equal(svc.reconcile().totals.settlements, 0);
  assert.equal(svc.getInventory('acc-1').length, 0);
  assert.ok(svc.auditLog().some((entry) => entry.code === 'BINDING_DENIED'));
});

test('caller mutation after authorization cannot redirect the settled participant or loot', () => {
  const proposal = result();
  const svc = build({
    authenticator: staticAuthenticator({
      cred: { id: 'srv-1', kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION], serverLeaseVersion: 1, serverCredentialId: 'credential' },
    }),
    transactionBindingAuthorizer: { authorize: (binding) => ({ allowed: binding.account_id === 'acc-1' }) },
    ids: { next: () => { proposal.account_id = 'acc-2'; proposal.loot[0].item_id = 'forged'; return 'stl-1'; } },
  });
  assert.equal(svc.settleRaidResult('cred', proposal, 'key-1').state, 'COMMITTED');
  assert.equal(svc.getInventory('acc-1')[0].item_id, 'it-1');
  assert.equal(svc.getInventory('acc-2').length, 0);
});

test('asynchronous authentication and legacy authorization fail closed without unhandled rejections', () => {
  const unavailable = build({ authenticator: { authenticate: () => Promise.reject(new Error('offline')) } });
  assert.equal(unavailable.settleRaidResult('cred', result(), 'key-1').code, 'AUTHENTICATOR_UNAVAILABLE');
  const unavailableBinding = build({ bindingAuthorizer: { authorize: () => Promise.reject(new Error('offline')) } });
  assert.equal(unavailableBinding.settleRaidResult('cred', result(), 'key-1').code, 'BINDING_AUTHORIZATION_UNAVAILABLE');
});

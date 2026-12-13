import test from 'node:test';
import assert from 'node:assert/strict';
import { createEconomyService, ECONOMY_SCHEMA_VERSION } from '../src/service.js';
import { createInMemoryStore } from '../src/testing/inMemoryStore.js';

const currencies = [{ currency_id: 'credits', max_balance_minor: 1000 }];
const policies = [
  {
    policy_id: 'quest-reward', revision: 'r1', direction: 'CREDIT', currency_id: 'credits',
    max_amount_minor: 500, permission: 'economy.issue', allowed_principal_kinds: ['quest_service'],
  },
  {
    policy_id: 'repair-fee', revision: 'r3', direction: 'DEBIT', currency_id: 'credits',
    max_amount_minor: 500, permission: 'economy.spend', allowed_principal_kinds: ['hideout_service'],
  },
];
const principals = {
  reward: { id: 'quest-7', kind: 'quest_service', trusted: true, permissions: ['economy.issue'] },
  spend: { id: 'hideout-2', kind: 'hideout_service', trusted: true, permissions: ['economy.spend'] },
  untrusted: { id: 'client-4', kind: 'quest_service', trusted: false, permissions: ['economy.issue'] },
};

function setup(overrides = {}) {
  let time = Date.UTC(2026, 0, 1);
  const store = overrides.store ?? createInMemoryStore();
  const service = createEconomyService({
    store,
    authenticator: { authenticate: (credential) => principals[credential] ?? null },
    authorizer: {
      authorize: ({ operation }) => ({ allowed: operation.source_reference.startsWith('evidence:') }),
    },
    clock: { now: () => new Date(time++).toISOString() },
    currencies,
    policies,
    ...overrides,
  });
  return { service, store };
}

function operation(overrides = {}) {
  return {
    schema_version: ECONOMY_SCHEMA_VERSION,
    idempotency_key: 'op-key-1',
    account_id: 'account-1',
    currency_id: 'credits',
    policy_id: 'quest-reward',
    policy_revision: 'r1',
    amount_minor: 100,
    source_reference: 'evidence:quest:completion-88',
    ...overrides,
  };
}

test('requires every authority, storage, clock, and approved policy dependency', () => {
  assert.throws(() => createEconomyService({}), /missing economy dependency/);
  assert.throws(() => setup({ policies: [] }), /explicit currency and policy catalogs/);
  assert.throws(() => setup({ authorizer: null }), /missing economy dependency: authorizer/);
});

test('commits exact integer credits and debits with an append-only ledger receipt', () => {
  const { service } = setup();
  const credit = service.apply('reward', operation());
  assert.equal(credit.ok, true);
  assert.equal(credit.status, 'COMMITTED');
  assert.equal(credit.balance_minor, 100);
  const debit = service.apply('spend', operation({
    idempotency_key: 'op-key-2', policy_id: 'repair-fee', policy_revision: 'r3',
    amount_minor: 37, source_reference: 'evidence:repair:job-21',
  }));
  assert.equal(debit.balance_minor, 63);
  assert.equal(service.getBalance('account-1', 'credits'), 63);
  assert.deepEqual(service.ledger('account-1', 'credits').map((entry) => [
    entry.direction, entry.amount_minor, entry.balance_after_minor,
  ]), [['CREDIT', 100, 100], ['DEBIT', 37, 63]]);
  assert.equal(service.verifyAuditChain(), true);
});

test('same idempotency key and payload returns the original receipt; changed payload conflicts', () => {
  const { service } = setup();
  const first = service.apply('reward', operation());
  const replay = service.apply('reward', operation());
  assert.equal(replay.replayed, true);
  assert.equal(replay.operation_id, first.operation_id);
  assert.equal(service.apply('reward', operation({ amount_minor: 101 })).code, 'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal(service.getBalance('account-1', 'credits'), 100);
  assert.equal(service.ledger().length, 1);
  assert.equal(service.verifyAuditChain(), true);
});

test('authentication, role, upstream authority, schema, policy, and integer checks fail closed', () => {
  const { service } = setup();
  assert.equal(service.apply('missing', operation()).code, 'UNAUTHENTICATED');
  assert.equal(service.apply('untrusted', operation()).code, 'UNAUTHENTICATED');
  assert.equal(service.apply('spend', operation()).code, 'FORBIDDEN');
  assert.equal(service.apply('reward', operation({ source_reference: 'client:made-up' })).code, 'FORBIDDEN');
  assert.equal(service.apply('reward', operation({ schema_version: '2' })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ amount_minor: 0 })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ amount_minor: -1 })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ amount_minor: 1.5 })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ amount_minor: Number.MAX_SAFE_INTEGER + 1 })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ amount_minor: 501 })).code, 'AMOUNT_EXCEEDS_POLICY');
  assert.equal(service.apply('reward', operation({ unrecognized: true })).code, 'INVALID_OPERATION');
  assert.equal(service.apply('reward', operation({ policy_revision: 'r999' })).code, 'UNSUPPORTED_POLICY');
  assert.equal(service.getBalance('account-1', 'credits'), 0);
  assert.equal(service.ledger().length, 0);

  const ambiguous = setup({ authorizer: { authorize: () => ({ allowed: true, source: 'unverified' }) } });
  assert.equal(ambiguous.service.apply('reward', operation()).code, 'FORBIDDEN');
  assert.equal(ambiguous.service.getBalance('account-1', 'credits'), 0);
});

test('bounded balance and insufficient funds rejections are durable idempotent outcomes', () => {
  const { service } = setup();
  const underfunded = operation({
    policy_id: 'repair-fee', policy_revision: 'r3', amount_minor: 1,
    source_reference: 'evidence:repair:job-22',
  });
  const rejection = service.apply('spend', underfunded);
  assert.equal(rejection.status, 'REJECTED');
  assert.equal(rejection.code, 'INSUFFICIENT_FUNDS');
  service.apply('reward', operation({ idempotency_key: 'credit-1', amount_minor: 50 }));
  assert.deepEqual(service.apply('spend', underfunded), { ...rejection, replayed: true });

  const full = service.apply('reward', operation({ idempotency_key: 'credit-2', amount_minor: 500 }));
  assert.equal(full.balance_minor, 550);
  const tooMuch = service.apply('reward', operation({
    idempotency_key: 'credit-3', amount_minor: 500,
  }));
  assert.equal(tooMuch.status, 'REJECTED');
  assert.equal(tooMuch.code, 'BALANCE_LIMIT_EXCEEDED');
  assert.equal(service.getBalance('account-1', 'credits'), 550);
  assert.equal(service.ledger().length, 2);
  assert.equal(service.verifyAuditChain(), true);
});

test('safe-integer boundaries remain exact and overflow cannot change the balance', () => {
  const max = Number.MAX_SAFE_INTEGER;
  const { service } = setup({
    currencies: [{ currency_id: 'credits', max_balance_minor: max }],
    policies: policies.map((policy) => ({ ...policy, max_amount_minor: max })),
  });
  assert.equal(service.apply('reward', operation({ amount_minor: max })).balance_minor, max);
  const overflow = service.apply('reward', operation({ idempotency_key: 'overflow', amount_minor: 1 }));
  assert.equal(overflow.code, 'BALANCE_LIMIT_EXCEEDED');
  assert.equal(service.apply('spend', operation({
    idempotency_key: 'large-debit', policy_id: 'repair-fee', policy_revision: 'r3',
    amount_minor: max - 1, source_reference: 'evidence:repair:large',
  })).balance_minor, 1);
  assert.equal(service.verifyAuditChain(), true);
});

test('transaction failure rolls back operation, ledger, balance, and audit together', () => {
  const underlying = createInMemoryStore();
  const failingStore = {
    transaction: (callback) => underlying.transaction((tx) => callback({
      ...tx,
      commitCommitted: (...args) => {
        tx.commitCommitted(...args);
        throw new Error('injected durable-write failure');
      },
    })),
    read: () => underlying.read(),
  };
  const { service } = setup({ store: failingStore });
  assert.throws(() => service.apply('reward', operation()), /injected durable-write failure/);
  assert.equal(underlying.read().getBalance('account-1', 'credits'), 0);
  assert.equal(underlying.read().listLedger().length, 0);
  assert.equal(underlying.read().listAudit().length, 0);
  assert.equal(underlying.read().getOperation('op-key-1'), undefined);
});

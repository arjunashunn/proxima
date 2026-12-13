import assert from 'node:assert/strict';
import test from 'node:test';
import { spawn } from 'node:child_process';
import { DatabaseSync } from 'node:sqlite';
import { createLocalSqliteStore } from '../../services/economy/src/index.js';
import { createInMemoryStore } from '../../services/economy/src/testing/inMemoryStore.js';
import { sha256 } from '../../services/economy/src/service.js';
import { fixture } from './fixtures.js';
import { transferService, transferRequest, grantRequest } from './transfer-fixtures.js';

test('balanced transfer persists both legs, exact receipt, audit and lost-ack replay', (t) => {
  const files = fixture(t);
  let context = files.reopen();
  let service = transferService(context.stores.economy);
  assert.equal(service.apply('grant', grantRequest).ok, true);
  const lostAckStore = {
    read: () => context.stores.economy.read(),
    transaction(callback) {
      context.stores.economy.transaction(callback);
      throw new Error('lost acknowledgement after commit');
    },
  };
  assert.throws(() => transferService(lostAckStore).transfer('payment', transferRequest), /lost acknowledgement/);
  assert.deepEqual(service.ledger().map((entry) => [entry.direction, entry.amount_minor, entry.balance_after_minor]),
    [['CREDIT', 100, 100], ['DEBIT', 70, 30], ['CREDIT', 70, 70]]);
  assert.equal(service.getBalance('payer', 'credits') + service.getBalance('payee', 'credits'), 100);
  assert.equal(service.verifyAuditChain(), true);
  files.closeAll();
  context = files.reopen();
  service = transferService(context.stores.economy);
  const receipt = service.transfer('payment', transferRequest);
  assert.equal(receipt.ok, true);
  assert.equal(receipt.replayed, true);
  assert.equal(receipt.from_balance_minor, 30);
  assert.equal(receipt.to_balance_minor, 70);
  assert.deepEqual(service.transfer('payment', transferRequest), receipt);
  assert.equal(service.transfer('payment', { ...transferRequest, amount_minor: 71 }).code, 'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal(service.transfer('other-service', transferRequest).code, 'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal(service.apply('grant', { ...grantRequest, idempotency_key: transferRequest.idempotency_key }).code,
    'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal(service.ledger().length, 3);
  assert.equal(service.verifyAuditChain(), true);
});

test('authentication, exact account/source authorization, policy and amount bounds fail closed', (t) => {
  const context = fixture(t).reopen();
  const service = transferService(context.stores.economy);
  service.apply('grant', grantRequest);
  assert.equal(service.transfer('unknown', transferRequest).code, 'UNAUTHENTICATED');
  assert.equal(service.transfer('client', transferRequest).code, 'FORBIDDEN');
  assert.equal(service.apply('payment', grantRequest).code, 'FORBIDDEN');
  for (const change of [{ from_account_id: 'victim' }, { to_account_id: 'attacker' },
    { source_reference: 'forged' }]) {
    assert.equal(service.transfer('payment', { ...transferRequest, ...change }).code, 'FORBIDDEN');
  }
  for (const change of [{ to_account_id: 'payer' }, { amount_minor: 0 }, { amount_minor: -1 },
    { amount_minor: 0.5 }, { amount_minor: Number.MAX_SAFE_INTEGER + 1 }, { extra: true }]) {
    assert.equal(service.transfer('payment', { ...transferRequest, ...change }).code, 'INVALID_TRANSFER');
  }
  assert.equal(service.transfer('payment', { ...transferRequest, amount_minor: 501 }).code, 'AMOUNT_EXCEEDS_POLICY');
  assert.equal(service.transfer('payment', { ...transferRequest, policy_revision: '2' }).code, 'UNSUPPORTED_POLICY');
  const getter = { ...transferRequest };
  Object.defineProperty(getter, 'amount_minor', { enumerable: true, get() { throw new Error('not data'); } });
  assert.equal(service.transfer('payment', getter).code, 'INVALID_TRANSFER');
  assert.equal(transferService(context.stores.economy, { authorizer: { authorize: () => ({ allowed: true, extra: true }) } })
    .transfer('payment', transferRequest).code, 'FORBIDDEN');
  assert.equal(transferService(context.stores.economy, { authorizer: { authorize() { throw new Error('offline'); } } })
    .transfer('payment', transferRequest).code, 'AUTHORIZATION_UNAVAILABLE');
  assert.equal(service.getBalance('payer', 'credits'), 100);
  assert.equal(service.getBalance('payee', 'credits'), 0);
  assert.equal(service.ledger().length, 1);
  assert.equal(context.stores.economy.read().getOperation(transferRequest.idempotency_key), undefined);
});

test('insufficient funds and recipient cap persist rejected receipts without either leg', (t) => {
  const files = fixture(t);
  let context = files.reopen();
  let service = transferService(context.stores.economy);
  const rejected = service.transfer('payment', transferRequest);
  assert.equal(rejected.code, 'INSUFFICIENT_FUNDS');
  assert.equal(service.ledger().length, 0);
  service.apply('grant', grantRequest);
  assert.equal(service.transfer('payment', transferRequest).code, 'INSUFFICIENT_FUNDS');
  assert.equal(service.transfer('payment', transferRequest).replayed, true);
  service.apply('grant', { ...grantRequest, idempotency_key: 'recipient-grant', account_id: 'payee', amount_minor: 1000 });
  const capRequest = { ...transferRequest, idempotency_key: 'cap-attempt' };
  assert.equal(service.transfer('payment', capRequest).code, 'BALANCE_LIMIT_EXCEEDED');
  assert.equal(service.getBalance('payer', 'credits'), 100);
  assert.equal(service.getBalance('payee', 'credits'), 1000);
  assert.equal(service.ledger().length, 2);
  files.closeAll();
  context = files.reopen();
  service = transferService(context.stores.economy);
  assert.equal(service.transfer('payment', capRequest).replayed, true);
  assert.equal(service.transfer('payment', transferRequest).code, rejected.code);
  assert.equal(service.verifyAuditChain(), true);
});

test('failure after transfer writes rolls back receipt, both balances, legs and audits', (t) => {
  const files = fixture(t);
  let context = files.reopen();
  let service = transferService(context.stores.economy);
  service.apply('grant', grantRequest);
  const beforeAudit = context.stores.economy.read().listAudit();
  const broken = {
    read: () => context.stores.economy.read(),
    transaction: (callback) => context.stores.economy.transaction((tx) => callback({
      ...tx, commitTransfer(...args) {
        tx.commitTransfer(...args);
        throw new Error('injected failure after transfer writes');
      },
    })),
  };
  assert.throws(() => transferService(broken).transfer('payment', transferRequest), /injected failure/);
  assert.equal(service.getBalance('payer', 'credits'), 100);
  assert.equal(service.getBalance('payee', 'credits'), 0);
  assert.equal(service.ledger().length, 1);
  assert.deepEqual(context.stores.economy.read().listAudit(), beforeAudit);
  assert.equal(context.stores.economy.read().getOperation(transferRequest.idempotency_key), undefined);
  files.closeAll();
  context = files.reopen();
  service = transferService(context.stores.economy);
  assert.equal(service.transfer('payment', transferRequest).ok, true);
  assert.equal(service.ledger().length, 3);
});

test('a real second-leg uniqueness failure rolls back the already-written debit', (t) => {
  const context = fixture(t).reopen();
  const service = transferService(context.stores.economy);
  service.apply('grant', grantRequest);
  const occupiedCreditKey = `xfer_${sha256(transferRequest.idempotency_key)}:credit`;
  assert.equal(service.apply('grant', { ...grantRequest, idempotency_key: occupiedCreditKey,
    account_id: 'payee', amount_minor: 1 }).ok, true);
  const audits = context.stores.economy.read().listAudit();
  assert.throws(() => service.transfer('payment', transferRequest), /UNIQUE constraint failed/);
  assert.equal(service.getBalance('payer', 'credits'), 100);
  assert.equal(service.getBalance('payee', 'credits'), 1);
  assert.equal(service.ledger().length, 2);
  assert.equal(context.stores.economy.read().getOperation(transferRequest.idempotency_key), undefined);
  assert.equal(context.stores.economy.read().getOperation(`xfer_${sha256(transferRequest.idempotency_key)}:debit`), undefined);
  assert.deepEqual(context.stores.economy.read().listAudit(), audits);
});

test('safe-integer transfer arithmetic preserves exact amounts and rejects recipient overflow', (t) => {
  const context = fixture(t).reopen();
  const max = Number.MAX_SAFE_INTEGER;
  const service = transferService(context.stores.economy, {
    currencies: [{ currency_id: 'credits', max_balance_minor: max }],
    policies: [{ policy_id: 'grant', revision: '1', direction: 'CREDIT', currency_id: 'credits',
      max_amount_minor: max, permission: 'economy.issue', allowed_principal_kinds: ['grant_service'] }],
    transferPolicies: [{ policy_id: 'payment', revision: '1', currency_id: 'credits',
      max_amount_minor: max, permission: 'economy.transfer', allowed_principal_kinds: ['payment_service'] }],
  });
  service.apply('grant', { ...grantRequest, amount_minor: max });
  const transferred = service.transfer('payment', { ...transferRequest, amount_minor: max - 1 });
  assert.equal(transferred.from_balance_minor, 1);
  assert.equal(transferred.to_balance_minor, max - 1);
  service.apply('grant', { ...grantRequest, idempotency_key: 'fund-again', amount_minor: 2 });
  const overflow = service.transfer('payment', { ...transferRequest, idempotency_key: 'overflow', amount_minor: 3 });
  assert.equal(overflow.code, 'BALANCE_LIMIT_EXCEEDED');
  assert.equal(service.getBalance('payer', 'credits'), 3);
  assert.equal(service.getBalance('payee', 'credits'), max - 1);
  assert.equal(service.ledger().length, 4);
  assert.equal(service.verifyAuditChain(), true);
});

function parallelTransfer(filename, request) {
  return new Promise((resolve, reject) => {
    const child = spawn(process.execPath, ['--input-type=module', '-e', `
      import { createLocalSqliteStore } from '../../services/economy/src/index.js';
      import { transferService } from './transfer-fixtures.js';
      const store = createLocalSqliteStore(process.argv[1], { busyTimeoutMs: 10000 });
      try { console.log(JSON.stringify(transferService(store).transfer('payment', JSON.parse(process.argv[2])))); }
      finally { store.close(); }
    `, filename, JSON.stringify(request)], { cwd: new URL('.', import.meta.url) });
    let output = '';
    let errors = '';
    child.stdout.on('data', (chunk) => { output += chunk; });
    child.stderr.on('data', (chunk) => { errors += chunk; });
    child.on('error', reject);
    child.on('exit', (code) => {
      if (code !== 0) reject(new Error(errors));
      else { try { resolve(JSON.parse(output)); } catch (error) { reject(error); } }
    });
  });
}

test('independent processes serialize overdraft attempts and unique same-key replay', { timeout: 30000 }, async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  transferService(context.stores.economy).apply('grant', grantRequest);
  files.closeAll();
  const results = await Promise.all([
    parallelTransfer(files.files.economy, transferRequest),
    parallelTransfer(files.files.economy, { ...transferRequest, idempotency_key: 'competitor' }),
  ]);
  assert.equal(results.filter((result) => result.ok).length, 1);
  assert.equal(results.filter((result) => result.code === 'INSUFFICIENT_FUNDS').length, 1);
  const winner = results.find((result) => result.ok);
  const request = { ...transferRequest, idempotency_key: winner.idempotency_key };
  const replays = await Promise.all([
    parallelTransfer(files.files.economy, request), parallelTransfer(files.files.economy, request),
  ]);
  assert.equal(replays.every((result) => result.replayed && result.operation_id === winner.operation_id), true);
  context = files.reopen();
  const service = transferService(context.stores.economy);
  assert.equal(service.getBalance('payer', 'credits'), 30);
  assert.equal(service.getBalance('payee', 'credits'), 70);
  assert.equal(service.ledger().length, 3);
  assert.equal(service.verifyAuditChain(), true);
});

test('simultaneous first-attempt same-key processes commit just one balanced transfer', { timeout: 30000 }, async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  transferService(context.stores.economy).apply('grant', grantRequest);
  files.closeAll();
  const results = await Promise.all([
    parallelTransfer(files.files.economy, transferRequest),
    parallelTransfer(files.files.economy, transferRequest),
  ]);
  assert.equal(results.every((result) => result.ok), true);
  assert.equal(results.filter((result) => result.replayed).length, 1);
  assert.equal(results[0].operation_id, results[1].operation_id);
  context = files.reopen();
  const service = transferService(context.stores.economy);
  assert.equal(service.getBalance('payer', 'credits'), 30);
  assert.equal(service.getBalance('payee', 'credits'), 70);
  assert.equal(service.ledger().length, 3);
  assert.equal(service.verifyAuditChain(), true);
});

test('valid v1 currency histories migrate transactionally; existing credit/debit replay is preserved', (t) => {
  const files = fixture(t);
  let context = files.reopen();
  const original = transferService(context.stores.economy).apply('grant', grantRequest);
  files.closeAll();
  const db = new DatabaseSync(files.files.economy);
  db.exec('DROP TABLE economy_transfers; PRAGMA user_version = 1');
  db.close();
  context = files.reopen();
  const service = transferService(context.stores.economy);
  assert.equal(service.apply('grant', grantRequest).operation_id, original.operation_id);
  assert.equal(service.apply('grant', grantRequest).replayed, true);
  assert.equal(service.transfer('payment', transferRequest).ok, true);
  assert.equal(service.verifyAuditChain(), true);
});

test('test-only in-memory adapter supports the same transfer; player transfer policies are rejected', () => {
  const service = transferService(createInMemoryStore());
  service.apply('grant', grantRequest);
  assert.equal(service.transfer('payment', transferRequest).ok, true);
  assert.equal(service.transfer('payment', transferRequest).replayed, true);
  assert.equal(service.verifyAuditChain(), true);
  assert.throws(() => transferService(createInMemoryStore(), { transferPolicies: [{
    policy_id: 'unsafe', revision: '1', currency_id: 'credits', max_amount_minor: 1,
    permission: 'economy.transfer', allowed_principal_kinds: ['player'],
  }] }), /service-only/);
});

import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { mkdirSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createInsuranceService } from '../src/index.js';
import { createLocalEconomyVerifier } from '../src/local-economy-verifier.js';
import { createInventoryService, createLocalSqliteStore as inventoryStore } from '../../inventory/src/index.js';
import { createEconomyService } from '../../economy/src/service.js';
import { createLocalSqliteStore as economyStore } from '../../economy/src/local-development/sqliteStore.js';

const directory = fileURLToPath(new URL('.', import.meta.url));

async function fixture(t, { balance = 100, loseAcknowledgement = false } = {}) {
  const path = join(directory, `.insurance-${randomUUID()}`);
  mkdirSync(path);
  const opened = [];
  t.after(() => {
    for (const resource of opened.reverse()) resource.close();
    rmSync(path, { recursive: true, force: true });
  });
  const inventoryDb = inventoryStore(join(path, 'inventory.sqlite'));
  const economyDb = economyStore(join(path, 'economy.sqlite'));
  opened.push(inventoryDb, economyDb);
  const inventory = createInventoryService({
    store: inventoryDb,
    authority: {
      authenticate: token => token === 'inventory-service' ? { id: 'custody', trusted: true } : null,
      authorize: ({ account_id }) => ({ allowed: account_id === 'account' }),
    },
    verifier: {
      verifyItemAdmission: ({ account_id, item, source_reference }) => ({
        verified: source_reference === 'fixture-grant', account_id, item,
      }),
      verifyLocationTransition: ({ receipt, expected }) => ({
        verified: receipt.policy_id === expected.to_location.custody_id
          || (expected.to_location.kind === 'account'
            && receipt.policy_id === expected.from_location.custody_id),
        ...expected,
      }),
    },
  });
  await inventory.admitItem('inventory-service', {
    schema_version: '1', idempotency_key: 'grant', account_id: 'account',
    item: { instance_id: 'item', definition_id: 'rifle', quantity: 1 },
    source_reference: 'fixture-grant',
  });
  let insured;
  const economy = createEconomyService({
    store: economyDb,
    authenticator: { authenticate: token => ({
      insurance: { id: 'insurance-service', kind: 'insurance_service', trusted: true, permissions: ['spend'] },
      reward: { id: 'reward-service', kind: 'reward_service', trusted: true, permissions: ['issue'] },
    })[token] },
    authorizer: { authorize: args => args.principal.id === 'reward-service'
      ? { allowed: args.operation.source_reference === 'test:reward' }
      : insured.authorizePremium(args) },
    currencies: [{ currency_id: 'credits', max_balance_minor: 1000 }],
    policies: [
      { policy_id: 'fund', revision: 'r1', direction: 'CREDIT', currency_id: 'credits',
        max_amount_minor: 500, permission: 'issue', allowed_principal_kinds: ['reward_service'] },
      { policy_id: 'premium', revision: 'r1', direction: 'DEBIT', currency_id: 'credits',
        max_amount_minor: 500, permission: 'spend', allowed_principal_kinds: ['insurance_service'] },
    ],
    clock: { now: () => '2026-01-01T00:00:00.000Z' },
  });
  if (balance) economy.apply('reward', {
    schema_version: '1', idempotency_key: 'funding', account_id: 'account', currency_id: 'credits',
    policy_id: 'fund', policy_revision: 'r1', amount_minor: balance, source_reference: 'test:reward',
  });
  const item = async () => (await inventory.getAccountInventory('inventory-service', 'account'))[0];
  const custody = {
    async reserve(subject) {
      return inventory.recordCustodyTransition('inventory-service', {
        schema_version: '1', idempotency_key: `${subject.policy_id}:reserve`, account_id: subject.account_id,
        instance_id: subject.instance_id, expected_revision: subject.expected_revision,
        to_location: { kind: 'custody', custody_id: subject.policy_id, purpose: 'insurance' },
        verifier_receipt: { policy_id: subject.policy_id },
      });
    },
    async verifyReservation(subject, receipt) {
      const current = await item();
      return receipt.accepted === true && current.instance_id === subject.instance_id
        && current.owner_account_id === subject.account_id
        && current.location.kind === 'custody' && current.location.custody_id === subject.policy_id
        && current.location.purpose === 'insurance' && current.revision === subject.expected_revision + 1;
    },
    async release(subject) {
      return inventory.recordCustodyTransition('inventory-service', {
        schema_version: '1', idempotency_key: `${subject.policy_id}:release`, account_id: subject.account_id,
        instance_id: subject.instance_id, expected_revision: subject.expected_revision + 1,
        to_location: { kind: 'account' }, verifier_receipt: { policy_id: subject.policy_id },
      });
    },
    async verifyRelease(subject, receipt) {
      const current = await item();
      return receipt.accepted === true && current.instance_id === subject.instance_id
        && current.owner_account_id === subject.account_id && current.location.kind === 'account';
    },
    async resolve() { return null; },
    async verifyResolution() { return false; },
  };
  let drop = loseAcknowledgement;
  const economyPort = {
    apply(...args) {
      const receipt = economy.apply(...args);
      if (drop) { drop = false; throw new Error('lost acknowledgement'); }
      return receipt;
    },
  };
  const economyVerifier = createLocalEconomyVerifier({ store: economyDb, authorityId: 'insurance-service' });
  let verifyPremium = args => economyVerifier.verify(args);
  const open = () => {
    const service = createInsuranceService({
      filename: join(path, 'insurance.sqlite'),
      authenticator: { authenticate: credential => ({
        player: { id: 'player', kind: 'player', account_id: 'account', trusted: true },
        other: { id: 'other', kind: 'player', account_id: 'other', trusted: true },
        worker: { id: 'worker', kind: 'insurance_worker', trusted: true },
      })[credential] },
      authorizer: { authorize: ({ principal, action, account_id }) => ({
        allowed: account_id === 'account' && ((action === 'ISSUE' && principal.kind === 'player')
          || (action === 'RECONCILE' && principal.kind === 'insurance_worker')),
      }) },
      quote: () => ({ currency_id: 'credits', policy_id: 'premium', policy_revision: 'r1', amount_minor: 25 }),
      custody, economy: economyPort, economyVerifier: { verify: args => verifyPremium(args) },
      economyCredential: 'insurance', economyPrincipalId: 'insurance-service',
    });
    opened.push(service);
    insured = service;
    return service;
  };
  return { open, economy, item, custody, inventory, setPremiumVerifier: verify => { verifyPremium = verify; },
    economyVerifier };
}

const request = { idempotency_key: 'policy-request', instance_id: 'item', expected_revision: 1 };

test('real inventory reservation and economy charge are authenticated and replay safely', async t => {
  const f = await fixture(t);
  const service = f.open();
  assert.equal((await service.issue('other', request)).status, 'UNAUTHORIZED');
  await assert.rejects(service.issue('player', { ...request, raid_outcome: 'lost' }), /invalid insurance request/);
  const issued = await service.issue('player', request);
  assert.equal(issued.status, 'ACTIVE');
  assert.equal((await f.item()).location.custody_id, issued.policy.policy_id);
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
  assert.equal((await service.issue('player', request)).status, 'ACTIVE');
  assert.equal((await service.issue('player', { ...request, expected_revision: 2 })).status, 'IDEMPOTENCY_CONFLICT');
  assert.equal((await service.issue('player', { ...request, idempotency_key: 'another' })).status, 'ITEM_ALREADY_COVERED');
  assert.equal((await service.reconcile('player', issued.policy.policy_id)).status, 'UNAUTHORIZED');
  assert.equal((await service.reconcile('worker', issued.policy.policy_id)).reason, 'RESOLUTION_UNVERIFIED');
  assert.equal((await f.item()).location.kind, 'custody');
  assert.equal(f.economy.ledger('account', 'credits').length, 2);
});

test('lost premium acknowledgement survives restart and never double charges', async t => {
  const f = await fixture(t, { loseAcknowledgement: true });
  let service = f.open();
  const first = await service.issue('player', request);
  assert.equal(first.reason, 'PREMIUM_UNCERTAIN');
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
  service.close();
  service = f.open();
  assert.equal((await service.listPending('player', 'account')).status, 'UNAUTHORIZED');
  assert.equal((await service.listPending('worker', 'account')).policies[0].policy_id, first.policy_id);
  assert.equal((await service.issue('player', request)).status, 'ACTIVE');
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
  assert.equal(f.economy.ledger('account', 'credits').length, 2);
});

test('two connections serialize same and competing requests without duplicate debit', async t => {
  const f = await fixture(t);
  const first = f.open();
  const second = f.open();
  const results = await Promise.all([first.issue('player', request), second.issue('player', request)]);
  assert.ok(results.every(result => ['ACTIVE', 'PENDING'].includes(result.status)));
  assert.equal((await first.issue('player', request)).status, 'ACTIVE');
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
  assert.equal(f.economy.ledger('account', 'credits').length, 2);
});

test('competing issuance for an item cannot charge twice', async t => {
  const f = await fixture(t);
  const first = f.open();
  const second = f.open();
  const [a, b] = await Promise.all([
    first.issue('player', request),
    second.issue('player', { ...request, idempotency_key: 'another-policy' }),
  ]);
  assert.deepEqual([a.status, b.status].sort(), ['ACTIVE', 'ITEM_ALREADY_COVERED']);
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
  assert.equal(f.economy.ledger('account', 'credits').length, 2);
});

test('unverified reservation never charges the premium', async t => {
  const f = await fixture(t);
  f.custody.verifyReservation = async () => false;
  const service = f.open();
  const result = await service.issue('player', request);
  assert.equal(result.reason, 'RESERVATION_UNVERIFIED');
  assert.equal(f.economy.getBalance('account', 'credits'), 100);
});

test('premium authorization binds the exact pending idempotency key', async t => {
  const f = await fixture(t, { loseAcknowledgement: true });
  const service = f.open();
  const result = await service.issue('player', request);
  const forged = f.economy.apply('insurance', {
    schema_version: '1', idempotency_key: 'attacker-chosen-key', account_id: 'account',
    currency_id: 'credits', policy_id: 'premium', policy_revision: 'r1',
    amount_minor: 25, source_reference: `insurance:${result.policy_id}`,
  });
  assert.equal(forged.code, 'FORBIDDEN');
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
});

test('rejected premium releases the existing inventory item without minting', async t => {
  const f = await fixture(t, { balance: 0 });
  const service = f.open();
  const result = await service.issue('player', request);
  assert.equal(result.status, 'REJECTED');
  assert.equal((await f.item()).location.kind, 'account');
  assert.equal((await f.item()).instance_id, 'item');
  assert.equal(f.economy.getBalance('account', 'credits'), 0);
  assert.equal(f.economy.ledger('account', 'credits').length, 0);
});

test('a rejected debit cannot release custody while independent verification is unavailable', async t => {
  const f = await fixture(t, { balance: 0 });
  f.setPremiumVerifier(() => { throw new Error('store unavailable'); });
  const service = f.open();
  const result = await service.issue('player', request);
  assert.equal(result.reason, 'PREMIUM_VERIFICATION_UNAVAILABLE');
  assert.equal((await f.item()).location.kind, 'custody');
  f.setPremiumVerifier(args => f.economyVerifier.verify(args));
  assert.equal((await service.reconcile('worker', result.policy_id)).status, 'REJECTED');
  assert.equal((await f.item()).location.kind, 'account');
});

test('release rechecks durable rejection independently after recording it', async t => {
  const f = await fixture(t, { balance: 0 });
  let calls = 0;
  f.setPremiumVerifier(args => {
    calls += 1;
    return calls === 1 ? f.economyVerifier.verify(args) : false;
  });
  const service = f.open();
  const result = await service.issue('player', request);
  assert.equal(result.reason, 'PREMIUM_UNVERIFIED');
  assert.equal((await f.item()).location.kind, 'custody');
  f.setPremiumVerifier(args => f.economyVerifier.verify(args));
  assert.equal((await service.reconcile('worker', result.policy_id)).status, 'REJECTED');
});

test('a rejected debit remains rejected on retry after funds arrive', async t => {
  const f = await fixture(t, { balance: 0 });
  let first = true;
  f.setPremiumVerifier(args => {
    if (first) {
      first = false;
      assert.equal(f.economy.apply('reward', {
        schema_version: '1', idempotency_key: 'late-funding', account_id: 'account',
        currency_id: 'credits', policy_id: 'fund', policy_revision: 'r1',
        amount_minor: 100, source_reference: 'test:reward',
      }).status, 'COMMITTED');
      const replay = f.economy.apply('insurance', args.request);
      assert.equal(replay.status, 'REJECTED');
      assert.equal(replay.replayed, true);
    }
    return f.economyVerifier.verify(args);
  });
  const service = f.open();
  assert.equal((await service.issue('player', request)).status, 'REJECTED');
  assert.equal(f.economy.getBalance('account', 'credits'), 100);
  assert.equal((await f.item()).location.kind, 'account');
});

test('resolution retries an uncertain return using the same custody operation', async t => {
  const f = await fixture(t);
  let dropped = false;
  f.custody.resolve = async subject => {
    // Test-only stand-in for a future authoritative closed-raid participant.
    const receipt = await f.custody.release(subject);
    assert.equal(receipt.accepted, true);
    if (!dropped) { dropped = true; throw new Error('lost return acknowledgement'); }
    return { state: 'RETURNED', policy_id: subject.policy_id, account_id: subject.account_id,
      instance_id: subject.instance_id, raid_instance_id: 'raid-1', evidence_id: 'closed-raid-proof' };
  };
  f.custody.verifyResolution = async (subject, receipt) =>
    receipt.evidence_id === 'closed-raid-proof'
      && (await f.item()).instance_id === subject.instance_id
      && (await f.item()).location.kind === 'account';
  let service = f.open();
  const issued = await service.issue('player', request);
  assert.equal((await service.reconcile('worker', issued.policy.policy_id)).reason, 'RESOLUTION_UNAVAILABLE');
  assert.equal((await f.item()).location.kind, 'account');
  service.close();
  service = f.open();
  assert.equal((await service.reconcile('worker', issued.policy.policy_id)).status, 'RETURNED');
  assert.equal((await service.reconcile('worker', issued.policy.policy_id)).status, 'RETURNED');
  assert.equal((await f.item()).revision, 3);
  assert.equal(f.economy.getBalance('account', 'credits'), 75);
});

test('forged or misbound terminal evidence cannot resolve a policy', async t => {
  const f = await fixture(t);
  f.custody.resolve = async subject => ({
    state: 'RETURNED', policy_id: subject.policy_id, account_id: subject.account_id,
    instance_id: 'different-item', raid_instance_id: 'raid-1', evidence_id: 'forged',
  });
  f.custody.verifyResolution = async () => true;
  const service = f.open();
  const issued = await service.issue('player', request);
  assert.equal((await service.reconcile('worker', issued.policy.policy_id)).reason, 'RESOLUTION_UNVERIFIED');
  assert.equal((await f.item()).location.kind, 'custody');
});

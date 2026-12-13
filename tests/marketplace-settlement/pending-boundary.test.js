import assert from 'node:assert/strict';
import test from 'node:test';
import { spawn } from 'node:child_process';
import { fixture, composeMarketplace, admitAndFund, purchaseRequest, assertUnsettled,
  admissionRequest, fundingRequest } from './fixtures.js';

test('real stores keep sale pending across reopen, replay and rejected caller authority', async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  const listingInput = await admitAndFund(context);
  const active = await context.marketplace.createListing('seller', listingInput);
  assert.equal(active.status, 'ACTIVE');
  const request = purchaseRequest(active.listing);
  assert.equal((await context.marketplace.purchase('unknown', request)).code, 'UNAUTHENTICATED');
  assert.equal((await context.marketplace.purchase('seller', request)).code, 'FORBIDDEN');
  assert.equal(context.economy.apply('buyer', { ...fundingRequest, idempotency_key: 'self-credit' }).code, 'FORBIDDEN');
  assert.equal(context.economy.apply('unknown', fundingRequest).code, 'UNAUTHENTICATED');
  assert.equal(context.economy.apply('source', { ...fundingRequest, idempotency_key: 'forged-credit',
    source_reference: 'unverified' }).code, 'FORBIDDEN');
  await assert.rejects(context.inventory.admitItem('buyer', { ...admissionRequest,
    idempotency_key: 'self-mint', item: { ...admissionRequest.item, instance_id: 'minted' } }), /AUTHORIZATION_FAILED/);
  assert.equal((await context.inventory.admitItem('source', { ...admissionRequest,
    idempotency_key: 'forged-mint', source_reference: { issuer: 'unverified' } })).accepted, false);
  assert.equal(context.stores.inventory.read().getItem('minted'), undefined);
  const pending = await context.marketplace.purchase('buyer', request);
  assert.equal(pending.ok, false);
  assert.equal(pending.code, 'ATOMIC_SETTLEMENT_UNAVAILABLE');
  assertUnsettled(context, active.listing.listing_id);
  files.closeAll();
  context = files.reopen();
  const replay = await context.marketplace.purchase('buyer', request);
  assert.equal(replay.replayed, true);
  assert.equal(replay.status, 'PENDING_SETTLEMENT');
  assert.equal((await context.marketplace.retryPending('buyer', pending.operation_id)).status, 'PENDING_SETTLEMENT');
  assert.equal((await context.marketplace.retryPending('seller', pending.operation_id)).code, 'FORBIDDEN');
  assert.equal((await context.marketplace.purchase('buyer', { ...request, quantity: 2 })).code, 'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal((await context.marketplace.purchase('other-buyer', request)).code, 'IDEMPOTENCY_KEY_CONFLICT');
  assert.equal((await context.marketplace.search('buyer')).listings.length, 0);
  assertUnsettled(context, active.listing.listing_id);
});

test('lost custody acknowledgement recovers persisted reservation without another item mutation', async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  const listingInput = await admitAndFund(context);
  const lostAck = {
    ...context.adapter,
    async reserveForMarketplace(input) {
      await context.adapter.reserveForMarketplace(input);
      throw new Error('lost acknowledgement after durable custody commit');
    },
  };
  const pending = await composeMarketplace(context.stores.marketplace, lostAck).createListing('seller', listingInput);
  assert.equal(pending.status, 'PENDING_CUSTODY');
  assert.equal(context.stores.inventory.read().getItem('owned-item').revision, 2);
  files.closeAll();
  context = files.reopen();
  const active = await context.marketplace.retryPending('seller', pending.operation_id);
  assert.equal(active.status, 'ACTIVE');
  assert.equal(context.stores.inventory.read().getItem('owned-item').revision, 2);
  assert.equal(context.stores.inventory.read().listMarketplaceOperations().length, 1);
  const purchase = await context.marketplace.purchase('buyer', purchaseRequest(active.listing));
  assert.equal(purchase.status, 'PENDING_SETTLEMENT');
  assertUnsettled(context, active.listing.listing_id);
});

test('failure after marketplace claim writes rolls back; inventory cannot bypass owner invariants', async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  const active = await context.marketplace.createListing('seller', await admitAndFund(context));
  const auditBefore = context.stores.marketplace.read().listAudit().length;
  const brokenStore = {
    read: () => context.stores.marketplace.read(),
    transaction: (callback) => context.stores.marketplace.transaction((tx) => {
      callback(tx);
      throw new Error('failure before claim commit');
    }),
  };
  const request = purchaseRequest(active.listing);
  await assert.rejects(composeMarketplace(brokenStore, context.adapter).purchase('buyer', request), /before claim commit/);
  assert.equal(context.stores.marketplace.read().getOperation(request.idempotency_key), undefined);
  assert.equal(context.stores.marketplace.read().getListing(active.listing.listing_id).state, 'ACTIVE');
  assert.equal(context.stores.marketplace.read().listAudit().length, auditBefore);
  const original = context.stores.inventory.read().getItem('owned-item');
  assert.throws(() => context.stores.inventory.transaction((tx) => tx.putItem({
    ...original, owner_account_id: 'buyer', revision: original.revision + 1, location: { kind: 'account' },
  })), /invalid or corrupt/);
  files.closeAll();
  context = files.reopen();
  assert.deepEqual(context.stores.inventory.read().getItem('owned-item'), original);
  assert.equal((await context.marketplace.purchase('buyer', request)).status, 'PENDING_SETTLEMENT');
  assertUnsettled(context, active.listing.listing_id);
});

function purchaser(filename, credential, request) {
  const script = `
    import { createLocalSqliteStore } from '../../services/marketplace/src/index.js';
    import { composeMarketplace } from './fixtures.js';
    const [filename, credential, request] = process.argv.slice(1);
    const store = createLocalSqliteStore(filename, { busyTimeoutMs: 10000 });
    try { console.log(JSON.stringify(await composeMarketplace(store).purchase(credential, JSON.parse(request)))); }
    finally { store.close(); }
  `;
  return new Promise((resolve, reject) => {
    const child = spawn(process.execPath, ['--input-type=module', '-e', script,
      filename, credential, JSON.stringify(request)], { cwd: new URL('.', import.meta.url) });
    let stdout = '';
    let stderr = '';
    child.stdout.on('data', (chunk) => { stdout += chunk; });
    child.stderr.on('data', (chunk) => { stderr += chunk; });
    child.on('error', reject);
    child.on('exit', (code) => {
      if (code !== 0) reject(new Error(`purchaser exited ${code}: ${stderr}`));
      else {
        try { resolve(JSON.parse(stdout)); } catch (error) { reject(error); }
      }
    });
  });
}

test('independent purchaser processes serialize a single pending claim with no economic writes', { timeout: 30000 }, async (t) => {
  const files = fixture(t);
  let context = files.reopen();
  const active = await context.marketplace.createListing('seller', await admitAndFund(context));
  files.closeAll();
  const results = await Promise.all([
    purchaser(files.files.marketplace, 'buyer', purchaseRequest(active.listing, 'buyer-claim')),
    purchaser(files.files.marketplace, 'other-buyer', purchaseRequest(active.listing, 'other-claim')),
  ]);
  assert.equal(results.filter((result) => result.status === 'PENDING_SETTLEMENT').length, 1);
  assert.equal(results.filter((result) => result.code === 'LISTING_UNAVAILABLE').length, 1);
  context = files.reopen();
  assertUnsettled(context, active.listing.listing_id);
  const winner = results.find((result) => result.status === 'PENDING_SETTLEMENT');
  const operation = context.stores.marketplace.read().getOperationById(winner.operation_id);
  assert.equal((await context.marketplace.retryPending(operation.authority_id, winner.operation_id)).status, 'PENDING_SETTLEMENT');
  assertUnsettled(context, active.listing.listing_id);
});

import test, { after, before } from 'node:test';
import assert from 'node:assert/strict';
import { once } from 'node:events';
import { mkdirSync, readdirSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  createCrashReportEvent,
  createDurableTelemetryOutbox,
  createTelemetryHttpServer,
  purgeDurableTelemetryStore,
  TelemetryValidationError,
  validateEvent
} from '../src/index.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '.telemetry-runtime-tests');
const limits = Object.freeze({
  maxEventBytes: 4096,
  maxPayloadBytes: 1024,
  maxStringLength: 256,
  maxDepth: 6,
  maxProperties: 32,
  maxArrayLength: 8,
  maxBatchEvents: 10,
  maxBatchBytes: 8192,
  maxDedupeEntries: 100
});
const settings = (overrides = {}) => ({
  enabled: true,
  playerConsent: true,
  filePath: join(root, 'events.json'),
  retentionMs: 10_000,
  maxStoreBytes: 64 * 1024,
  maxEvents: 50,
  maxAttempts: 4,
  baseRetryDelayMs: 100,
  maxRetryDelayMs: 1_000,
  leaseDurationMs: 500,
  limits,
  ...overrides
});
const event = (id = 'event-1') => ({
  event_id: id,
  event_name: 'raid.phase_changed',
  envelope_version: 1,
  event_version: 1,
  event_time: '2026-01-02T03:04:05.000Z',
  emitted_by: 'raid-server',
  correlation_ids: ['raid-opaque-1'],
  privacy_class: 'diagnostic',
  payload: { state: 'active' }
});

before(() => {
  rmSync(root, { recursive: true, force: true });
  mkdirSync(root, { recursive: true });
});

after(() => rmSync(root, { recursive: true, force: true }));

test('collection requires explicit enablement and player consent and creates no disk state otherwise', () => {
  assert.throws(() => createDurableTelemetryOutbox({ enabled: true }), /playerConsent must be explicitly configured/);
  const disabled = createDurableTelemetryOutbox(settings({ enabled: false, playerConsent: false }));
  assert.equal(disabled.enabled, false);
  assert.throws(() => disabled.enqueueBatch([event()]), (error) => error.code === 'collection_disabled');
  disabled.close();
  const noConsent = createDurableTelemetryOutbox(settings({ playerConsent: false }));
  assert.equal(noConsent.enabled, false);
  noConsent.close();
  assert.equal(readdirSync(root).some((name) => name.startsWith('events.json.snapshot.')), false);
});

test('durable outbox survives restart, delays safe retries, and deduplicates delivered events', () => {
  let time = 1_000;
  const options = settings({ now: () => time });
  let outbox = createDurableTelemetryOutbox(options);
  assert.deepEqual(outbox.enqueueBatch([event()]), { accepted: 1, duplicates: 0, totalStored: 1 });
  assert.deepEqual(outbox.claimDue(), [event()]);
  outbox.retry(['event-1']);
  outbox.close();

  time = 1_050;
  outbox = createDurableTelemetryOutbox(options);
  assert.deepEqual(outbox.claimDue(), []);
  time = 1_100;
  assert.deepEqual(outbox.claimDue(), [event()]);
  assert.equal(outbox.acknowledge(['event-1']), 1);
  outbox.close();

  outbox = createDurableTelemetryOutbox(options);
  assert.deepEqual(outbox.enqueueBatch([event()]), { accepted: 0, duplicates: 1, totalStored: 1 });
  assert.equal(outbox.size, 1);
  outbox.close();
});

test('expired delivery leases are reclaimed after restart and concurrent writers fail closed', () => {
  let time = 3_000;
  const options = settings({
    filePath: join(root, 'lease.json'),
    leaseDurationMs: 200,
    now: () => time
  });
  let outbox = createDurableTelemetryOutbox(options);
  outbox.enqueueBatch([event()]);
  assert.deepEqual(outbox.claimDue(), [event()]);
  assert.throws(() => createDurableTelemetryOutbox(options), /already open/);
  outbox.close();

  outbox = createDurableTelemetryOutbox(options);
  assert.deepEqual(outbox.claimDue(), []);
  time = 3_200;
  assert.deepEqual(outbox.claimDue(), [event()]);
  outbox.close();
});

test('expired records are deleted on startup and bounded capacity fails without partial ingestion', () => {
  let time = 2_000;
  const filePath = join(root, 'retention.json');
  const options = settings({ filePath, retentionMs: 100, maxEvents: 1, now: () => time });
  let outbox = createDurableTelemetryOutbox(options);
  outbox.enqueueBatch([event()]);
  assert.throws(
    () => outbox.enqueueBatch([event('event-2')]),
    (error) => error instanceof TelemetryValidationError && error.code === 'store_capacity'
  );
  assert.equal(outbox.size, 1);
  outbox.close();

  time = 2_100;
  outbox = createDurableTelemetryOutbox(options);
  assert.equal(outbox.size, 0);
  assert.equal(outbox.enqueueBatch([event('event-2')]).accepted, 1);
  outbox.close();

  const byteBounded = createDurableTelemetryOutbox(settings({
    filePath: join(root, 'byte-capacity.json'),
    maxStoreBytes: 128
  }));
  assert.throws(
    () => byteBounded.enqueueBatch([event()]),
    (error) => error instanceof TelemetryValidationError && error.code === 'store_capacity'
  );
  assert.equal(byteBounded.size, 0);
  byteBounded.close();
});

test('consent revocation stops collection and provides durable erase controls', () => {
  const filePath = join(root, 'erase.json');
  const outbox = createDurableTelemetryOutbox(settings({ filePath }));
  outbox.enqueueBatch([event()]);
  assert.equal(outbox.disableAndErase(), true);
  assert.equal(outbox.enabled, false);
  assert.equal(outbox.size, 0);
  assert.deepEqual(outbox.claimDue(), []);
  assert.throws(() => outbox.enqueueBatch([event()]), (error) => error.code === 'collection_disabled');
  outbox.close();
  assert.equal(readdirSync(root).some((name) => name.startsWith('erase.json.snapshot.')), false);

  const renewed = createDurableTelemetryOutbox(settings({ filePath }));
  renewed.enqueueBatch([event()]);
  renewed.close();
  assert.ok(purgeDurableTelemetryStore(filePath) > 0);
  const afterPurge = createDurableTelemetryOutbox(settings({ filePath }));
  assert.equal(afterPurge.size, 0);
  afterPurge.close();
});

test('crash reports contain only reviewed coarse fields and reject arbitrary context', () => {
  const report = createCrashReportEvent({
    reasonClass: 'access_violation',
    eventTime: '2026-01-02T03:04:05.000Z',
    eventId: '01234567-89ab-4cde-8fab-0123456789ab'
  });
  assert.deepEqual(Object.keys(report).sort(), [
    'correlation_ids', 'emitted_by', 'envelope_version', 'event_id', 'event_name',
    'event_time', 'event_version', 'payload', 'privacy_class'
  ]);
  assert.deepEqual(report.payload, { error_class: 'client_crash', reason_class: 'access_violation' });
  assert.equal(validateEvent(report, { limits }).valid, true);
  assert.throws(() => createCrashReportEvent({ reasonClass: 'unknown', stack: 'raw stack' }), /only coarse category/);
  assert.throws(() => createCrashReportEvent({ reasonClass: 'unknown', eventId: 'player@example.test' }), /UUID/);
  assert.throws(() => createCrashReportEvent({ reasonClass: 'unknown', eventTime: '2026-02-31T03:04:05Z' }), /ISO date-time/);
});

test('authenticated loopback HTTP endpoint durably accepts events and rejects unauthenticated requests', async () => {
  const outbox = createDurableTelemetryOutbox(settings({ filePath: join(root, 'http.json') }));
  const server = createTelemetryHttpServer({
    outbox,
    bearerToken: 'local-test-token-that-is-at-least-32-bytes',
    maxRequestBytes: 8192
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const address = server.address();
  const endpoint = `http://127.0.0.1:${address.port}/v1/events`;
  try {
    const body = JSON.stringify([event()]);
    const rejected = await fetch(endpoint, {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body
    });
    assert.equal(rejected.status, 401);

    const accepted = await fetch(endpoint, {
      method: 'POST',
      headers: {
        authorization: 'Bearer local-test-token-that-is-at-least-32-bytes',
        'content-type': 'application/json'
      },
      body
    });
    assert.equal(accepted.status, 202);
    assert.deepEqual(await accepted.json(), { accepted: 1, duplicates: 0, totalStored: 1 });
    assert.equal(outbox.size, 1);

    const malicious = await fetch(endpoint, {
      method: 'POST',
      headers: {
        authorization: 'Bearer local-test-token-that-is-at-least-32-bytes',
        'content-type': 'application/json'
      },
      body: JSON.stringify([{ ...event('event-2'), payload: { state: 'user@example.test' } }])
    });
    assert.equal(malicious.status, 400);
    assert.equal(outbox.size, 1);
  } finally {
    server.close();
    await once(server, 'close');
    outbox.close();
  }
});

import test from 'node:test';
import assert from 'node:assert/strict';
import {
  AntiAbuseSignalAggregator,
  ENVELOPE_FIELDS,
  EVENT_SCHEMAS,
  TelemetryValidationError,
  createInMemoryTelemetryIngest,
  createTelemetryLimits,
  validateEvent
} from '../src/index.js';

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

function event(overrides = {}) {
  return {
    event_id: 'event-001',
    event_name: 'raid.phase_changed',
    envelope_version: 1,
    event_version: 1,
    event_time: '2026-01-02T03:04:05.000Z',
    emitted_by: 'raid-server',
    sequence_id: 'seq-17',
    correlation_ids: ['raid-opaque-1'],
    raid_instance_id: 'raid-opaque-1',
    privacy_class: 'diagnostic',
    payload: { state: 'active' },
    ...overrides
  };
}

function createIngest(configuredLimits = limits) {
  return createInMemoryTelemetryIngest({ limits: configuredLimits });
}

function assertCode(code, fn) {
  assert.throws(fn, (error) => error instanceof TelemetryValidationError && error.code === code);
}

test('registry covers documented first-raid event taxonomy and proposal metadata', () => {
  assert.ok(Object.keys(EVENT_SCHEMAS).length >= 35);
  for (const [name, schema] of Object.entries(EVENT_SCHEMAS)) {
    assert.equal(schema.eventName, name);
    assert.equal(schema.eventVersion, 1);
    assert.equal(schema.approvalState, 'proposed');
    assert.ok(schema.owner);
    assert.ok(schema.purpose);
    assert.ok(schema.retentionPolicy);
    assert.ok(Object.isFrozen(schema.payloadFields.state));
  }
});

test('validates registered envelope and payload contract', () => {
  const result = validateEvent(event(), { limits });
  assert.equal(result.valid, true);
  assert.equal(result.eventName, 'raid.phase_changed');
});

test('rejects unknown event names, envelope versions, and payload versions', () => {
  assertCode('unknown_event', () => validateEvent(event({ event_name: 'raid.not_registered' }), { limits }));
  assertCode('unsupported_version', () => validateEvent(event({ envelope_version: 2 }), { limits }));
  assertCode('unsupported_version', () => validateEvent(event({ event_version: 2 }), { limits }));
});

test('rejects unknown or malformed fields instead of partially interpreting', () => {
  assertCode('unknown_field', () => validateEvent(event({ unregistered: true }), { limits }));
  assertCode('unknown_field', () => validateEvent(event({ payload: { state: 'active', arbitrary: 'text' } }), { limits }));
  assertCode('missing_field', () => {
    const value = event();
    delete value.correlation_ids;
    return validateEvent(value, { limits });
  });
  assertCode('invalid_field', () => validateEvent(event({ event_time: 'yesterday' }), { limits }));
});

test('rejects secret and personal-data keys and common sensitive values', () => {
  assertCode('sensitive_field', () => validateEvent(event({ payload: { email: 'player@example.test' } }), { limits }));
  assertCode('sensitive_field', () => validateEvent(event({ participant_id: 'participant-1', payload: { state: 'active', account_id: 'acct-1' } }), { limits }));
  assertCode('sensitive_value', () => validateEvent(event({ emitted_by: 'operator@example.test' }), { limits }));
  assertCode('sensitive_value', () => validateEvent(event({ payload: { error_class: 'Bearer abc.def.ghi' } }), { limits }));
});

test('requires every size and resource limit to be explicitly configured', () => {
  assert.throws(() => createTelemetryLimits({ maxEventBytes: 1 }), /maxPayloadBytes must be a positive safe integer/);
  const tooLarge = { ...limits, maxPayloadBytes: 5 };
  assertCode('payload_too_large', () => validateEvent(event({ payload: { state: 'long-state' } }), { limits: tooLarge }));
  const eventLimit = { ...limits, maxEventBytes: 30 };
  assertCode('event_too_large', () => validateEvent(event(), { limits: eventLimit }));
  const stringLimit = { ...limits, maxStringLength: 10 };
  assertCode('string_too_long', () => validateEvent(event(), { limits: stringLimit }));
});

test('ingest validates a full batch before storing and deduplicates identical events', () => {
  const ingest = createIngest();
  const first = event();
  assert.deepEqual(ingest.ingestBatch([first]), { accepted: 1, duplicates: 0, totalStored: 1 });
  const retry = event({ event_id: 'event-001' });
  assert.deepEqual(ingest.ingestBatch([retry]), { accepted: 0, duplicates: 1, totalStored: 1 });

  const valid = event({ event_id: 'event-002' });
  const invalid = event({ event_id: 'event-003', event_version: 8 });
  assertCode('unsupported_version', () => ingest.ingestBatch([valid, invalid]));
  assert.equal(ingest.size, 1);
  assert.deepEqual(ingest.readEvents().map((stored) => stored.event_id), ['event-001']);
});

test('rejects conflicting event-id reuse and injected batch limits without partial writes', () => {
  const ingest = createIngest();
  ingest.ingestBatch([event()]);
  assertCode('event_id_conflict', () => ingest.ingestBatch([event({ payload: { state: 'different' } })]));
  const countLimited = createIngest({ ...limits, maxBatchEvents: 1 });
  assertCode('batch_too_large', () => countLimited.ingestBatch([event(), event({ event_id: 'event-2' })]));
  const bytesLimited = createIngest({ ...limits, maxBatchBytes: 20 });
  assertCode('batch_too_large', () => bytesLimited.ingestBatch([event()]));
  assert.equal(countLimited.size, 0);
});

test('deduplication storage capacity fails closed', () => {
  const ingest = createIngest({ ...limits, maxDedupeEntries: 1 });
  ingest.ingestBatch([event()]);
  assertCode('dedupe_capacity', () => ingest.ingestBatch([event({ event_id: 'event-2' })]));
  assert.equal(ingest.size, 1);
});

test('aggregates only coarse abuse signals and has no actor/action interface', () => {
  const aggregate = new AntiAbuseSignalAggregator();
  aggregate.record('invalid_request', 2);
  aggregate.record('schema_rejected');
  assert.deepEqual(aggregate.snapshot(), { total: 3, counts: { invalid_request: 2, schema_rejected: 1 } });
  assert.throws(() => aggregate.record('player-123'), /not an allowed coarse category/);
  assert.throws(() => aggregate.record('rate_limited', 0), /positive safe integer/);
  aggregate.reset();
  assert.deepEqual(aggregate.snapshot(), { total: 0, counts: {} });
});

test('enforces event-specific field sets and strict JSON-safe input shapes', () => {
  assertCode('unknown_field', () => validateEvent(event({ event_name: 'server.capacity_changed', payload: { retry_count: 1 } }), { limits }));
  assertCode('invalid_field', () => validateEvent(event({ event_time: '2026-01-02T03:04:05' }), { limits }));
  const cyclic = event();
  cyclic.payload.extra = cyclic;
  assertCode('invalid_value', () => validateEvent(cyclic, { limits }));
  const accessor = event();
  Object.defineProperty(accessor, 'event_id', { enumerable: true, get() { throw new Error('must not execute'); } });
  assertCode('invalid_value', () => validateEvent(accessor, { limits }));
});

test('canonical deduplication treats equivalent object key orders as the same event', () => {
  const ingest = createIngest();
  const original = event();
  ingest.ingestBatch([original]);
  const reordered = Object.fromEntries(Object.entries(original).reverse());
  reordered.payload = Object.fromEntries(Object.entries(original.payload).reverse());
  assert.deepEqual(ingest.ingestBatch([reordered]), { accepted: 0, duplicates: 1, totalStored: 1 });
});

test('rejects array accessors and extra properties without executing them', () => {
  const ids = ['safe-id'];
  Object.defineProperty(ids, '0', { enumerable: true, get() { throw new Error('must not execute'); } });
  assertCode('invalid_value', () => validateEvent(event({ correlation_ids: ids }), { limits }));
  const withToJSON = ['safe-id'];
  withToJSON.toJSON = () => { throw new Error('must not execute'); };
  assertCode('invalid_value', () => validateEvent(event({ correlation_ids: withToJSON }), { limits }));
  const withSymbol = ['safe-id'];
  withSymbol[Symbol('extra')] = 'secret';
  assertCode('invalid_value', () => validateEvent(event({ correlation_ids: withSymbol }), { limits }));
  assertCode('invalid_value', () => validateEvent(event({ correlation_ids: new (class extends Array {})('safe-id') }), { limits }));
});

test('rejects non-enumerable event properties that serialization would omit', () => {
  const value = event();
  Object.defineProperty(value, 'event_version', { value: 1, enumerable: false });
  assertCode('invalid_value', () => validateEvent(value, { limits }));
});

test('stores the validated snapshot even if a later batch entry mutates the input', () => {
  const ingest = createIngest();
  const first = event();
  const batch = [first, event({ event_id: 'event-2' })];
  Object.defineProperty(batch, '1', {
    get() {
      first.payload.state = 'user@example.test';
      return event({ event_id: 'event-2' });
    }
  });
  ingest.ingestBatch(batch);
  assert.equal(ingest.readEvents()[0].payload.state, 'active');
});

test('schema definitions cannot be modified through nested field definitions', () => {
  assert.ok(Object.isFrozen(ENVELOPE_FIELDS.correlation_ids.items));
  assert.throws(() => { ENVELOPE_FIELDS.correlation_ids.items.type = 'ignored'; }, TypeError);
  assertCode('invalid_field', () => validateEvent(event({ correlation_ids: [42] }), { limits }));
});

test('rejects invalid calendar dates in timestamps', () => {
  assertCode('invalid_field', () => validateEvent(event({ event_time: '2026-02-29T03:04:05Z' }), { limits }));
  assertCode('invalid_field', () => validateEvent(event({ event_time: '2024-04-31T03:04:05Z' }), { limits }));
  assert.equal(validateEvent(event({ event_time: '2024-02-29T03:04:05Z' }), { limits }).valid, true);
});

test('bounds traversal of nested array elements before schema validation', () => {
  const value = event({ extra: [[1, 2, 3], [4, 5, 6]] });
  assertCode('too_many_properties', () => validateEvent(value, { limits: { ...limits, maxProperties: 18 } }));
});

test('batch byte limit includes JSON array framing and separators', () => {
  const first = event();
  const second = event({ event_id: 'event-2' });
  const exactBytes = Buffer.byteLength(JSON.stringify([first, second]));
  const ingest = createIngest({ ...limits, maxBatchBytes: exactBytes - 1 });
  assertCode('batch_too_large', () => ingest.ingestBatch([first, second]));
  assert.equal(ingest.size, 0);
  assert.equal(createIngest({ ...limits, maxBatchBytes: exactBytes }).ingestBatch([first, second]).accepted, 2);
  assertCode('batch_too_large', () => createIngest({ ...limits, maxBatchBytes: 1 }).ingestBatch([]));
});

test('in-batch duplicate and capacity failures leave the store unchanged', () => {
  const ingest = createIngest({ ...limits, maxDedupeEntries: 1 });
  assert.deepEqual(ingest.ingestBatch([event(), event()]), { accepted: 1, duplicates: 1, totalStored: 1 });
  const fresh = createIngest();
  assertCode('event_id_conflict', () => fresh.ingestBatch([event(), event({ payload: { state: 'other' } })]));
  assert.equal(fresh.size, 0);
  const capacityLimited = createIngest({ ...limits, maxDedupeEntries: 1 });
  assertCode('dedupe_capacity', () => capacityLimited.ingestBatch([event(), event({ event_id: 'event-2' })]));
  assert.equal(capacityLimited.size, 0);
});

test('batch iteration cannot bypass the configured event count', () => {
  const batch = [event()];
  batch[Symbol.iterator] = () => { throw new Error('must not use custom iterator'); };
  assert.equal(createIngest({ ...limits, maxBatchEvents: 1 }).ingestBatch(batch).accepted, 1);
});

test('rejects reentrant ingestion without partial writes and permits later retries', () => {
  const ingest = createIngest();
  const batch = [event(), event({ event_id: 'event-2' })];
  Object.defineProperty(batch, '1', {
    get() {
      ingest.ingestBatch([event({ payload: { state: 'different' } })]);
      return event({ event_id: 'event-2' });
    }
  });

  assert.throws(() => ingest.ingestBatch(batch), /reentrant/i);
  assert.equal(ingest.size, 0);
  assert.deepEqual(ingest.ingestBatch([event()]), { accepted: 1, duplicates: 0, totalStored: 1 });
  assert.deepEqual(ingest.ingestBatch([event()]), { accepted: 0, duplicates: 1, totalStored: 1 });
});



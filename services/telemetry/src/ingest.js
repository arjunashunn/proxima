import { EVENT_SCHEMAS } from './registry.js';
import { createTelemetryLimits, validateEvent, TelemetryValidationError } from './validator.js';

function canonicalJson(value) {
  if (Array.isArray(value)) return `[${value.map(canonicalJson).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonicalJson(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
}

export function createInMemoryTelemetryIngest({ limits, registry = EVENT_SCHEMAS } = {}) {
  const configuredLimits = createTelemetryLimits(limits);
  const received = new Map();
  const storedEvents = [];
  let ingesting = false;

  function ingestBatch(batch) {
    if (ingesting) throw new Error('reentrant ingestion is not supported');
    ingesting = true;
    try {
      return stageBatch(batch);
    } finally {
      ingesting = false;
    }
  }

  function stageBatch(batch) {
    if (!Array.isArray(batch)) throw new TypeError('batch must be an array');
    if (batch.length > configuredLimits.maxBatchEvents) {
      throw new TelemetryValidationError('batch_too_large', 'batch exceeds the configured event count limit');
    }

    let batchBytes = 2;
    if (batchBytes > configuredLimits.maxBatchBytes) {
      throw new TelemetryValidationError('batch_too_large', 'batch exceeds the configured byte limit');
    }
    const additions = [];
    const pending = new Map();
    let duplicates = 0;
    const batchLength = batch.length;
    for (let index = 0; index < batchLength; index += 1) {
      const event = batch[index];
      const validation = validateEvent(event, { limits: configuredLimits, registry });
      batchBytes += validation.bytes + (index > 0 ? 1 : 0);
      if (batchBytes > configuredLimits.maxBatchBytes) {
        throw new TelemetryValidationError('batch_too_large', 'batch exceeds the configured byte limit');
      }

      const serialized = canonicalJson(event);
      const prior = pending.get(event.event_id) ?? received.get(event.event_id);
      if (prior !== undefined) {
        if (prior !== serialized) {
          throw new TelemetryValidationError('event_id_conflict', 'event_id was reused with different event content');
        }
        duplicates += 1;
        continue;
      }
      pending.set(event.event_id, serialized);
      additions.push({ event: JSON.parse(serialized), serialized });
    }

    if (received.size + additions.length > configuredLimits.maxDedupeEntries) {
      throw new TelemetryValidationError('dedupe_capacity', 'in-memory deduplication capacity is exhausted');
    }

    for (const { event, serialized } of additions) {
      received.set(event.event_id, serialized);
      storedEvents.push(event);
    }

    return Object.freeze({ accepted: additions.length, duplicates, totalStored: storedEvents.length });
  }

  return Object.freeze({
    ingestBatch,
    readEvents() {
      return storedEvents.map((event) => JSON.parse(canonicalJson(event)));
    },
    get size() {
      return storedEvents.length;
    }
  });
}




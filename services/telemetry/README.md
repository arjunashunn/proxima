# Engine-independent telemetry foundation

Dependency-free Node.js (ESM) implementation of the proposed telemetry event contracts. It is an in-memory reference port, not a production transport, persistent store, or approval of retention, access, privacy policy, or event meaning.

## Run tests

```powershell
node --test
```

## Event contract

`EVENT_SCHEMAS` registers the first-raid event names from `docs/backend/TELEMETRY_FOUNDATION.md` at envelope version 1 and event version 1. Entries identify owner, purpose, producer/consumer, privacy classification requirements, and approval/retention state. Entries are marked `proposed`; they do not imply owner approval. Registered payloads use per-family allowlists of bounded diagnostic fields: lifecycle/result/error/reason classes, retry counts, and server capacity/count as appropriate. Event-specific fields or versions must be reviewed and registered before producers can send them. Unknown names, fields, and versions are rejected.

The envelope requires `event_id`, `event_name`, `envelope_version`, `event_version`, ISO `event_time`, bounded `emitted_by`, `correlation_ids`, `privacy_class`, and an object payload. Opaque references may be supplied in the optional `*_id` fields or `sequence_id`. Account/character IDs, credentials, personal content, network addresses, raw bodies, and location/device data are not permitted. Key-based and best-effort value checks reject common PII and secret patterns; this is not a substitute for privacy review or data-loss prevention.

## Configuration and ports

All resource limits are injected; no production limits are selected here:

```js
import { createInMemoryTelemetryIngest } from './src/index.js';

const ingest = createInMemoryTelemetryIngest({ limits: {
  maxEventBytes: 16_384,
  maxPayloadBytes: 8_192,
  maxStringLength: 512,
  maxDepth: 8,
  maxProperties: 64,
  maxArrayLength: 32,
  maxBatchEvents: 100,
  maxBatchBytes: 256_000,
  maxDedupeEntries: 10_000
} });
const receipt = ingest.ingestBatch([event]);
```

`ingestBatch` validates the complete batch before mutation, enforces configured event/byte bounds, and deduplicates identical `event_id` deliveries in memory. Reusing an ID for different content and exhausting deduplication capacity fail closed. Delivery, loss, retry, and storage durability are outside this stub; telemetry does not control gameplay outcomes.

`AntiAbuseSignalAggregator` aggregates counts for a fixed set of coarse signals only. It accepts no actor identifiers or evidence and triggers no enforcement, trust score, or moderation decision. Numeric thresholds and automated safeguards remain unapproved and out of scope.


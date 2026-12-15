# Proxima telemetry and diagnostics

This package provides an engine-independent, local-only event receiver and durable outbox. It does not configure an analytics vendor, send data off-device, or make telemetry authoritative for gameplay.

## Contracts and privacy

`EVENT_SCHEMAS` contains proposed event contracts, including `crash.report_received`. Proposed entries are not owner approval. The registry and validator accept only registered fields and versions, enforce event/payload/batch bounds, and reject common secret and personal-data keys and values. Crash events contain only a generated UUID, timestamp, fixed producer/classification, and one coarse reason class. They intentionally exclude stack traces, exception messages, minidumps, user identifiers, device data, and arbitrary context.

These checks are a minimization layer, not a privacy review or complete PII detector. Do not send unreviewed player-derived events or identifiers. Collection must remain off until Product, Security, Identity, and the factual event owners approve notice/consent, event purpose, access, and retention.

## Explicit local configuration

All settings are caller-supplied; this package has no collection defaults. Both `enabled: true` and a positively recorded `playerConsent: true` are required before the store is opened. Missing or false values leave collection disabled and create no telemetry file. When enabled, the caller must configure a file path, retention duration, maximum stored bytes/events, attempt/backoff limits, lease duration, and every schema-validation limit.

```js
import {
  createDurableTelemetryOutbox,
  createTelemetryHttpServer
} from './src/index.js';

const outbox = createDurableTelemetryOutbox({
  enabled: settings.telemetryEnabled,
  playerConsent: settings.telemetryConsent,
  filePath: settings.telemetryFile,
  retentionMs: settings.telemetryRetentionMs,
  maxStoreBytes: settings.telemetryMaxBytes,
  maxEvents: settings.telemetryMaxEvents,
  maxAttempts: settings.telemetryMaxAttempts,
  baseRetryDelayMs: settings.telemetryRetryBaseMs,
  maxRetryDelayMs: settings.telemetryRetryMaxMs,
  leaseDurationMs: settings.telemetryLeaseMs,
  limits: settings.telemetryValidationLimits
});
const receiver = createTelemetryHttpServer({
  outbox,
  bearerToken: settings.localTelemetryToken,
  host: '127.0.0.1',
  maxRequestBytes: settings.telemetryMaxRequestBytes
});
```

The HTTP receiver accepts authenticated JSON batches only at `POST /v1/events`, binds to loopback only, and returns success only after durable storage. The bearer token must be generated and held locally; do not put it in source control or logs. The store uses restrictive file creation permissions where supported and a single-writer lock. It stores versioned snapshots and fails closed on corrupt/unsupported state, capacity exhaustion, or an active lock.

`claimDue()` leases events for delivery; `acknowledge()` is for confirmed delivery and `retry()` schedules bounded exponential backoff or quarantines a permanent/exhausted failure. Leases and retry state survive restart; an expired lease becomes claimable again. Retained IDs are deduplicated across restart, conflicting reuse is rejected, and expired records are pruned on startup and before delivery/ingest. Delivery attempts are at-least-once, not exactly-once; downstream consumers must deduplicate by `event_id`. The outbox intentionally has no external transport or autonomous retry worker. Its caller owns delivery, acknowledgement, monitoring, and orderly `close()`.

On consent revocation, stop the receiver, call `outbox.disableAndErase()`, and then `outbox.close()`. If the process restarted with consent already withdrawn, close/stop any writer and call `purgeDurableTelemetryStore(filePath)` before starting a disabled instance. This deletes stored snapshots and abandoned writes; it does not erase copies already exported elsewhere.

The in-memory ingest remains available for isolated tests only. It is not a substitute for the durable outbox.

## Crash reporting boundary and beta gaps

`createCrashReportEvent()` is a minimal event builder that an application may call after restart; it is not an Unreal crash handler. Current Unreal project configuration has no telemetry/crash-reporting settings or diagnostics subsystem, and no player-facing consent/diagnostics UI is wired to this package. The built-in Unreal crash reporter/minidump path is not integrated or configured here.

Still required before beta:

- Unreal-side crash detection/capture and a reviewed, consent-gated local handoff to this receiver.
- Player UI for notice, opt-in/opt-out, deletion, and diagnostics controls.
- Product/Security/Identity and subsystem-owner approval for event purposes, consent basis, identifiers, access, and retention. The configured local retention duration is a technical control, not an approved policy.
- A named operator, least-privilege access and audit policy, retention/deletion runbook, quarantine review procedure, and operational dashboards/alerts.
- A reviewed delivery worker and destination policy if events are ever sent beyond the local process. No third-party endpoint is implemented or permitted by this package.

Until those integrations and policies are accepted and evidenced, this is a durable local diagnostics foundation—not beta-ready telemetry or a complete crash-reporting system. No Unreal build/editor validation was performed.

## Tests

From the repository root:

```powershell
node --test services/telemetry/test/telemetry.test.js services/telemetry/test/durable-telemetry.test.js
```

The tests cover schema and privacy rejection, consent gating, durable restart/retry/deduplication/retention, bounded storage, crash-event minimization, and authenticated loopback HTTP ingestion.

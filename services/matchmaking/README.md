# services/matchmaking

Engine-independent, in-memory matchmaking foundation (Node.js ESM, zero dependencies). Implements the proposals in
`docs/backend/MATCHMAKING_FOUNDATION.md`, `IDENTITY_ACCOUNTS_FOUNDATION.md`, and `docs/server/DEDICATED_SERVER_OPERATIONS.md`.
Design proposals only: no cloud/vendor APIs, no persistence, not production-deployable.

Run tests: `node --test` (from this directory).

## Layout

- `src/queue.js` – ticket lifecycle `QUEUED -> MATCHED | CANCELLED | EXPIRED | FAILED`; idempotent create/cancel, readiness invalidation.
- `src/servers.js` – registration (lease/fencing), monotonic heartbeats, timeout -> `UNHEALTHY`, drain/stop.
  States: `REGISTERING -> READY -> ALLOCATED -> RESETTING -> READY`; any -> `DRAINING | UNHEALTHY | STOPPED`.
  `RESETTING` is a matchmaking-side state: a server is reused only after it reports a safe reset (reuse policy is an open decision).
- `src/allocations.js` – `RESERVED -> ADMISSION_PENDING -> ACTIVE`, terminal `EXPIRED | RELEASED | FAILED`; signed single-use admission grants.
  Losing a server before `ACTIVE` releases with `SERVER_UNAVAILABLE`; during `ACTIVE` releases with `RECONCILIATION_REQUIRED` (no fabricated outcome).
- `src/harness/mockGameServer.js` – test double for a raid server.
- `src/index.js` – `createMatchmaking(...)` facade, `tick()` for time-driven reconciliation, `matchNext()`.

## Ports (injected)

| Port | Contract |
|---|---|
| `signer` | `sign(string) -> string`, `verify(string, sig) -> boolean`. Key custody is the caller's; `createHmacSigner(key)` is a test/local adapter. |
| `identity` | `validateParticipant({accountId, characterId, sessionId}) -> {ok, reason?, identityRevision?}` |
| `serverAuth` | `verify({serverId, credential}) -> boolean` |
| `clock`, `ids`, `events` | defaults: system clock, UUIDs, no-op sink. Events carry `schemaVersion` + correlation IDs only (no account IDs/sessions). |

## Config (all required, no defaults)

Version lists: `supportedSchemaVersions`, `supportedRaidConfigVersions`, `supportedPolicyVersions`.
Sizes: `minPartySize`, `maxPartySize`. Timeouts (positive ms, or `null` to disable): `queueTicketTtlMs`,
`reservationTtlMs`, `admissionTtlMs`, `activeLeaseTtlMs`, `grantTtlMs`, `heartbeatTimeoutMs`, `drainDeadlineMs`.
Unapproved numeric limits must come from product/operations; test values in `test/helpers.js` are arbitrary.

## Fail-closed behavior

Unknown schema, raid-config, or policy versions are rejected (`UNSUPPORTED_VERSION` / `CONFIGURATION_MISMATCH`).
Admission validation returns stable reasons (`GRANT_SIGNATURE_INVALID`, `GRANT_REPLAYED`, `SERVER_MISMATCH`, `SESSION_MISMATCH`, `GRANT_EXPIRED`, ...)
and never admits on malformed input. Retried operations use idempotency keys; key reuse with different content is `IDEMPOTENCY_CONFLICT`.

## Not covered

Party service/membership revisions, durable lease state, queue fairness/priority policy, backfill, reconnect grants, and real transports.

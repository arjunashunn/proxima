# services/matchmaking

Engine-independent matchmaking foundation (Node.js ESM, zero dependencies). Implements the proposals in
`docs/backend/MATCHMAKING_FOUNDATION.md`, `IDENTITY_ACCOUNTS_FOUNDATION.md`, and `docs/server/DEDICATED_SERVER_OPERATIONS.md`.
Design proposals only: no cloud/vendor APIs; the optional SQLite adapter is local-development only, not production-deployable.

Run tests: `node --test` (from this directory).

## Durability status

The default and opt-in in-memory modes lose all state on restart. The opt-in SQLite store uses
Node 26's built-in `node:sqlite` and preserves local state and its pending outbox across reopen.
It is **local-development only**, not a production persistence or deployment design.

```js
const store = createSqliteMatchmakingStore({ filename: './matchmaking-dev.db', config });
const mm = createTransactionalMatchmaking({ config, signer, identity, serverAuth, store });
// Use mm.queue, mm.servers, and mm.allocations, then explicitly publish pending events.
mm.publishEvents((entry) => handleEvent(entry));
store.close(); // after all users of this store are finished
```

The store reads the current aggregate under `BEGIN IMMEDIATE` for every operation, atomically commits
queue, allocation, server, lease, grant and outbox changes, and serializes writers sharing that same
SQLite file. It does not merge separate database files or protect against restoring an older copy.
Only use a local filesystem with reliable SQLite locking; lock, commit and publisher errors are surfaced.
Publishing holds the database write lock while the synchronous callback runs. A delivered event whose
acknowledgement fails may be redelivered; consumers must deduplicate by `eventId`.

The database contains private session references and matchmaking state, is not encrypted, and must be
kept in a restricted local directory. Checksums, schema checks, SQLite `quick_check` and structural
checks detect corruption, not hostile tampering. Unknown schemas and mismatched configuration fail
closed. The state uses Node V8 serialization; portability across Node/V8 versions and migrations are
not guaranteed. Do not copy or roll back an active database as a recovery or fencing mechanism.

The local adapter also accepts `{ shared }` from a trusted internal SQLite transaction
coordinator. `LOCAL_MATCHMAKING_SCHEMA` exports its schema statements and version;
the coordinator owns the connection, complete schema/version validation, synchronous
transactions, writer locking, and rollback-only nested failures. Set
`shared.initializeMatchmaking` to literal `true` only inside a newly created authority's
initialization transaction, never on reopen; missing metadata otherwise fails closed.
Closing the adapter leaves the shared connection open. No complete shared
binding authorizer is provided; this internal adapter is not a security or production
boundary. `services\settlement` supplies a local shared SQLite coordinator with
injectable lifecycle-authorized immutable raid and participant bindings, lease-scoped
bearer credentials and transaction-bound settlement entry points. It supplies no
lifecycle authentication provider, secure process credential handoff, trusted
per-participant result attestor or production transport. The attested settlement path
fails closed without an independently configured trusted verifier.

Each process must use compatible configuration and trusted authentication, identity, signing, clock
and globally unique ID providers. In particular, keep the same secure signer across reopen or outstanding
grants cannot be verified; the database does not store signing keys. These external dependencies and
raid-server effects are not part of the SQLite transaction. Credential authentication, secure storage,
revocation propagation, recovery, durable event consumers and operational policy remain unresolved.

### Opt-in transactional matchmaking

`createTransactionalMatchmaking({ config, clock, ids, signer, identity, serverAuth, store? })` provides
the same queue, server, allocation, `tick()` and `matchNext()` operations. Omitting `store` selects
the local in-memory transaction store. Its state and staged events commit together; unexpected errors roll back the
operation. Identity revalidation failure deliberately commits the failed ticket and its events before
throwing `IDENTITY_INVALID`. Selected expiry/unavailability denials likewise commit reconciliation.
Other errors roll back any incidental lazy reconciliation; a later operation or `tick()` retries it.

```js
const mm = createTransactionalMatchmaking({ config, signer, identity, serverAuth });
// Use mm.queue, mm.servers, and mm.allocations as usual.
mm.publishEvents((entry) => handleEvent(entry)); // explicit, after commit
```

`pendingEvents()` returns copies. `publishEvents(callback, { limit })` delivers in order and removes
each event only after the synchronous callback succeeds. It surfaces errors and leaves the failed event
and its successors pending; previously successful deliveries remain acknowledged. A publisher that
delivers and then throws will receive the same event again. Consumers must deduplicate by `eventId`;
the outbox `sequence` is ordered within this store instance. No automatic publication occurs and an
`events` option is rejected to avoid silently ignoring a sink. Callers must drain the unbounded outbox.

The original `createMatchmaking(...)` remains the default and still calls its injected event sink
synchronously without transaction rollback. Both facades reject synchronous reentry with
`REENTRANT_OPERATION` and hide internal mutable service methods. Transaction mode does not roll back
external callback effects or make identity, authentication, server processes or event consumers atomic
with matchmaking. IDs consumed from an injected ID generator are not rolled back.

## Configured HTTP boundary

`createMatchmakingHttpServer({ matchmaking, authenticator, transport, tls })` adds an authenticated
Node HTTP/HTTPS boundary around the existing queue and admission authority. It does not mint
identity credentials or admission leases; `authenticator.authenticate(credential)` must be a
trusted, synchronous deployment adapter that resolves an exact principal:

- `game_player`: trusted account, character and session IDs, with `partyId: null` for the
  current solo-only HTTP queue contract.
- `dedicated_server`: trusted server ID and current lease version.

The boundary derives player identity and server binding from the authenticated principal, never
from request fields. It exposes solo ticket create/read/cancel/withdraw, plus server allocation
acceptance, grant issuance, admission validation and confirmation. Admission and server calls
retain matchmaking lease fencing and replay checks.

Party queueing additionally requires a synchronous trusted `partyAuthority.resolveParty({partyId,
principal})` port. The HTTP route accepts only the party ID, raid configuration and idempotency
key; it never accepts a client roster. The authority must return the canonical ready roster and
leader. Member/session/character data is rechecked against the authenticated principal and
matchmaking identity port. Missing, unavailable, duplicate, non-ready or mismatched authority
responses fail closed. The authority is not an identity provider or durable party store; social
party implementations must supply their own fresh membership/revision source.

`createSqlitePartyAuthority({ filename, identity, clock, ids, busyTimeoutMs })` provides the
durable local-development party authority implementation. It persists party, member, invitation
and idempotency state in a local SQLite file and uses `BEGIN IMMEDIATE` transactions. The
`identity` port must synchronously resolve fresh session and participant evidence:
`resolveSession(sessionId)` and `resolveParticipant({accountId,characterId,sessionId,partyId})`.
It does not verify provider credentials or mint sessions; a trusted authenticator must supply
the player principal, and a real Identity deployment must supply canonical session/revision data.

The authority supports party creation, leader-only invitations, target-member accept/decline,
member readiness revisions, authenticated leader transfer, and leave. Invitations are consent
bindings: only the canonical authenticated target session may accept or decline. Party and
member revisions are persisted and monotonic. Reused idempotency keys return committed receipts.
Receipt replay requires fresh identity and the same session and request; legacy receipts lacking
these bindings fail closed with `IDEMPOTENCY_CONFLICT`. A leader-transfer retry is denied if the
caller is no longer leader. SQLite connections serialize mutations; reopen behavior is tested.
This is local-development durable state, not a production distributed party service,
cross-region identity authority, or revocation-atomic party protocol.
Party changes are not atomically coupled to matchmaking tickets: the stored party revision is
not fenced during matching or admission. Do not rely on this prototype for a live party queue.

Server principals may heartbeat and release a current allocation through authenticated
server/lease routes. Heartbeats and disconnects use the current credential and lease version;
mismatches are fenced. Disconnect of an active allocation produces `RECONCILIATION_REQUIRED`,
never a fabricated raid outcome. Server registration and process credential issuance remain
outside this HTTP boundary; a lifecycle owner must supply a secure process credential and
attested lease handoff. HTTP transport does not establish native network disconnection or voice
disconnect state.

Server credential issuance and revocation remain disabled on the matchmaking HTTP boundary.
No HTTP or environment-based handoff is assumed to be secure. The existing shared settlement
store provides an in-process lifecycle API that binds credentials to a persisted raid-instance
binding, active allocation, server ID and lease, but delivery to a real dedicated-server
process requires a separately approved OS-protected launcher channel. The current launcher
uses environment variables for local server credentials, so it is not eligible for dedicated
credential handoff. Dedicated launch integration must remain blocked until that handoff exists.

The HTTP form is loopback-capable local development transport; HTTPS transport is available only
with explicitly supplied TLS material. Neither this boundary nor its test bearer adapter establishes
production authentication, secure credential distribution, OIDC account linking, process identity,
distributed atomicity or public multiplayer deployment. It must be composed with the existing
Identity, dedicated-server lifecycle, and Raid owners rather than presented as those authorities.

`createInMemoryTransactionStore(initialState)` remains available as a standalone primitive. Transaction
store callbacks and publishers must be synchronous. Treat an injected store as trusted internal code:
direct store access can bypass matchmaking authorization.

## Layout

- `src/queue.js` – ticket lifecycle `QUEUED -> MATCHED | CANCELLED | EXPIRED | FAILED`; idempotent create/cancel,
  session-bound member withdrawal, and readiness invalidation.
- `src/servers.js` – registration (lease/fencing), monotonic heartbeats, timeout -> `UNHEALTHY`, drain/stop.
  States: `REGISTERING -> READY -> ALLOCATED -> RESETTING -> READY`; any -> `DRAINING | UNHEALTHY | STOPPED`.
  `RESETTING` is a matchmaking-side state: a server is reused only after it reports a safe reset (reuse policy is an open decision).
- `src/allocations.js` – `RESERVED -> ADMISSION_PENDING -> ACTIVE`, terminal `EXPIRED | RELEASED | FAILED`; signed single-use admission grants.
  Losing a server before `ACTIVE` releases with `SERVER_UNAVAILABLE`; during `ACTIVE` releases with `RECONCILIATION_REQUIRED` (no fabricated outcome).
- `src/harness/mockGameServer.js` – test double for a raid server.
- `src/index.js` – default and opt-in transactional facades, `tick()` and `matchNext()`.

## Ports (injected)

| Port | Contract |
|---|---|
| `signer` | `sign(string) -> string`, `verify(string, sig) -> boolean`. Key custody is the caller's; `createHmacSigner(key)` is a test/local adapter. |
| `identity` | `validateParticipant({accountId, characterId, sessionId, partyId}) -> {ok, reason?, identityRevision?}`; `partyId` is explicitly `null` for solo. |
| `serverAuth` | `verify({serverId, credential}) -> boolean`; only synchronous literal `true` authorizes, including registration and subsequent calls. |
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

Heartbeat, allocation acceptance, admission validation, and confirmation require the server credential and current `leaseVersion`.
Admission validation also requires the server's current `allocationId` and checks it before consuming the grant. Grant issuance and
validation recheck the participant's identity revision. A consumed grant cannot be reissued; confirmation can still be retried.
First-time acceptance confirmation also rechecks the consumed grant expiry, current canonical
session, character/party binding and identity revision. A grant consumed before revocation,
session expiry, grant expiry or revision change cannot subsequently mark a participant accepted.
An already-recorded confirmation retry returns its existing decision; it is not a fresh admission.
Queue and allocation deadlines, and server liveness, are reconciled on relevant operations as well as `tick()`.
A matched participant cannot create another ticket until its allocation terminates; an expired allocation is reconciled on requeue.
Grant issuance must use the original queued session, not a replacement session ID. All identity
decisions require literal `ok: true`; unavailable/thrown identity checks deny access.

`withdrawReadiness` is a session-bound member operation: it revalidates the member's canonical
identity, requires the original queued session, and cancels a still-queued ticket deterministically.
It is idempotent by idempotency key and cannot withdraw a ticket after it has matched. Cancellation
keys also preserve idempotent leader cancellation; this service has no external identity or transport
authentication and must remain behind a trusted caller.

## Single-authority in-memory composition

`tests\service-journey` supplies `createSessionIdentity(...).validateParticipant` from
`services\identity`. This is a validation-only Identity instance: no Identity signer,
claim issuer/verifier or grant registry is constructed. Matchmaking's
`issueAdmissionGrant`, `validateAdmission`, and `confirmAdmission` remain the sole
grant/admission-state authority for that prototype. Their public APIs and existing callers
remain supported; the identity port additionally receives the authoritative queue party context
at queue, allocation, issue, consumption and first confirmation.

The trusted server must authenticate and bind the passed session to its real transport connection
before using these backend methods. A session ID is only a lookup reference, not a credential.
`MockGameServer` is a serialized test double and treats its caller as that trusted connection
resolver; no real transport authentication exists here. Requests lacking server authentication
fail closed. Do not expose these in-process APIs as unauthenticated client endpoints.
Tests do not establish distributed atomicity, live login, secure key custody or revocation
propagation guarantees. A consumed-but-unconfirmed grant that becomes invalid cannot be
automatically replaced or admitted; reconciliation/reauthentication policy remains unimplemented.

## Settlement assignment prerequisite

The trusted in-process `allocations.checkSettlementAssignment({ allocationId, serverId,
leaseVersion, accountId, characterId })` returns literal `true` only for an active allocation
whose current live server assignment and accepted roster contain those exact values. It
reconciles allocation expiration and server liveness before deciding. Missing, stale, fenced,
released, or mismatched assignments return `false`. It does **not** authenticate its arguments,
prove a process holds a lease, identify a raid or raid instance, or authorize settlement.
Do not expose it as a client endpoint or treat a caller-supplied lease as attested.

The shared coordinator's settlement path combines its lifecycle-created raid and
participant mappings, lease-scoped bearer credential and independently verified result
attestation with this check under the same SQLite transaction. The lifecycle authority,
trusted result verifier and secure process handoff must be supplied by the integrator.
This lookup alone is not atomic with a settlement write; it denies after release,
expiry, or fencing, so retry/reconciliation after a terminal raid still needs a defined
policy. This is not a production binding contract.
Registration authenticates a server ID and returns a numeric lease version; it does not
issue or securely deliver a process-specific lease credential. A shared server-ID credential
plus a caller-supplied lease number is not process attestation. Credential issuance and
revocation in the shared coordinator require the injected lifecycle authority and are
serialized with its settlement authorization and commit. The resulting bearer token
proves possession, not an OS process identity or a secure handoff.
The lifecycle authority must authenticate and authorize the participant-to-account
association; matchmaking only provides the admitted account/character. A raid-scoped
server credential cannot substitute for an independent per-participant finalization
attestation. The verifier must attest the full scoped snapshot as well as the result;
no real attestor or independent gameplay-provenance validation is supplied.

## Not covered

Party service/membership revisions, durable lease state, queue fairness/priority policy, backfill, reconnect grants, and real transports.
Server authentication relies on the injected verifier binding credentials to a server identity; test credentials are not production
authentication. Client/party and operator authorization must be enforced by trusted callers, as must credential protection.
All state is process-local and assumes serialized, non-reentrant calls: it is not a distributed atomicity guarantee. A `READY` reset
heartbeat is only a server assertion; delayed reset reports lack a reset-generation fence. Allocation release after an uncertain active
raid does not prove that the raid or participant stopped; reconciliation belongs to the raid lifecycle owner.

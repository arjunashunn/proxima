# Settlement service

Engine-independent raid-result settlement (ports and adapters). Zero external dependencies;
Node.js **26 or newer** (built-in `node:sqlite`); Node ESM; `node --test`.
Design basis: `docs/backend/PERSISTENCE_FOUNDATION.md` §3–4 and `BACKEND_ARCHITECTURE.md` §4.4. Not production-ready.

- **Ports:** store (transactional), clock, id generator, authenticator. In-memory and durable
  **local-development-only SQLite** adapters exist. No production database or cloud choice is made.
- **Only the settlement service writes inventory.** Dedicated servers submit immutable result proposals.
- **Idempotency:** same key + same payload returns the original receipt; same key + different payload, or a second
  key for the same raid instance and account, is rejected (`CONFLICTING_RESULT` / `DUPLICATE_RESULT`) and
  conflicting evidence is quarantined.
- **Fail closed:** unknown `schema_version` (supported: `1`), unauthenticated, untrusted, wrong-permission, or
  identity-mismatched submitters are rejected before any write other than an audit entry.
- **Reconciliation:** `reconcile()` returns a deterministic, sorted report with a digest, flagging unresolved
  states, missing/mismatched grants and items not backed by a committed settlement.
- **Audit:** append-only, hash-chained entries; credentials are never logged.

Credentials/principals are supplied by an Identity adapter (a static test authenticator is included); no secrets are stored here.

## Durable local-development store (not production)

From this package directory, supply a persistent local filename:

```js
import { randomUUID } from 'node:crypto';
import { createLocalSqliteStore, createSettlementService, systemClock } from './src/index.js';

const store = createLocalSqliteStore('settlement.local.db');
const service = createSettlementService({
  store,
  clock: systemClock,
  ids: { next: (prefix) => `${prefix}_${randomUUID()}` },
  authenticator, // Inject the Identity port; do not persist credentials.
  bindingAuthorizer, // Inject a trusted raid, server, and participant binding check.
});
// Submit through service.settleRaidResult(), not direct inventory writes.
// Reopen the same filename after restart; same-key retries retain the original receipt.
// On shutdown, after all work has completed:
store.close();
```

`createLocalSqliteStore(filename)` implements the existing synchronous store port using
Node's built-in `DatabaseSync`. It uses `BEGIN IMMEDIATE`, foreign keys (deferred for the
service's insert order), strict tables, uniqueness for settlement/key/participant/item
ownership, JSON constraints, and `synchronous=FULL`. Inventory, settlement, idempotency,
participant binding, quarantine and hash-chained audit writes commit together. Exceptions,
invalid final state, and constraint failures roll back everything. Nested/async callbacks
are unsupported; transaction views expire after the callback. `read()` returns a detached,
read-only consistent snapshot. `close()` is idempotent. The in-memory adapter is unchanged.

Open, read and transaction boundaries validate schema version/shape, SQLite integrity and
foreign keys, record fields, settlement/key/participant consistency, exact committed grants,
and audit sequence/hash chain plus required receipt/finalization evidence. Invalid/corrupt
state throws; it is never reset or automatically repaired. Unknown versions and existing
unrecognized databases are rejected. Finalized settlements are insert-only; reversal,
recovery and schema migration workflows are not implemented.

Limitations: synchronous blocking I/O and full-state scans suit small local fixtures, not
production scale. A one-second busy timeout may throw on contention; no retry queue exists.
Use restart-safe IDs (as above); resetting `sequentialIds()` can collide and roll back new
settlements. This validates stored consistency, not gameplay/identity policy or immutable
tamper evidence against a local attacker who can rewrite the database and hashes. No
encryption, backup/restore orchestration, crash/power-loss certification, production
concurrency validation, or durable raid-server outbox is provided. Store only synthetic
development data; keep database/journal files out of source control.

### Shared-transaction adapter prerequisite

`LOCAL_SETTLEMENT_SCHEMA` exports the local schema version and SQL statements.
`createLocalSqliteStore(filename, { shared })` can participate in a **trusted internal**
coordinator's SQLite transaction instead of opening or committing its own connection.
The coordinator must create and validate the complete shared schema, own the supplied
`database`, expose `version('settlement')`, register settlement's validator, serialize
writers with `BEGIN IMMEDIATE`, reject asynchronous callbacks and write-in-read nesting,
and roll back the entire outer transaction after any nested failure. It must keep all
connection access and transaction callbacks inside that boundary. The adapter does not
verify that an arbitrary coordinator satisfies those obligations; do not inject one from
an untrusted caller. Closing this adapter does not close the coordinator's connection.

`createLocalSharedRaidStore({ filename, config, busyTimeoutMs? })` provides an internal,
local-development coordinator owning one SQLite connection and both adapters. Its
`matchmaking` store can be passed to `createTransactionalMatchmaking`; its `settlement`
store can be passed to `createSettlementService`. Its synchronous `transaction(fn)`
serializes the adapters' nested operations, validates both stores and the complete
schema, and rolls back all writes on a nested failure. Use a new local file or an existing
shared version-3/4/5/6 file; standalone databases cannot be opened or migrated by this coordinator. Close it after all callers
finish. Blocking I/O, local filesystem locking, trusted in-process callers and the other
local-store limitations still apply. The coordinator and its raw stores are privileged
internal APIs, not authentication or authorization boundaries.

The coordinator includes a lifecycle binding registry, local bearer-credential issuer
and transaction-bound settlement entry point described below. External callback effects
cannot be rolled back. Independent store commits do not provide this authorization.

## Raid binding authorization

The legacy `bindingAuthorizer.authorize` receives the raid, raid instance, server, account,
and character IDs as its first argument. Its second argument is
`{ serverLeaseVersion }`: a positive safe integer from the authenticated principal's
`serverLeaseVersion`, or `null` when missing or invalid. A lease-aware authorizer
must reject `null`, compare the attested lease to the current assignment, and never
trust a lease supplied in the result. The authenticator must attest the lease of
the actual submitting process; the static authenticator is only a local test fixture.
Existing one-argument authorizers remain supported and do not automatically check leases.
Settlement proceeds only when it returns `{ allowed: true }`; denials and errors fail
closed. Server-ID authentication alone does not identify the submitting lease.
This legacy check is not atomic with
settlement. Tests can explicitly set
`allowUnboundLocalPrototype: true`; this bypass is audited and must not be used
for production.

Matchmaking offers a local `checkSettlementAssignment` prerequisite for an active
allocation, current lease and accepted account/character. It authenticates neither
the caller nor the lease and cannot be used alone as the binding authorizer. See the
matchmaking README for its lifecycle limitations.

### Local lifecycle mapping

The shared coordinator's version-6 schema has immutable `raid_binding`,
`raid_participant`, `raid_attestation` and `raid_snapshot_attestation` registries and a
`raid_credential` registry, each at version 1. Exact, valid version-3 through version-5 shared databases migrate
transactionally on open; existing state is retained and new registries start empty.
Old settlements and version-5 result-only evidence are **not** retroactively attested
for snapshot contents and cannot be replayed through the new entry point. Existing
inventory is preserved, not certified or reversed. Invalid
or locked databases fail without partial migration. Version-1, version-2 and unknown
shared schemas are rejected.
To enable creation, inject **both** `lifecycleAuthority` and trusted `matchmakingPorts`
when opening `createLocalSharedRaidStore`. Otherwise creation returns
`LIFECYCLE_AUTHORITY_ABSENT`. No credential or authority is supplied by default.

`lifecycleAuthority.authenticate(credential)` must synchronously authenticate the
lifecycle caller and return a principal with a valid `id`, or deny. Its synchronous
`authorize({ principal, action: 'raid.binding.create', phase, binding })` must return
literal `true`. It is called for `REQUEST` (the three requested IDs) before any
matchmaking reconciliation and for `ASSIGNMENT` (those IDs plus the derived `serverId`
and `leaseVersion`). Both checks are mandatory, including retries. The authority is
the trusted source creating the raid and instance IDs; its authentication, authorization,
credential custody and read-only callback behavior are the integrator's responsibility.
These callbacks run under the shared write transaction and must not perform asynchronous
or irreversible external effects. Exceptions and asynchronous results fail closed.

`raidBindings.create(credential, { raidId, raidInstanceId, allocationId })` derives
the server and lease from the actual active matchmaking assignment and rechecks it
after authorization. `matchmakingPorts` must be the same trusted ports and clock used
by the matchmaking authority. Each raid instance and allocation can occur only once;
conflicts are rejected and exact live retries are idempotent. Rows cannot be updated or
deleted; they retain the authenticated creator ID, not its credential. A released,
expired, unhealthy or fenced allocation cannot create a binding.
The returned binding is historical and is not automatically revoked on release.

`raidBindings.check(binding, { serverLeaseVersion })` is a synchronous read-only
mapping lookup, returning `{ allowed: true, allocationId }` only for matching raid,
instance, server and lease, otherwise `{ allowed: false }`. It does **not** authenticate
the submitter or check current assignment, participant, credential revocation or lease
possession. An authorizer must perform all those checks under the same coordinator
transaction. Direct coordinator/store APIs are trusted internal
APIs; SQLite constraints and hashes are not protection from a local database attacker.

`raidParticipants.create(lifecycleCredential, { raidInstanceId, participantId, accountId })`
requires lifecycle authentication and literal authorization for `raid.participant.bind`
in both `REQUEST` (the supplied IDs) and `ASSIGNMENT` (those IDs plus the derived
`raidId`, `allocationId`, `characterId`, `serverId` and `leaseVersion`). The character
is derived from the exact accepted matchmaking roster, never the caller; the live
assignment is checked again after authorization. The trusted lifecycle authority must
establish that the participant ID belongs to that account; this association is not
derivable from matchmaking. Within an instance each participant, account and character
can occur only once. Exact live retries are idempotent and conflicts are denied.
The immutable row records the authenticated creator. `raidParticipants.check` takes
`{ raidInstanceId, participantId }` and returns `{ allowed: true, accountId, characterId }`
or `{ allowed: false }`; this historical internal lookup does not authenticate or
check admission, credential validity or current lease.

### Local lease-scoped credential and settlement

With the same explicitly injected lifecycle authority and matchmaking ports,
`serverCredentials.issue(lifecycleCredential, { raidInstanceId, expiresAt })` requires
literal authorization for `raid.server_credential.issue` in both `REQUEST` and
`ASSIGNMENT` phases. It derives server, allocation and lease from the existing binding,
checks the active assignment twice, and requires an explicit future absolute expiry in
the trusted matchmaking clock's milliseconds. It creates a 256-bit random bearer secret,
persists only its SHA-256 hash, and atomically revokes the previous credential for that
instance. The committed response contains `{ credentialId, credential, expiresAt }`;
the bearer credential is returned only at issuance, never by a lookup. Issuance must
be an outermost transaction so an uncommitted secret is never returned.
`serverCredentials.revoke(lifecycleCredential, { credentialId })` requires equivalent
authorization for `raid.server_credential.revoke`; repeated revocation is idempotent.
Both methods fail closed when no authority is configured.

The coordinator's `settleRaidResult(serverCredential, result, idempotencyKey)` now
returns `ATTESTATION_REQUIRED`: a base proposal cannot prove a particular raid-core
result. The standalone `createSettlementService` API remains unchanged; its injected
authorizer or explicit unbound prototype bypass does **not** provide this result
attestation. Raw shared stores and standalone services are trusted internal APIs and
must not be exposed as an alternate submission path.

`settleRaidCoreResult(serverCredential, result, { snapshot, attestation })` is the
attested path. `snapshot` is mandatory: for extraction it is the scoped, versioned
snapshot; for `Killed` it must be explicit `null`, with a null result snapshot reference.
Unknown result, context and snapshot fields are rejected. The result's participant ID
is resolved through the lifecycle mapping, and account, character, raid and server are
derived internally. It requires both an independent trusted result attestation and
the bearer credential; the bearer alone is not result proof. It rechecks the
attestation, participant mapping, credential, lease and admission before and after
the settlement mutation in the same shared SQLite transaction. A released or fenced
assignment or expired, rotated or revoked credential also denies receipt replay.
It retains `raid_core` metadata and uses the result's idempotency key. It requires an
outermost transaction and returns a receipt only after commit. A revalidation failure
after mutation may throw a rollback-only error rather than return a denial receipt.
Never treat a thrown error as a successful settlement. There is no durable server outbox.

Inject `resultAttestor: { verify(evidence) }` into `createLocalSharedRaidStore`; no
verifier or authoritative source is supplied. Without it, raid-core submissions return
`ATTESTOR_ABSENT`; missing evidence returns `ATTESTATION_REQUIRED`. Verification must be
synchronous, read-only and independently authenticate an authoritative finalization source,
including its authorization for the **specific raid, participant and terminal outcome**.
It must validate the proof cryptographically and derive—not echo from the request—literal
`{ verified: true, sourceId, evidenceId, resultDigest, raidInstanceId, participantId, outcome, snapshotDigest, snapshotVersion }`.
`sourceId` and `evidenceId` are validated IDs; the source must ensure evidence IDs are
never reused for different finalizations within that source. The verifier must reject
ambiguous or duplicate evidence and claims; only the exact returned claim fields above
are accepted. Arrays of evidence and extra submission fields are rejected. Any missing, incorrect,
throwing or asynchronous verification denies. Never use a verifier that trusts caller
claims, the raid-scoped bearer, or a test key as a production authority.

`raidCoreResultDigest(result)` exports the exact contract: SHA-256, lowercase hex, of
UTF-8 canonical JSON for the complete nine-field raid-core v1 result, sorted by key,
with JavaScript `JSON.stringify` primitive encoding and no whitespace. The digest includes
`raidInstanceId`, `participantId`, `outcome`, `idempotencyKey`, reason, snapshot reference,
sequence and versions. `raidCoreSnapshotDigest(snapshot)` applies the same recursive
key-sorted JSON encoding and SHA-256 to the **entire** snapshot, including every item,
quantity, provenance field and array order. An extracted snapshot has exactly
`{ schemaVersion: 1, snapshotVersion: 1, reference, raidInstanceId, participantId,
finalizedSequence, items }`, with scope and reference matching the result. It must
contain plain canonical JSON: no accessors, symbols, sparse arrays, cycles, non-finite
numbers, negative zero, unsafe integers or nesting deeper than 64. Item shape and
uniqueness are also validated by the bridge. For `Killed`, the snapshot digest is the
hash of UTF-8 `null`, and the verified `snapshotVersion` must be `null`.
The trusted source must attest both exact digests and scope. Evidence and full snapshots
are not persisted or logged. Immutable `(sourceId, evidenceId)` records bind both digests,
snapshot version, scope and settlement in the same transaction as settlement; an exact retry with
the same verified evidence may replay, but evidence reuse for a different result or snapshot is denied.
A different evidence ID cannot retroactively attach to an existing receipt.

The verifier is a trusted in-process port, not something the coordinator can validate.
Its verification keys and authorization policy must remain immutable for the operation
and across compatible restarts, or be fenced by the same transaction. The coordinator
does not serialize external key rotation, revocation services or verifier-side state;
do not use an independently mutable external policy and claim transactional revocation.
Verifier callbacks must not have irreversible effects.

These are local-development primitives, **not production authentication**: possession
of a bearer token does not prove an OS process identity. No launcher implementation,
secure credential handoff, network transport, key custody, hostile-database protection,
or distributed revocation guarantee is supplied. The injected lifecycle authority must
actually authenticate and authorize callers and protect issuance; its own state is not
made transactional by this coordinator. Callers must protect returned credentials in
memory and transit and never put them in result fields or logs. Keep the database and
process restricted. Releasing a raid before its result is submitted prevents settlement;
terminal-result reconciliation and recovery policy remain open. A real authoritative
per-participant attestor, trusted verifier configuration and secure evidence transport
must be supplied by the integrator. The code only verifies what that trusted source
attests; it does not itself establish that the source's gameplay or loot provenance is true.

The legacy authorizer callback runs **before** the settlement store transaction.
Even an authorizer that correctly checks matchmaking can therefore approve just
before an allocation is released, a lease is fenced, or a credential is revoked,
and settlement can still commit afterward. The standalone local SQLite stores do
not share a transaction or a lock spanning authorization and settlement. Do not
wire the legacy authorizer to this lookup and claim an atomic check. The default without
an authorizer remains denied; the explicit unbound prototype bypass does not provide
this guarantee.

The alternative `transactionBindingAuthorizer.authorize(binding, context)` is a
trusted **synchronous, read-only** port invoked inside `store.transaction` before
settlement and again immediately before the transaction returns, including replays.
`binding` contains the same five IDs; `context` contains `serverLeaseVersion` and
`serverCredentialId`, both sourced only from the authenticated principal. Missing or
malformed values deny. The authorizer must revalidate credential identity, lease,
revocation, lifecycle mapping and the accepted participant against the **same**
transactional authority; settlement cannot verify that an injected implementation
does so. When revalidation fails after writes, the transaction rolls back and the
service records a rejection separately. A failure inside an enclosing transaction may
instead propagate and make that outer transaction rollback-only. Deadline validity is
evaluated at each check, not guaranteed beyond it.

Configure only one authorizer. The authenticator is a synchronous precheck; throwing or
asynchronous authenticators fail closed. Asynchronous or throwing authorizers also fail
closed. The result is copied before validation so later caller mutations cannot redirect
settlement. The shared coordinator supplies its own transaction-bound implementation
only when the explicitly configured authority and matchmaking ports are present. Test
credentials and authority adapters are synthetic; the standalone default remains denied.

Run all settlement tests from the repository root:

```powershell
node --test services\settlement\test\*.test.js
```

## Provisional raid-core bridge

The standalone `raidCoreResultToSettlement(result, context)` translates the numeric-version `buildRaidResult`
output to the existing settlement v1 proposal; pass its `idempotency_key` to
`settleRaidResult(credential, proposal, proposal.idempotency_key)`. This does not bypass
settlement authentication, server identity checks, or idempotency. The caller supplies
`raidId`, `participantId`, `accountId`, `characterId`, and `serverId` in `context`; the
participant must match the result. These bindings must come from trusted allocation/identity
data, not the client. The shared coordinator's `settleRaidCoreResult` instead derives
these fields through its lifecycle mappings as described above.

For `Extracted`, `context.snapshot` must be a frozen, trusted snapshot with `reference`,
`raidInstanceId`, `participantId`, `finalizedSequence`, and `items` (raid-core inventory
items). Its reference and scope must match the result. An empty snapshot is explicit, not
an absent snapshot. The bridge checks bindings and projects item IDs, definitions and
quantities; it cannot resolve the reference, prove snapshot origin/ownership, or validate
inventory policy. Snapshot provenance beyond the raid ID is not included in the standalone
proposal projection or its digest; the shared coordinator separately binds the entire snapshot.
The caller must retain and reuse the exact result, identity bindings, and snapshot
on retry. The settlement stores source result metadata as `raid_core` and includes it and
the projected items in the idempotency digest.

The only mappings are `Extracted` → `EXTRACTED` and, **provisionally**, `Killed` → `DIED`
with no grants; killed results must not supply a snapshot. All other outcomes fail closed:
their loss/recovery policies are undecided. This bridge does not define approved death loss
policy, production persistence, item-definition/capacity validation, or a transport. Both
storage adapters and this translation are not production-ready.

# Hideout progression rules

This package is an engine-independent ES-module hideout rules kernel for
advancing a facility between declared stages. Alongside deterministic rules, it
includes a local-durable authenticated bridge for currency-priced hideout
upgrades. It implements a narrow subset of the
[Hideout Foundation](../../docs/design/HIDEOUT_FOUNDATION.md), which remains a
proposal. The SQLite bridge uses real persistence and the existing Economy
service API, but is local-development infrastructure, not production storage,
a client integration, or evidence that the hideout feature or game is beta-ready.

The package intentionally provides no facility catalog or authored prices,
numeric balance rules, timed work, recovery effects, Inventory item mutations,
kit allocation, quest/faction calculation, shared ownership policy, or world
canon. Definitions provide explicit stages and external prerequisites without
inventing those decisions. An operator-supplied economy charge resolver is
required at runtime; the package contains no currency, price, or economy policy
defaults.

## Architecture and ownership

- **Definition validation** pins a hideout state to a versioned definition,
  bounds all caller-configured collections, rejects unknown references and
  progression cycles/unreachable facility prerequisites, and requires
  transaction participant ownership to include `hideout`.
- **Progression preparation** evaluates authenticated-owner context, version
  preconditions, facility-stage prerequisites, and externally verified grant
  and commitment references. It creates an immutable plan or a stable rejection
  receipt; it does not change state.
- **Upgrade availability** lists each defined transition against authorized
  hideout, definition, and dependency-evidence snapshots, including missing
  facility stages, grants, and commitments. It is an explanation for discovery
  only: the action must still be prepared and revalidated against current
  versions before an authoritative transaction.
- **Transaction proposal** re-evaluates the plan against current inputs and
  requires the exact participant receipt set named by the upgrade. It returns
  a candidate next state and receipt; it performs no I/O and cannot prove that
  a transaction committed.
- **Currency bridge** persists an upgrade intent before calling the
  authenticated Economy service API. It debits through Economy's durable
  idempotent operation, then atomically persists the new hideout state and
  receipt in its own local SQLite store. A pending operation retries the same
  Economy key after an uncertain result; it never charges again under a new
  key.
- **Host-owned boundaries** remain responsible for identity, source evidence,
  production persistence and transaction isolation, inventory/crafting/
  quest/faction writes, audit, network delivery, telemetry, and recovery.

The rules accept authorization and dependency evidence as trusted projections
from their owners. They validate shape, scope, version, and referenced IDs but
cannot authenticate a caller, prove a grant, validate inventory ownership, or
verify that a receipt came from a real participant.

## API

```js
import {
  createHideoutState,
  validateHideoutDefinition,
  listFacilityUpgradeOptions,
  prepareFacilityProgression,
  applyFacilityProgression,
  createLocalSqliteStore,
  createHideoutCurrencyBridge,
} from './src/index.js';
```

The caller supplies `limits` to every operation. They are operational input
bounds, not gameplay tuning. A definition contains versioned facilities and
directed stage transitions. Each transition lists exact facility-stage
prerequisites, grant references, commitment references, and the complete set
of transaction participants (including `hideout`).

`listFacilityUpgradeOptions({ state, definition, authority,
dependencyEvidence, limits })` returns a `Snapshot` only when the supplied
authorization permits managing the matching hideout. The snapshot reports the
hideout state revision, definition revision, authorization version, and
evidence version alongside every transition's current stage, status, and
unmet prerequisites. It does not reserve resources, issue grants, or authorize
an upgrade. Evidence and authorization may change immediately after the query;
callers must submit the returned version context to the normal progression
operation, which rechecks authority, state, definition, and evidence before
preparing a transaction. Non-managing or out-of-scope contexts receive
`Rejected/Unauthorized` without upgrade details. The method is a pure rules
query, not an authenticated API or durable availability service.

## Currency upgrade bridge

`createLocalSqliteStore(filename)` persists hideout state, idempotent operation
records, and append-only hash-linked operation events using SQLite WAL and
`synchronous=FULL`. Use a persistent filename; `:memory:` and SQLite URI
databases are refused. `createInitialState(state)` is a trusted provisioning
operation on the store object and must never be exposed to a player or client.
This store is for local development and recovery testing, not a certified
production datastore.

`createHideoutCurrencyBridge(...)` requires all of these host-owned ports:
authenticated player and reconciliation principals, a hideout authorizer,
the existing `EconomyService.apply` API with a private Economy service
credential and expected principal ID, versioned definition/evidence
resolvers, a server-side economy charge resolver, configured limits, and a
clock. There are no in-memory or permissive fallbacks. Player requests contain
only schema version, hideout/upgrade IDs, expected hideout revision, and an
idempotency key; they cannot choose an account, price, currency, policy, amount,
grant, or commitment. The charge resolver must return an approved fixed
currency/policy/revision/amount tuple, and Economy's authorizer must independently
bind the debit to the persisted pending Hideout operation and exact account and
charge. Never expose the Economy credential to clients.

For now the bridge executes only definitions whose transaction participants
are exactly `hideout` and `economy`, and whose upgrade has no external grant or
commitment prerequisites. It returns `Unavailable` without claiming the key
for upgrades requiring Inventory, Quest/Faction evidence, other participants,
or a missing charge policy. In particular, it does not consume, debit, or
credit Inventory items. Keep those upgrades disabled until their owners provide
an authenticated participant transaction and recovery contract.

The bridge is a durable cross-service saga, **not one atomic Economy/Hideout
database transaction**. It records `Pending` before calling Economy. A durable
Economy debit followed by a lost acknowledgement is recovered by retrying the
same exact Economy request; the hideout revision and final receipt are then
committed together in the Hideout store. Durable Economy rejections are also
recorded and replayed. An uncertain Economy result, local write failure after
the debit, unavailable authority, or mismatched receipt remains `Pending` and
blocks a second upgrade for that hideout until reconciliation. The trusted
reconciliation principal can page through pending work and retry it. There is
no automatic compensation or claim of progress if the Hideout datastore is
permanently lost; operators must preserve both databases and reconcile before
re-enabling the operation.

The existing Economy local SQLite adapter is itself local-development-only.
This bridge therefore proves authenticated API composition, durable local
idempotency, restart recovery, and no duplicate currency debit in offline
tests; it does not establish production-grade multi-instance storage,
cross-database atomicity, remote service identity, UI integration, or
end-to-end game readiness.

`prepareFacilityProgression` requires a durable operation lookup result:
`prior: null` means the persistence owner found no operation for the
idempotency key; otherwise it is a `Pending`, `Committed`, or `Rejected`
operation record. Authentication is checked before replay. Same-key/same-
payload completed outcomes replay, different payloads conflict, and pending
operations remain `OutcomeUncertain`; none are silently retried as new work.
First-seen rejections return a receipt for the host to persist as the replay
record. Rejections do not advance hideout state.

For `Prepared`, the host opens its authoritative transaction, locks or
version-checks the hideout and every named participant, applies participant
mutations, calls `applyFacilityProgression`, and atomically writes the returned
`nextState`, receipt, and participant changes. If commit fails, it discards the
candidate and retries/reconciles from persisted state. The participant
manifest is validated structurally only: **the caller must guarantee atomic
commit, durable unique idempotency, and crash recovery**. Persisting the
returned state without the matching participant changes is incorrect.

Use the exact action payload and evidence reference IDs for retry. Keep
definitions and evidence owner/version current at the transaction boundary.
Unknown schemas, malformed input, unsupported definitions, and invalid stored
receipts fail closed rather than producing progression.

## Validation

Requires Node.js 26 or newer. From this directory:

```powershell
npm test
```

The focused unit tests cover bounded/schema validation, immutable state,
cyclic and unknown definitions, authorization, availability explanations,
dependency evidence, prerequisites, stale versions, same-key
replay/conflict/pending behavior, transaction participant matching, and plan
tampering. Those rules tests do not prove production cross-process durability,
multi-instance concurrency safety, or network API integration.
The currency-bridge tests additionally compose the bridge with the real
local-SQLite Economy service, then exercise authenticated debit, durable
replay, insufficient-funds rejection, participant gating, and recovery after
the Economy debit commits but its acknowledgement is lost. Test policy values
and credentials are fixtures only. These offline tests do not certify
production-grade storage, remote service authentication, or multi-instance
operations.

Run the reproducible local microbenchmark with an explicit iteration count:

```powershell
npm run benchmark -- 10000
```

It measures pure preparation throughput only. No target performance budget is
approved, and this result is not a production load or latency test.

## Telemetry contract

This pure package emits no telemetry. The authoritative host should emit the
Hideout Foundation's server-originated action requested/completed/rejected,
facility changed, and reconciliation event families, correlated with
hideout/authorization scope, action and state versions, idempotency key,
dependency references, and stable reason code. It must apply privacy and
cardinality controls and must not copy private inventory payloads into
telemetry. Event delivery, metrics, retention, alerting, and dashboards are
not implemented here.

## Review and refactoring notes

- No client-supplied state is authority; this kernel is only safe behind a
  server boundary that supplies trusted authorization/evidence and serializes
  writes.
- `applyFacilityProgression` returns a **candidate**, not a durable commit.
  Atomic persistence and transaction guarantees remain external and unproven.
- Required external references are opaque; their owners must resolve them and
  prevent stale/revoked evidence from being used at commit.
- The package does not implement authorization revocation during a transaction,
  retries after ambiguous commit, state migrations, cross-facility dependency
  deadlock detection, receipt retention, or multi-actor concurrency.
- Keep adapters and cross-system coordination outside this rules package.
  Add them only after the Identity, Inventory, Crafting, Quest, Faction, and
  Persistence contracts are approved.

## Integration and beta gates still open

The Hideout Foundation acceptance prerequisites are not all established by
this library. Remaining hideout gates include:

1. Stable first-raid result and Inventory contracts, with approved Hideout,
   Crafting, Medical, Quest, Faction, Identity, and Persistence ownership
   boundaries.
2. Approved personal/shared ownership, facility content, progression costs,
   work timing, recovery effects, capacity, and authorization policy.
3. A real durable store with unique idempotency, optimistic/serializable
   concurrency control, transactionally persisted state and receipts,
   reconnect restoration, migrations, crash recovery, and reconciliation.
4. Server authentication/authorization and trusted grant/commitment adapters;
   coordinated Inventory/Crafting/Quest/Faction participant transactions.
5. Client/server API and UI integration, raid/settlement interaction, plus
   runnable integration, reconnect, multiplayer, race, and regression tests.
6. Server telemetry, privacy review, performance budgets and profiling,
   production load tests, static analysis, and independent security/exploit
   review.

The repository's beta criteria also require substantial systems outside this
package (including complete beginning/mid/end play, maps and bosses, economy
and marketplace, insurance, dedicated servers, matchmaking/social/voice, AI,
dynamic events, persistence, crash reporting, accessibility, localization,
controller support, and a 100-hour progression path). These are not delivered
or certified by a hideout rules kernel. The feature and game remain **not
beta-ready** until all applicable gates are implemented and evidenced.

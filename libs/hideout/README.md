# Hideout progression rules

This package is an engine-independent, deterministic ES-module rules kernel
for one bounded hideout progression operation: advancing a facility from one
declared stage to another. It implements a narrow subset of the
[Hideout Foundation](../../docs/design/HIDEOUT_FOUNDATION.md), which remains a
proposal. This is executable domain code, not a mock service, storage adapter,
client integration, or claim that the hideout feature or game is beta-ready.

The package intentionally implements no facility catalog, costs, numeric
balance, timed work, recovery, storage, inventory mutations, kit allocation,
quest/faction calculation, shared ownership policy, or world canon. Definitions
provide explicit stages and external prerequisites without inventing those
decisions.

## Architecture and ownership

- **Definition validation** pins a hideout state to a versioned definition,
  bounds all caller-configured collections, rejects unknown references and
  progression cycles/unreachable facility prerequisites, and requires
  transaction participant ownership to include `hideout`.
- **Progression preparation** evaluates authenticated-owner context, version
  preconditions, facility-stage prerequisites, and externally verified grant
  and commitment references. It creates an immutable plan or a stable rejection
  receipt; it does not change state.
- **Transaction proposal** re-evaluates the plan against current inputs and
  requires the exact participant receipt set named by the upgrade. It returns
  a candidate next state and receipt; it performs no I/O and cannot prove that
  a transaction committed.
- **Host-owned boundaries** remain responsible for identity, source evidence,
  persistence, transaction isolation, inventory/crafting/quest/faction writes,
  audit, network delivery, telemetry, and recovery.

The rules accept authorization and dependency evidence as trusted projections
from their owners. They validate shape, scope, version, and referenced IDs but
cannot authenticate a caller, prove a grant, validate inventory ownership, or
verify that a receipt came from a real participant.

## API

```js
import {
  createHideoutState,
  validateHideoutDefinition,
  prepareFacilityProgression,
  applyFacilityProgression,
} from './src/index.js';
```

The caller supplies `limits` to every operation. They are operational input
bounds, not gameplay tuning. A definition contains versioned facilities and
directed stage transitions. Each transition lists exact facility-stage
prerequisites, grant references, commitment references, and the complete set
of transaction participants (including `hideout`).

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
cyclic and unknown definitions, authorization, dependency evidence,
prerequisites, stale versions, same-key replay/conflict/pending behavior,
transaction participant matching, and plan tampering. They do not prove
cross-process durability, concurrency safety, or service integration.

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

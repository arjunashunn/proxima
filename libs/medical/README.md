# Proxima Medical Domain

This package is an engine-independent, deterministic medical state-transition
component. It owns medical injury records, treatment eligibility decisions,
treatment progress/completion/interruption, and medical result records. It
does **not** own Combat health/damage/elimination, Raid participant/outcome
state, Inventory ownership/consumption, authentication, persistence, network
RPCs, UI, or Unreal Engine integration.

The Medical Foundation explicitly defers medical gameplay and revival from the
first playable raid. This library supplies a versioned domain boundary for
future approved integrations; it does not change that scope decision. It ships
no injury catalog, treatment definition, classifier, timing, item cost,
recovery effect beyond the explicitly configured `ResolveInjury` transition,
or production defaults. Numeric values in tests and the benchmark are fixtures
only.

## Run focused validation

Requires Node.js 26 or newer:

```powershell
node --test
node ./bench/medical.bench.js
```

The benchmark is a local microbenchmark of one in-memory transition. It is not
a server workload profile, performance budget, or acceptance result.

## Domain API

`createMedicalState({ raidInstanceId, participantId, schemaVersion })` creates
an immutable, raid-scoped empty record. Schema version 1 is the only supported
version. There is intentionally no implicit content or tuning.

Active operations receive a server-built authority context:

```js
{
  serverAuthorized: true,
  raidInstanceId,
  participantId,
  raidStatus: 'Active',
  participantStatus: 'InRaid',
  combatStatus: 'Active',
  serverSequence
}
```

The boolean is a caller contract, **not an authentication mechanism**. Only a
trusted dedicated-server adapter may call the component with this context; a
client-supplied object is not authoritative. `serverSequence` must come from
the server's shared, monotonic raid event sequencer, not from a client clock or
client sequence. State mutations also require the current `expectedRevision`.
Calls return `{ state, result }`; accepted state is a new deeply frozen value.
The host must serialize state writes. The component is not a lock, database, or
distributed transaction coordinator.

### Combat-to-medical

`recordCombatResult(state, request, context, config)` accepts only a successful,
nonlethal, version-1 Combat result targeting this participant. The upstream
Combat result must contain a server-assigned positive sequence; the current
`raid-core` combat result permits `sequence: null`, so an adapter must not
forward such a result as authoritative medical evidence.

`config.injuryDefinitions` and `config.policies.classifyCombatResult` are
required. The classifier returns one approved definition ID or `null`; it
must be a deterministic, versioned server policy. The catalog entry must
provide `definitionId`, `version`, and a `presentationKey`. The package does
not diagnose from damage, hit region, client claims, or health thresholds.
Each Combat transaction is consumed at most once, including events classified
as producing no injury. Injury IDs are stable hashes of raid, participant,
Combat transaction, and classifier result.

### Treatment

`startTreatment` and `completeTreatment` require a versioned treatment catalog
entry with all of these fields:

- `treatmentId`, `version`, and `durationMs` (non-negative integer);
- a non-empty `eligibleInjuryDefinitionIds` list;
- `completionEffect: 'ResolveInjury'`; and
- an explicit `resourceMode`: `InventoryReservation` or `NoInventory`.

No values or definitions are supplied by this package. The treatment duration
uses the authoritative server time unit of milliseconds; callers must pass
server time, never elapsed client time. The configured start/completion policy
callbacks must be deterministic and read-only.

For `InventoryReservation`, the server adapter must verify the reservation at
start and the matching committed Inventory receipt at completion. The receipts
are opaque, serializable values here: their schema, signature/ownership
verification, reservation semantics, idempotency binding, and commit protocol
are deliberately not invented. For `NoInventory`, the injected policy must
explicitly authorize that definition; omitting an inventory requirement does
not silently make a treatment free.

`interruptTreatment` marks an in-progress action interrupted and leaves its
injury unchanged. `finalizeMedicalState` records one authoritative terminal
Raid participant outcome and interrupts in-progress treatments. Neither
operation releases/refunds a reservation or changes the Raid/Combat state.
The adapter must reconcile any outstanding Inventory reservation using the
same operation identity and approved cross-system policy.

`getMedicalView` returns a limited presentation projection without Combat
health, Combat transaction references, operation ledger, Inventory receipts,
or private policy details. It is not a networking/privacy filter; the
replication adapter must still enforce approved visibility and ownership.

## Authority, ownership, and transaction boundaries

| Boundary | Medical package responsibility | Required external owner |
|---|---|---|
| Combat evidence | Validate accepted nonlethal result shape, target, schema, sequence, and deduplicate transaction | Combat server produces and orders the event |
| Injury definition | Store approved stable definition/version reference | Medical/content owners approve catalog and classification |
| Treatment rules | Validate explicit definition, time, eligibility policies, and state transition | Medical/content owners approve effect, costs, interruption, recovery |
| Item resources | Require injected reservation/commit verification when configured | Inventory owns item state and its idempotent transaction |
| Raid terminal | Freeze Medical against further active work; interrupt active actions | Raid/Combat own terminal ordering, outcomes, and elimination |
| Identity and authority | Check the supplied context shape and binding | Dedicated server authenticates and constructs trusted context |
| State durability | Return immutable state with revision and operation receipts | Persistence/store supplies atomic writes, concurrency control, backup, replay |
| Client presentation | Return stable reason codes and presentation keys | Network/UI owners authorize, localize, replicate, and render |
| Telemetry | Return server-originated transition/rejection event envelopes | Telemetry adapter emits, retains, traces, and monitors them |

This is not a cross-system atomic transaction. Inventory may commit while a
medical write fails, or a reservation may remain after an interruption or
raid terminal. Before production use, owners must provide a durable shared
idempotency/coordinator or a tested outbox/saga with reconciliation and
compensation. A caller must not treat a returned Medical state as proof that an
Inventory transaction or persistence write committed.

Operation receipts and the in-memory operation ledger make retries of the same
input deterministic in a single serialized state history. They do not provide
durable idempotency across process restarts, concurrent workers, rollback, or
split-brain servers. Rejections are returned as event envelopes but are not
stored in the operation ledger. The adapter owns bounded request sizes, rate
limits, log privacy, durable retention, and replay protection.

## Explicit integration prerequisites and gaps

The repository does not yet expose the integration contracts required to call
this package as a playable, authoritative feature:

1. **Server authority adapter:** authenticate participant/raid membership,
   validate current Combat/Raid state, create trusted contexts, and assign one
   global monotonic sequence shared with Combat and Raid. `serverAuthorized`
   alone proves nothing.
2. **Combat event producer:** provide versioned, server-originated, accepted
   nonlethal events with non-null sequence and exactly-once source identity.
   Current `libs/raid-core/src/combat.js` returns a local immutable transaction
   result; it has no Medical event publisher, and its request sequence is
   optional.
3. **Ordering/terminal integration:** define the shared ordering for a lethal
   hit, extraction, treatment completion, and terminal Raid result. Invoke
   `finalizeMedicalState` only after the authoritative owner resolves the
   outcome. Medical never revives or delays `Eliminated`, or changes Raid
   extraction eligibility/results.
4. **Approved content/policy:** provide versioned injury definitions,
   classifier, treatment definitions, readable localized text, eligibility,
   interruption causes, recovery semantics, and approved resource modes.
   None are included or implied here.
5. **Inventory protocol:** publish a receipt contract and a reservation /
   commit / release mechanism bound to the same participant, raid, treatment,
   and idempotency key. Define crash reconciliation, release/refund behavior,
   duplicate/out-of-order receipt handling, and atomicity or compensation.
6. **Persistence and concurrency:** choose raid-local versus durable state,
   schema evolution, commit serialization, reconnect reconciliation, rollback
   policy, and operation-log retention. This package has no persistence.
7. **Networking and presentation:** add request transport, rate controls,
   visibility/consent policy, client feedback, localization, and integration
   tests. No Unreal Engine classes, RPCs, assets, UI, or replication are
   fabricated here.
8. **Operational evidence:** connect event envelopes to server telemetry,
   tracing, alerts, privacy/retention rules, performance and load budgets, and
   independent exploit/security review.

## Readiness statement

This package is an engine-independent domain implementation with focused unit
tests and a fixture benchmark. It is **not beta-ready** and is not evidence of
multiplayer, integration, durability, exploit, security, performance-budget,
or production acceptance. The first playable raid remains explicitly medical-
free under `docs/design/MEDICAL_FOUNDATION.md`. The repository's broader beta
criteria and required architecture/ownership matrices are not satisfied by
this package.

## Review and refactoring notes

- The tests cover deterministic replay/conflict handling, schema and payload
  validation, Combat authority/terminal cases, treatment eligibility and
  resource receipts, interruption, terminal ordering, and the presentation
  projection. They do not substitute for integration, multiplayer, or abuse
  testing.
- The package returns immutable state and event envelopes but has no telemetry
  sink. Telemetry ownership must consume these events and define retention,
  dashboards, alerting, and privacy controls before acceptance.
- Pure state/catalog validation, Combat ingestion, state projection, treatment
  start, and treatment resolution are split into focused modules to keep
  domain ownership explicit. No persistence/network/UE adapter was added.
- Independent security/exploit review, static-analysis gate, concurrency and
  load tests, profiling on approved dedicated-server hardware, and an
  integration review remain outstanding. No release or beta readiness claim
  is made.

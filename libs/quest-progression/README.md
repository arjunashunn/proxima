# Proxima Quest Progression

Engine-independent ES module implementing deterministic, authoritative quest
domain transitions. It follows the package conventions of `@proxima/raid-core`
and has no runtime dependencies.

Run focused tests and the local microbenchmark from this directory:

```powershell
npm test
npm run benchmark
```

Requires Node.js 26 or newer.

## Architecture and interfaces

- `src/catalog.js` validates a versioned finite project/goal catalog, bounded
  objective counts, outcome alternatives, references and prerequisite DAGs.
- `src/progression.js` exposes immutable progress transitions and player-facing
  progress views. Every accepted mutation returns a revisioned state and an
  idempotent receipt.
- `src/common.js` contains schema, identity, immutability and idempotency
  primitives.

Public entry points are exported from `src/index.js`:

- `createQuestCatalog({ schemaVersion, projects, goals })`
- `createQuestProgressState({ subjectId, scopeId, schemaVersion })`
- `getQuestProgressView(state, catalog)`
- `acceptQuestGoal(state, request, catalog, policy)`
- `abandonQuestGoal(state, request, catalog, policy)`
- `recordQuestEvidence(state, request, catalog, policy)`
- `applyQuestRaidResult(state, request, catalog, policy)`
- `resolveQuestReconciliation(state, request, catalog, policy)`
- `applyQuestEntitlementReceipt(state, request, catalog, policy)`

Project definitions provide stable IDs and versions, prerequisite projects,
and finite required-goal groups. Goal definitions provide a stable ID/version,
project and goal prerequisites, bounded objectives, alternative completion
groups, and optional owning-service entitlement references. Each objective
declares allowed server event types, an authored positive count, a source
uniqueness key, and either `immediate` or `extract` persistence.
Committed and pending counts cannot exceed each objective's authored count;
alternative groups accept one qualifying outcome per group.
Cross-goal reuse of a server event is rejected unless both objective
definitions explicitly name the same `evidenceSharingGroup`.

The policy dependency must implement `authorize`, `verifyServerEvidence`,
`verifyRaidResult`, `verifyEntitlementReceipt`, and
`verifyReconciliationDecision` for the corresponding operations. A verifier
must bind trusted server/service provenance, subject, scope, raid membership,
ordering, reconciliation authority and receipt ownership; returning `true` is
a trust boundary, not something this library can establish. Requests require
stable idempotency keys. Reusing a key with a different payload is rejected.
Exact retries return the original frozen receipt. The ledger retains a SHA-256
payload fingerprint and receipt, not the request payload or authorization
context.

Immediate evidence commits once after injected authorization and verification.
Extraction-gated evidence remains provisional until a matching verified raid
result with outcome `Extracted`; other terminal outcomes remain in explicit
reconciliation state and never grant progress. Abandonment stops evaluation,
preserves committed progress, and moves unresolved provisional evidence to
reconciliation. Completion creates pending entitlement intents only; a
separately verified owner receipt is required to mark one delivered. Neither
quests nor their callers should infer a reward grant from completion alone.
Each intent explicitly binds its `goalId` and `completionId` alongside its
stable `entitlementId`, owner reference, and idempotency key. A fulfillment
relay can route and retry a grant without decoding identifiers or guessing
which completed goal owns it. The owning reward service must return a receipt
bound to those same values, plus the authenticated subject and scope; the
progression authority verifies that receipt before marking delivery.
Pending evidence can only be resolved through an explicitly authorized
reconciliation decision naming its owner-issued decision ID, disposition
(`commit` or `discard`), and exact source event IDs. Committing requires the
original acceptance to remain active at the pinned definition version.
Resolved source keys remain deduplicated.

## Authority, persistence, and ownership boundaries

This package is pure in-memory domain logic. It does not authenticate users,
verify server signatures, receive network traffic, run transactions, persist
records, retry a durable outbox, migrate content, emit telemetry, grant rewards,
or claim production integration. The caller must pass the authorized subject
and scope from Identity and Accounts, verified events/results from the
authoritative Raid service, and verified entitlement receipts from the owning
reward service. Client-supplied evidence must never be treated as verified.

For production, Persistence/Backend must serialize each returned transition
with a compare-and-set on the prior `revision`, and atomically store the new
progress, idempotency receipt, applied raid-result record, and any returned
entitlement intents in a durable outbox (or an explicitly approved equivalent).
Concurrent conflicts must reload and re-evaluate; do not blindly overwrite.
Delivery is at-least-once and the reward owner must deduplicate by each intent's
stable idempotency key. No such adapter or durable guarantee exists here.

Active goals pin their accepted definition version. If the caller no longer has
that exact definition, evidence fails closed; content migrations, account
merges/deletion, sharing policies, and unresolved raid-outcome resolution
remain owner decisions. The rules here intentionally do not set reward values,
power progression, faction standing, time limits, active-goal limits, or
balance targets.

## Telemetry and review notes

Telemetry is deliberately not emitted by this deterministic library. The
integrating service should produce privacy-reviewed, versioned events for
exposure, acceptance/denial, abandonment, valid/rejected evidence,
provisional-to-committed changes, completion, entitlement delivery, and
reconciliation. Keep identifiers pseudonymous and payloads minimized; do not
send hidden narrative content or raw personal data by default. Delivery,
retention, sampling, alerting and metric budgets need Telemetry, Security and
Privacy approval.

Review notes: callers must enforce verifier and transaction contracts before
shipping; business behavior is not a beta-ready integrated feature until
cross-service multiplayer, recovery, load, exploit, telemetry, UI and
accessibility gates pass. No content catalog or fabricated player data is
included in shipping code.

Refactoring note: the module boundary keeps catalog validation, shared
primitives, and state transitions separate; persistence, networking,
telemetry and reward mutations belong in their owning services, not this
package or the UI.

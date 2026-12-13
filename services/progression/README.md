# Quest progression integration service

This package is a fail-closed service boundary around `@proxima/quest-progression`.
It composes the pure domain transitions with authenticated subject/scope binding,
mandatory authorization and upstream verification ports, a transactional store,
and an entitlement-intent outbox. It defines no quest catalog, identity rules,
server event protocol, raid outcome policy, reward semantics, or public network
transport.

## Composition contract

`createProgressionService({ store, authenticator, policy, catalog })` has no
defaults. All dependencies are mandatory; construction fails when a store,
authentication port, any verifier, or validated catalog is absent. The
authenticator must return a trusted principal containing `id`, `kind`,
`subjectId`, `scopeId`, and `permissions`. Subject and scope come only from this
authenticated principal, never from a mutation request.

The policy implements `authorize`, `verifyServerEvidence`, `verifyRaidResult`,
`verifyEntitlementReceipt`, and `verifyReconciliationDecision`. Each receives
the operation fields plus the authenticated principal. Only a synchronous,
exact `true` decision permits the operation. Implementations must validate
Identity ownership, dedicated-server/service provenance, participant and
ordering bindings, owner-issued reconciliation decisions, and reward-owner
receipt ownership against their authoritative upstream systems. Throws,
promises, absent ports, and denials fail closed. Credentials and authorization
context are not included in domain request payloads or persisted state.

The service methods are `getProgress`, `acceptGoal`, `abandonGoal`,
`recordEvidence`, `applyRaidResult`, `resolveReconciliation`,
`applyEntitlementReceipt`, and `getPendingEntitlementIntents`. Their request
fields follow the pure domain API; `subjectId`, `scopeId`, and caller-supplied
`context` are rejected. Stable request keys and acceptance IDs are supplied by
the owning caller. Returned durable domain denials include their original
receipt; authentication, policy and persistence failures have `ok: false`.

Mutations execute a transition against the latest state inside one
serializable transaction. A changed state must advance exactly one revision.
The store atomically commits the new state (including domain idempotency
receipts) and every resulting entitlement intent. Retries return the original
receipt; conflicting keys do not overwrite state. Concurrent writers must
serialize and compare the prior revision. The store contract is synchronous;
production adapters must preserve the same guarantees using approved backend
transactions or an equivalent durable serialization mechanism.

The required store port is `transaction(callback)` and `read()`. The
transaction view provides `getState(subjectId, scopeId)`,
`putState(subjectId, scopeId, expectedRevision, nextState)`,
`putOutbox(subjectId, scopeId, intent)`, and
`markOutboxDelivered(entitlementId, receiptRef)`. `putState` must compare the
current revision (zero when no state exists) with `expectedRevision` and fail
on conflict. The read-only view provides `getState(subjectId, scopeId)` and
`listPendingOutbox(subjectId, scopeId)`. Outbox insertion, state revision,
idempotency receipts and verified delivery status must share the same atomic
transaction. Async transaction callbacks are unsupported by this service.

Entitlement intents are persisted as pending outbox entries in the completion
transaction. The authenticated outbox read returns pending intents for the
principal's own subject/scope, so a separately owned relay can retry delivery
with the supplied stable key. This service does not call the reward owner,
claim that dispatch succeeded, or mutate Economy/Inventory. Only a separately
verified owner receipt can mark an intent delivered. Relay scheduling, leases,
backoff and cross-service transport are not implemented.

## Persistence adapters and readiness

`createLocalSqliteStore(filename)` is explicitly **local-development-only**.
It uses persistent SQLite, `BEGIN IMMEDIATE`, full synchronous writes,
revision checks, strict schema/version validation, foreign keys, transactional
outbox updates, rollback on exceptions, and state/outbox consistency checks on
open, read and transaction boundaries. It rejects `:memory:`, URI filenames,
unknown databases, unsupported schema versions and corrupt state. It does not
silently reset, repair or migrate data.

```js
import { createProgressionService } from './services/progression/src/index.js';
import { createLocalSqliteStore } from './services/progression/src/local-development/sqliteStore.js';
import { createQuestCatalog } from './libs/quest-progression/src/index.js';

const store = createLocalSqliteStore('progression.local.db');
const service = createProgressionService({
  store,
  authenticator, // Inject the Identity-owned trusted principal adapter.
  policy,        // Inject approved authorization and upstream verifiers.
  catalog: createQuestCatalog(approvedCatalog),
});
// No fallback store, mock authenticator, verifier, or content is supplied.
// close after all service work has completed.
store.close();
```

There is **no production persistence adapter, Identity adapter, event/result
transport, content delivery, or entitlement-owner integration in this package**.
Production composition must provide those approved dependencies; SQLite is
not a shipping fallback. Until then this service cannot safely be deployed as a
production integration. Store only synthetic development data locally and
exclude the database and journal files from source control.

The local adapter blocks synchronously and scans state for consistency. Its
tests establish local transaction, retry, concurrency, rollback and reopen
behavior, not production-scale durability, backup/restore, crash certification,
cryptographic provenance, privacy approval, gameplay completeness, or beta
readiness. No claim is made that the game is playable or beta-ready.

Run focused tests from the repository root:

```powershell
node --test services\progression\test\*.test.js
```

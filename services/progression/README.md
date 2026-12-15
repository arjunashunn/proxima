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
transaction. Newly created intents include their `goalId`, `completionId`,
owning-service reference, and stable idempotency key; the authenticated outbox
read adds the principal's subject/scope. For historical pending entries that
lack fields, the service derives them from the uniquely matching entitlement
inside the same subject/scope progress record; missing, duplicate, or
conflicting bindings fail closed.

## Reward owner contract (local-development implementation)

`createQuestRewardCatalog(document, { supportedInventoryDefinitionIds })`
validates versioned currency, policy and reward definitions against an explicit
inventory-definition allowlist. `bindQuestRewardReferences(questCatalog,
rewardCatalog)` binds only authored goal references. The checked-in
`content/provisional-reward-catalog.json` is a provisional director-authored
example; it is not enabled by the game-api catalog or production composition.
Unsupported reward kinds and unbound references fail closed.

`createQuestRewardFulfillmentService` is a local integration implementation,
not a network endpoint. It reads pending intents from the injected progression
port; callers cannot submit their own entitlement or reward definition.
Injected authentication and policy restrict the worker, while the host maps
the authenticated worker's subject/scope to separate scoped progression,
Economy and Inventory credentials. The account mapper is also host-injected.
No credentials are minted, persisted, or provisioned by this package.

Before calling Economy, the owner persists a deterministic plan and outbox
record. `authorizeEconomyOperation({ principal, operation })` can be used as
the Economy authorizer and requires an exact match to that pending plan. A
successful Economy response is checked against the append-only ledger row and
audit chain, including the row's historical balance (not the account's later
current balance). For items, `verifyInventoryAdmission(...)` is the Inventory
admission verifier hook and checks the exact pending request. A separate
mandatory `verifyInventoryReceipt({ accountId, authorityId, receipt, request
})` must independently verify the durable Inventory operation; the owner also
reads the account inventory before accepting it.

Only verified authority results are committed to the local reward ledger. The
receipt is exact-bound to entitlement, subject, scope, goal, completion,
reference, idempotency key, catalog/definition revision and authority receipt.
`getReceipt(receiptRef)` and synchronous `verifyReceipt(receipt)` expose the
durable receipt lookup/verifier contract used by the game-api's opt-in
`rewardProgression` port. Progression closes an intent only after its injected
receipt verifier accepts that owner receipt. Deterministic authority keys let
retries reconcile an Economy/Inventory grant committed just before a local
ledger failure; conflicting idempotency payloads, unavailable authorities,
missing receipts, or mismatches leave the intent pending.

`createLocalQuestRewardOwnerStore(filename)` is explicitly
local-development-only. It uses a strict, versioned SQLite ledger/outbox with
transactional state transitions, integrity checks and rollback. It is not a
production datastore or an independently authenticated network service. There
is no production Identity adapter, credential provisioning, Economy
authorizer, Inventory verifier, account mapper, or reward transport wired by
this package. The implementation and local service-journey tests establish
retry behavior with local SQLite Economy/Inventory and an injected game-api
mission provider; they do not prove deployed authority, runtime mission
readiness, security certification, or beta readiness.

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
transport, content delivery, or production entitlement-owner integration in
this package**. Production composition must provide those approved dependencies;
SQLite is not a shipping fallback. Until then this service cannot safely be
deployed as a production integration. Store only synthetic development data
locally and exclude the database and journal files from source control.

The local adapter blocks synchronously and scans state for consistency. Its
tests establish local transaction, retry, concurrency, rollback and reopen
behavior, not production-scale durability, backup/restore, crash certification,
cryptographic provenance, privacy approval, gameplay completeness, or beta
readiness. Focused journeys verify that a pending owner intent survives
restart, unverified receipts cannot close it, and progress/outbox rollback
together on persistence failure. Cross-service tests recover a committed
Inventory grant after local owner-ledger failure/restart and apply a currency
receipt through game-api's opt-in mission provider port using test-only
authorities. These local tests do not establish deployed authority or beta
readiness.

Run focused tests from the repository root:

```powershell
node --test services\progression\test\*.test.js
```

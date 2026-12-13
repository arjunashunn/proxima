# Proxima crafting rules

Engine-independent ES module with no runtime dependencies. This is a **rules core and transaction proposal**, not a crafting service or a playable feature. The foundation is a proposal, not implementation approval. No recipes or balance data are supplied. Crafting remains outside the first playable raid. Nothing here proves beta readiness.

Run focused tests with Node.js 26 or newer:

```powershell
node --test
```

## Interface and ownership

Import `validateRecipe`, `prepareCraft`, and `CraftingValidationError` from `src/index.js`. Inputs are plain objects and all fields are required; unknown fields fail closed. Schema version 1 is the only supported version. The host supplies positive safe integer `limits.maxIdLength` and `limits.maxRecipeEntries`; there are no production tuning defaults.

`validateRecipe(recipe, limits)` returns an immutable copy. The supported deterministic recipe shape is `{ schemaVersion, recipeId, revision, state, ruleRefs, inputs, outputs }`. `state` is `draft`, `active`, or `retired`; each item entry is `{ itemId, quantity }`, with a positive safe-integer quantity. Both sides must be nonempty and contain unique item IDs. `ruleRefs` contains distinct, versioned rule identifiers understood by their owner. The same item may occur on both sides: no netting takes place. Unknown fields, including fees, qualifiers, randomness, substitutions, and side effects, are unsupported, not silently ignored. Content owners must govern ID semantics, versioning, lifecycle and publish-time catalog-wide uniqueness, item references, cyclic/economic effects, display/discovery metadata, and rollout. This module does not publish content or check global recipe IDs.

`prepareCraft({ request, prior, recipe, authority, inventory, policies, limits })` does not mutate inventory. It returns:

- `Ready` with an immutable plan containing the normalized request and separate exact `debits` and `credits`. **Not a success or a reservation.**
- `Rejected` with a stable reason: `Unauthorized`, `ContextUnavailable`, `RecipeUnavailable`, `RecipeRevisionChanged`, `InventoryChanged`, `EligibilityUnavailable`, `InputsUnavailable`, or `DestinationUnavailable`. A fresh rejection is a decision, not a durable receipt.
- `Replay` with a copy of the previously stored final receipt.
- `Pending` for an unresolved prior operation; reconciliation must determine the original outcome.
- `Conflict` / `IdempotencyPayloadMismatch` if the key already binds to a different normalized payload.

Malformed request, trusted adapter state, or operation records throw `CraftingValidationError`; unsupported or malformed recipe content maps to the non-disclosing `RecipeUnavailable`. Exceptions from external policy functions propagate: an unavailable dependency is not a definitive rejection. The service must distinguish errors/uncertainty from a durably committed outcome.

The request is `{ schemaVersion, playerId, recipeId, recipeRevision, inventoryVersion, destinationId, idempotencyKey }`. It carries no item amounts, output, eligibility, or authority. Normalize/validate it before storing and bind every field to the key. `authority` is trusted server context `{ authenticatedPlayerId, inventoryOwnerId, domain, recipeKnown }`, not client input; only `preparation` permits a new action. Authenticate and authorize before calling or looking up a receipt. A retry of an existing operation is resolved before current domain, content, and inventory checks, but only after the supplied authenticated player and inventory owner match the request. The host must additionally authorize any receipt lookup and apply its session and disclosure policies.

`inventory` is a trusted snapshot `{ version, availableInputs }`, where available inputs are unique `{ itemId, quantity }` aggregates for **only the requested recipe's inputs**, already excluding unowned, reserved, equipped, inaccessible, or otherwise ineligible units. The entry limit applies to this projected set, not the whole inventory. Inventory owns deterministic stack selection. `policies` consists of synchronous trusted functions:

- `isSupportedItem(itemId)`: true only for a currently valid canonical definition, for inputs and outputs.
- `areRulesSatisfied(ruleRefs, request)`: true only after authoritative knowledge and **all** versioned rule checks; unknown rules must fail closed, including an empty-rule case if the context is not authorized.
- `canAcceptConversion(plan)`: true only if the requested destination is authorized and can accept every credit under Inventory's real stacking/capacity rules **after all debits**, without implicit fees or effects.

Only literal `true` passes a policy. Policies and inputs are trusted snapshots, not transaction guarantees. The host must prevent policy code from mutating authoritative state and revalidate all relevant facts at the commit boundary.

## Required transactional adapter

No persistent store, transaction executor, receipt issuer, networking, or Inventory implementation is provided. Before enabling crafting, Inventory and Persistence owners must implement and test the following as one serialization/transaction protocol, including crafts racing transfers and other inventory operations:

1. Authenticate and authorize the player, account/inventory and receipt lookup. Use a durable, collision-safe key namespace covering all relevant players/tenants, or bind tenant/account into the normalized key and preserve mismatch detection. Atomically claim the key before executing; a lookup followed by a separate unprotected insert is unsafe.
2. Read the prior operation under that boundary. Same key and normalized request returns its **original** durable final receipt. Different payload returns conflict, never overwrites it. Pending/unknown outcomes must not execute again: reconcile by key. A deliberate new craft uses a new key and fresh state.
3. For a new key, resolve the exact authoritative recipe and revision, its active state and known status, valid canonical item definitions, all rule-owner conditions, context, and eligible Inventory snapshot. These facts must remain valid at commit through shared transaction/locks, version checks, or an approved equivalent. Reject stale or unverifiable facts, including raid context. Run `prepareCraft` within this protected boundary.
4. Inventory selects eligible owned inputs and verifies exact quantities, reservations and destination using its complete before/after model. Check `inventoryVersion` against the canonical inventory and serialize conflicting operations. Atomically debit all plan inputs, credit all outputs, advance the inventory version, and persist the key, normalized request and final receipt in the same durable transaction. No partial operations, implicit netting, or success before durable commit.
5. Persist deterministic rejected outcomes with the same key binding before acknowledging them, using an equivalent durable serialization policy. Infrastructure errors and unknown commit outcomes are **not** rejection receipts: remain pending/reconcile. If atomic durable commit cannot be guaranteed, disable execution until an approved and tested recovery protocol exists.
6. On timeout, disconnect or restart, read/reconcile the same durable operation; never infer rejection and rerun as a new craft. Handle commit acknowledgement loss, outages, rollback, migration, key retention, and authorized result retrieval. No raid server or client gets a direct account-inventory write path.

`prior` is required and is `null` only when the protected lookup/claim proves the key new. Otherwise it is a trusted durable `{ request, status, receipt }`. `status` is `Pending`, `Committed`, or `Rejected`; pending has `receipt: null`. A final receipt is `{ outcome, reason, operationId, recipeId, recipeRevision, idempotencyKey, resultingInventoryVersion }`. Its outcome matches status; committed has `reason: null` and a nonnegative safe-integer resulting version; rejected has a nonempty stable reason and `resultingInventoryVersion: null`. Operation IDs and reasons obey the configured ID-length bound. Stored receipt contents are trusted as evidence from the adapter, not proof supplied by clients. Lost/ambiguous records must not be presented as absent.

## Evidence and outstanding work

The unit tests use test-only values. They exercise strict recipe and request validation, separate accounting, stale/unauthorized state, rule and capacity decisions, exact replay, key conflicts, pending recovery and error propagation. They do **not** establish cross-session serialization, storage atomicity, crash recovery, authenticated networking, UI, discovery, multiplayer, live content, or integration with actual Inventory/Progression. These require real adapters and integration, fault-injection, and multiplayer tests before enabling the feature.

No latency, throughput, rate, size, retention, or availability targets have been approved; benchmark and load-test the integrated implementation against owner-approved budgets. Emit privacy-reviewed server-side request, rejection, commit, reconciliation and content-validation events only at their actual durable boundaries; measure latency, contention, replays, mismatch and pending age without inventory contents or high-cardinality metric labels. This library intentionally does not fabricate telemetry. Security/exploit review, performance profiling, static analysis, operational dashboards, recovery exercises, localization and client-facing integration remain outstanding. Review/refactoring note: the core deliberately stays a bounded pure decision layer; do not replace the required atomic Inventory/Persistence boundary with local in-memory state.

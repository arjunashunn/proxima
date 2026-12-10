# Crafting Foundation Specification

**Status:** Proposal; not implementation-approved  
**Owner:** Crafting (#22)  
**Dependencies:** Inventory, Content Definitions and Balance, Persistence and Data; UI/UX and Telemetry for integration  
**Scope:** Recipe definition and validation, player-facing recipe discovery and decision-making, and the contract for an atomic conversion of owned inputs into outputs. This document does not approve any recipes, quantities, balance values, storage technology, or implementation.

Crafting is **out of the first playable raid unless explicitly approved by Product and the relevant subsystem owners**. The first raid should validate its core combat, inventory, loot, and extraction loop without a crafting station, raid-time recipe execution, or crafting-related progression. A later crafting experience may be a non-raid preparation activity. It must not be added to the raid by implication of this proposal.

All item quantities, ingredient quantities, recipe counts, unlock requirements, costs, yields, limits, and balance values remain **TBD**. Crafting must not depend on arbitrary wait timers, repeated grind, or time-gated completion. Any future delayed or progression-gated behavior requires an explicit player-experience rationale and approval; it is not the default.

## 1. Purpose

Offer a transparent, optional way to exchange known, eligible inventory inputs for defined outputs. Crafting should create useful choices about what a player owns and wants to convert, without obscuring ownership, producing surprise costs, or competing with the first raid's essential loop.

Crafting defines the conversion rule. It does not own item definitions, inventory storage, raid loot, account persistence, economy pricing, or progression unlocks.

## 2. Player experience goals

- Discover available recipes and understand how a recipe was learned or why it is unavailable.
- See every required input, output, eligibility condition, and relevant consequence before committing.
- Know which inputs are actually available and which are unavailable, reserved, or otherwise ineligible.
- Make an informed conversion decision without hidden fees, random output, opaque failure, or forced waiting.
- Receive one clear result and a current inventory view after success; on failure, retain all inputs.
- Treat crafting as optional utility, not a mandatory grind or a gate to participate in the first playable raid.

The UI presents player language such as **Available**, **Missing inputs**, **Unavailable here**, and **Craft**. It does not expose internal transaction IDs or persistence states as gameplay concepts.

## 3. User stories

1. **US-C1 — Discover:** As a player, I can browse recipes I know and eligible discoverable recipes, with clear source and availability.
2. **US-C2 — Evaluate:** As a player, I can inspect the complete input-to-output conversion and any eligibility conditions before choosing it.
3. **US-C3 — Decide:** As a player, I can choose a recipe and, where supported, a destination for its output before committing.
4. **US-C4 — Execute:** As a player, I can submit one crafting action and receive a stable success or rejection result.
5. **US-C5 — Recover safely:** As a player, retrying after a timeout cannot consume inputs twice or grant duplicate outputs.
6. **US-C6 — Understand failure:** As a player, I receive an actionable explanation when the recipe, inputs, destination, or eligibility changed before execution.
7. **US-C7 — Raid clarity:** As a first-raid participant, I can complete the raid loop without needing crafting or a crafting unlock.

## 4. System boundaries and ownership

| Concern | Accountable owner | Crafting contract |
|---|---|---|
| Recipe execution rules, recipe schema proposal, recipe eligibility validation | Crafting | Select a valid, versioned conversion rule and determine whether its conditions are met |
| Canonical item IDs and item definitions | Content Definitions and Balance | Reference supported item definitions; never define a parallel item identity |
| Item ownership, quantities, containers, and transfer operations | Inventory | Validate ownership and availability; apply the input debit and output credit as one logical mutation |
| Durable player inventory and schema migration | Persistence and Data | Persist the committed inventory result and the operation record under its approved consistency contract |
| Recipe discovery and UI presentation | UI/UX with Crafting | Present server-confirmed recipe state and an understandable preview |
| Unlock or entitlement state | Owning progression/faction/facility system, if approved | Read an authoritative eligibility result; do not write progression state |
| Price, currency, market value, or economic reward | Economy and Pricing, if approved | Not part of the baseline recipe transaction; any fee must be explicit, separately owned, and approved |
| Raid-local item state and raid settlement | Inventory and Raid/Extraction | Crafting has no direct write path into a live raid or raid settlement |

Crafting may request an Inventory transaction, but must not mutate container contents itself. The raid server must not call a Crafting operation to alter live raid inventory unless a separate, explicit scope approval changes the first-raid exclusion.

## 5. Player-facing discovery and decision loop

```mermaid
flowchart LR
    A[Open recipe catalog] --> B[Browse known and discoverable recipes]
    B --> C[Inspect inputs, outputs, eligibility, and source]
    C --> D{Recipe available and inputs eligible?}
    D -- No --> E[Explain missing or unavailable condition]
    E --> B
    D -- Yes --> F[Choose recipe and output destination, if supported]
    F --> G[Review final conversion]
    G --> H[Confirm craft]
    H --> I{Authoritative transaction result}
    I -- Committed --> J[Show output and refreshed inventory]
    I -- Rejected --> K[Show reason; inputs remain unchanged]
    K --> B
```

The catalog must distinguish at least:

- **Known and eligible:** can be evaluated for execution.
- **Known but currently ineligible:** show the missing input or failed condition when safe and meaningful.
- **Discoverable but unknown:** show only if the discovery policy permits; explain its source without revealing hidden content against that policy.
- **Unavailable or retired:** not executable; content rollout/version state should not make it appear craftable.

The preview is advisory until commit. Before confirmation, show the canonical item identities in player-facing names/icons, required quantities, resulting outputs/quantities, and any approved non-item requirement. Do not promise success based only on a stale client preview.

No arbitrary countdown, wait-to-claim step, repeated-action requirement, or grind threshold is part of this loop. If execution is immediate, the UI should reflect the authoritative result. If future product design proposes a non-immediate action, its state, cancellation, recovery, fairness, and player value require separate approval and specification.

## 6. State model

```mermaid
stateDiagram-v2
    [*] --> Unavailable
    Unavailable --> Discoverable: policy permits catalog visibility
    Discoverable --> Known: authoritative discovery granted
    Known --> Eligible: recipe, inputs, destination, and conditions validate
    Known --> Unavailable: content retired or prerequisite lost
    Eligible --> Requested: player confirms
    Requested --> Rejected: stale, invalid, unauthorized, or insufficient state
    Rejected --> Known: refresh authoritative state
    Requested --> Committed: atomic input/output transaction succeeds
    Committed --> [*]
```

This state model does not prescribe an unlock system or imply that a player must grind to move between states. Recipe knowledge is separate from recipe eligibility and separate from ownership of inputs.

## 7. Recipe and content schema boundaries

The following is a **conceptual contract**, not an approved serialization format or machine-readable content file:

```text
RecipeDefinition
  recipe_id                 // stable, unique content identity
  schema_version
  content_revision
  lifecycle_state           // proposed: draft, active, retired
  display_metadata_ref      // localized name, description, icon/category references
  discovery_policy_ref      // source/visibility policy; exact policy TBD
  eligibility_rule_refs[]   // references to owned, versioned rules
  inputs[]                  // canonical item_id + required quantity + approved qualifiers
  outputs[]                 // canonical item_id + resulting quantity + approved qualifiers
  execution_policy_ref      // immediate atomic conversion is the baseline
  validation_constraints[]  // explicit, deterministic constraints; exact vocabulary TBD

RecipeTransactionRequest
  player_ref
  recipe_id
  recipe_revision
  inventory_snapshot_version
  selected_input_refs[]     // only if substitution/selection is approved
  output_destination_ref?   // only if destination choice is supported
  request_idempotency_key

RecipeTransactionReceipt
  operation_id
  outcome                   // committed or rejected
  rejection_reason_code?
  resulting_inventory_version?
  recipe_revision
  request_idempotency_key
```

### 7.1 Schema rules

- Recipe inputs and outputs reference canonical item definitions owned by Content Definitions and Balance. A recipe cannot create an unknown item or introduce a private parallel item schema.
- Each recipe is deterministic by default: its declared inputs and conditions produce its declared outputs. Random outcomes, substitution, quality rolls, byproducts, or variable yields are not assumed and need explicit design and balance approval.
- Ingredients and outputs use explicit positive integral quantities once the quantity model is approved. No quantity is specified here.
- Inputs and outputs are semantically distinct, even if an item appears on both sides; a recipe cannot rely on ambiguous netting or implicit refunds.
- Any condition that changes the transaction result must be explicit, deterministic, versioned, and validated authoritatively. Client-only rules are not authoritative.
- Display/localization metadata is not an execution rule. Changing text or icons must not silently change a recipe's conversion behavior.
- Recipe identity must be stable across content revisions. The exact policy for executing a revision published after catalog display is TBD; a request must identify the revision it previews, and the server must either validate that same revision or reject for refresh.
- Schema evolution, compatibility, deprecation, rollout, and rollback rules must be defined with the Content Definitions and LiveOps owners before production-scale authoring.
- No sample recipes, seed data, content counts, quantities, unlock levels, prices, or tuning values are approved by this document.

## 8. Atomic input/output transaction

Crafting is one logical conversion, not a sequence of player-visible removals and grants. Inventory owns the mutation and provides the authoritative transaction boundary.

### 8.1 Proposed operation

```text
ExecuteRecipe(player_ref, recipe_id, recipe_revision,
              inventory_snapshot_version, output_destination_ref?,
              request_idempotency_key)
  -> RecipeTransactionReceipt
```

Before commit, the authoritative service validates:

1. The authenticated player is authorized to act on the target inventory.
2. The recipe exists, is active for this context, and the requested revision is supported.
3. The recipe's discovery and eligibility conditions are satisfied from authoritative state.
4. Every required input is owned, in an eligible container, unreserved, and available in the required quantity.
5. The inventory version is current enough to safely commit; conflicting concurrent actions are detected.
6. Every output item and schema version is supported and valid.
7. The selected destination is authorized and can hold the complete output after the proposed input removals, according to approved capacity/stacking rules.
8. No unsupported fee, side effect, or implicit progression mutation is being introduced.
9. The operation key is new, or it exactly matches a prior request whose original result can be returned.

The commit must atomically debit the full required inputs, credit the full declared outputs, and record one durable logical outcome. If any validation or commit precondition fails, no input is consumed and no output is granted. Partial input consumption, partial output grants, and “consume now, resolve later” are forbidden unless a future, separately approved design defines safe recovery semantics.

Capacity validation must account for the complete before-and-after transaction. The system may not reject solely because the destination is currently full if the same atomic operation frees space by removing eligible inputs; nor may it consume inputs and then discover that outputs do not fit.

### 8.2 Idempotency and concurrency

- Delivery is assumed to be at least once. Retrying the same idempotency key and same payload returns the original logical receipt; it does not execute a second conversion.
- Reusing a key with a different player, recipe revision, inventory version, destination, or payload is rejected or quarantined; it must never overwrite the first operation.
- A new deliberate craft requires a new key and a fresh authoritative preview/state.
- Conflicting transfers, crafting requests, or other inventory operations serialize or use an approved concurrency/version strategy so the same input cannot fund two commits.
- A durable operation record or equivalent recovery mechanism is required by the Inventory/Persistence owners. A timeout after commit must be distinguishable from a rejection and recoverable without duplicate grant.
- If atomic durable commit cannot be guaranteed across the approved Inventory and Persistence boundary, crafting remains unavailable until an explicit, tested reservation/reconciliation protocol is approved. The player must never be shown success before durable commitment is confirmed under that contract.

### 8.3 Failure and recovery semantics

| Condition | Required result |
|---|---|
| Missing, moved, reserved, or insufficient input | Reject whole operation; retain inputs |
| Output invalid, unsupported, or destination cannot accept full result | Reject whole operation; retain inputs |
| Recipe inactive, stale, or unsupported revision | Reject; refresh catalog; no inventory mutation |
| Concurrent inventory mutation | Reject or safely retry from a new snapshot; never double-spend |
| Duplicate same-key request | Return original receipt |
| Same key, different payload | Reject/quarantine and emit security/consistency evidence |
| Persistence or transaction uncertainty | Remain pending/reconciling internally; no success or second execution until resolved |
| Server/client disconnect | Recover through operation key and durable outcome; no client-authored grant |

## 9. Network and authority model

The client requests catalog data and submits a recipe operation. The server validates identity, recipe state, inventory ownership, eligibility, destination, and operation identity. The client never supplies authoritative input ownership, output contents, transaction status, or final inventory state.

The authoritative recipe catalog and execution rules must be versioned and compatible with the server's content set. A client with stale content may display a stale preview, but server validation must reject incompatible revisions and request refresh rather than execute a different conversion silently.

Crafting is account/preparation-domain behavior in this proposal, not raid simulation. The live raid server does not hold crafting inventory write authority and must not accept client crafting RPCs. Any future offline mode or queueing behavior requires an explicit authority and conflict-resolution design.

## 10. Persistence ownership

Crafting owns the meaning of a recipe request and its validation outcome, not the durable inventory database.

- **Crafting:** owns the versioned recipe reference, execution eligibility logic contract, and stable reason codes.
- **Inventory:** owns item/container ownership, quantity mutations, transaction serialization, and the authoritative before/after state.
- **Persistence and Data:** owns durable storage, operation outcome durability, migrations, backup/recovery, and persistence technology.
- **Progression/faction/facility owners:** own any unlock or entitlement records and expose authoritative read/validation contracts.
- **Telemetry:** receives minimal correlated facts; it is not a second source of inventory truth.

Recipe definitions may be delivered as versioned content, while player recipe knowledge and inventory state may be durable player data; their exact storage systems and retention are TBD. The raid server must not directly persist account crafting results. No recipe, inventory, currency, or unlock write may bypass its owning authority.

## 11. Performance and operational requirements

No numeric latency, throughput, storage, or availability budget is approved here. Before implementation, owners must set measurable targets using the actual target population, content catalog, storage choice, and deployment model.

The design should keep catalog browsing read-oriented and separate from mutation. Recipe execution should perform bounded validation over the referenced recipe and involved inventory state, not scan the full global catalog. Content validation and bulk recipe linting belong in the content pipeline, not in every player request.

Evidence must measure catalog load/refresh, execution validation and commit latency, transaction contention, persistence/reconciliation duration, rejection distribution, and service load under representative concurrency. Operational limits, rate controls, retention, alerting, and recovery objectives remain TBD with Performance, Persistence, Security, and Operations owners.

## 12. Edge cases

- Inputs are moved, sold, reserved, or consumed after the preview: reject before mutation and refresh the view.
- A player submits the same action repeatedly due to lag: return the original result.
- Recipe content is retired or revised between display and confirmation: reject stale revision; do not substitute a new recipe.
- Inputs and outputs share an item identity: validate explicitly with no ambiguous net quantity or ordering.
- Output would overflow a stack, exceed capacity, or require an unapproved new container: reject the entire transaction.
- Multiple eligible stacks can satisfy an input: apply a deterministic Inventory-owned selection policy or require explicit player selection; never choose unpredictably.
- An input is equipped, reserved for another activity, or held in a restricted container: treat as unavailable unless Inventory explicitly marks it craft-eligible.
- A requirement depends on a facility, faction, quest, or account state that changes concurrently: evaluate through the owning authoritative contract at commit.
- Player reconnects with an operation in flight: query its durable outcome by identity/key; do not resubmit as a new craft automatically.
- Content schema is malformed, unknown, duplicated, or incompatible: fail closed and keep recipe unavailable.
- Persistence is unavailable or outcome is ambiguous: do not report success or permit a second spend.
- Account/region/session identity changes during a request: reject or reconcile under approved identity rules; never transfer results between accounts.

## 13. Abuse cases and controls

| Abuse attempt | Required control |
|---|---|
| Client forges ingredient ownership, quantity, recipe, eligibility, or output | Server resolves canonical recipe and inventory state; ignore client-authored result data |
| Replay a successful request to duplicate outputs | Durable idempotency key and original receipt |
| Reuse one key with altered payload | Bind key to normalized request; reject and audit mismatch |
| Race two crafts or a craft against a sale/transfer using the same inputs | Inventory-owned serialization/version check and atomic commit |
| Submit negative, zero, fractional, extreme, or malformed quantities | Schema validation; positive integral quantities only after the quantity model is approved; bounded request parsing |
| Exploit client/server recipe revision mismatch | Revision pinning and fail-closed refresh |
| Force partial debit or output grant by disconnecting mid-transaction | Atomic durable operation and recovery; no success before commit |
| Bypass unlock, location, facility, or entitlement checks | Check authoritative owner state at commit; client UI is non-authoritative |
| Craft during a raid or against another player's inventory | Explicit domain/session authorization; no raid write path; strict player ownership |
| Poison content with duplicate IDs, cycles, impossible references, or unsupported item IDs | Pipeline linting, unique stable IDs, bounded schema validation, staged content approval |
| Flood requests to consume compute or expose timing | Server-side rate/size limits and abuse telemetry; thresholds TBD |
| Forge telemetry to hide grants or failures | Emit transaction evidence from trusted server/service boundaries |

Controls should deter duplication and unauthorized mutation while preserving understandable errors and legitimate retries. No client-side anti-cheat check is a substitute for server authority.

## 14. Validation and content governance

Before a recipe can be published, automated and review gates should verify:

- Stable unique recipe identity and supported schema/content revision.
- Every input/output item reference resolves to an approved canonical item definition.
- All quantities are valid under the subsequently approved quantity type and bounds.
- Required fields, display/localization references, lifecycle state, and execution policy are complete.
- No unsupported randomness, hidden cost, implicit side effect, or unowned eligibility rule exists.
- Declared conditions can be evaluated deterministically by an authoritative owner.
- Recipe revisions and rollout/rollback compatibility are defined.
- No recipe can execute in the first playable raid absent explicit scope approval.
- Content reviewers can inspect the complete conversion and reason about duplication, circularity, and economic impact before activation.

Runtime validation remains mandatory even for pipeline-approved content. Invalid data fails closed and generates actionable diagnostics; it must not be silently repaired into a different conversion.

## 15. Test and telemetry evidence

### Required test evidence

**Unit/contract tests**

- Valid recipe/schema and canonical item reference validation.
- Unknown, retired, malformed, duplicate, or incompatible recipe/item rejection.
- Exact input ownership, availability, eligibility, destination, and capacity checks.
- Full success conversion and all-or-nothing rejection for each failed precondition.
- Same-key/same-payload replay and same-key/different-payload rejection.
- Concurrent crafts and craft-versus-transfer/sale race prevention.
- Revision change between preview and commit.
- Deterministic reason codes and non-disclosing handling for hidden recipes.

**Integration and recovery tests**

- Catalog/discovery view through authoritative eligibility to committed Inventory state.
- Atomic debit/credit through the approved Persistence boundary.
- Duplicate delivery, timeout after commit, disconnect/reconnect, and service restart recovery.
- Persistence outage and ambiguous outcome without false success or duplicate grant.
- Schema migration and content rollout/rollback compatibility.
- Confirmation that account state cannot be written directly by a raid server or client.

**Multiplayer/security tests**

- Concurrent requests from multiple sessions for the same account/inventory.
- Forged ownership, recipe ID/revision, destination, eligibility, quantity, and result payloads.
- Replay, request flooding, stale versions, race conditions, and unauthorized inventory access.
- Attempts to execute crafting in the first playable raid and to use another player's inputs.

**Performance/telemetry tests**

- Representative catalog-read and transaction workloads at approved scale.
- Execution latency and contention under concurrent inventory activity.
- Recovery/reconciliation duration and duplicate-prevention behavior.
- Event delivery, correlation, cardinality, privacy, and sampling validation.

No implementation is accepted solely on successful unit tests; atomicity, authoritative ownership, multiplayer behavior, and recovery must be demonstrated at the integrated service boundary.

### Minimum telemetry

Server/service-originated events should include:

- `crafting_catalog_viewed` or a privacy-reviewed aggregate equivalent.
- `crafting_recipe_discovered` when discovery is a meaningful approved event.
- `crafting_request_received`
- `crafting_request_rejected` with stable reason code.
- `crafting_transaction_committed`
- `crafting_transaction_reconciled` for recovery paths.
- `crafting_content_validation_failed` for pipeline/runtime content faults.

Correlate with operation ID, idempotency key reference, recipe ID/revision, inventory version, schema version, outcome, reason code, and server sequence/time as allowed by telemetry policy. Do not emit full inventory contents, credentials, or unnecessary personal data. Avoid high-cardinality metric labels; recipe-level analysis should use approved event/query policies.

Track request, commit, and rejection rates; rejection reasons; duplicate/replay and key-mismatch attempts; transaction latency; stale-preview frequency; persistence pending/reconciliation count and age; content validation failures; and resource cost. Sampling, retention, dashboards, alert thresholds, privacy review, and numeric targets remain **TBD**.

## 16. Decisions and balancing variables

All values below are undecided and require owner review; this list does not seed values or imply that each mechanic belongs in the first release.

| Decision | Owner(s) |
|---|---|
| Whether crafting exists in the first playable raid | Product, Raid/Extraction, Inventory, Crafting |
| Supported crafting context and eligible inventory containers | Crafting, Inventory, Product |
| Recipe identity, quantity types, qualifiers, schema versioning, and rollout policy | Crafting, Content Definitions, Inventory, LiveOps |
| Recipe discovery/knowledge policy and visibility of unknown recipes | Crafting, Progression owner, UI/UX, Product |
| Any unlock, facility, faction, or account prerequisites | Owning progression/facility system, Crafting, Product |
| Input-selection policy where multiple stacks satisfy a recipe | Inventory, UI/UX, Crafting |
| Output destination and behavior when output capacity is insufficient | Inventory, Crafting, UI/UX |
| Whether fees, byproducts, substitutions, random outcomes, or side effects are allowed | Product, Economy, Crafting, Inventory |
| Atomic transaction and durable idempotency/recovery protocol | Inventory, Persistence, Backend Architecture |
| Performance, request-rate, retention, and telemetry budgets | Performance, Security, Telemetry, Operations |
| Every recipe quantity, yield, catalog size, cost, unlock threshold, or balance value | Product, Crafting, Content Definitions and Balance |

## 17. Acceptance criteria

Crafting is ready for implementation only after:

1. Product explicitly confirms its context and confirms it remains outside the first playable raid unless specifically approved otherwise.
2. Recipe ownership and canonical item/content schema boundaries are reviewed with Inventory, Content Definitions, and Persistence.
3. The atomic transaction, idempotency, concurrency, durable commit, and recovery contracts are implementable and testable.
4. Discovery and eligibility ownership is agreed without introducing an implicit grind or timer.
5. UI preview, stale-state behavior, and rejection feedback are reviewed.
6. Content validation, multiplayer/security tests, performance evidence, and telemetry requirements have measurable acceptance targets.
7. No recipe data, quantities, prices, unlock values, or production counts are invented by this foundation proposal.

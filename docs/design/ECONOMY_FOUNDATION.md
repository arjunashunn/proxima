# Economy and Pricing Foundation

**Status:** Proposal for review; not implemented or approved  
**Owner:** Economy and Pricing (#24)  
**Scope:** Account and raid currency semantics, currency sources and sinks,
pricing authority, item-value relationships, progression coupling,
anti-inflation and abuse observability, and transaction boundaries  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md),
[002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md),
[SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md),
[INVENTORY_FOUNDATION.md](INVENTORY_FOUNDATION.md),
[LOOT_FOUNDATION.md](LOOT_FOUNDATION.md),
[QUEST_PROGRESSION_FOUNDATION.md](QUEST_PROGRESSION_FOUNDATION.md),
[CRAFTING_FOUNDATION.md](CRAFTING_FOUNDATION.md),
[HIDEOUT_FOUNDATION.md](HIDEOUT_FOUNDATION.md),
[FACTION_STANDING_FOUNDATION.md](FACTION_STANDING_FOUNDATION.md)

This document proposes the meaning and ownership of economic activity. It does
not approve currency quantities, item prices, catalog sizes, fee rates,
thresholds, balance values, or implementation technology. All formulae and
numeric targets in this document are proposals with values **TBD**.

Economy and Pricing is the authority for currency definitions and economic
policy. It does not own item possession, listing settlement, loot placement,
crafting conversion rules, progression entitlements, persistence internals, or
marketplace order matching. Listing settlement remains wholly owned by
Marketplace (#25). This document does not select database, cache, queue, or
other persistence technology.

## 1. Purpose

Create an economy that turns player decisions into understandable consequences:
prepare, acquire, convert, protect, or spend resources; accept or reduce risk;
and recover after a loss. The economy should support distinct ways to play rather
than become a second combat requirement or an attendance contest.

### Player experience goals

- Every account currency, amount, source, sink, fee, and pending state has a
  plain-language meaning before commitment.
- Currency and item value are legible from their own context, not hidden behind
  unexplained item rarity or a global rank.
- A poor raid does not close the core loop: the player has recoverable,
  non-punitive routes to continue earning and making progress.
- Player choice determines whether to spend for preparation, retain a reserve,
  convert goods, pursue standing or quests, or accept a small/large raid risk.
- Economy updates are immediate or transparently pending; losses and refunds
  are never silently guessed.
- Inflation controls remove net currency or excess goods through explicit,
  approved systems instead of stealth taxes or hidden decay.
- Automated and collusive activity is detectable and reversible by
  compensation, not by erasing legitimate player history.

### Core player promise

The player earns or receives a resource for an authorized reason, understands
the action that will consume or retain it, and receives one auditable outcome.
No raid, quest, crafting, hideout, or marketplace action may make an economy
change outside the transaction boundary owned by the relevant system.

## 2. User stories

1. As a raider, I can inspect the cost of a prepared kit and choose to equip,
   retain, or replace it before leaving.
2. As a looter, I can decide whether carrying an item's approximate category
   and utility justify raid time and extraction risk.
3. As a crafter, I can compare listed input needs and outputs before committing
   an owned quantity.
4. As a quest or faction participant, I understand when a reward is a currency
   entitlement, an item grant, or merely a changed opportunity.
5. As a seller or buyer, I understand a marketplace's approved fee, escrow,
   refund, or cancellation consequences before accepting a listing.
6. As a returning player, I can see what balance or reward is pending and have
   a clear retry/recovery route rather than a repeated grind requirement.
7. As an operator, I can trace each balance change to an authorized source,
   stable transaction key, service receipt, and rule version.
8. As a security reviewer, I can identify likely bot, duplicate, or high-risk
   transfer patterns without treating ordinary spending or repair as abuse.
9. As a balance owner, I can change a formula or threshold by version and
   evaluate effects without rewriting committed ledgers or silently changing
   historical grants.

## 3. Currency model

### 3.1 Proposed currency classes

The first slice should prefer the smallest useful currency surface:

| Currency class | Player-facing role | Proposed authority |
|---|---|---|
| Standard Exchange Credits | General-purpose preparation and approved settlement | Economy and Pricing |
| Restricted/Context Currency | Optional, scoped rewards or access units | Defining owner, Economy validates semantics |
| Service/Voucher Credit | Auditable compensation, refund, or approved operator correction | Economy and Persistence |

Standard Exchange Credits are the only proposed general currency. Restricted
currencies must be named for their scope, non-transferability, or expiration
policy before use. They must not silently become transferable credits.
Premium, cosmetic-only, real-money, or fiat currencies are out of scope and
require separate Product/Legal/Identity approval; this document defines no such
currency.

The currency catalog is conceptual:

```text
CurrencyDefinition
  currency_id
  schema_version
  display_key
  scope               // account, character, raid, or approved context
  transfer_policy
  fungibility_policy
  source_policies[]
  sink_policies[]
  balance_bounds
  lifecycle_state
```

Currency scope, identity, transferability, precision, rounding, and bounds are
**TBD**. No currency is authorized merely by a display name or icon.

### 3.2 Balance invariants

The Economy service owns ledger semantics for every currency it defines. The
following are mandatory invariants once implementation begins:

- A balance cannot become negative unless the approved debit policy explicitly
  allows a bounded, disclosed overdraft.
- A debit and credit must reference a stable operation or source event.
- Repeated delivery of the same logical operation returns the original receipt;
  it does not create a second balance change.
- A changed payload under an existing operation key is rejected or quarantined.
- A transfer is either committed with both sides applied by the approved
  transaction model or remains pending/recoverable; partial success is not
  player-visible.
- Historical ledger entries are append-only. Corrections are linked
  compensation entries, not rewritten balances.
- Currency policy revision applies only to approved future operations or
  explicitly communicated migrations.

## 4. Currency sources

A source is a verified, owned producer that creates or restores spendable
currency. Client claims are not sources.

| Proposed source | Entry condition | Eligibility owner | Economy role |
|---|---|---|---|
| Extracted raid inventory conversion | Terminal extracted RaidResult plus approved conversion policy | Raid, Loot, Inventory | Record the entitling source; never calculate raid loot alone |
| Explicit terminal reward | Verified quest, raid, faction, or other approved outcome | Initiating owner | Apply a versioned entitlement once |
| Reconciled refund | Failed/cancelled approved operation with original debit | Service that owns action + Economy | Restore the net amount without extra gain |
| Operator correction | Authorized compensation or integrity repair | Operations, Economy, Security | Append auditable credit/debit correction |
| Authorized external conversion | Approved in-world or player-facing service rule | Defining owner + Economy | Validate source and not expose a currency-farming loop |

No source is complete until it provides:

- immutable source identity;
- subject and currency scope;
- authorized producer;
- rule/policy revision;
- source quantity or entitlement reference;
- stable idempotency key;
- terminal prerequisite, if any;
- receipt or reconciliation status.

### 4.1 Proposed source formula

The exact formula is a proposal only:

```text
source_entitlement(subject, currency, source_event, rule_revision)
  = policy.resolve(rule_revision, source_event, subject)
    bounded by currency definition and eligibility
```

The formula must not read or predict a live market listing, use client-derived
value, alter a historical entitlement, or mint currency from unverified item
possession. All quantities and bounds are **TBD**.

## 5. Currency sinks

A sink is an intentional, player-visible conversion that removes currency or
otherwise closes an economic loop. It must improve a meaningful choice, recovery
option, or preparation state.

| Proposed sink | Why it exists | Ownership boundary |
|---|---|---|
| Preparation allocation | Price a chosen kit or service-level choice | Inventory/Raid allocate; Economy prices only |
| Repair or recovery | Convert goods/currency into readiness | Medical/Armor/Hideout defines need; Economy settles approved fee |
| Crafting service fee | Remove general currency while conversion happens | Crafting defines conversion; Economy owns fee only if separately approved |
| Hideout facility/payment | Fund an optional upgrade or facility access | Hideout owns prerequisites/state; Economy owns debit policy |
| Quest or faction commitment | Represent a disclosed consequence | Quest/Faction owns eligibility/result; Economy applies explicit fee |
| Marketplace fee | Cover a separately approved player-facing transaction fee | Marketplace owns settlement; Economy owns approved fee rule |
| Controlled refund/correction reversal | Restore integrity after an operator or system fault | Economy/Persistence/Operations own with audit |

Inventory item loss, loot destruction, and gear wear are item sinks owned by
their relevant systems. Economy must not replace or duplicate those policies.

### 5.1 Player-legible sink information

Before a sink commit, the UI must show:

- all currency and item costs, including each fee;
- whether the fee is refunded on cancellation or failure;
- whether the result is immediate or pending;
- what is retained, lost, or changed on success;
- the remaining balance, if privacy and UX policy permit;
- whether retry is safe and whether a new action requires a new key.

No sink may be disclosed only after a raid, work order, or transaction succeeds.
Hidden decay, silent balancing taxes, and fees added after confirmation are
prohibited.

## 6. Price ownership

Economy and Pricing owns the policy and version that maps approved item classes,
qualities, supply measures, or context to a proposed value. It does not own the
canonical item definition, item possession, listing, or listing settlement.

| Price concern | Authoritative owner |
|---|---|
| Canonical item identity, properties, category and schema | Content Definitions and Balance (#44) |
| Item instances, quantities, containers and transfer | Inventory (#11) |
| Transaction authorization and listing/order settlement | Marketplace (#25) |
| Currency ledger and balance semantics | Economy and Pricing (#24) |
| Item sourcing and terminal reward eligibility | Loot and Rewards (#14), Quest, or initiating owner |
| Market data availability and snapshots | Marketplace, not Economy or client |
| Formula, fee, and economic tuning revision | Economy and Pricing, with Content/Product review |

Every seller or buyer-facing price must identify whether it is:

- a deterministic vendor or service price;
- a valuation hint, clearly labeled as non-guaranteed;
- an observed marketplace quote or recent range;
- or an unavailable estimate.

No player-facing "value" should imply that an item will sell for that amount.

### 6.1 Proposed valuation model

```text
valuation(item_state, context, price_revision)
  = policy.resolve(item_state.definition,
                   approved properties,
                   approved context modifiers,
                   price_revision)
```

Candidate inputs are proposal-only: canonical class, utility, quality,
durability, rarity class, faction/access dependencies, recipe demand,
consumption demand, and a bounded recent trade signal. A live or historical
market listing is not itself a canonical item property. Numeric weights,
rounding, data windows, and bounds are **TBD**.

The first release should prefer deterministic context prices or clearly
advisory values before using complex market-responsive formulas. Responsive
pricing must prove it cannot create self-amplifying spirals or punish low-risk
play, and is not required for the first raid.

## 7. Item-value dependencies

An item's value is a relationship, not an independent number:

```text
utility_value
  = direct gameplay utility
    + crafting or repair utility
    + quest/faction unlock utility
    + preparation compatibility
    + extraction risk/portability utility
```

This relationship is descriptive, not an implementation formula. Every term
requires a canonical source and approved rule version. Numeric coefficients,
caps and definitions are **TBD**.

### 7.1 Required dependency matrix

| Dependency | Economy consumes | Owner that changes it |
|---|---|---|
| Canonical item quality and properties | Approved item snapshot | Content/Armor/Weapons/Medical |
| Carry burden and capacity | Optional risk/context modifier | Inventory/Raid |
| Combat and survival utility | Descriptive/valuation input | Weapon/Armor/Medical/Combat |
| Recipe inputs/outputs | Demand and conversion utility | Crafting/Content |
| Quest or progression utility | Scope, eligibility, and finite demand | Quest/Faction |
| Hideout or repair utility | Finite service demand | Hideout/Medical/Armor |
| Rarity or scarcity class | Policy input, never inferred from seller behavior | Content Definitions |
| Available alternatives | Context input for meaningful substitution | Economy/Product/Content |
| Terminal loot distribution | Observability and balance tuning | Loot/Level/Content |

Economy must reject circular dependencies: an item's price cannot create the
demand that justifies the price without an independently authored need. New
item categories or properties require Content review and price-policy coverage
before activation.

## 8. Sinks, sources, and progression coupling

Currency and items must reinforce progression choices without becoming repeated
attendance or mandatory combat taxes.

### 8.1 Coupling principles

- Quest completion can produce an entitlement, but the Quest owner sends intent
  and Economy fulfills only its authorized, versioned reward.
- Faction standing can add access or an opportunity. It must not silently
  mint currency or alter an item value unless an approved, disclosed rule says
  so.
- Crafting can consume items and optionally an explicit Economy-owned fee.
  A recipe cannot add a hidden fee or arbitrary currency cost.
- Hideout upgrades can consume approved resources and currency, but must provide
  a legible benefit and an alternative route when possible.
- Raid kit cost is content and choice-driven. The player can choose to enter
  with less or accept greater risk; no initial state should require debt or
  repeated grind.
- Catch-up or recovery assistance may be approved after prolonged absence or
  a setback, but it must be bounded, disclosed, and not reset or punish
  established progress.
- No sunk cost timer, streak penalty, negative balance, or repeated low-value
  task may be used as a default retention mechanic.

### 8.2 Proposed progression curve guardrail

```text
progression_access = authoritative quest/faction/crafting/hideout policy
economic_access    = entitlement + owned inventory + approved market/service action
```

Economic access may improve speed or options but must not make the core raid
unavailable. A standing or faction gate must provide a free or lower-cost
legitimate route and must not preserve a one-sided monopoly for every useful
action.

Any "expected earnings" formula is proposal-only and must be measured with
player choice and cost distributions:

```text
net_raid_value = retained_or_extracted_item_value
               - preparation_cost
               - approved_service_cost
               - realized loss/risk cost
```

Every term and threshold is **TBD**. The result is not a compensation guarantee
and must not determine loot or currency grants directly.

## 9. Anti-inflation and anti-abuse model

### 9.1 Inflation guardrails

The system should maintain a bounded view of:

- currency created;
- currency removed;
- currency pending;
- currency held by the top eligible account cohorts;
- high-volume sink/source ratio;
- rapid balance change;
- item inventories entering or leaving sinks;
- market and service price revision effects.

Production alert thresholds, concentration limits, and sampling methods are
**TBD**. Economy tuning is diagnostic and staged; it must not trigger surprise
grants, confiscations, or retroactive penalties.

Any mitigation follows a ladder:

1. **Observe:** collect trusted event evidence and show an operator analysis.
2. **Diagnose:** correlate source, sink, item, version, and cohort behavior.
3. **Contain:** apply approved rate limits or disable an affected data source.
4. **Correct:** append a transparent compensation or sink correction.
5. **Recover:** replay pending transactions and publish user-visible status.

### 9.2 Abuse patterns

Required controls include:

| Abuse pattern | Required control |
|---|---|
| Forged source event or arbitrary balance grant | Authenticated producer and server-owned rule |
| Replay of reward or refund | Currency operation idempotency and original receipt |
| Same key with changed subject, amount, or source | Reject/quarantine key mismatch |
| Collusive price or trade cycling | Trusted marketplace evidence and outlier review |
| Rapid low-risk repeated claims | Server unique-event constraints and scope review |
| Bot-assisted loot or event farming | Source uniqueness, rate analysis, and security response |
| Currency split across linked identities | Subject policy and anti-abuse review, no automatic guilt |
| Negative or fractional forged amount | Strict schema and precision validation |
| Race between spend, refund, and market settlement | Account/currency serialization or approved reservation protocol |
| Exploit of stale price or formula revision | Revision pinning and server revalidation |
| Price poisoning or list of fabricated quotes | Marketplace order evidence, no client-only value |
| Operator correction as covert mint | Dual authorization, reason, and compensating audit |

Controls must protect legitimate retries and recovery. Abnormal telemetry does
not itself prove wrongdoing; a separate Security and Moderation review owns
enforcement.

## 10. Transaction boundaries

Each balance or economic effect is one logical operation with a stable
idempotency key and durable outcome.

```text
EconomicOperation
  operation_id
  operation_type
  subject_ref
  currency_id
  amount
  source_or_sink_ref
  policy_revision
  idempotency_key
  precondition_refs[]
  status          // requested, pending, committed, rejected, reconciled
  receipt_ref
```

### 10.1 Boundary responsibilities

| Operation | Economy responsibility | Other owner responsibility |
|---|---|---|
| Quest reward | Verify entitlement and apply currency | Quest owns completion and entitlement |
| Crafting fee | Validate and debit approved fee | Crafting owns item conversion; Inventory owns inventory |
| Marketplace purchase | Consume approved fee policy, if fee is owned here | Marketplace owns listing, escrow, and settlement |
| Hideout upgrade | Debit approved currency | Hideout owns facility state and prerequisites |
| Raid kit purchase | Validate and debit preparation cost | Inventory owns kit/reservation; Raid owns eligibility |
| Refund/correction | Append reversal or compensation | Origin owner supplies reason and original operation |

Marketplace settlement is excluded: Economy supplies rule definitions and
currency mutation assistance only where the transaction contract approves.
Marketplace owns the buyer/seller/listing lifecycle and final settlement.

### 10.2 Commit and recovery state

```mermaid
stateDiagram-v2
  [*] --> Requested
  Requested --> Rejected: invalid source, payload, scope, or revision
  Requested --> Pending: prerequisite or atomic cross-service commit outstanding
  Pending --> Committed: authoritative commit and receipt durable
  Pending --> Rejected: authoritative prerequisite cancelled
  Pending --> Reconciled: compensating resolution returns the original logical outcome
  Rejected --> [*]
  Committed --> [*]
  Reconciled --> [*]
```

No pending operation may be represented as success or a repeated source.
At-least-once delivery requires convergence:

- same key and payload returns the original receipt;
- different payload under the key is quarantined;
- cross-service commits use a durable outbox/inbox or equivalent approved
  reconciliation protocol;
- an operation must remain reserved or visibly pending until its result is
  durable;
- retries are bounded and do not block raid simulation.

Storage technology and consistency implementation remain with Persistence
and Data (#27). Economy owns the logical operation and invariants, not schema
and deployment internals.

## 11. Telemetry

Minimum trusted server/service event families:

- `economy_source_entitlement_created`
- `economy_currency_committed`
- `economy_currency_rejected`
- `economy_sink_requested`
- `economy_sink_committed`
- `economy_refund_or_correction_committed`
- `economy_operation_pending`
- `economy_operation_reconciled`
- `economy_duplicate_key_detected`
- `economy_key_payload_mismatch`
- `economy_content_validation_failed`
- `economy_policy_revision_applied`

Events must correlate operation ID, idempotency key reference, subject scope,
currency ID, source/sink type, policy revision, schema version, before/after
balance class or bucket, outcome, reason code, and trusted producer. Raw
balances, full ledgers, credentials, or unrelated private account data must not
be logged unnecessarily. Avoid high-cardinality item and player labels.

Required aggregate measures:

- gross source and sink volume;
- source/sink count and cancellation/rejection distribution;
- pending balance and reconciliation age;
- retry and duplicate-key frequency;
- key-payload mismatches;
- concentration and velocity with privacy-safe cohorts;
- price-policy revision and valuation dispersion;
- item flow from acquisition through conversion, listing, sink, or loss;
- outlier source/sink ratios by approved segment;
- correction/refund volume and latency.

Sampling, retention, dashboards, alert thresholds, privacy review, and numeric
targets are **TBD**. Metrics must be interpreted with play-mode, item utility,
and cohort context; time spent or balance size alone is not evidence of abuse
or fun.

## 12. Edge and recovery cases

- A RaidResult arrives before Loot/Inventory settlement: retain economic intent
  pending and never infer credit.
- Loot is extracted but item conversion policy is unavailable: remain pending
  until the policy can be resolved or an approved refund/reconciliation occurs.
- A player retries a kit purchase after timeout: return the original receipt,
  never debit twice.
- A sink succeeds while an Economy receipt is lost: query the operation by key
  and return committed status; do not reverse a durable result speculatively.
- A source and sink commit concurrently: serialize or reserve by currency scope
  and revision.
- A listing, quest, crafting, or refund changes while an operation is pending:
  validate the original policy revision or revalidate an approved migration;
  never apply an unintended new fee.
- Currency precision or bounds fail: reject whole operation and preserve state.
- Unsupported currency/item/context/price policy appears: fail closed.
- Account scope or region changes: follow Identity/Persistence policy and never
  migrate balances silently.
- Operator correction duplicates an existing refund: identify the original
  operation and append no more than one compensation.
- A player disconnects: the request remains pending or recoverable by operation
  key; the UI shows pending, not success.

## 13. Abuse and test evaluation

### 13.1 Unit and contract tests

- Currency definition and scope validation.
- Positive/zero/negative/precision/boundary amount handling.
- Source entitlement by rule, subject, source event, and revision.
- Sink preconditions, fees, cancellation refund, and full-debit behavior.
- Same-key/same-payload replay; same-key/different-payload rejection.
- Append-only ledger correction and original-operation linkage.
- Stale or unsupported policy revision rejection.
- Currency transfer/race serialization and negative-balance prevention.
- Valuation input validation and formula revision isolation.

### 13.2 Integration and recovery tests

- Quest, raid, loot, inventory, crafting, hideout, and faction economic intents
  produce exactly one durable credit/debit.
- Marketplace settlement can be tested only through Marketplace's boundary,
  proving no listing or escrow logic was copied into Economy.
- Timeout before/after commit, service restart, outbox replay, and reconnect.
- Refund after source/sink commit and correction after duplicate detection.
- Cross-service partial commits settle to one original outcome or reconciliation.
- Price/catalog rollout and rollback preserve historical receipts.

### 13.3 Multiplayer and adversarial tests

- Two sessions spend or transfer the same currency concurrently.
- Replay, reordered, forged, mismatched, negative, and fractioned requests.
- Linked-account, party, and subject-scope confusion.
- Stale marketplace quotes or client-inferred value entering an economic action.
- Request flooding and high-cardinality telemetry abuse.
- Attempted direct client mutation or raid-server balance write.

### 13.4 Player-product tests

- A poor raid or mistake offers a lower-cost viable recovery route.
- The player can understand costs, fees, pending status, and consequences.
- Lower-risk and higher-risk preparation choices differ without hidden values.
- No core raid action becomes economically mandatory or debt-gated.
- A quest/faction/crafting/hideout payoff is readable and optional where
  authored.
- Accessibility and localization expose every required economic condition.

### 13.5 Econometric evaluation

Before/after staged release, evaluate:

```text
net_source_sink_gap = approved credits - approved sinks - approved reversals
value_flow_retention = settled/converted item and currency flow by approved cohort
recovery_cost = measured resource cost after setback
choice_diversity = use distribution across preparation and progression options
abuse_signal = reviewed exceptional source/sink patterns with false-positive check
```

Formula definitions, datasets, cohorts, thresholds, and targets are **TBD**.
Evaluation must account for legitimate changes in item availability and player
cohort. No use of aggregate "engagement" as a reason to increase grind.

## 14. Staged test and evaluation plan

### Stage 0: Contract approval

No implementation or seed balance is authorized.

- Approve one or a bounded set of currency definitions and scopes.
- Approve the logical ledger and operation record.
- Agree economy boundaries with Quest, Loot, Inventory, Crafting, Hideout,
  Faction, Marketplace, Persistence, Security, and UI/UX.
- Approve player-language catalog and source/sink descriptions.
- Publish numeric targets and every balance formula as **TBD** until gated.

**Exit evidence:** approved contract, owner sign-offs, no unresolved
cross-owner write authority, and a negative test matrix.

### Stage 1: Isolated economic ledger

- Implement only contract-level account balance and operation semantics.
- Exercise source, sink, refund, duplicate, and correction behavior.
- Verify precision, bounds, idempotency, and append-only correction.
- Add trusted event emission and operator reconciliation views.

**Exit evidence:** deterministic unit and recovery tests pass at the approved
boundary; no item, listing, or player-facing flow is coded into this stage.

### Stage 2: First-raider loop integration

- Add approved terminal-raider reward and prepared-kit price intents.
- Integrate with Loot/Inventory, Raid, and Quest as read/settlement contracts.
- Verify extracted, killed, abandoned, disconnected, and aborted outcomes.
- Add non-punitive recovery route for a player with low balance.

**Exit evidence:** exactly one economic receipt for every test result,
pending-state recovery works, and a poor raid remains able to attempt the core
loop.

### Stage 3: Crafting, hideout, and faction

- Integrate only explicit fee or reward policies.
- Verify recipe, work, upgrade, standing, and quest dependencies.
- Ensure no hidden fee or faction-only necessity.
- Run stale revision, cancellation, and concurrent operation tests.

**Exit evidence:** dependent systems emit only entitlement/action intents;
their item and state mutations remain authoritative in their own owners.

### Stage 4: Marketplace shadow and read-only economics

The Marketplace owner operates listing and settlement. Economy provides approved
currency rules and may consume committed settlement receipts for analytics.
Run read-only quote/valuation and fee-preview paths where approved.

**Exit evidence:** no listing settlement, escrow, or order matching is
duplicated in Economy; observable marketplace receipts reconcile.

### Stage 5: Staged live tuning

- Stage new policy with offline replay and a bounded rollout.
- Compare sources, sinks, concentration, recovery cost, and choice diversity.
- Roll back policy or content without rewriting historical ledgers.
- Add emergency sink/source correction only through audited compensation.

**Exit evidence:** approved balance owner, operator, telemetry, privacy, and
Security acceptance at TBD rollout thresholds.

## 15. Blocking decisions

Before implementation, the following owners must approve:

- **Product:** first-slice currency count, scope, and player meaning.
- **Economy:** ledger invariants, precision, bounds, source/sink catalog,
  valuation policy, fee policy, revision and migration rules.
- **Content:** canonical item/category/property relationships and approved
  valuation inputs.
- **Inventory/Raid/Loot:** kit cost, extracted loot conversion, loss and
  terminal-result contracts.
- **Quest/Faction/Hideout/Crafting/Medical:** entitlement and fee boundaries,
  finite reward needs, and recovery alternatives.
- **Marketplace:** settlement boundary and whether Economy supplies any fee rule.
- **Persistence/Backend:** transaction and reconciliation protocol; no
  technology is selected here.
- **Identity/UI/Accessibility/Privacy:** subject scope, readable balance and
  fee presentation, and data minimization.
- **QA/Security/Performance/Telemetry/Operations:** test environments,
  abuse controls, measurable targets, rollback, and incident process.

All numeric amounts, coefficients, thresholds, windows, caps, catalog counts,
rates, latency budgets, throughput budgets, retention periods, alert thresholds,
and production dates remain **TBD**. A proposed formula is not balance approval.

## 16. Acceptance criteria

Economy and Pricing is ready for implementation only when:

1. Currency, scope, precision, balance bounds, and transferability are approved.
2. Every source and sink has an authoritative owner and stable event/intent
   contract.
3. Item value consumes canonical item data and documented owner inputs, never
   client assertions or self-referential listing behavior.
4. Quest, faction, raid, crafting, hideout, and loot contracts have no economy
   write outside their approved boundaries.
5. Marketplace retains listing and settlement ownership.
6. Persisted operations are append-only, idempotent, recoverable, and reversible
   through compensation.
7. The player can see cost, outcome, pending status, and a recovery route.
8. The core raid and progression options remain viable after setbacks without
   mandatory grind or debt.
9. Inflation, abuse, correction, telemetry, privacy, and staged-tuning gates
   have approved owners and measurable TBD targets.
10. No hardcoded balance values, live formulas, seed data, persistence choices,
    or copied market mechanics have been introduced.

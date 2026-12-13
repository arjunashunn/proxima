# Loot and Rewards Foundation

**Status:** Proposed foundation contract; not implemented  
**Scope:** Loot discovery, acquisition, raid-local provenance, and terminal reward settlement for the first authoritative raid  
**Owner:** Loot and Rewards (#14)  
**Upstream dependencies:** Inventory (`docs/design/INVENTORY_FOUNDATION.md` is a proposal, not an approved contract), Raid and Extraction Lifecycle (#15), Content Definitions (#44), Combat, AI, Level/Environment, and Persistence

**Implementation note:** The current branch adds a bounded Unreal search/take path with server-issued browse snapshots, invalidation, Inventory transfer integration, and composition from authenticated participant bootstrap. The runtime uses provisional 20-slot participant capacity, 250 cm interaction reach, and a 6-token/3-per-second request budget; these are implementation defaults, not approved balance or canonical schema. The GameMode item-definition allowlist remains empty until Content Definitions supplies approved entries. See [First-raid loot browsing and taking](LOOT_INTERACTION_BETA.md).

This document defines subsystem boundaries and first-slice interfaces only. It does not select economy prices, currencies, item fields, loot tables, or game-specific drops. Numeric odds, quantities, capacities, loss rules, and spawn layouts are **UNKNOWN** and require approved upstream contracts and balancing.

## 1. Purpose

Create deterministic, server-authoritative loot that gives the first raid readable choices without putting loot ownership in the client.

Player Experience Goals:
- Understand whether a visible container or dropped item is discoverable and can be interacted with.
- Make route and commitment choices using visible or discoverable risk rather than hidden random grants.
- Acquire loot through an audited server transaction and carry it in Inventory.
- Know whether loot remains raid-local or is eligible to persist after a valid extraction.
- Receive terminal raid rewards only once and only when the server determines eligibility.

## 2. User Stories

- As a raider, I can discover and request loot from a server-owned container or drop, then see the authoritative result.
- As a raider, I can choose to carry less loot immediately, or risk carrying greater value deeper into the raid.
- As a raider, I can leave by extraction and have only loot eligible for settlement added to my persistent inventory.
- As a raider who is eliminated or disconnects, I lose or retain loot only according to the approved Raid loss policy; the Loot system never invents a different policy.
- As a party participant, loot visibility and claim behavior follow an approved, identity-based party rule.
- As a backend or QA operator, I can replay every loot state change from immutable provenance and idempotency records.

## 3. State Model

```mermaid
stateDiagram-v2
    [*] --> Seeded
    Seeded --> Discovered: server records first authorized observation
    Discovered --> Reserved: validated claim/transfer request
    Reserved --> InRaidInventory: Inventory owner commits transfer
    Reserved --> Available: commit failure or reservation timeout
    InRaidInventory --> HeldForSettlement: participant extraction completes
    InRaidInventory --> RaidLocalLoss: participant terminal loss
    HeldForSettlement --> Settled: Persistence commit succeeds
    Settled --> [*]
    Available --> Reserved: new authorized claim
    RaidLocalLoss --> [*]
```

The states and transitions are conceptual. Canonical state storage belongs to the Inventory and Raid/Persistence contracts. Loot and Rewards must not maintain a second mutable inventory authority.

## 4. First-Raid Loot Placement and Provenance

The dedicated server owns all placement decisions. For each raid instance, it must:

1. Establish a server seed and approved content/configuration version.
2. Resolve placements only from approved spawn/placement records provided by Level/Environment and Content Definitions.
3. Create every container, drop, and reward candidate with a unique `LootInstanceId`.
4. Bind placement to a raid instance, participant policy, map location, and provenance record.
5. Replicate only the discoverable state needed by clients.

Provenance for a loot instance must include:

- `loot_instance_id`
- `raid_instance_id`
- raid seed and content/configuration versions
- placement source (`world_container`, `world_drop`, `elimination_drop`, or **UNKNOWN approved source class**)
- source entity/container ID
- item definition ID or reference
- quantity and instance properties as supplied by the canonical item contract
- placement and first-discovery timestamps
- reservation/claim state and terminal disposition

**No first-raid loot table is borrowed or invented here.** First-slice item availability, spawn density, container archetypes, rarity bands, quantity ranges, and enemy drop behavior are **UNKNOWN** pending Content Definitions and Level/Environment approval.

The server may pre-place loot deterministically or generate it on a controlled server path. Client scripts, replicated labels, or display-only previews must not create loot.

## 5. Discovery and Eligibility Interfaces

The Loot and Rewards owner exposes proposal-only abstract interfaces. Names are contract boundaries, not implementation APIs.

```text
DiscoverLoot(raid_context, participant_identity, target_entity)
  -> authorized_discovery_reference or denied(reason)

QueryLootEligibility(raid_context, participant_identity, loot_instance)
  -> eligible / denied
  -> may include an approved denial reason and claimed-by state

ReserveLoot(raid_context, participant_identity, loot_instance, requested_quantity)
  -> reservation_id or denied(reason)
  -> reservation is short-lived and server-authoritative

CommitLootTransfer(reservation_id)
  -> inventory_transaction_id or failure

ProposeTerminalRewards(raid_context, participant_id, raid_result)
  -> immutable RewardSettlementReference
```

Discovery and claim eligibility must validate:
- participant belongs to the active raid and a valid raid state;
- target is discoverable in the authoritative world;
- participant and target satisfy identity/party/container policy;
- target/loot state is available and reservation is not stale;
- the requested quantity and item properties satisfy Inventory rules;
- the request has no duplicate in-flight or replayed claim key.

Party loot visibility, personal loot, free-for-all, claim timers, and restrictions are **UNKNOWN**. Loot and Rewards must consume an approved policy rather than define or duplicate one here.

## 6. Interaction and Inventory Contract

Upstream **Inventory** must own item schema, item ownership, containers, capacity/weight, stacking, durability/property ownership, and transfer state. Loot and Rewards owns selection/provenance and raid reward eligibility, but does not directly mutate canonical account inventory.

Required integration sequence:

1. Loot server validates discovery and reserves a raid-local loot instance.
2. The Inventory owner validates destination capacity/ownership and executes a server-side transfer.
3. Loot and Rewards marks the source consumed only after Inventory success.
4. The resulting inventory transaction ID is recorded with loot provenance.
5. Failure does not create hidden partial transfers.

If Inventory is absent or unavailable, no acquisition may report success. A reservation may be released after a bounded server policy. Existing Inventory rejection reasons remain authoritative and must be returned in a sanitized form.

## 7. Reward Eligibility and Settlement

There are two different grant classes:

1. **Raid-looted inventory:** inventory acquired during the raid and eligible for settlement after a successful extraction.
2. **Explicit terminal rewards:** rewards issued because of a qualifying raid outcome, objective, quest, or participation rule. Terminal reward schemas and ownership belong to the initiating system or Quest/Progression; Loot and Rewards supplies idempotent grant mechanics and provenance.

Loot and Rewards must receive, not fabricate, a terminal raid result containing at least:
- raid instance and participant identity;
- authoritative outcome and reason;
- server-finalized loot snapshot/reference;
- result version and idempotency key;
- approved extraction or loss disposition.

Eligibility rules:
- `Extracted`: settle loot approved in the inventory snapshot and only the eligible terminal rewards attached to the result.
- `Killed`, `Abandoned`, `Disconnected`, or `Aborted`: apply only the loss/recovery policy supplied by Raid/Persistence. Loot and Rewards must not override it.
- Same-tick extraction and elimination follow the Raid winner rule and settlement state already established by Raid authority.
- Retries must converge on the original settlement decision.

Settlement is atomic or use a durable reversible reconciliation state as required by Persistence. The Raid result, Inventory transaction, and Loot provenance must share a settlement/reference key. Currency and economic settlement are explicitly outside this subsystem and **UNKNOWN** to Economy and Pricing.

## 8. Server Authority

The dedicated server or designated authoritative host owns:
- placement and loot instance creation;
- discoverable state and first observation;
- reservations, claims, quantities, and source consumption;
- raid-local loot snapshot for terminal settlement;
- terminal reward candidate eligibility;
- provenance, audit sequence, and idempotency.

The client may send discovery, interaction, and transfer requests and may present server-confirmed state. It may not create items, alter quantities, claim unobserved loot, or infer persistence success.

## 9. Anti-Duplication and Recovery

Every mutation must use an approved idempotency key:
- raid placement should be unique per raid instance and source;
- claim/reservation requests should include a client request ID plus raid/participant/session context;
- Inventory transfer should share the reservation key;
- terminal reward application should use the Raid result idempotency key;
- retry delivery must return the original result or a reconciliation status, never a second grant.

Required recovery invariants:
- placement resolution is applied once per raid instance/seed/source;
- only one reservation may own an available loot instance;
- source consumption occurs once;
- Inventory success before Loot source consumption is reconciled with the source and transaction records;
- source consumption before Inventory success is reconciled, never silently rolled forward;
- post-crash settlement resumes through durable state and cannot synthesize missing loot;
- reconnect cannot re-discover or re-claim the same loot into a second destination.

Security and abuse tests must treat tampered quantities, stale reservations, replayed RPCs, mismatched identity, simultaneous claims, and same-tick terminal transitions as invalid or reconciled outcomes.

## 10. Meaningful Risk and Reward

The design is intended to make loot create choices:
- reveal major hazards and routes where product design is committed;
- make value, weight, carrying burden, or extraction exposure meaningful through approved upstream systems;
- allow avoidance, investigation, evasion, distraction, or combat as viable responses;
- let first-raiders extract smaller lower-risk gains or continue toward uncertain rewards;
- preserve stakes at elimination: terminal loss policy must be legible before commitment.

No specific balance numbers are approved in this foundation. The following values are **UNKNOWN** and require balancing:
- loot probability and quantity distributions;
- rarity/value bands and currency values;
- carry weight/capacity and encumbrance penalties;
- survival versus risk thresholds;
- drop-on-death behavior and item decay;
- party distribution and contested-claim timing;
- raid boss, guard, objective, and exploration reward weighting;
- first-raid fixed grants or catch-up protection.

Loot must not make combat the only viable activity. Conversely, the guard or other hostile encounter must not create unavoidable failure or arbitrary loot denial. Exact player and AI balance belongs to their owners.

## 11. Edge Cases

- Duplicate discovery or pickup RPC: return one authoritative state.
- Participant leaves the interaction range or is terminal: cancel reservation or preserve it according to the approved timeout.
- Container or source is destroyed: no duplicate drop may be created.
- Item schema/version becomes unsupported: deny acquisition and record a data-error reason.
- Inventory capacity changes during reservation: reject or revalidate before commit.
- Settlement arrives before inventory commit: queue durable reconciliation.
- Settlement retries after commit: return committed status and no second mutation.
- Server crash after reservation: recover or release; never create an item.
- Server crash after transfer commit: reconstruct provenance and complete or reconcile settlement.
- Party member changes: revalidate identity and party policy; stale membership cannot claim.
- Unsupported loot source or terminal reward: fail closed and do not grant.

## 12. Acceptance Tests

### Unit tests
- Deterministic placement generation for a raid seed and content version.
- Provenance creation and source consumption state transitions.
- Discovery/eligibility allow and deny matrix.
- Reservation timeout, stale claim, duplicate claim, and replay handling.
- Reward eligibility for each terminal outcome.
- Idempotent terminal reward calculation.

### Inventory/raid integration tests
- Successful Loot reservation and Inventory commit create one source consumption and one inventory transaction.
- Inventory rejection releases or reconciles the reservation without item loss or duplication.
- Successful extraction submits an immutable RaidResult and settles exactly once.
- Killed, disconnected, abandoned, and aborted outcomes apply the approved loss/recovery policy.
- Reconnect does not produce duplicate pickup or reward state.
- Elimination and extraction completion in the same tick uses the Raid-authoritative outcome.

### Multiplayer and adversarial tests
- Two participants cannot reserve or claim the same loot instance.
- Repeated stale or forged RPCs cannot alter quantity or destination.
- Identity mismatch and party-policy mismatch deny transfer.
- Packet loss/retry produces the original committed or denial result.
- Client attempts cannot place, grant, or persist loot.
- High-contention pickup remains bounded and does not block raid ticks.

### Persistence and recovery tests
- Crash during placement, reservation, transfer, and settlement has one recovery outcome.
- Retry after Inventory commit but before source update converges once.
- Retry after source update but before durable settlement reconciles safely.
- Settlement after server crash produces no duplicate item or reward.
- Repeated RaidResult delivery remains idempotent.

### Product/UX tests
- First-raiders receive server-confirmed discovery and claim feedback.
- Claim, loss, extraction, and reward outcomes are legible and map to authoritative state.
- Loot choice creates at least one lower-risk and one higher-risk route or objective in the approved level design.
- No mandatory combat is required for every viable reward path.

## 13. Blocking Decisions

The following are required before implementation:
- Canonical Inventory item schema and transfer/transaction API: Inventory owner.
- Canonical party loot policy: Raid/Networking or product contract owner.
- Loss-on-death, reconnect, and server-crash settlement policy: Raid, Persistence, and product owners.
- First-raid placement sources, content definitions, and approved spawn volumes: Level/Environment and Content Definitions.
- Terminal reward sources and reward schema: Quest/Progression or the owning system.
- Economics, currency, and price interfaces: Economy and Pricing.
- Numeric performance, reservation, and settlement budgets: Performance and Persistence.
- Backoff, audit retention, privacy, and cheat-detection policy: Security and Telemetry.

Until those decisions exist, this document is a contract proposal only.

# Equipment and Armor Foundation Specification

**Status:** Proposed architecture contract; documentation only; not implementation-approved  
**Scope:** Equipment-slot ownership, armor protection input, durability/loss boundaries, and raid settlement handoff for the first-raid design

**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [COMBAT_FOUNDATION.md](COMBAT_FOUNDATION.md), [INVENTORY_FOUNDATION.md](INVENTORY_FOUNDATION.md), and [WEAPONS_FOUNDATION.md](WEAPONS_FOUNDATION.md)

This document proposes a small, understandable equipment contract. It does not
approve armor in the first guard raid, a damage formula, an armor catalog,
item counts, wear numbers, repair progression, or economics.

## 1. Purpose

Make equipped protection predictable: a player should know what slot an item
occupies, whether it is compatible, whether it is currently usable, and how
its protection participates in an authoritative combat transaction.

Armor must not bypass Inventory ownership or Combat authority. Inventory owns
where an item instance is located and its transfer. Equipment and Armor owns
slot compatibility, equipped-state rules, and mitigation/wear proposals. Combat
owns hit and damage transaction commitment.

## 2. Player experience goals

- A player can identify the item in each equipment slot.
- An equip or unequip result is immediate and unambiguous.
- A slot change cannot silently duplicate or lose an item instance.
- Protection feedback states a gameplay outcome, not hidden server internals.
- If damage or wear is enabled, the player can understand whether armor
  absorbed a hit, was bypassed, or became unusable.
- The UI does not expose balancing tables, internal transaction keys, or
  inventory database state.
- Removing, breaking, or losing protection has a visible and consistent
  outcome.

## 3. User stories

1. **US-E1 — Prepared kit:** As a participant, I enter with an approved
   loadout snapshot and cannot equip an item outside a compatible slot.
2. **US-E2 — Equip:** As a participant, I move an owned raid item into one
   compatible equipment slot through one server-confirmed transaction.
3. **US-E3 — Unequip:** As a participant, I remove an equipped item into an
   available authorized inventory container.
4. **US-E4 — Swap:** As a participant, I swap compatible equipped items without
   duplicate or intermediate loss.
5. **US-E5 — Protection:** As a participant, I receive a server-authoritative
   combat result that considers approved equipped armor without claiming armor
   behavior that was not implemented.
6. **US-E6 — Wear:** As a participant, when approved durability exists, I can
   understand how an equipped item's usable state changed after an authoritative
   hit.
7. **US-E7 — Loss:** As a participant, I receive the raid's approved extraction
   or loss outcome for equipped armor without a fabricated grant or duplicate
   loss.
8. **US-E8 — Retry:** As a participant or server, I repeat an equip, unequip,
   or protection transaction and receive the original result.

## 4. First guard-slice decision

**Armor is excluded from the first guard slice unless explicitly approved.**

The first guard encounter may proceed with the no-armor or no-mitigation policy
defined and approved by Combat. This document does not imply that the guard or
player has armor. It also does not authorize armor content, armor attachments,
armor damage formulas, armor durability, or armor loss in the first executable
raid.

Armor can enter a later implementation only after Product and the Combat,
Inventory, Content, Raid, UI/UX, Persistence, QA, Security, and Performance
owners approve:

- slot and item schemas;
- protection semantics and hit-region mapping;
- any durability and loss policy;
- numeric tuning and performance budgets;
- test evidence and UX copy.

## 5. Equipment-slot contract

The proposal uses a compact set of durable slot identities:

| Slot | Accepts | Contract |
|---|---|---|
| `Head` | Head protection category | At most one item |
| `Torso` | Torso protection category | At most one item |
| `Arms` | Arm protection category | At most one item |
| `Legs` | Leg protection category | At most one item |

Additional slots such as hands or feet are not proposed in the first slice and
must not be silently inferred. The slot set is an interface vocabulary, not a
catalog count or art requirement.

A slot record contains:

```text
EquipmentSlotRef
  slot_id
  slot_schema_version

EquippedItemRef
  raid_instance_id
  participant_id
  slot_id
  item_instance_id
  item_definition_id
  item_schema_version
  equipped_state_version

EquipmentChangeRequest
  raid_instance_id
  participant_id
  item_instance_id
  source_container_id
  destination_slot_id?       // equip
  source_slot_id?            // unequip
  destination_container_id?  // unequip
  request_sequence
  idempotency_key

EquipmentChangeReceipt
  change_id
  accepted_or_rejected
  resulting_slot_refs[]
  resulting_state_version
  reason_code?
  idempotency_key
```

Names are proposals, not approved Unreal types or RPC names.

An item must satisfy all of the following before it can enter a slot:

1. The item exists in a container or slot owned by the participant.
2. The item definition and schema version are supported.
3. The item is authorized for the target slot.
4. The item is in an usable, or explicitly allowed repair/disable state.
5. The destination capacity rule permits the item.
6. The raid state permits equipment mutation.
7. No conflicting concurrent equip operation is active.

The server applies equip, unequip, and swap as one logical state transition.
The UI receives one receipt and resulting slot/container state. Optimistic UI
may show intent only and must roll back or reconcile to the authoritative
receipt.

## 6. Protection contract

Armor, if enabled, supplies `MitigationProposal` inputs to Combat. Armor does
not apply health mutations and does not determine elimination. Combat remains
the final writer of health, damage, terminal state, and combat events.

The logical boundary is:

```text
server accepted hit
  -> Combat validates action and target
  -> Armor resolves equipped coverage for the canonical hit region
  -> Armor returns bounded mitigation and wear proposals
  -> Combat validates proposal bounds and cross-owner ordering
  -> Combat applies one idempotent final damage transaction
  -> Combat/Inventory commit wear and terminal state atomically or reconcile
```

```text
ArmorProtectionRequest
  raid_instance_id
  combat_transaction_id
  target_participant_id
  canonical_hit_region
  attack/action reference
  server_action_sequence
  approved_schema_version

ArmorProtectionProposal
  combat_transaction_id
  mitigation_category?      // approved policy vocabulary
  bounded_mitigation_value? // number only if a numeric contract is approved
  armor_instance_refs[]
  wear_proposals[]
  result_reason_codes[]
  proposal_schema_version
```

No numeric field is introduced or approved above. The first guard slice may
return only a no-mitigation/no-wear proposal. Unknown hit regions, unsupported
armor schemas, conflicting wear proposals, or malformed values fail closed:
reject or quarantine that protection contribution and emit server diagnostics.
Armor must never receive client-calculated damage or accept client-supplied
health.

### 6.1 Canonical hit-region mapping

Combat supplies canonical hit-region identity. Armor maps that identity to slot
coverage according to server-owned content. The mapping must be deterministic
and versioned.

The contract does not prescribe a hitbox layout, body segmentation, penetration
rule, or region-to-slot overlap. It does not allow clients to claim that armor
covered a hit or that a region was protected.

### 6.2 Damage and mitigation ordering

Combat is responsible for a documented, deterministic order across:

1. attack/action result;
2. armor or other mitigation inputs;
3. final bounded damage;
4. health mutation;
5. wear mutations;
6. elimination and raid events.

Exact formula, armor classes, resistances, rounding, penetration, and clamping
remain undecided and must be approved separately. Armor may not be modeled as
an inferred percentage or amount by this foundation.

## 7. Combat input boundary

The `Combat -> Armor -> Combat` boundary accepts server data only:

- stable raid and participant IDs;
- canonical server combat transaction/action IDs;
- server-produced hit region and accepted hit state;
- server-owned weapon/action reference and schema version;
- server sequence and approved protection configuration.

It rejects:

- client-supplied final damage or health;
- client-selected armor or armor value;
- client-created hit regions or hit transaction IDs;
- stale protection configuration;
- duplicate mitigation for the same combat transaction;
- unknown item/slot/profile/schema references.

Repeated protection resolution for an accepted hit returns the original
proposal or harmless duplicate state. It must not apply wear or damage twice.
Combat must own the idempotency key and Armor must not publish an independent
health or elimination event.

## 8. Inventory ownership

| Record | Authoritative writer | Consumer |
|---|---|---|
| Canonical armor item definition | Content Definitions and Balance | Inventory, Armor, Combat |
| Raid-local item instance and location | Dedicated raid server under Inventory rules | Equipment, UI, settlement |
| Equipped-slot record | Dedicated raid server under Equipment rules | Armor, UI, snapshot |
| Durable wear/condition record | Equipment and Inventory through one atomic server transaction | Armor, UI, settlement |
| Extracted armor state | Inventory/Persistence settlement | Account read models |
| Lost, destroyed, or rejected state | Raid/Inventory approved terminal policy | UI, settlement, reconciliation |

Inventory remains responsible for exactly one location per raid-local item
instance: participant container, world container, or one equipment slot.
Equipment cannot create a second copy. Armor cannot transfer or grant an item.
Slot and container mutations that move the same item must be one Inventory
transaction or remain in an explicit reconciliable pending state.

At raid freeze, the Raid/Extraction owner supplies the raid result and
participant snapshot reference. Inventory validates the final equipment and
container graph. It then commits extracted items only through the approved
settlement boundary; the raid server and client do not write account
inventory directly.

## 9. Durability and loss decision points

Durability is not enabled unless a later approval names it, the wear schema,
and the numerical or category policy.

If enabled, the only required decision points are:

1. **Equip validation:** reject or allow items in unusable/broken state.
2. **Authoritative hit:** after Combat accepts a hit, create at most one wear
   proposal for each target transaction.
3. **Wear commit:** Combat and Inventory validate and atomically commit
   resulting wear, or preserve an explicit reconciliation state.
4. **Usability transition:** if approved, the item stops providing protection
   and becomes unequipped or unusable by one documented rule.
5. **Removal/destruction:** if armor becomes unusable or is removed, return the
   item to an approved container state or mark it destroyed/lost.
6. **Raid extraction:** freeze the item instance state and durability at the
   raid snapshot; settle it only under the approved persistence policy.
7. **Raid loss:** apply the approved killed/disconnected/aborted loss policy
   to equipped and carried armor consistently.
8. **Recovery:** repair or recovery progression is out of scope and is not
   implied by the existence of durability.

The contract must explicitly choose whether wear is permanent raid loss,
raid-local wear reset on extraction, persistent wear, or an approved mix.
No repair cost, degradation rate, destruction threshold, restoration method,
or progression gate is specified here.

## 10. State model

```mermaid
stateDiagram-v2
    [*] --> Stored
    Stored --> Equipping: validated equip request
    Equipping --> Equipped: server commit
    Equipping --> Stored: rejected equip
    Equipped --> Unequipping: validated unequip request
    Unequipping --> Stored: server commit
    Unequipping --> Equipped: rejected unequip
    Equipped --> Equipped: approved wear update
    Equipped --> LostOrDestroyed: raid/loss/destruction policy
    Stored --> LostOrDestroyed: raid/loss/destruction policy
    Equipped --> Extracted: successful raid settlement
    Stored --> Extracted: successful raid settlement
    LostOrDestroyed --> [*]
    Extracted --> [*]
```

A pre-raid loadout allocation and post-raid settlement must use the Inventory
foundation's server snapshot and idempotency rules. Disconnection or
elimination does not itself invent an equipment grant or loss; Raid/Inventory
policy determines the terminal outcome.

## 11. Network and persistence model

The dedicated raid server owns live equipment and any armor eligibility state.
Only server-authorized slot and protection state may replicate.

Do not replicate:

- private armor balancing tables;
- client-calculated mitigation or wear;
- server-only transaction history;
- account item location when it would leak another participant's inventory;
- item instance payloads to unauthorized observers.

Replicate only the presentation-relevant state: slot occupancy, equipped item
category/identity approved for the audience, usable/broken state if enabled,
and server-confirmed protection or wear outcome.

Persistence is needed only for the approved raid settlement and the result of
pre-raiding allocation. Live wear, if enabled, must be either durably
restorable from server raid state or explicitly reconstructed by snapshot;
client state is never a recovery source. Recovery must preserve idempotency
and prevent duplicate loss or grant.

## 12. Edge cases

- Duplicate equip/unequip request: return the original receipt.
- Equip and combat resolve concurrently: serialize or return a conflict; the
  accepted combat order determines the protection snapshot.
- Swap with two eligible items: commit atomically or use an explicit pending
  state; never expose one intermediate side as final.
- Unequip with no destination capacity: reject whole operation.
- Same source slot and destination slot: no-op or reject without mutation.
- Item instance is in the wrong container: fail closed.
- Item is destroyed, unsupported, or has an unknown schema: quarantine; no
  fallback to client data.
- Hit and item wear resolve during elimination/extraction: server sequence
  determines the committed state; the approved raid rule decides extraction
  precedence.
- Reconnect: restore only the server-authoritative slot/container graph.
- Server crash after protection commit: recover the combat/slot transaction
  once and never replay health or wear.
- Client attempts to equip a carried item for another participant: reject.
- Client supplies stale slot state: reject and return the current state
  version.
- Same armor transaction key with changed payload: reject/quarantine.
- Unknown hit region or overlap policy: reject protection and emit a diagnostic;
  do not guess coverage.

## 13. Abuse cases

- Forged slot, item owner, item instance, or item category.
- Client submits a damage or mitigation value.
- Client claims that armor blocked or absorbed an accepted hit.
- Repeated equip/swap RPC to duplicate an item or occupy two slots.
- Stale sequence or mismatched idempotency payload used to bypass one-slot
  occupancy.
- Unauthorized access to another participant's loadout or equipped items.
- Wear replay or rollback that applies wear twice or resurrects a destroyed
  item.
- Content tampering to change slot compatibility or protection input.
- Telemetry spoofing to hide repeated protection failures.
- Repeated raid settlement to duplicate extracted armor or apply loss twice.

Mitigations require server validation, stable IDs and schema versions,
idempotency, bounded payloads, authorized state writes, audit events, and
Security/Exploit review.

## 14. Test gates

### Unit tests

- Slot compatibility and one-item-per-slot invariants.
- Equip, unequip, and swap transitions.
- Duplicate requests and same-key/different-payload rejection.
- Item location exactly one of container or slot.
- Hit-region/slot mapping for all approved mappings.
- No-mitigation policy behavior in the first guard slice.
- Armor proposal validation, bounds, stale data, and unknown schema.
- Wear commit, break/disable transition, and idempotency where enabled.
- Terminal elimination/extraction/loss ordering.

### Integration tests

- Inventory allocation to Equipment and back to Inventory.
- `Combat -> Armor -> Combat -> Inventory` hit and wear transaction.
- Raid snapshot freeze and Inventory/Persistence settlement.
- Killed, disconnected, aborted, and server-stopped equipment outcomes.
- Reconnect restore of slot and container state.
- Server crash and repeated backend delivery preserve one logical outcome.
- Rejected armor profile cannot silently remove protection or apply damage.

### Multiplayer tests

- Multiple players equip, unequip, swap, and hit without cross-player mutation.
- Packet loss, reorder, duplicate equip RPC, and stale slot state.
- Simultaneous combat, equip, elimination, extraction, and reconnect.
- Observer state does not expose hidden or unauthorized equipment.
- Concurrent pickup, drop, and equip operations preserve one item location.

### Security/abuse tests

- Spoofed item, owner, slot, hit-region, mitigation, health, and wear payloads.
- Replay and rollback of equip, hit, and settlement keys.
- Rate-limit bypass and mismatched payloads.
- Unauthorized loadout access and cross-participant item movement.
- Tampered item or slot content/configuration.
- Duplicate grant/loss and settlement/reconciliation replay.

### UX and readable-state tests

- The player can identify item and slot occupancy in one view.
- Equip/unequip/swap success, rejection, stale state, and conflict have distinct
  readable results.
- No successful-looking result is shown before the server receipt.
- If armor is disabled, no armor absorption or protection feedback is shown.
- If wear is enabled, wear/disabled feedback is understandable before and after
  a raid outcome.
- Extraction/loss wording does not claim transfer of an item that was not
  committed.

## 15. Measurable acceptance criteria

Numeric values are intentionally not approved. Completion evidence must show:

- **Correctness:** 100% of tested equip, unequip, swap, hit, wear, extraction,
  and loss transactions leave exactly one authoritative item location and
  produce exactly one logical receipt/outcome for the tested idempotency key.
- **Rejection:** 100% of malformed, stale, unauthorized, unknown-schema, and
  mismatched-payload tests produce no mutation.
- **Replay:** 100% of repeated or reordered tested requests return the original
  result or a harmless duplicate state and no second damage/wear/grant/loss.
- **Authority:** 100% of client-forged slot, mitigation, health, and wear tests
  fail server validation.
- **Observability:** 100% of accepted/rejected tested mutations correlate raid,
  participant, item/slot category, request/transaction ID, server sequence,
  schema version, and a stable reason code.
- **Reconciliation:** 100% of injected crash/persistence-timeout cases end in
  one of documented `COMMITTED`, `REJECTED`, or `RECONCILING` outcomes, never
  fabricated success.
- **UX:** every player-facing equip/protection/loss state in the approved UX
  test script matches the server receipt and no hidden state is required to
  interpret the result.

Numeric latency, throughput, tick cost, memory, bandwidth, wear, and
scalability targets require owner and hardware approval. Acceptance reports
must record build ID, engine revision, dedicated-server configuration, hardware,
workload, RTT/loss profile, and p50/p95/p99 measurements without claiming a
pass solely from averages.

## 16. Telemetry

Minimum server-originated event families:

- `equipment_change_requested`
- `equipment_change_completed`
- `equipment_change_rejected`
- `equipment_slot_changed`
- `armor_protection_requested`
- `armor_protection_rejected`
- `armor_protection_applied`
- `armor_wear_committed`
- `armor_wear_rejected`
- `armor_item_lost_or_destroyed`
- `equipment_snapshot_created`
- `equipment_settlement_committed`
- `equipment_settlement_reconciled`

Events should correlate raid, participant, item category/ID policy, slot,
combat transaction, request sequence, idempotency key, schema version, server
sequence/time, and stable reason code. Sampling, retention, cardinality,
alerting, privacy, and dashboard thresholds are **TBD** and must not become a
second inventory or player behavior database.

## 17. Balancing and decision variables

The following must remain undecided or explicitly approved; no value is
invented here:

| Variable | Purpose | Required owner |
|---|---|---|
| Armor inclusion in the first slice | Decide no-armor versus an approved first protection model | Product, Combat, Armor |
| Slot set and slot categories | Define understandable equipped positions | Equipment, Art, UI/UX |
| Item-to-slot compatibility | Prevent confusing or invalid equips | Equipment, Content |
| Hit-region mapping | Define deterministic protection coverage | Combat, Armor, Ballistics |
| Mitigation formula and bounds | Decide protection behavior | Armor, Combat, Balance |
| Penetration and bypass rules | Define exceptions and armor interaction | Armor, Combat, Ballistics |
| Durability enablement | Decide whether wear exists in this milestone | Product, Armor, Inventory |
| Wear and destruction policy | Define usable-state transitions | Armor, Inventory, Balance |
| Repair/recovery progression | Decide whether armor can be restored | Medical/Crafting/Economy owners |
| Prepared-loadout armor | Define what enters the raid | Inventory, Raid, Loot, Product |
| Extraction and loss policy | Define equipped-armors terminal consequence | Inventory, Raid/Extraction, Product |
| Numeric performance budgets | Bound server and replication cost | Performance and Operations |

## 18. Performance gates

No numeric target is approved. Before acceptance, measure:

- equipment validation and atomic state mutation cost;
- combat-to-armor-to-combat resolution cost;
- equipped state and hit/wear replication cost;
- reconnect restoration cost;
- armor snapshot and settlement validation cost;
- reconciliation retries and memory retained for idempotency;
- server tick impact with the approved raid population and item density.

The guard implementation must remain usable even if armor is absent. Any armor
feature must not block or destabilize the basic player/guard loop until the
required acceptance evidence exists.

## 19. Acceptance summary

Equipment and Armor are ready for implementation only when:

1. Product explicitly approves armor inclusion or its exclusion for the first
   guard slice.
2. The slot set, compatible item categories, and item-instance schema are
   approved.
3. Inventory and Equipment authority boundaries and direct-write rules match
   Raid, Backend, and Persistence architecture.
4. Combat supplies canonical hit-region/action/transaction input and owns final
   health and elimination.
5. Armor proposal, mitigation, wear, and idempotency behavior are specified and
   validated.
6. Extraction/loss/destruction/recovery policy is approved.
7. Test harnesses, multiplayer replay, performance budgets, telemetry, UX
   review, and Security/Exploit evidence are available.
8. No implementation adds catalog entries, numeric balance, repair progression,
   insurance, economy, or durability without separate approval.

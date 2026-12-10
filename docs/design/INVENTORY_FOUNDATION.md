# Inventory Foundation Specification

**Status:** Proposal for first-raid review; not implementation-approved  
**Scope:** First-raid carried-item and container ownership, transfer validation, and raid settlement handoff  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [BACKEND_ARCHITECTURE.md](../backend/BACKEND_ARCHITECTURE.md), and [RAID_FOUNDATION_SPEC.md](RAID_FOUNDATION_SPEC.md)

This specification is the contract for item ownership and container transfers inside
the first raid. It does not define loot generation, loot tables, item balance,
market/economy rules, insurance, or persistence-service internals. Those remain
owned by Loot and Rewards, Economy and Pricing, and Persistence and Data.

**Undecided:** item and stack schemas, numeric capacity, weight/volume units,
loss policy, reconnect policy, settlement storage technology, and exact
performance targets. Names below are contract concepts, not approved schemas.

## 1. Purpose

Give the first raid a small, legible inventory surface that creates meaningful
loot choices: keep a useful prepared item, pick up something valuable or
necessary, decide what fits, and risk or extract with the resulting carried
load.

Inventory should support choices without exposing transaction bookkeeping to
the player. The player needs clear ownership and outcome feedback, while the
server owns every mutation and produces an auditable raid result.

## 2. Player experience goals

- Know whether an item is in the player's loadout, carried container, removed
  container, world container, or post-raid account state.
- Make an immediate, understandable choice between taking, dropping, swapping,
  or leaving an item.
- Receive a visible and stable result for every transfer request.
- Avoid repeated or hidden micro-confirmations for routine inventory actions.
- Understand extraction and loss outcomes once, rather than discovering them
  through opaque transaction failures.
- Have at least one meaningful capacity decision where size, weight, utility,
  and extraction risk trade against one another.

The interface should be action-oriented, not accounting-oriented: "Take",
"Drop", "Swap", "Move", and "Extract" are preferable to exposing settlement
keys, reconciliation states, or internal item-instance records.

## 3. User stories

1. **US-I1 — Prepared loadout:** As a participant, I enter with server-approved
   carried items so my kit choices affect the raid.
2. **US-I2 — Pickup:** As a participant, I take an item or stack from an
   eligible server container and it is carried only after authoritative
   validation.
3. **US-I3 — Transfer:** As a participant, I move an item between containers
   available to me, with one logical result and no silent duplication.
4. **US-I4 — Drop:** As a participant, I drop or place an item so the world
   state can record its new container consistently.
5. **US-I5 — Extract:** As an extracted participant, I receive exactly the
   server-approved carried items in the account/character result.
6. **US-I6 — Killed:** As a killed participant, I receive an unambiguous outcome
   and apply the approved raid-loss policy without receiving a fabricated
   extraction grant.
7. **US-I7 — Disconnect/reconnect:** As a reconnecting participant, inventory
   resumes from authoritative raid state before interaction resumes.
8. **US-I8 — Retry:** As a participant or server, I repeat a transfer or
   settlement safely and receive the original logical outcome.

## 4. Ownership and state model

| State or record | Authoritative writer | Reader |
|---|---|---|
| Canonical item definition and ID | Content Definitions and Balance | Inventory, Loot, backend settlement |
| Loadout allocated to a raid participant | Inventory contract; allocated by Raid/Matchmaking flow | Dedicated raid server |
| Raid-local item instances and stacks | Dedicated raid server plus Inventory owner rules | Raid participants, raid UI |
| Participant container contents | Dedicated raid server | Inventory UI and settlement snapshot |
| World/container contents | Dedicated raid server | Participants permitted to interact |
| Raid loot snapshot/reference | Raid/Extraction owner, validated by Inventory | Settlement service |
| Account extraction grant | Inventory and Settlement, persisted by Persistence | Account/character read models |
| Immutable settlement/audit record | Persistence | Operations and reconciliation |

The dedicated raid server owns live mutations and is the only writer for its
raid-local container graph. It must not directly write account inventory or
arbitrary account records. Account writes occur only through the settlement
contract.

### 4.1 Ownership categories

The first slice should distinguish only the ownership categories needed to
prevent ambiguity:

- `ParticipantCarried`: belongs to the participant in their live raid loadout.
- `RaidContainer`: belongs to a raid-world container or loot source.
- `RemovedForRaid`: removed from the pre-raid account state and held by the
  server's raid snapshot according to approved loss policy.
- `Extracted`: committed into durable account/character state.
- `Lost`: removed by the authoritative terminal raid policy.

**Schema undecided:** instance identity, stack identity, durability/wear,
quantity representation, and whether every item is instanced or stackable.

### 4.2 Core state transitions

```mermaid
stateDiagram-v2
    [*] --> PreRaid
    PreRaid --> RaidAllocated: allocation and item validation
    RaidAllocated --> RaidLocal: raid start
    RaidLocal --> RaidLocal: transfer, pickup, drop, swap
    RaidLocal --> Extracted: successful extraction settlement
    RaidLocal --> Lost: killed, abandoned, or approved loss policy
    RaidLocal --> Quarantined: unknown schema or settlement ambiguity
    Extracted --> [*]
    Lost --> [*]
    Quarantined --> Reconciled
    Reconciled --> [*]
```

A transfer changes only raid-local container state until extraction settlement.
Killing or disconnection does not itself invent an account mutation; the raid
result and loss policy determine settlement.

## 5. Container and item model proposals

The following conceptual types are sufficient for the first raid:

```text
InventoryItemRef
  item_id
  item_instance_id?   // undecided whether required
  quantity?           // undecided; required for stack-capable items
  schema_version

InventoryContainer
  container_id
  owner_ref           // participant or raid-world container
  container_type
  capacity_ref        // proposal only; no numeric value approved
  contents[]

InventoryTransferRequest
  raid_instance_id
  participant_id
  source_container_id
  destination_container_id
  item_ref
  requested_quantity?
  request_sequence
  idempotency_key

InventoryTransferReceipt
  transfer_id
  accepted_or_rejected
  resulting_item_ref?
  resulting_state_version
  reason_code?
  idempotency_key
```

An item definition must be known and approved before a container mutation.
Unsupported item IDs or schema versions fail closed. Partial transfers are
allowed only as explicit, singular outcomes: if a stack quantity is
undecided/unsupported, the first slice should reject the operation rather than
silently split or duplicate it.

**Capacity proposal, not balance approval:** Prefer one initial measurement
only. Candidate A is a small fixed slot count per container. Candidate B is
weight or volume. No numeric slots, weights, volumes, or item values are
approved, and both should not be balanced concurrently in the first slice.

**Stacking proposal, not schema approval:** A stack should be represented once
by item definition plus quantity only when content and persistence support
stackable items. The server must normalize quantities, reject zero/negative
values, and forbid duplicate or impossible stack totals. Mixed items must not
inherit stack behavior implicitly.

## 6. Server-authoritative transfer contract

The dedicated raid server accepts only validated requests:

```text
ValidateInventorySnapshot(raid_instance_id, participant_id,
                          inventory_snapshot, idempotency_key)
  -> InventoryValidation

TransferRaidItem(raid_instance_id, participant_id,
                 source_container_id, destination_container_id,
                 item_ref, request_sequence, idempotency_key)
  -> InventoryTransferReceipt

DropRaidItem(raid_instance_id, participant_id,
            source_container_id, item_ref, world_drop_ref,
            request_sequence, idempotency_key)
  -> InventoryTransferReceipt

BuildLootCommitReference(raid_instance_id, participant_id,
                        idempotency_key)
  -> LootCommitReference
```

Before every mutation, the server validates:

1. Allocated participant and live raid membership are valid.
2. Source and destination containers exist in the raid instance.
3. The participant is authorized to interact with both containers.
4. Source contents contain the exact requested item or approved quantity.
5. Destination capacity and stacking rules are currently satisfiable.
6. The raid state permits item mutation.
7. The item definition, schema version, and quantity are supported.
8. The request sequence is not stale or conflicting.

The server applies at most one state transition, increments or returns a stable
state version, and sends the original receipt for repeated requests.

### 6.1 Swap behavior

A swap is a single server transaction concept: destination occupant and source
occupant move atomically in raid-local state. The player sees the final
contents, not intermediate reserve and commit operations. If atomicity is not
feasible in implementation, the server must retain an explicit pending
reconciliation state and never expose one side of a successful swap.

### 6.2 Pickup and container interaction

World/container interaction is limited to the server-projected container at
its server-valid position and interaction state. The server checks participant
eligibility and container availability before transfer. Loot generation and
container population remain owned by Loot and Rewards.

### 6.3 Drop behavior

Drops are proposed only for the first raid if the world-drop container model
can be validated. An item may be dropped from a participant container into an
available world container only after server validation. A dropped item is not
an account action and is not eligible for extraction unless subsequently
picked up by that participant or approved party policy.

## 7. Raid settlement boundary

At successful extraction, Raid/Extraction produces an immutable
`RaidResult` containing a participant, outcome, loot commit reference, result
schema version, server finalization sequence, and settlement idempotency key.
The Inventory owner validates the commit reference against item ownership and
the approved item schema. The Persistence owner durably stores the settlement;
its storage internals are outside this specification.

The settlement sequence is:

1. Raid server completes extraction and freezes the participant's
   raid-local loot snapshot/reference.
2. Raid server emits an immutable raid finalization proposal.
3. Inventory validates each extracted item, container ownership, quantities,
   and approved supported schema versions.
4. Inventory and Persistence commit the grant or reject/quarantine it through
   a durable reconciliation state.
5. The settlement receipt is returned to the raid/result consumer.
6. The client receives only a final outcome and resulting durable state summary.

No direct inventory account write is allowed by the raid server or client.
Unknown, unsupported, or mismatched schema versions are never partially
applied. Persistence failure leaves a pending/reconciling state and must not
produce a fabricated success notification.

The exact Killed, Disconnected, Aborted, and ServerStopped loss policy is
**blocking product policy** owned jointly by Inventory, Loot/Rewards,
Raid/Extraction, and the Product owner. This document defines the contract
boundary, not the loss percentages or eligibility rules.

## 8. Idempotency and replay

Every mutation and settlement operation must use a stable idempotency key:

| Operation | Key proposal | Retry behavior |
|---|---|---|
| Transfer/pickup/drop | Participant + request sequence + transfer key | Return the original receipt and resulting state version |
| Swap | Swap key | Return the original atomic result |
| Loot snapshot | Raid result key + participant key | Return or restore the same snapshot reference |
| Raid inventory settlement | Settlement key | Return original outcome or durable reconciliation state |
| Reconciliation | Settlement key + recovery action key | No second grant or item state change |

The system assumes at-least-once delivery, not exactly-once transport. Same-key
requests with different payloads must be rejected or quarantined; they must not
overwrite the original operation. New payloads require a new key.

The raid result and settlement states should be reconcilable after timeout,
crash, disconnect, repeated RPC, or repeated backend delivery:

- Raid server crash during transfer: live state recovery or raid abort policy
  must produce no duplicate grant.
- Server crash after extraction hold completion: preserve or durably re-propose
  the final raid result.
- Persistence commit before client notification: retry remains logically idempotent.
- Persistence failure after server finalization: settlement stays
  `PENDING`/`RECONCILING`, never `COMMITTED`.
- Rejected settlement: no resulting account inventory mutation.

## 9. Player-facing consistency

The raid UI should project server-confirmed container state. Optimistic updates
may be presentation-only and must rollback or reconcile to the authoritative
receipt.

The UI should show:

- Container name or participant label.
- Sufficient item identity and quantity to make the choice.
- A concise success, full, occupied, stale, or unavailable reason.
- Extraction result and the final durable-loot summary once.

The UI should not require players to understand or wait for backend settlement
states. If settlement is still pending, it may show "Result pending" and retry
transparency, but must not show items as extracted twice or report success
before a committed or explicitly approved offline reconciliation policy exists.

This favors meaningful loot choices over opaque bookkeeping: capacity and
context are legible, while server keys, replay states, and reconciliation
internals remain hidden.

## 10. Edge cases

- Duplicate pickup/transfer request: first result wins; later calls return the
  original receipt.
- Stale container state: reject and return the current server state version.
- Source and destination are the same container: no-op or explicit rejection
  with no state change.
- Item moves while another operation is in flight: serialize at the server and
  return a conflict or retry receipt.
- Quantity request exceeds source quantity: reject whole operation.
- Zero, negative, or fractional quantity: reject.
- Capacity or stacking full: reject with a user-readable reason.
- Unsupported item definition: reject and emit validation telemetry.
- Unknown or mismatched schema version: quarantine; never partial apply.
- Container not part of allocated raid: fail closed.
- Participant not authorized for container: fail closed.
- Elimination races with pickup/transfer/extraction: server order decides;
  elimination wins a pending operation unless extraction was already committed
  under the approved raid authority rule.
- Disconnect/reconnect: restore only server-authoritative raid state after
  session authorization and reconnect-policy checks.
- Server stop or crash: stop transfers, freeze settlement inputs, and route
  finalization/reconciliation through the approved recovery contract.
- Pre-raid account state changed concurrently: settlement validates identity
  and approved snapshot; no silent overwrite.
- Duplicate result delivery: original logical outcome wins.
- World clock rollback or invalid timestamps: use server sequence and monotonic
  state for operation ordering.

## 11. Abuse cases

Mitigation is server-side validation, identity/session checks, stable
idempotency, and auditable state transitions.

- Client forges item ownership, quantity, item ID, container ID, or container
  contents.
- Client sends an extraction success or loot grant without a server result.
- Client uses stale container state to create duplicate pickups or negative
  quantities.
- Client rapidly repeats start/cancel/drop/pickup requests.
- Client sends mismatched payloads under the same idempotency key.
- Client attempts to access another participant's loadout or restricted
  container.
- Party member manipulates result references or claims loot for another member.
- Client reports position/interaction without server-valid container occupancy.
- Malicious server or admin tooling overwrites loot state without audit.
- Telemetry spoofing hides transfer or settlement failures.
- Poisoned item configuration introduces unsupported or duplicated item IDs.
- Repeated settlement retries create duplicate account grants.

No client-supplied loot snapshot is authoritative. Any snapshot used for
settlement must be server-produced or server-reconciled, versioned, and
bound to the raid, participant, and idempotency key.

## 12. State and API invariants

These invariants are acceptance requirements:

- A raid-local item has at most one authoritative container state.
- A container transfer creates or moves exactly one server-confirmed logical
  item/stack state.
- A participant cannot access a container they are not authorized to interact
  with.
- A raid result references only items valid at the frozen server snapshot.
- Repeated transfer or settlement calls return the original logical outcome.
- A lost or rejected item cannot become an extracted item through retry.
- Unsupported content or schema fails closed.
- No direct cross-authority account mutation occurs.
- Every accepted/rejected server mutation can produce a correlated telemetry
  event and reason code.

## 13. Tests

Applicable evidence follows [011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md).

### Unit tests

- Item/container lookup and authorization.
- Pickup, drop, move, and swap state transitions.
- Capacity and stacking proposals as isolated, replaceable rules.
- Invalid quantities and unsupported item/schema versions.
- Idempotent transfer and settlement key behavior.
- Same-key/different-payload rejection.
- Eliminated/disconnected participant mutation rejection.
- Snapshot freeze and result ordering.

### Integration tests

- Raid start/loadout allocation through live container state.
- Container or loot source pickup through the server transfer API.
- Extraction hold completion through Inventory settlement.
- Killed/abandoned/aborted raid through approved loss policy.
- Disconnect/reconnect state restoration.
- Settlement timeout, retry, commit, reject, and reconcile flows.
- Persistence/raid result correlation and audit lookup.

### Multiplayer tests

- Two participants interact with the same container.
- Concurrent pickup of the same item.
- Party and non-party container authorization.
- Packet loss, stale RPC, and duplicate transfer requests.
- Concurrent extraction and elimination in the same server tick.
- Host/peer authority where replicated container state lags.
- Server and participant disconnect during a transfer.

### Performance tests

Numeric budgets require owner and hardware approval. Evidence should cover:

- Transfer validation and mutation cost per participant/container.
- Container and stack update replication/bandwidth cost.
- Pickup/drop throughput in a target raid.
- Loot snapshot and settlement validation cost.
- Reconnect state restoration latency.
- Settlement retry/reconciliation volume.
- Tick impact with target raid population and content density.

### Security/abuse tests

- Forged item, quantity, ownership, container, and raid-result requests.
- Authorization bypass for participant and party containers.
- Replay, stale sequence, and mismatched idempotency payloads.
- Duplicate grants and lost-orphaned inventory races.
- Exploitation of full/partial quantity or swap behavior.
- Unsupported schema, poisoned content, and malformed requests.
- Administrative writes without authorization/audit.

## 14. Telemetry

Minimum server-originated event families:

- `inventory_transfer_requested`
- `inventory_transfer_completed`
- `inventory_transfer_rejected`
- `inventory_container_changed`
- `inventory_snapshot_created`
- `inventory_settlement_requested`
- `inventory_settlement_committed`
- `inventory_settlement_rejected`
- `inventory_settlement_reconciled`
- `inventory_reconnect_restored`

Each event should correlate `raid_instance_id`, `participant_id`,
`container_id`, `transfer_id` or `settlement_id`, item category/ID policy,
quantity where appropriate, request sequence, idempotency key, schema version,
server sequence/time, and a stable reason code. Account identifiers and item
payloads must follow approved privacy and cardinality rules; telemetry must not
become a second inventory database.

Minimum proposed metrics:

- Accepted and rejected transfer counts by reason.
- Container and participant mutation volume.
- Transfer latency and server tick impact.
- Concurrent-capacity/stacking rejection frequency.
- Stale/replay/mismatched-key attempt counts.
- Snapshot creation and settlement latency.
- Settlement `PENDING`, `COMMITTED`, `REJECTED`, `RECONCILING`, and
  `REVERSED` counts and age.
- Reconciliation retries and duplicate-grant prevention counts.
- Reconnect recovery success and transfer-loss reports.

Numeric sampling, retention, cardinality, alert thresholds, and dashboards
remain **TBD** under the Telemetry and Operations owners.

## 15. Balancing and decision variables

The following values are intentionally undecided:

| Variable | Candidate purpose | Required decision owner |
|---|---|---|
| Capacity unit and capacity values | Define meaningful carry tradeoffs | Inventory, UI/UX, Loot/Rewards |
| Slot versus weight/volume | Keep first-slice inventory readable | Inventory and Product |
| Stack behavior and maximum stack | Simplify quantity and container pressure | Inventory, Content, Persistence |
| Item size and stack metadata | Allow each item to create a distinct choice | Content and Inventory |
| Prepared-loadout retention | Define what kit leaves/enters the raid | Inventory, Loot/Rewards, Product |
| Pickup and drop availability | Match risk, speed, and interaction readability | Raid, UI/UX, Gameplay |
| Killed/disconnected/aborted loss | Define consequences and recoverability | Inventory, Loot/Rewards, Raid/Extraction |
| Party sharing policy | Decide whether containers and loot are shared | Inventory, Raid/Extraction, Product |
| Extraction loot eligibility | Define snapshot and post-extraction account state | Inventory and Raid/Extraction |
| Transfer timing and server sequence | Balance responsiveness and authority | Networking, Raid, Performance |
| Numeric performance budgets | Bound server and persistence cost | Performance and Operations |

The first raid should maximize clear tradeoffs rather than bookkeeping depth.
A limited, legible capacity rule and a small supported item/stack vocabulary
are preferred until profiling and balance evidence show a need for more.

## 16. Acceptance summary

The inventory foundation is ready for implementation only when:

1. Item IDs, instance/stack schemas, and supported stacking rules are approved.
2. Capacity is approved as slots, weight, volume, or a smaller equivalent.
3. The first raid's prepared-loadout and loss policy is approved.
4. Server authority and direct-write boundaries match Raid and Backend
   architecture.
5. Transfer, settlement, and reconciliation idempotency keys are approved.
6. Test harnesses, multiplayer replay, performance budgets, telemetry, security
   review, and reconciliation evidence are available.
7. No implementation adds loot generation, economy settlement, insurance,
   persistence technology, or account schema outside its owned boundaries.

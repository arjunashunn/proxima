# Hideout Foundation Specification

**Status:** Proposal for post-first-raid review; not implementation-approved
**Scope:** Player-facing between-raids home/base loop, facility access, recovery, preparation, and durable ownership
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [WORLD_FOUNDATION.md](../world/WORLD_FOUNDATION.md), [INVENTORY_FOUNDATION.md](INVENTORY_FOUNDATION.md)

This specification proposes a calm, consequential interval between raids in
which a participant can recover, sort newly extracted goods, prepare a carried
kit, and improve access to later choices. It does not create a numerical
progression system, an initial raid requirement, or any new setting canon.
Facility names below are descriptive concepts, not approved world terms.

The hideout is omitted from the first playable raid. The raid foundation must
be complete and the inventory, crafting, medical, persistence, and faction
contracts must be stable before a hideout implementation begins.

## 1. Purpose

The hideout translates raid consequences into a legible, player-controlled
preparation cycle:

1. Return and establish what survived.
2. Recover without converting every pause into a cost or obligation.
3. Decide which durable goods to retain, consume, or commit to work.
4. Prepare a bounded kit for the next raid.
5. Unlock the next useful choice through facilities, access, or reputation.

The hideout is a shipboard foothold, not a self-contained town simulation.
It represents space and services to which the player has a durable claim
through a local household or crew agreement. Exact architecture, location,
gravity, local institutions, and ownership law remain unapproved.

## 2. Player experience goals

- Return from a raid to a clear summary of extracted, lost, pending, and
  unavailable items.
- Make at least two meaningful, reversible preparation decisions: what to keep
  ready, what to leave in storage, and whether to commit material to recovery
  or production.
- Recover at a pace that lets planning happen without the home screen becoming
  a timed punishment or a grind gate.
- Use visible facility state and dependency information rather than hidden
  unlock requirements.
- Feel accountable for access and resources while still being able to continue
  after a poor raid or a small mistake.
- Preserve personal ownership boundaries while allowing explicit crew or
  shipboard community interactions defined elsewhere.
- Keep ordinary hideout actions local, understandable, and independent of raid
  matchmaking.

## 3. User stories

1. **US-H1 — Reconcile a raid:** As a player, I see a stable post-raid
   inventory result before changing my prepared kit.
2. **US-H2 — Recovery choice:** As a player, I choose whether to apply an
   available recovery treatment, wait through an approved recovery state, or
   leave the condition unresolved for the Medical owner to define.
3. **US-H3 — Prepare kit:** As a player, I move owned items into a raid
   allocation and receive a clear rejection if the approved kit boundary cannot
   accommodate it.
4. **US-H4 — Inspect storage:** As a player, I distinguish personal durable
   storage from raid-carried items and explicitly designated shared or
   restricted containers.
5. **US-H5 — Order work:** As a player, I submit a valid crafting or repair
   request with visible inputs, output, dependencies, and completion state.
6. **US-H6 — Upgrade access:** As a player, I see the reason a facility is
   available, restricted, or upgradeable and can understand the required
   prerequisite.
7. **US-H7 — Record progress:** As a player, I turn completed contracts or
   records into faction/access progression through owned Quest and Faction
   systems, not through undocumented hideout rules.
8. **US-H8 — Reconnect:** As a player, I return to server-authoritative
   hideout state after an interrupted action or session.
9. **US-H9 — Recovery:** As an operator, I can reconcile an interrupted
   upgrade, work order, or transfer without double-consuming resources or
   granting duplicate outputs.

## 4. Relationship to shipboard communities

The hideout is one player-facing manifestation of life aboard the ship. It can
expose, but must not silently define, broader politics:

- **Habitat Compact relationships** may determine access to maintained
  enclosed spaces or shared recovery capacity.
- **Transit and worksite relationships** may determine route information,
  contracted goods, or access to work elsewhere aboard the ship.
- **Mission records** may unlock an additional decision or explain provenance,
  but must not serve as a generic arbitrary upgrade currency.
- **Unaffiliated households or crews** may share or delegate access only under
  an explicit, persistence-supported authorization.

No exact faction, political institution, legal right, or named organization
is approved by this document. The Hideout owner consumes standing and
progression decisions from their respective owners; it does not calculate
faction reputation.

## 5. Core loop

```mermaid
stateDiagram-v2
    [*] --> RaidSettled
    RaidSettled --> Triage: review outcome
    Triage --> Storage: store or sort extracted goods
    Triage --> Recovery: apply approved recovery
    Triage --> Work: submit repair/crafting work
    Storage --> Preparation
    Recovery --> Preparation
    Work --> Preparation
    Preparation --> RaidAllocated: allocate and validate kit
    RaidAllocated --> [*]: enter raid

    Preparation --> Storage: retain or move items
    Preparation --> Work: commit owned inputs
    Work --> Preparation: work completes or is retained
    Recovery --> Triage: leave/review
```

The player may perform independent hideout actions in any sensible order.
There is no mandatory sequence, timer, or daily requirement. Work can continue
while a player prepares another kit if server state and facility capacity allow
it; the UI must never imply a job is complete before settlement.

## 6. Facility model

### 6.1 Proposal: small first-use facility vocabulary

| Concept | Player-facing purpose | Primary dependency |
|---|---|---|
| Return point | Triage raid result, pending settlement, and next-raid access | Raid/Inventory/Persistence |
| Durable locker | Hold personal durable goods outside raid state | Inventory/Persistence |
| Recovery station | Recover from or plan around approved medical state | Medical/Persistence |
| Preparation bench | Compare and allocate the owned kit for a raid | Inventory/Raid |
| Work bench | Submit or collect repair/crafting work | Crafting/Inventory |
| Records terminal | Review contracts, standing, manifests, and provenance | Quests/Faction/Persistence |
| Access panel | Inspect and provision authorized facility expansion | Quest/Faction/Persistence |

The exact visual locations and whether these concepts occupy separate rooms,
islands, or one interface shell are not approved. The first implementation
must use the smallest legible facility set that satisfies accepted tests.

### 6.2 Facility state

```text
HideoutDefinition
  hideout_type
  schema_version
  facility_slots?        // numeric capacity TBD
  upgrade_contract_refs?

HideoutInstance
  hideout_id
  owner_type             // account, household, or authorized crew; exact owner TBD
  owner_ref
  state_version
  status                 // online/unavailable/pending/recovering
  facilities[]

HideoutFacility
  facility_id
  facility_definition_id
  level_or_state
  access_state
  dependency_refs[]
  active_order_refs[]

HideoutActionRequest
  hideout_id
  action_id
  action_type
  actor_ref
  payload_ref
  request_sequence
  idempotency_key

HideoutActionReceipt
  action_id
  accepted_or_rejected
  resulting_state_version
  reason_code
  idempotency_key
```

Numeric values, upgrade levels, slots, build times, and real-time durations are
not approved. Their fields may remain absent or reference external decisions
until product balance is reviewed.

## 7. Ownership and authority boundary

### 7.1 Ownership classes

- `AccountDurable`: items or entitlements retained outside a raid.
- `HideoutFacilityClaim`: access and configured state owned by a hideout
  instance.
- `AuthorizedShared`: content in an explicitly shared container or work claim.
- `RaidAllocated`: items committed to the next or an active raid snapshot.
- `RaidPendingSettlement`: extracted or lost items awaiting approved settlement.
- `ActiveOrder`: inputs committed to a server-tracked hideout operation.
- `CompletedOutput`: result of an operation awaiting explicit collection or
  inventory settlement.

Inventory remains the authoritative owner of item instances and container
contents. Hideout owns only hideout-instance state, facility availability,
active hideout orders, and authorization grants. Crafting owns recipe execution
and output computation. Medical owns recovery state. Raid owns kit allocation
eligibility and raid-local snapshots. Persistence owns durable storage.

### 7.2 Authority rules

1. The Hideout service or server is the only writer for hideout facility state.
2. Item containers are mutated only through the Inventory contract.
3. Crafted inputs and outputs are mutated only through a Crafting transaction
   that Inventory and Persistence validate.
4. The raid server may freeze a prepared kit but must not directly write account
   item state or hideout upgrades.
5. Medical or faction state is never duplicated into hideout records as an
   independent source of truth.
6. An account may operate only hideout instances and containers for which the
   current authorization snapshot is valid.
7. Every hideout mutation has an idempotency key and resulting state version.
8. Unrecoverable input ambiguity enters reconciliation; it never grants an
   output and never silently returns inputs.

The exact account/household/crew owner relationship and delegated-share policy
is TBD. The first implementation should prefer single-account personal
ownership until those policies exist.

## 8. Meaningful recovery and preparation choices

### 8.1 Recovery

The hideout may offer a recovery interface only after Medical defines which
durable conditions, consumables, timing, and return states are player-visible.
Candidate choices may include:

- Immediate use of an approved treatment or prepared consumable.
- Delay recovery while choosing a lower-risk kit or avoiding a resource cost.
- Delegate to a shipboard facility that has capacity or access availability.
- Return to a raid with an unresolved or persistent condition only when the
  Medical owner explicitly permits it.

Recovery must communicate its effect once and show current, pending, and
restored states unambiguously. It must not require repeated visits or infer
that all costs are physical, financial, or social. No numeric recovery value,
duration, death penalty, or loss policy is approved.

### 8.2 Kit preparation

Preparation must compare:

- Readiness: a known item is available and permitted.
- Capacity: the bounded prepared kit accepts or rejects the selected allocation.
- Risk: an item retained for safety could be unavailable for immediate use.
- Purpose: an item can serve repair, raid utility, or later production.
- Access: faction or facility standing may gate a work or storage action.

The Inventory and Raid owners decide the kit schema and loss policy. Hideout
must display that authority rather than estimating raid survival odds or
offering hidden defensive bonuses.

### 8.3 Work and upgrades

A hideout work order is a player commitment of owned inputs to an approved
recipe or repair. It must define:

- Required inputs and quantities.
- Required facility and access state.
- Result definition and any uncertain or conditional output.
- Start, pending, complete, collected, cancelled, and reconciled states.
- Capacity and concurrency limits.

An upgrade may add facility access or state, but must not become a compulsory
daily habit. Candidate prerequisites include approved materials, a facility
dependency, contract completion, standing, or a one-time authorization. Exact
costs and levels are TBD.

## 9. Upgrade and access dependencies

An upgrade or access grant is considered valid only when the server can verify
a dependency graph:

```mermaid
flowchart LR
    P[Persisted owner claim] --> F[Foundation facility state]
    F --> U1[One approved facility upgrade]
    U1 --> A[Recipe or storage/access grant]
    Q[Quest/standing result] --> A
    I[Owned inventory inputs] --> U1
```

Candidate dependencies may be composed, but no unlock should silently require
another unowned system:

| Goal | Required owner dependencies |
|---|---|
| Personal durable storage | Hideout, Inventory, Persistence |
| Recovery service | Hideout, Medical, Inventory/Persistence |
| Repair or crafting service | Hideout, Crafting, Inventory, recipes |
| Additional access or storage claim | Hideout, standing/quest result, Persistence |
| Prepared-kit allocation | Hideout presentation, Inventory, Raid allocation |
| Crew or household facility access | Identity/social, Hideout, Persistence, authorization policy |

Costs, timing, capacity, and upgrade levels are **TBD** until a balancing pass.
The recommended default is a small fixed set of available facilities plus one
visible, optional dependency chain. Repeated grind currencies or mandatory
upgrade tiers are excluded from the first slice.

## 10. Work and upgrade state model

```mermaid
stateDiagram-v2
    [*] --> Validated
    Validated --> Active: inputs committed
    Active --> Complete: server finish
    Complete --> Collected: approved output settled
    Active --> Cancelled: approved cancellation
    Active --> Reconciled: interrupted or ambiguous
    Validated --> Rejected: dependency or capacity failure
    Rejected --> [*]
    Cancelled --> [*]
    Collected --> [*]
    Reconciled --> Collected
    Reconciled --> Cancelled
```

The first slice should not implement real-time wait timers merely to increase
interaction frequency. A work order may exist to teach dependencies and
reconciliation, but completion timing and capacity must be explicitly
approved. A server-side operation may remain pending because of offline
settlement, but it must not appear complete twice.

## 11. Network model

The hideout is account/game-state facing rather than raid-facing:

- Authenticate the actor and resolve hideout ownership.
- Return a hideout snapshot with state version, facilities, active orders,
  authorized containers, pending actions, and stable reason codes.
- Submit only typed hideout actions with hideout, action, payload, sequence,
  and idempotency key.
- Coordinate Inventory, Crafting, Medical, Quest/Faction, and Persistence
  contracts as transaction participants. Hideout must not bypass their APIs.
- Return the original action receipt for repeated or stale requests.
- Reject unknown schema versions and unsupported definitions fail closed.
- Broadcast or return a new hideout snapshot after accepted mutations.

Network and reconnect behavior are constrained by persistence and the
servers/services documented by Persistence and Backend architecture. If a
hideout action spans systems, it must be auditable and may remain
`PENDING/RECONCILING` but must never publish partial success.

## 12. Persistence model

Persistence stores:

- Hideout instance and owner/authorization reference.
- Facility definition reference, state, access state, and state version.
- Active work/order reference and state.
- Explicit input commitments and output settlement references.
- Upgrade or access grants represented as data with provenance.
- Immutable action history or a durable replay reference.
- Reconciliation and recovery states.

Persistence must not store live inventory item contents as a second inventory
database. Hideout records refer to authoritative item/container state. The
raid server is not an account hideout writer.

At minimum, restore hideout state safely after:

- Client disconnect.
- Hideout service restart.
- Partial crafting or inventory settlement.
- Repeated action delivery.
- Raid settlement arriving while hideout actions are in flight.
- Same-key/different-payload requests.

## 13. Performance requirements

Numeric budgets are TBD and require owner/hardware review. Evidence should
measure:

- Hideout snapshot generation for a typical owned hideout.
- Snapshot size and active-order/container cardinality.
- Inventory transfer and kit-allocation latency.
- Upgrade and work-order validation cost.
- Cross-system transaction or reconciliation latency.
- Concurrent hideout actors using the same authorized crew/household instance.
- Recovery-session or reconnect state restoration.
- Container and work-order state replication if hideout presentation supports
  multiplayer in the future.

The first slice should favor bounded facilities and small explicit container
cardinality over dynamic map-scale construction. The UI must not poll
continuously for work completion or storage updates.

## 14. Edge cases

- Raid settlement and hideout transfer arrive in the same state interval.
- The same hideout action retries after timeout or reconnect.
- A prepared kit references an item that has since been lost or moved.
- A work order requests no longer supported item or recipe data.
- A facility dependency changes while an upgrade is pending.
- A storage, crafting, or recovery service is temporarily unavailable.
- A player is authorized for a hideout but not for a particular shared container.
- A crew or household owner revokes access during an active action.
- An upgrade completes after a service restart.
- A recovery state conflicts with a newer Medical result.
- A quest/faction result grants access twice under replay.
- A hideout snapshot is stale and the client optimistically changes it.
- A player requests cancellation after inputs have committed.
- A cancelled work order could partially consume inputs or partially produce
  output under a poor implementation; cancelled operations must be reconciled
  first and never show invented gains.

## 15. Abuse cases

- Client forges hideout ownership, facility level, action, or upgrade cost.
- Client claims a recovery or work result without a server action.
- Client reuses an idempotency key with a different payload.
- Rapid replay of allocation, upgrade, or cancel requests.
- Unauthorized access to another account's locker or shared facility.
- Crew member manipulates a household/crew owner grant beyond their role.
- Client advances quest/faction or Medical state to satisfy a hideout dependency.
- Malformed item, recipe, schema, or fixture data creates an impossible output.
- Telemetry spoofing hides failed or duplicated operations.
- Administrative state edits bypass the Hideout/Persistence audit boundary.
- Stale UI causes a kit allocation to overwrite a later raid allocation.
- Recovery or work completion is retried to duplicate the output or grant.

Mitigations are server authorization, owner checks, typed requests, stable
idempotency, cross-system receipts, schema validation, audit, and reconciliation.

## 16. Balancing variables

| Variable | Candidate purpose | Owner/decision |
|---|---|---|
| Facility count and storage/cardinality | Bound UI and server scope | Hideout, UI/UX, Inventory |
| Upgrade cost | Make access meaningful without grind | Hideout, Economy, Crafting, Product |
| Upgrade timing | Pace recovery and preparation choices | Hideout, Product, Operations |
| Work capacity/concurrency | Create optional planning choices | Hideout, Crafting, Persistence |
| Recovery cost and availability | Add consequences without mandatory punishment | Medical, Hideout, Product |
| Kit capacity | Trade readiness for risk | Inventory, Raid, Product |
| Personal versus shared ownership | Protect durable property boundaries | Identity, Hideout, Persistence |
| Standing/access dependencies | Tie base choice to faction relationships | Faction, Quests, Hideout |
| Cancellation rules | Recover from mistakes and interrupted work | Hideout, Crafting, Inventory |
| Offline progression | Avoid idle grind or time debt | Hideout, Persistence, Product |
| Numeric performance and bandwidth budgets | Bound snapshot and reconciliation cost | Performance, Backend, Hideout |

The preferred balance is **TBD**: short, legible choices; limited but
consequential commitment; no mandatory daily timers or compounding scarcity.
No insurance, economy sink, or progression formula is authorized here.

## 17. Tests

### Unit tests

- Hideout snapshot and state-version lookup.
- Facility availability and dependency evaluation.
- Ownership and authorization checks.
- Kit-allocation validation against Inventory and Raid rules.
- Upgrade/work/recovery transition validation.
- Idempotent action keys and same-key/different-payload rejection.
- Stale state, unsupported schema, and unknown facility definition rejection.
- Input commitment, cancellation, completion, and reconciliation logic.

### Integration tests

- Raid extraction settlement flows into hideout-durable inventory.
- Lost or pending raid items do not become hideout outputs.
- Kit allocation is frozen or rejected correctly before raid entry.
- Inventory transfer, Crafting work, and hideout work-order settlement correlate.
- Medical recovery state is projected consistently.
- Quest/faction standing grant creates or removes hideout access.
- Persistence restart restores active work and facility state.
- Revoke/restore hideout authorization does not leak containers or mutate goods.

### Multiplayer tests

- Two authorized participants interact with an explicitly shared hideout.
- One participant tries to access another account or private locker.
- Role or owner grant changes during an active action.
- Concurrent kit allocation or work submission from linked crew accounts.
- Packet loss, reconnect, and duplicate hideout requests.
- Raid settlement completes while another hideout action is in flight.

### Performance tests

- Snapshot generation and action latency with target facility/container counts.
- Active work, pending settlement, and reconciliation throughput.
- Reconnect restoration and stale-snapshot handling.
- Cross-system transaction rollback or reconciliation volume.
- Repeated replay under at-least-once delivery.

Numeric target values are TBD under Performance and Operations review.

### Security/abuse tests

- Ownership, authorization, role, and container forging.
- Hideout, upgrade, crafting, and recovery replay.
- Stale action after state revocation or dependency change.
- Duplicate item, recipe, standing, or access grants.
- Unsupported configuration and schema poison.
- Audit gaps across Hideout, Inventory, Crafting, Medical, and Persistence.

## 18. Telemetry

Minimum server-originated event families:

- `hideout_snapshot_created`
- `hideout_action_requested`
- `hideout_action_completed`
- `hideout_action_rejected`
- `hideout_facility_changed`
- `hideout_upgrade_pending`
- `hideout_upgrade_completed`
- `hideout_work_submitted`
- `hideout_work_completed`
- `hideout_work_collected`
- `hideout_recovery_started`
- `hideout_recovery_completed`
- `hideout_reconciliation_started`
- `hideout_reconciliation_completed`

Events should correlate hideout, owner/authorization scope, facility, action,
request and state sequence, idempotency key, dependency, item category,
schema version, reason code, and operator/recovery ID where appropriate.
Account identifiers and private item payloads must follow privacy and
cardinality rules. Telemetry must not become an inventory or Medical database.

Numeric sampling, retention, alerts, and dashboard thresholds are TBD.

## 19. Acceptance summary

The hideout foundation is ready for implementation only when:

1. The first-raid Inventory and Raid result contracts are stable.
2. Hideout, Inventory, Crafting, Medical, Quest, Faction, and Persistence
   ownership boundaries have no unresolved conflicts.
3. Personal and optional shared ownership policies are approved.
4. Facility count, storage/cardinality, upgrade cost, work timing, and
   recovery effects are accepted or explicitly deferred.
5. All cross-system actions are atomic or durably reconciled.
6. Reconnect, retry, cancel, revocation, and settlement-race tests are runnable.
7. Telemetry, privacy, security, and performance budgets are measurable.
8. The first playable slice explicitly excludes hideout implementation unless
   a later gate approves it.

**Recommended scope decision:** Keep Hideout out of the first raid milestone.
Return to the first slice with raid result reconciliation and an external
preparation summary only if the inventory and raid owners confirm that it does
not alter raid logic. The initial hideout feature should be a small set of
personal storage, one recovery interaction, one preparation surface, and one
visible access/work dependency; exact names and counts remain TBD.

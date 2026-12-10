# Player Interaction Foundation

**Status:** Proposal for review; not implemented or approved for production  
**Owner:** Player Interaction (#06)  
**Scope:** A small first-raid contract for searching loot, using extraction, and optionally distracting the single guard  
**Related contracts:** [Swarm Baseline](../architecture/SWARM_BASELINE.md), [Network Foundation](../networking/NETWORK_FOUNDATION.md), [Raid Foundation Specification](RAID_FOUNDATION_SPEC.md)

This document defines interaction intent and validation boundaries only. The repository baseline contains no gameplay implementation, interaction framework, item schema, test harness, map, or verified build. Every choice in this proposal that is not an explicit scope constraint from the referenced foundations is **unapproved**. Numeric timings, distances, rates, capacities, and performance thresholds are **TBD**; none are implied by examples or prose below.

## 1. Purpose and first-raid boundary

Give a player clear, optional choices to inspect and take raid-local loot, extract, or attempt to redirect the one hostile guard without making any interaction a mandatory sequence. The server confirms every world-state change. The player-facing contract must explain what can be done, whether it is in progress, and why an attempt did not complete.

### In scope

- Search a searchable loot container, then explicitly take an item from its revealed contents, subject to the Inventory/Loot owner’s transaction and capacity rules.
- Request extraction using the endpoint and hold flow in the Raid Foundation Specification.
- Optionally activate one authored distraction source to create a server-observed stimulus for the first-raid guard. The AI owner controls whether and how the guard reacts.
- Shared interaction feedback and validation rules for these actions.

### Deliberately out of scope

- Keys, locked doors, hacking, terminals, switches that gate progression, multi-step objectives, crafting, trading, and persistent world puzzles. Neither the Raid Foundation Specification nor the baseline requires these for the first loop; adding them would create unsupported dependencies and rules. Ordinary traversal is owned by Movement, not this interaction contract.
- Additional guard types, distraction gadgets/economy, guaranteed AI outcomes, interaction chaining, or interaction-specific durable progression.
- Client authority over loot, AI, extraction, or persistent rewards.

Adding doors, terminals, or any other world-use action requires a separate reviewed need and owner contract; they are not implicit in this spec.

## 2. Player experience goals and user stories

### Goals

- **Legibility:** show the available action, its target, current status, and a clear completion or rejection reason. Do not rely on hidden distance, timing, item-capacity, or AI-response rules.
- **Choice:** searching and distraction are optional; extraction remains a clear decision to end the raid rather than an automatic consequence of interacting with loot.
- **Fairness:** present only server-confirmed outcomes as facts. Explain interruptions and failed transfers without implying that an unconfirmed action succeeded.
- **Consistency:** the same visible state and rules apply regardless of client prediction, latency, or repeated input.

### User stories

1. As a player, I can identify a searchable container, choose to search it, see search status, inspect revealed contents, and explicitly take an eligible item.
2. As a player, I can see extraction availability and my hold status, choose to begin or cancel when allowed, and receive a confirmed terminal result.
3. As a player, I may activate the authored distraction source and see that the stimulus was accepted; I am not promised that the guard hears it or follows a particular path.
4. As a player, if an action is invalidated or denied, I receive an understandable reason such as out of reach, interrupted, unavailable, or no capacity, where the server can safely disclose it.

## 3. Interaction contract and state model

All action names below describe player intent, not approved RPC or UI names. Proposed behavior is subject to review.

### 3.1 Search and take loot

1. The client presents a search affordance only for a currently relevant, server-described target. Hidden contents remain undisclosed until the server confirms the search.
2. The player requests a search. The server validates raid phase, participant state, target identity/state, server-observed reach, and any approved visibility/obstruction rule.
3. The server owns the search attempt and its completion. A client may show pending/progress feedback but cannot complete the search by reporting elapsed time.
4. On completion, the server reveals the current container contents to authorized participants and the player may explicitly request an item transfer. A search itself grants no item.
5. The Inventory/Loot owner validates and commits the transfer atomically against current container ownership, item state, and player capacity. A confirmed transfer updates the authoritative container and inventory views.

**Proposed interruption rule (unapproved):** leaving the valid interaction conditions, elimination, disconnect terminalization, or raid closure cancels an active search; a cancelled attempt grants nothing. Whether any partial progress is retained is **TBD**. Search duration, range, line-of-sight policy, capacity rules, and content visibility policy are **TBD** and must be disclosed to the player when they affect an action.

### 3.2 Extraction

Use the Raid Foundation Specification’s server-owned `Inactive` → `Starting` → `Holding` → `Complete` / `Cancelled` flow. The interaction layer may request start/cancel and present authoritative availability and progress; it does not define alternate extraction eligibility, hold duration, result settlement, or terminal raid policy. Those remain owned by Raid/Extraction and Persistence. All extraction timing, zone dimensions, and policy values are **TBD**.

### 3.3 Optional single-guard distraction

The player may activate the first-raid authored distraction source. A valid activation causes the server to emit one bounded world stimulus; AI/Perception owns whether the one guard can perceive it and the resulting behavior. Acceptance feedback means only “stimulus accepted,” not “guard distracted.” The player must not receive hidden guard state or a guaranteed outcome.

This action cannot damage, stun, reveal, or directly command the guard. Whether the source is reusable, its availability conditions, audible reach, cooldown, and any visible cue are **unapproved and TBD**. The server must apply a bounded request/rate policy; its thresholds are **TBD**. No inventory item or persistent state is introduced by this foundation.

### State diagram

```mermaid
stateDiagram-v2
    state "Searchable container" as Container {
        [*] --> Available
        Available --> Searching: server accepts request
        Searching --> Revealed: server confirms completion
        Searching --> Available: interrupted or cancelled
        Revealed --> Revealed: transfer rejected; contents unchanged
        Revealed --> Revealed: partial transfer committed
        Revealed --> Depleted: no contents remain
    }

    state "Player interaction" as PlayerAction {
        [*] --> Idle
        Idle --> Pending: send intent
        Pending --> Confirmed: server accepts/completes
        Pending --> Rejected: server rejects
        Confirmed --> Idle: action ends
        Rejected --> Idle: feedback shown
    }
```

`Depleted` and partial transfer are proposed states for shared containers, not a requirement that all contents be shareable. Container ownership/sharing and whether a whole-container transfer is possible are **TBD** with Inventory/Loot. Duplicate or competing transfers must never duplicate or overwrite items.

## 4. State and data ownership

Interaction coordinates requests but does not become a second source of truth for another subsystem’s data.

| State/data | Authoritative owner | Interaction contract |
|---|---|---|
| Player eligibility, raid phase, terminal state | Raid lifecycle; relevant combat state by Combat | Consume authoritative status; reject actions outside eligible states. |
| Position and movement | Movement/Networking | Use server-observed actor state for reach and zone checks; exact tolerances **TBD**. |
| Container identity, search state, contents | Loot owner; item transfer/capacity by Inventory | Request search/transfer and display authorized server results; never locally mutate contents. |
| Extraction availability, attempt, hold, and outcome | Raid/Extraction | Forward intent and present its authoritative state; do not create an alternate extraction timer. |
| Distraction source and stimulus | Interaction validates authored source; AI/Perception owns sensing and response | Submit one action intent; do not set guard state or disclose hidden perception. |
| UI prompt, local progress animation, sounds | Client presentation | May be predicted as pending feedback; reconcile or remove on server response. Not gameplay evidence. |

### Proposed transient records

- `InteractionTarget`: raid-local network identity, action capabilities, current public availability, and owner reference.
- `InteractionAttempt`: server-created attempt identity, participant, target, action, state, and server timestamps needed for validation/feedback.
- `LootTransferResult`: server-confirmed item/quantity reference and outcome from Inventory/Loot; schema and quantity semantics **TBD**.
- `DistractionStimulus`: server event/source reference and accepted/rejected result; AI event schema **TBD**.

These are conceptual fields, not approved schemas or class names. Keep private contents, account credentials, hidden AI state, and settlement data out of interaction replication.

## 5. Network authority and trust

The dedicated raid server is authoritative, consistent with Network Foundation and Raid Foundation. Clients send bounded intent and render the result. Client-reported success, target distance, progress time, inventory capacity, extraction completion, or guard response is never proof.

For each request, the server derives the calling participant from the connection and validates, as applicable:

- The participant is admitted to this raid, active, and eligible for the requested action.
- The target belongs to this raid, is valid for this action, and is in an allowed current state.
- Server-observed position and approved visibility/obstruction rules allow the action; thresholds are **TBD**.
- The request is well-formed, within payload limits, not stale or duplicated, and within the approved per-action rate policy; thresholds are **TBD**.
- Any state mutation is committed by its owning subsystem before success feedback is sent.

Repeated starts, cancels, transfers, or reordered messages must be idempotent or rejected without duplicate effects. A client-provided request identifier may help correlate feedback but does not confer authority. Use the smallest replication audience: pending search/progress and revealed contents only for participants authorized by the Loot policy; extraction status for admitted participants who need it; no hidden AI perception data. Replication relevancy is not an authorization check.

## 6. Persistence boundary

Search attempts, interaction prompts, progress presentation, and distraction stimuli are raid-transient. This document proposes no interaction-specific account save, analytics retention, or world persistence.

An item becomes eligible for durable settlement only after the Inventory/Loot owner confirms its raid-local transfer and the Raid/Extraction result is finalized. The raid server sends the approved result through the persistence boundary using the server-generated idempotency contract; a client interaction or local cache cannot grant durable inventory. Exact extracted/death/abandonment item policy, inventory settlement atomicity, and recovery after server interruption remain **TBD** under the referenced raid and persistence contracts.

Extraction start, cancellation, and progress do not persist as successful outcomes. A distraction never persists beyond the raid. Any later exception requires explicit owner review.

## 7. Edge and abuse cases

| Case | Required behavior |
|---|---|
| Two players search or transfer from the same container | Server serializes or atomically resolves the mutation. Each receives current confirmed contents; no item is duplicated. Sharing, locks, and fairness order are **TBD** and must be visible if they affect eligibility. |
| Search interrupted, target destroyed/removed, or raid closes | Cancel/deny against current server state; no unconfirmed item grant. Return a clear reason when safe. Exact partial-progress rule **TBD**. |
| Inventory full, item no longer available, or transfer races another request | Inventory owner rejects or commits atomically; container and player views converge to the committed result. Explain the rejection; do not consume an item on a failed transfer. |
| Duplicate, replayed, malformed, out-of-range, or unauthorized request | Reject without state mutation; repeated invalid requests feed the approved server-side rate/security diagnostics. Rate limits and enforcement **TBD**. |
| Client spoofs target, range, timer, extraction state, or guard outcome | Ignore client claims; validate target and current state on the server. |
| Participant dies, disconnects, becomes terminal, or loses eligibility during an action | Owning subsystem invalidates the action; interaction cannot restore eligibility or settle rewards. Reconnect and terminal policies remain **TBD**. |
| Extraction start races with raid closure or another terminal event | Raid/Extraction resolves against authoritative sequence/state; at most one terminal result is committed. |
| Distraction requests are spammed or a guard cannot perceive the stimulus | Apply bounded server request policy; report only accepted stimulus, not guaranteed AI reaction. AI remains free to ignore stimuli according to its reviewed perception rules. |
| A target is irrelevant or hidden from the caller | Do not reveal private contents or hidden state through rejection details. Authorization is independent of replication visibility. |

## 8. Performance and acceptance evidence

No player count, container count, interaction range, action duration, request rate, replication rate, CPU/memory/network budget, or latency threshold is approved. Every numeric target and threshold is **TBD** until product, Networking, Performance, Inventory/Loot, AI, and QA owners review it. Actions should be event/state driven, avoid per-frame replicated properties, and not block the server game thread on persistence or UI feedback.

Acceptance requires implementation evidence, not this proposal alone:

1. **Contract tests:** valid and invalid search, transfer, extraction, and distraction requests; interruption; stale/duplicate requests; and terminal-state rejection. Verify no unconfirmed action changes authoritative state.
2. **Concurrency/security tests:** simultaneous search/transfer, replay and malformed input, target substitution, range/eligibility spoofing, and rate-limit behavior. Verify no duplicate item grant or client-forged extraction/stimulus result.
3. **Multiplayer evidence:** dedicated-server/client runs show authoritative outcomes, appropriate audience visibility, understandable accepted/rejected/interrupted feedback, and convergence after latency/reordering. Record build, configuration, test setup, and results.
4. **Persistence evidence:** extracted loot settles only through the approved server result; retries do not duplicate grants; unextracted or terminal outcomes follow the separately approved policy.
5. **Performance evidence:** profile representative approved first-raid interactions under the approved workload; record target hardware, map/content counts, server CPU/memory/tick, bandwidth, request/response latency, and replication audience. Compare against approved numeric budgets; budgets are **TBD**.
6. **Player-facing review:** demonstrate that search, take, extraction, and distraction are optional and readable, and that no hidden eligibility, capacity, timing, or AI-guarantee rule is presented as fact.

This documentation-only deliverable does not claim that any acceptance test, implementation, build, profiling run, or production decision has passed.

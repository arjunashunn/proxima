# Raid Foundation Specification

**Status:** Proposed foundation contract; partial native integration configured, not a playable raid  
**Scope:** The first playable authoritative raid/extraction loop only  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md), and [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md)

This document defines only the minimum raid lifecycle needed to enter a map, play under server authority, leave by an extraction, and receive a deterministic outcome. It is not a complete raid, game-mode, beta, or content specification. Repository evidence for a configured raid map, canonical network contracts, item schemas, accounts, matchmaking, and backend services does not currently exist; proposals below are explicitly marked as such.

## Current native integration (partial)

The project defaults to the native `AProximaGameMode` for client and server map starts. Its class defaults select `AProximaCharacter`, `AProximaGameState`, and `AProximaRaidHUD`. This only wires existing native classes; it does not create or select a map, endpoint actors, or production content.

Participant setup remains an explicit trusted-server responsibility. After possession and valid player-state initialization, an approved identity authority must provide the participant identity to `AProximaCharacter::BindRaidParticipantIdentity`. The game mode and extraction component intentionally fail closed when identity is missing or registration is invalid; callers must not derive or invent an identity. Weapon use likewise remains disabled until its required raid and shot policies are explicitly installed. A map/host integration must also configure extraction endpoints with valid IDs, radius, hold duration, and server availability before they can be used.

## 1. Purpose

Create a repeatable, server-authoritative extraction loop in which a player starts in a raid staging state, joins a bounded map instance, attempts to acquire and retain loot, and reaches a valid extraction or ends the raid by another proposed terminal condition. The authoritative server owns combat outcomes, raid transitions, extraction eligibility, and the final raid result.

The first playable slice has four acceptance outcomes:

1. A valid player or party enters an allocated raid.
2. A connected player can play and be removed by an authoritative loss condition.
3. A player in a valid state may extract and transfer eligible state according to the persistence contract.
4. An ineligible or disconnected player cannot fabricate success, loot ownership, or persistence rewards.

## 2. Player goals

- Enter a raid with clear, current matchmaking and readiness information.
- Understand whether the raid is active, the extraction is available, and the player's current eligibility.
- Use a small, stable item/interaction surface to acquire, carry, and extract loot.
- Have a clear success or failure result and know which state persists.
- Recover safely from disconnect or server interruption within the limits of the approved persistence policy.

### Player experience proposals

- Session goals and extraction availability are displayed from authoritative state, not inferred from client timers.
- Extraction is a two-phase interaction: begin an authorized extraction, then remain in a valid zone and state for a server-validated hold period.
- Extraction cancellation is visible and deterministic.
- Death and extraction results are unambiguous and separated from cosmetic or presentation transitions.
- The player is not promised protection against item loss beyond the approved policy.

### Player enjoyment and raid loop

The raid should make each run a chain of interesting choices, not a checklist
or a mandatory sequence of fights:

```text
Prepare a kit and intent
  -> enter with incomplete information
  -> read the environment and choose a route/objective
  -> scavenge, investigate, avoid, negotiate, or fight
  -> decide whether to extract now or risk carrying value deeper
  -> resolve the outcome and use what was learned to plan the next run
```

The engagement comes from meaningful risk/reward, player agency, readable
consequences, and the possibility that a plan changes as new information
appears. Valuable loot should create choices about weight, exposure, route, and
whether to continue; it must not make combat the only viable activity. A run
that ends in failure should still communicate what happened and leave the
player with useful knowledge, while extraction should feel earned rather than
guaranteed.

The first-slice guard should support multiple legible responses:
observe and reposition, distract or evade, or engage when the player chooses.
It must not know a hidden player's location without a valid server-side
stimulus, and its behavior should communicate enough warning for the player to
make a decision. The proposed AI spec owns behavior and perception details.

These are high-level experience principles informed by the user's named
references, not a request to reproduce their distinctive settings, characters,
maps, prose, assets, interface, or exact mechanics. Proxima's fiction,
encounters, and systems must remain original.

**Fairness guardrails (proposed):** communicate major risks before commitment;
make death, extraction, and lost-item outcomes understandable; avoid
unavoidable failure states, opaque progression gates, and grind whose only
purpose is to delay access to play; and provide a viable re-entry path after a
bad run. Exact loss, recovery, insurance, and progression rules remain owned by
their respective systems and require balancing and product approval. These
principles do not remove stakes or promise that a player will always extract.

## 3. User scenarios

### US-1: Successful extraction

1. The player joins and becomes ready.
2. The server allocates a raid instance and assigns the player/party a spawn.
3. The raid enters active play.
4. The server validates an extraction request and zone occupancy.
5. The hold period completes, and the server records `Extracted`.
6. Eligible loot and survival state are committed to the approved account boundary.
7. The server returns a final raid result and the client returns to staging or the prototype lobby.

**Proposal:** Loot is committed in a single raid-result transaction or equivalent idempotent operation; partial loot settlement is not silently accepted.

### US-2: Death

1. The server resolves lethal damage and sets the player to `Downed` or `Eliminated` according to the combat contract.
2. The raid owner removes extraction eligibility.
3. The player receives `Killed` outcome and raid-local loot transitions to the server-owned loot state.
4. The approved persistence boundary applies only the remaining account state, with no fabricated extracted-loot grant.

**Blocking decision:** Whether a downed state exists in this slice and whether any revival/medical rules are involved. The first playable proposal should use elimination only unless upstream contracts explicitly require a downed state.

### US-3: Disconnection and reconnect

1. The server detects lost authority and begins a short grace period.
2. The player may reconnect to the same raid instance if the allocation, party, and session policy allows it.
3. The server reconciles inventory and raid state before allowing movement or interaction.
4. If the grace period expires, the server applies `Disconnected` as a terminal player state and applies the same raid-loss policy as other terminal exits.

**Blocking decision:** Reconnect grace period, identity/session format, and whether disconnected characters remain alive.

### US-4: Abandoned/stopped raid

1. A raid owner, allocation manager, or dedicated-server lifecycle service requests raid shutdown.
2. The server enters `Stopping` and rejects new extraction starts.
3. In-flight extraction requests are resolved according to a documented crash/recovery policy.
4. The server emits a deterministic `Aborted` or `ServerStopped` result.
5. State is reconciled once; no rewards are duplicated.

**Blocking decision:** Whether allocation or backend services will own restart/recovery for the first slice.

## 4. Lifecycle and state model

### 4.1 Server raid states

```mermaid
stateDiagram-v2
    [*] --> Creating
    Creating --> WaitingPlayers: allocation complete
    WaitingPlayers --> Active: min ready and start conditions met
    WaitingPlayers --> Aborted: allocation/start timeout
    Active --> Closing: end condition reached
    Closing --> Complete: finalization committed
    Complete --> [*]

    Active --> Paused: approved server pause
    Paused --> Active: server resumes
    Paused --> Closing: stop requested
```

### 4.2 Player raid states

```mermaid
stateDiagram-v2
    [*] --> Reserved
    Reserved --> Spawning: server grants spawn
    Spawning --> InRaid: spawn replication confirmed
    InRaid --> Extracting: extraction start validated
    Extracting --> InRaid: extraction cancelled or invalidated
    InRaid --> Eliminated: server resolves lethal result
    Extracting --> Eliminated: server resolves lethal/result invalidation
    Extracting --> Extracted: hold completed
    InRaid --> Abandoned: disconnect grace expires
    InRaid --> Aborted: raid stops
    Extracted --> [*]
    Eliminated --> [*]
    Abandoned --> [*]
    Aborted --> [*]
```

### 4.3 Extraction states

```mermaid
stateDiagram-v2
    [*] --> Inactive
    Inactive --> Starting: server validates request
    Starting --> Holding: zone/occupancy/policy checks pass
    Holding --> Holding: periodic authority check
    Holding --> Complete: hold period elapsed
    Holding --> Cancelled: invalid, moved, combat state, or requested cancellation
    Starting --> Cancelled: invalid request
    Complete --> [*]
    Cancelled --> Inactive
```

The server is the only writer for raid phase, player raid state, extraction state, and raid outcome. Clients may request transitions but must receive an authoritative result.

## 5. Data ownership

### Authoritative server-owned data

| Data | Proposed owner | Notes |
|---|---|---|
| Raid instance ID and lifecycle | Raid/Extraction owner | Seed and configuration are server-owned or controlled by approved config |
| Raid phase and timestamps | Raid/Extraction owner | `Active` and terminal transitions use monotonic server time |
| Participant roster and spawn state | Gameplay/Matchmaking contract | Matchmaking owns allocation; raid server owns live membership |
| Player health/combat terminal state | Combat framework | Raid lifecycle consumes authoritative elimination events |
| Player position and extraction zone occupancy | Movement/networking plus raid server | Zone occupancy must be server-validated |
| Loot/container ownership | Inventory owner | Raids consume validated inventory transactions |
| Extraction hold state | Raid/Extraction owner | Client UI is non-authoritative |
| Raid final result | Raid/Extraction owner | Outcome, reason, and settlement reference are immutable after commit |
| Event/telemetry sequence | Telemetry contract | Gameplay emits server-originated lifecycle events |

### Provisional owned records

- `RaidInstance`: instance ID, seed/config version, phase, allocation reference, start/end time.
- `RaidParticipant`: raid instance, account/character/session identity, participant state, spawn and terminal state.
- `ExtractionAttempt`: participant, extraction ID, phase, server start/end time, cancellation reason.
- `RaidResult`: participant, outcome, loot snapshot/reference, result schema version, idempotency key.

The baseline provides no canonical schemas. Names and fields are proposals, not implementation types.

## 6. Network authority

### Server authority

The dedicated server or explicitly designated authoritative host owns:

- Allocation acceptance and membership
- Spawn placement
- Raid phase transitions
- Damage and lethal-result integration
- Inventory and loot mutation
- Extraction entry/exit, hold, cancellation, and completion
- Raid result generation
- Persistence settlement requests

### Client responsibility

The client may:

- Send start, cancel, and extraction-interaction requests
- Replicate movement and presentation inputs
- Display server-provided state and server-confirmed outcomes
- Cache presentation state only; never use it as success or settlement evidence

### Proposed validation rules

Before an extraction hold starts, the server validates:

- Participant is in `InRaid`.
- Participant is alive and in a server-confirmed session.
- Extraction endpoint belongs to the allocated raid/map.
- The participant is inside the authoritative zone.
- The endpoint is available for the participant/party policy.
- There is no conflicting terminal raid or player state.
- The request was not duplicated or replayed beyond the active attempt.

Holding is invalidated when a participant leaves the zone, is eliminated, becomes disconnected beyond policy, or the raid stops. It must be resistant to repeated client RPC start/cancel requests.

## 7. Persistence boundary

The raid server must not directly own account data or write arbitrary inventory state. It produces a proposed immutable result that is settled by the owner of identity, inventory, and persistence.

### What must persist

- Extracted loot that is approved for extraction and successfully committed.
- Final extracted/killed/abandoned/aborted player outcome according to product policy.
- A server-generated idempotency key or equivalent unique settlement identifier.
- Any minimal replay/audit data required to reconcile settlement.

### What must not be persisted at raid start or while active

- Client claims of successful extraction.
- Unverified loot counts.
- Movement or extraction timers as authoritative success records.
- Duplicate grants caused by repeated result delivery.

### Proposed settlement contract

The authoritative raid result is sent once or retried using an idempotency key. Settlement is atomic or designed with a reversible reconciliation state:

```text
RaidResult
  raid_instance_id
  participant_id
  account_id
  outcome
  loot_commit_reference
  result_version
  idempotency_key
  finalized_at_server
```

**Blocking decisions:**

- Canonical account/character identity
- Whether the first slice persists inventory at all or only a fixed reward record
- Inventory transaction API and item schema
- Exactly-once versus durable-at-least-once settlement semantics
- Duplicate reconnect behavior
- What state is lost on killed, abandoned, server crash, or abandoned raid
- Backup/recovery and audit retention policy

## 8. Upstream contracts and blocking decisions

Implementation is blocked until the following contracts are reviewed and approved:

| Contract owner | Required decision |
|---|---|
| Gameplay Framework | Game mode/game state/player state APIs and participant lifecycle |
| Networking/Replication | Dedicated-server host, RPC trust, replication, reconnect, interest rules |
| Matchmaking | Allocation API, party eligibility, readiness, timeouts |
| Combat | Damage/health/elimination event schema and downed semantics |
| Inventory | Item IDs, ownership, transfer/commit transaction, capacity rules |
| Loot and Rewards | Loot snapshot and terminal raid reward policy |
| Persistence | Result settlement, idempotency, consistency, migration, restore |
| Identity | Account/character/session identity and authorization |
| Level/Environment | Map extraction zones, spawn points, blockers, and network scale |
| Performance | Target hardware, player limits, bandwidth, server tick, replication budget |
| Security | Cheat/tamper rules, endpoint authorization, audit/logging policy |
| Telemetry | Event names, sequence IDs, privacy, sampling, retention |
| QA | Deterministic test environment and multiplayer harness |

No numerical implementation target is approved merely from repository prompts.

## 9. Performance, testing, and evidence needs

### Proposed performance budgets

Numeric values are proposals only; they require hardware and network approval:

- Raid server tick: product-defined target after dedicated-server profiling.
- Replication bandwidth: defined per target player count and region.
- Extraction request latency: local validation without blocking the server game thread.
- Persistent result settlement: bounded retry and reconciliation target.
- Loot mutation: bounded per participant, container, and raid.
- State restoration after reconnect: within a product-agreed grace period.

The implementation must provide profiling evidence rather than rely on placeholders. Initial gates should report CPU, memory, bandwidth, tick health, and settlement retry behavior.

### Required test categories

Per [011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md), this feature remains in progress until all applicable evidence exists:

1. **Unit tests**
   - Raid state transitions
   - Player state transitions
   - Extraction eligibility and cancellation
   - Idempotent raid-result settlement
2. **Integration tests**
   - Combat elimination to raid outcome
   - Inventory snapshot to persistence settlement
   - Allocation/raid start/raid shutdown
   - Disconnect/reconnect behavior if supported
3. **Multiplayer tests**
   - Concurrent extraction starts
   - Party and non-party participant behavior
   - Host/server authority under packet loss
   - Duplicate and stale RPC attempts
4. **Performance tests**
   - Target raid population and AI/loot limits
   - Tick and bandwidth under extraction events
   - Settlement/recovery under repeated retry
5. **Security/abuse tests**
   - Invalid extraction and loot mutation attempts
   - Repeated result delivery
   - Identity/session mismatch
   - Zone bypass and server traversal
6. **Telemetry/profiling tests**
   - Lifecycle event coverage
   - State-transition counters
   - Failure, timeout, abort, and settlement metrics

## 10. Edge cases

- Empty raid or no player readiness: abort after approved timeout.
- Start signal arrives twice: reject/reconcile with one instance.
- Participant joins after active start: policy rejects or places in approved late-join state.
- Participant leaves while extracting: server determines cancellation or finalization based on completion order.
- Elimination and extraction complete in the same server tick: elimination wins unless a committed extraction predated the lethal event by an approved authority rule.
- Server crashes after extraction hold completion but before persistence: use durable in-flight result or recovery reconciliation.
- Server crashes after persistence commit but before client notification: result retry must remain idempotent.
- Repeated extraction requests: single attempt or one stable idempotency key.
- Invalid extraction zone or missing map definition: fail closed and emit validation telemetry.
- Invalid or missing loot snapshot: no success grant.
- Unsupported or unknown schema version: preserve or quarantine; never partially apply.
- Time source changes or clock rollback: server monotonic/authoritative sequence state, not wall-clock-only conditions.

## 11. Abuse cases

- Client reports `Extracted` without an authoritative server transition.
- Client forges loot ownership or final raid outcome.
- Client repeatedly starts/cancels extraction to create settlement duplicates.
- Client attempts extraction through an impassable boundary or from outside the zone.
- A participant reconnects with a copied or expired session token.
- Participant manipulates result RPC or persists duplicate result references.
- Malicious party member completes extraction for ineligible members.
- Server admin tooling changes raid state without audit or authorization.
- Poisoned config disables extraction validation or changes outcome data.
- Telemetry spoofing obscures server failures or replay attacks.

Mitigation requires server-side checks, authorization, idempotency, auditable finalization, and review of both gameplay and persistence abuse cases.

## 12. Balancing variables

All variables are proposals and must be externalized only after a live-content/configuration contract exists:

| Variable | Purpose | Initial policy |
|---|---|---|
| Ready timeout | Prevent indefinitely waiting raids | Product approval required |
| Raid duration | Bound total raid length | Product approval required |
| Extraction hold duration | Risk/reward and anti-abandonment timing | Server-defined configuration |
| Extraction cancellation conditions | Movement, damage, zone, or combat invalidation | Product approval required |
| Extraction availability window | Prevent/end cyclic extracts | Product approval required |
| Party extraction policy | Permit individual, party, or both | Product approval required |
| Disconnect grace | Reconnect and abandon threshold | Product approval required |
| Loot loss policy | Define extraction and killed outcomes | Product approval required |
| Aborted raid settlement policy | Define server-stop rewards and losses | Fail safe: no duplicate or fabricated grants |
| Raid population | Bound server load and encounter density | Performance approval required |
| Zone radius and occupancy tolerance | Correctness versus network latency | Server-authoritative tuning |
| Late join policy | Define join eligibility | Reject for first slice as proposed |
| Result retry interval/backoff | Recover persistence failures | Operations approval required |

## 13. Acceptance summary

The first playable raid foundation is acceptable only when:

1. The authoritative server can create, start, pause/stop, and complete a raid instance.
2. A participant can reach server-confirmed extraction and receive exactly one final raid result.
3. Death, abandonment, and server stop have deterministic terminal outcomes.
4. Approved state is committed through an idempotent persistence boundary.
5. Invalid client requests fail closed without loot or outcome mutation.
6. Required unit, integration, multiplayer, performance, security, telemetry, and regression evidence exists.

This specification is a first-slice proposal. It does not establish a beta schedule, economy, quest progression, insurance, marketplace, crafting, or broader raid content.

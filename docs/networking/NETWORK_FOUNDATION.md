# Network Foundation

**Status:** Proposal for review; not implemented or approved for production  
**Engine target:** Unreal Engine 5.8  
**Scope:** Authoritative networking foundation for the first playable raid/extraction slice  
**Related contracts:** [UE Architecture Proposal](../architecture/UE_ARCHITECTURE_PROPOSAL.md), [Swarm Baseline](../architecture/SWARM_BASELINE.md), [Raid Foundation Specification](../design/RAID_FOUNDATION_SPEC.md)

This document defines proposed network authority, state visibility, trust rules, reconnect behavior, measurement gates, and cross-system contracts. The repository currently has no gameplay classes, networking implementation, dedicated-server target, maps, assets, test harness, or verified UE 5.8 build. Nothing below describes an implemented or measured capability.

## 1. Assumptions and constraints

### Assumptions

- **A1 — Dedicated authority:** A raid runs on a headless Unreal dedicated-server process. The server—not a client, party leader, or listen-server host—is authoritative for raid membership, simulation outcomes, and raid results.
- **A2 — First-slice scope:** The initial networked slice is limited to allocated raid entry, active play, server-resolved elimination, extraction validation, terminal outcomes, and a result handoff as described in the Raid Foundation Specification. Late joining, revival, player trading, market activity, guild features, and broad progression are out of scope unless separately approved.
- **A3 — Backend boundary:** Account identity, durable inventory/progression, matchmaking/allocation, and result settlement belong to their approved service owners. Their technologies and interfaces are not yet selected.
- **A4 — UE framework proposals:** UE replication framework classes and Replication Graph are candidate implementation mechanisms, not existing project choices. Verify availability, engine configuration, and fit in the pinned UE 5.8 toolchain before implementation.
- **A5 — No scale claim:** The prompt library names 100-player raids and hundreds of AI as goals. These are unvalidated aspirations, not first-slice requirements or demonstrated capacity. First-slice population, AI count, hardware, and acceptance budgets remain **TBD**.

### Constraints inherited from the raid spec and baseline

- The server owns raid phase, player raid state, extraction eligibility/progress, loot mutation, and final outcome.
- Clients request actions and render replicated state; client-reported success, inventory, position, or timers are not proof of an outcome.
- Final settlement must be idempotent and tied to a server-generated raid result. No client RPC may grant durable rewards.
- Architecture and dependency graphs are provisional; this proposal alone does not authorize implementation.

## 2. Proposed UE 5.8 server model

1. **Allocate one isolated raid instance to one dedicated-server process or server world.** Matchmaking/allocation provides an authorized session and participant roster. The server validates admission against that allocation before creating player-controlled actors. The process does not accept arbitrary public joins.
2. **Use UE's server-authority model.** The server creates and owns authoritative gameplay actors and resolves gameplay transitions. Clients connect as remote players; no player client is promoted to raid authority. A listen-server build may be useful for local iteration only if clearly separated from production authority and durable progression.
3. **Keep simulation and persistence separate.** The server owns transient raid simulation and emits an immutable, versioned result. The persistence owner validates and settles that result through an authenticated service contract. The game server does not treat local client data or a replicated client copy as durable state.
4. **Use server time and server sequencing for decisions.** Raid phase changes, extraction holds, terminal ordering, and result finalization use authoritative server time/sequence, not client clocks.
5. **Keep the server build server-safe.** The eventual dedicated-server target includes approved runtime/gameplay modules and excludes editor-only and unnecessary client presentation dependencies, consistent with the UE Architecture Proposal. Target construction and packaging remain future work.

The server process lifecycle, region placement, allocation API, admission token format, crash recovery, and hosting platform are **unresolved decisions**. Do not select or imply an infrastructure provider here.

## 3. State ownership and replication boundaries

Replication distributes an owner's approved view; it does not change ownership. Server-owned properties are written and validated only by their gameplay owner. Use private server state for data that clients do not need, and replicate only the minimum audience and fields needed for play.

| State domain / first-slice example | Authoritative owner | Client-visible boundary |
|---|---|---|
| Raid instance identity, phase (`Creating`, `WaitingPlayers`, `Active`, `Closing`, `Complete`/`Aborted`) | Raid/Extraction system on server | Replicate phase and presentation-relevant timestamps/status to admitted participants. Do not expose service credentials, internal allocation data, or private audit fields. |
| Participant membership and raid state (`Reserved`, `Spawning`, `InRaid`, `Extracting`, `Eliminated`, `Extracted`, `Abandoned`, `Aborted`) | Server raid lifecycle; identity/admission is checked against allocation contract | Replicate only status needed by that participant and authorized raid UI. The roster's visibility to other players is a product/privacy decision, not an automatic consequence of `PlayerState`. |
| Player movement and transform | UE movement authority on server, with bounded owner-client prediction where the selected movement implementation supports it | Owning client may predict its own movement and reconcile to server state. Other clients receive server-approved movement updates. Server checks gameplay-relevant location, including extraction zone occupancy. |
| Health, damage, elimination | Combat owner on server | Replicate gameplay-relevant health/status and confirmed combat results according to visibility policy. A client hit report is input/evidence, never the damage result. |
| Extraction endpoint availability and attempt/hold state | Raid/Extraction owner on server | Replicate availability/progress needed for UI. Completion is visible only after a server transition. Do not replicate client timers as the authoritative hold. |
| Raid-local loot/container state and pickup result | Inventory/Loot owner on server | Replicate authorized world/container views and confirmed pickup outcomes. Keep private contents hidden when the game rules require it. A client inventory view is not a grant. |
| Carried inventory during the raid | Inventory owner on server; durable record remains with approved persistence owner | Replicate the owning player's necessary inventory view to that player. Other-player visibility is limited to explicitly approved equipped/world-visible data. The authoritative item schema and replication granularity are unresolved. |
| Raid result and settlement reference | Raid/Extraction owner generates; persistence owner accepts/settles | Send the result to the participant and settlement boundary only after authoritative finalization. Settlement reference is not a client-editable identifier or client authority token. |
| Input, menus, local camera, effects | Local client for presentation; server for validation of gameplay intent | Not replicated as authority. Send only bounded gameplay intent; cosmetic events may be locally predicted and corrected. |
| Identity/session credentials and private service data | Identity/service boundary | Never replicate secrets, bearer tokens, or backend credentials. Use the approved server-side authentication mechanism. |

### Proposed UE object placement

Subject to gameplay framework review, use UE framework objects according to their normal authority/lifetime responsibilities:

- **GameMode:** server-only raid admission and server-side rules; never a source of client UI state.
- **GameState:** replicated raid-wide phase and public, minimal raid status.
- **PlayerState:** replicated participant identity/status only where visibility is approved; avoid using it as a catch-all for private inventory or credentials.
- **Pawn/Character:** movement and presentation-relevant character state; server validates interactions against authoritative actor state.
- **Subsystem/owned service objects:** internal raid, extraction, inventory, and settlement coordination where their accountable owners define the API. Do not invent a shared mutable network state store.

These are placement proposals, not a finalized class design. Dedicated ownership, lifetime, dormancy, relevancy, and property layouts must be profiled and reviewed before implementation.

## 4. Replication and interest management

### Initial strategy

- Begin with UE's native replication and relevancy mechanisms for the bounded first raid slice. Replicate only changed, gameplay-relevant state to the smallest valid audience; avoid per-frame replicated properties where event/state transitions suffice.
- Evaluate **Replication Graph** as the preferred candidate if measured actor counts, connection counts, or relevancy evaluation cost make default gathering unsuitable. Define graph nodes around actual map/actor categories (for example, always-relevant raid state, per-connection owned actors, spatial world actors, and bounded AI groups) only after profiling.
- Keep Replication Graph as a transport/relevancy optimization: gameplay owners still define authoritative state and visibility. Do not encode gameplay authority or persistence rules in graph nodes.
- Confirm compatibility with the pinned UE 5.8 engine build and compare against native replication before selecting Replication Graph. The replication backend choice, including any evaluation of Iris, is **unresolved** and must not be inferred from this proposal.

### First-slice relevance rules

1. Raid-wide phase and extraction availability are relevant to admitted participants who need them.
2. A player's own authoritative status and inventory view are sent to that player; other players receive only approved public status/equipment.
3. Pawns, loot, and AI are relevant by server-defined spatial/gameplay rules. Client-side visibility or occlusion is not authorization.
4. Server-only timers, hidden loot data, account identifiers not needed in-world, internal audit fields, and settlement credentials are not replicated.
5. Relevance distance, update frequency, priority, dormancy, AI grouping, and maximum actor counts are **TBD** pending map scale and measurements.

Do not treat replication relevancy as an anti-cheat boundary. Every received client action is independently validated by its authoritative system.

## 5. RPC and message trust rules

### General rules

- Treat every client-originated RPC, property, timestamp, actor reference, and claimed result as untrusted, even on an authenticated connection.
- Client RPCs express **intent**, not a command that the server must honor. The server derives actor ownership from the connection and verifies the actor is in the correct raid, state, range, phase, and permission.
- Validate enum values, object references, payload sizes, counts, sequence numbers, and state transitions. Reject malformed, stale, unauthorized, duplicate, or out-of-phase requests without mutating state.
- Apply bounded per-connection/per-action rate limits and emit server-side security/diagnostic events for repeated invalid requests. Thresholds and responses are **TBD**.
- Avoid sending one client's requests directly to another client. Server-mediated responses must be scoped to authorized recipients.
- Reliable delivery is for low-frequency state-changing requests/events where loss is unacceptable; it is not a substitute for idempotency, rate limits, or validation. High-frequency movement/input/cosmetic updates should use the selected engine-supported patterns appropriate to their semantics. Exact reliability and ordering policies are **TBD** per API.
- Server-to-client RPCs and replicated state are presentation/notification, not proof of durable settlement. The client must not be able to invoke server-only methods or write server-owned properties.

### First-slice request policy

| Client request | Server validation and outcome |
|---|---|
| Join/admit | Validate allocation/session authorization, participant identity, capacity policy, and server lifecycle. Reject unauthorized or late join; late join is excluded by the raid spec proposal. |
| Movement/input | Validate ownership and allowed movement/action state using the selected UE movement model. Server simulation remains authoritative; reconcile prediction. |
| Interact/pick up loot | Validate participant is active, target belongs to this raid and is interactable, server-observed range/line-of-sight/gameplay rules pass, and inventory transaction is valid. |
| Start extraction | Validate active raid, participant is alive and eligible, endpoint is configured/available, participant is within server-validated zone, and no conflicting attempt exists. Create/return one server-owned attempt. |
| Cancel extraction | Validate the active attempt belongs to the caller. Server determines whether cancellation is still valid; repeated cancels must be harmless and must not create another attempt. |
| Report client observation (for example, hit/aim input) | Treat as bounded input only. Combat server validates timing, weapon state, target and applicable hit rules before applying a result. Exact lag-compensation policy is a pending combat decision. |
| Claim result, loot, or extraction completion | Never accept as authority. Server creates the result; persistence service validates the authenticated server-originated settlement request and idempotency key. |

RPC names, payload schemas, rate limits, lag compensation, anti-cheat instrumentation, and protocol version negotiation require subsystem contracts before implementation.

## 6. Movement, combat, and prediction boundary

For responsiveness, the owning client may locally predict its own movement and presentation where supported by the selected UE movement path. The server remains the source of truth; clients correct to authoritative state. Prediction must not directly grant interaction range, loot, damage, or extraction completion.

Combat and ballistics define their own authoritative resolution contract. The server must decide accepted firing state and damage. Whether to use server-side rewind/lag compensation, how to bound historical state, and which actions receive compensation are **unresolved**; there is no approved latency or fairness budget. Do not add a client-trusted hit result as a shortcut.

## 7. Disconnect, reconnect, and server interruption

The raid spec proposes a grace period and same-instance reconnect where policy allows, with expiration producing `Abandoned`. This section turns that into a network contract, while leaving its timing and product policy open.

### Disconnect/reconnect flow

1. On connection loss, the server marks the participant connection as unavailable and starts a server-owned grace timer. It retains the participant's authoritative raid state for that interval. Whether the pawn remains present, becomes inert, or is removed is an **unresolved gameplay/safety decision**.
2. Reconnect requires re-authentication/authorization and proof that the participant is entitled to rejoin the same raid instance. A client-provided raid ID alone is insufficient.
3. Before restoring control, the server reconciles the reconnecting participant against retained server state and the approved identity/session contract. It sends a fresh authoritative snapshot; it does not restore client-cached inventory, health, extraction progress, or result state.
4. Reconnect is allowed only while the same raid instance is active and the participant has no terminal state. Restoration ordering and in-flight action handling must be deterministic.
5. When the grace period expires, the server commits `Abandoned` and applies the raid spec's approved terminal/loot policy. A later connection cannot resume that terminal participant.
6. Grace duration, concurrent reconnect handling, party consequences, and persistence of disconnected state are **TBD**.

### Dedicated-server interruption

- A server process loss is distinct from an individual disconnect. No automatic extraction or reward is inferred from a missing server.
- Result settlement must tolerate retry with the same server-generated idempotency key. If durable in-flight results are unavailable, recovery policy must explicitly choose a fail-safe outcome and prevent duplicate or fabricated grants.
- Whether a raid can be resumed on a replacement process, what state is durably checkpointed, and how allocation detects/recovers an unhealthy process are **unresolved** dependencies on server operations and persistence.

## 8. Bandwidth and scalability measurement plan

No bandwidth, tick, latency, memory, population, AI, or hardware target has been approved. All numeric targets and thresholds are **TBD**; fill them in only after product, performance, and operations review. Do not claim that 100 players or hundreds of AI are supported.

### Establish an evidence-based baseline

1. **Select test environment:** Record UE 5.8 engine revision, dedicated-server build/configuration, server CPU/RAM/network class, client hardware, map version, region/RTT, packet loss/jitter profile, and build identifier.
2. **Define representative workload:** Record player count, AI count and behavior, replicated actor counts, loot/container density, combat activity, extraction interactions, and duration. Begin with the approved first-slice population; scale in controlled steps. Large-goal profiles are experiments, not acceptance criteria.
3. **Instrument per connection and server:** Capture inbound/outbound bytes and packets, replication bytes by actor/class/property/RPC, relevant actors and channel/connection counts, packet loss/retransmits where available, server frame/tick time, CPU, memory, and network saturation.
4. **Run repeatable scenarios:** Idle/staging, traversal, clustered and distributed players, AI engagement, simultaneous interaction/extraction, disconnect/reconnect, and peak actor churn. Include steady-state and burst intervals.
5. **Test network impairment:** Repeat with recorded RTT, jitter, loss, and bandwidth constraints representative of target regions. Measure correction, action rejection, interaction outcomes, and reconnect correctness.
6. **Compare configurations:** Native relevancy versus candidate Replication Graph (and other engine-supported candidates only if justified), with identical seeds/content/workloads. Optimize only against recorded bottlenecks.
7. **Report distributions and regressions:** Publish p50/p95/p99 and maximums for meaningful metrics, sample counts, build/configuration, known limitations, and comparison to approved budgets. Do not use averages alone.
8. **Set gates:** Performance owner and QA agree numeric acceptance budgets before implementation exit. Re-run after material changes to map scale, replication schema, AI, or server configuration.

### Required metric groups

| Area | Evidence to collect | Numeric acceptance |
|---|---|---|
| Network egress/ingress | Per-client and aggregate bytes/sec, packet rate, burst size, actor/property/RPC attribution | **TBD** |
| Server health | Game/network frame time, tick overruns, CPU, memory, actor/channel counts | **TBD** |
| Responsiveness | Input-to-server and server-to-client timing, extraction request/confirmation latency, correction frequency | **TBD** |
| Reliability | Invalid/stale request rates, disconnects, reconnect completion/failure, result retry/duplicate counts | **TBD** |
| Scale | Maximum tested players, AI, replicated actors, map footprint, simultaneous interactions | **TBD; report tested values, not goals as achieved** |

## 9. Dependency contracts

The networking owner defines replication transport, visibility policy, and message conventions. It does not take ownership of gameplay meaning, persistence, or service authorization.

| Dependency owner | Contract required from networking / required by networking |
|---|---|
| Gameplay Framework | Stable raid and participant states, actor lifetimes, server-only transition APIs, admission lifecycle, and client-visible state requirements. Networking will not invent gameplay transitions. |
| Raid and Extraction Lifecycle | Server-owned phase/attempt/result transitions, extraction validation inputs, terminal ordering, and idempotent result identity. Network delivery does not declare extraction success. |
| Player Movement | Movement authority/prediction/reconciliation contract, authoritative position access, interaction location semantics, and movement test scenarios. |
| Combat and Ballistics | Server-side firing/damage resolution contract, hit/event schema, weapon-state validation, and decision on lag compensation. |
| Inventory and Loot | Server-authoritative mutation API, item identity/version, visibility policy, transfer constraints, and durable-result handoff. Replication is not inventory ownership. |
| Identity and Accounts | Authenticated participant identity, session expiry/revocation, reconnect authorization, and secret handling. Credentials must remain off replicated state. |
| Matchmaking and Dedicated Server Operations | Allocation/admission data, capacity policy, readiness/health/shutdown lifecycle, and process-failure notification. Hosting and deployment choices remain independent decisions. |
| Persistence and Data | Authenticated server-to-service settlement, result schema/versioning, idempotency, retry/reconciliation, and crash recovery behavior. |
| Security and Moderation | Threat model, abuse telemetry, rate-limit response, audit requirements, and security review of RPC/service boundaries. |
| Performance and Scalability | Test hardware/workload profiles, instrumentation definitions, budget ownership, and regression thresholds. |
| QA and Automation | Dedicated-server/client harness, deterministic scenarios, packet impairment coverage, and evidence retention. |
| Telemetry and Analytics | Versioned server-originated event taxonomy, identifiers that avoid leaking secrets, sampling/retention, and operational dashboards. |

Cross-owner API changes require review by the accountable owner and updates to the relevant dependency matrices before dependent implementation, consistent with the baseline.

## 10. Unresolved decisions and gates

The following are explicitly open; none is silently decided by this proposal:

- First-slice player/AI limits, target hardware, map scale, regions, and numeric network/performance budgets.
- Dedicated-server packaging, hosting, allocation, readiness/health protocol, graceful shutdown, and process recovery.
- Native replication versus Replication Graph selection; whether to evaluate Iris; actor grouping, frequency, dormancy, and relevancy values.
- Framework class/property layout, roster visibility/privacy, exact replication audiences, and protocol compatibility/versioning.
- Authentication/admission token contract, reconnect grace duration, disconnected pawn policy, terminal loot policy, and crash outcome.
- Inventory schema/transaction boundary and durable raid-result settlement/reconciliation.
- Combat lag compensation, server-side rewind, anti-cheat signals, and action-specific latency policy.
- RPC payload schemas, rate limits, telemetry thresholds, and behavior on repeated invalid requests.

Before implementation, approve the ownership/dependency matrices and the first-slice contracts above. Before declaring the network foundation accepted, demonstrate an executable dedicated-server raid slice with automated authority, invalid-request, extraction, disconnect/reconnect, result-idempotency, and profiling evidence. Success at that gate applies only to the measured first-slice configuration; it does not establish 100-player raids, hundreds of AI, beta readiness, or production scale.

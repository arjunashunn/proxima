# Player Movement Foundation

**Status:** Proposal for review; not implemented or approved for production  
**Scope:** Player-controlled movement and traversal for the first playable raid  
**Dependencies:** [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [UE_ARCHITECTURE_PROPOSAL.md](../architecture/UE_ARCHITECTURE_PROPOSAL.md), [NETWORK_FOUNDATION.md](../networking/NETWORK_FOUNDATION.md), [RAID_FOUNDATION_SPEC.md](RAID_FOUNDATION_SPEC.md)

This document defines a movement contract for the first authoritative raid slice. It proposes player-facing behavior, ownership boundaries, interaction-location semantics, and evidence needed for acceptance. The repository has no implemented character movement, map, networking, animation, or test harness. Every behavior and implementation mechanism below is a proposal, not a description of existing capability.

## 1. Purpose and experience goals

Movement should make route choices and encounter decisions consequential while remaining responsive, readable, and predictable under network delay. Players should be able to understand where they can go, how exposed or committed a movement choice makes them, and whether an interaction or traversal succeeded.

**Player experience goals (proposals):**

- Inputs produce prompt, legible movement feedback; ordinary network correction should not make control feel random or routinely undo deliberate choices.
- The raid's spaces offer more than one viable route where level design supports it: safer but slower paths, exposed direct paths, and bounded traversal opportunities. Route choice should matter without requiring a fight or a specific movement trick.
- Movement states and transitions are readable to the player, other participants, and the guard encounter. Visual animation is not the authority for collision or action success.
- Traversal is consistent with the world: no silent passing through blockers, arbitrary snapping, or client-only shortcuts.
- Movement remains subordinate to authoritative raid outcomes. A locally predicted position cannot establish loot pickup, extraction, damage, or other server-owned success.

Movement should support the raid loop of scouting, choosing a route, avoiding or engaging the guard, and deciding whether to continue toward extraction. It must not prescribe one route or make speed the sole meaningful choice.

## 2. Scope and proposed first-raid feature set

The initial feature set is deliberately narrow. It is subject to map, animation, accessibility, and combat review.

| Capability | First-raid proposal | Boundary / unresolved detail |
|---|---|---|
| Ground locomotion | Walk and a faster ground movement state; directional movement and turning should remain controllable. | Exact input mapping, acceleration, speed, braking, and stance semantics need tuning and approval. |
| Crouched movement | Consider a slower, lower-profile stance if the character, map, and guard can communicate and validate it consistently. | Whether crouch belongs in the first playable slice; collision shape, visibility, and noise effects are open. |
| Sprint | Consider a deliberate, bounded faster movement state with readable commitment/costs. | Availability, duration, recovery, turning behavior, and whether it affects guard perception are open. |
| Jump / step-up | Support ordinary movement over intended small terrain discontinuities only if the chosen collision and animation setup can do so reliably. | Explicit jump input, jump height, automatic step-up limits, and fall behavior are open; do not infer values. |
| Vault / mantle / climb | Not required for the first raid unless a selected route depends on it. If included, support only authored, server-verifiable traversal opportunities. | Traversal types, entry/exit conditions, interruption, animation/root-motion policy, and collision checks require a separate reviewed contract. |
| Slide, wall-run, dodge, grapple, swimming, vehicles | Out of initial scope unless product and level design justify one as essential. | No movement ability or shortcut is implied by this proposal. |
| Interaction / extraction approach | Movement exposes an authoritative location and locomotion state for interaction and raid validation. | Interaction owner defines target/action semantics; see §5. |

An allowed first-slice set of movement modes must be approved before implementation. Do not add a mode solely because an engine sample or framework makes it available.

## 3. Movement model and state contract

The movement owner defines legal movement states, transitions, collision behavior, and the authoritative movement data exposed to other systems. Gameplay and networking consumers use that contract rather than independently inferring state from animation or visual transforms.

### Proposed state outline

```mermaid
stateDiagram-v2
    [*] --> Controlled
    Controlled --> GroundMove: accepted movement input
    GroundMove --> GroundMove: direction/speed changes
    GroundMove --> Traversing: approved traversal begins
    Traversing --> GroundMove: server-accepted traversal completes
    Traversing --> GroundMove: invalidated or interrupted
    GroundMove --> Restricted: raid/combat/gameplay restriction
    Controlled --> Restricted: restriction applied
    Restricted --> GroundMove: restriction released
    GroundMove --> Disabled: elimination, extraction, or loss of control
    Restricted --> Disabled: terminal state
    Disabled --> [*]
```

This is a conceptual state model, not an approved enum or framework class. Terminal and restricted states must be driven by their owning gameplay system and consumed by movement; movement must not decide raid eligibility, damage, extraction completion, or persistence.

**Proposed invariants:**

1. Server-accepted movement state is the authoritative basis for collision, reach, extraction-zone occupancy, and any gameplay-relevant position query.
2. The character cannot move while its authoritative raid state or an approved gameplay restriction disallows control.
3. A traversal transition has a validated start, constrained path/volume, and server-resolved end or interruption; a client animation alone does not move the authoritative character through geometry.
4. Changes in stance or movement mode update collision and gameplay-facing state as one validated transition. No hidden animation-only state grants a smaller collision profile or other gameplay advantage.
5. Unknown, stale, or illegal movement state transitions fail closed and do not leave the character in an undefined collision or control state.
6. Presentation may smooth an approved state change, but must not conceal authoritative blockers, extraction eligibility, or encounter consequences.

## 4. Authority, prediction, and reconciliation

### Proposed authority split

- **Owning client:** captures local input and may predict only its own bounded movement and reversible presentation. It may show anticipated camera/animation response, but it does not author authoritative position or gameplay results.
- **Raid server:** validates movement input against the participant's raid state and allowed movement modes, simulates authoritative movement/collision, and owns the accepted location and traversal outcome.
- **Other clients:** observe server-approved movement state and presentation updates. They do not consume another player's client prediction as truth.
- **Gameplay consumers:** read server-side accepted movement state for interaction, extraction, combat, and AI queries. Movement does not grant those systems' outcomes.

The dedicated-server model, trust rules, and absence of an approved numeric latency/bandwidth budget follow the [Network Foundation](../networking/NETWORK_FOUNDATION.md). Listen-server authority, prediction frameworks, and concrete Unreal APIs are not selected here.

### Bounded prediction and correction proposal

Prediction is a usability mechanism, not a second authority. Before implementation, networking and movement owners must agree on an engine-supported input/state transport and document its verification against the pinned UE 5.8 toolchain.

The contract should:

- Associate movement inputs with bounded, ordered sequence identity and the server state from which they are simulated. The exact wire representation and sequencing mechanism remain implementation choices.
- Predict only the owning character's approved movement modes and local presentation. Do not predict successful interactions, damage, loot mutation, extraction, or durable state.
- Bound how much unacknowledged input, prediction history, and any accepted server correction history can be retained or replayed. Define limits from measured memory, latency, and fairness requirements; **no numeric bound is approved here**.
- Have the server reject or safely ignore invalid, stale, duplicated, out-of-order, malformed, or out-of-state input without allowing arbitrary client displacement or mode changes.
- On authoritative correction, reconcile the owning client's movement against accepted server state and replay only still-valid, bounded input using the selected movement mechanism. Clear or invalidate prediction that crosses a terminal state, incompatible mode change, teleport/spawn, or other approved discontinuity.
- Smooth small presentation discrepancies only where that does not cause the client to believe it can interact, see through a blocker, occupy an extraction zone, or avoid a server-resolved consequence. Large corrections should be visible and diagnosable rather than hidden by prolonged smoothing.
- Avoid correction loops in which local smoothing changes the next gameplay input basis. Record correction causes so tuning can distinguish normal drift from invalid movement and implementation defects.
- Keep server decisions tied to server simulation and ordering. Any historical-position allowance for interaction or combat is a separate, explicitly approved policy; client timestamps or claimed positions are never authoritative.

**Open prediction policy:** whether the first slice predicts all allowed ground movement, which traversal states may be predicted, how server movement history is used for latency fairness, and what correction presentation is acceptable remain unresolved. Select based on a playable networked prototype and test evidence, not assumed engine behavior.

## 5. Interaction-location contract

Movement provides a stable, server-authoritative location/state query to the Player Interaction owner and raid systems. Interaction owns what a target/action means; movement owns the accepted character movement state and collision basis. Their API boundary must be agreed before code.

### Proposed request and validation flow

1. The client submits an interaction **intent** identifying the requested action and target using an approved, bounded identifier/reference. It may include a sequence/correlation value for duplicate handling, but does not choose the authoritative origin or claim reach.
2. The server verifies participant ownership, raid state, action eligibility, target validity, and request freshness. It obtains the participant's accepted server movement state at the policy-defined evaluation point.
3. The server derives an interaction origin and reach/volume from an approved character/interaction contract, then applies target-specific server checks such as range, obstruction/line-of-sight, facing, interaction state, and any required movement restriction.
4. If allowed, the owning interaction system performs the action and returns an authoritative result. Repeated requests must not duplicate a state-changing action.
5. The client presents pending feedback as provisional and presents success only on authoritative confirmation. Rejection, target invalidation, or server correction resolves the pending presentation clearly.

### Location semantics that must be specified

- **Canonical origin:** choose the character reference used for interaction checks (for example, a stable body/capsule-derived point or an explicitly designed interaction origin). Do not assume a camera location, mesh socket, or a particular Unreal API is appropriate. The same semantics must be used by interaction, extraction, and relevant AI/combat queries where their contracts require comparable locations.
- **Evaluation time:** define whether the server checks the latest accepted position at request processing or a bounded historical accepted position. The default proposal is server-current accepted state; any historical allowance needs a reviewed, finite fairness and abuse policy and must not reuse arbitrary client-reported transform/time.
- **Reach and obstruction:** target/action owners define the valid reach and collision/visibility query rules by target category. Distinguish physical collision, visual obstruction, and interactability where the design needs it. Values and query implementation are **TBD**.
- **Mode/state restrictions:** define whether traversal, sprinting, restricted, extracting, or other states can begin or continue an interaction. Movement reports authoritative state; the action owner decides its action policy.
- **Moving targets:** evaluate target identity, current server transform/state, and reach consistently. Define cancellation when target moves, becomes unavailable, or changes ownership during an interaction.
- **Feedback under correction:** if predicted local position appears in range but accepted server position is not, reject with a readable result and correct presentation. Do not widen server reach implicitly to conceal prediction error.

Extraction is an interaction with additional Raid/Extraction rules. The raid server still validates active state, eligibility, endpoint, authoritative zone occupancy, hold, and terminal ordering. Interaction or movement cannot mark a player extracted.

## 6. Guard encounter and route implications

The first-slice guard is a server-owned encounter (AI behavior/perception owner remains accountable). Movement should provide it with consistent server-observed position, locomotion/stance state, and traversal events only to the extent those are approved inputs to the AI perception/behavior contract.

**Design proposals:**

- Route geometry and traversal affordances should give players readable alternatives to approaching the guard directly: observe, reposition, evade, distract, or engage. Exact map layout belongs to Level/Environment Design.
- Movement should not let clients tunnel through doors, walls, cover, or traversal blockers that are authoritative for the guard or other players.
- If crouch, sprint, jump, or traversal changes detectability, that relationship must be explicit, server-resolved, communicated consistently, and tuned with AI. This document assigns no noise radius, detection multiplier, visibility rule, or stealth guarantee.
- Animation, camera, stance, collision, and guard perception must not disagree about whether the player is exposed or can pass through a route. Cosmetic pose is not evidence that the server changed collision or perception state.
- Traversal over or around the guard must not bypass encounter constraints by exploiting client-only collision, unbounded movement correction, or an unauthored path. The AI and level owners define whether a route is physically possible and how the guard can respond.
- Avoid making sprinting or one traversal technique mandatory. A slower or more exposed route should remain understandable and intentionally balanced against alternate routes.

Movement/AI integration should specify a minimal event/state interface (accepted mode changes, authoritative location, traversal begin/end/interruption, and relevant movement-derived perception signals). AI owns interpretation; movement does not implement guard detection or combat behavior.

## 7. Data, observability, and ownership

The movement owner defines the canonical movement state and its lifecycle. The network owner defines transport and replication policy. The Gameplay Framework owns participant lifecycle and restrictions; Interaction owns action validation/result; Raid/Extraction owns eligibility and terminal states; AI owns guard response. Avoid duplicate writable movement state in these consumers.

**Candidate runtime data (proposal only):** accepted location and orientation, allowed movement mode, relevant stance, velocity or equivalent simulation state, traversal status, input/state ordering identity, and correction/rejection diagnostics. Exact fields, visibility, privacy, and replication granularity need API review. Do not replicate movement history or prediction internals to other clients without a demonstrated need.

Useful server/client diagnostics should distinguish:

- accepted input and movement mode transitions;
- rejected input and invalid transition causes;
- client correction magnitude/category and reconciliation outcome;
- interaction requests rejected for movement/location/state reasons;
- traversal completion, interruption, and collision/blocker outcomes;
- movement state at extraction/terminal transitions.

Telemetry must follow the approved privacy and event-schema contracts. Do not log credentials or use client-reported position as audit evidence.

## 8. Test and performance requirements

No player count, movement tick rate, correction threshold, memory limit, bandwidth budget, hardware target, or latency target is approved by this proposal. Performance owner and QA must define measurable thresholds for the first-slice environment before acceptance; do not silently assign numeric budgets or treat aspirational raid scale as achieved capacity.

### Required functional and network evidence

| Test area | Scenarios and expected evidence |
|---|---|
| Movement state | Legal and illegal transitions; control restriction and terminal-state enforcement; consistent collision/state after interruption. |
| Authority | Client attempts to forge position, speed, stance, traversal completion, or state; server outcome remains based on accepted simulation and invalid input cannot grant gameplay advantage. |
| Prediction/reconciliation | Normal movement, packet delay/jitter/loss, correction, stale/duplicate/out-of-order inputs, mode changes, spawn/teleport discontinuity, and bounded history exhaustion. Show convergence and no unbounded replay/resource growth. |
| Traversal/collision | Authored valid paths and blocked/invalid paths; interruption, competing state changes, moving blockers where applicable, and client/server collision agreement. Include edge transitions at map boundaries and extraction geometry. |
| Interaction contract | In-range and out-of-range requests; obstruction; accepted versus predicted position mismatch; stale target; moving target; duplicate request; disallowed movement state; server confirmation/rejection behavior. |
| Raid integration | Spawn/control handoff, extraction-zone occupancy under correction, extraction start/hold invalidation, elimination/restriction, disconnect/reconnect if supported, and terminal control disablement. |
| Guard integration | Guard response to allowed movement states and routes; server/client agreement on position and exposure inputs; evasion and engagement alternatives; no perception based on client-only movement. |
| Abuse and robustness | Excessive/malformed input, impossible mode requests, forged timestamps/sequence data, invalid references, replayed requests, and attempts to bypass blockers or extract from an invalid location. Fail closed and emit diagnostics. |
| Human readability | Playtest whether players can distinguish movement states, route risks, traversal affordances, and interaction success/rejection under representative network conditions. Record qualitative findings and build/map identifiers. |

### Performance and scalability evidence

Profile the approved first-raid scenario on documented server/client hardware and engine revision. Collect distributions and maxima (not averages alone) for server movement simulation cost, relevant actor/collision query cost, client frame impact, movement and correction traffic, prediction-history memory, reconciliation frequency/severity, and interaction-location validation cost. Include traversal and guard encounter activity, clustered players, and impaired network conditions.

Performance acceptance values, workload population, map scale, impairment profile, and regression thresholds remain **TBD** with the Performance and QA owners. Compare alternatives only on the same recorded workload. Re-profile after material changes to collision, traversal modes, replication, map geometry, or guard query frequency. Do not select or claim a specific UE movement or networking API until its availability and behavior are verified against the pinned UE 5.8 build.

## 9. Edge cases and failure behavior

- **Spawn/respawn/teleport:** invalidate incompatible prediction and establish a fresh authoritative movement baseline before control resumes.
- **Elimination or extraction completion during traversal:** owning raid/combat state takes precedence; server resolves a deterministic interruption and movement cannot preserve control through a terminal transition.
- **Blocker changes mid-traversal:** server collision and the traversal owner resolve completion/interruption; never complete solely from an animation notify or client timer.
- **Disconnect/reconnect:** server-retained movement and participant state govern restoration. Never restore a client-cached location or permit movement before authorization and reconciliation.
- **Server correction while interacting:** interaction uses its approved authoritative location semantics; pending client feedback resolves to success or a clear rejection without duplicate action.
- **Missing/invalid movement configuration or collision data:** fail closed to a safe, controllable or restricted state as defined by gameplay; reject invalid traversal rather than allowing a pass-through.
- **Conflicting actions:** define deterministic ordering for movement restriction, interaction, elimination, and extraction transitions; stale requests must not reactivate control.
- **Unsupported mode or protocol version:** reject safely and record a diagnostic; do not reinterpret unknown data as a more permissive mode.
- **Clock or input discontinuity:** use approved server sequencing/state, not client wall-clock claims, to order gameplay-relevant movement.

## 10. Balancing and tuning variables

These are candidate design variables, not selected values. Externalization and live tuning depend on the approved content/configuration contract.

| Variable | Purpose | Approval needed |
|---|---|---|
| Walk/faster movement speeds, acceleration, braking, turn response | Responsiveness, controllability, route timing | Product, movement, animation, performance |
| Stance movement and collision profile | Readability, route access, guard/combat interaction | Product, movement, AI, level, animation |
| Sprint availability, duration/recovery, turning and interruption | Risk, pace, exposure, route trade-offs | Product, combat, AI, movement |
| Jump/step-up and traversal affordances | Map route choices and obstacle consistency | Level, movement, animation, networking |
| Traversal path/volume and interruption rules | Server-verifiable movement through authored geometry | Movement, level, networking, QA |
| Interaction origin/reach/obstruction policy | Fair and consistent interaction validation | Interaction, movement, networking |
| Prediction history/correction presentation limits | Responsiveness, abuse resistance, resource bounds | Networking, performance, QA |
| Guard perception inputs and response to movement modes | Stealth/readability and encounter balance | AI, movement, product, level |
| Movement replication cadence/relevancy | Traffic and observer readability | Networking, performance |

Every chosen value should be tested in the representative raid context, versioned with the owning content/configuration contract, and reviewed for route viability and server/client consistency.

## 11. Open decisions and acceptance gates

**Open decisions:**

- Which movement modes are essential to the first raid: crouch, sprint, jump, automatic step-up, or any authored vault/mantle?
- What first-slice control mapping, input buffering, acceleration/turning feel, and accessibility requirements should be targeted?
- Which UE movement framework/mechanism and simulation settings fit the project, and have they been verified against the pinned UE 5.8 engine?
- What collision model, canonical character/interaction origin, traversal authoring rules, and animation/root-motion policy will be used?
- What input history, prediction boundary, historical-location fairness policy, correction threshold, and correction presentation are acceptable under target network conditions?
- How should stance, speed, traversal, and exposure affect the guard's perception, and what feedback makes those consequences legible?
- Which systems consume movement-derived state, at what authority boundary, and what data can be replicated to each audience?
- What are the approved map scale, target hardware, player/AI workload, bandwidth/tick/memory budgets, and regression thresholds?
- What are the deterministic ordering rules for interaction, traversal, combat restrictions, extraction, disconnect, and terminal state?

**Acceptance gate (proposal):** movement is ready for first-slice integration only after its mode/state and interaction-location contracts are reviewed by Gameplay Framework, Networking, Player Interaction, Raid/Extraction, AI, Level/Environment, Animation, QA, and Performance owners. It is acceptable for the first playable raid only when the executable client/server slice demonstrates responsive bounded prediction, authoritative collision/location, deterministic reconciliation and interaction outcomes under impaired network conditions, readable route/guard behavior, and the agreed automated and profiling evidence. This document alone does not authorize implementation, establish numerical performance budgets, or claim production-scale support.

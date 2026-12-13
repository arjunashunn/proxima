# AI Systems Foundation

**Status:** Architecture contract with a partial native guard implementation; not Beta-accepted
**Scope:** AI needed by the first executable raid foundation  
**Basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [007_AI_SYSTEMS.md](../../.github/prompt_library/007_AI_SYSTEMS.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), and [RAID_FOUNDATION_SPEC.md](../design/RAID_FOUNDATION_SPEC.md)

## 1. Purpose and decision status

Define a server-authoritative, testable NPC AI boundary for the first raid, while
keeping later AI features from becoming hidden prerequisites. A native guard,
guard actor, optional patrol component, and Unreal automation-test sources are
present under `Source/proxima/AI`. This is a partial implementation of the
proposed contract, not evidence that the first raid is integrated, validated,
or Beta-ready. The referenced source has not received compiler or runtime
validation in this task, and no scale target is claimed.

The first playable raid is approved to include one hostile guard archetype.
Therefore:

- **Approved scope:** One modest hostile guard archetype, with no squad
  coordination. Guard behavior and optional patrol code exist; production
  content, encounter tuning, full perception/navigation integration, and
  Squad and Faction AI remain unaccepted or planned.
- **Still unresolved:** The guard's exact archetype, encounter behavior,
  tuning, navigation profile, and acceptance budgets.
- **Not a claim:** No NPC count, server capacity, frame rate, or multiplayer
  performance has been measured or approved.

## 2. Scope by milestone

| Capability | First executable raid | Later, after separate approval |
|---|---|---|
| NPC presence | One hostile guard archetype; no squad coordination | Expand only against a measured content and server budget |
| Individual behavior | Idle/patrol, observe, investigate a server-validated stimulus, engage, lose contact, return to a home area, and recover from failed movement | Archetype-specific behaviors, advanced tactical roles, persistent routines |
| Combat | Reuse the combat owner's damage, targeting, and elimination contracts; server authorizes actions | Rich cover tactics, suppression, coordinated flanks, complex ability use |
| Perception | Server-side sight/visibility for the chosen encounter; bounded candidate evaluation | Hearing, environmental clues, shared faction intelligence, specialized senses |
| Navigation | Server path following on the raid map's validated navigation data | Multi-floor/large-world strategies, dynamic obstacle planning, specialized traversal |
| NPC coordination | None; do not imply shared squad or faction intelligence | Squad AI, command AI, faction-level planning |
| Other classes | Civilian, scavenger, drone, boss, economy, world simulation, and dynamic-event AI are out of first-slice scope | Separate specifications and acceptance gates required |
| Multiplayer | Server decides; clients receive only relevant presentation/state | Broader interest management and scale policies as supported by profiling |

The guard is part of the approved first playable raid scope, not a commitment to
a broader enemy roster. It must be a working, server-authoritative gameplay
system rather than a placeholder. Do not add client-authored outcomes to make
the encounter appear functional.

## 3. Authority and ownership boundaries

The dedicated raid server is the sole authority for NPC perception decisions,
behavior state, movement intent, target selection, action requests, damage
requests, and terminal state. A client may render replicated state and play
cosmetics; it cannot tell the NPC what it perceived, who it chose, whether it
hit, or whether it died.

| Owner | Owns | Does not own |
|---|---|---|
| **AI Navigation and Perception (#16)** | NPC sensing inputs, perception filtering, path requests/results, navigation validity and failure reporting | Damage rules, account/raid outcomes, client visibility policy |
| **AI Combat Behavior (#17)** | Individual NPC state/decision logic and requests to perform combat actions | Final hit/damage authority, weapon rules, replication transport |
| **Squad and Faction AI (#18)** | Future group/faction coordination contracts | First-slice individual AI or shared ownership of individual decisions |
| Gameplay Framework (#04) | NPC/raid actor lifecycle and integration point | AI tactical decisions |
| Combat Framework (#07) | Authoritative hit, damage, death/elimination outcomes | AI target selection or perception |
| Player Movement (#05) / movement owner | Movement simulation and accepted movement requests | AI intent policy |
| Replication and Interest Management (#30) | Network relevancy, replicated fields/events, bandwidth policy | Server AI decisions or behavior-tree/state-machine ownership |
| Content Definitions and Balance (#44) | Versioned archetype parameters and validation rules | Runtime authority or executable decision logic |
| QA and Automation (#45), Performance and Scalability (#46) | Test evidence and performance gates | Silent changes to subsystem behavior |

The AI owner submits an intent, such as a target reference or navigation goal.
The owning movement/combat subsystem validates and executes it. AI must not
write another subsystem's authoritative state directly. Cross-boundary changes
require an interface proposal and integration review under the baseline's
ownership rules.

## 4. Runtime contracts

These are logical contracts, not approved Unreal types or serialized schemas.
Field names and representations remain subject to the owning subsystem.

### 4.1 Behavior input and output

**Inputs:** Server-observed lifecycle events; the NPC's authoritative life and
movement status; filtered perception updates; navigation results; and
combat-owner events. Inputs carry stable actor/entity references and server
ordering information. Invalid, stale, or unresolved references are discarded
or cause a safe recovery state.

**Outputs:** A bounded intent: desired high-level state, navigation goal,
candidate target, or combat action request. The recipient validates the
request. Behavior decisions must be repeatable from the same authoritative
inputs where practical; any randomness uses server-owned, recorded seed/state
if deterministic replay is required.

**Proposed event envelope:** event kind, server sequence/time, source entity,
optional target entity, and version. The final schema and clock semantics are
unapproved.

### 4.2 Minimal individual state contract

For the first-slice guard, use a small explicit state model:

1. **Inactive** — not eligible to act (not spawned, disabled, or terminal).
2. **Idle/Patrol** — remain at an approved anchor or follow a configured
   patrol route.
3. **Observe** — a valid stimulus is being evaluated; no attack is implied.
4. **Investigate** — move toward a valid, bounded last-known stimulus location.
5. **Engage** — request combat actions against a currently valid target.
6. **Return** — target confidence has expired or investigation has ended; move
   toward the assigned home/route.
7. **Recover** — retry or stop safely after a failed path/action request.
8. **Terminal** — dead, removed, or otherwise unable to act.

Transitions are driven by server events and validated conditions, not
client-reported events. In particular, a target is forgotten or downgraded
when its perception record expires; an NPC does not retain omniscient tracking.
Exact timeouts, distances, combat interruption rules, and whether `Observe` is a
separate state are **unapproved tuning/design choices**.

Implementation may use a finite state machine, StateTree, Behavior Tree, or
another Unreal-supported mechanism. **No implementation mechanism is approved
by this document.** Select one after the engine/toolchain and profiling plan
are verified; avoid maintaining duplicate sources of truth for state and
transitions.

### 4.3 Blackboard / decision context

The following conceptual values are server-private decision context. They are
not automatically replicated:

| Value | Contract |
|---|---|
| Self entity and archetype/config version | Stable identity and validated data reference |
| Life/enable state | Consumed from the lifecycle/combat owner |
| Current high-level state | Written by the AI decision owner |
| Current target candidate | Reference must be valid and revalidated before action |
| Last-known stimulus position/time/confidence | Derived from server perception; expires or decays by policy |
| Home anchor / patrol route reference | Server-configured content reference; validated when spawned |
| Current movement goal and result | Goal requested by AI; outcome supplied by navigation/movement owner |
| Pending action / result | Request and authoritative result from the combat/action owner |
| State/event sequence | Server ordering for diagnostics and stale-event rejection |

These values must not contain client-provided authority claims. Avoid copying
unbounded histories or every sensed actor into each NPC context. The retention
and data layout are implementation decisions.

## 5. Perception contract

Perception is evaluated on the server and is the only source of target
knowledge for AI decisions. For the recommended first guard, begin with a
bounded visibility query and server-validated line of sight against eligible
raid participants. Exact range, field of view, update cadence, visibility
rules, and target prioritization are **unapproved**.

Requirements:

- Filter by server-known raid membership, actor validity, and gameplay
  eligibility before behavior can select a target.
- Evaluate visibility from authoritative world state, not a client's camera,
  hit report, or replicated presentation state.
- On loss of visibility, provide at most a last-known location with a
  server timestamp/confidence policy; do not continuously reveal or track a
  hidden player.
- Bound candidate count and query frequency; stagger or schedule work where
  correctness allows. Any cadence change requires behavior and profiling
  validation.
- Do not replicate hidden targets, sensory records, or confidence values to
  clients. Replication must not disclose NPC awareness through unrelated fields.
- Emit diagnostics for invalid references and query failures without turning
  transient sensing failure into an authoritative hit or kill.

Hearing, faction alert sharing, environmental investigation, and perception
through complex materials are later capabilities unless separately approved.

## 6. Navigation and action contracts

The AI requests semantic destinations (patrol point, stimulus location, or
home anchor). The navigation/movement owner resolves and validates a path and
reports progress, completion, or failure. Behavior reacts to that result;
it must not teleport an NPC, directly manipulate replicated transforms, or
assume a requested route is traversable.

First-slice map/content prerequisites, if NPCs are included:

- Navigation data must be generated and validated for the NPC's movement
  profile on the raid map.
- Spawn anchors, patrol points, and home anchors must resolve to valid map
  locations.
- A failed/blocked path must enter bounded recovery (for example, retry once
  under policy, choose a safe anchor, or remain inactive), not an unbounded
  per-frame retry loop.
- Movement speed, collision, and movement replication remain owned by the
  movement subsystem.
- Combat requests are sent through the combat contract and can be rejected;
  AI does not apply damage or declare a hit itself.

Pathfinding algorithm, dynamic obstacle policy, retry limits, and engine
navigation components are **unapproved implementation choices**.

## 7. Multiplayer replication policy

The server runs the simulation. Clients receive only enough replicated
information to present NPCs that are relevant to them.

**Replicate as needed by the approved network contract:**

- Stable network identity and lifecycle/terminal state.
- Server movement through the project's standard movement replication path.
- Minimal presentation state needed for animation/telegraphing (such as a
  coarse replicated action/state identifier), with update frequency and
  relevancy owned by Replication and Interest Management.

**Keep server-only:**

- Full blackboard/context, perception candidates and sensory history.
- Unseen target identities/locations, AI random seeds, decision traces, and
  internal path-search data.
- Unvalidated action requests and intermediate candidate scoring.

Clients may interpolate movement and play cosmetic animation, but presentation
cannot commit gameplay outcomes. A client-side prediction, if later considered,
is presentation-only and must reconcile to server state. No peer-to-peer or
client-authoritative NPC mode is proposed.

The initial raid population, relevancy radius, update rates, packet budgets,
and prioritization under congestion are unresolved. Do not equate server
authority with unrestricted replication.

## 8. Performance measurement and scaling

No numeric AI budget or supported NPC population is established. The baseline
requires profiling evidence and identifies target hardware, tick, bandwidth,
and server limits as unresolved. Establish budgets only after the dedicated
server target and representative raid content are known.

### Measure before raising population

Capture a reproducible baseline and report at least:

- Dedicated-server frame/tick time distribution (including p50, p95, and p99)
  with AI disabled and enabled.
- AI decision, perception, and navigation CPU time, both total and per active
  NPC; include worst observed cohort and spike behavior.
- Active and pending path requests, failed/retried paths, and query counts.
- Server memory attributable to AI actors and their decision/perception data.
- Outbound replication bytes and update counts attributable to NPCs, by
  connection and relevancy cohort where instrumentation permits.
- Raid/player/NPC counts, map, behavior mix, hardware, build/config version,
  duration, and test conditions for every result.
- Correctness signals alongside cost: state-transition latency, stale target
  use, action rejection, navigation failure, and replication divergence.

These are required measurements, not claimed results. QA and Performance
owners define an approved workload, hardware matrix, thresholds, and
repeatability criteria before acceptance.

### Proposed scale strategy

1. Profile the smallest approved encounter on the target dedicated server.
2. Increase active NPC workload in controlled steps, holding map, player load,
   behavior mix, and hardware constant.
3. Track the first saturation point against approved server-frame,
   memory, and bandwidth thresholds; set an operational cap below that point
   with an agreed safety margin.
4. Test overload behavior. Reduce non-critical sensing/decision frequency or
   defer low-priority work only if behavior owners approve the resulting
   freshness and fairness tradeoffs. Never silently drop authoritative combat
   validation.
5. Re-run after changes to content, map complexity, engine version, networking,
   or behavior implementation.
6. Publish results with configuration and limitations. A test at one
   population does not establish support for larger populations.

Event-driven updates, staggered perception, distance/visibility work tiers,
and simplified distant behavior are candidate optimizations, not approved
features. Any tier must preserve server authority and must not expose hidden
information. **This specification makes no claim that hundreds of AI are
supported.**

## 9. Failure handling and observability

- Invalid archetype/config or missing required navigation data: fail closed
  for that NPC, report a diagnostic, and do not spawn an uncontrolled actor.
- Stale target or invalid entity reference: clear/revalidate it before action.
- Failed path or action: receive an explicit result, enter bounded recovery,
  and preserve combat/navigation ownership.
- AI update overload: emit counters/timing and apply only an approved
  degradation policy; do not skip server-side hit validation or invent
  client-side results.
- Server stop or raid termination: lifecycle owner disables AI and resolves
  NPC terminal/despawn state; raid-result and persistence policy remain owned
  by the raid/inventory/persistence contracts.

Proposed telemetry includes state transitions and reasons, perception query
counts/results, path requests/failures, action requests/results, per-system
timings, active NPC count, and replication volume. Event schema, sampling,
retention, privacy, and alert thresholds remain with Telemetry and Operations
owners for approval. Diagnostic detail must not be sent to clients if it
reveals hidden player locations or internal AI knowledge.

## 10. Verification gates

Before any AI slice is accepted, QA should cover:

- State transition validity, terminal-state behavior, and stale-event handling.
- Perception eligibility, visibility loss, target expiry, and rejection of
  client-supplied awareness.
- Navigation success/failure, invalid anchors, and bounded recovery.
- Combat requests rejected/accepted by the combat owner, with damage outcomes
  authoritative on the server.
- Multiplayer replication: relevant clients receive presentation state;
  clients cannot change NPC state, targets, movement outcomes, or damage.
- Raid shutdown and NPC despawn/terminal handling.
- Repeatable dedicated-server profiling under an approved workload, with
  CPU, memory, navigation, and network metrics recorded.

Automation-test source exists, but no automation, compiler, dedicated-server,
multiplayer, profiling, or performance run is reported as completed by this
document. Acceptance remains blocked on those runs, live integration with the
raid's participant policy and map navigation data, content/encounter approvals,
and unapproved numeric-budget decisions. Compiler validation was not run for
this change.

## 11. Decisions requiring approval

1. Approve the guard's exact archetype, behavior scope, encounter profile, and
   acceptance tests within the already-approved one-guard limit.
2. The authoritative server deployment model and how AI actors enter/leave the
   raid lifecycle.
3. The Unreal implementation mechanism and module/plugin placement, after
   engine/toolchain validation.
4. Combat, movement, perception, and replication interface schemas and owners.
5. Map navigation/content validation and first archetype data format.
6. Target hardware, player/NPC workload, server tick and bandwidth budgets,
   measurement method, and overload behavior.
7. Client relevancy and presentation fields for NPC replication.
8. Telemetry schema, profiling instrumentation, and acceptance thresholds.
9. Later feature gates for hearing, squad/faction coordination, additional
   archetypes, bosses, drones, civilians, and world/event simulation.

Until approved, these choices remain proposals. No content count, scaling
claim, implementation authorization, or production-readiness conclusion is
implied.

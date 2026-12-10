# Medical Foundation

**Status:** Proposed subsystem contract; documentation only; not implemented  
**Owner:** Subsystem owner 13 — Medical  
**Scope:** Injury, treatment, recovery, and the Medical/Combat/Raid boundaries  
**First playable raid decision:** Defer medical and revival; use Combat's proposed immediate elimination  
**Repository basis:** [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [COMBAT_FOUNDATION.md](COMBAT_FOUNDATION.md), and [RAID_FOUNDATION_SPEC.md](RAID_FOUNDATION_SPEC.md)

This specification defines a player-readable direction for a future medical
system and the interfaces it would require. It does not approve health or
damage values, injury effects, medical items, treatment recipes, or recovery
timings. No gameplay implementation is authorized by this proposal.

## 1. Purpose and player experience

Medical should make surviving a dangerous encounter a meaningful, understandable
choice rather than impose a hidden penalty or turn recovery into routine
inventory chores. A player should be able to tell:

- whether they are injured and what the injury means in plain language;
- what immediate options are available and what each option can and cannot do;
- whether an action is in progress, interrupted, or complete;
- whether the injury or treatment result will persist after the raid; and
- whether they are still eligible to act, extract, or receive help.

The proposed longer-term loop is: recognize an injury, decide whether to treat
it now or accept a clearly explained limitation, then decide whether to
continue, seek safety, or extract. Choices should create tension without
requiring combat, concealing costs, or forcing a player into an opaque
punishment spiral after a bad run. Failure should remain legible and offer a
clear path back into play.

Medical does not promise that treatment undoes all consequences. Any lasting
effect, cost, risk, or recovery delay must be disclosed before commitment and
approved through the relevant content and balance processes. The initial
proposal favors explicit, bounded effects and clear resolution over hidden
stacking penalties.

## 2. First playable raid scope decision

**Proposal: defer Medical gameplay and revival from the first playable raid.**
The first slice has one player and one hostile guard. Combat currently proposes
that lethal damage immediately transitions a participant to `Eliminated`, with
no required downed or revival state. Raid Lifecycle consumes that authoritative
elimination and resolves the raid outcome.

For that slice:

- Do not add a downed, bleed, revive, treatment, injury, or recovery gameplay
  state.
- Do not add medical inventory items, UI, animations, or content.
- Combat remains the sole owner of damage, health mutation, and elimination.
- Medical is not a dependency for combat or extraction acceptance.
- The player receives the clear Combat/Raid terminal outcome; no medical action
  may delay or undo it.

This is a deliberate scope boundary, not a rejection of future medical gameplay.
Introducing downed/revive would change Combat terminal semantics, Raid
eligibility, extraction rules, multiplayer coordination, persistence, content,
and test scope. Revisit only when those owners approve a shared contract and
the first-raid acceptance criteria are explicitly revised. The Combat and Raid
foundation documents remain authoritative until then.

## 3. Ownership and state boundaries

| Owner | Owns | Does not own |
|---|---|---|
| Medical | Medical state model, treatment eligibility and validation, recovery transitions, player-readable medical reason/result | Damage calculation, health mutation, combat hit acceptance, raid outcome, item ownership |
| Combat Framework | Accepted damage, health mutation, lethal threshold policy, terminal `Eliminated` event | Treatment rules or revival |
| Raid Lifecycle | Participant raid state, extraction eligibility, terminal raid result and settlement request | Injury diagnosis or treatment |
| Inventory | Medical item definitions and item ownership/consumption transactions, if later approved | Medical effects or treatment eligibility |
| Persistence | Durable account/character state, schema evolution, settlement idempotency | Live raid authority or treatment decisions |
| UI/UX and presentation owners | Display of server-confirmed medical state and action feedback | Authoritative medical state |
| QA, Security, and Exploit Testing | Independent acceptance and abuse evidence | Silent modification of Medical rules |

During any future medical-enabled raid, the dedicated server is authoritative
for injury assignment, treatment acceptance, item consumption, recovery
progress, and medical state replication. Client requests express intent only.
Medical consumes validated Combat events; it does not infer injuries from
client presentation, apply damage, or write Combat-owned health. A medical
effect that would alter health or prevent a terminal state requires an explicit
Combat-owned interface and approval; it is not implied by this document.

Injury state, treatment action state, combat eligibility, and raid lifecycle
state are separate dimensions. A treatment interruption must not silently
change injury state; a terminal Combat/Raid outcome must supersede any
in-progress treatment. Medical cannot revive `Eliminated` or change `Extracted`,
`Abandoned`, or `Aborted` outcomes without a separately approved cross-owner
contract.

## 4. Player-facing injury and recovery concept

The proposed presentation uses a concise status summary and actionable detail,
not unexplained numeric penalties. For each server-confirmed injury, show:

1. **What happened:** a plain-language description tied to an approved injury
   definition, not an unverified hit marker.
2. **What it affects:** only approved, observable gameplay effects, described
   before the player needs to make a treatment decision.
3. **What can help:** the available, validated treatment route, its known
   commitment/cost, and any limits.
4. **What happens next:** current action or recovery state, including why it
   stopped or failed.
5. **What persists:** whether the condition is raid-only or durable, stated
   clearly before extraction or leaving the raid.

Injury definitions, effects, and remedies are intentionally not enumerated
here. They require the Medical, Combat, Inventory, Content, UI/UX, and
Persistence owners to agree on a versioned schema and player-facing language.
Do not invent health/damage values, severity thresholds, treatment items,
consumables, prices, or timing values from this concept.

Treatment should be a choice with clear feedback, not a mandatory sequence of
repeated clicks. Before committing, the player should see eligibility,
expected outcome, known costs, and interruption behavior. When an option is
unavailable, explain why and identify a viable next step where one exists.
Avoid random hidden complications, undisclosed resource loss, or stacking
effects that make a player unable to understand or recover from their state.

### User stories

- **Recognize:** As an injured player, I can identify the confirmed condition,
  understand its approved gameplay effect, and know whether it affects my
  immediate choices.
- **Choose:** As a player deciding whether to treat or extract, I can compare
  the disclosed outcome and cost before committing.
- **Resolve:** As a player treating an injury, I receive authoritative
  confirmation when the action completes, fails, or is interrupted.
- **Understand persistence:** As a player leaving a raid, I can see whether the
  condition is resolved, remains raid-local, or will carry forward.
- **Observe fairly:** As another participant, I see only the medical state and
  action feedback that the approved multiplayer privacy/visibility rules allow.
- **No revival assumption:** As an eliminated player, I am not led to believe
  that a medical action can restore raid eligibility unless a future approved
  revival contract explicitly says so.

## 5. Proposed state model

The following is a future concept, not a first-raid implementation requirement.
It models treatment and recovery separately from Combat and Raid state.

```mermaid
stateDiagram-v2
    [*] --> NoActiveInjury
    NoActiveInjury --> Injured: server accepts a qualifying Combat event
    Injured --> TreatmentPending: eligible request accepted
    TreatmentPending --> Treating: server commits treatment action
    TreatmentPending --> Injured: validation fails
    Treating --> Recovering: treatment succeeds
    Treating --> Injured: interrupted or fails
    Recovering --> Resolved: approved recovery condition met
    Resolved --> NoActiveInjury: state cleared by server
    Injured --> RaidTerminal: Combat/Raid terminal event
    TreatmentPending --> RaidTerminal: Combat/Raid terminal event
    Treating --> RaidTerminal: Combat/Raid terminal event
    Recovering --> RaidTerminal: Combat/Raid terminal event
    RaidTerminal --> [*]
```

`NoActiveInjury`, `Injured`, `TreatmentPending`, `Treating`, `Recovering`,
`Resolved`, and `RaidTerminal` are illustrative semantic labels only. The final
model may use different states. A state transition must be attributable to a
server event, have a defined owner, and produce a player-readable result.
Recovery completion must be deterministic under the approved server time and
reconnect policy. Medical states must not be used as alternate combat-health
states.

## 6. Logical data model

Proposed records are logical contracts, not approved implementation schemas.

| Record | Candidate contents | Authority |
|---|---|---|
| `InjuryState` | Stable injury instance and definition/version references; owning participant; source Combat event reference; current Medical state; server sequence/time; persistence classification | Medical |
| `TreatmentAttempt` | Unique request/action identity; participant; approved treatment definition reference; validation result; state transition; interruption/result reason; server sequence/time | Medical; Inventory confirms any item transaction |
| `RecoveryState` | Injury reference; approved recovery condition; progress/eligibility state; server checkpoint/version | Medical |
| `MedicalResult` | Immutable accepted/rejected/completed/interrupted result with idempotency identity and relevant state version | Medical |

Do not store client-supplied diagnosis, damage, health, completion time, or
final injury state as authoritative input. Keep records minimal: no medical
detail should be replicated or persisted unless needed for gameplay, support,
or an explicitly approved audit purpose. Event retention and privacy policy
remain decisions for Persistence, Security, and Telemetry owners.

## 7. Network and multiplayer model

The client may request an eligible treatment action, cancellation, or
inspection of its own permitted state. It may predict local presentation only;
the prediction is provisional until the server confirms the result. The server
validates identity, raid participation, current Medical and Combat state,
treatment definition/version, required Inventory transaction, action
uniqueness, and applicable rate/eligibility rules before committing.

Replicate only the approved presentation projection: player-readable condition
and action state, a result/rejection reason, and any approved visibility to
other participants. Do not expose private inventory, hidden Combat details,
internal recovery calculations, or another participant's condition beyond the
approved design. RPC reliability, relevance, update frequency, and bandwidth
budgets are **TBD** and belong in the networking contract.

For group play, treatment of another participant is not permitted by
implication. If later designed, it needs explicit target consent/eligibility,
range and interruption rules, party/non-party policy, item ownership
transaction, and server-side authorization. Simultaneous treatment requests
must resolve deterministically; the server must not consume resources twice or
allow two clients to claim the same injury transition.

## 8. Persistence and lifecycle

Live raid Medical state is owned by the raid server. Durable player/character
state, if approved, is owned by the Persistence boundary; Medical submits
versioned state changes or a result through an idempotent interface and does
not write account records directly.

Before any durable injury is introduced, owners must decide whether it:

- exists only during the current raid;
- carries into staging after a successful extraction;
- survives a killed, disconnected, or server-aborted raid; and
- is cleared by a defined, player-understood recovery path.

No default loss or persistence rule is invented here. The player must be told
the approved result before committing to extract or leave. Raid outcome and
loot settlement remain governed by RAID_FOUNDATION_SPEC; medical persistence
must not grant extracted loot, alter the raid result, or duplicate an account
transaction.

For retries and reconnects, use stable operation identities and server-owned
versions so that replaying a treatment or settlement cannot duplicate
consumption, recovery, or state mutation. On reconnect, reconcile the
authoritative raid session and latest committed Medical version before allowing
further treatment. If that state cannot be verified, fail safely and explain
the outcome rather than trusting a client cache.

## 9. Edge cases and abuse cases

### Edge cases

- A qualifying Combat event arrives after the participant has already reached
  a terminal state: ignore or reconcile it according to Combat's immutable
  transaction ordering; never reopen Medical state.
- Lethal damage or extraction finalization races a treatment completion:
  server sequence and the approved Combat/Raid precedence decide one outcome;
  no client clock breaks the tie.
- A treatment is interrupted by movement, damage, disconnect, raid stop, or
  another approved condition: return one explicit result and apply only the
  approved partial/rollback rule.
- Inventory confirms consumption but Medical does not receive the response:
  reconcile through the shared idempotency key; do not consume or apply twice.
- A stale, duplicate, malformed, unsupported-version, or out-of-order request
  arrives: reject or return the original result without partial mutation.
- Server restart or rollback occurs during recovery: restore only the latest
  committed server version; do not infer completion from client elapsed time.
- A player has multiple approved injury states: display them in an
  understandable, prioritized form; stacking/interaction rules require
  explicit design and tests.
- No eligible treatment is available: communicate the limitation and approved
  options; do not silently make the character unplayable.

### Abuse cases

- Client forges, clears, or changes an injury, treatment result, recovery
  completion, or persistence state: server rejects the claim.
- Client replays treatment or cancellation requests to duplicate effects or
  resource consumption: deduplicate by server operation identity and audit.
- Client fabricates Combat source events or supplies health/damage values:
  Medical accepts only authenticated server-originated Combat events.
- Client spoofs timing, movement, distance, target, or treatment definition:
  validate against server state and versioned approved content.
- Multiple clients race to treat one target or consume one resource: serialize
  the transition and resource transaction on the server.
- Reconnect, packet replay, or session substitution attempts to restore an old
  injury/recovery snapshot: bind state to authorized participant and raid
  identity, then reconcile the latest committed version.
- Tampered or rolled-back medical configuration changes effects or eligibility:
  validate versioned server configuration and preserve an audit trail.
- Telemetry spoofing hides failed or duplicate transactions: emit
  server-originated events and do not use client reports as settlement evidence.

## 10. Performance and balancing variables

No medical tick, latency, memory, replication, content, or balance budget is
approved. Once a medical-enabled scope is authorized, profile worst-case
concurrent injury and treatment state, treatment request bursts, reconnect
reconciliation, and durable result retries on the approved dedicated-server
hardware and network profiles. Report distributions and failure behavior; do
not use an unmeasured placeholder as an acceptance result.

Balancing/configuration variables requiring explicit owner approval include:

| Variable | Decision required |
|---|---|
| Injury definitions and player-facing descriptions | Which conditions exist and how players distinguish them |
| Functional effect and severity policy | Observable consequences, stacking rules, and limits |
| Treatment eligibility and interruption | When an action may start, complete, or be cancelled |
| Recovery condition and duration | Deterministic completion policy; no value is set here |
| Resource and economic cost | Approved Inventory/content references and transparent cost |
| Persistence classification | Raid-local versus durable state and each terminal outcome |
| Multiplayer permissions | Self-treatment, assisted treatment, visibility, and consent rules |
| Retry, timeout, and rate controls | Network, service, and abuse thresholds |
| Telemetry and retention | Event taxonomy, privacy, audit needs, and retention |

## 11. Acceptance tests

Documentation does not satisfy implementation acceptance. Before a
medical-enabled milestone is accepted, evidence must cover:

### Unit and integration

- Every approved injury/treatment transition has an allowed and rejected case;
  terminal Combat/Raid states cannot be reversed by Medical.
- Treatment validation, interruption, recovery, and duplicate operation
  behavior are deterministic and idempotent.
- Combat-originated injury events are distinguished from client claims.
- Inventory and Medical transactions reconcile correctly if either response
  is delayed, repeated, or unavailable.
- Persistence migration/version mismatch does not partially apply state.
- Player-facing messages match the authoritative reason for every result.

### Multiplayer and security

- Concurrent self/assisted treatment requests cannot duplicate effects or
  consumption.
- Packet loss, latency, reorder, duplicate delivery, disconnect, and reconnect
  preserve one authoritative outcome.
- Clients cannot forge injury, damage, health, action completion, target
  eligibility, or persistence.
- Unauthorized observers cannot inspect private medical or inventory state.
- Elimination/extraction/treatment same-tick races follow documented server
  ordering without duplicate raid results.

### First playable raid regression gate

- The one-player/one-guard raid has no medical gameplay dependency or medical
  item/content requirement.
- Accepted lethal Combat damage immediately produces the proposed terminal
  `Eliminated` state; no downed/revive/treatment transition delays it.
- Medical cannot mutate Combat health or revive an eliminated participant.
- Raid extraction and result settlement remain consistent with
  RAID_FOUNDATION_SPEC.

### Performance and observability

- The approved target workload records server CPU, memory, network traffic,
  state-transition latency, and retry/reconciliation behavior.
- Every accepted/rejected treatment and state transition has a
  server-originated traceable event with a stable operation identity.
- Alerts and retention meet approved privacy/security policy; telemetry does
  not reveal hidden state to clients.

## 12. Decisions required before medical implementation

1. Whether and when Medical enters a playable milestone; first-raid default is
   **defer**.
2. Whether the product wants injury effects, downed state, assisted treatment,
   or revival; each is a separate scope decision.
3. Combat event schema and any health-affecting treatment interface.
4. Injury taxonomy, readable effect descriptions, and stacking policy.
5. Inventory/content schema for any treatment resources.
6. Raid-only versus durable injury persistence and all terminal-outcome rules.
7. Multiplayer privacy, consent, and target eligibility.
8. Server/network budgets, telemetry, retention, and abuse thresholds.

Until these decisions are approved, Medical is a future-facing contract only.
For the first playable raid, follow Combat's immediate-elimination proposal and
the Raid Lifecycle terminal-state contract without medical or revival mechanics.

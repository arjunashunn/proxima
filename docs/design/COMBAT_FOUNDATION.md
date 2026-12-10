# Combat Foundation

**Status:** Proposed architecture contract; documentation only; not implemented  
**Scope:** One player versus one hostile guard for the first executable raid slice  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [002_SYSTEMS_DESIGN_BIBLE.md](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [NETWORK_FOUNDATION.md](../networking/NETWORK_FOUNDATION.md), [AI_SYSTEMS_FOUNDATION.md](../ai/AI_SYSTEMS_FOUNDATION.md), and [RAID_FOUNDATION_SPEC.md](RAID_FOUNDATION_SPEC.md)

This specification defines the minimum server-authoritative combat contract for a
single player and one hostile guard. It does not approve a weapon catalog,
weapon mechanics, AI tactics, armor or medical behavior, or numeric tuning.
The Weapons owner owns weapon state and firing policy; the Ballistics owner
owns simulation geometry; and the AI owner decides whether and whom a guard
attacks. This document owns only combat intent validation, hit acceptance,
damage application, elimination, combat events, and their authority boundaries.

## 1. Purpose and player experience

Combat must make a fight legible: the player can understand who is allowed to
act, when an action is committed, whether a hit resolved, and why a character
was eliminated. It must provide a fair contest with visible warning,
interruptible choices, and understandable consequences without requiring
combat to dominate the raid loop.

The one-player/one-guard encounter must support three basic responses:
observe and reposition, evade or break line of sight, and engage. The guard
must communicate intent before committing an attack, or communicate enough
state change for the player to recognize threat and react; exact warning
timing and presentation are **TBD**.

Counterplay comes from readable positioning, timing, cover, line of sight,
movement, and disengagement. It must not depend on player knowledge of hidden
AI targets or client-only hit outcomes.

## 2. Ownership and state model

The dedicated raid server is the only authority for attack acceptance, hit
resolution, damage application, health mutation, and elimination.

| Owner | Owns | Does not own |
|---|---|---|
| Combat Framework | Action eligibility, hit acceptance, damage transaction, health terminal state, elimination event | Weapon firing mechanics, AI target choice, armor/medical rules |
| Weapons | Weapon state, firing request validity supplied to combat, reload/cycle state and weapon API | Final hit/damage/elimination |
| Ballistics | Projectile or trace simulation and supplied hit candidates | Who may attack, whether damage applies, terminal state |
| Armor and Medical | Mitigation, protection and recovery rules; only when approved for the slice | Combat authority or AI decisions |
| AI Combat Behavior | Guard's target selection and attack requests | Hit results or damage amounts |
| Raid Lifecycle | Raid participation and terminal raid outcome | Direct combat mutation |

Clients may predict presentation and movement only where an approved network
contract permits. A client cannot create, confirm, or replay an authoritative
combat result.

### Combat states

```mermaid
stateDiagram-v2
    [*] --> Inactive
    Inactive --> Eligible: participant active and valid
    Eligible --> Committing: attack intent accepted
    Committing --> Resolving: server resolves one complete attack
    Resolving --> Eligible: no elimination
    Resolving --> Eliminated: lethal accepted damage
    Eligible --> Eliminated: accepted external lethal damage
    Eliminated --> [*]
```

The first slice may use only `Inactive`, `Eligible`, `Resolving`, and
`Eliminated`. Additional committed/downed/interrupt states require separate
approval. Exact state names, cooldowns, interruption rules, and commit windows
are **TBD**.

## 3. Authoritative attack contract

### Attack request

An attack request is untrusted intent containing at least:

- stable attacker, target or aim context, and server-owned action sequence;
- server or client observation time only as candidate evidence;
- the approved weapon/action identifier supplied by the Weapons owner;
- bounded payload size and protocol version.

Client payload fields, clocks, and hit claims are never authoritative.
The server rejects malformed, stale, duplicate, unauthorized, out-of-phase, or
rate-abusive requests before simulation.

### Server acceptance

The server must validate, in order:

1. The attacker and target have stable raid identities and the attacker
   controls the source actor.
2. The raid and attacker are active; the target is eligible as a combat
   participant.
3. Weapons has supplied an accepted weapon/action state.
4. Server-observed position, visibility, and applicable engagement rules pass.
5. The action has not already been committed under its server sequence key.
6. Ballistics or hit geometry, if used, supplies a bounded server-produced
   candidate set.

If any check fails, reject the attack and emit a server-originated result:
`Rejected` or a named reason. Rejection is not damage and does not imply a hit.

### Commit and resolution

Acceptance must create at most one server-owned combat transaction. The Combat
owner then requests or receives hit evidence, performs one resolution pass,
applies at most one attributable damage transaction per accepted hit, and
publishes the authoritative result. Duplicate/replayed requests return the
original result or a harmless duplicate state, never a second damage application.

Lag compensation, rewind history, hit confirmation window, and target snapshot
selection are **TBD**. If enabled, compensation is server-side and bounded;
clients never choose a historical target or modify collision data.

## 4. Authoritative hit contract

A hit is an accepted server combat result, not a client claim. It contains
stable transaction and action identifiers, attacker/target identities,
server result time/sequence, a server-resolved hit region or canonical hit
identifier if required, and a causal weapon/action reference.

The server must verify:

- the target is still eligible when the accepted action resolves;
- hit geometry corresponds to server-authoritative or approved rewind state;
- the candidate is within approved engagement and occlusion rules;
- the source action and target are in the same raid and valid at resolution;
- duplicate hit candidates are consolidated into one transaction.

A server-produced hit candidate is input to Combat. It does not grant damage
until Combat validates the action and target. Cosmetic impacts, aim feedback,
animations, and client hit markers are presentation and may be corrected.

Hit region and hitbox policy, coverage, penetration, head/body segmentation,
and max hit distance are **TBD**. No hitbox or geometry tuning is specified here.

## 5. Authoritative damage contract

Damage application is a server-owned, idempotent transaction:

```text
accepted attack
  -> accepted hit(s), consolidated
  -> approved weapon/action damage profile plus any separate mitigation inputs
  -> bounded final damage
  -> authoritative health mutation
  -> resulting health/terminal event
```

Weapons and Armor/Medical may supply data; Combat owns transaction and
ordering. Base damage, damage curves, armor interaction, resistances,
health maxima, and healing are **TBD** and must not be invented in this
document. If a mitigating owner is unavailable for the first slice, Combat
must use the explicitly approved no-mitigation policy rather than inferred
rules.

Damage events must be immutable after commit and contain source, target,
action reference, transaction identifier, server sequence/time, pre/post
health status or a privacy-approved status view, and elimination flag.
Floating-point, rounding, clamping, and overflow policies are
implementation choices requiring tests and fixed tuning approval.

Negative, malformed, stale, or over-cap damage inputs fail closed or are
clamped only under an approved rule. Combat must never accept a client-supplied
damage amount or client-supplied final health.

## 6. Elimination contract

The first-slice raid proposal requires a terminal `Eliminated` state and does
not require revival. Downed, revive, bleed, and medical terminal states remain
unapproved unless the raid and Medical owners publish separate contracts.

When accepted damage first makes a participant ineligible for life:

1. Combat atomically transitions the participant to `Eliminated`.
2. Combat publishes one immutable elimination event.
3. Raid Lifecycle consumes the event and applies the raid terminal rule.
4. Further damage attempts fail because the target is terminal.
5. Repeated delivery produces the same elimination identity and does not create
   a second raid result or damage transaction.

Elimination wins over a still-incomplete extraction. If extraction has already
completed and been committed before lethal damage, ordering follows the
Raid Lifecycle authority rule and must be represented with server sequence,
not wall-clock equality. Simultaneous server sequencing semantics are **TBD**
but must be deterministic.

Disconnect, despawn, server shutdown, and raid abort are lifecycle outcomes;
they are not inferred combat kills. A server crash must not create a duplicate
kill or allow a client to supply one.

## 7. Readability and counterplay

Before an attack becomes committed, the presentation and AI contracts should
provide enough server-backed warning for the player to react. Telegraphs,
range cues, line-of-sight feedback, hit confirmation, and elimination feedback
must correspond to server authority rather than cosmetic assumptions.

The encounter must provide at least:

- clear valid/invalid combat state and target eligibility;
- one or more legible defensive choices;
- correction that does not falsely claim an authoritative hit or elimination;
- an elimination result that is not ambiguous with disconnect or extraction;
- no leakage of hidden AI perception through hit markers or combat events.

Exact animations, sounds, VFX, range indicators, telegraphs, and hit feedback
are presentation tuning owned by the relevant presentation owners and are
**TBD**. Combat must expose semantic states and reasons without prescribing
specific content.

## 8. Edge cases

- First attack and repeated RPC arrive together: commit once, de-duplicate by
  server sequence/action identity.
- Stale or reordered action arrives after elimination: reject for terminal
  target or return the original immutable transaction.
- Attacker and target disconnect during resolution: server continues or aborts
  according to the raid disconnect rule; no client finalizes the combat
  transaction.
- Target crosses eligibility or line-of-sight boundaries during one tick:
  deterministic server ordering decides the transaction; document and test.
- Multiple hits resolve for one action: consolidate under explicit policy or
  separate events if the Weapons/Ballistics contract defines them.
- Invalid weapon/action or missing geometry data: reject safely and produce
  diagnostics, never fall back to client data.
- Invalid/unknown damage or armor/medical profile: fail closed for that
  transaction and emit validation telemetry.
- Elimination and raid extraction finalization occur in the same tick:
  server sequence and the approved Raid Lifecycle rule resolve the ordering.
- Server rollback or state restore: recover the latest committed combat
  transaction by idempotency key and do not replay damage.
- Unknown protocol/schema version: reject or quarantine; do not partially apply.
- Clock rollback or packet timestamps inconsistent with server time: ignore
  client time and use monotonic server sequence/time.

## 9. Abuse cases

- Client claims a hit, damage amount, hit region, or elimination: ignore.
- Client rewrites health or terminal state: authority is server-only.
- Client resends an attack repeatedly: de-duplicate and enforce bounded rate
  limits; repeated invalid attempts produce security telemetry.
- Client supplies forged target, source, weapon, or historical snapshot data:
  validate stable IDs and server actor state.
- Client presents non-owned weapons or mismatched action versions: reject.
- Exploitation of edge targets, geometry, reconnect, or out-of-range movement:
  server validates position and occlusion; corrections do not mutate combat state.
- Replay or rollback attempts: require unique server transaction/sequence identity
  and preserve committed outcomes.
- Telemetry/reporting spoofing hides server failures: record server-originated
  combat events and avoid trusting client diagnostics.
- Malicious AI or guard state changes: AI decisions remain server-private and
  combat independently validates them.
- Content/config tampering changes damage or eligibility: use validated,
  versioned server configuration and authorized rollout only.

Mitigations require server validation, idempotency, rate limits, authorization,
auditable events, replay tests, and Security/Exploit review. Thresholds and
responses are **TBD**.

## 10. Data and network model

The logical server-owned combat record includes stable raid, attacker and target
identifiers, action/weapon/action-version references, server sequence/time,
hit candidates or canonical hit result, damage transaction, health status,
terminal state, and elimination event identity.

Names and representations are proposals, not implementation types. Persistence
is out of scope unless a later raid result contract requires an audit record.
Do not replicate:

- hidden target or perception knowledge;
- client-computed damage or health;
- internal transaction histories or historical snapshots without an approved
  need;
- weapon tuning, mitigation tables, or private AI state.

Replicate only presentation-relevant and authorized state: coarse action
state/telegraph, attack outcome or impact feedback, public health/status,
elimination state, and server corrections. RPC reliability, property
replication, event audience, update rate, and bandwidth are **TBD**.

## 11. Test gates

Feature completion requires unit, integration, multiplayer, performance,
security, telemetry, profiling, and regression evidence per
[011_FEATURE_PROTOCOLS.md](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md).
No gate is met by documentation alone.

### Unit tests

- Attack acceptance/rejection and eligibility transitions.
- One transaction per action and hit/damage de-duplication.
- Damage bounds, health mutation, and elimination ordering.
- Stale, malformed, replayed, unknown-schema, and terminal-target requests.
- Deterministic same-tick elimination/extraction ordering.

### Integration tests

- Player or guard attack request through Weapons and Ballistics to Combat.
- Combat elimination to Raid Lifecycle terminal outcome.
- Invalid armor/medical or weapon profile handling.
- Disconnect, reconnect, server restore, and result idempotency.
- AI attack request accepted or rejected by Combat without AI applying damage.

### Multiplayer tests

- Player and guard authority under packet loss, reorder, jitter, and duplicate
  RPC delivery.
- Separate observer views receive only authorized combat feedback.
- Lag scenarios compare behavior against the approved compensation policy.
- Repeated hit and elimination delivery cannot duplicate damage or raid results.
- One player and one guard cannot permit client-side authority or hidden target
  disclosure.

### Security/abuse tests

- Spoofed hit/damage/health/elimination payloads.
- Forged weapon/action, target, sequence, and historical state.
- Repeated valid/invalid requests and rate-limit bypass attempts.
- Reconnect/session mismatch and replayed prior transactions.
- Tampered combat content/configuration and unauthorized rollback.
- Telemetry spoofing and audit gaps.

### Telemetry and observability

Record server-originated attack accepted/rejected, hit accepted/rejected,
damage applied, elimination, target terminal state, duplicate/replay,
invalid profile, and compensation/geometry failure events. Metrics must include
counts, reasons, server sequence/time, transaction IDs, and p50/p95/p99 latency
where meaningful. Event retention, sampling, privacy, and alert thresholds are
**TBD**. Diagnostic output must not reveal hidden AI state or player secrets.

## 12. Performance gates

No numeric combat, tick, latency, bandwidth, or hardware budget is approved.
All values below are **TBD**:

- server tick p50/p95/p99 and overrun budget;
- one-attack and complete hit/damage/elimination processing budget;
- action, hit, impact, health and elimination replication budget;
- accepted/rejected attack and hit throughput;
- memory retained for action, hit and elimination transaction de-duplication;
- rewind/history memory and CPU cost, if lag compensation is approved;
- packet loss/jitter behavior and correction frequency;
- test timeout and regression thresholds.

Before acceptance, record engine revision, dedicated-server build/configuration,
server hardware, client hardware, RTT/jitter/loss profile, player/guard counts,
map/geometry version, workload duration, and build ID. Run at minimum steady
combat, attack burst, simultaneous elimination/extraction, disconnect, and
reconnect scenarios. Report distributions and regressions, not averages alone.

Lag compensation, rewind window, hit validation policy, tick budget, target
hardware, network region and all balancing values remain **TBD**.

## 13. Decisions requiring approval

1. Downed versus immediate elimination for the first playable slice.
2. Weapons and Ballistics interface schemas and server action/geometry evidence.
3. Hit regions, geometry, range, occlusion and lag-compensation policy.
4. Damage formula and any Armor/Medical inputs.
5. Commit, interruption, cooldown and attack-state timing.
6. Same-tick elimination/extraction precedence and duplicate replay identity.
7. Replicated combat state fields, reliability, relevancy and correction policy.
8. Combat test workload, target hardware, numeric latency and performance gates.
9. Telemetry schema, sampling, retention and security thresholds.

Until these decisions are approved, this document is a foundation contract,
not evidence of implementation or production readiness.

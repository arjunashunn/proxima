# Ballistics Foundation

**Status:** Proposed first-raid contract; documentation only, not implemented or approved  
**Scope:** Server geometric/projectile evidence for player and first hostile guard
weapon fire.

**Repository basis:**
[Swarm master prompt](../../.github/SWARM_MASTER_PROMPT.md),
[Systems Design Bible](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md),
[Swarm baseline](../architecture/SWARM_BASELINE.md),
[Weapons foundation](WEAPONS_FOUNDATION.md), and
[Combat foundation](COMBAT_FOUNDATION.md).

Ballistics is responsible for producing bounded, server-owned geometric evidence.
Combat remains solely responsible for accepting or rejecting a hit and applying
damage or elimination. Weapons remains solely responsible for weapon state,
ammunition consumption, firing eligibility, reload state, effective
configuration, and accepted-shot creation.

This document does not select a real weapon, prescribe a distinctive projectile
model, approve numeric tuning, or authorize implementation.

## 1. Purpose and player experience

Ballistics should answer a small question consistently: **where can this accepted
shot reasonably have traveled in server-owned simulation?** Its answer must be
readable to players and robust to network latency.

The first raid should make one of these experiences:

- a clear line of fire is understandable;
- obstruction and cover explain a miss or non-hit;
- the shot can be compared fairly to visible target motion;
- an observer's impact presentation matches the server result;
- combat does not hide hidden AI knowledge in hit feedback.

Counterplay comes from position, cover, timing, line of sight, and disengagement.
It must not require knowledge of private snapshots or client-only rewind state.
No particular trace or projectile technology should be presented as visually
unique or superior.

## 2. Authority boundary

The dedicated server owns all geometrically meaningful data and all ballistic
resolution.

| Owner | Owns | Does not own |
|---|---|---|
| Weapons | Accepted-shot identity, weapon instance, loaded-round consumption, cadence, aim intent, effective configuration | Final hit selection, damage, health or elimination |
| Ballistics | Server origin and direction evidence, trace or projectile simulation, sweep/candidate generation, occlusion and hit-candidate record | Attack eligibility, hit acceptance, damage, terminal state |
| Combat | Attack and target eligibility, candidate selection, hit acceptance, damage transaction, elimination | Projectile integration, ammunition, reload or weapon state |
| Movement | Server actor pose and movement state; supplies approved collision poses | Ballistic simulation or combat damage |
| Networking | Transport, lag measurements, delivery, relevancy | Hit authority or historical target selection |
| Armor/Medical | Later mitigation or treatment rules, if approved | Geometry and weapon state |

No client origin, direction, surface, target, penetration value, historical
snapshot, or hitbox result is authoritative. A client can predict presentation
but cannot create a hit candidate or damage event. Presentation effects are
never evidence of successful combat.

## 3. Accepted-shot handoff

Weapons publishes an immutable `AcceptedShot` only after it validates the
request and consumes one loaded round exactly once:

- stable raid, attacker, weapon instance and weapon-definition references;
- a server-generated shot identifier and server sequence/time;
- the server-observed origin context and bounded validated aim;
- selected firing mode and effective configuration version;
- no client-supplied hit, target, damage or damage region.

Ballistics receives the accepted shot and returns one bounded result to Combat.
The accepted-shot record is an action handoff, not a hit or damage record.
Its result is immutable for the transaction. Duplicate resolution can retrieve
the original result but must not create another candidate or damage application.

The exact payload, RPC/API names, Unreal types, and serialization are **TBD**
with Weapons, Combat, Networking and Engine owners.

## 4. Evidence model

Ballistics produces `ShotEvidence` containing:

- accepted-shot and server transaction identifiers;
- the server resolution time and sequence;
- origin and direction source identifiers;
- the selected snapshot policy and bounded snapshot time, if used;
- canonical hit candidates or an explicit miss;
- blocking occluders and boundary reasons;
- configuration/version identifiers used by geometry;
- deterministic failure or rejection reason.

A candidate identifies the server target/part, collision surface, geometric
impact point, and resolution context. It is not a damage claim.

Candidate ordering must be deterministic. Ballistics must not merge unrelated
actors or infer an actor from a cosmetic surface. Combat decides whether a
candidate is eligible and whether damage can apply.

## 5. Trace versus projectile decision

The first raid does not require one default answer for every weapon. Owners must
choose by weapon behavior and test criteria, not by visual convention.

| Decision | Prefer trace | Prefer projectile | Do not decide by |
|---|---|---|---|
| Speed relative to server tick | Fast, short, constrained engagement | Slower, observable flight and travel time | Named real-world analogies |
| Required counterplay | Immediate line-of-sight reads, cover | Space, timing, lead and movement prediction | Video or animation style |
| Server cost | Lower cost for direct sweep | Higher cost for active state/continuous stepping | Engine convenience alone |
| Path complexity | Straight bounded segment; optional simple rules | Curved or moving path; future boundary objects | Unapproved signature behavior |
| Network policy | Shot snapshot plus server result | Stable projectile identity and server step authority | Client-owned projectiles |
| Guard viability | Single guard needs only readable, bounded response | Multiple projectiles would require bounded lifecycle and test evidence | AI guesswork |

### Recommended first-raid decision gate

1. Define the approved engagement distance, range, movement, and hit-feedback
   requirements.
2. Define the first-slice weapon choices and whether travel time is needed for
   clear counterplay.
3. For fast, short-range or abstract engagements, select a server sweep/trace
   unless a future mode requires travel.
4. Select a projectile only when visible travel time or path behavior creates
   a meaningful player decision and its cost is justified.
5. If selected projectile behavior is not independently needed, use trace;
   do not add an extra simulation system for presentation only.
6. Document the exact selected policy and numeric values before implementation.
   Ballistics must not silently switch policies per packet or client.

The trace/projectile split is a design decision, not an API split. Exact engine
APIs, collision components, query shapes, subdivisions, and sweep semantics are
**TBD**. The system must retain trace/projectile choice by approved
weapon/configuration version.

## 6. First-raid trace policy

If trace is selected:

- use a server-owned origin, direction and bounded length;
- use a deterministic sweep against approved server geometry;
- reject or stop at the first deterministic blocking class per approved rule;
- report the canonical blocking surface and all relevant candidate state needed
  by Combat;
- avoid client-only refinements or mesh details that are not in server evidence;
- bound search depth and result count.

Numeric ray length, collision channels, sweep shape, subdivisions, body
segmentation, and range checks are **TBD**.

The trace may use a server actor snapshot only through an explicitly approved
lag-compensation policy. It must not use an arbitrary client rewind version.

## 7. First-raid projectile policy

If projectile is selected:

- Weapons creates the server projectile identity only after a shot is accepted;
- Ballistics owns position, velocity/intent, lifetime, collision and terminal
  outcome;
- the server advances it under the authoritative tick;
- collision produces evidence for Combat, never direct damage;
- duplicate, stale or out-of-life updates cannot duplicate the projectile;
- terminal impact, world exit or timeout ends it once.

Client-side projectile presentation may lead or trail the server but must
reconcile to the server result. It must not generate a hit candidate or ignore
server retirement.

Numeric launch state, integration, drag/gravity or other path terms, maximum
speed/lifetime/count and interpolation are **TBD**. No curve or physical
behavior is approved until it passes readability and fairness tests.

## 8. Lag compensation decision

Lag compensation is not mandatory for the first raid. It is a latency tradeoff
that must be explicit and bounded.

### Decision gate

Choose one approved policy:

1. **No rewind:** resolve against the authoritative current server snapshot.
   This is simplest and favors the defender, but visible target motion may cause
   misses for high-latency players.
2. **Limited rewind:** resolve against bounded server-maintained movement
   history, selected only by server sequence and RTT policy.
3. **Hybrid:** use current geometry for current obstruction and a bounded
   target snapshot for the received attack, with a separate policy for
   re-validation.

The policy must not be silently switched by client settings. If enabled,
Ballistics requests or receives an approved server snapshot; it never accepts a
client-selected target, timestamp or pose.

### Compensation bounds

Before approval, define:

- maximum rewind age and minimum/safe age;
- whether compensation uses attacker-only, target-only or world geometry;
- whether moving, crouching or other movement states can be rewound;
- how server RTT/Jitter and packet timestamp differ from monotonic server time;
- what happens to cover established after the rewind point;
- maximum defended target movement and how teleport/validity corrections apply;
- deterministic behavior for reconnect, spawn, elimination and extraction;
- revalidation before Combat commits damage;
- retention limits for server history and memory.

Values are **TBD**. Client clock, ping string, or display location cannot extend
the bound or choose the snapshot.

## 9. Fairness and counterplay rules

The implementation must support a defender who can read:

- a visible firing commitment and a clear server-backed warning where one exists;
- line of sight and cover state;
- whether a candidate was occluded or outside bounds;
- hit/miss presentation that does not falsely imply damage;
- the guard's real attack state rather than a hidden or guessed target.

Where compensation creates a rewind hit, the outcome must be plausible against
the observer's view of the world and must be consistent enough to replay and
explain. Unbounded favors or invisible rewinds are not acceptable.

Ballistics should expose a semantic reason for misses, for example:
`NoCandidate`, `Occluded`, `OutOfBounds`, `StaleAction`, or a later
owner-approved reason set. Exact names are **TBD**. Presentation copy and icons
are presentation-owned and must not reveal hidden AI or private snapshots.

## 10. Resolution pipeline

```text
Weapons validates request
  -> one loaded round consumed
  -> unique AcceptedShot emitted

Ballistics validates shot/configuration
  -> server chooses trace or projectile policy
  -> server obtains only approved snapshot/evidence
  -> geometry candidates are generated, bounded and ordered
  -> ShotEvidence or a miss is returned

Combat validates eligible action and target
  -> consolidates candidates
  -> applies damage only under its transaction rules
  -> emits immutable combat result
```

If any step fails or evidence is incomplete, Ballistics fails closed and reports
the reason. It must not silently fall back to a client hit or invent a target.

## 11. Data and API contract

### Logical records

| Record | Authority and minimum fields |
|---|---|
| Accepted shot | Weapons-owned shot ID, raid/actor/weapon references, server sequence/time, bounded origin/aim, effective configuration |
| Shot evidence | Ballistics-owned shot ID/transaction, resolution sequence/time, policy/snapshot, ordered candidates or explicit miss, block/failure reason |
| Geometry candidate | Target/part, impact point/surface, server candidate order, snapshot context and canonical collision class |
| Projectile state | Server projectile ID, accepted shot, server position/velocity/intent, start/end time, lifecycle state |
| Snapshot record | Server movement/pose ID, monotonic server time, approved bounded history and validity metadata |

Names and representations are proposals only. Exact engine APIs and serialized
fields are **TBD**.

### Conceptual operations

| Operation | Contract |
|---|---|
| `ResolveAcceptedShot` | Validates a Weapons accepted shot, applies the approved trace/projectile policy and returns bounded evidence once |
| `QuerySnapshot` | Returns server-approved geometry history for an approved compensation window; rejects forged or out-of-bound requests |
| `UpdateProjectile` | Advances or terminally resolves only the server-owned projectile identity on an authoritative tick |
| `GetShotEvidence` | Retrieves the original immutable evidence for a transaction or duplicate result; no re-computation |
| `RejectShotGeometry` | Produces server-originated validation reason without candidate or hit grant |

No operation may accept client hit claims or return damage authority.

## 12. Network and presentation

The dedicated server owns origins, direction, rewind history, traces,
projectiles, collision evidence and retirement. The client may present local
effects only after approved intent; server evidence can reconcile or suppress
that effect.

Replicate only presentation-relevant, privacy-approved state:

- accepted shot/impact events needed for effects;
- server projectile state or coarse trajectories only if the projectile model
  is approved;
- final Combat result for damage/elimination feedback;
- miss/obstruction presentation that does not reveal hidden geometry internals.

Do not replicate private rewind history, hidden pose snapshots, internal
candidates or target/part knowledge to unauthorized observers. RPC reliability,
relevancy, projectile tick rate, correction policy and audience are **TBD**.

Network packet loss must not create an additional shot. Loss of presentation
is repaired by a server snapshot or immutable shot/evidence reference.

## 13. Lifecycle and raid state

Ballistics has no account-persistent state. It may retain bounded server
raid-local evidence, rewind history and projectile state only for the active
raid.

At elimination or raid terminal state, Ballistics aborts or retires the
in-flight evidence associated with the terminal action. It must not emit new
candidates after Combat or Raid has finalized the relevant state. Raid sequence
determines same-tick ordering. Reconnect restores only state allowed by the
Raid/Networking snapshot contract.

Pending evidence and projectile records require a retention limit and idempotent
settlement. Server rollback cannot replay a candidate or damage twice; Combat
owns transaction replay identity.

## 14. Edge cases

- Duplicate, stale or reordered accepted-shot resolution: return the original
  evidence or harmless duplicate state, never a second candidate.
- A target or actor despawns during resolution: use deterministic server
  eligibility/sequence and return no unapproved candidate.
- Cover appears or disappears in the resolution window: snapshot policy and
  server sequence decide candidate validity; clients do not choose the winner.
- Multiple overlapping candidates: order candidates deterministically and let
  Combat apply the approved consolidation rule.
- Projectile/trace crosses elimination or extraction boundary: Raid and Combat
  order the terminal state; Ballistics performs no terminal mutation.
- Unknown geometry or collision component: reject or quarantine evidence and
  report diagnostics; no fallback hit is permitted.
- Packet timestamp or clock conflict: ignore client time and use monotonic server
  sequence/time.
- Rewind history unavailable or too old: fall back only to an explicitly
  approved policy, never to client geometry.
- Server restore: preserve immutable evidence IDs and avoid re-running resolution
  that could duplicate a hit.
- A presentation impact arrives without evidence: ignore it as hit proof.

## 15. Abuse resistance

- Reject forged origin, direction, surface, target, snapshot, or projectile
  records.
- Reject client-provided hit candidates and damage regions.
- Bound rewind age, ray/sweep length, candidate count, active projectile count
  and processing time.
- De-duplicate resolution and projectile update by server identity.
- Apply rate limits outside geometry data to avoid accepting abusive shot
  floods; thresholds are **TBD**.
- Validate geometry and configuration versions; fail closed on mismatch.
- Record server-originated ballistic rejection and resolution evidence for
  Security/QA review without exposing private snapshot or AI state.
- Never allow an observer, reconnecting client or corrupted packet to approve
  a historical target.

## 16. Performance and profiling

No engine, tick, CPU, memory, bandwidth or hardware target is approved. All
values are **TBD**. Before acceptance, measure:

- accepted-shot-to-evidence latency: p50/p95/p99;
- server trace sweep or projectile update cost;
- rewind snapshot lookup and rebuild cost;
- candidates produced and blocking checks performed;
- active projectile and evidence-memory retention;
- evidence and impact-event bandwidth;
- packet-loss, reorder, jitter and correction frequency;
- overrun, timeout and fail-close frequency;
- guard and player workload under simultaneous actions;
- cache behavior for repeated geometry/configuration versions.

Report engine revision, dedicated-server build/configuration, hardware,
map/geometry version, client workload, RTT/jitter/loss profile, player/guard
counts and build ID. Do not report averages alone.

Useful profiles include steady firing, simultaneous fire, fast target movement,
line-of-sight transitions, cover corners, high candidate counts, reconnect,
server rollback and projectile maximums. Do not degrade authoritative
validation to meet a budget; if budgets conflict, reduce events or approved
workload and obtain owner review.

## 17. Test and acceptance gates

### Unit tests

- trace origin/direction/range validation and first-block behavior;
- candidate ordering, de-duplication and miss reasons;
- trace and projectile mode selection by version;
- projectile single-creation and terminal once semantics;
- rewind age bounds, invalid timestamps and snapshot fallback;
- malformed, stale, unknown-version and out-of-bounds accepted shots;
- geometry/configuration failure fails closed.

### Integration tests

- Weapons accepted shot through Ballistics evidence to Combat hit resolution;
- Combat rejects a candidate and applies no damage;
- Combat accepts and attributes exactly one damage transaction;
- guard uses the same server path as a player;
- projectile or trace crosses elimination/extraction ordering;
- server restore or repeated delivery does not resolve twice.

### Multiplayer tests

- packet loss, reorder and duplicate accepted-shot delivery;
- low/high latency and jitter under the chosen compensation policy;
- fast target motion and line-of-sight/corner cases;
- no client hit claim or snapshot selection is trusted;
- observers receive no private rewind or hidden candidates;
- reconnect and replay cannot create damage or projectile evidence.

### Fairness/playtest criteria

- a visible cover choice or movement choice has clear, reproducible effect;
- hit/miss feedback is consistent enough to understand;
- lag compensation has a documented bound and is not invisible/unbounded;
- no configuration has an uncontested automatic geometric advantage;
- guard telegraphs remain readable and do not rely on private player knowledge;
- a player can choose cover, disengage or avoid fire as a viable outcome.

### Performance acceptance

Before implementation, owner review must approve:

- trace versus projectile per approved weapon/configuration;
- lag-compensation policy and rewind bounds;
- hitbox/geometry source and canonical candidate policy;
- engine API and snapshot API boundaries;
- collision channels, range and occlusion policy;
- numeric projectile/trace values and first-raid performance budgets;
- test rig, workload, hardware and evidence format.

No gate is met by documentation alone. Numeric models and engine APIs remain
**TBD** until design, implementation, test and owner review is complete.

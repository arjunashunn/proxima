# Weapons Foundation

**Status:** Proposed first-raid contract; an owner-only weapon status presentation is implemented in `AProximaRaidHUD` (see [combat weapon status presentation](../qa/COMBAT_WEAPON_STATUS_PRESENTATION.md)); the remaining proposals are not approved or represented as complete.
**Scope:** A small, server-authoritative weapon interaction for players and the first hostile guard  
**Basis:** [Swarm master prompt](../../.github/SWARM_MASTER_PROMPT.md),
[Systems Design Bible](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md),
[Swarm baseline](../architecture/SWARM_BASELINE.md),
[Raid foundation](RAID_FOUNDATION_SPEC.md),
[Network foundation](../networking/NETWORK_FOUNDATION.md), and
[AI foundation](../ai/AI_SYSTEMS_FOUNDATION.md). A combat foundation was not
present when this proposal was written; Combat and Ballistics must review the
interfaces below before implementation.

## 1. Purpose and player experience

Give a player a comprehensible choice of how to approach a guard, including
choosing not to fire. Shooting should communicate commitment and consequences:
the player can read readiness, ammunition, reload progress, and confirmed
results without needing to infer damage from animation. The guard must have a
legible opportunity to react and must not gain knowledge of a hidden player
without a valid server-side perception stimulus. Avoiding or repositioning
around the guard remains viable; firing is not required for extraction.

The baseline and AI foundation align on one hostile guard archetype for the
first playable raid. Weapon use does not authorize guard perception through sound:
hearing is a later capability unless AI explicitly approves it. Guard warnings,
reaction behavior, and perception are AI-owned, not weapon guarantees.

**Proposed minimal choice:** offer a small, approved set of weapon configurations
that trade controllability and engagement reach against handling or ammunition
availability. Their actual number, profiles, availability, and whether choice
is made before the raid are **TBD**. Each option must be viable for the guard
encounter, with its tradeoffs communicated before commitment; none should be
the mandatory or objectively superior answer. This is a choice requirement, not
a catalog, a specific weapon design, or a borrowed signature weapon. Initial
content may be original and generic. Product and Content/Balance must approve
the options and fairness evidence.

**Out of scope:** a catalog, named weapon, full gunsmith, in-raid attachment
editing, armor/medical rules, detailed projectile physics, progression,
economy, loot generation, or a new AI behavior system. No code, assets, numeric
balance, or implementation authorization is implied.

### User stories

1. As a player, I can select from approved alternatives, understand their
   meaningful tradeoffs, and still choose to evade the guard.
2. As a player, I can see whether my equipped weapon is ready, empty, or
   reloading and receive a clear correction if predicted feedback was rejected.
3. As a player, I can reload when permitted without losing or duplicating
   ammunition and know when the reload actually completes.
4. As a player encountering the guard, I can read a warning and make a
   reasonable decision; neither my weapon nor the guard's grants a hidden
   target or automatic hit.
5. As an observer, I see only authorized, relevant action presentation;
   a muzzle effect or sound is not proof of damage.

## 2. Ownership and boundaries

| Owner | Contract |
|---|---|
| Weapons (#09) | Server weapon instance state, equip readiness, firing-mode and cadence checks, reload transitions, accepted-shot emission, and weapon-facing APIs. |
| Combat (#07) | Hit adjudication, damage, health and elimination outcomes; defines the accepted-shot integration and result contract. Weapons never assigns damage or declares a hit. |
| Ballistics (#08) | Server trace/projectile simulation and ballistic tuning under the Combat/Ballistics contract; Weapons does not choose the hit algorithm. |
| Weapon Attachments (#10) | Compatibility and stat modification rules; provides validated effective configuration to Weapons. No in-raid editing is required for this slice. |
| Content Definitions and Balance (#44) | Versioned definitions, valid ranges, weapon/attachment tuning and balance validation; data is not authority over a runtime action. |
| Inventory (#11) | Item identity, possession, equipment ownership and reserve-ammunition transactions; Weapons cannot mint or directly mutate inventory. |
| AI (#16/#17) | Guard perception, warning, decision and action intent. Guard uses the same server weapon validation and downstream combat path as a player. |
| Networking (#30), Raid (#15) | Transport, relevancy, prediction policy and raid/player lifecycle respectively. Weapons consumes their authoritative state; neither transport nor effects imply success. |

APIs below are conceptual proposals, not approved Unreal classes, RPC names,
serialized schemas, or cross-owner changes. Exact payloads and transaction
semantics require the named owners' review.

## 3. Weapon state and transitions

The server owns one coherent state per weapon instance. Equipment eligibility
is an orthogonal owner/lifecycle condition, not a second ammunition store.

```mermaid
stateDiagram-v2
    [*] --> Unequipped
    Unequipped --> Ready: valid equip and weapon usable
    Ready --> Ready: accepted shot; update ammo and next eligible time
    Ready --> Reloading: valid reload and ammo reservation
    Reloading --> Ready: completion commits transfer
    Reloading --> Ready: cancelled; release reservation
    Ready --> Unequipped: unequip or owner unavailable
    Reloading --> Unequipped: interruption cancels and releases reservation
    Unequipped --> Disabled: item removed or raid terminal
    Ready --> Disabled: item removed or raid terminal
    Reloading --> Disabled: terminal; cancel and release reservation
    Disabled --> [*]
```

`Ready` means an equipped weapon can accept requests subject to cadence,
ammunition, owner and raid validation; it does not mean ammunition is
available. Empty is an ammo condition, not a separate source of state.
`Disabled` is terminal for that raid instance. The authoritative clock drives
reload completion and cadence. State transitions and accepted shots are ordered
by server sequence; input arriving after a terminal transition cannot act.

**First-slice proposal:** a discrete trigger request produces at most one
accepted shot; a released/repressed trigger sends a new request. Starting
automatic or burst modes is out of the initial contract until their stop,
packet-loss, cadence and reconciliation semantics are approved. Mode identifiers
and additional modes are **TBD**. No separate chamber, detachable-magazine
identity, malfunction, or partial-reload mechanic is assumed. The weapon's
loaded count is bounded by the validated capacity; reserve ammunition is held
by Inventory.

### Reload semantics

- Start only while equipped, eligible, not already reloading, loaded count is
  below capacity, and compatible reserve is available. The Inventory owner
  atomically reserves an allowed quantity for this reload, preventing a
  concurrent transfer or another reload from spending it.
- The server sets a reload operation ID and completion time. At completion,
  revalidate the weapon, owner and reservation; Inventory atomically commits
  the reserved transfer to the weapon's loaded count. If the atomic boundary
  cannot be provided, the Inventory/Weapons owners must approve an equivalent
  no-duplication protocol before implementation.
- Firing while reloading is rejected; it does not implicitly cancel the
  reload. A valid cancel, unequip, elimination, extraction/raid terminal,
  removal or shutdown before commit cancels the operation and releases the
  reservation. Completion and interruption race in authoritative sequence
  order: a completed transfer remains committed; an earlier interruption
  prevents it. Repeated start, cancel, completion, or release is harmless.
- A disconnect must not leave a trigger held. In-flight reload handling on
  disconnect is **TBD** with Raid/Networking/Inventory; reconnect restores the
  server snapshot, not a client timer. On crash, recovery and durable inventory
  treatment are **TBD** with Persistence; no fabricated ammunition or success
  is permitted.

## 4. Data and API contract

### Logical records

| Record | Authority and minimum proposed fields |
|---|---|
| Weapon definition | Content-owned versioned definition ID, allowed firing modes, loaded capacity, reload/cadence and handling parameters, compatible ammo and attachment constraints. All values and ranges **TBD**. |
| Weapon instance | Server instance ID, definition/version, inventory owner reference, equip/operation state, loaded count, selected mode, effective configuration version, next eligible server time and state sequence. |
| Reload operation | Server operation ID, instance, reserved ammo reference/quantity, start and completion server times, state and sequence. |
| Attachment configuration | Attachment owner validates instance IDs/slots, compatibility and derived stat inputs; version/pin the resulting effective configuration for the operation. Exact schema and permitted slots **TBD**. |
| Accepted shot | Server-generated unique shot ID, raid/actor/weapon instance references, accepted server sequence/time, validated aim/origin inputs, mode and effective configuration version. Ballistics/Combat approve all fields and interpretation. |

No client-provided damage, hit target, item count, effective stat, weapon owner,
or timer is authoritative. Accepted-shot data is an action handoff, not a
damage record. A downstream rejection or miss does not refund an accepted
round; retries must use the same shot ID and must not create another shot or
damage application.

### Proposed commands and results

| Logical operation | Validation / result |
|---|---|
| `Equip(instance)` / `Unequip(instance)` | Inventory confirms possession and allowed slot; server checks owner and raid state. Return authoritative state/sequence or rejection. Unequip interrupts reload before ownership changes. |
| `SetMode(instance, mode)` | Only a mode allowed by validated definition and current state may be selected; otherwise reject without mutation. First slice proposes only the discrete mode above. |
| `RequestShot(instance, inputSequence, boundedAim)` | Authenticate actor via connection or server AI identity; check raid/life/equipment, valid configuration, mode, cadence, ammo, aim bounds and request ordering. On acceptance consume one loaded round exactly once and emit one uniquely identified accepted shot to Combat/Ballistics; otherwise return a reason and unchanged authoritative state. |
| `StartReload(instance, inputSequence)` / `CancelReload(instance, operationId)` | Validate and execute the reservation/commit or cancellation rules above. Return operation and authoritative state; duplicate/stale requests cannot restart or commit twice. |
| `GetWeaponView(instance)` | Return only the recipient's authorized snapshot: state, sequence, loaded/reserve view, mode and reload timing as appropriate. Inventory owns reserve values. |
| `ValidateConfiguration(instance, attachmentSet)` | Attachment owner validates slot/compatibility and returns an effective versioned configuration or explicit failure. Weapons consumes it; it does not implement attachment rules. Pre-raid configuration only is proposed; runtime mutation is excluded until separately reviewed. |

Exact aim validation, origin, obstruction checks, rate limits, lag compensation,
ordering/replay windows, delivery reliability and the Combat/Ballistics
handoff are **TBD** with their owners. No client hit claim is trusted. Invalid
definition, attachment, mode or missing dependency fails closed; no fallback
weapon or inferred stat is silently substituted.

## 5. Network and presentation

The dedicated server authorizes player and guard actions and owns ammo,
cadence, reload state and shot identity. Client messages express bounded intent;
connection ownership, membership, lifecycle, state, sequence, references and
payload sizes are checked server-side. Duplicate, stale, forged or rate-excess
requests cannot cause extra mutations; thresholds are **TBD**. AI issues
server-side intent, not a fabricated client request or damage result.

The owning client may predict reversible firing/reload animation, recoil or
audio for responsiveness, but must reconcile to authoritative state and
acknowledgment/rejection without showing predicted damage as confirmed.
Replicate owner-only ammunition, mode, reload state and sequence as needed.
The current HUD presents the local owner's replicated weapon state and
server-returned action result only; it does not predict a hit or infer damage.
Other relevant clients receive only approved visible equipment and coarse
action/cosmetic events; they do not receive private ammo, inventory,
perception or hidden target information. Event relevance, ordering, reliability
and loss recovery are **TBD** with Networking. Presentation events cannot
grant hits or damage. Combat owns confirmed hit/elimination feedback and its
audience; audio/visual accessibility and localization are reviewed by their
owners. A server snapshot repairs stale local display after packet loss or
authorized reconnect.

## 6. Persistence and raid lifecycle

Live loaded ammo and reload operations are server-owned raid state. Weapons
does not write account data or grant loot. Inventory owns possession and
ammunition transfer; Raid emits the authoritative terminal result; Persistence
settles approved data idempotently. Whether a weapon, attachments, loaded ammo
or reserve survives extraction, elimination, abandonment, or server failure is
**TBD**, as are snapshot schema and settlement rules. Weapon state must not be
treated as a durable grant merely because it was replicated or locally shown.
At terminal transitions, cancel uncommitted operations in server order and
provide an Inventory-owned consistent snapshot/reference when requested.
Unknown versions or failed settlement must not be partially or repeatedly
applied.

## 7. Balance and performance

All choices, budgets, values, thresholds, supported player counts and hardware
are **TBD**; no target or measured capability is asserted.

| Variable / decision | Intended tradeoff or evidence |
|---|---|
| Approved configuration choices and availability | Meaningful pre-commitment choice without making combat or a particular option mandatory. |
| Effective range, controllability and handling | Readable engagement tradeoffs; Combat/Ballistics own hit and trajectory effects. |
| Capacity, reserve availability, cadence and reload time | Exposure and ammunition decisions without unavoidable reload traps. |
| Guard telegraph, response and weapon parameters | AI/Combat/Balance validate warning, viable cover/escape and fair opportunity to respond. |
| Recoil, aim spread and presentation | Understandable feedback; server-valid gameplay effects and accessibility require owner approval. |
| Attachment slots, compatibility and modifiers | Attachment and Balance owners decide if any are available; no slot count is implied. |

Performance owner and QA must define representative raid/guard workloads and
budgets before acceptance. Measure dedicated-server tick and CPU cost of
weapon validation and downstream handoff, memory per active instance, reload
transaction latency, accepted/rejected requests, shot-event bandwidth per
connection, correction rate and input-to-confirmation latency under approved
RTT, jitter and loss profiles. Report p50/p95/p99 and peak, workload, hardware,
build and version. Do not drop authoritative validation under load; any
degradation policy requires owner review.

## 8. Edge cases and abuse resistance

- Empty fire, early fire, invalid mode or firing during reload: reject without
  ammo change or shot event; owner receives a reason and correction.
- Duplicate, reordered or replayed request: at most one accepted shot or
  reload transfer per operation; stale requests cannot resurrect prior state.
- Simultaneous last-round requests: authoritative ordering permits at most one
  consumption. Different weapons cannot spend the same reserved ammunition.
- Cancel, unequip, death, extraction or raid shutdown at reload completion:
  server ordering selects exactly one commit or cancellation. No late callback
  can transfer a released reservation.
- Wrong owner, removed item, malformed aim, out-of-raid actor, altered stats,
  impossible fire rate or client-asserted hit/damage: reject or route to
  server validation; never trust the claim. Security response and telemetry
  thresholds are **TBD**.
- Missing/incompatible definition, ammo, attachment or version: fail closed
  and diagnose; do not silently create ammunition, use defaults or fire.
- Packet loss, duplicate presentation, disconnect/reconnect or terminal
  transition: authoritative sequence and snapshot correct presentation;
  no cosmetic event or reconnect replay grants a shot.
- A shot's ballistic resolution, elimination and extraction occurring near
  each other are ordered by Combat and Raid, not by weapon animation; Raid's
  proposed same-tick elimination precedence remains in force.

## 9. Verification and approval gates

No tests or profiling have been run; these are acceptance requirements for a
future executable slice:

1. Unit-test legal transitions, empty/cadence/mode rejection, one-round
   consumption, duplicate/stale shot requests, reload reservation/commit,
   cancellation and completion races, and attachment-validation failure.
2. Integration-test Inventory conservation under concurrent reload/transfer;
   accepted-shot handoff with unique IDs, misses and downstream retries;
   Combat-owned damage/elimination; and raid terminal ordering. Guard actions
   must traverse the same weapon and Combat/Ballistics authority path.
3. Multiplayer-test unauthorized and forged requests, loss/reordering,
   prediction correction, relevancy/privacy, disconnect/reconnect and
   no duplicate shots or ammunition. Exercise shutdown and recovery under
   the eventually approved persistence policy.
4. Playtest each approved choice against the guard and an avoidance route:
   assess readable readiness, reload and warnings, room to react, meaningful
   tradeoffs and absence of a mandatory configuration. AI perception must
   never track a hidden player without a valid stimulus.
5. Profile the approved workload and network impairments against subsequently
   approved budgets; retain reproducible evidence. QA, Security, Performance,
   Combat, Ballistics, Inventory, AI, Networking and Product review their
   respective boundaries.

Blocking decisions include the weapon choices and mode, aim/ballistics and
lag-compensation contract, attachment scope, ammunition transaction semantics,
disconnect/crash and persistence policies, guard telegraph and balance,
replication audiences, performance budgets, and usable toolchain/test harness.
Architecture gates in the baseline must be met before implementation; this
document does not claim production readiness.

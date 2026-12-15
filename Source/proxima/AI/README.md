# Prototype guard integration

`AProximaGuardActor` is a native guard that
composes the guard decision, health, weapon, hitscan and query-only sphere
components. It requires a server-supplied skeletal mesh, compatible animation
class, and relative mesh transform. Presentation and movement replicate; an
unconfigured actor is hidden, has no collision, and does not act. No
production NPC character assets are currently mounted or validated. The server must call `ConfigureGuard` after
the components are registered and the authoritative raid ID exists. Supply
all values in `FProximaGuardActorConfig`, including a real canonical raid GUID,
a unique server-issued weapon GUID, approved definitions, health and damage
limit, sphere radius and incoming-damage collision channel, weapon ammunition
and cadence, hitscan range/damage/channel/ledger capacity, both policy approvals,
and behavior settings. No value is pre-approved balance. Attack range may not
exceed hitscan range. Hitscan uses the supplied trace channel; the guard sphere
blocks Visibility and the supplied incoming-damage channel, and ignores other
channels. The map and other combatants must configure compatible collision.
`AdditionalEquipmentItems` can carry other server-authored canonical NPC
equipment records. Each needs the same raid ID, a unique item instance ID,
positive quantity, `NpcEquipment` provenance, an empty transfer history, and a
GameMode-approved definition. AI does not infer extra drops from ammo or
weapon settings.

**Blocked:** `ConfigureWeapon` and guard configuration currently fail closed.
The local service has ammo operation/snapshot sources, but no integrated native
fenced inventory-plus-magazine projection or durable damage/effect acknowledgment.
Fire and reload return `DurableAmmoUnavailable` rather than mutate local ammunition;
legacy local-only decrement and reservation commit/release paths are removed.
The hitscan resolver independently rejects shots without that authority, before
recording or resolving the shot. Rejected local request retries do not prove
durable idempotency or network-timeout recovery.
Nonzero starting magazines are rejected, including on guards, because NPC
equipment custody does not contain loaded rounds. A guard already holding
unrepresented rounds cannot commit its equipment death event. Existing source
tests that expect live guard fire or configured player weapons need a real
verified provider before they can pass; these gates are not a durable ammo
implementation. Cancel and disable do not release an unresolved reload, even
after the weapon is disabled. `HasUnresolvedReload()` and
`ReloadResolutionPending` expose only a retained local operation ID, not
proof that a service request was sent or persisted. A guard also clears its player threat warning and stops
acquiring targets while its weapon is unconfigured, disabled, or lacks durable
ammunition authority; it must not warn of an attack it cannot perform.

Provide all four synchronous, side-effect-free combat delegates in
`FProximaGuardActorPolicies`: participant/guard lifecycle membership, weapon
eligibility, authoritative shot/aim eligibility, and target combat eligibility.
The actor fills an omitted death handler and instigator resolver from the
current authoritative `AProximaGameMode`; custom server delegates can override
them. The resolver maps the actual damage source to an authenticated participant,
and the GameMode handler validates the event against active raid identity and
participant registration. `NpcEntityId` must be a stable server-assigned entity
identity. The actor additionally requires the same active raid identity for
every action and refuses client ownership. Configure once; invalid inputs are
rejected without installation, while a failed partial installation permanently
disables that actor. Once eliminated or ended, it stops acting and removes its
warning source. Other systems must not configure or attach another resolver to
its weapon. Player health damage limits and weapon/ballistics compatibility
remain external prerequisites.

Player health can be initialized once on the server with
`InitializeHealthFromPolicyOnServer(initial, maximum, damageLimit)`. The caller
must validate an authored policy and restrict initialization to a genuinely new
raid participant. These values and the damage ledger are raid-memory state,
not durable health, a heal, or reconnect recovery. During health and damage
callbacks, a distinct nested damage transaction is rejected without recording
its ID, so it may be retried after callbacks finish; an exact existing replay
remains idempotent.

Patrol is optional and disabled by default. To enable it, set `bEnablePatrol`
and explicitly supply `Patrol`: a post in guard-center world coordinates,
ordered guard-center waypoints, positive speed, acceptance radius and waypoint
pause, nonnegative center offset above the nav surface, and an obstacle trace
channel. These are prototype inputs, not production tuning. Install the
NavigationSystem module and a generated server navmesh suitable for the guard
sphere. Configure the map's obstacles to block the selected trace channel and
choose an offset that keeps the sphere clear of the nav surface. Paths use
the default nav data; validate the agent dimensions and avoid unsupported
off-mesh traversal in the map.

The server patrols only while the guard is idle. After engagement, combat
recovery, or an inactive raid it navigates back to its post before resuming the
route. It follows complete navigation paths and sweeps the sphere on the
configured obstacle channel before each non-teleporting move. A missing nav
system rejects patrol setup; a missing/partial path or blocked sweep stops
patrol permanently for that actor, rather than retrying or moving through
geometry. Patrol failure does not grant combat authority or disclose targets.
The actor replicates normal movement only when patrol is enabled; patrol paths,
target references, and decision state are server-only. Clients can of course
observe the guard's resulting motion. Dedicated-server navmesh, dynamic
obstacles, collision profiles and movement replication still require runtime
verification.

`ProximaNpcEncounter::ConfigureGuardFromMarkersOnServer` in
`AI/ProximaNpcEncounter.h` connects a raid-authored guard configuration to
map markers. It requires a unique guard tagged `ShipLayout.<area>` and
`ShipMarker.<post>` and unique `ATargetPoint` waypoints with the same layout
tag and corresponding marker tags. It copies their world positions into the
patrol config and delegates to `ConfigureGuard`; missing or ambiguous markers
are rejected without changing the route. `ConfigureEncountersFromCatalogOnServer`
reads the canonical catalog and configures a unique map-authored guard on the
server, with raid-bound generated identities, catalog equipment and tuning,
and active-participant targeting. Disabled entries are skipped; an enabled
guard or provider requires loadable `/Game/` mesh and animation assets.
Enabled providers are spawned at a uniquely tagged authored anchor, configured
with the catalog routine and the canonical service provider ID, and expose that
ID through the validated interaction path. Provider and guard identities are
not persisted across server restarts. Authenticated mission views and their UI
must still be available; NPCs remain disabled in the current catalog.
Resolving spatial markers does not establish navmesh, sightline, or balance
validation.
`ProximaNpcEncounter::ConfigureCivilianFromMarkersOnServer` applies the same
unique-tag checks to an already spawned civilian and its ordered routine
waypoints. It still requires a fully specified civilian configuration,
including real mesh and animation assets; route markers alone do not spawn or
make a civilian visible. The server rejects a spawn whose sphere overlaps
Pawn-, Visibility-, or Camera-blocking geometry. A live civilian sphere blocks
Pawn and Visibility on authority and clients; a swept routine pauses and
retries when a pawn blocks it, including a sweep that begins in pawn
start-penetration. Non-pawn obstructions and invalid paths still stop the
routine and disable collision.
Player spawn, teleport and possession must separately avoid introducing
overlaps after civilian setup: forced overlap makes trusted-view resolution
fail closed. Client replication, spawn ordering, navigation and collision
profiles require engine and multiplayer validation. Provider proximity is
checked at interaction initiation, not continuously or at service acceptance.

## Proposed encounter recovery boundary

### Isolated local encounter registry

`services/game-api/src/local-encounter-registry.js` is a standalone local
SQLite adapter, not an HTTP endpoint or integrated game flow. It opens the
existing player database and checks the active `local_session_lease` epoch
and credential under `BEGIN IMMEDIATE` on every read and write, including
after asynchronous manifest lookup. Initialization atomically persists the
whole set and assigns 32-lowercase-hex IDs using HMAC-SHA256 with domain,
raid, encounter key and equipment ordinal, truncated to 128 bits. The
independently trusted source must durably retain the same random 256-bit
issuance key and identical normalized manifest for that raid. The adapter
stores only a key digest, not the key. It checks generated ID uniqueness in
the registry and against existing local inventory and combat targets;
future cross-system ID uniqueness still requires shared authority.
Issuance-key/manifest replacement after database loss is **not** detectable
without the independent authority.

The injected `resolveEncounterManifest` receives `raid_instance_id`,
`catalog_digest` (lowercase SHA-256), and `recovery_lease_epoch`. Its exact v1
response is `{schema_version: 1, raid_instance_id, catalog_digest,
manifest_id, issuance_key, encounters}`. The secret `issuance_key` is 64
lowercase hexadecimal characters; `encounters` contains unique canonical
`encounter_key`, `role` (`GUARD` or `CIVILIAN`), and `equipment` entries
`{definition_id, quantity, weapon}`. Guards have exactly one quantity-one
weapon; civilians have no equipment. The source must authenticate the
admission, bind the complete set and catalog, and supply the same immutable
manifest and key across process/volume loss. Merely returning matching fields
is not proof of those guarantees.

`initialize({raidInstanceId, catalogDigest, minimumRevision})` requires an
admitted raid; its idempotent result and
`getSnapshot({raidInstanceId, minimumRevision})` return v1 snapshot revision,
lease epoch, identities, original equipment, and `ALIVE` or `DEATH_PENDING`.
The caller **must** supply a separately durable, authenticated, up-to-date
high-water revision. Zero is permitted only with external proof of a new,
never-issued raid. A database rollback or loss of both registry and local
lease cannot be detected from that database alone. A stale/zero minimum or a
restored lease may admit stale state; this adapter is not a distributed lease
or anti-rollback service. Returned `GUARD` maps to AI `Combatant`, `CIVILIAN`
to `Civilian`; GUIDs map to the AI structs, but no parser or native consumer
is wired.

`recordCombatDeath({raidInstanceId, targetId, deathEventId,
expectedRevision})` stages `DEATH_PENDING` only if a matching committed
`local_combat_deaths` row has the same target, role, lethal result, and
`death_event_id == effect_id`. It preserves that event ID, is idempotent for
the same death, and advances the encounter revision transactionally. This
only links the isolated combat outbox: the row does not contain a complete
native death operation and is not a death-service receipt. There is no
committed-death transition, corpse, consequence, health checkpoint, outbox
acknowledgment, trusted baseline or validated-shot source here. The combat
ledger and this registry use the same local database but are not wired into
one health/death transaction; a crash between commits requires outbox replay.
An offline cross-store test exercises a real ammo operation, combat ledger and
registry together, but injects synthetic manifest, baseline and shot evidence.
The resume/respawn and corpse gates must remain closed.

The optional `createLocalEncounterSnapshotHandler` in
`services/game-api/src/local-encounter-http.js` is an **unmounted**, read-only
`GET /v1/encounters/{raid_instance_id}/snapshot` handler. It accepts only the
actual loopback socket peer and the current registry-owner bearer; it compares
the bearer hash in constant time and checks the database lease both before and
after the independent asynchronous high-water lookup. The injected trusted
`getRaidHighWater({raid_instance_id, lease_epoch})` must return exactly
`{schema_version: 1, raid_instance_id, catalog_digest, manifest_id, revision,
snapshot_digest, lease_epoch}` with a positive, externally durable current
revision. `snapshot_digest` is SHA-256 of canonical JSON for the complete
registry snapshot excluding `lease_epoch`, computed by
`encounterSnapshotDigest`. The authority must atomically publish and retain
that digest and revision on issuance and every lifecycle update; until the
independent anchor matches exactly, reads fail closed. It does not accept a
client-supplied minimum or serve fresh issuance. It rejects missing/mismatched
anchors, stale snapshots and oversized responses, never returns the issuance
key, and supplies no health or custody. No authenticated high-water
implementation, atomic publication, or production server mount exists.
Bearer authentication identifies the caller to the local handler; it does not
by itself authenticate the endpoint to a native client. The response lease
can become stale after the read: the consumer must authenticate the endpoint
and fence again at the actual mutation, not treat a successful HTTP response
as a lease.

`DecodeLocalIdentitySnapshot` structurally decodes that v1 response into the
native identity snapshot, requiring caller-supplied raid, catalog, manifest,
current lease, trusted minimum revision, complete expected encounter roster,
and canonical catalog item IDs and quantity limits. It rejects malformed IDs,
foreign or incomplete records, cross-NPC/equipment ID collisions, unsupported
lifecycles and invalid provenance. It does not authenticate the transport,
verify an external high-water, prove the roster or restore health/death/custody.
It has no native caller yet; neither the handler nor decoder changes startup.

`ValidateIdentitySnapshotTransition` compares two structurally valid complete
snapshots by encounter key. It rejects revision rollback or conflicting data
at the same revision, replacement NPC/weapon/equipment identities or original
equipment contents, lifecycle regression, changed death events and committed
corpse/custody/consequence identities, and custody revision rollback. Record
ordering is immaterial; a newer snapshot may skip intermediate lifecycles.
This is an **unwired consistency check**, not authentication, persistence,
freshness, replay, or permission to spawn. It cannot discover an unseen death
or detect rollback when the supposed previous snapshot is itself stale.

Integration needs an authenticated raid-authority service that durably and
atomically issues the complete encounter set and original equipment before
spawn, commits immutable event IDs and lifecycle transitions with the exact
death operation, and returns catalog/raid-bound snapshots with monotonic
revisions. It must provide a durable, authoritative high-water mark and
lease/fencing token across server loss, and prove snapshot completeness and
freshness against that mark. It must bind the death transaction and civilian
consequence or current guard custody to the same authoritative history;
custody revision alone is not the custody contents. Consumers must preserve
the trusted previous snapshot or obtain it from that authority, validate both
snapshots and all necessary operation, checkpoint and custody payloads, then
atomically fence older servers before applying any recovery. No such service
contract or integration is established here; the existing Raid resume gate
remains in force.

`ProximaNpcRecovery` contains **unwired structural helpers**, not a service
client or permission to resume encounters. The proposed authenticated,
raid-instance-bound registry would return an atomic, revisioned, complete
snapshot keyed by immutable encounter key, with a matching catalog SHA-256,
stable NPC and original equipment identities, and the lifecycle. A pending
death additionally needs the full durable original outbox operation and its
idempotency key. A committed guard needs a current authoritative custody
snapshot, not just its original receipt; a committed civilian needs its
verified consequence. Live entities require a coherent checkpoint for health,
position, ammunition and other mutable state, plus fencing against the old
server. Every request must be bound to admitted raid authority, with complete
pagination and conflict/unknown-result reconciliation.

The helpers reject missing, duplicate, mismatched and cross-raid identities,
and only bind catalog-matching identities for records marked alive. Binding
identities is not live-state restoration. Pending deaths require replay and
committed corpses require custody reconciliation; neither path is implemented
by these helpers. Catalog parsing no longer creates IDs itself, but current
fresh composition still creates them in memory. There is no registry, durable
identity issuance, fenced snapshot, or raid-wide corpse discovery yet. Core has
source for a local death outbox and exact retry, but its power-loss durability,
startup replay and full recovery are not verified. The Raid resume gate must
remain closed for enabled encounters.

`UProximaGuardComponent` is the underlying decision component.
All settings under **Prototype** are intentionally zero by default,
not approved balance. Configure positive sight/attack ranges, sensing, warning,
attack and rejection-retry intervals, and a candidate cap (1–64). Attack range
must not exceed sight range. Sight is omnidirectional and uses the visibility
trace channel between actor origins; tune collision and origins with the map.
The cap limits retained candidates and traces, not player-controller enumeration.
Candidates are ordered by player ID and actor path before visibility tests,
except for a temporary civilian-death alert described below.

For standalone component integration instead, the server must attach it, an initialized
`UProximaHealthComponent` and a configured `UProximaWeaponComponent` to the
guard. Bind `SetParticipantValidator` to a server-owned raid membership and
eligibility check for both the guard and each candidate. The existing active
`AProximaGameState` and valid raid ID are also required. Supply the weapon's
separate eligibility validator and connect its accepted-shot event to the
authoritative ballistics/combat resolver. The AI only calls `RequestFire`; it
never resolves a hit, applies damage, configures ammunition, or reloads.

An eligible visible player is observed for the configured warning interval
before a request; losing sampled visibility or switching target restarts the
warning. A rejected request enters timed recovery. No target is retained after
visibility is lost, and terminal health permanently stops this component.
On an authoritative civilian lethal hit, configured living guards within their
own sight radius of the victim immediately resense and prioritize the verified
responsible active raid participant for 20 seconds. Their warning delay for
that participant is halved. Normal line of sight, attack range, weapon cadence,
participant eligibility, and the existing owner-only threat cue still apply.
An event can alert each guard only once; a full 256-event history fails closed.
This provisional alert is in-memory and independent of the pending durable death
receipt: it is neither persisted probation nor evidence that a death was
committed by the service. No warning appears if there is no eligible guard with
line of sight.
`GetGuardState` is server-local and is not replicated.
When an observation ends, its pending weapon-request correlation ID is
invalidated. A late action-resolution event from that prior observation is
ignored and cannot move the guard into recovery for a newly observed target.

The guard sends its server-observed threat to the targeted player's
`UProximaThreatWarningComponent`, never to a guard-replicated property. Only an
anonymous boolean replicates, with `COND_OwnerOnly`, on the target pawn; no
source, guard identity, position, or source count is sent. Distinct guards are
aggregated server-side: one guard losing contact cannot clear another's warning.
Targets without an active registered replicated warning component and a
replicated pawn owned by their player controller are not attacked.

On the local `AProximaCharacter`, call `GetThreatWarningComponent()`, bind
`OnThreatWarningChanged(bool)`, then query `IsThreatWarningActive()` for the
initial state. Bind only for the locally controlled pawn; unbind and clear the
UI whenever possession changes or the pawn/component ends play. The delegate
also fires on authority (including standalone). Possession transitions reset
server sources and guards must reacquire, restarting their warning delays.

The cue starts before the configured warning delay and clears when the last
source ends. Ineligible, unpossessed, destroyed or out-of-range targets clear on
the next server tick; occlusion clears on the next sensing sample. Guard
deactivation, terminal state and end play remove that guard's source. Pawn
ownership, replication and dormancy are integration responsibilities.
Replication can coalesce a short warning or deliver it late, so dedicated-server
testing is required; the signal is not a guaranteed client-visible minimum
warning time.

No target pursuit, last-known-position investigation, squad behavior, or
hidden-target replication is implemented. `NavigationSystem` is a private
module dependency; no AIController or AI module is required.

## NPC death events, civilians, and loot

`FProximaNpcDeathEvent` in `Combat/ProximaCombatEvent.h` is the server-side
contract for validated NPC death handling. It carries the lethal damage
transaction as `EventId`, the raid and stable NPC entity IDs, the `Combatant`
or `Civilian` role, victim/instigator actors, a server-resolved participant ID
when the injected resolver can identify one, weapon instance/definition,
damage, and final damage source. Combatants also snapshot their own canonical
`NpcEquipment` item records separately from the killer's weapon provenance;
the configured weapon and only explicitly supplied additional equipment are
represented; ammunition is not fabricated as a drop. The GameMode's approved
item-definition allowlist must admit every item before guard setup, and an
empty equipment snapshot is invalid. `FProximaNpcDeathHandler` must be bound during
server configuration; missing handlers or policies fail closed. The event is
emitted once for a newly accepted lethal transaction. Replaying that
transaction with identical provenance is idempotent; changing its source,
damage, or weapon provenance is rejected. A rejected event remains transiently
available on its living actor through `RetryPendingDeathEventOnServer`; this
actor state is not itself durable. The handler
returns `FProximaNpcDeathReceipt`; actors accept only a matching `EventId` and
the role-appropriate identifiers (`CorpseContainerId`, `LootCustodyId`,
`bClaimAvailable`, and an exact item-for-item match with the combatant equipment
snapshot plus positive `SnapshotRevision` for Combatant; `ConsequenceId` for
Civilian). A default/invalid receipt
represents pending or failed persistence; an event that never reached the
outbox cannot be replayed after its actor is lost.

The GameMode consumer must persist each role-specific result through a
dedicated-server-only service adapter before claiming kill credit or
consequences. Actor retry state is in memory and is not a durable outbox. The
server-authenticated boundary is
`POST /v1/raids/{raidId}/deaths`, with `EventId` as the idempotency key and an
independent authority/binding resolver. A matching Combatant receipt needs `event_id`, `corpse_container_id`, `loot_custody_id`,
canonical committed `items`, positive `snapshot_revision`, and
`claim_available: true`; items must exactly match the event snapshot. A Civilian receipt needs `event_id` and
`consequence_id`. The local Node endpoint now records the
receipt and exact server-supplied equipment snapshot/custody in SQLite as one transaction, and the
claim route commits the inventory transfer with its idempotency/audit record;
service owner reports 16/16 targeted API tests passing, including the loss
settlement endpoint. Native terminal-loss settlement and the GameMode
claim-provider binding are authored but not runtime-validated. The canonical
production catalog and raid encounter composition are being integrated.
This does not establish a playable NPC drop path. Do not treat local counters
or a boolean callback as durable success. Core writes a local outbox event
before POST and persists a matching receipt before reporting success. Its
actor-free retry reloads the exact stored request. Flush-before-rename is source
behavior, not verified power-loss durability; pre-journal failures remain
unrecoverable from the outbox.
The service also supports `GET /v1/raids/{raidId}/corpses/{custodyId}` for
recovery when a custody ID is known. There is not yet a durable raid-scoped
custody discovery/reconciliation path after process restart; do not treat this
single-ID endpoint as complete source recovery.
The Node store now emits canonical lowercase 32-hex corpse/custody IDs, which
the GameMode and AI validate before source creation.
Loot/Inventory's committed-custody and async-claim API, the GameMode provider
binding, and the Interaction completion bridge have been authored in the
shared source tree. Queued/pending is not a successful transfer. These sources
have not been built or runtime-validated, and source/session-loss
reconciliation remains incomplete.

Hitscan includes the accepted shot's weapon identity and `BallisticHitscan`
source in the damage result. `AProximaCivilianActor` is non-attacking and only configures when the server
supplies a skeletal mesh, compatible animation class, mesh transform, and an
authored shipboard routine (spawn post, ordered route, speed, pause, nav offset,
and obstacle channel). It replicates movement and the selected presentation;
its server-only routine follows complete nav paths and swept movement, and
stops on missing navigation or blocked geometry. An unconfigured actor stays
invisible and inert. No approved civilian character/animation asset or spawn
configuration is currently present, so this is not a complete visible
civilian population. The Unreal Characters High feature-pack manifest confirms
the candidate mount `/Game/Characters/Mannequins`; its Manny, Quinn, and
unarmed animation assets remain engine-template-only and are not approved
civilian art. An offline string scan found 49 referenced package names and
three names absent from the pack under `CR_Mannequin_Body`
(`/Game/Developers/Jeremie/MetaHuman/IKSpine/IKSpine_A_003`,
`/Game/Developers/Jeremie/MetaHuman/FootRoll/FootRoll_A`, and
`/Game/Developers/Jeremie/MetaHuman/MetaHuman_ControlRig_Functions`); hard
dependency status is unknown. Asset Registry/reference-viewer analysis and
cook validation are required before any import. No template files are copied
or referenced here. Source-controlled civilian routes are prototype spatial
proposals, not evidence of working runtime navigation.
The current catalog has no enabled civilian providers, so it creates no
configured civilian population. Civilian death emits `Civilian` through the same
validated handler. It does not maintain local reputation, standing, heat, or
ship-security counters. The local death endpoint now issues a
`consequence_id` only after its SQLite commit; until GameMode receives and
validates that matching durable receipt, the handler must return an invalid
receipt rather than claim success.

As provisional source behavior, a living configured civilian who sees an
accepted damage transaction within 15 m pauses its route for three seconds
and exposes replicated `IsReactingToViolence()`. The server uses Visibility
line of sight and replans after the pause; duplicate damage transactions do
not extend it. This reacts to witnessed damage, not missed shots, and does not
implement fleeing, a reaction animation, witness reporting, or a durable
consequence. Values are prototype tuning. Reaction, movement, collision and
replication still require approved assets, a working navmesh and runtime tests.
Eliminated health also suppresses stale client-facing provider identity and
interaction prompts while replicated properties catch up.

The guard checks a validated historical `OnNpcDeathCommitted` receipt against
Core's authenticated current-custody GET. A point-in-time read does not fence
concurrent claims, and the loot initializer cannot fully retire stale equipment
when items have already been claimed. Therefore no corpse source is created,
even for a matching read. No historical receipt or actor-loss retry authorizes
another source or transfers equipment.

The world-scoped `UProximaNpcDeathRecoverySubsystem` tracks each observed death
before the handler, exposes local unresolved statuses to Raid, and retries the
stored outbox request after actor loss when an outbox record exists. It reports
unjournaled events and outbox failures rather than inventing persistence.
Statuses and bounded retry scheduling are process-local; they are not complete
raid-wide discovery, a restart checkpoint, or proof of a lease. An empty status
list cannot authorize resume. Persistent encounter identities, discovery,
fencing, exact equipment reconciliation and unique corpse placement remain
required. All of these Unreal changes are source-only and untested at runtime.

Player firing also requires an authoritative GameMode weapon setup. The current
`AProximaCharacter::InstallRaidWeaponPolicies` hook binds participant/shot
eligibility only; it does not configure a weapon, install a player hitscan
resolver, or define target eligibility. Do not infer weapon balance or allow
client-supplied identity/ballistic settings. Raid composition must supply
approved weapon data and bind a server target policy that admits only active
participants and configured NPCs in the same raid.

Run `Proxima.AI.Guard`, `Proxima.AI.Civilian.AuthoritativeDeathConsequences`,
and the native combat tests in an engine-enabled build. Integration still
requires tests for dedicated-server authority, lifecycle/target removal,
occlusion, weapon rejection/acceptance, NPC death-handler idempotency, durable
civilian consequences, approved corpse loot, and networked warning/loot
presentation. The automation sources and behavior described here are not
compiler, runtime, multiplayer, or beta-acceptance evidence; those validations
remain outstanding.

# Prototype guard integration

`AProximaGuardActor` is a native, asset-independent guard that
composes the guard decision, health, weapon, hitscan and query-only sphere
components. It has no mesh or other presentation. An unconfigured actor has
no collision and does not act. The server must call `ConfigureGuard` after
the components are registered and the authoritative raid ID exists. Supply
all values in `FProximaGuardActorConfig`, including a real canonical raid GUID,
a unique server-issued weapon GUID, approved definitions, health and damage
limit, sphere radius and incoming-damage collision channel, weapon ammunition
and cadence, hitscan range/damage/channel/ledger capacity, both policy approvals,
and behavior settings. No value is pre-approved balance. Attack range may not
exceed hitscan range. Hitscan uses the supplied trace channel; the guard sphere
blocks Visibility and the supplied incoming-damage channel, and ignores other
channels. The map and other combatants must configure compatible collision.

Provide all four synchronous, side-effect-free server delegates in
`FProximaGuardActorPolicies`: participant/guard lifecycle membership,
weapon eligibility, authoritative shot/aim eligibility, and target combat
eligibility. They must validate actual server raid membership and the approved
encounter policy, not client claims. The actor additionally requires the same
active raid identity for every action and refuses client ownership. Configure
once; invalid inputs are rejected without installation, while a failed partial
installation permanently disables that actor. Once eliminated or ended, it
stops acting and removes its warning source. Other systems must not configure
or attach another resolver to its weapon. Player health damage limits and
weapon/ballistics compatibility remain external prerequisites.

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

`UProximaGuardComponent` is the underlying decision component.
All settings under **Prototype** are intentionally zero by default,
not approved balance. Configure positive sight/attack ranges, sensing, warning,
attack and rejection-retry intervals, and a candidate cap (1–64). Attack range
must not exceed sight range. Sight is omnidirectional and uses the visibility
trace channel between actor origins; tune collision and origins with the map.
The cap limits retained candidates and traces, not player-controller enumeration.
Candidates are ordered by player ID and actor path before visibility tests.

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

Run `Proxima.AI.Guard` automation tests in an engine-enabled build. Integration
still requires tests for dedicated-server authority, lifecycle/target removal,
occlusion, weapon rejection/acceptance, and networked warning presentation.
The automation sources and behavior described here are not compiler, runtime,
multiplayer, or beta-acceptance evidence; those validations remain outstanding.

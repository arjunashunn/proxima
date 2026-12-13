# Player integration

The character owns health, inventory, weapon and raid extraction components. A
server-side health elimination disables the weapon, which releases any pending
reload reservation, and submits a `Killed` raid outcome for the character's
registered participant identity. It also stops movement, ignores movement input,
and disables actor collision so the eliminated pawn does not obstruct the raid.
The replicated elimination event applies the same restrictions on clients;
restart or re-possession does not clear them. Collision-dependent corpse
interaction requires a separate approved design. `AProximaGameMode::Logout` records a
`Disconnected` outcome from the server-cached identity bound at registration.

A trusted server integration must call
`AProximaGameMode::BootstrapAuthenticatedParticipant` with the participant ID
issued by the approved authentication or matchmaking owner, after the pawn has
a server PlayerController and PlayerState and the raid is accepting
participants. The bootstrap binds that identity and registers extraction
eligibility while composing inventory and loot policies. There is deliberately no
fallback to `PlayerId`, actor name, GUID generation, or client-supplied identity;
missing or invalid identity fails closed. The repository does not yet provide
the upstream identity issuer, so production registration remains an integration
prerequisite.

Before activating a locally composed raid, the server checks
`HasSafeAuthoritativePlacement()` after NPC composition. It checks the current
capsule's blocking responses, collision scene, overlap and trusted view without
moving the pawn. Future trusted teleport or dedicated-spawn code must check the
exact destination capsule center and rotation using
`HasSafeAuthoritativePlacementAt()` before mutation and reject unsafe placement;
this helper does not intercept arbitrary engine/Blueprint movement or make a
later check-and-move atomic. Forced unswept overlaps still fail the trusted view
check rather than ignoring civilians. Inherited spawn, dedicated and external
teleport paths require integration and runtime/multiplayer validation.

Finalized result details replicate only to the owning client through its
extraction component; raid GameState replicates lifecycle state, not the roster's
participant results. Server-side result storage is raid-local and is not durable
settlement. The character does not invent or supply health, weapon, ammunition,
or ballistic policy.

The server must initialize health, configure the weapon from approved data, call
`InstallRaidWeaponPolicies` with the current raid ID, approved weapon instance
ID and the existing approved
equipment and shot policies, and bind an approved ballistics consumer using
`MakeRaidShotValidator` as its shot validator. Both policies are mandatory;
they are composed with authoritative active-participant checks, not replaced.
A separate, non-replaceable player gate is installed during component
initialization. An existing weapon eligibility validator remains required; if
none exists, setup installs the supplied weapon policy. Later attempts to replace
that validator fail. The gate checks both configured weapon and raid IDs before
fire or reload can consume or reserve ammo. Damage also
requires an approved `MaxAcceptedDamage`. Fire and reload use one request per
action start. Interaction range and raid request policies are composed by the
GameMode bootstrap; missing bootstrap still fails closed.

## Interaction and loot

The participant bootstrap configures a validated 250 cm server interaction
range and a bounded request budget (burst 6, refill 3/second), replicating the
range only to the owning client for local targeting. The server independently
checks range and line of sight. A configured trace channel is still required.
While the local game viewport has focus, a trace from the active character camera suggests the
first visible interactable or loot source within that range. The trace is only
a suggestion: the server separately checks active participant membership,
range and line of sight. Interacting with a suggested loot source requests a
search using the existing server loot and request policies; it does not transfer
anything. `SetInteractionTarget` selects an explicit target for the public
interaction, search, and take APIs; automatic camera suggestions do not
overwrite it. Passing null explicitly clears selection; call
`UseAutomaticInteractionTarget` to return those APIs to the automatic suggestion.
The native interact input and `GetInteractionPrompt` use the camera suggestion;
explicit-selection callers can use `GetSelectedInteractionPrompt`. Both
prompts are hidden without viewport focus. Search contents are delivered only
after those checks succeed and while the same target remains selected. An
in-flight search is preserved while viewport focus moves to the loot UI. Suggestions
clear on focus loss, unpossession, elimination and teardown.
Changing or clearing the selection invalidates pending search responses, and a
newer search supersedes the older response.

Loot sources have a native query sphere; it must block the configured trace
channel and placed content must keep its target collision aligned. GameMode
bootstrap binds live-participant request/access/transfer policies, initializes
a participant-owned 20-slot primary inventory destination, and allows active
participants to access shared raid loot. The GameMode's item-definition
allowlist is empty by default and must be configured from approved
Content Definitions; unlisted items and over-limit stacks fail closed. No
production loot placement or map collision has been validated in-engine. The owner-only search view exposes only
item ID, definition ID, and quantity, and the HUD can display that
server-confirmed snapshot and dispatch an item take. The client cannot choose a
destination; the server resolves the assigned primary Inventory destination.
Every take revalidates the current focused target, issued snapshot token, access,
raid eligibility, reach, and Inventory transfer policy. Browsing is invalidated
on content changes and on the next server interaction tick after access,
eligibility, authority/session, range, or line-of-sight changes. UI consumers
must clear the view on invalidation and never treat an old snapshot as
authorization. Viewport focus is shared in split screen and needs platform
testing.
Interaction and take results are tracked independently and delivered across focus or selection
changes while the same local owner and session remain. Consumers must stay
subscribed while transfers are in flight.
The server issues an owner-only session ID for each possession/connection and
rejects stale-session requests and responses before checking per-session
monotonic interaction and loot IDs. The new owner must wait for session
replication; request-ID exhaustion requires a new possession, while session
epoch exhaustion permanently fails closed for the component. Session IDs
identify epochs, not credentials: this also relies on Unreal's owning-connection
RPC routing. The session-bearing RPC protocol requires matching client and
server builds. A new session must search again before taking loot.

## Provisional input

When no `InputConfig` asset is assigned, a locally controlled pawn installs
per-player native defaults: W/S move forward/back, A/D strafe, mouse moves the
view, E or gamepad west interacts, left mouse fires, and R reloads. These are
first-playable defaults, not production control or balance decisions. They
use the player's input stack rather than polling keys, and remove their
per-player movement mappings on unpossession and end play. They require a
local PlayerController and its initialized `PlayerInput`; failure is logged.
Client restart or controller replication restores removed mappings when the
same native-bound input component is retained.
Opening a gameplay modal can call `CancelHeldRunInput()` to prevent a swallowed
release from leaving sprint latched. Possession loss clears pending movement
intent and returns the authoritative gait to walk.
Locomotion defaults are held Left Shift to run (release returns to walk), Left
Alt to request walk, C to toggle crouch/stand, Z to toggle prone/stand, and
Space to request standing. In prone stance, movement is crawling. An assigned
`InputConfig` can provide boolean Run, Walk, Crouch, Prone, and Stand actions;
those actions are part of the config asset contract and are not silently
replaced when an explicit config is incomplete.
Gamepad defaults use left stick to move, right stick to look, right trigger to
fire, north to reload, west to interact, east to toggle crouch, south to stand,
left-stick hold to run, and right-stick click to toggle prone. Rebinding,
sensitivity settings, and accessibility options remain unimplemented. UI input
modes, opening-frame consumption, and focus behavior need in-engine testing.
Legacy-axis compatibility with the project's eventual Enhanced Input settings
also requires validation in the target engine.

Assigning an `InputConfig` completely replaces the native defaults: it requires
an Enhanced Input component, mapping context, 2D move/look actions and boolean
fire/reload actions. An incomplete explicit config logs errors or warnings and
never silently falls back. Supply a suitable mapping context for controller,
rebindable and accessible controls. Configure the asset before input setup;
changing it on an already-bound input component requires a fresh component
(normally a new possession), not hot swapping. Neither input path changes
server-side raid, interaction, weapon, ammunition, or damage authorization.

For player-controlled pawns, the weapon ignores the requested aim and uses the
server controller's current control rotation and stance-derived trusted view
origin. The local view and interaction LOS use the same origin calculation. It
sweeps a 5 cm sphere against Camera and Visibility; only a loot source's native
query sphere is skipped for this clearance check, not for targeting or shots.
Missing or penetrating clearance fails closed for shots and interactions; the
display camera falls back to capsule center and requests an opaque black local
camera fade until clearance returns. The fade is cleared on unpossession and
teardown; other camera-fade systems must coordinate ownership with it.
Fade behavior, eye heights, camera transitions and collision-channel
configuration require in-engine validation. Both actions require an authoritative, possessed owner, living
health and the server eligibility validator. Reload rechecks eligibility at
completion and releases its reservation on failure. AI/non-player actor aim
continues to use its supplied server-side direction.

The ballistics consumer and its separate target validator must be installed by
trusted server code; neither is supplied here. The wrapper validates the shot's
raid and server-observed view but does not replace content, target, equipment,
trace or mitigation policy. No client damage or hit is accepted.
View rotation is server-observed but can originate in client input; turn-rate,
rewind, camera obstruction tuning, raid termination and network abuse policies remain
unapproved. No production mappings, weapon tuning or assets are provided.
Persistent result settlement, reconnect policy, and the canonical identity
provider remain unresolved.

Unpossession interrupts an in-progress reload without disabling the weapon;
the same participant can act again only if authoritative membership and all
other checks pass after re-possession. Elimination and end play still disable
the weapon permanently.
On raid pause or participant finalization, the composed validator blocks new
actions and rechecks at reload completion, but no immediate raid-terminal
weapon callback exists. The ballistics consumer's configured IDs and shot
validator cannot be inspected through its current API: a trusted server must
bind the correct consumer and wrapper. A mismatched consumer can reject an
already accepted shot after ammunition is consumed. Policies must be synchronous
and side-effect-free.

## Authoritative locomotion

`AProximaCharacter` replicates `EProximaPlayerStance` (Standing, Crouched,
Prone) and `EProximaPlayerGait` (Walk, Run) to non-owning peers. The owning
client predicts input with `UProximaCharacterMovement` and a custom
`FSavedMove_Character`; two stance bits and a run bit travel with the normal
timestamped CharacterMovement move. Changes cannot be combined away and are
marked important for retransmission. The server validates each movement intent
against possession, current raid participant status, elimination, configured
speeds, and its own collision; client prediction never sets server state.
Trusted server code can use `SetMovementStanceOnServer` and
`SetMovementGaitOnServer`; those methods reject non-authority calls.

Walk, run, crouch, and crawl speeds plus crouch/prone capsule dimensions are
editable character defaults (initial values are 300, 600, 180, and 100 cm/s;
the initial crouch capsule half-height is 60 cm and prone radius/half-height are
32/36 cm). Standing dimensions are captured from the character capsule during
component initialization; the inherited native default is 34 cm radius and 88 cm
half-height. A transition that expands the capsule first checks the destination
shape against `ECC_Pawn` blocking collision using the scaled capsule and its
orientation, preserves the base along the movement gravity-up direction while
resizing, and leaves the previous stance unchanged if obstructed. The camera
tracks the capsule center and the skeletal mesh's world base is preserved; that
does not rotate or animate the body into a prone pose. Map collision must block
`ECC_Pawn` for safe stand-up checks. This is native movement state and capsule
handling only; approved skeletal animation/pose assets are still required for
production-quality crouch and prone presentation.
Crouching or going prone resets gait to Walk; a player must request Run again
after standing. Rejected transitions and trusted authoritative changes request
normal CharacterMovement corrections. Packed correction responses carry the
accepted stance/gait captured at the correction's move timestamp; the owner
restores that baseline only for an unacknowledged matching move and then UE
replays newer saved input. A correction without a matching snapshot is not
acknowledged. Both peers must use matching builds with packed movement RPCs.
`Proxima.Player.Locomotion.AuthoritativeStancesAndObstruction` covers stance
speed/capsule changes, scale-aware base and camera/mesh geometry, and rejects
stand-up when `ECC_Pawn` collision blocks the expanded capsule. It also checks
rapid authoritative transitions. `Proxima.Player.Locomotion.PredictionAndCorrection`
tests intent encoding, invalid and unauthorized input, move combining, timestamp
ordering, and correction snapshot serialization. These source tests are not
runtime multiplayer packet-loss/replay evidence. Capsule changes, movement
bases, floor checks, pose/camera behavior, timestamps, acknowledgements,
root-motion corrections and network loss/reordering still require UE 5.8
compilation and multiplayer validation.

The health component's `OnDamageTransactionApplied(const FProximaDamageResult&)`
is the available authoritative accepted-damage/death observation for server
integrations. It exposes the stable damage transaction ID, target, damage source,
amount and elimination flag. It does not provide weapon provenance, a victim
role taxonomy, durable consequence service, or corpse-custody callback.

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
after those checks succeed and while the same target remains selected with
viewport focus. Suggestions
clear on focus loss, unpossession, elimination and teardown.
Changing or clearing the selection invalidates pending search responses, and a
newer search supersedes the older response.

Loot sources currently have no native collision shape: placed content must add
a query collision primitive that blocks the configured trace channel. GameMode
bootstrap binds live-participant request/access/transfer policies, initializes
a participant-owned 20-slot primary inventory destination, and allows active
participants to access shared raid loot. The GameMode's item-definition
allowlist is empty by default and must be configured from approved
Content Definitions; unlisted items and over-limit stacks fail closed. No
production loot placement or map is present in this checkout. The owner-only search view exposes only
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
Take results are tracked independently and delivered across focus or selection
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
Other controller gameplay inputs, rebinding, sensitivity settings, and
accessibility options remain unimplemented. UI input modes and focus behavior need in-engine testing.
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
server controller's current control rotation; the shot origin remains the
actor location. Both actions require an authoritative, possessed owner, living
health and the server eligibility validator. Reload rechecks eligibility at
completion and releases its reservation on failure. AI/non-player actor aim
continues to use its supplied server-side direction.

The ballistics consumer and its separate target validator must be installed by
trusted server code; neither is supplied here. The wrapper validates the shot's
raid and server-observed view but does not replace content, target, equipment,
trace or mitigation policy. No client damage or hit is accepted.
View rotation is server-observed but can originate in client input; turn-rate,
rewind, camera obstruction, raid termination and network abuse policies remain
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

# First-raid native HUD

The HUD also owns a local graphics settings menu. Back or F1/Menu requires a
second press to discard unapplied graphics changes; another settings action
cancels that confirmation. Forced teardown still closes immediately. Controls, persistence,
input-stack interaction, testing prerequisites and accessibility limitations
are documented in `Player/PLAYER_SETTINGS.md`. It does not pause the raid.

## Title menu and ship-raid selection

`AProximaFrontEndHUD` is a native Canvas title/menu HUD with mouse, keyboard and
gamepad navigation. It switches between menu and raid presentation using the
replicated `AProximaGameState::FrontendMode`. Pending admission blocks gameplay;
Raid removes menu input; Results and Rejected expose the local-host return
request. No generated `.umap` is present in this checkout.

The raid page first reads the authenticated profile and then the player service's
`GET /v1/catalog/raids`. It requires matching account and catalog identity,
the supported catalog version, and exact map IDs in the native
`UProximaRaidMapCatalog` allowlist. Unknown IDs, duplicates, malformed entries,
and service-provided package paths fail closed; an unavailable service does not
fall back to a native-only list. Catalog entries do not imply mission acceptance
or raid admission. Local map availability is checked independently. The menu
does not define package paths or fallback destinations. Travel is submitted only to
the authoritative `AProximaGameMode::RequestLocalRaidMapTravel` path, and only
when the explicit `-ProximaLocalRaid` opt-in is present. That path is a
standalone/listen-server development path, not online admission or a security
boundary. A submitted request displays a waiting screen, not a claim that the
destination has loaded. No `OpenLevel` fallback is used.

For these local launch and return requests, a game-instance UI subsystem arms
an expected source world and native catalog package. On a matching UE
`PreLoadMapWithContext`, it registers a one-shot MoviePlayer prepare callback.
The Slate-only screen can render during the blocking map load and completes
automatically when that load ends, including failure. It does not show progress,
allow cancellation, or confirm admission, settlement, or a usable destination.
The engine's next frontend state and existing failure feedback remain
authoritative for subsequent presentation. A mismatched load clears the intent
for that source world; a request whose outcome is unconfirmed retains its
intent while that world survives. The prepare callback is removed after use,
on map-load completion, or subsystem teardown.

MoviePlayer is process-wide. The UI does not replace an already prepared or
playing screen. Its loading screen is unavailable when MoviePlayer or threaded
rendering is disabled, including editor/PIE, dedicated server, commandlet,
null-RHI and single-core cases; another owner's screen or an engine playback
mode may also prevent it from appearing. In those cases the existing
world-bound waiting view is not persistent through blocking travel. Seamless
travel, split-screen behavior, display scaling and localization have not been
validated. There is no real progress or cancellation API. While travel, return, or admission is
pending, Enter/South, Esc/East, or the exit button offers an explicitly
confirmed exit from the game, not cancellation of the request. An accepted
request may still complete. The native boolean dispatch result and an engine
travel error lack enough correlation to prove noncommit, so either remains
unconfirmed and does not unlock a retry. The destination's
replicated frontend mode is the next status signal. Normal gameplay input is
restored only when that mode becomes Raid.
Client network failures from the current world's active net driver are also
shown during admission as unconfirmed, not as proof that a request failed.

The title menu's Friends and guilds page uses the owning local player's social
subsystem, not the game-server credential. Left/Right changes between friends,
incoming/outgoing friend requests, guilds, invitations, ownership transfers and
an explicit unconnected party/matchmaking page;
Up/Down selects entries. Enter/South twice accepts an incoming request,
invitation or ownership transfer. F5/North refreshes; Delete/West retries the
same journaled operation. Mouse buttons provide the same actions. Back while a
request is pending requires confirmation and does not cancel or roll it back.
Failures, missing authentication, busy state, malformed responses, and blocked
recovery are shown explicitly. A pending mutation must be replayed or resolved
by the owning service/operator; the UI never discards it or assumes rollback.
Session and request generations invalidate results from an old local-player
session or view. Only service-returned lists are shown, never fabricated data.
Creating requests and guilds, roster management, and other mutations are not
implemented in this Canvas page. The trusted login host must configure the
social subsystem; this checkout does not wire that host. Social transport is
Windows-only, and deployment, input/layout, networking, and automation remain
unverified in Unreal. Canvas accessibility and localization are incomplete.

`FProximaFrontendViewModel` owns frontend state, request-generation checks,
response/error presentation and local loadout edits. Menu input and Canvas
presentation are separated into `ProximaFrontendInput.cpp` and
`ProximaFrontendMenu.cpp`; `ProximaFrontendServices.cpp` adapts asynchronous
requests to the game API subsystem. The raid HUD retains raid-specific drawing
and lifecycle integration. Failed or unconfirmed loadout saves preserve local
edits; a malformed or mismatched success response requires refresh to reconcile.
Leaving a pending service request requires confirmation, invalidates the local
callback view, and warns that the request may still complete; refresh to reconcile.

Character/loadout and mission-provider pages request data through
`UProximaGameApiSubsystem` and report service errors rather than local fixtures.
They refresh on entry; profile changes require an account-identity precondition,
service revision and catalog version from that profile,
and are not presented as saved until the response confirms the account, catalog,
newer revision and submitted slot bindings. Existing bindings
can be removed; new bindings require a `supported_slots` catalog and compatible
stash item from the service. Item IDs not representable by the bridge's GUID
contract cannot be saved. In-raid inventory is not represented as persistent
stash. Equipment and stash cards use item names from the authenticated gameplay
catalog only when its account, catalog ID and version match the loaded profile.
If names are unavailable they display definition IDs. The optional authenticated
icon projection must match `proxima.shipboard.item_icons` 1.2.0 and its bound
`proxima.shipboard.first_playable` 1.0.0 catalog; invalid, missing, partial or
unsupported metadata falls back to text without discarding names. Icons require
an exact definition/key/manifest-version match in the native-only texture allowlist;
matching keys do not authorize reuse of older textures.
The allowlist is empty: no reviewed, imported, cooked textures are approved yet.
After content approval, native hard references and allowlist entries must be
added and verified in a cooked build; service paths must never be loaded.
Equipment and stash retain their text labels even when an icon is rendered.
Stash cards also show the category when supplied by that same matching catalog.
Cards identify instances by suffix. The selected stash item shows its name,
quantity, category, definition and selected-slot compatibility. Up/down selects
the equipment slot; left/right selects a stash item without changing the
loadout, Enter/South assigns it, and Delete/West clears the selected slot.
Mouse selects an item on the first click and attempts assignment on the second.
Select Refresh and Enter/South to request fresh data. Reverting all bindings
to the last confirmed loadout clears the unsaved indicator.
Stash capacity is shown only when supplied by the profile; each stash instance
uses one slot, and equipped items already in the stash are not counted twice.
Deployment risk policy is explicitly unavailable because the current service
does not provide it. The side controls clear, refresh or
save. Back and refresh require a second confirmation before discarding unsaved
edits; a submitted save can still complete on the service after leaving.
While a save is pending, the first Back explicitly warns that leaving cannot
cancel it. Repeated confirm/navigation input does not replace the waiting message.
External profile providers must return the same authoritative confirmation
contract; providers that do not may save remotely but remain unconfirmed here.

An approved appearance provider may call
`SetCharacterPreviewAppearance(AccountId, Mesh, AnimationClass)` on the local
frontend HUD and `ClearCharacterPreviewAppearance()` when that binding expires.
The local, non-replicated capture renders only its collision-disabled skeletal
mesh and is destroyed with the HUD. The preview is shown only when its supplied
account matches the loaded profile; the provider is responsible for resolving
that account and approved appearance, and must clear stale bindings. No such
provider or approved mounted mannequin exists yet; the UI explicitly shows
the preview as unavailable. Rendering, lighting, animation, asset dependencies
and appearance identity require Unreal runtime and cook validation.

Enter requests acceptance of the selected mission; F5 / gamepad north refreshes
provider views. Acceptance reuses an account-scoped persisted idempotency key.
Only a matching authenticated response with a typed acceptance receipt and
replay flag confirms an acceptance or domain denial. HTTP success alone does
not imply acceptance. Ambiguous failures and malformed responses retain the
same retry key; the provider view is marked potentially stale. After a
confirmed receipt and local journal cleanup, refresh before another request.
While this HUD exists, a submitted unconfirmed acceptance is retained with its
account, provider, mission and exact key. Refresh the original provider view
and press Delete/West or the retry button twice to retry it, even if the latest mission availability
or probation has changed. The server independently checks the request, so a
retry may still commit or be denied; neither implies the earlier outcome.
Other new acceptance attempts are blocked until the tracked request is
confirmed and its key cleaned up. HUD replacement or restart loses this
in-memory retry binding: Core retains the key, but exposes no read-only pending
acceptance discovery interface to this UI. Recovery across restart remains an
integration dependency.
Both acceptance and loadout save carry the displayed account as a server-checked
precondition; requests do not treat it as authority. Provider, identity, or
key-store failures remain visible and do not produce fabricated success.
The mission page independently requests the authenticated
`/v1/profile/security-incidents` state for the same account. Active probation
shows the suspended mission-acceptance effect and later-started-raid extraction
recovery; cleared means only that probation is not active as of the response.
Unknown, stale, malformed, or unavailable responses never imply clearance.
The server checks each acceptance independently; external providers may be
unavailable, and raid admission/extraction are not blocked by this UI.
Mission-provider payloads now retain the existing `available` and
`unavailable_reason` fields for each mission. An unavailable mission disables
acceptance and shows the service reason code; active probation from the
security profile also disables acceptance locally as presentation-only guard,
while the server remains authoritative. Unknown/loading probation does not
become cleared and does not bypass the server's independent probation check.
External provider views predating these fields remain visible. Missing
`available` is displayed as unknown and acceptance is disabled; it is never
inferred as available. Supplied `available` must be a Boolean and a supplied
`unavailable_reason` must be null or non-empty text. An explicit false with no reason
is shown as an unspecified provider-unavailable state.
Refresh after settlement to check confirmed recovery; extraction state alone
does not establish that probation cleared.
During a raid, a successful owner/session-bound interaction with a configured
living civilian provider opens its mission view without travel. The view
requires the authenticated service response's provider ID and each mission's
provider ID to match the actor's replicated provider ID. Missing or changed
identity or interaction session fails closed. Back closes the overlay and releases gameplay input;
requests already submitted may still complete. Provider spawn and interaction
depend on approved imported assets and server composition, and remain
unvalidated until runtime testing. The title mission view explicitly reports
world-provider availability as unknown; a successful service response does
not prove that a shipboard NPC was spawned.
In an active raid the HUD displays only matching raid-scoped replicated provider
readiness. Presence is not proof of player access or service availability.
Interaction range and line of sight are checked by the server at the interaction
request, not continuously during the open view or at mission acceptance. There
is no server-issued proximity capability for later acceptance.
Online admission remains unavailable until its authenticated authority path
is implemented. Local map travel requires a trusted server composition to call
`StartLocalRaidForParticipant`; the UI never supplies weapon identities or
authority policies.
Raid selection also retains the authenticated profile response as a staging
snapshot and displays its saved loadout revision, supported-slot bindings,
stash count and service catalog names when available. Missing names remain
explicit item IDs; missing slot data or capacity remains unavailable rather
than inferred. This is profile information only: local map travel does not bind
the displayed loadout, and it does not establish raid admission, asset readiness,
or mission-provider availability. The page labels online admission unavailable.
The profile snapshot is refreshed when the raid-selection page is entered or
refreshed; it is not a reservation or a promise that a later raid uses those
items.
The results view reads the owner-only finalized result on the locally possessed
pawn when its participant and raid identity are valid and match the current
raid. Missing, stale or unknown outcomes remain unavailable. Retained/lost-item
receipts are not exposed to the UI; refreshing a profile displays current
inventory, not a reconstruction of loot retained from the raid. Outcome
delivery also depends on the pawn remaining locally possessed through results.
The primary menu supports mouse, keyboard and gamepad navigation; graphics
settings remain keyboard/gamepad only. Touch, screen-reader semantics,
localization and remappable menu controls are not provided. Mouse coordinates,
focus, small viewports and split-screen require runtime validation.

The native raid game mode selects `AProximaRaidHUD`; a map or game-mode override
must preserve that selection. No UI asset or additional module is required. The HUD reads the
local controller's possessed pawn and the replicated `AProximaGameState` each
draw, so late replication and pawn changes are picked up. The pawn must have replicated
`UProximaHealthComponent` and `UProximaExtractionComponent` components, set up
and initialized by their owning systems on the server. Missing sources are
shown as awaiting state, not as success.

The UI shows raid phase, local extraction state, local health/elimination, and
the local weapon's replicated status and loaded ammo when available.
Weapon state and loaded rounds do not authorize a shot; firing is checked by the
server. Negative ammunition and unavailable components are not shown as empty.
The owner's stance is labeled local prediction on a client, or server state when
the local pawn has authority; a correction may change the predicted stance.
If an action reports unavailable durable ammunition authority, the HUD explains
that combat is unavailable; this does not assert that a weapon is ready.
An owner-only retained reload operation ID is shown as unresolved, including
after a pending cancellation response. It does not prove a service request,
durable state, a committed or rejected result, or restart recovery.

The selected stash item's description comes from the authenticated catalog only
when its account and catalog identity match the profile. Catalog prose does not
establish that an item-use effect is implemented; descriptions may be truncated
to fit the display and are unavailable when the catalog omits them.
If the local character cannot resolve its camera origin, the HUD suggests
moving clear and notes that interaction or firing may be blocked. This is a
local warning, not a claim about the authoritative server's collision state.
It does not show endpoint availability or eligibility, hold progress, or
a participant result: the public APIs do not expose enough reliable,
player-scoped information for these. In particular, do not infer a player's
outcome from the global phase or from another participant's result. Zero health
without the replicated elimination flag is treated as awaiting initialization;
the health API does not expose an initialization flag. Settling is displayed as
unconfirmed; a stopped extraction can still have an ambiguous settlement.
The replicated extraction settlement reason is displayed only while the owner
is settling or marked complete. The HUD treats messages such as
`Settlement committed` or `inventory reconciliation remains unavailable`
as server feedback, not as a separate client-side guarantee or an inventory
receipt. Cancellation remains generic while there is no authoritative
settlement reason.
Extraction zones implement the interaction interface. A locally suggested
zone is only a preview; server validation decides whether a start or cancellation
is accepted. Interacting again with the same active zone requests cancellation
while starting or holding, not while settling. A successful interaction response
only acknowledges that interaction; it is not an extraction receipt. The HUD
does not manufacture a countdown, eligibility or a committed result.

## Interaction and loot

The HUD shows the local interaction component's current prompt, if any, and
labels it as a local target, not server authorization, alongside the latest
received interaction or loot response. The actual interact binding comes from
the character's active input configuration. Interaction feedback includes
the local actor name when available, not a persistent identity; overlapping
responses can arrive out of request order. "No prompt" does not assert
that a target is reachable or eligible. Feedback is cleared on pawn/component
changes and HUD teardown.

The local interaction component suggests a target with a camera trace. The
character's interact input requests a search when that target is a loot source,
or a normal interaction otherwise. `AProximaRaidHUD::RequestLootSearch` also
forwards to the component; dispatch does not mean the server accepted a search.
See `Player/README.md` for focus, collision and configuration requirements.

Search returns an owner-only view of item instance IDs, definition IDs and
quantities; it does not expose raid provenance or transfer history. The
interaction component keeps a client snapshot only after the matching server
response, and clears it on target/ownership changes or a server invalidation.
After searching, press **Tab** or gamepad **Back/View** to open the loot view.
Use **Up/Down** or the **D-pad** to select; press **Enter** or gamepad
**south** to explicitly request a take. **Escape**, gamepad **east**, Tab,
or Back closes the view. With native defaults, E or gamepad west searches the
focused source; an Enhanced Input config must map its interact action itself.
The view paginates around the selection and uses a textual `>` marker and a
dark background. It displays the latest server-confirmed snapshot, not an
authorization or reservation. It blocks gameplay input while open but does
not pause the raid. F1/Menu closes loot and opens graphics settings; loot
cannot open on top of graphics settings.
Closing the loot view directly or transitioning to a frontend/results screen
also releases the raid overlay's gameplay-input block.
Opening a UI modal cancels locally held run intent through the character's
normal movement prediction. Opening-frame input, release and re-possession
transitions still require runtime input-stack validation.

The HUD rechecks the snapshot and selected item before dispatch. Browse
invalidation clears selection but does not complete or discard an outstanding
take. Pending progress is neither success nor failure. For retryable progress,
close the view, search the same source again, reopen it and press take to retry
the original operation and item; the interaction component revalidates the
fresh snapshot. Duplicate input while awaiting a receipt is suppressed.
Ownership changes clear local presentation; an already dispatched operation
can still complete on the server. Source loss leaves the result unresolved.
Recovered operations are read from the current interaction session after
binding its update event; reopening or rebinding also reads its current
snapshot. A recovery count appears on the raid HUD, and the loot view lists
operation and item IDs, status and server reason. Use Left/Right or D-pad
Left/Right to page through multiple records. Pending and conflict are
unresolved; conflict requires server/operator reconciliation and is not
locally retryable. New takes for items with pending or conflicted recovery
are also blocked. Committed and rejected are terminal server notices.
An operation/item identity conflict is also nonterminal and blocks retry
until the operation is reconciled.
An empty recovery snapshot does not establish that recovery is complete or
that session synchronization has finished. Recovery presentation is cleared
on ownership change and is not a persistent client receipt history.
The server can invalidate or reject a view after it was rendered. A Blueprint
panel can also read `AProximaRaidHUD::GetLootRecoveryUpdates` or
`AProximaRaidHUD::GetLootSnapshot` and use
`RequestLootTake` with a visible index; neither UI chooses a destination.
The server checks the issued snapshot token, item
membership, current access, raid eligibility and observed reach, then resolves
the participant's assigned primary inventory destination and delegates the
atomic transfer to Inventory.

The server invalidates browsing immediately on content mutation and
authority/session rotation, and on its next interaction tick after access, raid
eligibility, observed range or line-of-sight changes. UI must treat an
invalidation as clearing the snapshot, not as an empty but still-current
container. A received snapshot is not a reservation: the server repeats all
checks at take time and may reject it.

`AProximaGameMode::BootstrapAuthenticatedParticipant` configures the server
range and request budget, binds live-participant request/access/transfer
validators, and assigns a participant-owned 20-slot primary destination.
`InitializeLootOnServer` binds each source's access validator and requires its
item definition to be in the GameMode's server-authored allowlist. That list is
empty by default, and this checkout has no production map or loot placement;
the game composition must supply approved definitions and placed sources.
Map collision and targeting must make the selected source reachable under the
server's range and line-of-sight checks. No client-selected range, participant
identity, item grant, or destination is authoritative.

The Canvas view has no screen-reader semantics, mouse/touch support, control
rebinding, localization, user text scaling, or approved platform glyphs. It
may scale down on small viewports. It requires a rendering local client and
the same visible-HUD, font and input-stack prerequisites as the graphics
menu; debug HUD hides it. Test higher-priority input owners, focus loss,
split-screen, Enhanced Input, gamepad navigation and display sizes before
release. Queued opening-frame input may still reach gameplay.

## Guard warning

An anonymous, non-spatial text warning is intentionally allowed when the
targeted player cannot see the guard. `UProximaThreatWarningComponent` sends
only an owner-only boolean on the targeted character; the server aggregates
overlapping sources and does not replicate their identity, number or position.
The HUD binds only its locally controlled character, reads the current value
after binding, and clears/rebinds on possession or component changes. It unbinds
on HUD teardown. The warning uses text and a high-contrast background rather
than color alone; screen-reader narration is not provided.

The guard must be configured and the character must be replicated and owned by
its player controller, as described in `AI/README.md`. The warning is not a
guaranteed minimum notice: replication may arrive late or coalesce a short
signal. Neither absence of the cue nor its disappearance proves safety.

To validate, restore the pinned Unreal Engine submodule (access requires an
Epic-linked account with fork access and license acceptance), set up/build
Unreal Engine 5.8 and its Windows C++ toolchain, and build the editor target:

```powershell
& '.\UnrealEngine\Engine\Build\BatchFiles\Build.bat' proximaEditor Win64 Development "-Project=$PWD\proxima.uproject" -WaitMutex
& '.\UnrealEngine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe' "$PWD\proxima.uproject" -unattended -nop4 -NullRHI '-ExecCmds=Automation RunTests Proxima.UI' '-TestExit=Automation Test Queue Empty'
```

Then run a dedicated-server session with at least two clients, configured pawn
components and extraction zones. The dedicated-server target still needs to be
built, and a test map with those integrations is an additional prerequisite. Verify delayed
replication, pawn replacement, phase/health/cancellation/completion changes,
and that each client sees only its own pawn status. Test initial warning state,
overlapping sources, occlusion, unrelated players, possession changes and
teardown with two clients. Also test target selection, search approval/denial,
stale responses, take contention and inventory ownership using two clients.
`Proxima.UI.InteractionBinding`, `Proxima.UI.GraphicsSettings.InputLifecycle`
and `Proxima.Player.Input.NativeDefaults` include loot selection, invalidation,
input-stack and native gamepad-interact cases; the input-stack test skips when
rendering is unavailable. These additions have not yet been run in Unreal.
`Proxima.UI.LoadingScreenIntent` covers source-world and destination matching,
one-shot consumption and invalid inputs at source level. It does not test the
MoviePlayer, Slate rendering, actual travel, failure handling or admission.
The loading-screen implementation and test have not been built or run.
Additional integration is
needed for a player-scoped finalized-result/identity API and authoritative
availability/eligibility UI; neither is implemented by this HUD.

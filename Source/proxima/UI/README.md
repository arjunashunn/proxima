# First-raid native HUD

The HUD also owns a local graphics settings menu. Controls, persistence,
input-stack interaction, testing prerequisites and accessibility limitations
are documented in `Player/PLAYER_SETTINGS.md`. It does not pause the raid.

The native raid game mode selects `AProximaRaidHUD`; a map or game-mode override
must preserve that selection. No UI asset or additional module is required. The HUD reads the
local controller's possessed pawn and the replicated `AProximaGameState` each
draw, so late replication and pawn changes are picked up. The pawn must have replicated
`UProximaHealthComponent` and `UProximaExtractionComponent` components, set up
and initialized by their owning systems on the server. Missing sources are
shown as awaiting state, not as success.

The UI shows raid phase, local extraction state, local health/elimination, and
the local weapon's replicated status and loaded ammo when available.
It does not show endpoint availability or eligibility, hold progress, or
a participant result: the public APIs do not expose enough reliable,
player-scoped information for these. In particular, do not infer a player's
outcome from the global phase or from another participant's result. Zero health
without the replicated elimination flag is treated as awaiting initialization;
the health API does not expose an initialization flag. Extraction cancellation
is intentionally generic because its reason replicates separately.

## Interaction and loot

The HUD shows the local interaction component's current prompt, if any, and
the latest generic interaction or loot response. "No prompt" does not assert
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

The HUD rechecks the snapshot and selected item before dispatch, waits for a
matching response while the view remains current, and clears the pending state
and selection on invalidation or ownership change. An already dispatched
request can still complete on the server. Close and search again if the view
expires; a server rejection is not a transfer.
The server can invalidate or reject a view after it was rendered. A Blueprint
panel can also read `AProximaRaidHUD::GetLootSnapshot` and use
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
Additional integration is
needed for a player-scoped finalized-result/identity API and authoritative
availability/eligibility UI; neither is implemented by this HUD.

# First-raid native HUD

The native raid game mode selects `AProximaRaidHUD`; a map or game-mode override
must preserve that selection. No UI asset or additional module is required. The HUD reads the
local controller's possessed pawn and the replicated `AProximaGameState` each
draw, so late replication and pawn changes are picked up. The pawn must have replicated
`UProximaHealthComponent` and `UProximaExtractionComponent` components, set up
and initialized by their owning systems on the server. Missing sources are
shown as awaiting state, not as success.

The UI shows raid phase, local extraction state, and local health/elimination.
It does not show endpoint availability or eligibility, hold progress, ammo, loot contents,
or a participant result: the public APIs do not expose enough reliable,
player-scoped information for these. In particular, do not infer a player's
outcome from the global phase or from another participant's result. Zero health
without the replicated elimination flag is treated as awaiting initialization;
the health API does not expose an initialization flag. Extraction cancellation
is intentionally generic because its reason replicates separately.

## Interaction and loot

The HUD shows the local interaction component's current prompt, if any, and
the latest generic interaction or loot response. "No prompt" does not assert
that a target is reachable or eligible. Feedback is labelled as the last
response, not the current target's state, and is cleared on pawn/component
changes and HUD teardown. The HUD never reads loot container contents.

The local interaction component suggests a target with a camera trace. The
character's interact input requests a search when that target is a loot source,
or a normal interaction otherwise. `AProximaRaidHUD::RequestLootSearch` also
forwards to the component; dispatch does not mean the server accepted a search.
See `Player/README.md` for focus, collision and configuration requirements.

The owner-only search response does carry authorized item snapshots, but the
interaction component invalidates pending responses on selection changes, but
exposes no current-target getter or target-change notification, and inventory
exposes no local approved destination-container selection. Consequently this HUD
does not display snapshot items or offer a take action. The server remains the
sole authority for search and transfer. A usable loot panel needs an approved
owner-scoped selection, snapshot and destination lifecycle.

Integration must also configure a positive server interaction range, the loot
source and its access validator, the participant request validator and inventory
policy; their defaults fail closed. Map collision and targeting must make the
selected source reachable under the server's range and line-of-sight checks.
The HUD does not predict those checks or grant items.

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
Additional integration is
needed for a player-scoped finalized-result/identity API and authoritative
availability/eligibility UI; neither is implemented by this HUD.

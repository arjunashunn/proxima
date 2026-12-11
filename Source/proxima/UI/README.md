# First-raid native HUD

Select `AProximaRaidHUD` as the HUD class in the active raid game mode, for
example by setting `HUDClass = AProximaRaidHUD::StaticClass()` in an approved
game-mode subclass and selecting that game mode for the map. This is not wired
automatically. No UI asset or additional module is required. The HUD reads the
local controller's possessed pawn and the replicated `AProximaGameState` each
draw, so late replication and pawn changes are picked up. The pawn must have replicated
`UProximaHealthComponent` and `UProximaExtractionComponent` components, set up
and initialized by their owning systems on the server. Missing sources are
shown as awaiting state, not as success.

The UI shows raid phase, local extraction state, and local health/elimination.
It does not show endpoint availability or eligibility, hold progress, ammo, loot,
or a participant result: the public APIs do not expose enough reliable,
player-scoped information for these. In particular, do not infer a player's
outcome from the global phase or from another participant's result. Zero health
without the replicated elimination flag is treated as awaiting initialization;
the health API does not expose an initialization flag. Extraction cancellation
is intentionally generic because its reason replicates separately.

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
components and extraction zones. A dedicated-server target/build and a test
map with those integrations are additional prerequisites; this project currently
contains only game and editor targets. Verify delayed
replication, pawn replacement, phase/health/cancellation/completion changes,
and that each client sees only its own pawn status. Test initial warning state,
overlapping sources, occlusion, unrelated players, possession changes and
teardown with two clients. Additional integration is
needed for a player-scoped finalized-result/identity API and authoritative
availability/eligibility UI; neither is implemented by this HUD.

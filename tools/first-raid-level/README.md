# First raid: generation-ship graybox authoring

This is **authoring input**, not a finished level or playable raid. No `.umap`
has been generated or tested. Coordinates are provisional centimeters in one
enclosed shipboard worksite, not a planet. Cubes, text and lights are interim
graybox, not production art. Gravity, ownership, pressure and ship location
remain undecided.

## What is authored

`layout.json` is the single source for the deck, screens and placements.
`author_level.py` creates `/Game/FirstRaid/Maps/L_FirstRaid_Graybox` using
engine cubes, a roof, lights, signs, one PlayerStart, navigation bounds, native
guard/loot/extraction actors, and TargetPoints for the nook and patrol. It
refuses to overwrite an existing map. The two loot cubes are attached to their
native loot actors and block visibility so the existing local target trace can
resolve through the attachment chain; the guard representation is noncolliding
and attached to the native guard. These are not approved models or item types.

```
       north / service side
  ENTRY ===== SCREENED SERVICE LOOP ===== SALVAGE -- SERVICE RETURN
    |           openings     |                 |
 VESTIBULE -- NOOK --- EXPOSED APRON ---- PRIMARY BAY
                           |          |
                       GUARD POST   APRON RETURN
       south
```

`GuardPatrolEast` and `GuardPost` are proposed center positions, not an
installed patrol. The service loop is separated from the apron by screens with
wide openings. The floor is 3,600 × 2,400 cm; dimensions, 50 cm clearance,
one spawn, 200 cm endpoint preview radius and lighting are test inputs, not
approved balance or an agent profile. Both endpoints are alternatives inside
the ship; neither implies travel off it.

## Run only after the shared engine compilation has finished

The commands below are PowerShell, using the existing shared engine checkout
and this isolated worktree. They are **not executed by this delivery**. The
uncommitted `ue-dev` compiler fixes have been merged here but require build
verification and reconciliation with ongoing changes in that worktree.
First the editor target needs a successful project build in this worktree.
`-NoEngineChanges` makes UnrealBuildTool reject engine build actions;
do not bypass it while this engine is shared.

```powershell
Set-Location 'C:\Users\arjunas\.copilot\session-state\f5d536e2-8187-48e0-b53f-c815c57cb0b1\files\first-raid-integrated'
$Engine = 'C:\Users\arjunas\Documents\repos\proxima\proxima-swarm\UnrealEngine'
$Project = Join-Path (Get-Location) 'proxima.uproject'
$Script = Join-Path (Get-Location) 'tools\first-raid-level\author_level.py'
& "$Engine\Engine\Build\BatchFiles\Build.bat" proximaEditor Win64 Development "-Project=$Project" -NoEngineChanges -WaitMutex
if ($LASTEXITCODE -ne 0) { throw 'Editor target build failed; do not generate the map.' }
& "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$Project" "-ExecutePythonScript=$Script" -ScriptErrorsAreFatal -unattended -nop4 -nosplash -NullRHI -NoSound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw 'Editor authoring failed; inspect the log and partial map.' }
```

Check the editor log for `FIRST_RAID_GRAYBOX_SAVED`, and independently open
the map to verify all actors. A Python error can leave a newly created but
partial map; do not treat its existence or the process exit code alone as
success. After inspection, remove only that generated partial level if a retry
is desired. The script never updates an existing level.

Build Paths in the editor after generation, save the resulting level and nav
data, and test the dedicated-server navigation configuration. The bounds volume
is not a built navmesh. Check the agent's real radius, height, center offset,
obstacle channel, paths and sweeps: the 2D preflight is not a substitute.
Editor APIs, attached mesh collision, lighting, text orientation, spawn
clearance and the authored map have not yet been exercised in Unreal.

## Required authoritative integration; deliberately fail closed

* `AProximaGameMode` creates a raid ID on BeginPlay, but admission needs
  `BootstrapAuthenticatedParticipant` and its server-owned authenticated
  participant, weapon, shot and extraction policies. It also requires at least
  one configured endpoint. Do not bypass these checks for the map.
* Both native `AProximaExtractionZone` instances have distinct IDs and a
  provisional radius but **zero hold and unavailable**. The raid owner must
  approve endpoint count, timing, eligibility and availability; set the actual
  trigger radius/hold and server availability under that contract. A zone is
  not an extraction outcome by itself.
* `AProximaLootSource` has no editor-authored item or access policy. After a
  real raid ID exists, server composition must supply a unique item instance,
  approved definition, quantity and provenance to `InitializeLootOnServer`,
  and bind `SetLootAccessValidator`. Also provision participant inventory and
  positive interaction range. No values here grant an item or access.
* `AProximaGuardActor` defaults to inactive, collisionless and unconfigured.
  Supply a real raid and weapon identity, approved combat/trace values and all
  four server delegates to `ConfigureGuard`. For patrol, supply `GuardPost`
  and `GuardPatrolEast` in guard-center coordinates, plus approved nav profile,
  offset, speed, acceptance, pause and obstacle trace channel. Read
  `Source\proxima\AI\README.md`: missing/partial paths or a blocked sweep stop
  the patrol. Its presentation is a graybox cube, not a replicated AI state UI.
* Input/loadout, raid activation, authoritative outcome and settlement remain
  owned by their systems. No item definitions, authentication policies,
  balance values, rules for planet-side play or invented server approvals are
  provided here.

## Validation

From the worktree root, with any installed Python 3:

```powershell
python -B -m unittest discover -s tools\first-raid-level -p 'test_*.py' -v
python -B tools\first-raid-level\validate_layout.py
```

The grid preflight checks conservative 2D clearance, direct and loop routes,
marker reachability, proposed sightlines and bounds. It cannot validate Unreal
collision, actual nav paths, player sight height, endpoint overlaps, networking,
server authority, performance, or playability. The unit tests mutate walls and
markers to check failure paths. After map generation, perform and record the
client/server checks in `docs\design\FIRST_RAID_LEVEL_BRIEF.md`, including
guard traversal and recovery, both routes, loot and extraction under real
server policies, occlusion, cancellation, concurrency and multiplayer cues.

# Ship-interior raid layouts

## Latest visual and icon probe

### Capsule, floor and sightline study

The reflected-art sandbox was reloaded without saving or promoting any map.
`result-study-verify-9.json` and `processes-study-verify-9.log` under
`editor-sandbox\art-full-reflected` record the final successful probe;
attempts 2–4 record earlier Python API errors and are not passing evidence.
The result pins the catalog, parsed layouts and collision-probe hashes; reload
verification checks every study tile's mesh, transform and collision profile,
and every study marker's label and position against the layout.
Capsule/line queries were calibrated against both the deck and clear space.
Across the three studies:

* 44 marker positions had clear standing-capsule overlaps; paths to all
  markers and openings, 13 opening crossings, and the proposed civilian and
  guard segments passed 87 route checks. The stationary capsule is radius
  42 cm, half-height 96 cm, projected 1 cm above the deck; it is not an
  actual spawned player or a test of variable component scale.
* 2,694 floor-support samples along those routes (including repeats) passed;
  samples are at most 100 cm apart, not continuous support certification.
* Each of 12 loot/extraction markers has at least one unobstructed
  150 cm approach with a clear sampled sightline from 160 cm above the deck.
  The approach is connected by capsule sweeps to the proposed spawn route.
  At each of the six extraction markers, all four sampled approaches put
  the capsule center approximately 150.03 cm from the authored zone root,
  within both the catalog's 250 cm interaction range and its 250 cm sphere.
  These radii and the eight-second hold are checked against the exact
  marker-keyed catalog endpoint binding.

These are static WorldStatic study meshes and open apertures, not native
door/frame actors. Sphere-center inclusion does not prove component overlap,
and the zone's proposed overlap-based focus has not been run. No baked or
dynamically rebuilt navmesh, movement physics, trusted player view origin,
target collision, gameplay policy, dynamic obstacle, input, hold or actual
interaction was tested. The sightline probes do not prove loot or extraction
usability. The authorer uses Unreal Python's `available` spelling for native
`bAvailable`. After saving each future authored level, the authorer reloads
it and fails unless all marker-bound extraction zones retain their endpoint,
tags, location, disabled state, radius and hold, implement the interactable
interface, and expose a root sphere with query-only WorldDynamic collision,
Pawn overlap, the standard non-Pawn channels ignored and overlap events
enabled. A failed post-save check leaves a saved map that must be quarantined,
not promoted. These checks are offline-mocked only for Proxima: the current
native module is unavailable, so no actual zone or saved gameplay map has been
authored or validated.

## Build and generate the level

Run these PowerShell commands from the project root after preparing the pinned
engine as described in the project README. The integrated gameplay build and
authoring script have not yet been verified. Do not run concurrent builds
against the same engine checkout.

```powershell
$Engine = Join-Path (Get-Location) 'UnrealEngine'
$Project = Join-Path (Get-Location) 'proxima.uproject'
$Script = Join-Path (Get-Location) 'tools\first-raid-level\author_level.py'
& "$Engine\Engine\Build\BatchFiles\Build.bat" proximaEditor Win64 Development "-Project=$Project" -NoUBA -MaxParallelActions=2 -WaitMutex
if ($LASTEXITCODE -ne 0) { throw 'Editor target build failed; do not generate the map.' }
& "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$Project" "-ExecutePythonScript=$Script" -ScriptErrorsAreFatal -unattended -nop4 -nosplash -NullRHI -NoSound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw 'Editor authoring failed; inspect the log and partial map.' }

## Build verification

The generic Engine reflection probe in `editor-sandbox\reflection-api-4`
verified the relevant built-in sphere getters, channel/response enum names,
and positive/negative interface queries with stock Engine objects only. It
does not validate the Proxima zone. An earlier failed reflection probe used
the incorrect `CollisionResponse` struct instead of the exposed
`CollisionResponseType` enum; both logs are preserved.
Trace result calibration fails closed, and
verification errors or failed checks preserve evidence and fail the run.
The process monitor saw no build or shader worker, although sampling can miss
short-lived processes. No concrete static-geometry defect was found.

Re-run only under the existing no-build authorization, preserving prior results:

```powershell
.\tools\first-raid-level\run_content_probe.ps1 -Mode verify -ProbeName art-full-reflected -GeometryStudy -UseImportedKit -Attempt 10
```

### Rendering and icons

The real-RHI viewport attempt in `editor-sandbox\art-full-reflected` exited
before its experimental `visual_study.py` ran: the Editor asserted
`AllowShaderCompiling()` in `MaterialShader.cpp:3222` with
`-NoShaderCompile`. See `editor-visual-verify-1.log` and
`processes-visual-verify-1.log`. No screenshots or visual review were
produced; the capture script is untested. Do not remove the no-compilation
restriction to work around this. The sampled process monitor observed no
build or shader worker, but sampling can miss short-lived processes.

The isolated icon create probe `editor-sandbox\icons-source-lock-1` failed
on the first texture because this Editor's Python enum did not expose
`TextureCompressionSettings.TC_USER_INTERFACE2D`. The sandbox may contain
partial imports and must not be reused. See its `editor-icons-create-1.log`
and `processes-icons-create-1.log`. After the content owner corrected the
importer, a fresh `editor-sandbox\icons-source-lock-2` created and reloaded
11 textures in separate Editor processes. Its `result-icons-create.json` and
`result-icons-verify.json` record the pinned manifest and mappings; the probe
checked 256 × 256 dimensions, sRGB, alpha-not-disabled, `TC_EDITOR_ICON`
compression and UI texture group. Process sampling observed no compiler or
build, but cannot exclude short-lived processes. These sandbox assets are not
approved production textures; rendered alpha, UI appearance, cook and runtime
behavior remain unverified.

The revised 1.2.0 icon manifest was also imported and independently reloaded
in fresh `editor-sandbox\icons-source-lock-3`. The two
`result-icons-{create,verify}.json` files pin manifest SHA-256
`7eb939c97da4be65da4fe3a4f4574fb7aecde23a6b22c4b4c413a20cec8ecaa7`
and record 11 mappings. The owner reports a source visual gate for the revised
transit icon only; this does not approve any production rendering, other icon,
runtime behavior or cooked asset.

The source of truth for the three proposed ship-interior raid footprints is
`content/ship-layouts/`:

| Area ID | Unreal package | Spatial identity |
|---|---|---|
| `ship_maintenance_bay` | `/Game/ShipLayouts/Maps/L_MaintenanceBayRaid` | Open work apron, screened service loop, separated return routes |
| `ship_transit_concourse` | `/Game/ShipLayouts/Maps/L_TransitConcourseRaid` | Long transfer route, parallel service passage, offset cargo alcoves |
| `ship_reclamation_plant` | `/Game/ShipLayouts/Maps/L_ReclamationPlantRaid` | Staggered process cells, cross-passages, peripheral service route |

These are explicitly ship interiors; there are no planetary layouts or
engine-default map fallbacks. Layout coordinates are centimeters. Each JSON
file supplies a floor footprint, blocking wall placement, real door apertures,
spawn/guard/patrol/loot/extraction markers, navigation bounds, and the agreed
map path. Geometry tests model doors as open apertures; they do not prove a
native door's behavior or a generated Unreal navmesh.

## Offline tests

Run the focused geometry suite from the repository root with Python 3:

```powershell
python -B -m unittest discover -s tools\first-raid-level -p 'test_*.py' -v
```

In the current workspace, the system Python launcher is unavailable; the
pinned engine's bundled standalone interpreter can run the same offline tests:

```powershell
.\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -B -m unittest discover -s tools\first-raid-level -p 'test_*.py' -v
```

These tests check ship map IDs/packages, 2D floor clearance and connectivity,
route markers, opening clearances and reachability, separated extraction placements, and
meaningful footprint differences. Tiling tests also cover unscaled transforms,
per-record box coverage and seams, preservation of existing corner overlaps,
door apertures, 25 cm infills, and 200/250 cm cover. They do not invoke Unreal,
compile, bake navigation, test collision channels, or claim a playable raid.
`author_level.py` also refuses to author while runtime contracts are unresolved
or server loot/NPC composition is incomplete or unverified. Reachable objective marker
centers do not prove interaction range, Visibility traces, extraction overlap,
or usable server configuration.
Each layout budgets at least 63 cm from the capsule center to blocking geometry
(42 cm radius plus 21 cm margin, or 126 cm total corridor width) and 600 cm
floor-to-overhead clearance. The standing capsule requires about 192 cm
(96 cm half-height) before additional map/mesh margin.

## Unreal map authoring workflow

`author_level.py` is the data-driven Unreal Editor Python authoring entry point.
It validates all layout files and refuses to touch a level unless the compiled
`proxima` module exposes the required native actors and every gameplay-owned
map contract has been approved and populated. It never builds code and refuses
to overwrite existing packages. With prerequisites met, an editor operator may
select one area by passing `--area-id ship_maintenance_bay`,
`--area-id ship_transit_concourse`, or `--area-id ship_reclamation_plant`.
The intended workflow places approved structural meshes and native
`AProximaDoor`, guard, extraction, spawn, marker, and navigation-bound actors.
Loot positions are target-point markers only, not spawned loot. Actor tags
`ShipLayout.<area_id>` and `ShipMarker.<marker_name>` form
the stable locator contract for server composition. Marker-keyed catalog IDs
are cross-checked before authoring; `ShipCatalog.<kind>.<id>` tags are
diagnostic only and do not replace server-side catalog resolution.
Unreal's navigation data
must still be built and verified for the server after authoring; a bounds
volume is not a baked navmesh.

The generation workflow requires all of the following before an Editor session:

1. A prebuilt project module whose version has been verified to contain
   `AProximaDoor`, `AProximaGuardActor`, and
   `AProximaExtractionZone`. The current `Binaries\Win64\UnrealEditor-proxima.dll`
   is baseline output predating the latest actor sources; the authoring script
   does not invoke a build.
2. An approved source-controlled door mesh asset with its pivot at the hinge.
   The exact source import targets are
   `/Game/ShipArt/Doors/SM_ShipDoor_Leaf.SM_ShipDoor_Leaf` and
   `/Game/ShipArt/Doors/SM_ShipDoor_Frame.SM_ShipDoor_Frame`, with source under
   `content/ship-art/doors`. The leaf is 296 × 8 × 396 cm at the hinge origin;
   the frame bounds are X[-12,12], Y[-16,316], Z[0,416]. The native actor
   supplies explicit leaf/frame collision boxes; frame box centers are
   `(0,-8,200)`, `(0,308,200)`, `(0,150,408)` with half-extents `(12,8,200)`,
   `(12,8,200)`, `(12,166,8)` respectively. Both mesh components have collision
   disabled. The door class implements `IProximaInteractable`,
   replicates server-owned open/close state, and blocks Visibility/Pawn through
   its hinge box while closed. Draft OBJ sources exist and pass the offline
   bounds/winding/UV/open-position validator, but are not approved, visually
   reviewed, or collision-validated. An isolated leaf import was interrupted
   before verification; the frame import did not complete. Import axis, scale, and pivot
   still require UE verification. Per the movement owner, `AProximaDoor`
   supplies three root-attached QueryAndPhysics boxes for the frame jambs/header
   and disables `DoorFrameMesh` collision; do not rely on autogenerated frame
   mesh collision. This remains unverified in Unreal. No engine cube is used
   as a door or loot target.
3. Content-owner-approved source-controlled deck, bulkhead, overhead, and
   cover module meshes under `/Game/ShipLayouts/Assets/`. The JSON contract
   must declare `collision_owner: "static_mesh_components"`, plus an approved
   entry for every required module keyed by mesh name in `modules`. Each entry
   specifies its exact package path, `base_size_cm`, `content/ship-art/kit/`
   source path, `owner_approved: true`, and `collision_box_matches_bounds:
   true`. All entries are currently absent. The tool requires imported bounds
   centered on the pivot and one simple collision shape per asset; this count
   does not verify its type or shape, so the owner must verify the box.
   Each unscaled tile retains `BlockAll` on its own mesh component. The tool
   does not use Engine BasicShapes or generate graybox substitutes.
4. Raid-owner-approved endpoint IDs, positive radius and hold duration for
   the extraction zones. `extraction_endpoint_ids` must be a mapping from every
   extraction marker name to a distinct nonempty ID, rather than a positional
   list. The raid owner supplied provisional IDs, 250 cm radius, and 8 seconds
   hold, cross-checked against the version-pinned canonical shipboard catalog.
   Playtest and runtime validation remain pending. Authored zones start unavailable; server composition
   must validate the binding and activate them.
5. The raid startup owner must provide server-authored loot catalog,
   participant admission, weapon/shot, extraction eligibility, and guard
   policies. These runtime delegates cannot be serialized into map data.
6. AI/raid owners must supply the guard's stable NPC entity ID, actor config,
   real mesh/animation, and six server policies, approved loot/corpse-drop catalog, durable corpse-custody
   consequence provider, and a playable startup contract. The JSON tracks
   these as unresolved fields and authoring fails closed while they are null.
7. Navigation must use a verified dynamic/rebuilding navmesh so the door's
   closed/open `UNavModifierComponent` changes are reflected in authoritative
   paths. `Config/DefaultEngine.ini` now specifies `RuntimeGeneration=Dynamic`,
   but actual server tile rebuilds and path changes remain unverified. A static
   navmesh is not accepted.

The existing gameplay contracts are fail-closed: a zone is usable only with a
valid ID, positive radius and hold, and availability; `AProximaGameMode`
requires a configured endpoint and injected participant policies before
bootstrap; loot sources need authoritative item and access configuration;
guards remain inert until server-configured. Map placement alone does not
provide those runtime policies or constitute a playable raid.
The source helper in `Source/proxima/AI/ProximaNpcEncounter.h` can resolve
`GuardPost` and `GuardPatrolEast` using the intended unique actor/target-point
tags. The local raid source invokes catalog encounter composition with policies;
the authored guard records remain disabled pending approved presentation assets.
Civilian post-anchor and waypoint markers are now authored as prototype
spatial data only. No generated map or runtime invocation has been verified.
`ProximaLootInteractionTarget` was never implemented; the current native
`AProximaLootSource` is recognized directly by the interaction component.
The catalog and service now describe static loot by map and marker, but this
does not establish server-side in-world source composition or runtime access.
Raid source now resolves each unique tagged loot `TargetPoint`, opens its
service-backed custody and spawns a loot source initialized from the durable
snapshot. The helper, access and custody behavior remain uncompiled and
runtime-unverified.
The tool therefore places only spatial loot markers and explicitly refuses to
author a playable map until real server composition is implemented and verified.
Per the movement owner, door sweeps now check mutually blocking query-enabled
geometry and actors. Nearby mutually blocking PhysicsOnly primitives are
checked conservatively; scan or slice budget exhaustion fails closed. Use
QueryAndPhysics for blocking simulated props.
For the default geometry, source-level estimates require independent wall
collision at local Y ≤ -7 cm on the hinge side and Y ≥ 300 cm at the far side.
The floor is tangent to the leaf at Z=0 and could block in Chaos. These bounds,
floor clearance, and the complete interaction require Unreal verification. The
`door_swing_clearance` map contract must remain null until tiled collision is
verified; the generator requires `verified_for_tiled_collision`.
No civilian actor or configured routine exists. `CivilianPostAnchor` and
`CivilianRouteNN` markers define a prototype route; raid composition must
spawn/tag the actor separately as `CivilianPost`, then call the AI helper with
valid waypoints, stable NPC ID, policy configuration, and mesh/animation.
Padded-box checks do not prove runtime nav, collision or visibility.

### Content-only final-package feasibility

A geometry-and-marker-only level at the final raid package path is **not**
compatible with the current startup contract. `ConfigureExtractionEndpoints`
requires each uniquely tagged endpoint to already be an
`AProximaExtractionZone`; a `TargetPoint` with the same tags is explicitly
rejected. Guard composition likewise requires a preauthored
`AProximaGuardActor` for an enabled guard. Doors are preauthored native
`AProximaDoor` actors; no runtime door-from-marker composition or mesh binding
is present. Loot has a distinct server spawn-from-`TargetPoint` path, and
civilians have a source-level spawn-from-anchor path, but neither supplies
the missing extraction or door composition.

The content-only sandbox intentionally loads no project native module; the
game's existing prebuilt DLL predates the current source and has not been
verified to expose the required classes. Authoring compatible final maps
therefore requires a verified native module with those classes, or a separately
implemented and validated runtime
composition contract that creates them before startup validation. Building
that module is currently prohibited; approved ship assets, door collision
and nav/runtime validation are also outstanding. The sandbox studies remain
separate, non-playable evidence; no inert marker substitute is written to the
real map paths and no existing map or source-class gate is bypassed.

## Current generation status

No `.umap` or `.uasset` is tracked. Draft door leaf/frame OBJ sources are now
present and pass `node tools/ship-art/validate-door.js` offline checks, but they
are not approved, visually reviewed, or collision-validated;
the editor must still verify import axis, scale, and pivot. The frame mesh
collision is disabled in favor of three native door box components, still
unverified in Unreal. Draft structural-kit OBJ sources now exist under
`content/ship-art/kit`; the offline validator passes, but import, collision,
visual review and approval remain outstanding. Eight wall lengths have 25 cm
remainders; the art owner supplied a draft 25 cm bulkhead end piece. The art
owner has agreed that structural meshes target `/Game/ShipLayouts/Assets/`,
while props, signs, and luminaires target `/Game/ShipArt/Kit/`. Paths remain
unpopulated. The generator now tiles these modules at unit scale; visual and
collision seams remain unverified in Unreal. Draft 250 cm-high cover modules
match reclamation's two records, pending Unreal import and validation. Their
existing boxes extend 25 cm below the deck, and this overlap is preserved
rather than certified. The art owner's
`node tools/ship-art/validate-kit-layout-fit.js` confirms all three layouts'
dimension arithmetic, including eight 25 cm infills; it does not verify actual
placements, door swings, collision, nav or appearance. The revised 30-mesh
draft kit passes offline bounds, winding and metric UV checks; six 512 px PBR
study sets are source images only. The optional bulkhead variants and visual-only
props have no map placement or gameplay binding. The detailed meshes/material
slots require performance profiling; no Unreal shading or art approval is
claimed. The local
UnrealEditor-Cmd binary exists, but the project `Binaries\Win64` contains only
baseline output: `UnrealEditor-proxima.dll` (404,480 bytes) and
`UnrealEditor.modules` (120 bytes), both last modified 2026-12-12 01:03.
The latest `ProximaDoor.cpp` and `ProximaCivilianActor.cpp` sources were
modified at 19:24 and 19:22 that day; the baseline DLL predates them and cannot
be assumed to expose those classes. A separate `ue-dev` DLL was not available
under this workspace to audit. An isolated content-only commandlet attempt was
made after authorization. Despite `-NoCompile -NoCompileEditor`, initial
startup launched `Build.bat -Mode=ValidatePlatforms` and an MSBuild `Scan` of
UnrealBuildTool; those processes were stopped. A retry used the engine source's
`-Multiprocess` guard for that startup call, but was also interrupted; neither
attempt produced a normal observed exit. The retry saved a leaf mesh and
material packages only in the isolated project's ignored `Content` directory.
The frame import was interrupted, and dimensions, pivot, material slots,
collision, appearance and native-class availability were not verified.
Interchange emitted repeated `Unknown keyword: s` OBJ warnings. No game map,
approved asset, or playable raid is claimed. Do not copy these partial imports
into the main game.

### SDK-validation investigation (source evidence, not a new Editor run)

`ShipDraft.log` records `Build.bat -Mode=ValidatePlatforms -OutputSDKs
-AllPlatforms`. Engine `Build.bat` calls `BuildUBT.bat`, which runs
`DotnetDepends.bat`; the observed child was `dotnet msbuild ... -t:Scan`.
`Engine/Source/Programs/Shared/UnrealEngine.CSharp.targets` defines `Scan` as
dependency hashing/CSV output, not compilation. After the scan,
`BuildUBT.bat` can run `dotnet build` and `dotnet publish` if its dependency
file differs or the UBT DLL is missing. We stopped it during the scan; logs
do not establish whether that conditional build would have run. The requested
`ValidatePlatforms` mode checks platform SDK status/versions rather than
building the game, though SDK setup can have side effects. Separately, the
successful draft leaf import did build static mesh data in the Editor.

`Engine/Source/Developer/TargetPlatform/Private/TargetPlatformManagerModule.cpp`
defines `UE_SKIP_UBT_SDK_SETUP=1` as an early return that skips this SDK
validation invocation; when AutoSDK is disabled, that source says it assumes
all platforms valid, not that SDKs were verified. This is a source-documented
candidate for a future isolated prebuilt-Editor run, not a tested guarantee
that no other code path can invoke a build. `-unattended` also bypasses the
interactive project recompilation block in
`Engine/Source/Runtime/Launch/Private/LaunchEngineLoop.cpp`; missing native
classes remain unavailable in a content-only project. An Editor Python
commandlet can import assets and save levels with prebuilt engine classes, as
the partial leaf import demonstrates; authoring actual maps has not yet been
verified. Do not run these commands or promote sandbox assets without further
authorization and explicit process monitoring.

### Authorized content-only probe (2026-12-12)

With explicit Editor authorization, a content-only sandbox imported the
current manifest-locked `SM_Bulkhead_25x600.obj`, checked its centered bounds,
saved an isolated level containing it, and reopened both in a fresh Editor.
The source-controlled probe is `content_probe.py`, the project template is
`ShipProbe.uproject.template`, and the sampled process monitor/launcher is
`run_content_probe.ps1`. No project C++ modules or game DLL were loaded.

For a newly authorized run, use a previously unused sandbox name:

```powershell
.\tools\first-raid-level\run_content_probe.ps1 -Mode create -ProbeName example
.\tools\first-raid-level\run_content_probe.ps1 -Mode verify -ProbeName example
```

The launcher sets `UE_SKIP_UBT_SDK_SETUP=1`, uses `-NoCompile`,
`-NoCompileEditor`, `-NoShaderCompile`, `-NullRHI`, and a local-only DDC
(`-DDC=(Local)`) at the shorter `editor-sandbox\ddc` path. It samples child
processes and stops observed compiler/build processes. Process-start event
subscription was denied, so sampling can miss short-lived processes; the
absence of observed compilation is not a proof that no process ran.
The Editor did generate static-mesh derived data. No UBT build, compiler,
MSBuild, or UAT process was observed in the successful sampled traces.

Local evidence is retained under the ignored
`editor-sandbox\source-repro\`: create and verify result JSON, command,
Editor/stdout/stderr/process logs, and the isolated `Content\Probe` `.uasset`
and `.umap`. Both runs exited zero. An earlier create failed because its
DDC path exceeded Unreal's 119-character limit; an initial reload failed
because the probe used an unavailable Python getter. Both attempts and
subsequent corrections are preserved under `editor-sandbox\safe-probe\`.
The original art owner's importer was not run for that initial probe. No
materials, collision, navigation, gameplay actors, lighting, or playable raid
were verified by it. Do not promote probe assets to the game.

### Geometry studies (reboot handoff)

The authorized `geometry_study.py` content-only run saved three **non-playable**
geometry-study `.umap` files and 13 structural `.uasset` files under the ignored
`editor-sandbox\ship-geometry\Content\GeometryStudy`. They are not the gameplay
map packages and have no native doors, loot, guard, extraction, lighting or
navigation bake. The separate gameplay authoring gates remain unchanged.
Create attempt 2 and a fresh reload/verification attempt 1 both exited zero:
456, 682 and 686 placed mesh tiles for maintenance, transit and reclamation,
respectively; all 13 meshes had expected bounds and one reflected
full-bounds collision box. All reloaded tile collision profiles were `BlockAll`.
This is not physical collision, player movement or navmesh validation.

The first import attempt failed because the mesh editor subsystem was not
loaded; explicitly loading `StaticMeshEditor` before accessing its subsystem
resolved that failure. Logs and JSON are in `editor-sandbox\ship-geometry`.
Sampled process traces observed no UBT build or compiler but may miss
short-lived processes. An additional reload/line-trace attempt 2 was stopped
during Editor startup for reboot. Do not promote the studies or call them playable.

### Reflected draft kit and studies (2026-12-13)

The art owner's sandbox-capable importer was run in the separate, initially
empty `editor-sandbox\art-full-reflected` project. Its first two earlier
attempts in other sandboxes failed closed on UV-channel checking and reversed
OBJ door Y bounds; the art owner corrected the source/render UV check and
introduced source-locked reflected-Y, reversed-winding OBJ intermediates.
The corrected import and a separate fresh reload both exited zero. All 71
draft assets (18 textures, 21 materials, 32 meshes) reloaded; mesh bounds,
UV channel counts/index, material slots/bindings, and simple-collision box
metadata matched the importer contract. See `editor-art-create-1.log` and
`editor-art-verify-2.log`, plus their process logs and result JSON. Neither
the importer checks nor this report certify UV layout, normals, texture
shading, visual fidelity, collision behavior or asset approval.

Three geometry-only maps were authored and reopened in that same sandbox
using the corrected imported structural kit, with 456 maintenance, 682 transit
and 686 reclamation tiles. In-editor WorldStatic overlap samples found floor
collision at all 44 marker points and no collision in 13 small boxes at door
aperture centers. These are point samples, not capsule clearance, door swing,
line of sight, walkability, navmesh or end-to-end gameplay validation.
See `result-study-verify-1.json` and the matching editor and process logs.
Older pre-reflection study geometry has misleading handedness for asymmetric
details and is superseded; no study is a gameplay map.

The content-only sandbox confirms `ProximaDoor`, `ProximaGuardActor`,
`ProximaExtractionZone`, and `ProximaLootSource` are absent there. Native
gameplay map generation still requires a current compiled project module,
approved art and resolved gameplay contracts. The existing project DLL is
stale; do not copy it or remove fail-closed authoring gates. No build was
invoked or observed during these sampled monitored runs; sampling can miss
short-lived processes. Static mesh derived-data generation did occur.

The approved source mesh kit (deck, bulkhead, overhead, cover and door leaf),
runtime validation of extraction IDs/tuning, gameplay policy binding, guard configuration,
approved NPC loot/drop catalog, durable corpse-custody/consequence provider,
and playable startup contract all remain unresolved. Dynamic navmesh
configuration exists but server path updates remain unverified; the source
layouts and geometry tests do not establish them.

Do not configure `GameDefaultMap` to an engine fallback or a package that does
not exist. Startup/map-selection owners must fail closed on missing ship maps
and report an actionable unavailable-map error rather than opening a
planetary/default map.

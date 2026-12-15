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
`bAvailable`. Before a future level is created, it checks door bounds and
requires an inspectable full-bounds simple box on each structural mesh.
After saving, it reloads and checks every structural tile's mesh, transform,
tag and collision profile, and fails unless all marker-bound extraction zones retain their endpoint,
tags, location, disabled state, radius and hold, implement the interactable
interface, and expose a root sphere with query-only WorldDynamic collision,
Pawn overlap, the standard non-Pawn channels ignored and overlap events
enabled. A failed post-save check leaves a saved map that must be quarantined,
not promoted. These new authorer checks are offline-mocked and have not been
run in Unreal; they do not prove physics or door behavior. The current
native module is unavailable, so no actual zone or saved gameplay map has been
authored or validated.

## Build and generate the level

Do not run these commands until the build restriction in
`SWARM_REBOOT_HANDOFF.md` is lifted. Afterward, run them from the project root
with the pinned engine prepared as described in the project README. The
integrated gameplay build and authoring script have not yet been verified.
Do not run concurrent builds against the same engine checkout.

```powershell
$Engine = Join-Path (Get-Location) 'UnrealEngine'
$Project = Join-Path (Get-Location) 'proxima.uproject'
$Script = Join-Path (Get-Location) 'tools\first-raid-level\author_level.py'
& "$Engine\Engine\Build\BatchFiles\Build.bat" proximaEditor Win64 Development "-Project=$Project" -NoUBA -MaxParallelActions=2 -WaitMutex
if ($LASTEXITCODE -ne 0) { throw 'Editor target build failed; do not generate the map.' }
& "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" "$Project" "-ExecutePythonScript=$Script" -ScriptErrorsAreFatal -unattended -nop4 -nosplash -NullRHI -NoSound -stdout -FullStdOutLogOutput
if ($LASTEXITCODE -ne 0) { throw 'Editor authoring failed; inspect the log and partial map.' }
```

## Reflection probe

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
These three inputs are first-map build prerequisites only. The beta criterion
is twelve complete shipboard maps; none of these studies is a complete map.

## Source blockouts

`content/ship-layouts/blockout/` contains generated placeholder Wavefront
geometry for all three layouts, plus a manifest pinning the input layout,
catalog and output hashes. It uses the same unscaled tile planner as the
future authorer, with one closed box per tile. The OBJ is for DCC layout
work only: it is not a map, collision, navmesh, door, marker, or gameplay
implementation. See the layout README for coordinate and import limitations.
Neither it nor placeholder graphics satisfy the original beta asset-quality
criteria.

Verify the saved files offline with the bundled Python:

```powershell
.\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -B tools\first-raid-level\export_blockout.py --check
```

The exporter first runs the full existing layout/catalog validation, then
checks the generated bytes against every saved file. To create a fresh set,
run the same command with `--write` instead. It refuses to overwrite any
existing output; preserve or deliberately remove the old set yourself before
regenerating. A failed write can leave partial new files; inspect them rather
than treating them as a complete set. No Editor, Unreal build, asset import,
or compilation is involved. Exporter tests check per-tile dimensions, outward
face winding, preflight failure, and overwrite/staleness handling.

### Remaining gameplay-map gates

These source blockouts do not relax any gate in `author_level.py`. To actually
generate playable maps: obtain a current prebuilt module with the required
native door, guard and extraction classes once builds are authorized; import
and verify the chosen modular and door meshes, pivots, collision boxes and
door sweeps; resolve and verify the layout's remaining gameplay-owned runtime
contracts and server loot/NPC composition; and replace the authorer's explicit
unconditional composition-verification stop only after that work is complete.
Author the native actors and tagged markers at the real package paths, then
verify dynamic navigation and door updates, placement and interaction/LOS,
admission, combat, NPCs, loot custody, extraction and multiplayer end to end.
This also requires the other service and gameplay gaps in
`SWARM_REBOOT_HANDOFF.md`. None of that is established by offline blockouts.

Run the read-only, all-area diagnostic without Unreal:

```powershell
.\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -B tools\first-raid-level\author_preflight.py
```

Exit 1 is expected while any layout validation or authorer gate fails. The
report enumerates blocked contracts, specific blockers, package-file presence
observations and the first authorer gate for each area. Package-file presence is
not proof of a loadable or approved asset. Draft validation rejects fabricated
readiness and drift from source declarations and catalog records, but does not
certify runtime integration. The report observes the DLL hash, timestamp and
selected ASCII symbol strings. These
strings do not prove class presence, absence, loadability or freshness; neither
an exit code nor the report authorizes starting an Editor or generating maps.
The existing project DLL is timestamped December 12, before the current door,
guard and extraction sources. Its byte scan found extraction/interface strings
but not the door/guard strings; a current verified native module is still
required, and the scan is not a substitute for reflection.

The report also finds loot-marker pairs farther apart than twice the catalog
interaction range: a single position cannot directly interact with both. This
does not determine whether the newer source-level route-certification path can
succeed. The diagnostic is not an accessibility, navigation, LOS or runtime
test; no reported pair does not prove a valid placement.

### Blank-map runtime assembly assessment

A blank map plus a native procedural assembler is not currently a build-free
or production-ready route:

* `ProximaRaidMapCatalog` accepts only the three specific package names and
  requires `FPackageName::DoesPackageExist`; `DefaultGame.ini` lists those
  packages for cooking, and `package-game.ps1` requires each real `.umap` and
  its nonempty runtime contracts. A sandbox blank under a different name
  does not satisfy this. No real gameplay `.umap` currently exists.
* `AProximaGameMode::BeginPlay` synchronously calls
  `ConfigureExtractionEndpoints` before scheduling local participant startup.
  That function requires unique, correctly tagged, authoritative native
  extraction zones with catalog-matching IDs, radii, hold times and registered
  overlap triggers. A blank world or generic target points cannot satisfy it.
  Merely adding an actor with an assumed `BeginPlay` order is not a verified
  pre-validation assembly hook.
* Current native source has no ship-layout JSON geometry/door assembler.
  Implementing, integrating and testing one requires a new native module;
  neither stale prebuilt binaries nor source-only changes execute new code.
  A server-only assembly also would not establish client geometry replication,
  collision, or cooked asset availability.
* Dynamic Recast is configured but not verified. World-loot source now retries
  while nav is building or locked and attempts a bounded route certificate
  when the source is not directly reachable; these changes are uncompiled and
  unrun. Loot-marker pairs are separated by 1300 cm, approximately 1358 cm
  and 2126 cm, respectively, against a 250 cm interaction range, so no single
  position can directly reach both members of a pair. The source's route
  proof requires a single flat box floor, not the current tiled mesh floor.
  Per-source certification requires compatible support, the requested real
  nav fixture and runtime validation; moving markers or removing the gate is
  not a remedy.
* Guard and provider presentation/configuration, stable resumed NPC identities,
  durable custody, admission and weapon/health recovery still require their
  existing authoritative policies and verification. The current catalog
  disables all guards and its provider.

Thus no runtime-assembly implementation is presented as viable here, and no
map is promoted. The next viable path requires a demonstrably no-compilation
content creation workflow or later build authorization; a validated current
native assembler/module with correctly ordered server/client initialization;
staged and verified assets/data; real nav readiness and route certification;
and the unchanged gameplay gates passing in-engine.

The world-loot owner reports source changes adding a bounded nav-building
retry and a conservative flat-floor route check. The initial proof requires a
single static `UBoxComponent` floor. The authorer now has an **opt-in,
source-only** alternative to colliding deck tiles: it places one stock
`TriggerBox` with an exact `UBoxComponent` root spanning the JSON floor,
sets it to static WorldStatic `BlockAll` query-and-physics collision, and
disables collision and navigation influence on the visual deck tiles. Walls,
overhead and cover retain their own mesh collision. It checks bounds, extent,
mobility, channels, non-simulation, navigation relevance and non-editor-only
state, then checks again after saving/reloading. The existing tiling tests
show that the tile boxes exactly partition the same floor volume; this is
arithmetic, not proof of Chaos collision, Recast navigation or route support.
The loot owner confirmed the proposed box dimensions match its source-level
floor proof. Runtime verification must still establish that the registered
box is the first blocking floor hit, exports to the player-agent navmesh,
and leaves the grounded capsule's feet 0.1–4 cm above its top. Routes must
remain inside the radius-plus-1 cm floor inset and pass the existing complete,
flat, no-link nav path and continuous capsule sweeps. Loot spheres must clear
the floor and other Pawn/Visibility blockers; do not infer that from the
marker coordinates alone.
The source route certificate covers only the current, unoperated door state;
closed doors must block Pawn and Visibility and be represented in navigation.
It does not prove a door opens or that later navigation updates succeed.
The box floor and loot changes are mocked/source-tested only, uncompiled and
unrun in Unreal. Door/floor tangency, collision channels, visibility, nav
generation, player-agent routes and the 30-second startup deadline still
require real validation.

The opt-in requires `geometry_assets.collision_owner` to be
`static_mesh_components_with_box_deck`, explicit
`box_deck_owner_approved: true`, and a separate
`door_swing_clearance: "verified_for_box_deck_and_tiled_walls"`; do not assert
the latter without actual door-sweep evidence. Existing per-mesh approvals,
dynamic-navigation and all other gameplay contracts, including the explicit
server-composition stop, remain required. No layout is populated with these
unverified contracts and no map is generated. The original
`static_mesh_components` mode remains unchanged. This source option does not
permit starting an Editor under the no-compilation restriction.

The character-art owner attempted an isolated placeholder crew import in
`tools/ship-art/editor-sandbox/original-crew-20261214-01`; Editor startup
timed out before Python or import. The owner reported no build/compile started,
but its job guard cannot rule out in-process or external-service compilation.
No asset was produced or promoted; the sandbox evidence is preserved.
The previously tested content-only probe uses process sampling and likewise
cannot guarantee no compilation. Do not start it under the present absolute
no-compile requirement. Geometry-only sandbox maps cannot satisfy native
door, guard or extraction startup contracts at final map paths.

### Requested world-loot navigation fixture

The world-loot owner needs a dedicated test-only world with two flat,
disconnected walkable islands, static pawn/visibility-blocking floor and walls,
and nav bounds over both islands; no navlinks, jumps or doors. Place start A,
connected destination B and disconnected destination C, with B and C each
over 250 cm from A. At B and C, provide a collision-clear 35 cm-radius loot
source 150–200 cm from a safe, unobstructed standing point; also provide an
in-range source at A. Verify B and C both project onto navigation, A→B has a
complete nonpartial path, and A→C has no complete path. Await dynamic Recast
generation and use the actual runtime player's nav-agent properties and scaled
standing capsule rather than assuming nominal class defaults.

This fixture does not yet exist or have Unreal execution evidence. Static
capsule/LOS samples in the existing sandbox are not a navmesh. Do not start an
Editor or nav generation while the no-compilation guarantee is unresolved,
promote sandbox assets, or bypass the world-loot custody/route/LOS gates.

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

### Static single-door closure report

Run the layout validator directly to validate the authored JSON/catalog
contracts and print the effect of closing each doorway individually:

```powershell
.\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -B tools\first-raid-level\validate_ship_layouts.py
```

Each closed aperture is represented by a conservative 50 cm-deep blocking
rectangle across its authored 300 cm width; the existing capsule clearance is
applied. Other doors stay open. Every loot/extraction marker must remain
connected to `PlayerStart` for each individual door closure. Alternate
passages were added around former reclamation-plant and transit-concourse
bottlenecks. This is an offline topology study only: it does not prove a native
door closes, that Unreal collision matches the rectangle, that multiple doors
can close safely, or that dynamic navigation and gameplay work.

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
   `/Game/ShipLayouts/Geometry/SM_RaidDoor_300x400.SM_RaidDoor_300x400` and
   `/Game/ShipLayouts/Geometry/SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400`, with source under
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
   cover module meshes under `/Game/ShipLayouts/Geometry/`. The JSON contract
   must declare a supported collision owner (see the opt-in box deck above), plus an approved
   entry for every required module keyed by mesh name in `modules`. Each entry
   specifies its exact package path, `base_size_cm`, `content/ship-art/kit/`
   source path, `owner_approved: true`, and `collision_box_matches_bounds:
   true`. All entries are currently absent. The tool requires imported bounds
   centered on the pivot and one inspectable simple box with matching center,
   size and rotation per asset. Reflection must succeed or authoring stops.
   These checks are offline-mocked and still require in-engine verification;
   they do not prove physical collision.
   Each unscaled tile retains `BlockAll` on its own mesh component except
   collision-free visual deck tiles in the explicit box-deck mode. The tool
   does not use Engine BasicShapes as visual asset substitutes.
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
   these as source-backed blocked drafts; authoring fails closed while blocked.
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
`door_swing_clearance` map contract remains blocked until the selected deck
and tiled-wall collision are verified; each collision mode requires its own
distinct verification value.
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
owner has agreed that structural meshes target `/Game/ShipLayouts/Geometry/`,
while props, signs, and luminaires target `/Game/ShipArt/Kit/`. Draft paths
are destinations, not evidence of imported packages. The generator now tiles these modules at unit scale; visual and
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

# Ship layout source data

The JSON files in this directory describe three distinct enclosed raid spaces
inside the generation ship. They are the source data for the authoring tool in
`tools/first-raid-level/author_level.py`; the stable area IDs and Unreal package
paths are shared interfaces for startup and UI.

Coordinates use centimeters. Wall records define blocking geometry and door
records describe apertures that remain open in the 2D test model; an actual
map requires the approved server-authoritative `AProximaDoor` class and
source-controlled door assets. Door apertures are 300 cm wide by 400 cm high.
The current native contract uses a 296 × 8 × 396 cm leaf, hinge at the left
edge/floor, and a frame with local bounds X[-12,12], Y[-16,316], Z[0,416];
these are pending asset dimensions, not a claim that art is complete. Floor
plans include a spawn, two extraction locations, two loot locations, a guard
and a patrol waypoint. The data does not authorize loot, raid admission,
extraction, or AI behavior.

The fourteen formerly absent runtime contracts are source-backed **blocked**
drafts, not readiness claims. They record the selected kit and door package
destinations, source dimensions, catalog policy and marker bindings, existing
native owner paths, NPC proposal, map startup and configured dynamic navigation.
`status: blocked`, explicit false approvals, and the unconditional server
composition stop prevent authoring. The validator rejects altered shapes,
catalog drift, nonexistent source owner declarations and fabricated readiness.
Only the maintenance map has a catalog civilian provider; the other two routes
are spatial proposals, not invented providers or enabled civilians.

The intended geometry packages are `/Game/ShipLayouts/Geometry/SM_Name.SM_Name`;
the distinct door destinations are `SM_RaidDoor_300x400` and
`SM_RaidDoorFrame_300x400` in that same folder. Their source OBJ references are
draft leaf/frame geometry, not proof the destination packages exist, are
approved or have valid pivots/collision. The geometry source kit uses centered
unscaled dimensions. Collision ownership is deliberately unset. Do not mark
sweeps verified without testing the actual selected deck/wall collision and
hinge leaf. Floor tangency and 250 cm cover overlap remain unverified. No
Editor, native compile, package loading or gameplay is implied by validation.
The current native loot actor is `/Script/proxima.ProximaLootSource`; placement,
server custody and range/LOS remain gameplay-owned. The catalog guard and
maintenance provider are disabled and their mesh/animation fields are null.
Dynamic navigation is configured but door-induced navmesh updates are untested.

When generated, gameplay markers carry `ShipLayout.<area_id>` and
`ShipMarker.<marker_name>` actor tags so server composition can locate them
without depending on editor labels. `catalog_bindings` pins loot, guard
encounter, and provider IDs by marker; the authorer also adds diagnostic
`ShipCatalog.<kind>.<id>` tags to matching actors. These extra tags are not
authority: server composition must resolve the catalog by area and marker.
The source helper `ProximaNpcEncounter::ConfigureGuardFromMarkersOnServer`
expects the guard actor at the uniquely tagged `GuardPost` and an
`ATargetPoint` at `GuardPatrolEast`, matching the intended authorer placement.
Raid source now calls catalog-based encounter composition for the local raid
path, but the currently authored guard and provider records are disabled
pending presentation assets. Runtime behavior remains unverified. Civilian route
markers are prototype spatial proposals only; no civilian is spawned.
Extraction endpoint IDs are mapped by marker name, not marker order; missing,
extra, empty, or duplicate IDs fail authoring. IDs and tuning are provisional.
Offline validation checks catalog identity/version, complete loot and extraction
marker coverage, guard posts/routes, ordered provider routes and extraction
tuning; the catalog validator performs additional schema and cross-reference
checks. A catalog reference is not runtime composition or asset approval.
Authored zones remain
unavailable until server composition validates and activates them.

The source kit includes 300, 50 and 25 cm bulkheads and 200/250 cm
cover. The tool tiles slabs and walls at unit scale with 90-degree rotations;
offline tests do not establish imported surfaces, collision seams or door sweeps.
The approved collision owner and verified sweep contract remain unresolved.

Each layout now encodes a `prototype_spatial_only` route: an
`CivilianPostAnchor`, a distinct intended actor tag `CivilianPost`, and ordered
`CivilianRouteNN` markers. The intended composition spawns the actor at the
anchor and gives it the area/post tags before passing the waypoint target-point
tags to `ConfigureCivilianFromMarkersOnServer`; no such raid binding exists.
Offline tests check that markers and straight route segments clear padded
layout boxes and return to the anchor. They do not prove navmesh, dynamic door
behavior, NPC collision, visibility, or runtime movement. The catalog supplies
provisional NPC seeds and tuning, but per-raid identities, policy binding,
mesh and animation remain unresolved.

The maintenance bay is the first intended integration target; the transit
concourse and reclamation plant have distinct footprints and traversal
topologies. These are spatial proposals only. No faction, history, ship
location, planetary content, gravity model, ownership, or other speculative
lore is established by these files.

## Placeholder source blockouts

`blockout/` contains one generated Wavefront OBJ per area and a hash manifest.
Each OBJ contains the layout's deck, overhead, walls and cover as separate
named box tiles (456 maintenance, 692 reclamation, 684 transit). It is a
reusable visual starting point for DCC level design, **not** a playable
`.umap`, approved art, or an Unreal collision asset. Objects named
`ShipOverhead` can be hidden for top-down work. Door apertures are empty; doors
and all gameplay markers remain in the JSON rather than the OBJ. The
placeholder geometry preserves existing box intersections and has no UVs,
materials, physical collision or navigation.

The source coordinates are layout X/Y/Z in centimeters, Z up; no import-axis,
handedness or unit conversion is applied. Verify orientation, scale and pivot
in the destination DCC or Unreal before using it. In particular, do not
assume the OBJ is directly aligned with Unreal's import convention. Do not
import a whole blockout as a production level mesh or treat it as an approved
replacement for the modular kit and native actors. See
`tools/first-raid-level/README.md` for generation, verification and remaining
map-authoring blockers.

## Interior design intent

These are authoring targets, not claims about generated maps or implemented
gameplay. Use the original area-specific draft pictograms and work props only
after import, approval, and clearance checks. Keep directions readable from
both approaches to a junction, without relying on color alone.

| Area | Route and landmark intent | Optional objective and return intent |
|---|---|---|
| Maintenance bay | Contrast the broad work apron with the screened `ServiceEntry`–`ServiceFar` loop. Use service benches and a maintenance pictogram to identify the work area; preserve sightlines from `InspectionNook` for observing before entering. | Place `PrimaryParcel` in the parcel bay and `OptionalSalvage` by the service route; distinguish the `ApronReturn` and `ServiceReturn` approaches so a player can reconsider their route. |
| Transit concourse | Make the long public concourse and its parallel screened service passage visually distinct. Transit pictograms and benches mark public circulation; doors indicate the changes between routes. | `PrimaryManifest` and `OptionalParcel` lie on different sides of the route network; `ConcourseReturn` and `ServiceReturn` suggest separate return approaches. |
| Reclamation plant | Identify successive process cells with reclamation pictograms and vessels; contrast their cross-passages with the peripheral service route. `ProcessObservation` is a candidate place to assess the next cell. | `PrimaryRecovery` and `OptionalRecovery` are in different parts of the plant; `SouthReturn` and `NorthReturn` give geographically distinct return targets. |

Use the marked cover and walls to support choices between observation, moving
through open work areas, and screened approaches; do not assume any route is
actually concealed or safe until sightlines, AI perception, collision, and
navigation are tested in Unreal. The offline single-door closure study is
available through `tools/first-raid-level/validate_ship_layouts.py`; it seals
one 300 cm doorway at a time in the 2D grid and requires every loot/extraction
marker to remain connected to `PlayerStart`. The reclamation plant and transit
concourse include alternate passages around the former single-opening
bottlenecks. All other doors remain open in each case. This is a topology
diagnostic, not a model of the 8 cm door leaf, simultaneous closures, dynamic
navmesh, collision, or enemy pressure; it does not establish that any layout is
playable.

Plan space around workstations and public circulation for visible civilian
routines and locally understandable ambient cues, but do not place or claim
working civilians, sounds, or schedules without approved assets and server
configuration. Extraction and loot markers are not rewards, working exits, or
guaranteed risk levels: actual item values, eligibility, timing, alerts and
consequences remain server-owned. Any in-world status or extraction cue must
reflect authoritative results rather than imply success locally.

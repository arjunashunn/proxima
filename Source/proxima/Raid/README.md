# Raid-map native bindings

The three approved package IDs are owned by `UProximaRaidMapCatalog`. Runtime
admission is not proof that a map is playable: the server must bind the map's
native interaction, extraction, loot, encounter, and recovery systems.

## Door binding

Every `AProximaDoor` in an approved raid package must set:

- `AProximaDoor.DoorMeshAsset` to the leaf mesh whose local bounds are
  `(-4, 0, 0)..(4, 296, 396)` cm.
- `AProximaDoor.DoorFrameAsset` to the frame mesh whose local bounds are
  `(-12, -16, 0)..(12, 316, 416)` cm.
- Existing clearance tuning `MaxClearanceStepDegrees` and
  `MaxClearanceInspectionCount` must remain within their native bounds.

`OnConstruction` binds those assets to `DoorMesh` and `DoorFrameMesh`.
`ValidateDoorRuntimeBindingsOnServer` checks the origin hinge pivot and
expected state rotation, asset bounds, aligned dedicated collision layout,
the full collision sweep to the opposite door state, and a Recast navmesh
whose `RuntimeGeneration` is `Dynamic`.
`AProximaGameMode::BeginPlay` rejects an approved raid map if its extraction
endpoints or any door binding fail this check. Opening/closing still performs
the authoritative whole-swing collision query; this startup check does not
replace it.

## Existing source-owned map APIs

- Geometry assets: placed gameplay geometry remains ordinary
  `UStaticMeshComponent` content. There is not yet a native geometry-binding
  registry that proves every authored module is collision-ready or used by the
  map; a content declaration alone is not that proof.
- Door leaf/frame: `AProximaDoor.DoorMeshAsset` and
  `AProximaDoor.DoorFrameAsset`. `DoorMesh` is attached to `Hinge`;
  `DoorFrameMesh` is attached to `DoorRoot`.
- Door swing clearance: `AProximaDoor.MaxClearanceStepDegrees`,
  `AProximaDoor.MaxClearanceInspectionCount`,
  `AProximaDoor.ValidateDoorRuntimeBindingsOnServer`, and
  `AProximaDoor.SetDoorOpenOnServer`. Every state change still checks the
  complete collision sweep on the authoritative server.
- Loot target: `AProximaLootSource.GetLootInteractionCollision`,
  `AProximaGameMode.ConfigureLootSourceOnServer`, and
  `AProximaLootSource.InitializeWorldLootFromDurableCustodySnapshotOnServer`.
- Loot interaction policy: `UProximaInteractionComponent.ConfigureLootInteractionOnServer`
  and `HasValidLootInteractionConfigurationOnServer`; GameMode's
  `LootInteractionRangeCm`, `LootRequestBurstCapacity`, and
  `LootRequestsPerSecond` are populated from the validated catalog.
- Extraction: `FProximaRaidRuntimeCatalog::ConfigureExtractionEndpoints`
  matches the catalog's endpoint ID, radius, hold duration, marker tags, and
  native `AProximaExtractionZone`.
- Guard: `ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer`,
  `ConfigureGuardFromMarkersOnServer`, and
  `AProximaGuardActor::ConfigureGuard`.
- Civilian: `ProximaNpcEncounter::ConfigureEncountersFromCatalogOnServer`,
  `ConfigureCivilianFromMarkersOnServer`, and
  `AProximaCivilianActor::ConfigureCivilian`.
- Approved loot catalog: `FProximaRaidRuntimeCatalog.ItemLimits`,
  `CanonicalItemIds`, and `AProximaGameMode.LootItemDefinitions`; unknown
  definitions fail closed.
- NPC corpse policy: `AProximaLootSource.InitializeNpcCorpseLootOnServer`
  accepts only validated exact custody receipts. `AProximaGuardActor` does not
  expose a corpse loot source before committed custody.
- Corpse/consequence provider: `AProximaGameMode.MakeNpcDeathHandlerOnServer`,
  `MakeNpcDeathInstigatorResolverOnServer`, and `OnNpcDeathCommitted` are the
  native integration points. They do not prove remote service availability,
  durable consequence acknowledgment, or recovery after service loss.
- Startup: `AProximaGameMode::StartLocalRaidForParticipant`,
  `ComposeAdmittedLocalParticipant`, and
  `BootstrapAuthenticatedParticipant` keep admission and activation behind
  authenticated service state and required native policies.
- Dynamic navigation: `AProximaDoor.NavigationModifier` marks a closed leaf
  non-navigable and an open leaf default-navigable. The server door validation
  requires a Recast navmesh whose `RuntimeGeneration` is `Dynamic`.
- Environmental object bindings: there is no native registry or binding API
  for authored environmental gameplay objects yet; do not treat JSON entries
  as activated gameplay behavior.

## Remaining blockers

The checkout has three geometry-base `.umap` studies and thirteen generic
geometry `.uasset` packages. They are grid-material studies and may not match
the current source layouts; they contain no approved native gameplay bindings.
The layout documents still mark geometry approval, door assets, loot
target/policy, guard, civilian, environmental bindings, approved loot
projection, NPC corpse policy/provider, startup, and dynamic-navigation
contracts as blocked. The source can validate native doors and their dynamic
navigation, but cannot promote a content declaration to an approved asset or
prove external custody/consequence durability. Do not mark those contracts
ready or enable NPC/corpse behavior until their owning content/service
dependencies are available and validated.

The focused automation assertion for unassigned door assets/navigation is
authored in `Interaction/ProximaInteractionAutomationTests.cpp`; it has not
been run in Unreal.

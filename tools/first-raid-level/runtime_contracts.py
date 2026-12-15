"""Source-backed, explicitly blocked map contracts; not runtime certification."""

import json
import math
import re
from pathlib import Path

from tile_ship_geometry import MODULE_SIZES, plan_layout

ROOT = Path(__file__).resolve().parents[2]
GEOMETRY_ROOT = "/Game/ShipLayouts/Geometry/"
CATALOG = "content/game/shipboard-catalog.json"

# Each reference names a real source declaration, not a loaded or compiled class.
OWNERS = {
    "door": ("Source/proxima/Interaction/ProximaDoor.h", "class PROXIMA_API AProximaDoor"),
    "loot": ("Source/proxima/Loot/ProximaLootSource.h", "class PROXIMA_API AProximaLootSource"),
    "interaction": ("Source/proxima/Interaction/ProximaInteractionComponent.h", "ConfigureLootInteractionOnServer"),
    "guard": ("Source/proxima/AI/ProximaGuardActor.h", "class PROXIMA_API AProximaGuardActor"),
    "civilian": ("Source/proxima/AI/ProximaCivilianActor.h", "class PROXIMA_API AProximaCivilianActor"),
    "encounter": ("Source/proxima/AI/ProximaNpcEncounter.h", "ConfigureGuardFromMarkersOnServer"),
    "civilian_route": ("Source/proxima/AI/ProximaNpcEncounter.h", "ConfigureCivilianFromMarkersOnServer"),
    "raid": ("Source/proxima/Raid/ProximaGameMode.h", "class PROXIMA_API AProximaGameMode"),
    "death": ("Source/proxima/Raid/ProximaGameMode.h", "MakeNpcDeathHandlerOnServer"),
    "corpse": ("Source/proxima/Loot/ProximaLootSource.h", "InitializeNpcCorpseLootOnServer"),
}

BLOCKERS = {
    "geometry_assets": "Kit packages, owner approval, bounds and simple collision must be verified in the target project.",
    "door_mesh_asset": "Door leaf target package, hinge pivot and owner approval are not verified.",
    "door_frame_asset": "Door frame target package, bounds and owner approval are not verified.",
    "door_swing_clearance": "Physical leaf sweeps against the selected deck and wall collision are unverified.",
    "loot_target": "Marker-based server loot composition, placement, reachability and LOS are not verified.",
    "loot_interaction_policy": "Server application and end-to-end interaction of catalog policy are unverified.",
    "guard_configuration": "Guard spawn is disabled; presentation, stable encounter identities and all server policies need verification.",
    "civilian_configuration": "Civilian route is only a spatial proposal; enabled server composition and approved presentation are missing.",
    "environmental_object_bindings": "No approved environmental object gameplay bindings or server composition are supplied.",
    "approved_loot_catalog": "Catalog-to-runtime initialization and durable custody are not verified.",
    "npc_corpse_drop_policy": "Exact-equipment corpse custody, placement and recovery require end-to-end verification.",
    "corpse_custody_consequence_provider": "Death, custody and civilian consequence providers require durable integration and recovery verification.",
    "playable_startup_contract": "Map packages, admission, startup and complete server composition are not verified.",
    "dynamic_navigation": "Dynamic server navmesh rebuilding and door-induced path changes are unverified.",
}


def draft_contracts(layout, catalog):
    """Canonical source-backed draft shape; blocked is never an approval assertion."""
    area = layout["area_id"]
    modules = sorted({tile["module"] for tile in plan_layout(layout)})
    guard = next(x for x in catalog["encounters"] if x["map_id"] == area)
    providers = [x["npc_provider_id"] for x in catalog["npc_providers"] if x["area_id"] == area]
    blocked = lambda **fields: {"status": "blocked", **fields}
    return {
        "geometry_assets": blocked(modules={
            name: {"asset_path": GEOMETRY_ROOT + name + "." + name,
                   "source_path": "content/ship-art/kit/" + name + ".obj",
                   "base_size_cm": list(MODULE_SIZES[name])} for name in modules},
            collision_owner=None, owner_approved=False),
        "door_mesh_asset": blocked(asset_path=GEOMETRY_ROOT + "SM_RaidDoor_300x400.SM_RaidDoor_300x400",
                                   source_path="content/ship-art/doors/SM_ShipDoor_Leaf.obj",
                                   bounds_min_cm=[-4, 0, 0], bounds_max_cm=[4, 296, 396], owner_approved=False),
        "door_frame_asset": blocked(asset_path=GEOMETRY_ROOT + "SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400",
                                    source_path="content/ship-art/doors/SM_ShipDoor_Frame.obj",
                                    bounds_min_cm=[-12, -16, 0], bounds_max_cm=[12, 316, 416], owner_approved=False),
        "door_swing_clearance": blocked(collision_owner=None, verified=False),
        "loot_target": blocked(class_path="/Script/proxima.ProximaLootSource",
                               marker_bindings=layout["catalog_bindings"]["loot_sources"]),
        "loot_interaction_policy": blocked(catalog_path=CATALOG, **catalog["loot_policy"]["interaction"]),
        "guard_configuration": blocked(class_path="/Script/proxima.ProximaGuardActor",
                                       encounter_id=guard["encounter_id"], spawn_enabled=guard["spawn_enabled"],
                                       post_marker=guard["post_marker"], waypoint_markers=guard["waypoint_markers"]),
        "civilian_configuration": blocked(class_path="/Script/proxima.ProximaCivilianActor",
                                          provider_ids=providers, route_proposal=layout["civilian_route_proposal"]),
        "environmental_object_bindings": blocked(bindings=[], owner_approved=False),
        "approved_loot_catalog": blocked(catalog_path=CATALOG, catalog_id=catalog["catalog_id"],
                                         catalog_version=catalog["catalog_version"],
                                         marker_bindings=layout["catalog_bindings"]["loot_sources"]),
        "npc_corpse_drop_policy": blocked(policy=catalog["loot_policy"]["npc_corpse_drop_policy"]),
        "corpse_custody_consequence_provider": blocked(game_mode_class="/Script/proxima.ProximaGameMode",
                                                       death_handler="MakeNpcDeathHandlerOnServer",
                                                       corpse_initializer="InitializeNpcCorpseLootOnServer"),
        "playable_startup_contract": blocked(map_package=layout["map"],
                                             game_mode_class="/Script/proxima.ProximaGameMode"),
        "dynamic_navigation": blocked(config_path="Config/DefaultEngine.ini", runtime_generation="Dynamic",
                                      nav_bounds=layout["nav"], verified=False),
    }


def validate_drafts(layout, catalog):
    """Reject malformed or drifted partial contracts, including fabricated readiness."""
    area = layout["area_id"]
    try:
        expected = draft_contracts(layout, catalog)
    except (KeyError, StopIteration, TypeError, ValueError) as error:
        return [f"{area}: cannot validate runtime contract references: {error}"]
    contracts = layout.get("runtime_contracts", {})
    errors = []
    for name, value in expected.items():
        if json.dumps(contracts.get(name), sort_keys=True) != json.dumps(value, sort_keys=True):
            errors.append(f"{area}: {name} draft differs from its required shape or source/catalog references")
    policy = catalog.get("loot_policy", {}).get("interaction", {})
    for key, lower, upper in (("max_range_cm", 50, 1000), ("request_burst_capacity", 1, 100),
                              ("requests_per_second", 0.1, 20)):
        value = policy.get(key)
        if (isinstance(value, bool) or not isinstance(value, (int, float))
                or not math.isfinite(value) or not lower <= value <= upper):
            errors.append(f"{area}: catalog interaction {key} is outside the native server limits")
    for label, (path, symbol) in OWNERS.items():
        try:
            present = symbol in (ROOT / path).read_text(encoding="utf-8")
        except OSError:
            present = False
        if not present:
            errors.append(f"{area}: {label} owner declaration unavailable: {path} ({symbol})")
    try:
        nav_config = (ROOT / "Config/DefaultEngine.ini").read_text(encoding="utf-8")
    except OSError:
        nav_config = ""
    if "RuntimeGeneration=Dynamic" not in nav_config:
        errors.append(f"{area}: dynamic navigation configuration drifted")
    for name, mesh in expected["geometry_assets"]["modules"].items():
        if not (ROOT / mesh["source_path"]).is_file():
            errors.append(f"{area}: geometry source missing: {name}")
    for name in ("door_mesh_asset", "door_frame_asset"):
        if not (ROOT / expected[name]["source_path"]).is_file():
            errors.append(f"{area}: door source missing: {name}")
    return errors


def asset_observations(layout):
    """Package-file presence only; never evidence of import validity or approval."""
    contracts = layout["runtime_contracts"]
    geometry = contracts.get("geometry_assets")
    assets = dict(geometry.get("modules", {})) if isinstance(geometry, dict) and isinstance(
        geometry.get("modules"), dict) else {}
    assets.update({name: contracts.get(name) for name in ("door_mesh_asset", "door_frame_asset")})
    result = {}
    for name, entry in assets.items():
        path = entry.get("asset_path") if isinstance(entry, dict) else None
        if not isinstance(path, str) or not re.fullmatch(
                r"/Game/ShipLayouts/Geometry/SM_[A-Za-z0-9_]+\.SM_[A-Za-z0-9_]+", path):
            result[name] = {"asset_path": path, "package_file_present": False}
            continue
        package = path.split(".", 1)[0][len("/Game/"):]
        result[name] = {"asset_path": path, "package_file_present": (ROOT / "Content" / (package + ".uasset")).is_file()}
    return result

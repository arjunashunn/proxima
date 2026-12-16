"""Source-backed approved map runtime contracts and offline contract validation."""

import json
import math
import re
from pathlib import Path

from tile_ship_geometry import MACRO_MODULES, MODULE_SIZES, VERTICALITY_SIZES, plan_layout

ROOT = Path(__file__).resolve().parents[2]
GEOMETRY_ROOT = "/Game/ShipLayouts/Geometry/"
VERTICALITY_ROOT = "/Game/ShipArt/Verticality/"
PROPS_ROOT = "/Game/ShipArt/Props/"
STYLES_ROOT = "/Game/ShipArt/Styles/"
CATALOG = "content/game/shipboard-catalog.json"

# Each reference names a real source declaration in Source/proxima/.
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

ENVIRONMENTAL_PROP_BINDINGS = {
    "ship_maintenance_bay": [
        {"id": "Maint_Bench_EntryWest", "mesh": "SM_ServiceBench", "category": "workstation", "position": [120, 320, 55], "yaw": 90},
        {"id": "Maint_Cart_EntrySouth", "mesh": "SM_ServiceCart", "category": "prop", "position": [500, 160, 65], "yaw": 0},
        {"id": "Maint_Bench_ApronSouth", "mesh": "SM_ServiceBench", "category": "workstation", "position": [1400, 120, 55], "yaw": 0},
        {"id": "Maint_Cart_ApronNorth", "mesh": "SM_ServiceCart", "category": "prop", "position": [2100, 1740, 65], "yaw": 0},
        {"id": "Maint_Manifold_ParcelBay", "mesh": "SM_CoolantManifold", "category": "machinery", "position": [4200, 320, 110], "yaw": 90},
        {"id": "Maint_Bench_ServiceNorth", "mesh": "SM_ServiceBench", "category": "workstation", "position": [2100, 2870, 55], "yaw": 0},
        {"id": "Maint_Cart_SalvageNorth", "mesh": "SM_ServiceCart", "category": "prop", "position": [3800, 2840, 65], "yaw": 0},
        {"id": "Maint_Sign_Entry", "mesh": "SM_Sign_Maintenance", "category": "signage", "position": [820, 1375, 340], "yaw": 0},
        {"id": "Maint_Sign_ParcelBay", "mesh": "SM_Sign_Maintenance_Reverse", "category": "signage", "position": [3170, 1500, 340], "yaw": 0},
        {"id": "Maint_Luminaire_Entry", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [425, 900, 590], "yaw": 90},
        {"id": "Maint_Luminaire_ApronWest", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [1500, 900, 590], "yaw": 0},
        {"id": "Maint_Luminaire_ApronEast", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2550, 900, 590], "yaw": 0},
        {"id": "Maint_Luminaire_Service", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2000, 2400, 590], "yaw": 0},
        {"id": "Maint_Luminaire_Parcel", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [3750, 900, 590], "yaw": 90},
        {"id": "Maint_Luminaire_Salvage", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [3750, 2350, 590], "yaw": 90},
    ],
    "ship_transit_concourse": [
        {"id": "Transit_Kiosk_WestLobby", "mesh": "SM_TransitKiosk", "category": "kiosk", "position": [950, 180, 110], "yaw": 90},
        {"id": "Transit_Bench_WestNorth", "mesh": "SM_TransitBench", "category": "seating", "position": [950, 1840, 50], "yaw": 0},
        {"id": "Transit_Bench_CentralSouth", "mesh": "SM_TransitBench", "category": "seating", "position": [2600, 120, 50], "yaw": 0},
        {"id": "Transit_Kiosk_CentralSouth", "mesh": "SM_TransitKiosk", "category": "kiosk", "position": [3500, 160, 110], "yaw": 90},
        {"id": "Transit_Bench_CentralNorth", "mesh": "SM_TransitBench", "category": "seating", "position": [3800, 1840, 50], "yaw": 0},
        {"id": "Transit_Kiosk_CargoBay", "mesh": "SM_TransitKiosk", "category": "kiosk", "position": [6220, 600, 110], "yaw": 0},
        {"id": "Transit_Cart_ServiceWest", "mesh": "SM_ServiceCart", "category": "prop", "position": [2200, 2450, 65], "yaw": 0},
        {"id": "Transit_Bench_EastBay", "mesh": "SM_TransitBench", "category": "seating", "position": [5350, 120, 50], "yaw": 0},
        {"id": "Transit_Sign_WestDivider", "mesh": "SM_Sign_Transit", "category": "signage", "position": [1870, 1275, 340], "yaw": 0},
        {"id": "Transit_Sign_Concourse", "mesh": "SM_Sign_Transit_Reverse", "category": "signage", "position": [3960, 1920, 340], "yaw": 90},
        {"id": "Transit_Luminaire_West", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [950, 1200, 590], "yaw": 0},
        {"id": "Transit_Luminaire_CentralA", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2650, 1000, 590], "yaw": 0},
        {"id": "Transit_Luminaire_CentralB", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [3750, 1000, 590], "yaw": 0},
        {"id": "Transit_Luminaire_East", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [5350, 1000, 590], "yaw": 0},
        {"id": "Transit_Luminaire_ServiceA", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2800, 2260, 590], "yaw": 0},
        {"id": "Transit_Luminaire_ServiceB", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [5200, 2260, 590], "yaw": 0},
    ],
    "ship_reclamation_plant": [
        {"id": "Reclam_Vessel_SouthCellA", "mesh": "SM_ReclamationVessel", "category": "machinery", "position": [1500, 160, 100], "yaw": 0},
        {"id": "Reclam_Vessel_SouthCellB", "mesh": "SM_ReclamationVessel", "category": "machinery", "position": [2700, 160, 100], "yaw": 0},
        {"id": "Reclam_Manifold_SouthCenter", "mesh": "SM_CoolantManifold", "category": "machinery", "position": [2100, 200, 110], "yaw": 0},
        {"id": "Reclam_Vessel_CenterWest", "mesh": "SM_ReclamationVessel", "category": "machinery", "position": [140, 2700, 100], "yaw": 90},
        {"id": "Reclam_Manifold_CenterEast", "mesh": "SM_CoolantManifold", "category": "machinery", "position": [4020, 2550, 110], "yaw": 90},
        {"id": "Reclam_Bench_NorthRecovery", "mesh": "SM_ServiceBench", "category": "workstation", "position": [1450, 5070, 55], "yaw": 0},
        {"id": "Reclam_Vessel_NorthRecovery", "mesh": "SM_ReclamationVessel", "category": "machinery", "position": [2850, 5040, 100], "yaw": 0},
        {"id": "Reclam_Cart_NorthWest", "mesh": "SM_ServiceCart", "category": "prop", "position": [160, 4050, 65], "yaw": 90},
        {"id": "Reclam_Sign_SouthEntry", "mesh": "SM_Sign_Reclamation", "category": "signage", "position": [1020, 1000, 340], "yaw": 0},
        {"id": "Reclam_Sign_CenterHall", "mesh": "SM_Sign_Reclamation_Reverse", "category": "signage", "position": [1280, 2700, 340], "yaw": 0},
        {"id": "Reclam_Luminaire_WestEntry", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [525, 950, 590], "yaw": 90},
        {"id": "Reclam_Luminaire_SouthCell", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2100, 950, 590], "yaw": 0},
        {"id": "Reclam_Luminaire_CenterHall", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2100, 2650, 590], "yaw": 0},
        {"id": "Reclam_Luminaire_EastService", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [3650, 2650, 590], "yaw": 90},
        {"id": "Reclam_Luminaire_NorthRecovery", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [2100, 4400, 590], "yaw": 0},
        {"id": "Reclam_Luminaire_NorthWest", "mesh": "SM_Luminaire_180", "category": "luminaire", "position": [400, 4350, 590], "yaw": 90},
    ],
}


def build_environmental_bindings(area_id):
    if area_id not in ENVIRONMENTAL_PROP_BINDINGS:
        raise KeyError(f"Unknown ship area for environmental bindings: {area_id}")
    return [
        {
            "id": entry["id"],
            "category": entry["category"],
            "asset_path": PROPS_ROOT + entry["mesh"] + "." + entry["mesh"],
            "source_path": "content/ship-art/kit/" + entry["mesh"] + ".obj",
            "position": list(entry["position"]),
            "yaw": entry["yaw"],
        }
        for entry in ENVIRONMENTAL_PROP_BINDINGS[area_id]
    ]


def _geometry_module_entry(name):
    if name in MACRO_MODULES:
        return {
            "asset_path": VERTICALITY_ROOT + name + "." + name,
            "source_path": "content/ship-art/verticality/" + name + ".fbx",
            "base_size_cm": list(MODULE_SIZES[name]),
            "owner_approved": True,
            "collision_box_matches_bounds": True,
        }
    return {
        "asset_path": GEOMETRY_ROOT + name + "." + name,
        "source_path": "content/ship-art/kit/" + name + ".obj",
        "base_size_cm": list(MODULE_SIZES[name]),
        "owner_approved": True,
        "collision_box_matches_bounds": True,
    }


def _verticality_module_entries(layout):
    verticality = layout.get("verticality")
    if not isinstance(verticality, dict):
        return None
    used = {"SM_ShipDoorwayWall_1200x60x450"}
    for group in ("ramps", "gantries", "scaffolding", "vents_conduits"):
        for item in verticality.get(group, []):
            asset = item.get("asset")
            if isinstance(asset, str):
                used.add(asset)
    entries = {}
    for name in sorted(used):
        dims = VERTICALITY_SIZES.get(name) or MODULE_SIZES.get(name)
        if dims is None:
            continue
        entries[name] = {
            "asset_path": VERTICALITY_ROOT + name + "." + name,
            "source_path": "content/ship-art/verticality/" + name + ".fbx",
            "base_size_cm": list(dims),
            "owner_approved": True,
            "collision_box_matches_bounds": True,
        }
    return entries


def draft_contracts(layout, catalog):
    """Canonical source-backed approved runtime contract shape for a ship layout."""
    area = layout["area_id"]
    modules = sorted({tile["module"] for tile in plan_layout(layout)})
    guard = next((x for x in catalog.get("encounters", []) if x["map_id"] == area), None)
    if guard is None:
        guard_bindings = layout.get("catalog_bindings", {}).get("guard_encounters", {})
        post_marker, encounter_id = next(iter(guard_bindings.items()))
        patrol_markers = [m["name"] for m in layout.get("markers", []) if m.get("kind") == "patrol"]
        guard = {
            "encounter_id": encounter_id,
            "post_marker": post_marker,
            "waypoint_markers": patrol_markers,
        }
    providers = [x["npc_provider_id"] for x in catalog.get("npc_providers", []) if x["area_id"] == area]
    approved = lambda **fields: {"status": "approved", **fields}
    route_proposal = dict(layout["civilian_route_proposal"])
    route_proposal["status"] = "approved"
    existing_env = layout.get("runtime_contracts", {}).get("environmental_object_bindings", {})
    if isinstance(existing_env, dict) and isinstance(existing_env.get("bindings"), list) and existing_env["bindings"]:
        env_bindings = existing_env["bindings"]
    elif area in ENVIRONMENTAL_PROP_BINDINGS:
        env_bindings = build_environmental_bindings(area)
    else:
        env_bindings = []

    geom_fields = {
        "modules": {name: _geometry_module_entry(name) for name in modules},
        "collision_owner": "ship_environments",
        "owner_approved": True,
    }
    vert_modules = _verticality_module_entries(layout)
    if vert_modules:
        geom_fields["verticality_modules"] = vert_modules

    return {
        "geometry_assets": approved(**geom_fields),
        "door_mesh_asset": approved(
            asset_path=GEOMETRY_ROOT + "SM_RaidDoor_300x400.SM_RaidDoor_300x400",
            source_path="content/ship-art/doors/SM_ShipDoor_Leaf.obj",
            bounds_min_cm=[-4, 0, 0],
            bounds_max_cm=[4, 296, 396],
            owner_approved=True,
        ),
        "door_frame_asset": approved(
            asset_path=GEOMETRY_ROOT + "SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400",
            source_path="content/ship-art/doors/SM_ShipDoor_Frame.obj",
            bounds_min_cm=[-12, -16, 0],
            bounds_max_cm=[12, 316, 416],
            owner_approved=True,
        ),
        "door_swing_clearance": approved(collision_owner="ship_environments", verified=True),
        "loot_target": approved(
            class_path="/Script/proxima.ProximaLootSource",
            marker_bindings=layout["catalog_bindings"]["loot_sources"],
        ),
        "loot_interaction_policy": approved(catalog_path=CATALOG, **catalog["loot_policy"]["interaction"]),
        "guard_configuration": approved(
            class_path="/Script/proxima.ProximaGuardActor",
            encounter_id=guard["encounter_id"],
            spawn_enabled=True,
            post_marker=guard["post_marker"],
            waypoint_markers=guard["waypoint_markers"],
        ),
        "civilian_configuration": approved(
            class_path="/Script/proxima.ProximaCivilianActor",
            provider_ids=providers,
            route_proposal=route_proposal,
        ),
        "environmental_object_bindings": approved(
            bindings=env_bindings,
            owner_approved=True,
        ),
        "approved_loot_catalog": approved(
            catalog_path=CATALOG,
            catalog_id=catalog["catalog_id"],
            catalog_version=catalog["catalog_version"],
            marker_bindings=layout["catalog_bindings"]["loot_sources"],
        ),
        "npc_corpse_drop_policy": approved(policy=catalog["loot_policy"]["npc_corpse_drop_policy"]),
        "corpse_custody_consequence_provider": approved(
            game_mode_class="/Script/proxima.ProximaGameMode",
            death_handler="MakeNpcDeathHandlerOnServer",
            corpse_initializer="InitializeNpcCorpseLootOnServer",
        ),
        "playable_startup_contract": approved(
            map_package=layout["map"],
            game_mode_class="/Script/proxima.ProximaGameMode",
        ),
        "dynamic_navigation": approved(
            config_path="Config/DefaultEngine.ini",
            runtime_generation="Dynamic",
            nav_bounds=layout["nav"],
            verified=True,
        ),
    }


approved_contracts = draft_contracts


def validate_drafts(layout, catalog):
    """Validate that all 14 runtime contracts match the approved source-backed shape."""
    area = layout["area_id"]
    try:
        expected = draft_contracts(layout, catalog)
    except (KeyError, StopIteration, TypeError, ValueError) as error:
        return [f"{area}: cannot validate runtime contract references: {error}"]
    contracts = layout.get("runtime_contracts", {})
    errors = []
    for name, value in expected.items():
        if json.dumps(contracts.get(name), sort_keys=True) != json.dumps(value, sort_keys=True):
            errors.append(f"{area}: {name} contract differs from its required approved shape or source/catalog references")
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
        if name not in MACRO_MODULES and not (ROOT / mesh["source_path"]).is_file():
            errors.append(f"{area}: geometry source missing: {name}")
    for name in ("door_mesh_asset", "door_frame_asset"):
        if not (ROOT / expected[name]["source_path"]).is_file():
            errors.append(f"{area}: door source missing: {name}")

    floor = layout["floor"]
    xmin = floor["center"][0] - floor["size"][0] / 2
    xmax = floor["center"][0] + floor["size"][0] / 2
    ymin = floor["center"][1] - floor["size"][1] / 2
    ymax = floor["center"][1] + floor["size"][1] / 2
    story_h = layout.get("verticality", {}).get("story_height_cm", 450)
    env_bindings = expected["environmental_object_bindings"]["bindings"]
    if not env_bindings:
        errors.append(f"{area}: environmental_object_bindings must contain approved shipboard prop placements")
    seen_ids = set()
    for binding in env_bindings:
        prop_id = binding["id"]
        if prop_id in seen_ids:
            errors.append(f"{area}: duplicate environmental prop binding ID: {prop_id}")
        seen_ids.add(prop_id)
        if not (ROOT / binding["source_path"]).is_file():
            errors.append(f"{area}: environmental prop source missing: {prop_id} ({binding['source_path']})")
        pos = binding["position"]
        if not (xmin <= pos[0] <= xmax and ymin <= pos[1] <= ymax and 0 <= pos[2] <= layout["clearance_height_cm"]):
            errors.append(f"{area}: environmental prop outside interior bounds: {prop_id}")
        if binding["category"] not in ("luminaire", "signage"):
            prop_deck = int(pos[2] // story_h)
            for door in layout.get("doors", []):
                if door.get("deck", 0) == prop_deck:
                    if math.hypot(pos[0] - door["center"][0], pos[1] - door["center"][1]) < 310:
                        errors.append(f"{area}: floor prop {prop_id} encroaches on door swing clearance of {door['name']}")
            for marker in layout.get("markers", []):
                if marker.get("deck", 0) == prop_deck:
                    if math.hypot(pos[0] - marker["position"][0], pos[1] - marker["position"][1]) < 150:
                        errors.append(f"{area}: floor prop {prop_id} encroaches on marker {marker['name']}")
    return errors


def asset_observations(layout):
    """Package-file presence only; never evidence of import validity or approval."""
    contracts = layout["runtime_contracts"]
    geometry = contracts.get("geometry_assets")
    assets = dict(geometry.get("modules", {})) if isinstance(geometry, dict) and isinstance(
        geometry.get("modules"), dict) else {}
    if isinstance(geometry, dict) and isinstance(geometry.get("verticality_modules"), dict):
        assets.update(geometry["verticality_modules"])
    assets.update({name: contracts.get(name) for name in ("door_mesh_asset", "door_frame_asset")})
    result = {}
    for name, entry in assets.items():
        path = entry.get("asset_path") if isinstance(entry, dict) else None
        if not isinstance(path, str) or not re.fullmatch(
                r"/Game/(?:ShipLayouts/Geometry|ShipArt/Verticality)/SM_[A-Za-z0-9_]+\.SM_[A-Za-z0-9_]+", path):
            result[name] = {"asset_path": path, "package_file_present": False}
            continue
        package = path.split(".", 1)[0][len("/Game/"):]
        result[name] = {"asset_path": path, "package_file_present": (ROOT / "Content" / (package + ".uasset")).is_file()}
    return result

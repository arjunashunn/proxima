"""Author approved ship raid maps inside UnrealEditor using source layout data.

Run only after the project module and gameplay-owned actor contracts are already
available. This script never builds code and refuses incomplete map contracts.
"""

import json
import math
import sys
from pathlib import Path


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))

from validate_ship_layouts import (  # noqa: E402
    EXPECTED_MAPS,
    load_layouts,
    runtime_contract_gaps,
    validate_all,
)
from tile_ship_geometry import MACRO_MODULES, MODULE_SIZES, VERTICALITY_SIZES, plan_layout  # noqa: E402
from runtime_contracts import CATALOG, GEOMETRY_ROOT, VERTICALITY_ROOT, validate_drafts  # noqa: E402


NATIVE_CLASSES = {
    "guard": "/Script/proxima.ProximaGuardActor",
    "extraction": "/Script/proxima.ProximaExtractionZone",
    "interactable": "/Script/proxima.ProximaInteractable",
}
ASSET_ROOT = GEOMETRY_ROOT
BOX_DECK_OWNER = "static_mesh_components_with_box_deck"
APPROVED_COLLISION_OWNERS = ("ship_environments", "static_mesh_components", BOX_DECK_OWNER)

MATERIAL_CANDIDATES = {
    "Deck": (
        "/Game/ShipArt/Materials/M_ShipDeck.M_ShipDeck",
        "/Game/ShipArt/Materials/M_Ship_kit_Deck.M_Ship_kit_Deck",
    ),
    "Hull": (
        "/Game/ShipArt/Materials/M_ShipHull.M_ShipHull",
        "/Game/ShipArt/Materials/M_Ship_kit_Hull.M_Ship_kit_Hull",
    ),
    "Metal": (
        "/Game/ShipArt/Materials/M_ShipMetal.M_ShipMetal",
        "/Game/ShipArt/Materials/M_Ship_kit_Metal.M_Ship_kit_Metal",
    ),
    "Safety": (
        "/Game/ShipArt/Materials/M_ShipSafety.M_ShipSafety",
        "/Game/ShipArt/Materials/M_Ship_kit_Safety.M_Ship_kit_Safety",
    ),
    "Transit": (
        "/Game/ShipArt/Materials/M_ShipTransit.M_ShipTransit",
        "/Game/ShipArt/Materials/M_Ship_kit_Transit.M_Ship_kit_Transit",
    ),
    "Reclamation": (
        "/Game/ShipArt/Materials/M_ShipReclamation.M_ShipReclamation",
        "/Game/ShipArt/Materials/M_Ship_kit_Reclamation.M_Ship_kit_Reclamation",
    ),
}

STYLE_MATERIAL_ROLES = {
    "industrial": {
        "deck": "Deck",
        "overhead": "Metal",
        "hull": "Hull",
        "wall": "Hull",
        "cover": "Safety",
        "ramp": "Deck",
        "gantry": "Metal",
        "scaffolding": "Safety",
        "vent": "Metal",
        "column": "Metal",
    },
    "clean": {
        "deck": "Deck",
        "overhead": "Metal",
        "hull": "Hull",
        "wall": "Transit",
        "cover": "Transit",
        "ramp": "Deck",
        "gantry": "Transit",
        "scaffolding": "Metal",
        "vent": "Metal",
        "column": "Transit",
    },
    "organic": {
        "deck": "Deck",
        "overhead": "Metal",
        "hull": "Hull",
        "wall": "Reclamation",
        "cover": "Reclamation",
        "ramp": "Deck",
        "gantry": "Metal",
        "scaffolding": "Metal",
        "vent": "Reclamation",
        "column": "Reclamation",
    },
}

SECTOR_STYLE_MAP = {
    "ship_maintenance_bay": "industrial",
    "ship_transit_concourse": "clean",
    "ship_reclamation_plant": "industrial",
    "ship_hydroponics_ring": "organic",
    "ship_cargo_spine": "industrial",
    "ship_hab_terrace": "clean",
    "ship_medbay_quarantine": "clean",
    "ship_agronomy_vault": "organic",
    "ship_reactor_annulus": "industrial",
    "ship_security_citadel": "clean",
    "ship_cryo_vaults": "organic",
    "ship_command_deck": "clean",
}

SECTOR_MATERIAL_ROLES = {
    area_id: dict(STYLE_MATERIAL_ROLES[style])
    for area_id, style in SECTOR_STYLE_MAP.items()
}
SECTOR_MATERIAL_ROLES["ship_reclamation_plant"]["wall"] = "Reclamation"

STYLE_LIGHTING_PROFILES = {
    "industrial": {
        "overhead_color": (1.0, 0.89, 0.75),
        "overhead_temp_k": 4100.0,
        "overhead_intensity": 28000.0,
        "overhead_radius": 9500.0,
        "accent_color": (1.0, 0.65, 0.28),
        "accent_temp_k": 3000.0,
        "accent_intensity": 12500.0,
        "accent_radius": 4200.0,
        "fill_color": (0.94, 0.88, 0.82),
        "fill_intensity": 1.7,
        "fill_radius": 9000.0,
        "fog_density": 0.00018,
        "fog_color": (0.14, 0.13, 0.11),
    },
    "clean": {
        "overhead_color": (0.86, 0.95, 1.0),
        "overhead_temp_k": 6000.0,
        "overhead_intensity": 32000.0,
        "overhead_radius": 9800.0,
        "accent_color": (0.30, 0.74, 1.0),
        "accent_temp_k": 7200.0,
        "accent_intensity": 13500.0,
        "accent_radius": 4200.0,
        "fill_color": (0.88, 0.95, 1.0),
        "fill_intensity": 2.0,
        "fill_radius": 9200.0,
        "fog_density": 0.00012,
        "fog_color": (0.10, 0.14, 0.17),
    },
    "organic": {
        "overhead_color": (0.92, 1.0, 0.88),
        "overhead_temp_k": 5000.0,
        "overhead_intensity": 26000.0,
        "overhead_radius": 9500.0,
        "accent_color": (0.28, 0.94, 0.54),
        "accent_temp_k": 4800.0,
        "accent_intensity": 11500.0,
        "accent_radius": 4200.0,
        "fill_color": (0.88, 0.96, 0.86),
        "fill_intensity": 1.6,
        "fill_radius": 9000.0,
        "fog_density": 0.00022,
        "fog_color": (0.10, 0.15, 0.11),
    },
}

SECTOR_LIGHTING_PROFILES = {
    area_id: dict(STYLE_LIGHTING_PROFILES[style])
    for area_id, style in SECTOR_STYLE_MAP.items()
}
SECTOR_LIGHTING_PROFILES["ship_reclamation_plant"].update({
    "overhead_color": (1.0, 0.78, 0.54),
    "overhead_temp_k": 3400.0,
    "accent_color": (0.25, 0.92, 0.52),
    "accent_temp_k": 5200.0,
    "fog_color": (0.11, 0.14, 0.11),
})

HISM_MESH_FALLBACKS = {
    "SM_ShipDeckSpan_1200x1200": (
        (
            "/Game/ShipArt/Verticality/SM_ShipDeckSpan_1200x1200.SM_ShipDeckSpan_1200x1200",
            "/Game/ShipLayouts/Geometry/SM_ShipDeckSpan_1200x1200.SM_ShipDeckSpan_1200x1200",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Deck_300.SM_Deck_300", (4.0, 4.0, 0.5)),
    ),
    "SM_ShipBulkheadSpan_1200x60x450": (
        (
            "/Game/ShipArt/Verticality/SM_ShipBulkheadSpan_1200x60x450.SM_ShipBulkheadSpan_1200x60x450",
            "/Game/ShipLayouts/Geometry/SM_ShipBulkheadSpan_1200x60x450.SM_ShipBulkheadSpan_1200x60x450",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Bulkhead_300x600.SM_Bulkhead_300x600", (1.2, 4.0, 0.75)),
    ),
    "SM_ShipDoorwayWall_1200x60x450": (
        (
            "/Game/ShipArt/Verticality/SM_ShipDoorwayWall_1200x60x450.SM_ShipDoorwayWall_1200x60x450",
            "/Game/ShipLayouts/Geometry/SM_ShipDoorwayWall_1200x60x450.SM_ShipDoorwayWall_1200x60x450",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Bulkhead_300x600.SM_Bulkhead_300x600", (1.2, 1.5, 0.75)),
    ),
    "SM_ShipRamp_900x300x450": (
        (
            "/Game/ShipArt/Verticality/SM_ShipRamp_900x300x450.SM_ShipRamp_900x300x450",
            "/Game/ShipLayouts/Geometry/SM_ShipRamp_900x300x450.SM_ShipRamp_900x300x450",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Deck_300.SM_Deck_300", (3.0, 1.0, 0.3)),
    ),
    "SM_ShipGantry_600x300": (
        (
            "/Game/ShipArt/Verticality/SM_ShipGantry_600x300.SM_ShipGantry_600x300",
            "/Game/ShipLayouts/Geometry/SM_ShipGantry_600x300.SM_ShipGantry_600x300",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Deck_300.SM_Deck_300", (2.0, 1.0, 0.3)),
    ),
    "SM_ShipGantryOpen_600x300": (
        (
            "/Game/ShipArt/Verticality/SM_ShipGantryOpen_600x300.SM_ShipGantryOpen_600x300",
            "/Game/ShipLayouts/Geometry/SM_ShipGantryOpen_600x300.SM_ShipGantryOpen_600x300",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Deck_300.SM_Deck_300", (2.0, 1.0, 0.25)),
    ),
    "SM_ShipScaffolding_300x300x450": (
        (
            "/Game/ShipArt/Verticality/SM_ShipScaffolding_300x300x450.SM_ShipScaffolding_300x300x450",
            "/Game/ShipLayouts/Geometry/SM_ShipScaffolding_300x300x450.SM_ShipScaffolding_300x300x450",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Bulkhead_50x600.SM_Bulkhead_50x600", (2.0, 2.0, 0.75)),
    ),
    "SM_ShipVentConduit_600x180x160": (
        (
            "/Game/ShipArt/Verticality/SM_ShipVentConduit_600x180x160.SM_ShipVentConduit_600x180x160",
            "/Game/ShipLayouts/Geometry/SM_ShipVentConduit_600x180x160.SM_ShipVentConduit_600x180x160",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Cover_300.SM_Cover_300", (3.6, 2.0, 0.8)),
    ),
    "SM_Cover_300": (
        ("/Game/ShipLayouts/Geometry/SM_Cover_300.SM_Cover_300",),
        ("/Game/ShipLayouts/Geometry/SM_Cover_300.SM_Cover_300", (1.0, 1.0, 1.0)),
    ),
    "SM_ShipColumn": (
        (
            "/Game/ShipArt/Styles/Industrial/SM_Industrial_Beam.SM_Industrial_Beam",
            "/Game/ShipLayouts/Geometry/SM_Bulkhead_50x600.SM_Bulkhead_50x600",
        ),
        ("/Game/ShipLayouts/Geometry/SM_Bulkhead_50x600.SM_Bulkhead_50x600", (1.2, 1.2, 0.75)),
    ),
}

EXTRACTION_BEACON_COLOR = (0.15, 1.0, 0.78)
LOOT_CRATE_CANDIDATES = (
    "/Game/ShipArt/Props/SM_ShipLootCrate.SM_ShipLootCrate",
    "/Game/ShipArt/Kit/SM_ServiceCart.SM_ServiceCart",
)
EXTRACTION_TERMINAL_CANDIDATES = (
    "/Game/ShipArt/Props/SM_ExtractionTerminal.SM_ExtractionTerminal",
    "/Game/ShipArt/Kit/SM_TransitKiosk.SM_TransitKiosk",
)


def _selected_area_id(argv=None):
    args = sys.argv if argv is None else argv
    if "--all" in args:
        return None
    if "--area-id" in args:
        index = args.index("--area-id")
        if index + 1 >= len(args):
            raise RuntimeError("--area-id requires a stable ship area ID")
        return args[index + 1]
    if "--layout" in args:
        index = args.index("--layout")
        if index + 1 >= len(args):
            raise RuntimeError("--layout requires a layout JSON path or area ID")
        target = args[index + 1]
        candidate = Path(target)
        return candidate.stem if candidate.suffix.lower() == ".json" else target
    return None


def _allow_overwrite(argv=None):
    args = sys.argv if argv is None else argv
    return "--no-overwrite" not in args


def _validate_runtime_contracts(layouts, selected_area_id):
    selected = layouts
    if selected_area_id:
        if selected_area_id not in layouts:
            raise RuntimeError("Unknown ship area ID: " + selected_area_id)
        selected = {selected_area_id: layouts[selected_area_id]}
    for area_id, layout in selected.items():
        try:
            catalog = json.loads((ROOT / CATALOG).read_text(encoding="utf-8"))
            errors = validate_drafts(layout, catalog)
        except (OSError, ValueError, TypeError, KeyError) as error:
            raise RuntimeError(f"{area_id}: runtime contract validation failed: {error}") from error
        if errors:
            raise RuntimeError("; ".join(errors))
        gaps = runtime_contract_gaps(layout)
        if gaps:
            raise RuntimeError(
                f"{area_id} is not authorable as a playable map; unresolved gameplay-owned "
                f"contracts: {', '.join(gaps)}"
            )
        contracts = layout["runtime_contracts"]
        geometry = contracts["geometry_assets"]
        if not isinstance(geometry, dict) or geometry.get("owner_approved") is not True:
            raise RuntimeError(f"{area_id}: geometry meshes require explicit content-owner approval")
        collision_owner = geometry.get("collision_owner")
        if collision_owner not in APPROVED_COLLISION_OWNERS:
            raise RuntimeError(f"{area_id}: structural collision ownership is unsupported")
        if (collision_owner == BOX_DECK_OWNER and
                geometry.get("box_deck_owner_approved") is not True):
            raise RuntimeError(f"{area_id}: continuous box deck requires explicit owner approval")
        modules = geometry.get("modules")
        if not isinstance(modules, dict):
            raise RuntimeError(f"{area_id}: approved modular geometry contracts are required")
        for name in {tile["module"] for tile in plan_layout(layout)}:
            mesh = modules.get(name)
            expected_root = VERTICALITY_ROOT if name in MACRO_MODULES else ASSET_ROOT
            expected_src = (
                "content/ship-art/verticality/" + name + ".fbx"
                if name in MACRO_MODULES
                else "content/ship-art/kit/" + name + ".obj"
            )
            src_ok = True if name in MACRO_MODULES else (ROOT / expected_src).is_file()
            if (
                not isinstance(mesh, dict)
                or mesh.get("asset_path") != expected_root + name + "." + name
                or mesh.get("owner_approved") is not True
                or mesh.get("collision_box_matches_bounds") is not True
                or mesh.get("source_path") != expected_src
                or not src_ok
            ):
                raise RuntimeError(f"{area_id}: approved centered {name} mesh and simple-box collision contract required")
            if mesh.get("base_size_cm") != list(MODULE_SIZES[name]):
                raise RuntimeError(f"{area_id}: {name} must use its unscaled authored dimensions")
        doors = contracts["door_actor"]
        if not isinstance(doors, dict) or not doors.get("class_path") or not doors.get("owner_verified_interactable"):
            raise RuntimeError(f"{area_id}: door actor must have an owner-verified interactable class contract")
        door_mesh = contracts["door_mesh_asset"]
        door_frame = contracts["door_frame_asset"]
        if (
            not isinstance(door_mesh, dict)
            or not isinstance(door_mesh.get("asset_path"), str)
            or door_mesh["asset_path"] != ASSET_ROOT + "SM_RaidDoor_300x400.SM_RaidDoor_300x400"
            or door_mesh.get("owner_approved") is not True
            or door_mesh.get("bounds_min_cm") != [-4, 0, 0]
            or door_mesh.get("bounds_max_cm") != [4, 296, 396]
            or not isinstance(door_mesh.get("source_path"), str)
            or not door_mesh["source_path"].startswith("content/ship-art/doors/")
        ):
            raise RuntimeError(f"{area_id}: an approved 296x8x396cm hinge-pivot door leaf asset is required")
        if (
            not isinstance(door_frame, dict)
            or door_frame.get("asset_path") != ASSET_ROOT + "SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400"
            or door_frame.get("owner_approved") is not True
            or door_frame.get("bounds_min_cm") != [-12, -16, 0]
            or door_frame.get("bounds_max_cm") != [12, 316, 416]
            or not isinstance(door_frame.get("source_path"), str)
            or not door_frame["source_path"].startswith("content/ship-art/doors/")
        ):
            raise RuntimeError(f"{area_id}: an approved frame asset matching the 300x400cm opening is required")

        clearance = contracts["door_swing_clearance"]
        if isinstance(clearance, dict):
            clearance_ok = (
                clearance.get("status") == "approved"
                and clearance.get("verified") is True
                and clearance.get("collision_owner") == collision_owner
            )
        else:
            expected_clearance = (
                "verified_for_box_deck_and_tiled_walls"
                if collision_owner == BOX_DECK_OWNER
                else "verified_for_tiled_collision"
            )
            clearance_ok = clearance == expected_clearance
        if not clearance_ok:
            raise RuntimeError(f"{area_id}: door sweeps against the selected collision layout must be verified")

        endpoints = contracts["extraction_endpoint_ids"]
        marker_names = {m["name"] for m in layout["markers"] if m["kind"] == "extraction"}
        if (not isinstance(endpoints, dict) or set(endpoints) != marker_names
                or any(not isinstance(value, str) or not value.strip() for value in endpoints.values())
                or len({value.strip() for value in endpoints.values()}) != len(marker_names)):
            raise RuntimeError(f"{area_id}: distinct approved extraction IDs must bind every extraction marker")
        for key in ("extraction_radius_cm", "extraction_hold_seconds"):
            value = contracts[key]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value <= 0:
                raise RuntimeError(f"{area_id}: {key} must be an approved positive finite value")
        env = contracts.get("environmental_object_bindings")
        if (not isinstance(env, dict) or env.get("status") != "approved"
                or env.get("owner_approved") is not True
                or not isinstance(env.get("bindings"), list) or not env["bindings"]):
            raise RuntimeError(f"{area_id}: approved environmental_object_bindings are required")
        nav_contract = contracts.get("dynamic_navigation")
        if (not isinstance(nav_contract, dict) or nav_contract.get("status") != "approved"
                or nav_contract.get("verified") is not True
                or nav_contract.get("runtime_generation") != "Dynamic"):
            raise RuntimeError(f"{area_id}: verified dynamic_navigation contract is required")
    return selected


def _vector(unreal_mod, values):
    return unreal_mod.Vector(values[0], values[1], values[2])


def _try_set_property(target, names, value):
    for name in (names if isinstance(names, (tuple, list)) else (names,)):
        try:
            target.set_editor_property(name, value)
            return True
        except Exception:
            continue
    return False


def _load_first_available_asset(unreal_mod, candidate_paths):
    for asset_path in candidate_paths:
        try:
            asset = unreal_mod.load_asset(asset_path)
        except Exception:
            asset = None
        if asset is not None:
            return asset
    return None


def _prop_candidate_paths(asset_path):
    mesh_name = asset_path.split(".")[-1]
    return (
        asset_path,
        f"/Game/ShipArt/Props/{mesh_name}.{mesh_name}",
        f"/Game/ShipArt/Kit/{mesh_name}.{mesh_name}",
        f"/Game/ShipLayouts/Geometry/{mesh_name}.{mesh_name}",
    )


def _load_sector_materials(unreal_mod):
    loaded = {}
    for key, candidates in MATERIAL_CANDIDATES.items():
        material = _load_first_available_asset(unreal_mod, candidates)
        if material is not None:
            loaded[key] = material
    return loaded


def _tile_role(tile):
    owner = tile["owner"]
    if owner == "ShipDeck":
        return "deck"
    if owner == "ShipOverhead":
        return "overhead"
    if owner.startswith("Hull"):
        return "hull"
    if tile["module"].startswith("SM_Cover_"):
        return "cover"
    return "wall"


def _material_for_tile(area_id, tile, materials):
    role_map = SECTOR_MATERIAL_ROLES.get(area_id, {})
    material_key = role_map.get(_tile_role(tile))
    if not material_key:
        return None
    return materials.get(material_key)


_TRIM_SLOTS = frozenset({"Metal", "Fastener", "Seal", "Grip", "Diffuser", "Screen", "Marking"})


def _apply_tile_material(component, material):
    if material is None:
        return
    try:
        slot_names = [str(name) for name in component.get_material_slot_names()]
    except Exception:
        slot_names = []
    try:
        slot_count = component.get_num_materials()
    except Exception:
        slot_count = len(slot_names) or 1
    applied = False
    for slot_index in range(max(1, slot_count)):
        slot_name = slot_names[slot_index] if slot_index < len(slot_names) else ""
        if slot_name in _TRIM_SLOTS and slot_count > 1:
            continue
        try:
            component.set_material(slot_index, material)
            applied = True
        except Exception:
            pass
    if not applied:
        try:
            component.set_material(0, material)
        except Exception:
            pass


def _catalog_marker_tag(layout, marker):
    kind, name = marker["kind"], marker["name"]
    if kind == "boss":
        boss_id = marker.get("boss_id") or layout.get("catalog_bindings", {}).get("boss_encounters", {}).get(name)
        return "ShipCatalog.Boss." + boss_id if boss_id else None
    binding_type = {
        "guard": ("guard_encounters", "Encounter"),
        "loot": ("loot_sources", "Loot"),
        "civilian_post_anchor": ("npc_providers", "Provider"),
    }.get(kind)
    if kind == "extraction":
        record_id = layout["runtime_contracts"]["extraction_endpoint_ids"].get(name)
        return "ShipCatalog.Extraction." + record_id if record_id else None
    if not binding_type:
        return None
    key, label = binding_type
    record_id = layout["catalog_bindings"][key].get(name)
    return "ShipCatalog." + label + "." + record_id if record_id else None


def _spawn_actor(actor_subsystem, actor_class, name, position, yaw=0.0, area_id=None, marker_name=None,
                 catalog_tag=None, extra_tags=(), pitch=0.0, roll=0.0):
    global unreal
    rotator = (
        unreal.Rotator(yaw=yaw)
        if pitch == 0.0 and roll == 0.0
        else unreal.Rotator(pitch=pitch, yaw=yaw, roll=roll)
    )
    actor = actor_subsystem.spawn_actor_from_class(
        actor_class, _vector(unreal, position), rotator
    )
    if not actor:
        raise RuntimeError("Could not spawn " + name)
    actor.set_actor_label(name)
    tags = []
    if area_id:
        tags.append(unreal.Name("ShipLayout." + area_id))
        if marker_name:
            tags.append(unreal.Name("ShipMarker." + marker_name))
        if catalog_tag:
            tags.append(unreal.Name(catalog_tag))
    for tag in extra_tags:
        tags.append(unreal.Name(tag))
    if tags:
        actor.set_editor_property("tags", tags)
    return actor


def _set_contract_properties(actor, properties, label):
    for name, value in properties.items():
        try:
            actor.set_editor_property(name, value)
        except Exception as error:
            raise RuntimeError(f"{label} contract property {name!r} is unavailable: {error}")


def _validate_mesh_bounds(mesh_asset, name, minimum_expected, maximum_expected):
    bounds = mesh_asset.get_bounding_box()
    minimum = (bounds.min.x, bounds.min.y, bounds.min.z)
    maximum = (bounds.max.x, bounds.max.y, bounds.max.z)
    if any(not math.isfinite(v) for v in minimum + maximum) or any(
        abs(minimum[i] - minimum_expected[i]) > 0.1 or abs(maximum[i] - maximum_expected[i]) > 0.1
        for i in range(3)
    ):
        raise RuntimeError(f"{name} imported bounds/pivot do not match its contract; no map was created.")


def _validate_loaded_geometry_asset(unreal_mod, mesh_asset, name):
    size = MODULE_SIZES[name]
    _validate_mesh_bounds(mesh_asset, name, [-v / 2 for v in size], [v / 2 for v in size])
    mesh_editor = None
    if hasattr(unreal_mod, "get_editor_subsystem") and hasattr(unreal_mod, "StaticMeshEditorSubsystem"):
        if hasattr(unreal_mod, "load_module"):
            unreal_mod.load_module("StaticMeshEditor")
        mesh_editor = unreal_mod.get_editor_subsystem(unreal_mod.StaticMeshEditorSubsystem)
    count = (mesh_editor.get_simple_collision_count(mesh_asset)
             if mesh_editor is not None
             else unreal_mod.EditorStaticMeshLibrary.get_simple_collision_count(mesh_asset))
    if count != 1:
        raise RuntimeError(f"{name} needs one verified simple collision box; no map was created (got {count}).")
    try:
        body = mesh_asset.get_editor_property("body_setup")
        aggregate = body.get_editor_property("agg_geom")
        boxes = aggregate.get_editor_property("box_elems")
        if len(boxes) != 1:
            raise ValueError("expected exactly one box")
        box = boxes[0]
        center = box.get_editor_property("center")
        rotation = box.get_editor_property("rotation")
        values = (center.x, center.y, center.z, rotation.roll, rotation.pitch, rotation.yaw,
                  *(box.get_editor_property(axis) for axis in ("x", "y", "z")))
    except Exception as error:
        raise RuntimeError(f"{name} collision box cannot be inspected; no map was created.") from error
    expected = (0, 0, 0, 0, 0, 0, *size)
    if any(not math.isfinite(actual) or abs(actual - wanted) > 0.1
           for actual, wanted in zip(values, expected)):
        raise RuntimeError(f"{name} collision box does not match mesh bounds; no map was created.")


def _uses_box_deck(layout):
    return layout["runtime_contracts"]["geometry_assets"].get("collision_owner") in (
        BOX_DECK_OWNER,
        "ship_environments",
    )


def _is_prop_actor(actor):
    tags = [str(tag) for tag in actor.get_editor_property("tags")]
    return any(tag.startswith("ShipProp.") for tag in tags)


def _verify_saved_geometry(unreal_mod, layout, tiles):
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    all_actors = unreal_mod.GameplayStatics.get_all_actors_of_class(world, unreal_mod.StaticMeshActor)
    actors = [actor for actor in all_actors if not _is_prop_actor(actor)]
    expected = {f"{tile['owner']}_{index:04d}": tile for index, tile in enumerate(tiles)}
    by_label = {actor.get_actor_label(): actor for actor in actors}
    if len(actors) != len(expected) or len(by_label) != len(actors) or set(by_label) != set(expected):
        raise RuntimeError("Reloaded structural actor labels are missing, extra or duplicated")
    for label, tile in expected.items():
        actor = by_label[label]
        component = actor.static_mesh_component
        mesh = component.get_editor_property("static_mesh")
        pos, rot, scale = actor.get_actor_location(), actor.get_actor_rotation(), actor.get_actor_scale3d()
        values = (pos.x, pos.y, pos.z, rot.roll, rot.pitch, rot.yaw, scale.x, scale.y, scale.z)
        if any(not math.isfinite(value) for value in values):
            raise RuntimeError("Reloaded structural transform is non-finite: " + label)
        wanted = tile["center"]
        yaw_error = (rot.yaw - tile["yaw"] + 180) % 360 - 180
        expected_path = layout["runtime_contracts"]["geometry_assets"]["modules"][tile["module"]]["asset_path"]
        visual_deck = _uses_box_deck(layout) and tile["owner"] == "ShipDeck"
        profile = "NoCollision" if visual_deck else "BlockAll"
        if (any(abs(values[i] - wanted[i]) > 0.1 for i in range(3))
                or any(abs(v) > 0.1 for v in (rot.roll, rot.pitch, yaw_error))
                or any(abs(v - 1) > 0.001 for v in (scale.x, scale.y, scale.z))
                or not mesh or mesh.get_path_name() != expected_path
                or str(component.get_collision_profile_name()) != profile
                or (visual_deck and component.get_collision_enabled() != unreal_mod.CollisionEnabled.NO_COLLISION)
                or (visual_deck and component.get_editor_property("can_ever_affect_navigation") is not False)
                or [str(tag) for tag in actor.get_editor_property("tags")] != ["ShipLayout." + layout["area_id"]]):
            raise RuntimeError("Reloaded structural mesh, transform, tags or collision differs: " + label)


def _spawn_geometry(actor_subsystem, meshes, tile, index, area_id, box_deck=False, materials=None):
    global unreal
    name = f"{tile['owner']}_{index:04d}"
    actor = _spawn_actor(
        actor_subsystem, unreal.StaticMeshActor, name, tile["center"], tile["yaw"], area_id=area_id
    )
    component = actor.static_mesh_component
    component.set_static_mesh(meshes[tile["module"]])
    actor.set_actor_scale3d(_vector(unreal, (1, 1, 1)))
    if materials:
        _apply_tile_material(component, _material_for_tile(area_id, tile, materials))
    if box_deck and tile["owner"] == "ShipDeck":
        component.set_collision_profile_name("NoCollision")
        component.set_editor_property("can_ever_affect_navigation", False)
    else:
        component.set_collision_profile_name("BlockAll")
    return actor


def _validate_box_deck(unreal_mod, actor, layout):
    floor = layout["floor"]
    box = actor.get_editor_property("root_component")
    pos, rot, scale = actor.get_actor_location(), actor.get_actor_rotation(), actor.get_actor_scale3d()
    extent = box.get_unscaled_box_extent() if box else None
    scaled_extent = box.get_scaled_box_extent() if box else None
    values = (pos.x, pos.y, pos.z, rot.roll, rot.pitch, rot.yaw, scale.x, scale.y, scale.z)
    if (any(not math.isfinite(value) for value in values)
            or any(abs(values[i] - floor["center"][i]) > 0.1 for i in range(3))
            or any(abs(v) > 0.1 for v in (rot.roll, rot.pitch, rot.yaw))
            or any(abs(v - 1) > 0.001 for v in (scale.x, scale.y, scale.z))
            or not box or type(box) is not unreal_mod.BoxComponent
            or not extent or not scaled_extent
            or any(not math.isfinite(v) or abs(v - floor["size"][i] / 2) > 0.1
                   for e in (extent, scaled_extent) for i, v in enumerate((e.x, e.y, e.z)))
            or box.get_editor_property("mobility") != unreal_mod.ComponentMobility.STATIC
            or box.get_editor_property("can_ever_affect_navigation") is not True
            or box.get_editor_property("generate_overlap_events") is not False
            or box.is_simulating_physics()
            or box.get_collision_enabled() != unreal_mod.CollisionEnabled.QUERY_AND_PHYSICS
            or box.get_collision_object_type() != unreal_mod.CollisionChannel.ECC_WORLD_STATIC
            or str(box.get_collision_profile_name()) != "BlockAll"
            or box.get_collision_response_to_channel(unreal_mod.CollisionChannel.ECC_PAWN) != unreal_mod.CollisionResponseType.ECR_BLOCK
            or box.get_collision_response_to_channel(unreal_mod.CollisionChannel.ECC_VISIBILITY) != unreal_mod.CollisionResponseType.ECR_BLOCK
            or box.get_collision_response_to_channel(unreal_mod.CollisionChannel.ECC_CAMERA) != unreal_mod.CollisionResponseType.ECR_BLOCK
            or not actor.get_actor_enable_collision()
            or actor.get_editor_property("is_editor_only_actor") is not False
            or [str(tag) for tag in actor.get_editor_property("tags")] != ["ShipLayout." + layout["area_id"]]):
        raise RuntimeError("Continuous deck box differs from the layout/collision contract")


def _spawn_box_deck(unreal_mod, actor_subsystem, layout):
    actor = _spawn_actor(actor_subsystem, unreal_mod.TriggerBox, "ShipDeckCollision",
                         layout["floor"]["center"], area_id=layout["area_id"])
    box = actor.get_editor_property("root_component")
    if not box or type(box) is not unreal_mod.BoxComponent:
        raise RuntimeError("Continuous deck requires an exact UBoxComponent root")
    actor.set_editor_property("is_editor_only_actor", False)
    box.set_mobility(unreal_mod.ComponentMobility.STATIC)
    box.set_box_extent(_vector(unreal_mod, [v / 2 for v in layout["floor"]["size"]]))
    box.set_collision_profile_name("BlockAll")
    box.set_editor_property("generate_overlap_events", False)
    box.set_editor_property("can_ever_affect_navigation", True)
    _validate_box_deck(unreal_mod, actor, layout)
    return actor


def _verify_saved_box_deck(unreal_mod, layout):
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    actors = unreal_mod.GameplayStatics.get_all_actors_of_class(world, unreal_mod.TriggerBox)
    if len(actors) != 1 or actors[0].get_actor_label() != "ShipDeckCollision":
        raise RuntimeError("Reloaded map needs exactly one continuous deck collision box")
    _validate_box_deck(unreal_mod, actors[0], layout)


def _configure_door_actor(actor, door_assets, door_contract, door_name):
    frame_component = actor.get_editor_property("door_frame_mesh")
    leaf_component = actor.get_editor_property("door_mesh")
    if not frame_component or not leaf_component:
        raise RuntimeError("Door actor is missing its authored frame/leaf components: " + door_name)
    _try_set_property(actor, "door_frame_asset", door_assets["frame"])
    _try_set_property(actor, "door_mesh_asset", door_assets["leaf"])
    frame_component.set_static_mesh(door_assets["frame"])
    leaf_component.set_static_mesh(door_assets["leaf"])
    _set_contract_properties(actor, door_contract.get("editor_properties", {}), door_name)


def _verify_saved_doors(unreal_mod, layout, classes):
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    doors = unreal_mod.GameplayStatics.get_all_actors_of_class(world, classes["door"])
    expected_names = {door["name"] for door in layout["doors"]}
    by_label = {door.get_actor_label(): door for door in doors}
    if len(doors) != len(expected_names) or set(by_label) != expected_names:
        raise RuntimeError("Reloaded map door count or labels do not match layout contract")
    expected_leaf = layout["runtime_contracts"]["door_mesh_asset"]["asset_path"]
    expected_frame = layout["runtime_contracts"]["door_frame_asset"]["asset_path"]
    for name, door in by_label.items():
        leaf_asset = door.get_editor_property("door_mesh_asset")
        frame_asset = door.get_editor_property("door_frame_asset")
        leaf_mesh = door.get_editor_property("door_mesh").get_editor_property("static_mesh")
        frame_mesh = door.get_editor_property("door_frame_mesh").get_editor_property("static_mesh")
        if (not leaf_asset or leaf_asset.get_path_name() != expected_leaf
                or not frame_asset or frame_asset.get_path_name() != expected_frame
                or not leaf_mesh or leaf_mesh.get_path_name() != expected_leaf
                or not frame_mesh or frame_mesh.get_path_name() != expected_frame):
            raise RuntimeError("Reloaded door asset bindings did not persist: " + name)


def _configure_extraction_zone(unreal_mod, zone, endpoint_id, radius, hold_seconds):
    endpoint = unreal_mod.ProximaExtractionId()
    endpoint.set_editor_property("value", endpoint_id)
    zone.set_editor_property("available", False)
    zone.set_editor_property("endpoint_id", endpoint)
    zone.set_editor_property("zone_radius", radius)
    zone.set_editor_property("hold_duration_seconds", hold_seconds)
    zone.get_editor_property("trigger_volume").set_sphere_radius(radius)


def _validate_extraction_zone(unreal_mod, zone, interface_class, layout, marker):
    contracts = layout["runtime_contracts"]
    endpoint = contracts["extraction_endpoint_ids"][marker["name"]]
    radius = contracts["extraction_radius_cm"]
    hold = contracts["extraction_hold_seconds"]
    trigger = zone.get_editor_property("trigger_volume")
    def near(actual, expected, tolerance):
        return isinstance(actual, (int, float)) and math.isfinite(actual) and abs(actual - expected) <= tolerance
    if not unreal_mod.SystemLibrary.does_implement_interface(zone, interface_class):
        raise RuntimeError("Extraction zone does not implement the interactable contract: " + marker["name"])
    if (zone.get_editor_property("available") is not False or
            zone.get_editor_property("endpoint_id").get_editor_property("value") != endpoint or
            not near(zone.get_editor_property("zone_radius"), radius, 0.01) or
            not near(zone.get_editor_property("hold_duration_seconds"), hold, 0.01)):
        raise RuntimeError("Extraction zone identity or tuning did not persist: " + marker["name"])
    location = zone.get_actor_location()
    scale = zone.get_actor_scale3d()
    if (any(not near(actual, expected, 0.1) for actual, expected in
            zip((location.x, location.y, location.z), marker["position"])) or
            any(not near(value, 1, 0.001) for value in (scale.x, scale.y, scale.z))):
        raise RuntimeError("Extraction zone root transform differs from marker: " + marker["name"])
    tags = [str(tag) for tag in zone.get_editor_property("tags")]
    expected_tags = {"ShipLayout." + layout["area_id"], "ShipMarker." + marker["name"],
                     "ShipCatalog.Extraction." + endpoint}
    if len(tags) != len(expected_tags) or set(tags) != expected_tags:
        raise RuntimeError("Extraction zone tags do not match marker identity: " + marker["name"])
    ignored_channels = (
        unreal_mod.CollisionChannel.ECC_WORLD_STATIC, unreal_mod.CollisionChannel.ECC_WORLD_DYNAMIC,
        unreal_mod.CollisionChannel.ECC_VISIBILITY, unreal_mod.CollisionChannel.ECC_CAMERA,
        unreal_mod.CollisionChannel.ECC_PHYSICS_BODY, unreal_mod.CollisionChannel.ECC_VEHICLE,
        unreal_mod.CollisionChannel.ECC_DESTRUCTIBLE,
    )
    if (not trigger or not isinstance(trigger, unreal_mod.SphereComponent) or
            zone.get_editor_property("root_component") != trigger or
            not near(trigger.get_unscaled_sphere_radius(), radius, 0.01) or
            not near(trigger.get_scaled_sphere_radius(), radius, 0.01) or
            trigger.get_collision_enabled() != unreal_mod.CollisionEnabled.QUERY_ONLY or
            trigger.get_collision_object_type() != unreal_mod.CollisionChannel.ECC_WORLD_DYNAMIC or
            trigger.get_collision_response_to_channel(unreal_mod.CollisionChannel.ECC_PAWN) != unreal_mod.CollisionResponseType.ECR_OVERLAP or
            any(trigger.get_collision_response_to_channel(channel) != unreal_mod.CollisionResponseType.ECR_IGNORE
                for channel in ignored_channels) or
            trigger.get_editor_property("generate_overlap_events") is not True):
        raise RuntimeError("Extraction zone trigger collision contract differs: " + marker["name"])


def _spawn_extraction_zone(actor_subsystem, actor_class, interface_class, layout, marker):
    contracts = layout["runtime_contracts"]
    zone = _spawn_actor(
        actor_subsystem, actor_class, marker["name"], marker["position"],
        area_id=layout["area_id"], marker_name=marker["name"], catalog_tag=_catalog_marker_tag(layout, marker))
    _configure_extraction_zone(
        unreal, zone, contracts["extraction_endpoint_ids"][marker["name"]],
        contracts["extraction_radius_cm"], contracts["extraction_hold_seconds"])
    _validate_extraction_zone(unreal, zone, interface_class, layout, marker)
    return zone


def _verify_saved_extraction_zones(unreal_mod, layout, classes):
    markers = {m["name"]: m for m in layout["markers"] if m["kind"] == "extraction"}
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    zones = unreal_mod.GameplayStatics.get_all_actors_of_class(world, classes["extraction"])
    if len(zones) != len(markers):
        raise RuntimeError("Reloaded map has the wrong number of extraction zones")
    seen = set()
    for zone in zones:
        marker_tags = [str(tag)[len("ShipMarker."):] for tag in zone.get_editor_property("tags")
                       if str(tag).startswith("ShipMarker.")]
        if len(marker_tags) != 1 or marker_tags[0] not in markers or marker_tags[0] in seen:
            raise RuntimeError("Reloaded extraction zone marker is missing, unexpected or duplicated")
        name = marker_tags[0]
        seen.add(name)
        _validate_extraction_zone(unreal_mod, zone, classes["interactable"], layout, markers[name])


def _spawn_prop_actor(actor_subsystem, mesh_asset, prop_id, position, yaw, area_id):
    actor = _spawn_actor(
        actor_subsystem, unreal.StaticMeshActor, prop_id, position, yaw=yaw,
        area_id=area_id, extra_tags=("ShipProp." + prop_id,),
    )
    component = actor.static_mesh_component
    component.set_static_mesh(mesh_asset)
    actor.set_actor_scale3d(_vector(unreal, (1, 1, 1)))
    component.set_collision_profile_name("NoCollision")
    component.set_editor_property("can_ever_affect_navigation", False)
    return actor


def _spawn_environmental_props(unreal_mod, actor_subsystem, layout):
    area_id = layout["area_id"]
    bindings = layout["runtime_contracts"]["environmental_object_bindings"]["bindings"]
    spawned = []
    for binding in bindings:
        mesh_asset = _load_first_available_asset(unreal_mod, _prop_candidate_paths(binding["asset_path"]))
        if mesh_asset is None:
            unreal_mod.log_warning(f"Environmental prop mesh unavailable, skipping {binding['id']}: {binding['asset_path']}")
            continue
        actor = _spawn_prop_actor(
            actor_subsystem, mesh_asset, binding["id"], binding["position"], binding["yaw"], area_id,
        )
        if binding.get("category") == "luminaire":
            _try_set_property(actor.static_mesh_component, "cast_shadow", False)
        spawned.append(actor)
    return spawned


def _marker_deck_z(layout, marker):
    story_h = (layout.get("verticality") or {}).get("story_height_cm", 450)
    if "deck" in marker:
        return int(marker["deck"]) * story_h
    return max(0, int(marker["position"][2] // story_h)) * story_h


def _extraction_terminal_offset(layout, marker):
    floor = layout["floor"]
    xmin = floor["center"][0] - floor["size"][0] / 2 + 120
    xmax = floor["center"][0] + floor["size"][0] / 2 - 120
    ymin = floor["center"][1] - floor["size"][1] / 2 + 120
    ymax = floor["center"][1] + floor["size"][1] / 2 - 120
    x, y, _ = marker["position"]
    dx = -110 if abs(x - xmin) < abs(x - xmax) else 110
    dy = -110 if abs(y - ymin) < abs(y - ymax) else 110
    tx = max(xmin, min(xmax, x + dx))
    ty = max(ymin, min(ymax, y + dy))
    return [tx, ty, _marker_deck_z(layout, marker)]


def _spawn_gameplay_visual_props(unreal_mod, actor_subsystem, layout):
    """Place non-blocking visual props for loot crates and extraction terminals grounded on their deck Z."""
    area_id = layout["area_id"]
    loot_mesh = _load_first_available_asset(unreal_mod, LOOT_CRATE_CANDIDATES)
    terminal_mesh = _load_first_available_asset(unreal_mod, EXTRACTION_TERMINAL_CANDIDATES)
    for marker in layout["markers"]:
        if marker["kind"] == "loot" and loot_mesh is not None:
            pos = [marker["position"][0], marker["position"][1], _marker_deck_z(layout, marker)]
            _spawn_prop_actor(
                actor_subsystem, loot_mesh, "LootVisual_" + marker["name"], pos, 0.0, area_id,
            )
        elif marker["kind"] == "extraction" and terminal_mesh is not None:
            pos = _extraction_terminal_offset(layout, marker)
            _spawn_prop_actor(
                actor_subsystem, terminal_mesh, "ExtractionTerminal_" + marker["name"], pos, 0.0, area_id,
            )


def _is_multi_story_hism_layout(layout):
    return isinstance(layout.get("verticality"), dict) and layout["floor"]["size"][2] == 50


def build_hism_plan(layout):
    """Build deterministic HISM actor batches for a large-scale multi-story ship layout.

    Returns an ordered list of batch dicts:
      label, mesh_key, asset_path, instances=[(pos, yaw), ...],
      collision_profile, affect_navigation, cast_shadow, material_role
    """
    tiles = plan_layout(layout)
    vert = layout.get("verticality") or {}
    story_h = vert.get("story_height_cm", 450)
    stories = vert.get("stories", 3)

    doorway_jamb_owners = {
        wall["name"] for wall in layout.get("walls", [])
        if wall.get("mesh_role") == "doorway_jamb"
    }

    decks = []
    ceilings = []
    bulkheads = []
    covers = []
    for tile in tiles:
        owner = tile["owner"]
        cx, cy, cz = tile["center"]
        if owner == "ShipOverhead":
            # SM_ShipDeckSpan_1200x1200 top is at local Z=0, bottom at -50 (center -25)
            ceilings.append(([cx, cy, cz + 25.0], tile["yaw"]))
        elif owner == "ShipDeck" or owner.startswith("Deck"):
            decks.append(([cx, cy, cz + 25.0], tile["yaw"]))
        elif tile["module"].startswith("SM_Cover_"):
            covers.append(([cx, cy, cz], tile["yaw"]))
        elif owner in doorway_jamb_owners:
            # Replaced by exact SM_ShipDoorwayWall_1200x60x450 bay spans below
            continue
        else:
            # SM_ShipBulkheadSpan_1200x60x450 spans X=[-600,600], Y=[-30,30], Z=[0,450]
            bulkheads.append(([cx, cy, cz - story_h / 2.0], (tile["yaw"] + 90) % 360))

    doorway_walls = []
    for door in layout.get("doors", []):
        dd = int(door.get("deck", 0))
        x, y, _ = door["center"]
        # SM_ShipDoorwayWall spans X=[-600,600] with opening at X=[-150,150], base at Z=0.
        # axis=='x' means travel along X (wall runs along Y -> yaw=90); axis=='y' means wall runs along X (yaw=0).
        yaw = 90 if door["axis"] == "x" else 0
        doorway_walls.append(([x, y, dd * story_h], yaw))

    ramps = []
    for r in vert.get("ramps", []):
        rcx, rcy, rcz = r["center"]
        ryaw = r.get("yaw", 0)
        rad = math.radians(ryaw)
        base_z = r.get("base_z_cm", rcz - story_h / 2.0)
        # SM_ShipRamp_900x300x450 origin is at bottom-start (X: 0..900, Z: 0..450)
        ramps.append(([rcx - 450.0 * math.cos(rad), rcy - 450.0 * math.sin(rad), base_z], ryaw))

    gantries_closed = [
        (list(g["center"]), g.get("yaw", 0))
        for g in vert.get("gantries", [])
        if g.get("asset") == "SM_ShipGantry_600x300"
    ]
    gantries_open = [
        (list(g["center"]), g.get("yaw", 0))
        for g in vert.get("gantries", [])
        if g.get("asset") == "SM_ShipGantryOpen_600x300"
    ]
    scaffolding = [
        ([s["center"][0], s["center"][1], s["center"][2] - story_h / 2.0], s.get("yaw", 0))
        for s in vert.get("scaffolding", [])
    ]
    vents = [
        ([v["center"][0], v["center"][1], v["center"][2] - 80.0], v.get("yaw", 0))
        for v in vert.get("vents_conduits", [])
    ]

    # Structural columns at mezzanine slab corners supporting upper decks (SM_ShipColumn Z: 0..450)
    columns = []
    seen_col_xy = set()
    for deck_info in vert.get("decks", []):
        if deck_info.get("deck_index") != 1:
            continue
        for slab in deck_info.get("slabs", []):
            cx, cy, _ = slab["center"]
            sx, sy, _ = slab["size"]
            for dx in (-sx / 2 + 150, sx / 2 - 150):
                for dy in (-sy / 2 + 150, sy / 2 - 150):
                    key = (round(cx + dx), round(cy + dy))
                    if key in seen_col_xy:
                        continue
                    seen_col_xy.add(key)
                    for st in range(stories):
                        columns.append(([key[0], key[1], st * story_h], 0))

    batches = [
        {
            "label": "ShipDecks_HISM",
            "mesh_key": "SM_ShipDeckSpan_1200x1200",
            "asset_path": None,
            "instances": decks,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "deck",
        },
        {
            "label": "ShipCeilings_HISM",
            "mesh_key": "SM_ShipDeckSpan_1200x1200",
            "asset_path": None,
            "instances": ceilings,
            "collision_profile": "BlockAll",
            "affect_navigation": False,
            "cast_shadow": True,
            "material_role": "overhead",
            "instance_scale": (1.008, 1.008, 1.0),
        },
        {
            "label": "ShipBulkheads_HISM",
            "mesh_key": "SM_ShipBulkheadSpan_1200x60x450",
            "asset_path": None,
            "instances": bulkheads,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "wall",
        },
        {
            "label": "ShipDoorwayWalls_HISM",
            "mesh_key": "SM_ShipDoorwayWall_1200x60x450",
            "asset_path": None,
            "instances": doorway_walls,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "wall",
        },
        {
            "label": "ShipCover_HISM",
            "mesh_key": "SM_Cover_300",
            "asset_path": None,
            "instances": covers,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "cover",
        },
        {
            "label": "ShipRamps_HISM",
            "mesh_key": "SM_ShipRamp_900x300x450",
            "asset_path": None,
            "instances": ramps,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "ramp",
        },
        {
            "label": "ShipGantries_HISM",
            "mesh_key": "SM_ShipGantry_600x300",
            "asset_path": None,
            "instances": gantries_closed,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "gantry",
        },
        {
            "label": "ShipGantriesOpen_HISM",
            "mesh_key": "SM_ShipGantryOpen_600x300",
            "asset_path": None,
            "instances": gantries_open,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "gantry",
        },
        {
            "label": "ShipScaffolding_HISM",
            "mesh_key": "SM_ShipScaffolding_300x300x450",
            "asset_path": None,
            "instances": scaffolding,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "scaffolding",
        },
        {
            "label": "ShipVents_HISM",
            "mesh_key": "SM_ShipVentConduit_600x180x160",
            "asset_path": None,
            "instances": vents,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "vent",
        },
        {
            "label": "ShipColumns_HISM",
            "mesh_key": "SM_ShipColumn",
            "asset_path": None,
            "instances": columns,
            "collision_profile": "BlockAll",
            "affect_navigation": True,
            "cast_shadow": True,
            "material_role": "column",
        },
    ]

    # Group environmental props & luminaires by unique asset path into HISM batches
    bindings = layout["runtime_contracts"]["environmental_object_bindings"]["bindings"]
    prop_groups = {}
    luminaire_groups = {}
    for binding in bindings:
        ap = binding["asset_path"]
        entry = (list(binding["position"]), binding.get("yaw", 0))
        if binding.get("category") == "luminaire":
            luminaire_groups.setdefault(ap, []).append(entry)
        else:
            prop_groups.setdefault(ap, []).append((entry, binding.get("category", "prop")))

    for idx, (ap, items) in enumerate(sorted(prop_groups.items())):
        mesh_name = ap.split(".")[-1]
        is_signage = all(cat == "signage" for _, cat in items)
        batches.append({
            "label": f"ShipProps_HISM_{idx:02d}_{mesh_name}",
            "mesh_key": mesh_name,
            "asset_path": ap,
            "instances": [inst for inst, _ in items],
            "collision_profile": "NoCollision" if is_signage else "BlockAll",
            "affect_navigation": not is_signage,
            "cast_shadow": not is_signage,
            "material_role": None,
        })

    for idx, (ap, items) in enumerate(sorted(luminaire_groups.items())):
        mesh_name = ap.split(".")[-1]
        label = "ShipLuminaires_HISM" if idx == 0 else f"ShipLuminaires_HISM_{idx:02d}"
        batches.append({
            "label": label,
            "mesh_key": mesh_name,
            "asset_path": ap,
            "instances": items,
            "collision_profile": "NoCollision",
            "affect_navigation": False,
            "cast_shadow": False,
            "material_role": None,
        })

    return [b for b in batches if b["instances"]]


def _load_hism_mesh(unreal_mod, mesh_key, explicit_asset_path=None):
    """Load target HISM StaticMesh asset; returns (mesh_asset, scale_xyz)."""
    if explicit_asset_path:
        mesh = _load_first_available_asset(unreal_mod, _prop_candidate_paths(explicit_asset_path))
        if mesh is not None:
            return mesh, (1.0, 1.0, 1.0)
        if "Light" in mesh_key or "Luminaire" in mesh_key:
            fallback = _load_first_available_asset(
                unreal_mod, ("/Game/ShipArt/Props/SM_Luminaire_180.SM_Luminaire_180",)
            )
            if fallback is not None:
                return fallback, (1.0, 1.0, 1.0)
        return None, (1.0, 1.0, 1.0)

    spec = HISM_MESH_FALLBACKS.get(mesh_key)
    if spec is None:
        mesh = _load_first_available_asset(unreal_mod, _prop_candidate_paths(mesh_key))
        return mesh, (1.0, 1.0, 1.0)

    primary_paths, (fallback_path, fallback_scale) = spec
    mesh = _load_first_available_asset(unreal_mod, primary_paths)
    if mesh is not None:
        return mesh, (1.0, 1.0, 1.0)
    fallback_mesh = _load_first_available_asset(unreal_mod, (fallback_path,))
    if fallback_mesh is not None:
        unreal_mod.log_warning(
            f"Using owned ship-kit fallback {fallback_path} (scale {fallback_scale}) for {mesh_key}"
        )
        return fallback_mesh, fallback_scale
    return None, (1.0, 1.0, 1.0)


def _attach_hism_component(unreal_mod, actor):
    """Create and attach a serialized HierarchicalInstancedStaticMeshComponent on actor."""
    comp_class = getattr(
        unreal_mod,
        "HierarchicalInstancedStaticMeshComponent",
        getattr(unreal_mod, "InstancedStaticMeshComponent", None),
    )
    if comp_class is None:
        raise RuntimeError("Neither HierarchicalInstancedStaticMeshComponent nor InstancedStaticMeshComponent is available")

    subsys = None
    if hasattr(unreal_mod, "get_engine_subsystem") and hasattr(unreal_mod, "SubobjectDataSubsystem"):
        subsys = unreal_mod.get_engine_subsystem(unreal_mod.SubobjectDataSubsystem)
    if subsys is not None:
        handles = subsys.k2_gather_subobject_data_for_instance(actor)
        if handles:
            params = unreal_mod.AddNewSubobjectParams(
                parent_handle=handles[0],
                new_class=comp_class,
            )
            new_handle, _fail_reason = subsys.add_new_subobject(params)
            if hasattr(unreal_mod, "SubobjectDataBlueprintFunctionLibrary"):
                lib = unreal_mod.SubobjectDataBlueprintFunctionLibrary
                data = lib.get_data(new_handle)
                comp = lib.get_associated_object(data)
                if comp is not None:
                    return comp
        comp = actor.get_component_by_class(comp_class)
        if comp is not None:
            return comp
    raise RuntimeError("Could not attach serialized HISM component to actor: " + actor.get_actor_label())


def _spawn_hism_actor(unreal_mod, actor_subsystem, batch, mesh_asset, scale_xyz, area_id, materials=None):
    actor = _spawn_actor(
        actor_subsystem,
        unreal_mod.Actor,
        batch["label"],
        [0.0, 0.0, 0.0],
        yaw=0.0,
        area_id=area_id,
        extra_tags=("ShipHISM." + batch["label"],),
    )
    hism = _attach_hism_component(unreal_mod, actor)
    _try_set_property(hism, "mobility", unreal_mod.ComponentMobility.STATIC)
    hism.set_static_mesh(mesh_asset)
    hism.set_collision_profile_name(batch["collision_profile"])
    _try_set_property(hism, "can_ever_affect_navigation", bool(batch["affect_navigation"]))
    _try_set_property(hism, "cast_shadow", bool(batch["cast_shadow"]))

    role = batch.get("material_role")
    if role and materials:
        mat_key = SECTOR_MATERIAL_ROLES.get(area_id, {}).get(role)
        if mat_key and mat_key in materials:
            _apply_tile_material(hism, materials[mat_key])

    batch_scale = batch.get("instance_scale", (1.0, 1.0, 1.0))
    effective_scale = (
        scale_xyz[0] * batch_scale[0],
        scale_xyz[1] * batch_scale[1],
        scale_xyz[2] * batch_scale[2],
    )
    scale_vec = _vector(unreal_mod, effective_scale)
    transforms = [
        unreal_mod.Transform(
            location=_vector(unreal_mod, pos),
            rotation=unreal_mod.Rotator(pitch=0.0, yaw=float(yaw), roll=0.0),
            scale=scale_vec,
        )
        for pos, yaw in batch["instances"]
    ]
    if hasattr(hism, "add_instances"):
        hism.add_instances(transforms, False, True, bool(batch["affect_navigation"]))
    else:
        for transform in transforms:
            hism.add_instance(transform, True)
    return actor, hism


def _verify_saved_hism_actors(unreal_mod, layout, expected_counts):
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    actors = unreal_mod.GameplayStatics.get_all_actors_of_class(world, unreal_mod.Actor)
    found = {}
    hism_cls = getattr(
        unreal_mod,
        "HierarchicalInstancedStaticMeshComponent",
        getattr(unreal_mod, "InstancedStaticMeshComponent", None),
    )
    for actor in actors:
        tags = [str(tag) for tag in actor.get_editor_property("tags")]
        hism_tags = [t[len("ShipHISM."):] for t in tags if t.startswith("ShipHISM.")]
        if not hism_tags:
            continue
        label = hism_tags[0]
        comp = actor.get_component_by_class(hism_cls) if hism_cls else None
        if comp is None:
            raise RuntimeError("Reloaded HISM actor is missing its HISM component: " + label)
        found[label] = comp.get_instance_count()
    for label, wanted_count in expected_counts.items():
        if found.get(label) != wanted_count:
            raise RuntimeError(
                f"Reloaded HISM batch {label} instance count mismatch: expected {wanted_count}, got {found.get(label)}"
            )


def _configure_light_component(unreal_mod, component, color, intensity, radius, cast_shadows=True,
                               temp_k=None, inverse_squared=True):
    _try_set_property(component, "mobility", unreal_mod.ComponentMobility.MOVABLE)
    if inverse_squared:
        if hasattr(unreal_mod, "LightUnits") and hasattr(unreal_mod.LightUnits, "LUMENS"):
            _try_set_property(component, "intensity_units", unreal_mod.LightUnits.LUMENS)
        _try_set_property(component, "use_inverse_squared_falloff", True)
    else:
        if hasattr(unreal_mod, "LightUnits") and hasattr(unreal_mod.LightUnits, "UNITLESS"):
            _try_set_property(component, "intensity_units", unreal_mod.LightUnits.UNITLESS)
        _try_set_property(component, "use_inverse_squared_falloff", False)
        _try_set_property(component, "light_falloff_exponent", 1.8)
    _try_set_property(component, "intensity", float(intensity))
    _try_set_property(component, "attenuation_radius", float(radius))
    _try_set_property(component, "light_color", unreal_mod.Color(
        int(max(0, min(255, round(color[0] * 255)))),
        int(max(0, min(255, round(color[1] * 255)))),
        int(max(0, min(255, round(color[2] * 255)))),
        255,
    ))
    if temp_k is not None:
        _try_set_property(component, "use_temperature", True)
        _try_set_property(component, "temperature", float(temp_k))
    _try_set_property(component, "cast_shadows", bool(cast_shadows))
    _try_set_property(component, "volumetric_scattering_intensity", 0.25 if cast_shadows else 0.05)


def _spawn_rect_light(unreal_mod, actor_subsystem, name, position, yaw, color, intensity, radius, area_id, temp_k,
                      source_width=600.0, source_height=300.0):
    actor = _spawn_actor(
        actor_subsystem, unreal_mod.RectLight, name, position,
        yaw=yaw, pitch=-90.0, area_id=area_id,
    )
    component = actor.get_component_by_class(unreal_mod.RectLightComponent)
    if component:
        _configure_light_component(unreal_mod, component, color, intensity, radius, cast_shadows=True, temp_k=temp_k)
        _try_set_property(component, "source_width", float(source_width))
        _try_set_property(component, "source_height", float(source_height))
        _try_set_property(component, "barn_door_angle", 85.0)
    return actor


def _spawn_point_light(unreal_mod, actor_subsystem, name, position, color, intensity, radius, area_id,
                       cast_shadows=False, temp_k=None, inverse_squared=True):
    actor = _spawn_actor(
        actor_subsystem, unreal_mod.PointLight, name, position, area_id=area_id,
    )
    component = actor.get_component_by_class(unreal_mod.PointLightComponent)
    if component:
        _configure_light_component(
            unreal_mod, component, color, intensity, radius, cast_shadows=cast_shadows,
            temp_k=temp_k, inverse_squared=inverse_squared,
        )
        _try_set_property(component, "source_radius", 36.0)
    return actor


def _spawn_post_process_volume(unreal_mod, actor_subsystem, layout):
    floor_center = layout["floor"]["center"]
    total_h = (layout.get("verticality") or {}).get("total_height_cm", 600)
    actor = _spawn_actor(
        actor_subsystem, unreal_mod.PostProcessVolume, "ShipPostProcessVolume",
        [floor_center[0], floor_center[1], total_h / 2], area_id=layout["area_id"],
    )
    _try_set_property(actor, ("unbound", "infinite_extent"), True)
    try:
        settings = actor.get_editor_property("settings")
    except Exception:
        settings = None
    if settings is not None:
        _try_set_property(settings, "override_auto_exposure_min_brightness", True)
        _try_set_property(settings, "override_auto_exposure_max_brightness", True)
        _try_set_property(settings, "override_auto_exposure_bias", True)
        _try_set_property(settings, ("auto_exposure_min_brightness", "min_ev100"), 0.25)
        _try_set_property(settings, ("auto_exposure_max_brightness", "max_ev100"), 2.8)
        _try_set_property(settings, "auto_exposure_bias", -0.35)
        _try_set_property(settings, "override_bloom_intensity", True)
        _try_set_property(settings, "bloom_intensity", 0.25)
        _try_set_property(settings, "override_vignette_intensity", True)
        _try_set_property(settings, "vignette_intensity", 0.35)
        _try_set_property(actor, "settings", settings)
    return actor


def _spawn_ship_fog(unreal_mod, actor_subsystem, layout, profile):
    floor_center = layout["floor"]["center"]
    actor = _spawn_actor(
        actor_subsystem, unreal_mod.ExponentialHeightFog, "ShipAtmosphericFog",
        [floor_center[0], floor_center[1], 120], area_id=layout["area_id"],
    )
    component = actor.get_component_by_class(unreal_mod.ExponentialHeightFogComponent)
    if component:
        _try_set_property(component, "fog_density", float(profile["fog_density"]))
        _try_set_property(component, "fog_height_falloff", 0.08)
        _try_set_property(component, "start_distance", 450.0)
        _try_set_property(component, "fog_inscattering_color", unreal_mod.LinearColor(*profile["fog_color"], 1.0))
        _try_set_property(component, ("volumetric_fog", "enable_volumetric_fog"), True)
        _try_set_property(component, "volumetric_fog_scattering_distribution", 0.25)
    return actor


def _spawn_reflection_captures(unreal_mod, actor_subsystem, layout):
    capture_cls = getattr(unreal_mod, "SphereReflectionCapture", None)
    if capture_cls is None:
        return []
    comp_cls = getattr(unreal_mod, "SphereReflectionCaptureComponent", None)
    area_id = layout["area_id"]
    w, d, _ = layout["floor"]["size"]
    xy_points = (
        (w * 0.25, d * 0.25),
        (w * 0.75, d * 0.25),
        (w * 0.25, d * 0.75),
        (w * 0.75, d * 0.75),
        (w * 0.50, d * 0.50),
    )
    spawned = []
    probe_idx = 0
    for z_probe in (300.0, 750.0):
        for px, py in xy_points:
            actor = _spawn_actor(
                actor_subsystem, capture_cls, f"ReflectionCapture_{probe_idx:02d}",
                [px, py, z_probe], area_id=area_id,
            )
            comp = actor.get_component_by_class(comp_cls) if comp_cls is not None else None
            if comp is None:
                try:
                    comp = actor.get_editor_property("capture_component")
                except Exception:
                    comp = None
            if comp is not None:
                _try_set_property(comp, "influence_radius", 6000.0)
                _try_set_property(comp, "brightness", 1.2)
            spawned.append(actor)
            probe_idx += 1
    return spawned


def _spawn_lighting_and_atmosphere(unreal_mod, actor_subsystem, layout):
    area_id = layout["area_id"]
    style = layout.get("style") or SECTOR_STYLE_MAP.get(area_id, "industrial")
    profile = SECTOR_LIGHTING_PROFILES.get(area_id) or STYLE_LIGHTING_PROFILES[style]
    w, d, _ = layout["floor"]["size"]
    vert = layout.get("verticality") or {}
    stories = vert.get("stories", 3)
    story_h = vert.get("story_height_cm", 450)
    total_h = vert.get("total_height_cm", stories * story_h)

    # 4x4 grid of MOVABLE overhead bay RectLights illuminating the soaring multi-story volume
    rect_idx = 0
    for ix in range(4):
        lx = w * (ix + 0.5) / 4.0
        for iy in range(4):
            ly = d * (iy + 0.5) / 4.0
            _spawn_rect_light(
                unreal_mod, actor_subsystem, f"OverheadLight_{rect_idx:02d}",
                [lx, ly, total_h - 80.0], 0.0 if rect_idx % 2 == 0 else 90.0,
                profile["overhead_color"], profile["overhead_intensity"], profile["overhead_radius"],
                area_id, profile["overhead_temp_k"],
            )
            rect_idx += 1

    # Upper mezzanine (Deck 1) and overhead gantry (Deck 2/3) accent PointLights
    accent_positions = []
    for ix in (0.18, 0.50, 0.82):
        for iy in (0.22, 0.78):
            accent_positions.append([w * ix, d * iy, story_h + 320.0])  # Deck 1 mezzanine
    for ix in (0.30, 0.70):
        for iy in (0.35, 0.65):
            accent_positions.append([w * ix, d * iy, story_h * 2 + 280.0])  # Deck 2 gantries
    if stories >= 4:
        accent_positions.append([w * 0.38, d * 0.50, story_h * 3 + 260.0])  # Deck 3 crown
        accent_positions.append([w * 0.62, d * 0.50, story_h * 3 + 260.0])

    for idx, pos in enumerate(accent_positions):
        _spawn_point_light(
            unreal_mod, actor_subsystem, f"SectorAccentLight_{idx:02d}", pos,
            profile["accent_color"], profile["accent_intensity"], profile["accent_radius"],
            area_id, cast_shadows=False, temp_k=profile["accent_temp_k"],
        )

    # Soft non-inverse-square GI bounce fill PointLights on Deck 0 & Deck 1
    fill_idx = 0
    for z_fill in (280.0, story_h + 260.0):
        for ix in (0.20, 0.50, 0.80):
            for iy in (0.25, 0.75):
                _spawn_point_light(
                    unreal_mod, actor_subsystem, f"CorridorFillLight_{fill_idx:02d}",
                    [w * ix, d * iy, z_fill],
                    profile["fill_color"], profile["fill_intensity"], profile["fill_radius"],
                    area_id, cast_shadows=False, inverse_squared=False,
                )
                fill_idx += 1

    # Emerald extraction beacons at every extraction zone
    for marker in layout["markers"]:
        if marker["kind"] == "extraction":
            ex, ey, _ = marker["position"]
            ez = _marker_deck_z(layout, marker) + 240.0
            _spawn_point_light(
                unreal_mod, actor_subsystem, "ExtractionBeaconLight_" + marker["name"],
                [ex, ey, ez], EXTRACTION_BEACON_COLOR, 24000.0, 1800.0,
                area_id, cast_shadows=False,
            )

    _spawn_post_process_volume(unreal_mod, actor_subsystem, layout)
    _spawn_ship_fog(unreal_mod, actor_subsystem, layout, profile)


def _rebuild_navigation(unreal_mod):
    world = unreal_mod.EditorLevelLibrary.get_editor_world()
    if not world:
        return
    recast_cls = getattr(unreal_mod, "RecastNavMesh", None)
    if recast_cls is not None:
        try:
            existing = unreal_mod.GameplayStatics.get_all_actors_of_class(world, recast_cls)
        except Exception:
            existing = []
        if not existing:
            try:
                actor_subsystem = unreal_mod.get_editor_subsystem(unreal_mod.EditorActorSubsystem)
                recast = actor_subsystem.spawn_actor_from_class(
                    recast_cls,
                    unreal_mod.Vector(0.0, 0.0, 0.0),
                    unreal_mod.Rotator(),
                )
                if recast:
                    recast.set_actor_label("RecastNavMesh-Default")
                    rt_enum = getattr(unreal_mod, "RuntimeGenerationType", None)
                    if rt_enum is not None and hasattr(rt_enum, "DYNAMIC"):
                        _try_set_property(recast, "runtime_generation", rt_enum.DYNAMIC)
            except Exception as exc:
                if hasattr(unreal_mod, "log_warning"):
                    unreal_mod.log_warning(f"Could not spawn RecastNavMesh: {exc}")
    try:
        nav_sys = unreal_mod.NavigationSystemV1.get_navigation_system(world)
        if nav_sys and hasattr(nav_sys, "build"):
            nav_sys.build()
    except Exception:
        pass
    try:
        unreal_mod.SystemLibrary.execute_console_command(world, "RebuildNavigation")
    except Exception:
        pass


def _spawn_gameplay_actors_and_nav(actor_subsystem, layout, door_assets, classes):
    area_id = layout["area_id"]
    door_contract = layout["runtime_contracts"]["door_actor"]
    for door in layout["doors"]:
        yaw = 0.0 if door["axis"] == "x" else 90.0
        x, y, z = door["center"]
        half_width = door["clear_width_cm"] / 2
        door_z = z - door["clear_height_cm"] / 2 + 2.0
        actor_position = [x, y - half_width, door_z] if door["axis"] == "x" else [
            x + half_width, y, door_z
        ]
        actor = _spawn_actor(
            actor_subsystem, classes["door"], door["name"], actor_position, yaw, area_id, door["name"]
        )
        _configure_door_actor(actor, door_assets, door_contract, door["name"])

    extraction_markers = [marker for marker in layout["markers"] if marker["kind"] == "extraction"]
    for marker in extraction_markers:
        _spawn_extraction_zone(actor_subsystem, classes["extraction"], classes["interactable"], layout, marker)

    for marker in layout["markers"]:
        kind, name, position = marker["kind"], marker["name"], marker["position"]
        catalog_tag = _catalog_marker_tag(layout, marker)
        if kind == "spawn":
            _spawn_actor(actor_subsystem, unreal.PlayerStart, name, position, area_id=area_id, marker_name=name)
        elif kind == "guard":
            _spawn_actor(
                actor_subsystem, classes["guard"], name, position, area_id=area_id,
                marker_name=name, catalog_tag=catalog_tag,
            )
        elif kind == "boss":
            boss_id = marker.get("boss_id", "")
            # Spawn uniquely tagged ATargetPoint anchor + combat AProximaGuardActor at every Boss post
            _spawn_actor(
                actor_subsystem, unreal.TargetPoint, name + "_Anchor", position, area_id=area_id,
                marker_name=name, catalog_tag=catalog_tag,
            )
            extra = ("ShipBoss." + boss_id, "ShipBossMarker." + name) if boss_id else ("ShipBossMarker." + name,)
            _spawn_actor(
                actor_subsystem, classes["guard"], name, position, area_id=area_id,
                extra_tags=extra,
            )
        elif kind == "loot":
            # ProximaRaidWorldLootComposition locates the uniquely tagged ATargetPoint
            # and spawns AProximaLootSource on server admission.
            _spawn_actor(
                actor_subsystem, unreal.TargetPoint, name, position, area_id=area_id,
                marker_name=name, catalog_tag=catalog_tag,
            )
        elif kind in ("observation", "route", "patrol", "civilian_post_anchor", "civilian_waypoint"):
            _spawn_actor(
                actor_subsystem, unreal.TargetPoint, name, position, area_id=area_id,
                marker_name=name, catalog_tag=catalog_tag,
            )

    nav = _spawn_actor(
        actor_subsystem, unreal.NavMeshBoundsVolume, "ShipNavigationBounds", layout["nav"]["center"]
    )
    _, default_extent = nav.get_actor_bounds(False)
    if min(default_extent.x, default_extent.y, default_extent.z) <= 0:
        raise RuntimeError("Nav bounds volume has no brush extent; map was not saved.")
    desired = layout["nav"]["extent"]
    nav.set_actor_scale3d(
        unreal.Vector(
            desired[0] / default_extent.x,
            desired[1] / default_extent.y,
            desired[2] / default_extent.z,
        )
    )


def _author_hism_layout(layout, door_assets, classes, materials=None):
    map_path = layout["map"]
    if map_path != EXPECTED_MAPS[layout["area_id"]]:
        raise RuntimeError("Map path changed after validation: " + map_path)

    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if unreal.EditorAssetLibrary.does_asset_exist(map_path):
        unreal.EditorAssetLibrary.delete_asset(map_path)
    if not level_subsystem.new_level(map_path):
        raise RuntimeError("Could not create " + map_path)

    area_id = layout["area_id"]
    hism_batches = build_hism_plan(layout)
    expected_counts = {}
    for batch in hism_batches:
        mesh_asset, scale_xyz = _load_hism_mesh(unreal, batch["mesh_key"], batch["asset_path"])
        if mesh_asset is None:
            unreal.log_warning(f"Skipping HISM batch {batch['label']}: mesh unavailable ({batch['mesh_key']})")
            continue
        _spawn_hism_actor(unreal, actor_subsystem, batch, mesh_asset, scale_xyz, area_id, materials=materials)
        expected_counts[batch["label"]] = len(batch["instances"])

    _spawn_gameplay_visual_props(unreal, actor_subsystem, layout)
    _spawn_lighting_and_atmosphere(unreal, actor_subsystem, layout)
    _spawn_gameplay_actors_and_nav(actor_subsystem, layout, door_assets, classes)

    _rebuild_navigation(unreal)
    if not level_subsystem.save_current_level():
        raise RuntimeError("Level save failed; inspect editor log and partial map.")
    if not level_subsystem.load_level(map_path):
        raise RuntimeError("Saved level could not be reloaded; quarantine the partial map: " + map_path)
    try:
        _verify_saved_hism_actors(unreal, layout, expected_counts)
        _verify_saved_doors(unreal, layout, classes)
        _verify_saved_extraction_zones(unreal, layout, classes)
    except Exception as error:
        raise RuntimeError("Saved level failed HISM/door/extraction verification; quarantine the map: " + map_path) from error
    unreal.log(
        f"SHIP_RAID_MAP_SAVED: {map_path} "
        f"(HISM batches={len(expected_counts)}, total instances={sum(expected_counts.values())})"
    )


def _author_layout(layout, geometry_meshes, door_assets, classes, tiles, materials=None):
    if _is_multi_story_hism_layout(layout):
        return _author_hism_layout(layout, door_assets, classes, materials=materials)

    map_path = layout["map"]
    if map_path != EXPECTED_MAPS[layout["area_id"]]:
        raise RuntimeError("Map path changed after validation: " + map_path)

    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if unreal.EditorAssetLibrary.does_asset_exist(map_path):
        unreal.EditorAssetLibrary.delete_asset(map_path)
    if not level_subsystem.new_level(map_path):
        raise RuntimeError("Could not create " + map_path)

    area_id = layout["area_id"]
    box_deck = _uses_box_deck(layout)
    if box_deck:
        _spawn_box_deck(unreal, actor_subsystem, layout)
    for index, tile in enumerate(tiles):
        _spawn_geometry(actor_subsystem, geometry_meshes, tile, index, area_id, box_deck, materials=materials)

    _spawn_environmental_props(unreal, actor_subsystem, layout)
    _spawn_gameplay_visual_props(unreal, actor_subsystem, layout)
    _spawn_lighting_and_atmosphere(unreal, actor_subsystem, layout)
    _spawn_gameplay_actors_and_nav(actor_subsystem, layout, door_assets, classes)

    _rebuild_navigation(unreal)
    if not level_subsystem.save_current_level():
        raise RuntimeError("Level save failed; inspect editor log and partial map.")
    if not level_subsystem.load_level(map_path):
        raise RuntimeError("Saved level could not be reloaded; quarantine the partial map: " + map_path)
    try:
        _verify_saved_geometry(unreal, layout, tiles)
        if box_deck:
            _verify_saved_box_deck(unreal, layout)
        _verify_saved_doors(unreal, layout, classes)
        _verify_saved_extraction_zones(unreal, layout, classes)
    except Exception as error:
        raise RuntimeError("Saved level failed geometry/door/extraction verification; quarantine the map: " + map_path) from error
    unreal.log("SHIP_RAID_MAP_SAVED: " + map_path)


def main():
    global unreal
    layouts = load_layouts()
    errors = validate_all(layouts)
    if errors:
        raise RuntimeError("Ship layout preflight failed: " + "; ".join(errors))
    selected = _validate_runtime_contracts(layouts, _selected_area_id())
    allow_overwrite = _allow_overwrite()

    import unreal

    class_paths = set(NATIVE_CLASSES.values())
    for layout in selected.values():
        class_paths.add(layout["runtime_contracts"]["door_actor"]["class_path"])
    loaded_classes = {path: unreal.load_class(None, path) for path in class_paths}
    if any(actor_class is None for actor_class in loaded_classes.values()):
        raise RuntimeError("Compiled project module does not expose every required ship-map actor class.")
    materials = _load_sector_materials(unreal)
    assets_by_area = {}
    geometry_by_area = {}
    tiles_by_area = {}
    for layout in selected.values():
        if not allow_overwrite and unreal.EditorAssetLibrary.does_asset_exist(layout["map"]):
            raise RuntimeError("Refusing to overwrite existing level: " + layout["map"])
        door_contracts = layout["runtime_contracts"]
        leaf = unreal.load_asset(door_contracts["door_mesh_asset"]["asset_path"])
        frame = unreal.load_asset(door_contracts["door_frame_asset"]["asset_path"])
        if leaf is None or frame is None:
            raise RuntimeError("Approved door leaf/frame asset is unavailable; no map was created.")
        for mesh, contract in ((leaf, door_contracts["door_mesh_asset"]),
                               (frame, door_contracts["door_frame_asset"])):
            source_path = ROOT / contract["source_path"]
            if not source_path.is_file():
                raise RuntimeError("Source-controlled door mesh source is missing: " + str(source_path))
            _validate_mesh_bounds(mesh, contract["asset_path"],
                                  contract["bounds_min_cm"], contract["bounds_max_cm"])
        assets_by_area[layout["area_id"]] = {"leaf": leaf, "frame": frame}
        tiles = plan_layout(layout)
        geometry_meshes = {}
        if not _is_multi_story_hism_layout(layout):
            for name in {tile["module"] for tile in tiles}:
                mesh_contract = layout["runtime_contracts"]["geometry_assets"]["modules"][name]
                mesh_asset = unreal.load_asset(mesh_contract["asset_path"])
                if mesh_asset is None:
                    raise RuntimeError(f"Approved {name} mesh asset is unavailable; no map was created.")
                _validate_loaded_geometry_asset(unreal, mesh_asset, name)
                geometry_meshes[name] = mesh_asset
        geometry_by_area[layout["area_id"]] = geometry_meshes
        tiles_by_area[layout["area_id"]] = tiles

    for layout in selected.values():
        classes = {
            name: loaded_classes[path]
            for name, path in NATIVE_CLASSES.items()
        }
        classes["door"] = loaded_classes[layout["runtime_contracts"]["door_actor"]["class_path"]]
        _author_layout(
            layout, geometry_by_area[layout["area_id"]], assets_by_area[layout["area_id"]], classes,
            tiles_by_area[layout["area_id"]], materials=materials,
        )


if __name__ == "__main__":
    main()

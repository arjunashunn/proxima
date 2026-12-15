"""Author approved ship raid maps inside UnrealEditor using source layout data.

Run only after the project module and gameplay-owned actor contracts are already
available. This script never builds code and refuses incomplete map contracts.
"""

import math
import json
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
from tile_ship_geometry import MODULE_SIZES, plan_layout  # noqa: E402
from runtime_contracts import CATALOG, GEOMETRY_ROOT, validate_drafts  # noqa: E402


NATIVE_CLASSES = {
    "guard": "/Script/proxima.ProximaGuardActor",
    "extraction": "/Script/proxima.ProximaExtractionZone",
    "interactable": "/Script/proxima.ProximaInteractable",
}
ASSET_ROOT = GEOMETRY_ROOT
BOX_DECK_OWNER = "static_mesh_components_with_box_deck"


def _selected_area_id():
    if "--area-id" not in sys.argv:
        return None
    index = sys.argv.index("--area-id")
    if index + 1 >= len(sys.argv):
        raise RuntimeError("--area-id requires a stable ship area ID")
    return sys.argv[index + 1]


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
        geometry = layout["runtime_contracts"]["geometry_assets"]
        if not isinstance(geometry, dict) or geometry.get("owner_approved") is not True:
            raise RuntimeError(f"{area_id}: geometry meshes require explicit content-owner approval")
        if geometry.get("collision_owner") not in ("static_mesh_components", BOX_DECK_OWNER):
            raise RuntimeError(f"{area_id}: structural collision ownership is unsupported")
        if (geometry["collision_owner"] == BOX_DECK_OWNER and
                geometry.get("box_deck_owner_approved") is not True):
            raise RuntimeError(f"{area_id}: continuous box deck requires explicit owner approval")
        modules = geometry.get("modules")
        if not isinstance(modules, dict):
            raise RuntimeError(f"{area_id}: approved modular geometry contracts are required")
        for name in {tile["module"] for tile in plan_layout(layout)}:
            mesh = modules.get(name)
            if (
                not isinstance(mesh, dict)
                or mesh.get("asset_path") != ASSET_ROOT + name + "." + name
                or mesh.get("owner_approved") is not True
                or mesh.get("collision_box_matches_bounds") is not True
                or mesh.get("source_path") != "content/ship-art/kit/" + name + ".obj"
                or not (ROOT / mesh["source_path"]).is_file()
            ):
                raise RuntimeError(f"{area_id}: approved centered {name} mesh and simple-box collision contract required")
            if mesh.get("base_size_cm") != list(MODULE_SIZES[name]):
                raise RuntimeError(f"{area_id}: {name} must use its unscaled authored dimensions")
        doors = layout["runtime_contracts"]["door_actor"]
        if not isinstance(doors, dict) or not doors.get("class_path") or not doors.get("owner_verified_interactable"):
            raise RuntimeError(f"{area_id}: door actor must have an owner-verified interactable class contract")
        door_mesh = layout["runtime_contracts"]["door_mesh_asset"]
        door_frame = layout["runtime_contracts"]["door_frame_asset"]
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
        door_clearance = ("verified_for_box_deck_and_tiled_walls"
                          if geometry["collision_owner"] == BOX_DECK_OWNER
                          else "verified_for_tiled_collision")
        if layout["runtime_contracts"]["door_swing_clearance"] != door_clearance:
            raise RuntimeError(f"{area_id}: door sweeps against the selected collision layout must be verified")
        endpoints = layout["runtime_contracts"]["extraction_endpoint_ids"]
        marker_names = {m["name"] for m in layout["markers"] if m["kind"] == "extraction"}
        if (not isinstance(endpoints, dict) or set(endpoints) != marker_names
                or any(not isinstance(value, str) or not value.strip() for value in endpoints.values())
                or len({value.strip() for value in endpoints.values()}) != len(marker_names)):
            raise RuntimeError(f"{area_id}: distinct approved extraction IDs must bind every extraction marker")
        for key in ("extraction_radius_cm", "extraction_hold_seconds"):
            value = layout["runtime_contracts"][key]
            if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or value <= 0:
                raise RuntimeError(f"{area_id}: {key} must be an approved positive finite value")
        raise RuntimeError(
            f"{area_id}: server loot/NPC composition and binding are not fully implemented and verified for layout markers"
        )
    return selected


def _vector(unreal, values):
    return unreal.Vector(values[0], values[1], values[2])


def _catalog_marker_tag(layout, marker):
    kind, name = marker["kind"], marker["name"]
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
                 catalog_tag=None):
    global unreal
    actor = actor_subsystem.spawn_actor_from_class(
        actor_class, _vector(unreal, position), unreal.Rotator(yaw=yaw)
    )
    if not actor:
        raise RuntimeError("Could not spawn " + name)
    actor.set_actor_label(name)
    if area_id:
        tags = [unreal.Name("ShipLayout." + area_id)]
        if marker_name:
            tags.append(unreal.Name("ShipMarker." + marker_name))
        if catalog_tag:
            tags.append(unreal.Name(catalog_tag))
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


def _validate_loaded_geometry_asset(unreal, mesh_asset, name):
    size = MODULE_SIZES[name]
    _validate_mesh_bounds(mesh_asset, name, [-v / 2 for v in size], [v / 2 for v in size])
    if unreal.EditorStaticMeshLibrary.get_simple_collision_count(mesh_asset) != 1:
        raise RuntimeError(f"{name} needs one verified simple collision box; no map was created.")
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
    return layout["runtime_contracts"]["geometry_assets"].get("collision_owner") == BOX_DECK_OWNER


def _verify_saved_geometry(unreal, layout, tiles):
    world = unreal.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.StaticMeshActor)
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
                or (visual_deck and component.get_collision_enabled() != unreal.CollisionEnabled.NO_COLLISION)
                or (visual_deck and component.get_editor_property("can_ever_affect_navigation") is not False)
                or [str(tag) for tag in actor.get_editor_property("tags")] != ["ShipLayout." + layout["area_id"]]):
            raise RuntimeError("Reloaded structural mesh, transform, tags or collision differs: " + label)


def _spawn_geometry(actor_subsystem, meshes, tile, index, area_id, box_deck=False):
    global unreal
    name = f"{tile['owner']}_{index:04d}"
    actor = _spawn_actor(
        actor_subsystem, unreal.StaticMeshActor, name, tile["center"], tile["yaw"], area_id=area_id
    )
    component = actor.static_mesh_component
    component.set_static_mesh(meshes[tile["module"]])
    actor.set_actor_scale3d(_vector(unreal, (1, 1, 1)))
    if box_deck and tile["owner"] == "ShipDeck":
        component.set_collision_profile_name("NoCollision")
        component.set_editor_property("can_ever_affect_navigation", False)
    else:
        component.set_collision_profile_name("BlockAll")
    return actor


def _validate_box_deck(unreal, actor, layout):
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
            or not box or type(box) is not unreal.BoxComponent
            or not extent or not scaled_extent
            or any(not math.isfinite(v) or abs(v - floor["size"][i] / 2) > 0.1
                   for e in (extent, scaled_extent) for i, v in enumerate((e.x, e.y, e.z)))
            or box.get_editor_property("mobility") != unreal.ComponentMobility.STATIC
            or box.get_editor_property("can_ever_affect_navigation") is not True
            or box.get_editor_property("generate_overlap_events") is not False
            or box.is_simulating_physics()
            or box.get_collision_enabled() != unreal.CollisionEnabled.QUERY_AND_PHYSICS
            or box.get_collision_object_type() != unreal.CollisionChannel.ECC_WORLD_STATIC
            or str(box.get_collision_profile_name()) != "BlockAll"
            or box.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_BLOCK
            or box.get_collision_response_to_channel(unreal.CollisionChannel.ECC_VISIBILITY) != unreal.CollisionResponseType.ECR_BLOCK
            or box.get_collision_response_to_channel(unreal.CollisionChannel.ECC_CAMERA) != unreal.CollisionResponseType.ECR_BLOCK
            or not actor.get_actor_enable_collision()
            or actor.get_editor_property("is_editor_only_actor") is not False
            or [str(tag) for tag in actor.get_editor_property("tags")] != ["ShipLayout." + layout["area_id"]]):
        raise RuntimeError("Continuous deck box differs from the layout/collision contract")


def _spawn_box_deck(unreal, actor_subsystem, layout):
    actor = _spawn_actor(actor_subsystem, unreal.TriggerBox, "ShipDeckCollision",
                         layout["floor"]["center"], area_id=layout["area_id"])
    box = actor.get_editor_property("root_component")
    if not box or type(box) is not unreal.BoxComponent:
        raise RuntimeError("Continuous deck requires an exact UBoxComponent root")
    actor.set_editor_property("is_editor_only_actor", False)
    box.set_mobility(unreal.ComponentMobility.STATIC)
    box.set_box_extent(_vector(unreal, [v / 2 for v in layout["floor"]["size"]]))
    box.set_collision_profile_name("BlockAll")
    box.set_editor_property("generate_overlap_events", False)
    box.set_editor_property("can_ever_affect_navigation", True)
    _validate_box_deck(unreal, actor, layout)
    return actor


def _verify_saved_box_deck(unreal, layout):
    world = unreal.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    actors = unreal.GameplayStatics.get_all_actors_of_class(world, unreal.TriggerBox)
    if len(actors) != 1 or actors[0].get_actor_label() != "ShipDeckCollision":
        raise RuntimeError("Reloaded map needs exactly one continuous deck collision box")
    _validate_box_deck(unreal, actors[0], layout)


def _configure_extraction_zone(unreal, zone, endpoint_id, radius, hold_seconds):
    endpoint = unreal.ProximaExtractionId()
    endpoint.set_editor_property("value", endpoint_id)
    zone.set_editor_property("available", False)
    zone.set_editor_property("endpoint_id", endpoint)
    zone.set_editor_property("zone_radius", radius)
    zone.set_editor_property("hold_duration_seconds", hold_seconds)
    zone.get_editor_property("trigger_volume").set_sphere_radius(radius)


def _validate_extraction_zone(unreal, zone, interface_class, layout, marker):
    contracts = layout["runtime_contracts"]
    endpoint = contracts["extraction_endpoint_ids"][marker["name"]]
    radius = contracts["extraction_radius_cm"]
    hold = contracts["extraction_hold_seconds"]
    trigger = zone.get_editor_property("trigger_volume")
    def near(actual, expected, tolerance):
        return isinstance(actual, (int, float)) and math.isfinite(actual) and abs(actual - expected) <= tolerance
    if not unreal.SystemLibrary.does_implement_interface(zone, interface_class):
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
        unreal.CollisionChannel.ECC_WORLD_STATIC, unreal.CollisionChannel.ECC_WORLD_DYNAMIC,
        unreal.CollisionChannel.ECC_VISIBILITY, unreal.CollisionChannel.ECC_CAMERA,
        unreal.CollisionChannel.ECC_PHYSICS_BODY, unreal.CollisionChannel.ECC_VEHICLE,
        unreal.CollisionChannel.ECC_DESTRUCTIBLE,
    )
    if (not trigger or not isinstance(trigger, unreal.SphereComponent) or
            zone.get_editor_property("root_component") != trigger or
            not near(trigger.get_unscaled_sphere_radius(), radius, 0.01) or
            not near(trigger.get_scaled_sphere_radius(), radius, 0.01) or
            trigger.get_collision_enabled() != unreal.CollisionEnabled.QUERY_ONLY or
            trigger.get_collision_object_type() != unreal.CollisionChannel.ECC_WORLD_DYNAMIC or
            trigger.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_OVERLAP or
            any(trigger.get_collision_response_to_channel(channel) != unreal.CollisionResponseType.ECR_IGNORE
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


def _verify_saved_extraction_zones(unreal, layout, classes):
    markers = {m["name"]: m for m in layout["markers"] if m["kind"] == "extraction"}
    world = unreal.EditorLevelLibrary.get_editor_world()
    if not world:
        raise RuntimeError("Reloaded map has no editor world")
    zones = unreal.GameplayStatics.get_all_actors_of_class(world, classes["extraction"])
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
        _validate_extraction_zone(unreal, zone, classes["interactable"], layout, markers[name])


def _author_layout(layout, geometry_meshes, door_assets, classes, tiles):
    map_path = layout["map"]
    if map_path != EXPECTED_MAPS[layout["area_id"]]:
        raise RuntimeError("Map path changed after validation: " + map_path)

    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if not level_subsystem.new_level(map_path):
        raise RuntimeError("Could not create " + map_path)

    area_id = layout["area_id"]
    box_deck = _uses_box_deck(layout)
    if box_deck:
        _spawn_box_deck(unreal, actor_subsystem, layout)
    for index, tile in enumerate(tiles):
        _spawn_geometry(actor_subsystem, geometry_meshes, tile, index, area_id, box_deck)

    door_contract = layout["runtime_contracts"]["door_actor"]
    for door in layout["doors"]:
        yaw = 0.0 if door["axis"] == "x" else 90.0
        x, y, z = door["center"]
        half_width = door["clear_width_cm"] / 2
        actor_position = [x, y - half_width, z - door["clear_height_cm"] / 2] if door["axis"] == "x" else [
            x + half_width, y, z - door["clear_height_cm"] / 2
        ]
        actor = _spawn_actor(
            actor_subsystem, classes["door"], door["name"], actor_position, yaw, area_id, door["name"]
        )
        frame_component = actor.get_editor_property("door_frame_mesh")
        leaf_component = actor.get_editor_property("door_mesh")
        if not frame_component or not leaf_component:
            raise RuntimeError("Door actor is missing its authored frame/leaf components: " + door["name"])
        frame_component.set_static_mesh(door_assets["frame"])
        leaf_component.set_static_mesh(door_assets["leaf"])
        _set_contract_properties(actor, door_contract.get("editor_properties", {}), door["name"])

    extraction_markers = [marker for marker in layout["markers"] if marker["kind"] == "extraction"]
    for marker in extraction_markers:
        _spawn_extraction_zone(actor_subsystem, classes["extraction"], classes["interactable"], layout, marker)

    for marker in layout["markers"]:
        kind, name, position = marker["kind"], marker["name"], marker["position"]
        if kind == "spawn":
            _spawn_actor(actor_subsystem, unreal.PlayerStart, name, position, area_id=area_id, marker_name=name)
        elif kind == "guard":
            _spawn_actor(actor_subsystem, classes["guard"], name, position, area_id=area_id,
                         marker_name=name, catalog_tag=_catalog_marker_tag(layout, marker))
        elif kind == "loot":
            _spawn_actor(
                actor_subsystem, unreal.TargetPoint, name, position, area_id=area_id, marker_name=name,
                catalog_tag=_catalog_marker_tag(layout, marker)
            )
        elif kind in ("observation", "route", "patrol", "civilian_post_anchor", "civilian_waypoint"):
            _spawn_actor(
                actor_subsystem, unreal.TargetPoint, name, position, area_id=area_id, marker_name=name,
                catalog_tag=_catalog_marker_tag(layout, marker)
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
    if not level_subsystem.save_current_level():
        raise RuntimeError("Level save failed; inspect editor log and partial map.")
    if not level_subsystem.load_level(map_path):
        raise RuntimeError("Saved level could not be reloaded; quarantine the partial map: " + map_path)
    try:
        _verify_saved_geometry(unreal, layout, tiles)
        if box_deck:
            _verify_saved_box_deck(unreal, layout)
        _verify_saved_extraction_zones(unreal, layout, classes)
    except Exception as error:
        raise RuntimeError("Saved level failed geometry/extraction verification; quarantine the map: " + map_path) from error
    unreal.log("SHIP_RAID_MAP_SAVED: " + map_path)


def main():
    global unreal
    layouts = load_layouts()
    errors = validate_all(layouts)
    if errors:
        raise RuntimeError("Ship layout preflight failed: " + "; ".join(errors))
    selected = _validate_runtime_contracts(layouts, _selected_area_id())

    import unreal

    class_paths = set(NATIVE_CLASSES.values())
    for layout in selected.values():
        class_paths.add(layout["runtime_contracts"]["door_actor"]["class_path"])
    loaded_classes = {path: unreal.load_class(None, path) for path in class_paths}
    if any(actor_class is None for actor_class in loaded_classes.values()):
        raise RuntimeError("Compiled project module does not expose every required ship-map actor class.")
    assets_by_area = {}
    geometry_by_area = {}
    tiles_by_area = {}
    for layout in selected.values():
        if unreal.EditorAssetLibrary.does_asset_exist(layout["map"]):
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
            tiles_by_area[layout["area_id"]]
        )


if __name__ == "__main__":
    main()

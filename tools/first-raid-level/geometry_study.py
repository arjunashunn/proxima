"""Content-only, non-playable ship geometry studies; never writes game maps."""
import hashlib
import json
import math
import os
import sys
from pathlib import Path

import unreal


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / "tools" / "ship-art"))
import ship_import_contract as contract
from collision_study import checks_passed, run_engine_checks, validate_study_records
from tile_ship_geometry import MODULE_SIZES, plan_layout
from validate_ship_layouts import CATALOG_PATH, load_layouts, validate_all


project = Path(unreal.Paths.project_dir()).resolve()
if project.parent != (HERE / "editor-sandbox").resolve() or not (project / "ShipProbe.uproject").is_file():
    raise RuntimeError("Only a dedicated content-only sandbox is permitted")
mode = os.environ.get("SHIP_PROBE_MODE")
attempt = os.environ.get("SHIP_PROBE_ATTEMPT", "1")
if mode not in ("create", "verify") or not attempt.isdigit():
    raise RuntimeError("Invalid probe mode or attempt")
layouts = load_layouts()
catalog_bytes = CATALOG_PATH.read_bytes()
catalog = json.loads(catalog_bytes)
errors = validate_all(layouts, catalog)
if errors:
    raise RuntimeError("Layout/catalog preflight failed: " + "; ".join(errors))
manifest = contract.verify_manifest()
contract.verify_layout_contract()
unreal.load_module("StaticMeshEditor")
mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
if not mesh_editor:
    raise RuntimeError("StaticMeshEditor subsystem is unavailable; collision cannot be authored")
entries = {entry["name"]: entry for entry in manifest["meshes"] if entry["name"] in MODULE_SIZES}
if set(entries) != set(MODULE_SIZES):
    raise RuntimeError("The locked art manifest does not supply every required structural module")

study_names = {
    "ship_maintenance_bay": "L_MaintenanceBay_GeometryStudy",
    "ship_transit_concourse": "L_TransitConcourse_GeometryStudy",
    "ship_reclamation_plant": "L_ReclamationPlant_GeometryStudy",
}


def mesh_path(name):
    root = "/Game/ShipLayouts/Assets/" if os.environ.get("SHIP_STUDY_IMPORTED_KIT") == "1" else "/Game/GeometryStudy/Kit/"
    return root + name


def map_path(area):
    return "/Game/GeometryStudy/Maps/" + study_names[area]


def bounds(mesh):
    box = mesh.get_bounding_box()
    return [[box.min.x, box.min.y, box.min.z], [box.max.x, box.max.y, box.max.z]]


def verify_mesh(mesh, name):
    if not mesh or not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError("Required static mesh missing: " + name)
    actual = bounds(mesh)
    expected = entries[name]["bounds_cm"]
    if any(not math.isfinite(a) or abs(a - b) > 0.1
           for aa, bb in zip(actual, expected) for a, b in zip(aa, bb)):
        raise RuntimeError("Imported bounds/pivot mismatch: " + name + " " + repr(actual))
    count = mesh_editor.get_simple_collision_count(mesh)
    if count != 1:
        raise RuntimeError("Expected one simple collision shape: " + name)
    evidence = {"bounds_cm": actual, "simple_collision_count": count, "box_matches_bounds": None}
    try:
        body = mesh.get_editor_property("body_setup")
        aggregate = body.get_editor_property("agg_geom")
        boxes = aggregate.get_editor_property("box_elems")
    except Exception as error:
        evidence["box_inspection_unavailable"] = str(error)
    else:
        if len(boxes) != 1:
            raise RuntimeError("Simple shape is not one inspectable box")
        try:
            box = boxes[0]
            center = box.get_editor_property("center")
            rotation = box.get_editor_property("rotation")
            size = [box.get_editor_property(axis) for axis in ("x", "y", "z")]
        except Exception as error:
            evidence["box_inspection_unavailable"] = str(error)
            return evidence
        expected_center = [(a + b) / 2 for a, b in zip(*expected)]
        expected_size = [b - a for a, b in zip(*expected)]
        if (any(abs(a - b) > 0.1 for a, b in zip((center.x, center.y, center.z), expected_center))
                or any(abs(a - b) > 0.1 for a, b in zip(size, expected_size))
                or any(abs(a) > 0.1 for a in (rotation.roll, rotation.pitch, rotation.yaw))):
            raise RuntimeError("Inspectable collision box does not match expected bounds")
        evidence["box_matches_bounds"] = True
    return evidence


def import_mesh(name):
    entry = entries[name]
    source = ROOT / entry["source"]["path"]
    if hashlib.sha256(source.read_bytes()).hexdigest() != entry["source"]["sha256"]:
        raise RuntimeError("Source hash mismatch: " + name)
    if unreal.EditorAssetLibrary.does_asset_exist(mesh_path(name)):
        raise RuntimeError("Refusing to overwrite study mesh: " + name)
    options = unreal.FbxImportUI()
    for key, value in (
        ("automated_import_should_detect_type", False), ("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH),
        ("import_mesh", True), ("import_as_skeletal", False), ("import_materials", False),
        ("import_textures", False),
    ):
        options.set_editor_property(key, value)
    data = options.get_editor_property("static_mesh_import_data")
    for key, value in (
        ("combine_meshes", True), ("auto_generate_collision", False), ("import_uniform_scale", 1.0),
        ("normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS),
    ):
        data.set_editor_property(key, value)
    task = unreal.AssetImportTask()
    for key, value in (
        ("filename", str(source)), ("destination_path", "/Game/GeometryStudy/Kit"),
        ("destination_name", name), ("automated", True), ("replace_existing", False), ("save", False),
        ("options", options), ("factory", unreal.FbxFactory()),
    ):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = unreal.EditorAssetLibrary.load_asset(mesh_path(name))
    if not mesh:
        raise RuntimeError("Mesh import failed: " + name)
    if not mesh_editor.remove_collisions(mesh):
        raise RuntimeError("Could not clear default collision: " + name)
    if mesh_editor.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX) < 0:
        raise RuntimeError("Box creation failed: " + name)
    details = verify_mesh(mesh, name)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError("Could not save study mesh: " + name)
    return mesh, details


def create_map(area, layout, meshes):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    path = map_path(area)
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        raise RuntimeError("Refusing to overwrite study map: " + path)
    if not levels.new_level(path):
        raise RuntimeError("Could not create study map: " + path)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    tiles = plan_layout(layout)
    for index, tile in enumerate(tiles):
        actor = actors.spawn_actor_from_class(
            unreal.StaticMeshActor, unreal.Vector(*tile["center"]), unreal.Rotator(yaw=tile["yaw"]))
        if not actor:
            raise RuntimeError(f"Could not place study tile {area}:{index}")
        actor.set_actor_label(f"Study_{tile['owner']}_{index:04d}")
        actor.static_mesh_component.set_static_mesh(meshes[tile["module"]])
        actor.set_actor_scale3d(unreal.Vector(1, 1, 1))
        actor.static_mesh_component.set_collision_profile_name("BlockAll")
        actor.set_editor_property("tags", [unreal.Name("GeometryStudyOnly")])
    for marker in layout["markers"]:
        actor = actors.spawn_actor_from_class(unreal.TargetPoint, unreal.Vector(*marker["position"]))
        if not actor:
            raise RuntimeError("Could not place study marker: " + marker["name"])
        actor.set_actor_label("Study_" + marker["name"])
        actor.set_editor_property("tags", [unreal.Name("GeometryStudyOnly")])
    if not levels.save_current_level():
        raise RuntimeError("Could not save study map: " + path)
    return {"package": path, "tiles": len(tiles), "markers": len(layout["markers"])}


def verify_map(area, layout):
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.load_level(map_path(area)):
        raise RuntimeError("Could not reload study map: " + area)
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    tiles = [actor for actor in actors if isinstance(actor, unreal.StaticMeshActor)
             and actor.get_actor_label().startswith("Study_")]
    markers = [actor for actor in actors if isinstance(actor, unreal.TargetPoint)
               and actor.get_actor_label().startswith("Study_")]
    if len(tiles) != len(plan_layout(layout)) or len(markers) != len(layout["markers"]):
        raise RuntimeError("Reloaded tile or marker count mismatch: " + area)
    tile_records, marker_records = [], []
    for actor in tiles:
        component = actor.static_mesh_component
        mesh = component.get_editor_property("static_mesh")
        if not mesh or str(component.get_collision_profile_name()) != "BlockAll":
            raise RuntimeError("Reloaded tile lacks mesh or collision profile: " + actor.get_actor_label())
        pos, rot, scale = actor.get_actor_location(), actor.get_actor_rotation(), actor.get_actor_scale3d()
        tile_records.append({"label": actor.get_actor_label(), "position": [pos.x, pos.y, pos.z],
                             "rotation": [rot.roll, rot.pitch, rot.yaw], "scale": [scale.x, scale.y, scale.z],
                             "mesh": mesh.get_path_name(), "collision": str(component.get_collision_profile_name())})
    for actor in markers:
        pos = actor.get_actor_location()
        marker_records.append({"label": actor.get_actor_label(), "position": [pos.x, pos.y, pos.z]})
    prefix = "/Game/ShipLayouts/Assets/" if os.environ.get("SHIP_STUDY_IMPORTED_KIT") == "1" else "/Game/GeometryStudy/Kit/"
    validate_study_records(layout, tile_records, marker_records, prefix)
    checks = {"floor": {}, "open_aperture": {}, "errors": []}
    try:
        world = unreal.EditorLevelLibrary.get_editor_world()

        def blocked(position, extent):
            result = unreal.SystemLibrary.box_overlap_actors(
                world, unreal.Vector(*position), unreal.Vector(*extent),
                [unreal.ObjectTypeQuery.OBJECT_TYPE_QUERY1], unreal.StaticMeshActor, [])
            return result is not None and len(result) > 0

        for marker in layout["markers"]:
            x, y, _ = marker["position"]
            checks["floor"][marker["name"]] = blocked((x, y, -10), (5, 5, 5))
        for door in layout["doors"]:
            x, y, _ = door["center"]
            checks["open_aperture"][door["name"]] = not blocked((x, y, 150), (20, 20, 20))
    except Exception as error:
        checks["errors"].append(str(error))
    try:
        capsule_checks = run_engine_checks(unreal, world, layout, catalog)
    except Exception as error:
        capsule_checks = {"error": repr(error)}
    return {"package": map_path(area), "tiles": len(tiles), "markers": len(markers),
            "actor_records_match_layout": True,
            "editor_worldstatic_overlap_samples": checks, "capsule_and_los_study": capsule_checks}


meshes, mesh_results = {}, {}
if mode == "create":
    unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.OBJ 0")
    for name in sorted(MODULE_SIZES):
        if os.environ.get("SHIP_STUDY_IMPORTED_KIT") == "1":
            meshes[name] = unreal.EditorAssetLibrary.load_asset(mesh_path(name))
            mesh_results[name] = verify_mesh(meshes[name], name)
        else:
            meshes[name], mesh_results[name] = import_mesh(name)
    map_results = {area: create_map(area, layout, meshes) for area, layout in layouts.items()}
else:
    for name in sorted(MODULE_SIZES):
        mesh = unreal.EditorAssetLibrary.load_asset(mesh_path(name))
        mesh_results[name] = verify_mesh(mesh, name)
    map_results = {area: verify_map(area, layout) for area, layout in layouts.items()}
result = {
    "mode": mode, "project": str(project),
    "manifest_sha256": hashlib.sha256(contract.MANIFEST.read_bytes()).hexdigest(),
    "catalog_sha256": hashlib.sha256(catalog_bytes).hexdigest(),
    "layout_data_sha256": {area: hashlib.sha256(
        json.dumps(layout, sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    ).hexdigest() for area, layout in layouts.items()},
    "collision_study_sha256": hashlib.sha256((HERE / "collision_study.py").read_bytes()).hexdigest(),
    "meshes": mesh_results, "maps": map_results,
    "limits": ("Non-playable geometry studies only. No native doors, loot, guard, extraction, "
               "navigation bake, lighting, approved art, physical collision or runtime verification."),
}
if mode == "verify":
    result["verification_passed"] = all(
        not data["editor_worldstatic_overlap_samples"]["errors"]
        and all(data["editor_worldstatic_overlap_samples"]["floor"].values())
        and all(data["editor_worldstatic_overlap_samples"]["open_aperture"].values())
        and checks_passed(data["capsule_and_los_study"])
        for data in map_results.values())
with (project / f"result-study-{mode}-{attempt}.json").open("x", encoding="utf-8") as evidence:
    evidence.write(json.dumps(result, indent=2) + "\n")
if mode == "verify" and not result["verification_passed"]:
    raise RuntimeError("Geometry verification failed; inspect preserved evidence")
unreal.log("SHIP_GEOMETRY_STUDY_COMPLETE " + mode)

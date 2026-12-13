"""Isolated source-locked UE import/map probe. This is not a gameplay map."""
import hashlib
import json
import os
from pathlib import Path

import unreal


project = Path(unreal.Paths.project_dir()).resolve()
root = Path(__file__).resolve().parents[2]
sandbox_root = root / "tools" / "first-raid-level" / "editor-sandbox"
if project.parent != sandbox_root.resolve() or not (project / "ShipProbe.uproject").is_file():
    raise RuntimeError("Unexpected project; refusing to run probe")
manifest_path = root / "content" / "ship-art" / "import-manifest.json"
manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
entry = next(item for item in manifest["meshes"] if item["name"] == "SM_Bulkhead_25x600")
source = root / entry["source"]["path"]
digest = hashlib.sha256(source.read_bytes()).hexdigest()
if digest != entry["source"]["sha256"]:
    raise RuntimeError("Current art source does not match the import lock")
asset_path = "/Game/Probe/SM_Bulkhead_25x600"
map_path = "/Game/Probe/L_ImportProbe"
mode = os.environ.get("SHIP_PROBE_MODE")
if mode == "create":
    if unreal.EditorAssetLibrary.does_asset_exist(asset_path):
        raise RuntimeError("Refusing to overwrite probe asset")
    unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.OBJ 0")
    options = unreal.FbxImportUI()
    options.set_editor_property("automated_import_should_detect_type", False)
    options.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    options.set_editor_property("import_mesh", True)
    options.set_editor_property("import_as_skeletal", False)
    options.set_editor_property("import_materials", False)
    options.set_editor_property("import_textures", False)
    data = options.get_editor_property("static_mesh_import_data")
    data.set_editor_property("combine_meshes", True)
    data.set_editor_property("auto_generate_collision", False)
    data.set_editor_property("import_uniform_scale", 1.0)
    data.set_editor_property("normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
    task = unreal.AssetImportTask()
    for key, value in (
        ("filename", str(source)), ("destination_path", "/Game/Probe"),
        ("destination_name", "SM_Bulkhead_25x600"), ("automated", True),
        ("replace_existing", False), ("save", False), ("options", options),
        ("factory", unreal.FbxFactory()),
    ):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = unreal.EditorAssetLibrary.load_asset(asset_path)
    if not mesh or not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError("Source mesh import failed")
    bounds = mesh.get_bounding_box()
    actual = [[bounds.min.x, bounds.min.y, bounds.min.z],
              [bounds.max.x, bounds.max.y, bounds.max.z]]
    if any(abs(a - b) > 0.1 for values, expected in zip(actual, entry["bounds_cm"])
           for a, b in zip(values, expected)):
        raise RuntimeError("Imported bounds differ from locked source: " + repr(actual))
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError("Failed to save imported mesh")
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.new_level(map_path):
        raise RuntimeError("Could not create isolated probe level")
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = actors.spawn_actor_from_class(unreal.StaticMeshActor, unreal.Vector(0, 0, 0))
    if not actor:
        raise RuntimeError("Could not place isolated probe mesh")
    actor.set_actor_label("ProbeShipBulkhead")
    actor.static_mesh_component.set_static_mesh(mesh)
    if not levels.save_current_level():
        raise RuntimeError("Failed to save isolated probe level")
elif mode == "verify":
    mesh = unreal.EditorAssetLibrary.load_asset(asset_path)
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not mesh or not levels.load_level(map_path):
        raise RuntimeError("Previously saved probe asset or map failed to reload")
    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    if not any(actor.get_actor_label() == "ProbeShipBulkhead" and
               actor.static_mesh_component.get_editor_property("static_mesh") == mesh
               for actor in actors if isinstance(actor, unreal.StaticMeshActor)):
        raise RuntimeError("Reloaded level does not contain the imported probe mesh")
else:
    raise RuntimeError("SHIP_PROBE_MODE must be create or verify")
result = {
    "mode": mode, "project": str(project), "source": str(source), "source_sha256": digest,
    "manifest_sha256": hashlib.sha256(manifest_path.read_bytes()).hexdigest(),
    "asset": asset_path, "map": map_path,
    "limits": "Content-only isolated import probe; not gameplay, collision, nav, art approval or runtime validation.",
}
attempt = os.environ.get("SHIP_PROBE_ATTEMPT", "1")
if not attempt.isdigit():
    raise RuntimeError("SHIP_PROBE_ATTEMPT must be a nonnegative integer")
(project / ("result-" + mode + "-" + attempt + ".json")).write_text(
    json.dumps(result, indent=2) + "\n", encoding="utf-8")
unreal.log("SHIP_PROBE_COMPLETE " + mode)

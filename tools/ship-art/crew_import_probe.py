"""Content-only exploratory glTF probe for the exclusive Editor operator.

Never imports into the game, compiles an Animation Blueprint, or approves art.
Use only a new disposable editor-sandbox project and an empty /Game probe folder.
"""
import hashlib
import json
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "content" / "ship-art" / "characters" / "original-crew"
FILES = {"crew.bin", "crew_civilian.gltf", "crew_security.gltf", "crew_player.gltf",
         "crew_fabric_base.png", "crew_fabric_mr.png", "crew_fabric_normal.png"}
DESTINATION = "/Game/CrewImportProbe"


def verify_sources():
    lock = json.loads((SOURCE / "source-lock.json").read_text(encoding="utf-8"))
    if lock.get("schema") != 1 or lock.get("status") != "rejected-draft-not-for-game":
        raise RuntimeError("Unexpected source-lock format or status")
    if set(lock.get("files", {})) != FILES:
        raise RuntimeError("Unexpected source-lock file set")
    for name in sorted(FILES):
        digest = hashlib.sha256((SOURCE / name).read_bytes()).hexdigest()
        if digest != lock["files"][name]:
            raise RuntimeError(f"Character source digest mismatch: {name}")
    return lock


def verify_project(project, selected):
    root = (ROOT / "tools" / "first-raid-level" / "editor-sandbox").resolve()
    project = Path(project).resolve()
    if not selected or project != Path(selected).resolve() or project == root or not project.is_relative_to(root):
        raise RuntimeError("Probe requires an explicitly selected editor-sandbox project")
    return project


def run():
    import unreal

    lock = verify_sources()
    project = verify_project(unreal.Paths.project_dir(), os.environ.get("CREW_PROBE_SANDBOX_DIR"))
    on_disk = project / "Content" / "CrewImportProbe"
    evidence = project / "crew-probe-result.json"
    if on_disk.exists() or evidence.exists() or unreal.EditorAssetLibrary.does_directory_exist(DESTINATION):
        raise RuntimeError("Probe folder already exists; refusing to overwrite or merge")

    task = unreal.AssetImportTask()
    for name, value in (
        ("filename", str(SOURCE / "crew_civilian.gltf")),
        ("destination_path", DESTINATION),
        ("automated", True), ("replace_existing", False), ("save", False),
    ):
        task.set_editor_property(name, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    output = [str(x) for x in task.get_editor_property("imported_object_paths")]
    if not output or any(not p.startswith(DESTINATION + "/") for p in output):
        raise RuntimeError(f"Unexpected import outputs: {output}; inspect unsaved partial assets")
    assets = [unreal.EditorAssetLibrary.load_asset(path) for path in output]
    if any(not a for a in assets):
        raise RuntimeError("One or more imported objects could not be loaded")
    meshes = [a for a in assets if isinstance(a, unreal.SkeletalMesh)]
    animations = [a for a in assets if isinstance(a, unreal.AnimSequence)]
    if len(meshes) != 1 or not animations:
        raise RuntimeError(f"Expected one skeletal mesh and animation(s), got {output}")
    mesh = meshes[0]
    skeleton = mesh.get_editor_property("skeleton")
    if not skeleton or not skeleton.get_path_name().startswith(DESTINATION + "/"):
        raise RuntimeError("Imported mesh has no skeleton")
    for clip in animations:
        if clip.get_editor_property("skeleton") != skeleton:
            raise RuntimeError(f"Animation skeleton differs: {clip.get_path_name()}")
    # Importer-generated names, clips, materials, bounds and axes are evidence,
    # not assertions that this rejected art is ready for gameplay.
    bounds = mesh.get_bounds()
    if skeleton not in assets:
        assets.append(skeleton)
    for asset in assets:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
            raise RuntimeError(f"Save failed: {asset.get_path_name()}")
    result = {
        "status": "rejected-draft-exploratory-import-only",
        "source_sha256": lock["files"],
        "objects": [{"path": a.get_path_name(), "class": a.get_class().get_name()} for a in assets],
        "mesh_skeleton": skeleton.get_path_name(),
        "bounds_origin_cm": [bounds.origin.x, bounds.origin.y, bounds.origin.z],
        "bounds_extent_cm": [bounds.box_extent.x, bounds.box_extent.y, bounds.box_extent.z],
        "limits": "No AnimBlueprint, compile, runtime, cooked assets, visual approval, or promotion.",
    }
    evidence.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    unreal.log_warning("Rejected crew draft imported to sandbox for investigation only.")


if __name__ == "__main__":
    run()

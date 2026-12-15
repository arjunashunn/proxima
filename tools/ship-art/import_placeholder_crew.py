"""Import original placeholder crew into an explicitly selected disposable project.

Run only in Unreal Python under the no-build/no-compilation procedure documented
in the character handoff. This script never targets the game project.
"""
import json
import math
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))
import crew_import_probe

ROOT = Path(__file__).resolve().parents[2]
SANDBOX = ROOT / "tools" / "ship-art" / "editor-sandbox"
DESTINATION = "/Game/OriginalCrewPlaceholder"
ROLES = {"civilian": "crew_civilian.gltf", "guard": "crew_security.gltf"}
CLIPS = (
    "idle_breath", "walk_in_place", "run_in_place", "crouch_idle",
    "crouch_walk_in_place", "prone_idle", "prone_crawl_in_place",
    "stand_to_crouch", "crouch_to_prone",
)


def verify_project(actual, selected):
    if SANDBOX.is_symlink() or getattr(SANDBOX, "is_junction", lambda: False)():
        raise RuntimeError("Sandbox root cannot be a symlink or junction")
    root = SANDBOX.resolve()
    project = Path(actual).resolve()
    if not selected or project != Path(selected).resolve() or project == root or not project.is_relative_to(root):
        raise RuntimeError("Select a disposable project inside tools/ship-art/editor-sandbox")
    descriptors = list(project.glob("*.uproject"))
    if len(descriptors) != 1:
        raise RuntimeError("Sandbox must have exactly one project descriptor")
    descriptor = json.loads(descriptors[0].read_text(encoding="utf-8"))
    if descriptor.get("Modules") or (project / "Source").exists():
        raise RuntimeError("Sandbox must be content-only, with no project modules or Source")
    content = project / "Content"
    if content.is_symlink() or getattr(content, "is_junction", lambda: False)():
        raise RuntimeError("Sandbox Content cannot be a symlink or junction")
    if content.exists() and (not content.is_dir() or any(content.iterdir())):
        raise RuntimeError("Sandbox Content must be empty; preserve existing data")
    return project


def _asset_path(asset):
    return str(asset.get_path_name())


def inspect_role(unreal, role, paths):
    folder = DESTINATION + "/" + role
    paths = sorted(set(str(p) for p in paths))
    if not paths or any(not p.startswith(folder + "/") for p in paths):
        raise RuntimeError(f"{role}: unexpected imported paths: {paths}")
    assets = [unreal.EditorAssetLibrary.load_asset(path) for path in paths]
    if any(not asset or not _asset_path(asset).startswith(folder + "/") for asset in assets):
        raise RuntimeError(f"{role}: an imported asset could not be loaded in its folder")
    meshes = [a for a in assets if isinstance(a, unreal.SkeletalMesh)]
    animations = [a for a in assets if isinstance(a, unreal.AnimSequence)]
    if len(meshes) != 1:
        raise RuntimeError(f"{role}: expected exactly one skeletal mesh")
    mesh = meshes[0]
    skeleton = mesh.get_editor_property("skeleton")
    if not skeleton or not _asset_path(skeleton).startswith(folder + "/"):
        raise RuntimeError(f"{role}: missing or external skeleton")
    if _asset_path(skeleton) not in {_asset_path(a) for a in assets}:
        raise RuntimeError(f"{role}: skeleton missing from import inventory")
    clips = {}
    for animation in animations:
        name = str(animation.get_name()).lower()
        matches = [clip for clip in CLIPS if name == clip or name.endswith("_" + clip)]
        if not matches:
            raise RuntimeError(f"{role}: ambiguous or unexpected animation {name}")
        match = max(matches, key=len)
        if match in clips:
            raise RuntimeError(f"{role}: duplicate animation {name}")
        if animation.get_editor_property("skeleton") != skeleton:
            raise RuntimeError(f"{role}: incompatible animation skeleton: {name}")
        duration = float(animation.get_play_length())
        if not math.isfinite(duration) or duration <= 0:
            raise RuntimeError(f"{role}: invalid animation duration: {name}")
        clips[match] = {"path": _asset_path(animation), "duration_seconds": duration}
    if set(clips) != set(CLIPS):
        raise RuntimeError(f"{role}: missing clips: {sorted(set(CLIPS) - set(clips))}")
    bounds = mesh.get_bounds()
    origin = [float(getattr(bounds.origin, axis)) for axis in "xyz"]
    extent = [float(getattr(bounds.box_extent, axis)) for axis in "xyz"]
    if not all(math.isfinite(x) for x in origin + extent) or not all(x > 0 for x in extent):
        raise RuntimeError(f"{role}: invalid mesh bounds")
    return assets, {
        "mesh": _asset_path(mesh), "skeleton": _asset_path(skeleton),
        "bounds_origin_cm": origin, "bounds_extent_cm": extent,
        "clips": clips,
        "objects": [{"path": _asset_path(a), "class": str(a.get_class().get_name())} for a in assets],
    }


def run():
    import unreal

    lock = crew_import_probe.verify_sources()
    project = verify_project(unreal.Paths.project_dir(), os.environ.get("CREW_PLACEHOLDER_SANDBOX_DIR"))
    marker = project / "original-crew-placeholder-result.json"
    if marker.exists() or unreal.EditorAssetLibrary.does_directory_exist(DESTINATION):
        raise RuntimeError("Previous import or destination exists; refusing overwrite")
    if unreal.EditorAssetLibrary.list_assets("/Game", recursive=True, include_folder=False):
        raise RuntimeError("Sandbox asset registry is not empty")
    # A failed run leaves this exclusive marker and any partial assets for inspection.
    with marker.open("x", encoding="utf-8") as file:
        file.write('{"status":"incomplete-do-not-retry-in-this-project"}\n')

    results = {}
    all_assets = []
    known_paths = set()
    for role, filename in ROLES.items():
        folder = DESTINATION + "/" + role
        task = unreal.AssetImportTask()
        for key, value in (("filename", str(crew_import_probe.SOURCE / filename)),
                           ("destination_path", folder), ("automated", True),
                           ("replace_existing", False), ("save", False)):
            task.set_editor_property(key, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        reported = [str(x) for x in task.get_editor_property("imported_object_paths")]
        inventory = [str(x) for x in unreal.EditorAssetLibrary.list_assets(
            "/Game", recursive=True, include_folder=False)]
        if any(not p.startswith(DESTINATION + "/") for p in reported + inventory):
            raise RuntimeError("Importer produced assets outside the sandbox destination")
        if not known_paths.issubset(set(inventory)):
            raise RuntimeError("Previously imported assets disappeared")
        if any(not p.startswith(folder + "/") for p in set(inventory) - known_paths):
            raise RuntimeError(f"{role}: importer created assets outside its role folder")
        role_paths = set(reported) | {p for p in inventory if p.startswith(folder + "/")}
        assets, results[role] = inspect_role(unreal, role, role_paths)
        all_assets.extend(assets)
        known_paths.update(_asset_path(a) for a in assets)

    for asset in all_assets:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
            raise RuntimeError(f"Save failed: {_asset_path(asset)}; inspect partial output")
    result = {
        "status": "placeholder-sandbox-only-not-gameplay-approved",
        "source_sha256": lock["files"], "roles": results,
        "limitations": "No animation class, runtime, collision, gameplay, cooking or visual validation.",
    }
    marker.write_text(json.dumps(result, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    unreal.log_warning("Placeholder import is sandbox evidence only; do not enable NPCs.")


if __name__ == "__main__":
    run()

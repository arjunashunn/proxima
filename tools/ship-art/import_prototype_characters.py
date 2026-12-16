"""Import the three prototype FBX characters into an empty game content folder."""
import json
from pathlib import Path

import unreal


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "content" / "ship-art" / "prototype-characters"
DESTINATION = "/Game/PrototypeCharacters"


def main():
    if unreal.EditorAssetLibrary.does_directory_exist(DESTINATION):
        raise RuntimeError("Character destination already exists; refusing to overwrite")
    results = {}
    for role in ("Player", "Civilian", "Enemy"):
        name = "SK_" + role
        task = unreal.AssetImportTask()
        task.filename = str(SOURCE / (name + ".fbx"))
        task.destination_path = DESTINATION
        task.destination_name = name
        task.automated = True
        task.replace_existing = False
        task.save = False
        options = unreal.FbxImportUI()
        options.import_mesh = True
        options.import_as_skeletal = True
        options.import_animations = True
        options.import_materials = True
        options.import_textures = False
        options.create_physics_asset = True
        task.options = options
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        paths = list(task.imported_object_paths)
        assets = [unreal.EditorAssetLibrary.load_asset(path) for path in paths]
        if not paths or any(not asset for asset in assets):
            raise RuntimeError(f"{role}: empty or unloadable import: {paths}")
        meshes = [a for a in assets if isinstance(a, unreal.SkeletalMesh)]
        animations = [a for a in assets if isinstance(a, unreal.AnimSequence)]
        if len(meshes) != 1 or len(animations) != 1:
            raise RuntimeError(f"{role}: expected one mesh and one animation: {paths}")
        mesh, animation = meshes[0], animations[0]
        skeleton = mesh.get_editor_property("skeleton")
        if not skeleton or animation.get_editor_property("skeleton") != skeleton:
            raise RuntimeError(f"{role}: mesh and animation skeletons do not match")
        if animation.get_play_length() <= 0:
            raise RuntimeError(f"{role}: empty animation")
        bounds = mesh.get_bounds()
        if any(float(getattr(bounds.box_extent, axis)) <= 0 for axis in "xyz"):
            raise RuntimeError(f"{role}: invalid bounds")
        for asset in set(assets + [skeleton]):
            if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
                raise RuntimeError(f"Unable to save {asset.get_path_name()}")
        results[role] = {
            "mesh": mesh.get_path_name(),
            "skeleton": skeleton.get_path_name(),
            "walk": animation.get_path_name(),
            "duration_seconds": animation.get_play_length(),
            "bounds_origin_cm": [getattr(bounds.origin, axis) for axis in "xyz"],
            "bounds_extent_cm": [getattr(bounds.box_extent, axis) for axis in "xyz"],
            "assets": [a.get_path_name() for a in assets],
        }
    (SOURCE / "import-result.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
    unreal.log("PROTOTYPE_CHARACTERS_IMPORTED " + json.dumps(results))


main()

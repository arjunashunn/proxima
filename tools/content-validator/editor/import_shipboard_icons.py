"""Content-only sandbox probe; execute only via the designated editor owner."""
import json
import os
import sys
from pathlib import Path

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import icon_import_contract as contract


def _object_path(entry):
    return entry["package"] + "." + entry["package"].rsplit("/", 1)[-1]


def _check_destination(entry, project):
    package = entry["package"]
    relative = package.removeprefix("/Game/")
    content = (project / "Content").resolve()
    destination = (content / relative).resolve()
    if not destination.is_relative_to(content):
        raise RuntimeError("Package path escapes sandbox Content")
    folder = package.rsplit("/", 1)[0]
    same_package = False
    if unreal.EditorAssetLibrary.does_directory_exist(folder):
        same_package = any(
            str(path).split(".", 1)[0].lower() == package.lower()
            for path in unreal.EditorAssetLibrary.list_assets(folder, False, False)
        )
    if (unreal.EditorAssetLibrary.does_asset_exist(_object_path(entry))
            or same_package
            or destination.with_suffix(".uasset").exists()
            or destination.with_suffix(".umap").exists()):
        raise RuntimeError("Refusing to overwrite existing asset: " + package)


def _set_and_check(asset, property_name, value):
    asset.set_editor_property(property_name, value)
    if asset.get_editor_property(property_name) != value:
        raise RuntimeError("Texture setting not retained: " + property_name)


def _texture_settings():
    compression = getattr(unreal.TextureCompressionSettings, "TC_EDITOR_ICON", None)
    group = getattr(unreal.TextureGroup, "TEXTUREGROUP_UI", None)
    if compression is None or group is None:
        raise RuntimeError("Engine lacks the required uncompressed RGBA8/UI texture settings")
    return compression, group


def _check_texture(entry, compression, group):
    asset = unreal.EditorAssetLibrary.load_asset(_object_path(entry))
    if not asset or not isinstance(asset, unreal.Texture2D) or asset.get_path_name() != _object_path(entry):
        raise RuntimeError("Expected texture unavailable: " + entry["package"])
    if (asset.get_editor_property("srgb") is not True
            or asset.get_editor_property("compression_no_alpha") is not False
            or asset.get_editor_property("compression_settings") != compression
            or asset.get_editor_property("lod_group") != group
            or asset.blueprint_get_size_x() != 256 or asset.blueprint_get_size_y() != 256):
        raise RuntimeError("Texture settings or dimensions differ from contract: " + entry["package"])
    return asset


def main():
    selected = os.environ.get("PROXIMA_ICON_SANDBOX_PROJECT")
    mode = os.environ.get("PROXIMA_ICON_MODE")
    if not selected or mode not in ("create", "verify"):
        raise RuntimeError("Explicit sandbox project and create/verify mode required")
    project = contract.validate_project(unreal.Paths.project_dir(), selected)
    entries = contract.load_manifest()
    compression, group = _texture_settings()
    result_path = project / ("result-icons-" + mode + ".json")
    create_path = project / "result-icons-create.json"
    if result_path.exists():
        raise RuntimeError("Refusing to overwrite existing evidence")
    if mode == "create":
        for entry in entries:
            _check_destination(entry, project)
        for entry in entries:
            _check_destination(entry, project)
            package = entry["package"]
            folder, name = package.rsplit("/", 1)
            task = unreal.AssetImportTask()
            for key, value in (("filename", entry["source"]), ("destination_path", folder),
                               ("destination_name", name), ("automated", True),
                               ("replace_existing", False), ("save", False)):
                task.set_editor_property(key, value)
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            if list(task.get_editor_property("imported_object_paths")) != [_object_path(entry)]:
                raise RuntimeError("Unexpected import output: " + package)
            asset = unreal.EditorAssetLibrary.load_asset(_object_path(entry))
            if not asset or not isinstance(asset, unreal.Texture2D):
                raise RuntimeError("Import did not produce Texture2D: " + package)
            _set_and_check(asset, "srgb", True)
            _set_and_check(asset, "compression_no_alpha", False)
            _set_and_check(asset, "compression_settings", compression)
            _set_and_check(asset, "lod_group", group)
            _check_texture(entry, compression, group)
            if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
                raise RuntimeError("Failed to save texture: " + package)
    else:
        previous = json.loads(create_path.read_text(encoding="utf-8"))
        if (previous.get("mode") != "create" or previous.get("project") != str(project)
                or previous.get("manifest_sha256") != contract.MANIFEST_SHA256
                or previous.get("process_id") == os.getpid()
                or previous.get("mappings") != entries):
            raise RuntimeError("Create evidence does not match; use a fresh Editor process")
        for entry in entries:
            _check_texture(entry, compression, group)
    evidence = {
        "mode": mode, "project": str(project), "process_id": os.getpid(),
        "manifest_sha256": contract.MANIFEST_SHA256, "mappings": entries,
        "limits": "Isolated content-only probe; not visual approval, cooked/runtime validation or production import.",
    }
    with result_path.open("x", encoding="utf-8") as output:
        json.dump(evidence, output, indent=2)
        output.write("\n")
    unreal.log("PROXIMA_ICON_PROBE_COMPLETE " + mode)


if __name__ == "__main__":
    main()

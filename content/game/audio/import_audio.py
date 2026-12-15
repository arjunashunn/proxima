"""Editor-only import. Never launches an editor or compiles; explicit opt-in required."""
import hashlib
import json
import os
from pathlib import Path
import wave

ROOT = Path(__file__).resolve().parent
PROJECT = ROOT.parents[2]
DEST = "/Game/game/audio/Imported"
EVENTS = (
    "UiConfirm", "UiCancel", "WeaponFireConfirmed", "WeaponDryFire", "Footstep",
    "DoorOpened", "ExtractionHoldStart", "ExtractionHoldCancelled", "ExtractionCompleted", "DoorClosed",
    "WeaponReloadStarted", "WeaponReloadCompleted",
)
LOCAL_EVENTS = {
    "UiConfirm", "UiCancel", "ExtractionHoldStart", "ExtractionHoldCancelled", "ExtractionCompleted",
}


def validate_sources(manifest):
    assets = manifest.get("assets", [])
    if manifest.get("schema") != 1 or [a.get("event") for a in assets] != list(EVENTS):
        raise ValueError("Unexpected manifest schema or event list")
    for asset in assets:
        event = asset["event"]
        if asset.get("file") != event + ".wav" or asset.get("unreal_object") != f"{DEST}/{event}.{event}":
            raise ValueError("Unexpected source or package name: " + event)
        expected = ("Local2D", "UI") if event in LOCAL_EVENTS else ("World3D", "World")
        if (asset.get("route"), asset.get("category")) != expected:
            raise ValueError("Unexpected event route: " + event)
        source = ROOT / asset["file"]
        if hashlib.sha256(source.read_bytes()).hexdigest() != asset.get("sha256"):
            raise ValueError("Source checksum mismatch: " + event)
        with wave.open(str(source), "rb") as wav:
            if (wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getcomptype()) != (1, 2, 48000, "NONE"):
                raise ValueError("Invalid source format: " + event)
    return assets


def check_destination(unreal, project, assets):
    directory = Path(project) / "Content" / "game" / "audio" / "Imported"
    existing = set()
    if unreal.EditorAssetLibrary.does_directory_exist(DEST):
        existing = {
            str(item).split(".", 1)[0].lower()
            for item in unreal.EditorAssetLibrary.list_assets(DEST, False, False)
        }
    for asset in assets:
        event = asset["event"]
        package = f"{DEST}/{event}"
        if (unreal.EditorAssetLibrary.does_asset_exist(asset["unreal_object"])
                or package.lower() in existing
                or (directory / (event + ".uasset")).exists()
                or (directory / (event + ".umap")).exists()):
            raise RuntimeError("Refusing to overwrite existing asset: " + package)


def main():
    if os.environ.get("PROXIMA_AUDIO_IMPORT") != "YES":
        raise RuntimeError("Set PROXIMA_AUDIO_IMPORT=YES explicitly in the intended editor session")
    import unreal

    project = Path(unreal.Paths.project_dir()).resolve()
    if os.path.normcase(str(project)) != os.path.normcase(str(PROJECT.resolve())):
        raise RuntimeError("Editor project does not match the source checkout")
    assets = validate_sources(json.loads((ROOT / "manifest.json").read_text(encoding="utf-8")))
    check_destination(unreal, project, assets)
    imported = []
    for entry in assets:
        check_destination(unreal, project, [entry])
        task = unreal.AssetImportTask()
        for key, value in (("filename", str(ROOT / entry["file"])), ("destination_path", DEST),
                           ("destination_name", entry["event"]), ("automated", True),
                           ("replace_existing", False), ("save", False)):
            task.set_editor_property(key, value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        if list(task.get_editor_property("imported_object_paths")) != [entry["unreal_object"]]:
            raise RuntimeError("Unexpected import output: " + entry["event"])
        asset = unreal.EditorAssetLibrary.load_asset(entry["unreal_object"])
        if (not asset or not isinstance(asset, unreal.SoundWave)
                or asset.get_path_name() != entry["unreal_object"]
                or asset.get_editor_property("num_channels") != 1
                or asset.get_editor_property("looping")):
            raise RuntimeError("Imported asset does not match contract: " + entry["event"])
        imported.append(asset)
    for asset in imported:
        if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError("Could not save: " + asset.get_path_name())
    unreal.log("PROXIMA_AUDIO_IMPORT_COMPLETE: import is not cook or playback validation")


if __name__ == "__main__":
    main()

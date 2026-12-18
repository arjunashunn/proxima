"""Standalone, idempotent UE 5.8 Editor Python importer for the Helios Arc UI Art Kit
plus re-import of upgraded transparent RGBA Containers, Lootables, and NPC textures.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports and updates 147 UI Texture2D assets (TEXTUREGROUP_UI, srgb=True,
TC_DEFAULT, TMGS_NoMipmaps, compression_no_alpha=False, never_stream=True):
  Step 1: 16 Helios Arc UI Kit PNGs   -> /Game/UI/HeliosArc/Kit/<Stem>
  Step 2: 23 Container UI PNGs        -> /Game/UI/Containers/<Stem>
  Step 3: 82 Lootable UI PNGs         -> /Game/UI/Lootables/<Stem>
  Step 4: 26 NPC Faction & Portraits  -> /Game/UI/NPCs/<Stem>

Writes Saved/Logs/helios_ui_kit_import_report.json and exits non-zero on error.
"""
from __future__ import annotations

import json
import math
import sys
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]

UI_KIT_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "helios-arc" / "kit"
UI_KIT_MANIFEST_PATH = UI_KIT_DIR / "kit-manifest.json"

CONTAINERS_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "containers"
CONTAINERS_MANIFEST_PATH = CONTAINERS_UI_DIR / "containers-manifest.json"

LOOTABLES_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "lootables"
LOOTABLES_MANIFEST_PATH = LOOTABLES_UI_DIR / "lootables-manifest.json"

NPC_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "npcs"
NPC_MANIFEST_PATH = NPC_UI_DIR / "npc-manifest.json"

EXPECTED_UI_KIT_COUNT = 16
EXPECTED_CONTAINER_COUNT = 23
EXPECTED_LOOTABLE_COUNT = 82
EXPECTED_NPC_COUNT = 26


def _object_path(package: str) -> str:
    name = package.rsplit("/", 1)[-1]
    return f"{package}.{name}"


def _near(actual: float, expected: float, tol: float = 1e-4) -> bool:
    return math.isfinite(float(actual)) and abs(float(actual) - float(expected)) <= tol


def _set_prop(obj, name: str, value, verify: bool = True) -> None:
    obj.set_editor_property(name, value)
    if not verify:
        return
    actual = obj.get_editor_property(name)
    if isinstance(value, float):
        ok = _near(actual, value, 1e-4)
    else:
        ok = actual == value
    if not ok:
        raise RuntimeError(
            f"Unreal did not retain property '{name}'={value!r} on {obj} (got {actual!r})"
        )


def _try_set_prop(obj, name: str, value) -> bool:
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception:
        return False


def _ensure_directory(unreal, folder: str) -> None:
    if not unreal.EditorAssetLibrary.does_directory_exist(folder):
        unreal.EditorAssetLibrary.make_directory(folder)


def _save_asset(unreal, asset, package: str) -> None:
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save asset: {package}")


def _import_file(unreal, source_path: Path, package: str):
    if not source_path.is_file():
        raise FileNotFoundError(f"Missing source file: {source_path}")
    folder, name = package.rsplit("/", 1)
    _ensure_directory(unreal, folder)

    task = unreal.AssetImportTask()
    _set_prop(task, "filename", str(source_path))
    _set_prop(task, "destination_path", folder)
    _set_prop(task, "destination_name", name)
    _set_prop(task, "automated", True)
    _set_prop(task, "replace_existing", True)
    _try_set_prop(task, "replace_existing_settings", True)
    _set_prop(task, "save", False)

    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])

    expected = _object_path(package)
    asset = unreal.EditorAssetLibrary.load_asset(expected)
    if not asset:
        imported = list(task.get_editor_property("imported_object_paths") or [])
        if imported:
            asset = unreal.EditorAssetLibrary.load_asset(str(imported[0]))
    if not asset:
        raise RuntimeError(
            f"Import failed to produce loadable asset at {expected} from {source_path}"
        )
    return asset


def _collect_manifest_pngs(
    manifest_path: Path,
    fallback_dir: Path,
    list_key: str = "items",
    path_key: str = "source_file",
) -> list[Path]:
    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        paths = [
            PROJECT_ROOT / entry[path_key]
            for entry in manifest.get(list_key, [])
            if entry.get(path_key)
        ]
        if paths:
            return paths
    return sorted(p for p in fallback_dir.glob("*.png") if not p.name.startswith("_"))


def _resolve_no_mipmaps_enum(unreal):
    mip_enum = unreal.TextureMipGenSettings
    for candidate in ("TMGS_NO_MIPMAPS", "TMGS_NoMipmaps"):
        val = getattr(mip_enum, candidate, None)
        if val is not None:
            return val
    return None


def _import_ui_texture_batch(
    unreal,
    step_name: str,
    report_key: str,
    png_paths: list[Path],
    expected_count: int,
    dest_folder: str,
    report: dict,
) -> None:
    if len(png_paths) != expected_count:
        raise RuntimeError(
            f"[{step_name}] Expected {expected_count} PNGs, found {len(png_paths)}"
        )

    compression = unreal.TextureCompressionSettings.TC_DEFAULT
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = _resolve_no_mipmaps_enum(unreal)

    for src in png_paths:
        stem = src.stem
        package = f"{dest_folder}/{stem}"
        try:
            tex = _import_file(unreal, src, package)
            if not isinstance(tex, unreal.Texture2D):
                raise RuntimeError(f"Expected Texture2D for {package}, got {type(tex)}")
            _set_prop(tex, "srgb", True)
            _set_prop(tex, "compression_no_alpha", False)
            _set_prop(tex, "compression_settings", compression)
            _set_prop(tex, "lod_group", lod_group)
            if mip_gen is not None:
                _set_prop(tex, "mip_gen_settings", mip_gen)
            _try_set_prop(tex, "never_stream", True)
            _save_asset(unreal, tex, package)
            report["assets"][report_key].append({
                "name": stem,
                "package": package,
                "object_path": _object_path(package),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "srgb": True,
                "compression": "TC_DEFAULT",
                "lod_group": "TEXTUREGROUP_UI",
                "mip_gen": "TMGS_NoMipmaps",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": step_name,
                "name": stem,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[{step_name}] Failed {package}: {exc}")


def run(unreal_module=None, project_dir_override: Path | None = None) -> dict:
    if unreal_module is None:
        import unreal as unreal_module  # type: ignore[no-redef]
    unreal = unreal_module

    project_dir = (
        Path(project_dir_override).resolve()
        if project_dir_override is not None
        else Path(unreal.Paths.project_dir()).resolve()
    )
    report_path = project_dir / "Saved" / "Logs" / "helios_ui_kit_import_report.json"

    report: dict = {
        "schema": 1,
        "project_dir": str(project_dir),
        "status": "running",
        "summary": {},
        "assets": {
            "ui_kit_textures": [],
            "container_textures": [],
            "lootable_textures": [],
            "npc_textures": [],
        },
        "errors": [],
    }

    try:
        ui_kit_pngs = _collect_manifest_pngs(
            UI_KIT_MANIFEST_PATH, UI_KIT_DIR, list_key="items", path_key="source_file"
        )
        _import_ui_texture_batch(
            unreal,
            step_name="Step1_HeliosUiKitTextures",
            report_key="ui_kit_textures",
            png_paths=ui_kit_pngs,
            expected_count=EXPECTED_UI_KIT_COUNT,
            dest_folder="/Game/UI/HeliosArc/Kit",
            report=report,
        )

        container_pngs = _collect_manifest_pngs(
            CONTAINERS_MANIFEST_PATH,
            CONTAINERS_UI_DIR,
            list_key="items",
            path_key="source_file",
        )
        _import_ui_texture_batch(
            unreal,
            step_name="Step2_ContainerTextures",
            report_key="container_textures",
            png_paths=container_pngs,
            expected_count=EXPECTED_CONTAINER_COUNT,
            dest_folder="/Game/UI/Containers",
            report=report,
        )

        lootable_pngs = _collect_manifest_pngs(
            LOOTABLES_MANIFEST_PATH,
            LOOTABLES_UI_DIR,
            list_key="items",
            path_key="source_file",
        )
        _import_ui_texture_batch(
            unreal,
            step_name="Step3_LootableTextures",
            report_key="lootable_textures",
            png_paths=lootable_pngs,
            expected_count=EXPECTED_LOOTABLE_COUNT,
            dest_folder="/Game/UI/Lootables",
            report=report,
        )

        npc_pngs = _collect_manifest_pngs(
            NPC_MANIFEST_PATH,
            NPC_UI_DIR,
            list_key="textures",
            path_key="source_path",
        )
        _import_ui_texture_batch(
            unreal,
            step_name="Step4_NpcTextures",
            report_key="npc_textures",
            png_paths=npc_pngs,
            expected_count=EXPECTED_NPC_COUNT,
            dest_folder="/Game/UI/NPCs",
            report=report,
        )
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_helios_ui_kit",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosUiKitImport] Fatal error: {exc}")
    finally:
        counts = {k: len(v) for k, v in report["assets"].items()}
        counts["total_processed"] = sum(counts.values())
        counts["error_count"] = len(report["errors"])
        report["summary"] = counts
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_HELIOS_UI_KIT_IMPORT status={report['status']} "
            f"ui_kit={counts['ui_kit_textures']} "
            f"containers={counts['container_textures']} "
            f"lootables={counts['lootable_textures']} "
            f"npcs={counts['npc_textures']} "
            f"errors={counts['error_count']} report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["errors"]:
        sys.exit(1)


if __name__ == "__main__":
    main()

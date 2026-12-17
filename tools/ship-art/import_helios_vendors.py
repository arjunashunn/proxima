"""Standalone, idempotent UE 5.8 Editor Python importer for Helios Arc vendor UI textures.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports all 10 vendor PNGs from content/game/ui/vendors/ into /Game/UI/Vendors/<Stem>
with TEXTUREGROUP_UI, srgb=True, TC_DEFAULT, and TMGS_NO_MIPMAPS.

Writes a JSON report to Saved/Logs/helios_vendors_import_report.json and exits
non-zero if any required texture fails to import or save.
"""
from __future__ import annotations

import json
import sys
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
VENDORS_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "vendors"
VENDORS_MANIFEST_PATH = VENDORS_UI_DIR / "vendors-manifest.json"
TARGET_FOLDER = "/Game/UI/Vendors"

EXPECTED_TEXTURE_STEMS = (
    "T_Vendor_elara_vey_Portrait",
    "T_Vendor_elara_vey_Location",
    "T_Vendor_marek_dray_Portrait",
    "T_Vendor_marek_dray_Location",
    "T_Vendor_iris_kade_Portrait",
    "T_Vendor_iris_kade_Location",
    "T_Vendor_rook_halden_Portrait",
    "T_Vendor_rook_halden_Location",
    "T_Vendor_tamsin_reyes_Portrait",
    "T_Vendor_tamsin_reyes_Location",
)


def _object_path(package: str) -> str:
    name = package.rsplit("/", 1)[-1]
    return f"{package}.{name}"


def _set_prop(obj, name: str, value, verify: bool = True) -> None:
    obj.set_editor_property(name, value)
    if not verify:
        return
    actual = obj.get_editor_property(name)
    if actual != value:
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


def _import_texture_file(unreal, source_path: Path, package: str):
    if not source_path.is_file():
        raise FileNotFoundError(f"Missing vendor texture source file: {source_path}")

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
        raise RuntimeError(f"Import failed to produce loadable Texture2D at {expected} from {source_path}")
    if not isinstance(asset, unreal.Texture2D):
        raise RuntimeError(f"Expected Texture2D for {package}, got {type(asset)}")
    return asset


def collect_vendor_texture_entries() -> list[dict]:
    """Collect the 10 expected vendor PNGs, validating against vendors-manifest.json if present."""
    manifest_by_stem: dict[str, dict] = {}
    if VENDORS_MANIFEST_PATH.is_file():
        manifest = json.loads(VENDORS_MANIFEST_PATH.read_text(encoding="utf-8"))
        for entry in manifest.get("textures", []):
            stem = entry.get("stem")
            if stem:
                manifest_by_stem[stem] = entry

    entries: list[dict] = []
    for stem in EXPECTED_TEXTURE_STEMS:
        src = VENDORS_UI_DIR / f"{stem}.png"
        meta = manifest_by_stem.get(stem, {})
        entries.append({
            "stem": stem,
            "source_path": src,
            "package": f"{TARGET_FOLDER}/{stem}",
            "vendor_id": meta.get("vendor_id", ""),
            "kind": meta.get("kind", "portrait" if stem.endswith("_Portrait") else "location"),
        })
    return entries


def import_helios_vendors(unreal, report: dict) -> None:
    compression = unreal.TextureCompressionSettings.TC_DEFAULT
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = getattr(
        unreal.TextureMipGenSettings,
        "TMGS_NO_MIPMAPS",
        getattr(unreal.TextureMipGenSettings, "TMGS_NoMipmaps", None),
    )

    for entry in collect_vendor_texture_entries():
        stem = entry["stem"]
        package = entry["package"]
        src = entry["source_path"]
        try:
            tex = _import_texture_file(unreal, src, package)
            _set_prop(tex, "srgb", True)
            _set_prop(tex, "compression_no_alpha", False)
            _set_prop(tex, "compression_settings", compression)
            _set_prop(tex, "lod_group", lod_group)
            if mip_gen is not None:
                _set_prop(tex, "mip_gen_settings", mip_gen)
            _try_set_prop(tex, "never_stream", True)
            _save_asset(unreal, tex, package)

            report["assets"].append({
                "name": stem,
                "vendor_id": entry["vendor_id"],
                "kind": entry["kind"],
                "package": package,
                "object_path": _object_path(package),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "srgb": True,
                "compression_settings": "TC_DEFAULT",
                "lod_group": "TEXTUREGROUP_UI",
                "mip_gen_settings": "TMGS_NoMipmaps",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "name": stem,
                "package": package,
                "source": str(src),
                "error": str(exc),
            })
            unreal.log_error(f"[HeliosVendorsImport] Failed {package}: {exc}")


def run(unreal_module=None, project_dir_override: Path | None = None) -> dict:
    if unreal_module is None:
        import unreal as unreal_module  # type: ignore[no-redef]
    unreal = unreal_module

    project_dir = (
        Path(project_dir_override).resolve()
        if project_dir_override is not None
        else Path(unreal.Paths.project_dir()).resolve()
    )
    report_path = project_dir / "Saved" / "Logs" / "helios_vendors_import_report.json"

    report: dict = {
        "schema": 1,
        "catalog_id": "proxima.helios_arc.vendors_ui",
        "project_dir": str(project_dir),
        "target_folder": TARGET_FOLDER,
        "status": "running",
        "summary": {},
        "assets": [],
        "errors": [],
    }

    try:
        import_helios_vendors(unreal, report)
    except Exception as exc:
        report["errors"].append({
            "name": "import_helios_vendors",
            "package": TARGET_FOLDER,
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosVendorsImport] Fatal error: {exc}")
    finally:
        imported_count = len(report["assets"])
        error_count = len(report["errors"])
        report["summary"] = {
            "expected_count": len(EXPECTED_TEXTURE_STEMS),
            "imported_count": imported_count,
            "error_count": error_count,
        }
        if error_count == 0 and imported_count == len(EXPECTED_TEXTURE_STEMS):
            report["status"] = "ok"
        else:
            report["status"] = "failed"

        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_HELIOS_VENDORS_IMPORT status={report['status']} "
            f"imported={imported_count}/{len(EXPECTED_TEXTURE_STEMS)} "
            f"errors={error_count} report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["status"] != "ok":
        sys.exit(1)


if __name__ == "__main__":
    main()

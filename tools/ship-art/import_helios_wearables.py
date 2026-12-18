"""Standalone, idempotent UE 5.8 Editor Python importer for Helios Arc 3D character
wearable meshes (3 helmets, 3 armor rigs/carriers, 1 comms headset).

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python):
    UnrealEngine\\Engine\\Binaries\\Win64\\UnrealEditor-Cmd.exe ^
        proxima.uproject -ExecutePythonScript=tools/ship-art/import_helios_wearables.py ^
        -unattended -nop4 -nosplash -NullRHI

Imports all 7 socket-aligned wearable OBJ meshes from content/ship-art/wearables/
into /Game/ShipArt/Wearables/<Stem>:
  - SM_Helmet_Base          (head_helmet)
  - SM_Helmet_Tactical      (head_helmet)
  - SM_Helmet_Heavy         (head_helmet)
  - SM_Armor_LightRig       (spine_03_armor)
  - SM_Armor_MediumCarrier  (spine_03_armor)
  - SM_Armor_HeavyCarrier   (spine_03_armor)
  - SM_Headset_Comms        (head_headset)

Configures zero collision on every StaticMesh, assigns /Game/Characters/ShipCrew/MI_Crew_Player
(shell/fabric slots) and /Game/ShipArt/Materials/M_ShipWeapon (hardware/visor/accent slots),
writes Saved/Logs/helios_wearables_import_report.json, and exits non-zero on error.
"""
from __future__ import annotations

import json
import math
import sys
import traceback
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import prepare_ue_obj  # noqa: E402

WEARABLES_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "wearables"
WEARABLES_MTL_PATH = WEARABLES_SRC_DIR / "HeliosWearables.mtl"
WEARABLES_MANIFEST_PATH = WEARABLES_SRC_DIR / "wearables-manifest.json"
DEST_FOLDER = "/Game/ShipArt/Wearables"

WEAPON_MATERIAL_PACKAGE = "/Game/ShipArt/Materials/M_ShipWeapon"
PLAYER_MI_PACKAGE = "/Game/Characters/ShipCrew/MI_Crew_Player"

EXPECTED_WEARABLE_STEMS = (
    "SM_Helmet_Base",
    "SM_Helmet_Tactical",
    "SM_Helmet_Heavy",
    "SM_Armor_LightRig",
    "SM_Armor_MediumCarrier",
    "SM_Armor_HeavyCarrier",
    "SM_Headset_Comms",
)

# Material slot routing strictly limited to MI_Crew_Player and M_ShipWeapon
SLOT_TO_MATERIAL_PACKAGE = {
    "WearableShell": PLAYER_MI_PACKAGE,
    "WearableFabric": PLAYER_MI_PACKAGE,
    "WearableHardware": WEAPON_MATERIAL_PACKAGE,
    "WearableVisor": WEAPON_MATERIAL_PACKAGE,
    "WearableAccent": WEAPON_MATERIAL_PACKAGE,
}


def _object_path(package: str) -> str:
    if "." in package.rsplit("/", 1)[-1]:
        return package
    name = package.rsplit("/", 1)[-1]
    return f"{package}.{name}"


def _near(actual: float, expected: float, tol: float = 1e-4) -> bool:
    return math.isfinite(float(actual)) and abs(float(actual) - float(expected)) <= tol


def _set_prop(obj: Any, name: str, value: Any, verify: bool = True) -> None:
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


def _try_set_prop(obj: Any, name: str, value: Any) -> bool:
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception:
        return False


def _ensure_directory(unreal: Any, folder: str) -> None:
    if not unreal.EditorAssetLibrary.does_directory_exist(folder):
        unreal.EditorAssetLibrary.make_directory(folder)


def _save_asset(unreal: Any, asset: Any, package: str) -> None:
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save asset: {package}")


def _import_file(
    unreal: Any,
    source_path: Path,
    package: str,
    options: Any = None,
    factory: Any = None,
) -> Any:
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
    if options is not None:
        task.set_editor_property("options", options)
    if factory is not None:
        task.set_editor_property("factory", factory)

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


def _prepare_mirrored_obj(
    source_obj: Path, staged_dir: Path, mtl_source: Path | None = None
) -> Path:
    """Create handedness-compensated OBJ copy under project Saved/ for legacy UE import."""
    staged_dir.mkdir(parents=True, exist_ok=True)
    if mtl_source is not None and mtl_source.is_file():
        staged_mtl = staged_dir / mtl_source.name
        mtl_bytes = mtl_source.read_bytes()
        if not staged_mtl.exists() or staged_mtl.read_bytes() != mtl_bytes:
            staged_mtl.write_bytes(mtl_bytes)
    mirrored = prepare_ue_obj.mirror_obj(source_obj.read_bytes())
    staged_obj = staged_dir / source_obj.name
    if not staged_obj.exists() or staged_obj.read_bytes() != mirrored:
        staged_obj.write_bytes(mirrored)
    return staged_obj


def _static_mesh_import_options(unreal: Any) -> Any:
    options = unreal.FbxImportUI()
    _set_prop(options, "automated_import_should_detect_type", False)
    _set_prop(options, "mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    _set_prop(options, "import_mesh", True)
    _set_prop(options, "import_as_skeletal", False)
    _set_prop(options, "import_materials", False)
    _set_prop(options, "import_textures", False)
    data = options.get_editor_property("static_mesh_import_data")
    _set_prop(data, "combine_meshes", True)
    _set_prop(data, "auto_generate_collision", False)
    _set_prop(data, "generate_lightmap_u_vs", True)
    _set_prop(data, "import_uniform_scale", 1.0)
    _set_prop(
        data,
        "normal_import_method",
        unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS,
    )
    return options


def _load_wearables_manifest() -> dict[str, dict[str, Any]]:
    if not WEARABLES_MANIFEST_PATH.is_file():
        return {}
    data = json.loads(WEARABLES_MANIFEST_PATH.read_text(encoding="utf-8"))
    by_name: dict[str, dict[str, Any]] = {}
    for entry in data.get("items", []):
        name = entry.get("name")
        if name:
            by_name[str(name)] = entry
    return by_name


def _resolve_material_for_slot(
    slot_name: str,
    primary_pkg: str,
    loaded_mats: dict[str, Any],
) -> tuple[str, Any]:
    low = slot_name.lower()
    for token, pkg in SLOT_TO_MATERIAL_PACKAGE.items():
        if token.lower() in low:
            if pkg in loaded_mats:
                return pkg, loaded_mats[pkg]
    if primary_pkg in loaded_mats:
        return primary_pkg, loaded_mats[primary_pkg]
    for fallback_pkg in (WEAPON_MATERIAL_PACKAGE, PLAYER_MI_PACKAGE):
        if fallback_pkg in loaded_mats:
            return fallback_pkg, loaded_mats[fallback_pkg]
    raise RuntimeError(f"No wearable material available for slot '{slot_name}'")


def import_wearable_meshes(unreal: Any, staged_root: Path, report: dict[str, Any]) -> None:
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")

    loaded_mats: dict[str, Any] = {}
    for pkg in (WEAPON_MATERIAL_PACKAGE, PLAYER_MI_PACKAGE):
        mat = unreal.EditorAssetLibrary.load_asset(_object_path(pkg))
        if mat is not None:
            loaded_mats[pkg] = mat

    if not loaded_mats:
        raise RuntimeError(
            "Required wearable materials missing: neither "
            f"{WEAPON_MATERIAL_PACKAGE} nor {PLAYER_MI_PACKAGE} could be loaded."
        )

    manifest_by_name = _load_wearables_manifest()
    _ensure_directory(unreal, DEST_FOLDER)

    original_obj_cvar = unreal.SystemLibrary.get_console_variable_int_value(
        "Interchange.FeatureFlags.Import.OBJ"
    )
    try:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, "Interchange.FeatureFlags.Import.OBJ 0"
            )

        for stem in EXPECTED_WEARABLE_STEMS:
            src_obj = WEARABLES_SRC_DIR / f"{stem}.obj"
            package = f"{DEST_FOLDER}/{stem}"
            meta = manifest_by_name.get(stem, {})
            primary_pkg = str(meta.get("primary_material") or WEAPON_MATERIAL_PACKAGE)
            try:
                if not src_obj.is_file():
                    raise FileNotFoundError(f"Missing wearable OBJ: {src_obj}")
                staged_obj = _prepare_mirrored_obj(
                    src_obj, staged_root / "wearables", WEARABLES_MTL_PATH
                )
                options = _static_mesh_import_options(unreal)
                mesh = _import_file(
                    unreal,
                    staged_obj,
                    package,
                    options=options,
                    factory=unreal.FbxFactory(),
                )
                if not isinstance(mesh, unreal.StaticMesh):
                    raise RuntimeError(f"Expected StaticMesh at {package}, got {type(mesh)}")

                # Assign MI_Crew_Player / M_ShipWeapon across every material slot
                slots = list(mesh.get_editor_property("static_materials") or [])
                assigned_slots: dict[str, str] = {}
                for idx, slot in enumerate(slots):
                    slot_name = str(slot.get_editor_property("material_slot_name"))
                    # Headset outer shell uses M_ShipWeapon hardware look; fabric pad stays MI_Crew_Player
                    if stem == "SM_Headset_Comms" and "wearableshell" in slot_name.lower():
                        chosen_pkg = (
                            WEAPON_MATERIAL_PACKAGE
                            if WEAPON_MATERIAL_PACKAGE in loaded_mats
                            else PLAYER_MI_PACKAGE
                        )
                        chosen_mat = loaded_mats[chosen_pkg]
                    else:
                        chosen_pkg, chosen_mat = _resolve_material_for_slot(
                            slot_name, primary_pkg, loaded_mats
                        )
                    mesh.set_material(idx, chosen_mat)
                    assigned_slots[slot_name] = chosen_pkg

                # Explicitly strip all collision primitives for attached character wearable meshes
                mesh_editor.remove_collisions(mesh)

                bounds = mesh.get_bounding_box()
                actual_min = [
                    round(float(bounds.min.x), 2),
                    round(float(bounds.min.y), 2),
                    round(float(bounds.min.z), 2),
                ]
                actual_max = [
                    round(float(bounds.max.x), 2),
                    round(float(bounds.max.y), 2),
                    round(float(bounds.max.z), 2),
                ]
                actual_dims = [
                    round(actual_max[i] - actual_min[i], 2) for i in range(3)
                ]

                _save_asset(unreal, mesh, package)
                report["assets"]["wearable_meshes"].append({
                    "name": stem,
                    "asset_id": meta.get("asset_id", ""),
                    "category": meta.get("category", ""),
                    "socket_name": meta.get("socket_name", ""),
                    "bone_name": meta.get("bone_name", ""),
                    "package": package,
                    "object_path": _object_path(package),
                    "source": src_obj.relative_to(PROJECT_ROOT).as_posix(),
                    "collision": "none",
                    "material_slots": assigned_slots,
                    "bounds_min_cm": actual_min,
                    "bounds_max_cm": actual_max,
                    "dims_cm": actual_dims,
                    "status": "ok",
                })
            except Exception as exc:
                report["errors"].append({
                    "step": "ImportWearableMeshes",
                    "name": stem,
                    "package": package,
                    "error": str(exc),
                })
                unreal.log_error(f"[HeliosWearablesImport] Failed {package}: {exc}")
    finally:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, f"Interchange.FeatureFlags.Import.OBJ {original_obj_cvar}"
            )


def run(
    unreal_module: Any = None,
    project_dir_override: Path | None = None,
) -> dict[str, Any]:
    if unreal_module is None:
        import unreal as unreal_module  # type: ignore[no-redef]
    unreal = unreal_module

    project_dir = (
        Path(project_dir_override).resolve()
        if project_dir_override is not None
        else Path(unreal.Paths.project_dir()).resolve()
    )
    report_path = project_dir / "Saved" / "Logs" / "helios_wearables_import_report.json"
    staged_root = project_dir / "Saved" / "HeliosWearablesImport"

    report: dict[str, Any] = {
        "schema": 1,
        "project_dir": str(project_dir),
        "destination_folder": DEST_FOLDER,
        "status": "running",
        "summary": {},
        "assets": {
            "wearable_meshes": [],
        },
        "errors": [],
    }

    try:
        import_wearable_meshes(unreal, staged_root, report)
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_helios_wearables",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosWearablesImport] Fatal error: {exc}")
    finally:
        wearable_count = len(report["assets"]["wearable_meshes"])
        error_count = len(report["errors"])
        report["summary"] = {
            "wearable_meshes": wearable_count,
            "expected_wearable_meshes": len(EXPECTED_WEARABLE_STEMS),
            "error_count": error_count,
        }
        report["status"] = (
            "ok"
            if error_count == 0 and wearable_count == len(EXPECTED_WEARABLE_STEMS)
            else "failed"
        )
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_HELIOS_WEARABLES_IMPORT status={report['status']} "
            f"wearables={wearable_count}/{len(EXPECTED_WEARABLE_STEMS)} "
            f"errors={error_count} report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["status"] != "ok":
        sys.exit(1)


if __name__ == "__main__":
    main()

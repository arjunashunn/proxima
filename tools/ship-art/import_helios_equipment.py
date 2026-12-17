"""Standalone, idempotent UE 5.8 Editor Python importer for Helios Arc equipment,
3D weapon meshes, and operator material palette.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports and updates:
  Step 1: 47 equipment & operator PNG textures -> /Game/UI/Equipment/<Stem>
          (TEXTUREGROUP_UI, srgb=True, TC_DEFAULT, TMGS_NO_MIPMAPS)
  Step 2: 9 hard-sci-fi 3D weapon OBJ meshes   -> /Game/ShipArt/Weapons/<Stem>
          (no collision, assigned /Game/ShipArt/Materials/M_ShipWeapon)
  Step 3: /Game/Characters/ShipCrew/MI_Crew_Player vector parameters:
          PrimaryColor = (0.12, 0.14, 0.16, 1.0)  # dark tactical charcoal
          AccentColor  = (0.85, 0.54, 0.16, 1.0)  # safety amber

Writes Saved/Logs/helios_equipment_import_report.json and exits non-zero on error.
"""
from __future__ import annotations

import json
import math
import sys
import traceback
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import prepare_ue_obj  # noqa: E402

EQUIPMENT_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "equipment"
EQUIPMENT_MANIFEST_PATH = EQUIPMENT_UI_DIR / "equipment-manifest.json"
WEAPONS_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "weapons"
WEAPONS_MTL_PATH = WEAPONS_SRC_DIR / "HeliosWeapons.mtl"

WEAPON_MATERIAL_PACKAGE = "/Game/ShipArt/Materials/M_ShipWeapon"
PLAYER_MI_PACKAGE = "/Game/Characters/ShipCrew/MI_Crew_Player"
CREW_FALLBACK_BASE_PACKAGE = "/Game/Characters/ShipCrew/M_ShipCrewBase"

# Exact 4-swatch Helios Arc operator palette target values
PLAYER_PRIMARY_COLOR = (0.12, 0.14, 0.16, 1.0)  # Dark tactical charcoal
PLAYER_ACCENT_COLOR = (0.85, 0.54, 0.16, 1.0)   # Safety amber

EXPECTED_WEAPON_STEMS = (
    "SM_Weapon_AR7C",
    "SM_Weapon_KX9",
    "SM_Weapon_BR47",
    "SM_Weapon_DM1_762",
    "SM_Weapon_MCS12",
    "SM_Weapon_LR9S",
    "SM_Weapon_HMG556",
    "SM_Weapon_CP9",
    "SM_Weapon_CP45",
)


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


def _import_file(unreal, source_path: Path, package: str, options=None, factory=None):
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
        raise RuntimeError(f"Import failed to produce loadable asset at {expected} from {source_path}")
    return asset


def _prepare_mirrored_obj(source_obj: Path, staged_dir: Path, mtl_source: Path | None = None) -> Path:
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


def _static_mesh_import_options(unreal):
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
    _set_prop(data, "normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
    return options


# ---------------------------------------------------------------------------
# Step 1: Import all 47 Equipment & Operator UI PNGs -> /Game/UI/Equipment/
# ---------------------------------------------------------------------------
def collect_equipment_pngs() -> list[Path]:
    if EQUIPMENT_MANIFEST_PATH.is_file():
        manifest = json.loads(EQUIPMENT_MANIFEST_PATH.read_text(encoding="utf-8"))
        paths = [PROJECT_ROOT / entry["source_file"] for entry in manifest.get("items", [])]
        if paths:
            return paths
    return sorted(p for p in EQUIPMENT_UI_DIR.glob("*.png") if not p.name.startswith("_"))


def import_equipment_textures(unreal, report: dict) -> None:
    png_paths = collect_equipment_pngs()
    if len(png_paths) != 47:
        raise RuntimeError(
            f"Expected 47 equipment PNGs in {EQUIPMENT_UI_DIR}, found {len(png_paths)}"
        )

    compression = unreal.TextureCompressionSettings.TC_DEFAULT
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", None)

    for src in png_paths:
        stem = src.stem
        package = f"/Game/UI/Equipment/{stem}"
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
            report["assets"]["equipment_textures"].append({
                "name": stem,
                "package": package,
                "object_path": _object_path(package),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "srgb": True,
                "compression": "TC_DEFAULT",
                "lod_group": "TEXTUREGROUP_UI",
                "mip_gen": "TMGS_NO_MIPMAPS",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "Step1_EquipmentTextures",
                "name": stem,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[Step1] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step 2: Import all 9 Weapon OBJ Meshes -> /Game/ShipArt/Weapons/
# ---------------------------------------------------------------------------
def import_weapon_meshes(unreal, staged_root: Path, report: dict) -> None:
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")

    weapon_mat = unreal.EditorAssetLibrary.load_asset(_object_path(WEAPON_MATERIAL_PACKAGE))
    if not weapon_mat:
        raise RuntimeError(
            f"Required weapon material missing: {WEAPON_MATERIAL_PACKAGE}. "
            "Run tools/ship-art/import_all_production_assets.py first."
        )

    original_obj_cvar = unreal.SystemLibrary.get_console_variable_int_value(
        "Interchange.FeatureFlags.Import.OBJ"
    )
    try:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, "Interchange.FeatureFlags.Import.OBJ 0"
            )

        for stem in EXPECTED_WEAPON_STEMS:
            src_obj = WEAPONS_SRC_DIR / f"{stem}.obj"
            package = f"/Game/ShipArt/Weapons/{stem}"
            try:
                if not src_obj.is_file():
                    raise FileNotFoundError(f"Missing weapon OBJ: {src_obj}")
                staged_obj = _prepare_mirrored_obj(
                    src_obj, staged_root / "weapons", WEAPONS_MTL_PATH
                )
                options = _static_mesh_import_options(unreal)
                mesh = _import_file(
                    unreal, staged_obj, package, options=options, factory=unreal.FbxFactory()
                )
                if not isinstance(mesh, unreal.StaticMesh):
                    raise RuntimeError(f"Expected StaticMesh at {package}, got {type(mesh)}")

                # Assign /Game/ShipArt/Materials/M_ShipWeapon to every material slot
                slots = mesh.get_editor_property("static_materials")
                assigned_slots: dict[str, str] = {}
                for idx, slot in enumerate(slots):
                    slot_name = str(slot.get_editor_property("material_slot_name"))
                    mesh.set_material(idx, weapon_mat)
                    assigned_slots[slot_name] = WEAPON_MATERIAL_PACKAGE

                # Explicitly strip all collision primitives for held/UI weapon meshes
                mesh_editor.remove_collisions(mesh)

                bounds = mesh.get_bounding_box()
                actual_min = [round(float(bounds.min.x), 2), round(float(bounds.min.y), 2), round(float(bounds.min.z), 2)]
                actual_max = [round(float(bounds.max.x), 2), round(float(bounds.max.y), 2), round(float(bounds.max.z), 2)]

                _save_asset(unreal, mesh, package)
                report["assets"]["weapon_meshes"].append({
                    "name": stem,
                    "package": package,
                    "object_path": _object_path(package),
                    "source": src_obj.relative_to(PROJECT_ROOT).as_posix(),
                    "collision": "none",
                    "material": WEAPON_MATERIAL_PACKAGE,
                    "material_slots": assigned_slots,
                    "bounds_min_cm": actual_min,
                    "bounds_max_cm": actual_max,
                    "status": "ok",
                })
            except Exception as exc:
                report["errors"].append({
                    "step": "Step2_WeaponMeshes",
                    "name": stem,
                    "package": package,
                    "error": str(exc),
                })
                unreal.log_error(f"[Step2] Failed {package}: {exc}")
    finally:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, f"Interchange.FeatureFlags.Import.OBJ {original_obj_cvar}"
            )


# ---------------------------------------------------------------------------
# Step 3: Update /Game/Characters/ShipCrew/MI_Crew_Player Palette Parameters
# ---------------------------------------------------------------------------
def update_player_material_palette(unreal, report: dict) -> None:
    mel = unreal.MaterialEditingLibrary
    obj_path = _object_path(PLAYER_MI_PACKAGE)
    try:
        mi = None
        if unreal.EditorAssetLibrary.does_asset_exist(obj_path):
            mi = unreal.EditorAssetLibrary.load_asset(obj_path)
        if not mi or not isinstance(mi, unreal.MaterialInstanceConstant):
            folder, name = PLAYER_MI_PACKAGE.rsplit("/", 1)
            _ensure_directory(unreal, folder)
            mi = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                name,
                folder,
                unreal.MaterialInstanceConstant,
                unreal.MaterialInstanceConstantFactoryNew(),
            )
            if not mi:
                raise RuntimeError(f"Could not create MaterialInstanceConstant at {PLAYER_MI_PACKAGE}")
            fallback_parent = unreal.EditorAssetLibrary.load_asset(_object_path(CREW_FALLBACK_BASE_PACKAGE))
            if fallback_parent:
                mel.set_material_instance_parent(mi, fallback_parent)

        primary_col = unreal.LinearColor(*PLAYER_PRIMARY_COLOR)
        accent_col = unreal.LinearColor(*PLAYER_ACCENT_COLOR)
        applied: dict[str, list[float]] = {}

        # Always set explicit canonical parameter names requested for Helios Arc operator
        if mel.set_material_instance_vector_parameter_value(mi, "PrimaryColor", primary_col):
            applied["PrimaryColor"] = list(PLAYER_PRIMARY_COLOR)
        if mel.set_material_instance_vector_parameter_value(mi, "AccentColor", accent_col):
            applied["AccentColor"] = list(PLAYER_ACCENT_COLOR)

        # Also update any matching parent vector parameter names (e.g. M_Mannequin tint params)
        parent = mi.get_editor_property("parent")
        if parent is not None:
            for raw_name in [str(n) for n in mel.get_vector_parameter_names(parent)]:
                if raw_name in applied:
                    continue
                low = raw_name.lower()
                if any(tok in low for tok in ("accent", "logo", "emissive", "trim", "highlight")):
                    if mel.set_material_instance_vector_parameter_value(mi, raw_name, accent_col):
                        applied[raw_name] = list(PLAYER_ACCENT_COLOR)
                elif any(tok in low for tok in ("paint", "tint", "base", "primary", "color", "body")):
                    if mel.set_material_instance_vector_parameter_value(mi, raw_name, primary_col):
                        applied[raw_name] = list(PLAYER_PRIMARY_COLOR)

        mel.update_material_instance(mi)
        _save_asset(unreal, mi, PLAYER_MI_PACKAGE)
        report["assets"]["crew_material_updates"].append({
            "name": "MI_Crew_Player",
            "package": PLAYER_MI_PACKAGE,
            "object_path": obj_path,
            "applied_parameters": applied,
            "status": "ok",
        })
    except Exception as exc:
        report["errors"].append({
            "step": "Step3_PlayerMaterialPalette",
            "name": "MI_Crew_Player",
            "package": PLAYER_MI_PACKAGE,
            "error": str(exc),
        })
        unreal.log_error(f"[Step3] Failed {PLAYER_MI_PACKAGE}: {exc}")


# ---------------------------------------------------------------------------
# Entrypoint
# ---------------------------------------------------------------------------
def run(unreal_module=None, project_dir_override: Path | None = None) -> dict:
    if unreal_module is None:
        import unreal as unreal_module  # type: ignore[no-redef]
    unreal = unreal_module

    project_dir = (
        Path(project_dir_override).resolve()
        if project_dir_override is not None
        else Path(unreal.Paths.project_dir()).resolve()
    )
    report_path = project_dir / "Saved" / "Logs" / "helios_equipment_import_report.json"
    staged_root = project_dir / "Saved" / "HeliosEquipmentImport"

    report: dict = {
        "schema": 1,
        "project_dir": str(project_dir),
        "status": "running",
        "summary": {},
        "assets": {
            "equipment_textures": [],
            "weapon_meshes": [],
            "crew_material_updates": [],
        },
        "errors": [],
    }

    try:
        import_equipment_textures(unreal, report)
        import_weapon_meshes(unreal, staged_root, report)
        update_player_material_palette(unreal, report)
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_helios_equipment",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosEquipmentImport] Fatal error: {exc}")
    finally:
        counts = {k: len(v) for k, v in report["assets"].items()}
        counts["total_processed"] = sum(counts.values())
        counts["error_count"] = len(report["errors"])
        report["summary"] = counts
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_HELIOS_EQUIPMENT_IMPORT status={report['status']} "
            f"textures={counts['equipment_textures']} weapons={counts['weapon_meshes']} "
            f"materials={counts['crew_material_updates']} errors={counts['error_count']} "
            f"report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["errors"]:
        sys.exit(1)


if __name__ == "__main__":
    main()

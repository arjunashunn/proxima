"""Standalone, idempotent UE 5.8 Editor Python importer for Helios Arc loot
containers (23 UI icons + 8 hard-sci-fi 3D OBJ meshes) and 82 lootable item icons.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports and updates:
  Step 1: 23 container UI PNG textures  -> /Game/UI/Containers/T_Container_*
          (TEXTUREGROUP_UI, srgb=True, TC_DEFAULT, TMGS_NO_MIPMAPS)
  Step 2: 82 lootable UI PNG textures   -> /Game/UI/Lootables/T_Loot_*
          (TEXTUREGROUP_UI, srgb=True, TC_DEFAULT, TMGS_NO_MIPMAPS)
  Step 3: 8 3D container OBJ meshes     -> /Game/ShipArt/Containers/SM_Container_*
          (box collision + PBR materials M_ShipLootCrate, M_ShipMetal,
           M_ShipClean, M_ShipSafety)

Writes Saved/Logs/helios_containers_lootables_import_report.json and exits
non-zero on any error.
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

CONTAINERS_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "containers"
CONTAINERS_MANIFEST_PATH = CONTAINERS_UI_DIR / "containers-manifest.json"
LOOTABLES_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "lootables"
LOOTABLES_MANIFEST_PATH = LOOTABLES_UI_DIR / "lootables-manifest.json"
CONTAINERS_MESH_DIR = PROJECT_ROOT / "content" / "ship-art" / "containers"
CONTAINERS_MTL_PATH = CONTAINERS_MESH_DIR / "HeliosContainers.mtl"

EXPECTED_CONTAINER_ICON_COUNT = 23
EXPECTED_LOOTABLE_ICON_COUNT = 82

CONTAINER_MATERIAL_PACKAGES = {
    "M_ShipLootCrate": "/Game/ShipArt/Materials/M_ShipLootCrate",
    "M_ShipMetal": "/Game/ShipArt/Materials/M_ShipMetal",
    "M_ShipClean": "/Game/ShipArt/Materials/M_ShipClean",
    "M_ShipSafety": "/Game/ShipArt/Materials/M_ShipSafety",
}

CONTAINER_SLOT_TO_MATERIAL = {
    "ContainerBody": "M_ShipLootCrate",
    "ContainerMetal": "M_ShipMetal",
    "ContainerClean": "M_ShipClean",
    "ContainerGlass": "M_ShipClean",
    "ContainerSafety": "M_ShipSafety",
    "ContainerAccent": "M_ShipSafety",
}

EXPECTED_CONTAINER_MESHES = (
    ("SM_Container_WeaponCrate", "M_ShipLootCrate"),
    ("SM_Container_FootLocker", "M_ShipLootCrate"),
    ("SM_Container_LockerMulti", "M_ShipMetal"),
    ("SM_Container_MedicalStorage", "M_ShipClean"),
    ("SM_Container_Safe", "M_ShipMetal"),
    ("SM_Container_BiometricCase", "M_ShipLootCrate"),
    ("SM_Container_ServerRack", "M_ShipMetal"),
    ("SM_Container_ToolChest", "M_ShipSafety"),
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
    _set_prop(
        data,
        "normal_import_method",
        unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS,
    )
    return options


def _collect_manifest_pngs(manifest_path: Path, fallback_dir: Path) -> list[Path]:
    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        paths = [
            PROJECT_ROOT / entry["source_file"]
            for entry in manifest.get("items", [])
            if entry.get("source_file")
        ]
        if paths:
            return paths
    return sorted(p for p in fallback_dir.glob("*.png") if not p.name.startswith("_"))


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
    mip_gen = getattr(
        unreal.TextureMipGenSettings,
        "TMGS_NO_MIPMAPS",
        getattr(unreal.TextureMipGenSettings, "TMGS_NoMipmaps", None),
    )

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


# ---------------------------------------------------------------------------
# Step 3: Import all 8 3D Container OBJ Meshes -> /Game/ShipArt/Containers/
# ---------------------------------------------------------------------------
def _resolve_material_for_slot(slot_name: str, default_key: str, loaded_mats: dict[str, object]) -> tuple[str, object]:
    for token, mat_key in CONTAINER_SLOT_TO_MATERIAL.items():
        if token.lower() in slot_name.lower():
            return mat_key, loaded_mats[mat_key]
    return default_key, loaded_mats[default_key]


def import_container_meshes(unreal, staged_root: Path, report: dict) -> None:
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")

    loaded_mats: dict[str, object] = {}
    missing_mats: list[str] = []
    for key, pkg in CONTAINER_MATERIAL_PACKAGES.items():
        mat = unreal.EditorAssetLibrary.load_asset(_object_path(pkg))
        if not mat:
            missing_mats.append(pkg)
        else:
            loaded_mats[key] = mat
    if missing_mats:
        raise RuntimeError(
            "Required shipboard PBR material(s) missing: "
            + ", ".join(missing_mats)
            + ". Run tools/ship-art/import_all_production_assets.py first."
        )

    original_obj_cvar = unreal.SystemLibrary.get_console_variable_int_value(
        "Interchange.FeatureFlags.Import.OBJ"
    )
    try:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, "Interchange.FeatureFlags.Import.OBJ 0"
            )

        for stem, default_mat_key in EXPECTED_CONTAINER_MESHES:
            src_obj = CONTAINERS_MESH_DIR / f"{stem}.obj"
            package = f"/Game/ShipArt/Containers/{stem}"
            try:
                if not src_obj.is_file():
                    raise FileNotFoundError(f"Missing container OBJ: {src_obj}")
                staged_obj = _prepare_mirrored_obj(
                    src_obj, staged_root / "containers", CONTAINERS_MTL_PATH
                )
                options = _static_mesh_import_options(unreal)
                mesh = _import_file(
                    unreal, staged_obj, package, options=options, factory=unreal.FbxFactory()
                )
                if not isinstance(mesh, unreal.StaticMesh):
                    raise RuntimeError(f"Expected StaticMesh at {package}, got {type(mesh)}")

                # Map each OBJ material slot to canonical shipboard PBR materials
                slots = mesh.get_editor_property("static_materials")
                assigned_slots: dict[str, str] = {}
                for idx, slot in enumerate(slots):
                    slot_name = str(slot.get_editor_property("material_slot_name"))
                    mat_key, mat_asset = _resolve_material_for_slot(
                        slot_name, default_mat_key, loaded_mats
                    )
                    mesh.set_material(idx, mat_asset)
                    assigned_slots[slot_name] = CONTAINER_MATERIAL_PACKAGES[mat_key]

                # Assign deterministic simple box collision
                mesh_editor.remove_collisions(mesh)
                if mesh_editor.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX) < 0:
                    raise RuntimeError(f"Failed adding box collision to {stem}")
                body = mesh.get_editor_property("body_setup")
                if body is not None:
                    _try_set_prop(
                        body,
                        "collision_trace_flag",
                        unreal.CollisionTraceFlag.CTF_USE_DEFAULT,
                    )
                col_count = mesh_editor.get_simple_collision_count(mesh)
                if col_count != 1:
                    raise RuntimeError(
                        f"Expected 1 simple box collision on {stem}, got {col_count}"
                    )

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

                _save_asset(unreal, mesh, package)
                report["assets"]["container_meshes"].append({
                    "name": stem,
                    "package": package,
                    "object_path": _object_path(package),
                    "source": src_obj.relative_to(PROJECT_ROOT).as_posix(),
                    "collision": "box",
                    "simple_collision_count": col_count,
                    "material_slots": assigned_slots,
                    "bounds_min_cm": actual_min,
                    "bounds_max_cm": actual_max,
                    "status": "ok",
                })
            except Exception as exc:
                report["errors"].append({
                    "step": "Step3_ContainerMeshes",
                    "name": stem,
                    "package": package,
                    "error": str(exc),
                })
                unreal.log_error(f"[Step3] Failed {package}: {exc}")
    finally:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, f"Interchange.FeatureFlags.Import.OBJ {original_obj_cvar}"
            )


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
    report_path = (
        project_dir / "Saved" / "Logs" / "helios_containers_lootables_import_report.json"
    )
    staged_root = project_dir / "Saved" / "HeliosContainersLootablesImport"

    report: dict = {
        "schema": 1,
        "project_dir": str(project_dir),
        "status": "running",
        "summary": {},
        "assets": {
            "container_textures": [],
            "lootable_textures": [],
            "container_meshes": [],
        },
        "errors": [],
    }

    try:
        container_pngs = _collect_manifest_pngs(CONTAINERS_MANIFEST_PATH, CONTAINERS_UI_DIR)
        _import_ui_texture_batch(
            unreal,
            step_name="Step1_ContainerTextures",
            report_key="container_textures",
            png_paths=container_pngs,
            expected_count=EXPECTED_CONTAINER_ICON_COUNT,
            dest_folder="/Game/UI/Containers",
            report=report,
        )

        lootable_pngs = _collect_manifest_pngs(LOOTABLES_MANIFEST_PATH, LOOTABLES_UI_DIR)
        _import_ui_texture_batch(
            unreal,
            step_name="Step2_LootableTextures",
            report_key="lootable_textures",
            png_paths=lootable_pngs,
            expected_count=EXPECTED_LOOTABLE_ICON_COUNT,
            dest_folder="/Game/UI/Lootables",
            report=report,
        )

        import_container_meshes(unreal, staged_root, report)
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_helios_containers_lootables",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosContainersLootablesImport] Fatal error: {exc}")
    finally:
        counts = {k: len(v) for k, v in report["assets"].items()}
        counts["total_processed"] = sum(counts.values())
        counts["error_count"] = len(report["errors"])
        report["summary"] = counts
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_HELIOS_CONTAINERS_LOOTABLES_IMPORT status={report['status']} "
            f"container_textures={counts['container_textures']} "
            f"lootable_textures={counts['lootable_textures']} "
            f"container_meshes={counts['container_meshes']} "
            f"errors={counts['error_count']} report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["errors"]:
        sys.exit(1)


if __name__ == "__main__":
    main()

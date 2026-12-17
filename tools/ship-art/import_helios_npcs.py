"""Standalone, idempotent UE 5.8 Editor Python importer for Helios Arc NPCs & Quadruped Drones.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports and builds:
  Step 1: 26 Helios Arc NPC & Faction UI PNGs   -> /Game/UI/NPCs/<Stem>
          (TEXTUREGROUP_UI, sRGB=True, TC_DEFAULT, TMGS_NoMipmaps)
  Step 2: 3 3D Quadruped Drone OBJ StaticMeshes -> /Game/ShipArt/Drones/<Stem>
          (box collision + PBR materials: M_ShipClean, M_ShipHull, M_ShipSafety)
  Step 3: 6 Faction Character MaterialInstances -> /Game/Characters/ShipCrew/MI_Crew_*
          (parented to /Game/Characters/Mannequins/Materials/M_Mannequin or
           /Game/Characters/ShipCrew/M_ShipCrewBase fallback)

Writes a JSON report to Saved/Logs/helios_npc_import_report.json and exits non-zero
if any asset fails.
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

NPC_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "npcs"
NPC_UI_MANIFEST_PATH = NPC_UI_DIR / "npc-manifest.json"
DRONES_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "drones"
DRONES_MTL_PATH = DRONES_SRC_DIR / "QuadrupedDrones.mtl"

EXPECTED_NPC_TEXTURE_COUNT = 26

DRONE_MESH_SPECS = [
    {
        "name": "SM_Drone_QD1_Watcher",
        "file": "SM_Drone_QD1_Watcher.obj",
        "package": "/Game/ShipArt/Drones/SM_Drone_QD1_Watcher",
        "primary_material": "M_ShipClean",
        "slot_map": {
            "DroneClean": "M_ShipClean",
            "DroneFrame": "M_ShipGantry",
            "DroneJoint": "M_ShipMetal",
            "DroneOptic": "M_ExtractionBeacon",
            "DroneAmber": "M_ShipLuminaire",
        },
        "expected_min_z": 0.0,
    },
    {
        "name": "SM_Drone_QD2_Warden",
        "file": "SM_Drone_QD2_Warden.obj",
        "package": "/Game/ShipArt/Drones/SM_Drone_QD2_Warden",
        "primary_material": "M_ShipHull",
        "slot_map": {
            "DroneArmor": "M_ShipHull",
            "DroneFrame": "M_ShipGantry",
            "DroneJoint": "M_ShipMetal",
            "DroneWeapon": "M_ShipWeapon",
            "DroneAmber": "M_ShipLuminaire",
        },
        "expected_min_z": 0.0,
    },
    {
        "name": "SM_Drone_QD3_Carrier",
        "file": "SM_Drone_QD3_Carrier.obj",
        "package": "/Game/ShipArt/Drones/SM_Drone_QD3_Carrier",
        "primary_material": "M_ShipSafety",
        "slot_map": {
            "DroneSafety": "M_ShipSafety",
            "DroneFrame": "M_ShipGantry",
            "DroneJoint": "M_ShipMetal",
            "DroneCargo": "M_ShipDeck",
            "DroneAmber": "M_ShipLuminaire",
        },
        "expected_min_z": 0.0,
    },
]

FACTION_MATERIAL_SPECS = [
    {
        "name": "MI_Crew_SecurityGuard",
        "package": "/Game/Characters/ShipCrew/MI_Crew_SecurityGuard",
        "faction": "security",
        "primary": (0.11, 0.13, 0.15, 1.0),
        "accent": (0.82, 0.86, 0.90, 1.0),
        "metallic": 0.30,
        "roughness": 0.55,
        "emissive_power": 0.35,
    },
    {
        "name": "MI_Crew_Civilian",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Civilian",
        "faction": "civilians",
        "primary": (0.22, 0.28, 0.34, 1.0),
        "accent": (0.76, 0.42, 0.18, 1.0),
        "metallic": 0.10,
        "roughness": 0.72,
        "emissive_power": 0.15,
    },
    {
        "name": "MI_Crew_Civilian_MedSci",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Civilian_MedSci",
        "faction": "civilians",
        "primary": (0.78, 0.84, 0.86, 1.0),
        "accent": (0.18, 0.56, 0.58, 1.0),
        "metallic": 0.08,
        "roughness": 0.64,
        "emissive_power": 0.20,
    },
    {
        "name": "MI_Crew_Scavenger",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Scavenger",
        "faction": "scavengers",
        "primary": (0.28, 0.25, 0.19, 1.0),
        "accent": (0.86, 0.68, 0.16, 1.0),
        "metallic": 0.18,
        "roughness": 0.78,
        "emissive_power": 0.20,
    },
    {
        "name": "MI_Crew_Rebel",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Rebel",
        "faction": "rebels",
        "primary": (0.15, 0.16, 0.16, 1.0),
        "accent": (0.82, 0.16, 0.16, 1.0),
        "metallic": 0.22,
        "roughness": 0.62,
        "emissive_power": 0.45,
    },
    {
        "name": "MI_Crew_EliteBoss",
        "package": "/Game/Characters/ShipCrew/MI_Crew_EliteBoss",
        "faction": "elite_units",
        "primary": (0.09, 0.10, 0.12, 1.0),
        "accent": (0.96, 0.56, 0.12, 1.0),
        "metallic": 0.48,
        "roughness": 0.42,
        "emissive_power": 2.4,
    },
]

MANNEQUIN_PARENT_PACKAGE = "/Game/Characters/Mannequins/Materials/M_Mannequin"
CREW_FALLBACK_BASE_PACKAGE = "/Game/Characters/ShipCrew/M_ShipCrewBase"


def _object_path(package: str) -> str:
    name = package.rsplit("/", 1)[-1]
    return f"{package}.{name}"


def _near(actual: float, expected: float, tol: float = 0.25) -> bool:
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
        raise RuntimeError(f"Unreal did not retain property '{name}'={value!r} on {obj} (got {actual!r})")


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


def _get_or_create_asset(unreal, package: str, asset_class, factory):
    folder, name = package.rsplit("/", 1)
    _ensure_directory(unreal, folder)
    obj_path = _object_path(package)
    if unreal.EditorAssetLibrary.does_asset_exist(obj_path):
        existing = unreal.EditorAssetLibrary.load_asset(obj_path)
        if existing and isinstance(existing, asset_class):
            return existing
        unreal.EditorAssetLibrary.delete_asset(obj_path)
    created = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, asset_class, factory)
    if not created or not isinstance(created, asset_class):
        raise RuntimeError(f"Could not create {asset_class} at {package}")
    return created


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


def _prepare_mirrored_obj(source_obj: Path, staged_dir: Path, mtl_source: Path) -> Path:
    staged_dir.mkdir(parents=True, exist_ok=True)
    if mtl_source.is_file():
        staged_mtl = staged_dir / mtl_source.name
        mtl_bytes = mtl_source.read_bytes()
        if not staged_mtl.exists() or staged_mtl.read_bytes() != mtl_bytes:
            staged_mtl.write_bytes(mtl_bytes)
    mirrored = prepare_ue_obj.mirror_obj(source_obj.read_bytes())
    staged_obj = staged_dir / source_obj.name
    if not staged_obj.exists() or staged_obj.read_bytes() != mirrored:
        staged_obj.write_bytes(mirrored)
    return staged_obj


# ---------------------------------------------------------------------------
# Step 1: 26 NPC & Faction UI Textures -> /Game/UI/NPCs/<Stem>
# ---------------------------------------------------------------------------
def import_npc_ui_textures(unreal, report: dict) -> None:
    if not NPC_UI_MANIFEST_PATH.is_file():
        raise FileNotFoundError(f"Missing NPC UI manifest: {NPC_UI_MANIFEST_PATH}")

    manifest = json.loads(NPC_UI_MANIFEST_PATH.read_text(encoding="utf-8"))
    entries = list(manifest.get("textures") or [])
    if len(entries) != EXPECTED_NPC_TEXTURE_COUNT:
        raise RuntimeError(
            f"Expected {EXPECTED_NPC_TEXTURE_COUNT} textures in {NPC_UI_MANIFEST_PATH}, found {len(entries)}"
        )

    compression = unreal.TextureCompressionSettings.TC_DEFAULT
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = (
        getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", None)
        or getattr(unreal.TextureMipGenSettings, "TMGS_NoMipmaps", None)
    )

    for entry in entries:
        stem = entry["stem"]
        package = f"/Game/UI/NPCs/{stem}"
        src = NPC_UI_DIR / entry["file"]
        try:
            tex = _import_file(unreal, src, package)
            if not isinstance(tex, unreal.Texture2D):
                raise RuntimeError(f"Expected Texture2D for {package}, got {type(tex)}")
            _set_prop(tex, "lod_group", lod_group)
            _set_prop(tex, "srgb", True)
            _set_prop(tex, "compression_settings", compression)
            _set_prop(tex, "compression_no_alpha", False)
            if mip_gen is not None:
                _set_prop(tex, "mip_gen_settings", mip_gen)
            _set_prop(tex, "never_stream", True)
            _save_asset(unreal, tex, package)
            report["assets"]["npc_ui_textures"].append({
                "name": stem,
                "package": package,
                "object_path": _object_path(package),
                "kind": entry.get("kind"),
                "faction": entry.get("faction"),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "lod_group": "TEXTUREGROUP_UI",
                "srgb": True,
                "compression": "TC_DEFAULT",
                "mip_gen": "TMGS_NoMipmaps",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "Step1_NpcUITextures",
                "name": stem,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[Step1] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step 2: 3 Quadruped Drone OBJ Meshes -> /Game/ShipArt/Drones/<Stem>
# ---------------------------------------------------------------------------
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


def _load_ship_material(unreal, mat_name: str, cache: dict[str, object]):
    if mat_name in cache:
        return cache[mat_name]
    obj_path = _object_path(f"/Game/ShipArt/Materials/{mat_name}")
    if unreal.EditorAssetLibrary.does_asset_exist(obj_path):
        asset = unreal.EditorAssetLibrary.load_asset(obj_path)
        if asset:
            cache[mat_name] = asset
            return asset
    return None


def import_quadruped_drones(unreal, staged_root: Path, report: dict) -> None:
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")

    mat_cache: dict[str, object] = {}
    original_obj_cvar = unreal.SystemLibrary.get_console_variable_int_value("Interchange.FeatureFlags.Import.OBJ")
    try:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.OBJ 0")

        for spec in DRONE_MESH_SPECS:
            name = spec["name"]
            package = spec["package"]
            src_obj = DRONES_SRC_DIR / spec["file"]
            try:
                import_obj = _prepare_mirrored_obj(src_obj, staged_root / "drones", DRONES_MTL_PATH)
                options = _static_mesh_import_options(unreal)
                mesh = _import_file(unreal, import_obj, package, options=options, factory=unreal.FbxFactory())
                if not isinstance(mesh, unreal.StaticMesh):
                    raise RuntimeError(f"Expected StaticMesh at {package}, got {type(mesh)}")

                bounds = mesh.get_bounding_box()
                actual_min = (float(bounds.min.x), float(bounds.min.y), float(bounds.min.z))
                actual_max = (float(bounds.max.x), float(bounds.max.y), float(bounds.max.z))
                if not _near(actual_min[2], spec["expected_min_z"], 0.5):
                    raise RuntimeError(
                        f"Drone {name} Z-foot contact mismatch: min.z={actual_min[2]} (expected ~0.0)"
                    )

                primary_mat = _load_ship_material(unreal, spec["primary_material"], mat_cache)
                if not primary_mat:
                    raise RuntimeError(
                        f"Missing primary PBR material /Game/ShipArt/Materials/{spec['primary_material']} for {name}"
                    )

                slots = mesh.get_editor_property("static_materials")
                assigned_slots: dict[str, str] = {}
                for idx, slot in enumerate(slots):
                    slot_name = str(slot.get_editor_property("material_slot_name"))
                    desired_mat_name = spec["slot_map"].get(slot_name, spec["primary_material"])
                    mat_asset = _load_ship_material(unreal, desired_mat_name, mat_cache) or primary_mat
                    resolved_name = desired_mat_name if mat_asset is not primary_mat or desired_mat_name == spec["primary_material"] else spec["primary_material"]
                    mesh.set_material(idx, mat_asset)
                    assigned_slots[slot_name] = f"/Game/ShipArt/Materials/{resolved_name}"

                mesh_editor.remove_collisions(mesh)
                if mesh_editor.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX) < 0:
                    raise RuntimeError(f"Failed adding box collision to {name}")
                body = mesh.get_editor_property("body_setup")
                if body:
                    _set_prop(
                        body,
                        "collision_trace_flag",
                        unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AND_COMPLEX,
                    )
                collision_count = mesh_editor.get_simple_collision_count(mesh)
                if collision_count != 1:
                    raise RuntimeError(f"Expected 1 simple box collision on {name}, got {collision_count}")

                _save_asset(unreal, mesh, package)
                report["assets"]["drone_meshes"].append({
                    "name": name,
                    "package": package,
                    "object_path": _object_path(package),
                    "source": src_obj.relative_to(PROJECT_ROOT).as_posix(),
                    "primary_material": f"/Game/ShipArt/Materials/{spec['primary_material']}",
                    "material_slots": assigned_slots,
                    "collision": "box",
                    "bounds_min_cm": [round(v, 2) for v in actual_min],
                    "bounds_max_cm": [round(v, 2) for v in actual_max],
                    "status": "ok",
                })
            except Exception as exc:
                report["errors"].append({
                    "step": "Step2_QuadrupedDrones",
                    "name": name,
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
# Step 3: 6 Faction Character Material Instances -> /Game/Characters/ShipCrew/
# ---------------------------------------------------------------------------
def _mat_expr(unreal, material, cls, x: int, y: int):
    expr = unreal.MaterialEditingLibrary.create_material_expression(material, cls, x, y)
    if not expr:
        raise RuntimeError(f"Failed creating material expression {cls} on {material}")
    return expr


def _mat_connect(unreal, src, output: str, dst, input_name: str) -> None:
    if not unreal.MaterialEditingLibrary.connect_material_expressions(src, output, dst, input_name):
        raise RuntimeError(f"Failed connecting {src}.{output} -> {dst}.{input_name}")


def _mat_prop(unreal, src, output: str, prop) -> None:
    if not unreal.MaterialEditingLibrary.connect_material_property(src, output, prop):
        raise RuntimeError(f"Failed connecting {src}.{output} -> {prop}")


def _build_crew_fallback_parent(unreal):
    mel = unreal.MaterialEditingLibrary
    mp = unreal.MaterialProperty
    mat = _get_or_create_asset(unreal, CREW_FALLBACK_BASE_PACKAGE, unreal.Material, unreal.MaterialFactoryNew())
    mel.delete_all_material_expressions(mat)

    p_color = _mat_expr(unreal, mat, unreal.MaterialExpressionVectorParameter, -450, -240)
    _set_prop(p_color, "parameter_name", "PrimaryColor", verify=False)
    _set_prop(p_color, "default_value", unreal.LinearColor(0.15, 0.18, 0.22, 1.0), verify=False)
    _mat_prop(unreal, p_color, "", mp.MP_BASE_COLOR)

    p_accent = _mat_expr(unreal, mat, unreal.MaterialExpressionVectorParameter, -650, 220)
    _set_prop(p_accent, "parameter_name", "AccentColor", verify=False)
    _set_prop(p_accent, "default_value", unreal.LinearColor(0.82, 0.86, 0.90, 1.0), verify=False)

    p_em_pow = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -650, 420)
    _set_prop(p_em_pow, "parameter_name", "EmissivePower", verify=False)
    _set_prop(p_em_pow, "default_value", 0.25)

    em_mul = _mat_expr(unreal, mat, unreal.MaterialExpressionMultiply, -300, 260)
    _mat_connect(unreal, p_accent, "", em_mul, "A")
    _mat_connect(unreal, p_em_pow, "", em_mul, "B")
    _mat_prop(unreal, em_mul, "", mp.MP_EMISSIVE_COLOR)

    p_metal = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -450, -40)
    _set_prop(p_metal, "parameter_name", "Metallic", verify=False)
    _set_prop(p_metal, "default_value", 0.25)
    _mat_prop(unreal, p_metal, "", mp.MP_METALLIC)

    p_rough = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -450, 90)
    _set_prop(p_rough, "parameter_name", "Roughness", verify=False)
    _set_prop(p_rough, "default_value", 0.58)
    _mat_prop(unreal, p_rough, "", mp.MP_ROUGHNESS)

    _try_set_prop(mat, "used_with_instanced_static_meshes", True)
    _try_set_prop(mat, "used_with_static_lighting", True)
    _try_set_prop(mat, "used_with_skeletal_mesh", True)

    if hasattr(mel, "layout_material_expressions"):
        mel.layout_material_expressions(mat)
    mel.recompile_material(mat)
    _save_asset(unreal, mat, CREW_FALLBACK_BASE_PACKAGE)
    return mat


def _match_crew_parameters(vec_names: list[str], scalar_names: list[str]) -> tuple[list[str], list[str], dict[str, str]]:
    primary_vecs: list[str] = []
    accent_vecs: list[str] = []
    for raw in vec_names:
        low = raw.lower()
        if any(tok in low for tok in ("accent", "logo", "emissive", "trim", "highlight", "visor")):
            accent_vecs.append(raw)
        elif any(tok in low for tok in ("paint", "tint", "base", "primary", "color", "body")):
            primary_vecs.append(raw)
    scalar_map: dict[str, str] = {}
    for raw in scalar_names:
        low = raw.lower()
        if "metallic" in low and "metallic" not in scalar_map:
            scalar_map["metallic"] = raw
        elif "roughness" in low and "roughness" not in scalar_map:
            scalar_map["roughness"] = raw
        elif "emissive" in low and "emissive_power" not in scalar_map:
            scalar_map["emissive_power"] = raw
    return primary_vecs, accent_vecs, scalar_map


def build_faction_material_instances(unreal, report: dict) -> None:
    mel = unreal.MaterialEditingLibrary
    parent = None
    parent_package = MANNEQUIN_PARENT_PACKAGE
    primary_vecs: list[str] = []
    accent_vecs: list[str] = []
    scalar_map: dict[str, str] = {}

    if unreal.EditorAssetLibrary.does_asset_exist(_object_path(MANNEQUIN_PARENT_PACKAGE)):
        candidate = unreal.EditorAssetLibrary.load_asset(_object_path(MANNEQUIN_PARENT_PACKAGE))
        if candidate:
            vec_names = [str(n) for n in mel.get_vector_parameter_names(candidate)]
            scalar_names = [str(n) for n in mel.get_scalar_parameter_names(candidate)]
            p_vecs, a_vecs, s_map = _match_crew_parameters(vec_names, scalar_names)
            if p_vecs or a_vecs:
                parent = candidate
                primary_vecs, accent_vecs, scalar_map = p_vecs, a_vecs, s_map

    if parent is None:
        unreal.log_warning(
            f"[Step3] {MANNEQUIN_PARENT_PACKAGE} unavailable or exposed no tint vector parameters; "
            f"falling back to {CREW_FALLBACK_BASE_PACKAGE}"
        )
        parent = _build_crew_fallback_parent(unreal)
        parent_package = CREW_FALLBACK_BASE_PACKAGE
        primary_vecs = ["PrimaryColor"]
        accent_vecs = ["AccentColor"]
        scalar_map = {
            "metallic": "Metallic",
            "roughness": "Roughness",
            "emissive_power": "EmissivePower",
        }

    for spec in FACTION_MATERIAL_SPECS:
        name = spec["name"]
        package = spec["package"]
        try:
            mi = _get_or_create_asset(
                unreal, package, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew()
            )
            mel.set_material_instance_parent(mi, parent)
            applied: dict[str, object] = {}

            p_col = unreal.LinearColor(*spec["primary"])
            a_col = unreal.LinearColor(*spec["accent"])
            for pname in primary_vecs:
                if mel.set_material_instance_vector_parameter_value(mi, pname, p_col):
                    applied[pname] = list(spec["primary"])
            for pname in accent_vecs:
                if mel.set_material_instance_vector_parameter_value(mi, pname, a_col):
                    applied[pname] = list(spec["accent"])
            for key, pname in scalar_map.items():
                val = float(spec[key])
                if mel.set_material_instance_scalar_parameter_value(mi, pname, val):
                    applied[pname] = val

            mel.update_material_instance(mi)
            _save_asset(unreal, mi, package)
            report["assets"]["faction_material_instances"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "faction": spec["faction"],
                "parent": parent_package,
                "applied_parameters": applied,
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "Step3_FactionMaterials",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[Step3] Failed {package}: {exc}")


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
    report_path = project_dir / "Saved" / "Logs" / "helios_npc_import_report.json"
    staged_root = project_dir / "Saved" / "HeliosNpcImport"

    report: dict = {
        "schema": 1,
        "importer": "import_helios_npcs",
        "project_dir": str(project_dir),
        "status": "running",
        "summary": {},
        "assets": {
            "npc_ui_textures": [],
            "drone_meshes": [],
            "faction_material_instances": [],
        },
        "errors": [],
    }

    try:
        import_npc_ui_textures(unreal, report)
        import_quadruped_drones(unreal, staged_root, report)
        build_faction_material_instances(unreal, report)
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_helios_npcs",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[HeliosNpcImport] Fatal error: {exc}")
    finally:
        counts = {k: len(v) for k, v in report["assets"].items()}
        counts["total_imported"] = sum(counts.values())
        counts["error_count"] = len(report["errors"])
        report["summary"] = counts
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"[HeliosNpcImport] {report['status']} | summary={json.dumps(counts)} | report={report_path}"
        )

    return report


def main() -> int:
    report = run()
    return 0 if report.get("status") == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())

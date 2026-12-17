"""Unified, idempotent UE 5.8 Editor Python production asset importer for Proxima.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python).
Imports and builds:
  Step A: 6 PBR texture sets (24 textures)    -> /Game/ShipArt/Materials/Textures/
  Step B: 15 PBR + emissive UMaterials        -> /Game/ShipArt/Materials/
  Step C: 30 ship-kit + 2 door + 3 gameplay prop + 9 verticality OBJ meshes +
          33 Blender FBX environment-study modules ->
            /Game/ShipLayouts/Geometry/       (17 structural tiles + 2 door meshes)
            /Game/ShipArt/Props/              (13 kit props + 2 gameplay props)
            /Game/ShipArt/Weapons/            (SM_PressureRivetCarbine)
            /Game/ShipArt/Verticality/        (9 multi-story traversal & large-span meshes)
            /Game/ShipArt/Styles/{Clean,Industrial,Organic}/ (33 Blender FBX modules)
  Step D: 3 crew UMaterialInstanceConstants   -> /Game/Characters/ShipCrew/
  Step E: 11 RGBA UI icons                    -> /Game/UI/Icons/
  Step F: 12 WAV SoundWaves                   -> /Game/Audio/
  Step G: 34 Helios Arc frontend UI textures  -> /Game/UI/Frontend/
  Step H: 15 Helios Arc UI art textures       -> /Game/UI/HeliosArc/

Writes a JSON report to Saved/Logs/asset_import_report.json and exits non-zero
if any required asset fails.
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

MATERIALS_DIR = PROJECT_ROOT / "content" / "ship-art" / "materials"
KIT_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "kit"
DOORS_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "doors"
PROPS_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "props"
VERTICALITY_SRC_DIR = PROJECT_ROOT / "content" / "ship-art" / "verticality"
ENV_STUDIES_DIR = PROJECT_ROOT / "content" / "ship-art" / "environment-studies"
UE_OBJ_DIR = PROJECT_ROOT / "content" / "ship-art" / "ue-obj"
ICON_MANIFEST_PATH = PROJECT_ROOT / "content" / "game" / "icons" / "icon-manifest.json"
AUDIO_DIR = PROJECT_ROOT / "content" / "game" / "audio"
AUDIO_MANIFEST_PATH = AUDIO_DIR / "manifest.json"
HELIOS_ARC_UI_ART_DIR = PROJECT_ROOT / "content" / "game" / "ui"

HELIOS_UI_ART_NAMES = (
    "T_UI_HeliosArc_HeroBanner",
    "T_UI_HeliosArc_CutawayMap",
    "T_UI_HeliosArc_Emblem",
    "T_UI_Sector_ship_maintenance_bay",
    "T_UI_Sector_ship_transit_concourse",
    "T_UI_Sector_ship_reclamation_plant",
    "T_UI_Sector_ship_hydroponics_ring",
    "T_UI_Sector_ship_cargo_spine",
    "T_UI_Sector_ship_hab_terrace",
    "T_UI_Sector_ship_medbay_quarantine",
    "T_UI_Sector_ship_agronomy_vault",
    "T_UI_Sector_ship_reactor_annulus",
    "T_UI_Sector_ship_security_citadel",
    "T_UI_Sector_ship_cryo_vaults",
    "T_UI_Sector_ship_command_deck",
)
HELIOS_UI_DIR = PROJECT_ROOT / "content" / "game" / "ui" / "helios-arc"

HELIOS_UI_TEXTURE_NAMES = (
    "T_UI_HeliosArc_HeroBanner",
    "T_UI_HeliosArc_ShipSchematic",
    "T_UI_HeliosArc_Emblem",
    "T_UI_Preview_ship_maintenance_bay",
    "T_UI_Preview_ship_transit_concourse",
    "T_UI_Preview_ship_reclamation_plant",
    "T_UI_Preview_ship_hydroponics_ring",
    "T_UI_Preview_ship_cargo_spine",
    "T_UI_Preview_ship_hab_terrace",
    "T_UI_Preview_ship_medbay_quarantine",
    "T_UI_Preview_ship_agronomy_vault",
    "T_UI_Preview_ship_reactor_annulus",
    "T_UI_Preview_ship_security_citadel",
    "T_UI_Preview_ship_cryo_vaults",
    "T_UI_Preview_ship_command_deck",
    "T_UI_Icon_Lock",
    "T_UI_Icon_Check",
    "T_UI_Icon_Nav_Raid",
    "T_UI_Icon_Nav_Loadout",
    "T_UI_Icon_Nav_Stash",
    "T_UI_Icon_Nav_Vendor",
    "T_UI_Icon_Nav_Contracts",
    "T_UI_Icon_Sector_Leaf",
    "T_UI_Icon_Sector_Wrench",
    "T_UI_Icon_Sector_Transit",
    "T_UI_Icon_Sector_Recycle",
    "T_UI_Icon_Sector_Vault",
    "T_UI_Icon_Sector_Hab",
    "T_UI_Icon_Sector_Med",
    "T_UI_Icon_Sector_Cargo",
    "T_UI_Icon_Sector_Shield",
    "T_UI_Icon_Sector_Command",
    "T_UI_Icon_Sector_Reactor",
    "T_UI_Icon_Sector_Cryo",
)

PBR_FAMILIES = ("Deck", "Hull", "Metal", "Reclamation", "Safety", "Transit")
PBR_CHANNELS = (
    ("BaseColor", True, "TC_DEFAULT"),
    ("Normal", False, "TC_NORMALMAP"),
    ("Roughness", False, "TC_MASKS"),
    ("MetallicRoughness", False, "TC_MASKS"),
)

STRUCTURAL_PREFIXES = ("SM_Deck_", "SM_Overhead_", "SM_Bulkhead_", "SM_Cover_")

# PBR material specifications in /Game/ShipArt/Materials/
MATERIAL_SPECS = [
    {"name": "M_ShipDeck", "family": "Deck", "tint": (1.0, 1.0, 1.0), "uv_tiling": 4.0, "roughness_scale": 0.90},
    {"name": "M_ShipHull", "family": "Hull", "tint": (1.0, 1.0, 1.0), "uv_tiling": 3.5, "roughness_scale": 0.88},
    {"name": "M_ShipMetal", "family": "Metal", "tint": (1.0, 1.0, 1.0), "uv_tiling": 4.0, "roughness_scale": 0.92},
    {"name": "M_ShipReclamation", "family": "Reclamation", "tint": (1.0, 1.0, 1.0), "uv_tiling": 3.5, "roughness_scale": 0.88},
    {"name": "M_ShipSafety", "family": "Safety", "tint": (1.0, 1.0, 1.0), "uv_tiling": 3.0, "roughness_scale": 0.84},
    {"name": "M_ShipTransit", "family": "Transit", "tint": (1.0, 1.0, 1.0), "uv_tiling": 3.5, "roughness_scale": 0.86},
    {
        "name": "M_ShipDoorLeaf",
        "family": "Hull",
        "tint": (0.85, 0.92, 0.95),
        "metallic_override": 0.35,
        "roughness_scale": 0.85,
    },
    {
        "name": "M_ShipDoorFrame",
        "family": "Hull",
        "tint": (0.62, 0.67, 0.69),
        "metallic_override": 0.45,
        "roughness_scale": 0.95,
    },
    {
        "name": "M_ShipLootCrate",
        "family": "Hull",
        "tint": (0.76, 0.84, 0.78),
        "metallic_override": 0.25,
        "roughness_scale": 0.90,
    },
    {
        "name": "M_ShipWeapon",
        "family": "Metal",
        "tint": (0.34, 0.37, 0.40),
        "metallic_override": 0.85,
        "roughness_scale": 0.85,
    },
    {
        "name": "M_ShipLuminaire",
        "family": None,
        "base_color": (0.94, 0.96, 0.90),
        "roughness": 0.20,
        "metallic": 0.0,
        "emissive": (6.5, 7.2, 6.2),
    },
    {
        "name": "M_ExtractionBeacon",
        "family": None,
        "base_color": (0.08, 0.90, 0.76),
        "roughness": 0.18,
        "metallic": 0.0,
        "emissive": (0.6, 8.5, 7.0),
    },
    {
        "name": "M_ShipClean",
        "family": "Metal",
        "tint": (2.35, 2.40, 2.45),
        "metallic_override": 0.18,
        "uv_tiling": 3.5,
        "roughness_scale": 0.92,
    },
    {
        "name": "M_ShipOrganic",
        "family": "Reclamation",
        "tint": (0.92, 1.08, 1.18),
        "metallic_override": 0.22,
        "uv_tiling": 3.5,
        "roughness_scale": 0.85,
    },
    {
        "name": "M_ShipGantry",
        "family": "Metal",
        "tint": (0.36, 0.39, 0.42),
        "metallic_override": 0.82,
        "uv_tiling": 4.0,
        "roughness_scale": 0.95,
    },
]

KIT_SLOT_TO_MATERIAL = {
    "Deck": "M_ShipDeck",
    "DeckPanel": "M_ShipDeck",
    "Grip": "M_ShipDeck",
    "Seal": "M_ShipDeck",
    "Hull": "M_ShipHull",
    "Panel": "M_ShipHull",
    "Frame": "M_ShipHull",
    "Metal": "M_ShipMetal",
    "Fastener": "M_ShipMetal",
    "Safety": "M_ShipSafety",
    "Marking": "M_ShipSafety",
    "Transit": "M_ShipTransit",
    "Reclamation": "M_ShipReclamation",
    "Diffuser": "M_ShipLuminaire",
    "Screen": "M_ExtractionBeacon",
}

DOOR_LEAF_SLOT_TO_MATERIAL = {
    "PaintedMetal": "M_ShipDoorLeaf",
    "Panel": "M_ShipDoorLeaf",
    "Reinforcement": "M_ShipMetal",
    "Handle": "M_ShipSafety",
    "Seal": "M_ShipDeck",
}

DOOR_FRAME_SLOT_TO_MATERIAL = {
    "Frame": "M_ShipDoorFrame",
    "Reinforcement": "M_ShipMetal",
}

GAMEPLAY_PROP_SLOT_TO_MATERIAL = {
    "CrateBody": "M_ShipLootCrate",
    "CrateMetal": "M_ShipMetal",
    "CrateSafety": "M_ShipSafety",
    "CrateSeal": "M_ShipDeck",
    "WeaponReceiver": "M_ShipWeapon",
    "WeaponMetal": "M_ShipMetal",
    "WeaponCanister": "M_ShipSafety",
    "WeaponAccent": "M_ExtractionBeacon",
    "TerminalHull": "M_ShipHull",
    "TerminalMetal": "M_ShipMetal",
    "TerminalSafety": "M_ShipSafety",
    "TerminalBeacon": "M_ExtractionBeacon",
}

VERTICALITY_SLOT_TO_MATERIAL = {
    "GantrySteel": "M_ShipGantry",
    "StructMetal": "M_ShipMetal",
    "DeckPlate": "M_ShipDeck",
    "BulkheadHull": "M_ShipHull",
    "SafetyTrim": "M_ShipSafety",
}

VERTICALITY_MESH_SPECS = [
    ("SM_ShipRamp_900x300x450", "M_ShipGantry", "complex", ((0.0, -150.0, 0.0), (900.0, 150.0, 560.0))),
    ("SM_ShipGantry_600x300", "M_ShipGantry", "complex", ((-300.0, -150.0, -30.0), (300.0, 150.0, 110.0))),
    ("SM_ShipGantryOpen_600x300", "M_ShipGantry", "box", ((-300.0, -150.0, -30.0), (300.0, 150.0, 0.0))),
    ("SM_ShipScaffolding_300x300x450", "M_ShipGantry", "complex", ((-150.0, -150.0, 0.0), (150.0, 150.0, 450.0))),
    ("SM_ShipVentConduit_600x180x160", "M_ShipGantry", "complex", ((-300.0, -90.0, 0.0), (300.0, 90.0, 160.0))),
    ("SM_ShipColumn_100x100x450", "M_ShipMetal", "box", ((-50.0, -50.0, 0.0), (50.0, 50.0, 450.0))),
    ("SM_ShipDeckSpan_1200x1200", "M_ShipDeck", "box", ((-600.0, -600.0, -50.0), (600.0, 600.0, 0.0))),
    ("SM_ShipBulkheadSpan_1200x60x450", "M_ShipHull", "box", ((-600.0, -30.0, 0.0), (600.0, 30.0, 450.0))),
    ("SM_ShipDoorwayWall_1200x60x450", "M_ShipHull", "complex", ((-600.0, -30.0, 0.0), (600.0, 30.0, 450.0))),
]

STYLE_STUDY_SPECS = (
    (
        "clean",
        "Clean",
        "M_ShipClean",
        {
            "enamel": "M_ShipClean",
            "metal": "M_ShipMetal",
            "seal": "M_ShipDeck",
            "accent": "M_ShipTransit",
            "diffuser": "M_ShipLuminaire",
        },
        {"SM_Clean_DoorFrame"},
    ),
    (
        "industrial",
        "Industrial",
        "M_ShipHull",
        {
            "enamel": "M_ShipHull",
            "metal": "M_ShipMetal",
            "seal": "M_ShipGantry",
            "accent": "M_ShipSafety",
            "diffuser": "M_ShipLuminaire",
        },
        set(),
    ),
    (
        "organic",
        "Organic",
        "M_ShipOrganic",
        {
            "enamel": "M_ShipOrganic",
            "metal": "M_ShipMetal",
            "seal": "M_ShipDeck",
            "accent": "M_ShipReclamation",
            "foliage": "M_ShipReclamation",
            "diffuser": "M_ShipLuminaire",
        },
        set(),
    ),
)

CREW_MATERIAL_SPECS = [
    {
        "name": "MI_Crew_Player",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Player",
        "primary": (0.09, 0.13, 0.19, 1.0),
        "accent": (0.08, 0.78, 0.92, 1.0),
        "metallic": 0.35,
        "roughness": 0.48,
        "emissive_power": 1.8,
    },
    {
        "name": "MI_Crew_SecurityGuard",
        "package": "/Game/Characters/ShipCrew/MI_Crew_SecurityGuard",
        "primary": (0.07, 0.08, 0.09, 1.0),
        "accent": (0.92, 0.56, 0.08, 1.0),
        "metallic": 0.25,
        "roughness": 0.62,
        "emissive_power": 1.5,
    },
    {
        "name": "MI_Crew_Civilian",
        "package": "/Game/Characters/ShipCrew/MI_Crew_Civilian",
        "primary": (0.68, 0.28, 0.08, 1.0),
        "accent": (0.42, 0.48, 0.52, 1.0),
        "metallic": 0.10,
        "roughness": 0.72,
        "emissive_power": 0.4,
    },
]

MANNEQUIN_PARENT_PACKAGE = "/Game/Characters/Mannequins/Materials/M_Mannequin"
CREW_FALLBACK_BASE_PACKAGE = "/Game/Characters/ShipCrew/M_ShipCrewBase"

EXPECTED_DOOR_BOUNDS = {
    "SM_RaidDoor_300x400": ((-4.0, 0.0, 0.0), (4.0, 296.0, 396.0)),
    "SM_RaidDoorFrame_300x400": ((-12.0, -16.0, 0.0), (12.0, 316.0, 416.0)),
}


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
    """Create a handedness-compensated OBJ copy under project Saved/ for legacy UE import."""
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


def _resolve_ue_obj_source(group: str, source_obj: Path, mtl_source: Path, staged_root: Path) -> Path:
    prebaked = UE_OBJ_DIR / group / source_obj.name
    prebaked_mtl = UE_OBJ_DIR / group / mtl_source.name
    if prebaked.is_file() and prebaked_mtl.is_file():
        return prebaked
    return _prepare_mirrored_obj(source_obj, staged_root / group, mtl_source)


def icon_asset_name(entry: dict) -> str:
    proposed = entry.get("proposed_unreal_package") or ""
    if proposed and "/" in proposed:
        candidate = proposed.rsplit("/", 1)[-1]
        if candidate.startswith("T_Icon_") and all(ch.isalnum() or ch == "_" for ch in candidate):
            return candidate
    icon_key = entry["icon_key"]
    token = icon_key.removeprefix("icon.shipboard.").removesuffix(".v1")
    pascal = "".join(part.capitalize() for part in token.replace(".", "_").split("_") if part)
    return f"T_Icon_{pascal}"


def collect_mesh_plan(staged_root: Path) -> list[dict]:
    """Build deterministic list of all 77 mesh imports (44 OBJ + 33 Blender FBX) and /Game/... paths."""
    plan: list[dict] = []
    kit_mtl = KIT_SRC_DIR / "ShipKit.mtl"
    door_mtl = DOORS_SRC_DIR / "ShipDoor.mtl"
    props_mtl = PROPS_SRC_DIR / "ShipProps.mtl"
    verticality_mtl = VERTICALITY_SRC_DIR / "VerticalityKit.mtl"

    for obj_path in sorted(KIT_SRC_DIR.glob("*.obj")):
        name = obj_path.stem
        is_structural = name.startswith(STRUCTURAL_PREFIXES)
        if is_structural:
            category = "structural_meshes"
            package = f"/Game/ShipLayouts/Geometry/{name}"
            default_mat = (
                "M_ShipDeck" if name.startswith(("SM_Deck_", "SM_Overhead_"))
                else "M_ShipHull" if name.startswith("SM_Bulkhead_")
                else "M_ShipMetal"
            )
        else:
            category = "kit_props"
            package = f"/Game/ShipArt/Props/{name}"
            default_mat = "M_ShipMetal"
        plan.append({
            "category": category,
            "name": name,
            "package": package,
            "source_obj": obj_path,
            "import_obj": _resolve_ue_obj_source("kit", obj_path, kit_mtl, staged_root),
            "slot_map": KIT_SLOT_TO_MATERIAL,
            "default_material": default_mat,
            "collision": "box",
        })

    door_specs = [
        ("SM_ShipDoor_Leaf.obj", "SM_RaidDoor_300x400", DOOR_LEAF_SLOT_TO_MATERIAL, "M_ShipDoorLeaf", "box"),
        ("SM_ShipDoor_Frame.obj", "SM_RaidDoorFrame_300x400", DOOR_FRAME_SLOT_TO_MATERIAL, "M_ShipDoorFrame", "complex"),
    ]
    for filename, target_name, slot_map, default_mat, collision in door_specs:
        src = DOORS_SRC_DIR / filename
        plan.append({
            "category": "door_meshes",
            "name": target_name,
            "package": f"/Game/ShipLayouts/Geometry/{target_name}",
            "source_obj": src,
            "import_obj": _resolve_ue_obj_source("doors", src, door_mtl, staged_root),
            "slot_map": slot_map,
            "default_material": default_mat,
            "collision": collision,
            "expected_bounds": EXPECTED_DOOR_BOUNDS.get(target_name),
        })

    gameplay_specs = [
        ("gameplay_props", "SM_ShipLootCrate.obj", "/Game/ShipArt/Props/SM_ShipLootCrate", "M_ShipLootCrate", "box"),
        ("gameplay_props", "SM_ExtractionTerminal.obj", "/Game/ShipArt/Props/SM_ExtractionTerminal", "M_ShipHull", "box"),
        ("weapons", "SM_PressureRivetCarbine.obj", "/Game/ShipArt/Weapons/SM_PressureRivetCarbine", "M_ShipWeapon", "none"),
    ]
    for category, filename, package, default_mat, collision in gameplay_specs:
        src = PROPS_SRC_DIR / filename
        plan.append({
            "category": category,
            "name": package.rsplit("/", 1)[-1],
            "package": package,
            "source_obj": src,
            "import_obj": _prepare_mirrored_obj(src, staged_root / "props", props_mtl),
            "slot_map": GAMEPLAY_PROP_SLOT_TO_MATERIAL,
            "default_material": default_mat,
            "collision": collision,
        })

    for name, default_mat, collision, expected_bounds in VERTICALITY_MESH_SPECS:
        src = VERTICALITY_SRC_DIR / f"{name}.obj"
        plan.append({
            "category": "verticality_meshes",
            "name": name,
            "package": f"/Game/ShipArt/Verticality/{name}",
            "source_obj": src,
            "import_obj": _prepare_mirrored_obj(src, staged_root / "verticality", verticality_mtl),
            "slot_map": VERTICALITY_SLOT_TO_MATERIAL,
            "default_material": default_mat,
            "collision": collision,
            "expected_bounds": expected_bounds,
        })

    for style_dir, style_folder, style_default_mat, slot_map, complex_names in STYLE_STUDY_SPECS:
        folder_path = ENV_STUDIES_DIR / style_dir
        for fbx_path in sorted(folder_path.glob("*.fbx")):
            name = fbx_path.stem
            is_light = "Light" in name
            plan.append({
                "category": "style_meshes",
                "style": style_dir,
                "name": name,
                "package": f"/Game/ShipArt/Styles/{style_folder}/{name}",
                "source_obj": fbx_path,
                "import_obj": fbx_path,
                "slot_map": slot_map,
                "default_material": "M_ShipLuminaire" if is_light else style_default_mat,
                "collision": "complex" if name in complex_names else "box",
            })

    return plan


# ---------------------------------------------------------------------------
# Step A: PBR Textures
# ---------------------------------------------------------------------------
def import_pbr_textures(unreal, report: dict) -> dict[str, object]:
    textures: dict[str, object] = {}
    for family in PBR_FAMILIES:
        for channel, is_srgb, comp_name in PBR_CHANNELS:
            name = f"T_Kit_{family}_{channel}"
            package = f"/Game/ShipArt/Materials/Textures/{name}"
            src = MATERIALS_DIR / f"{name}.png"
            try:
                tex = _import_file(unreal, src, package)
                if not isinstance(tex, unreal.Texture2D):
                    raise RuntimeError(f"Expected Texture2D for {package}, got {type(tex)}")
                comp_enum = getattr(unreal.TextureCompressionSettings, comp_name)
                _set_prop(tex, "compression_settings", comp_enum)
                _set_prop(tex, "srgb", is_srgb)
                if channel == "Normal":
                    _set_prop(tex, "flip_green_channel", False)
                _save_asset(unreal, tex, package)
                textures[name] = tex
                report["assets"]["pbr_textures"].append({
                    "name": name,
                    "package": package,
                    "object_path": _object_path(package),
                    "source": src.relative_to(PROJECT_ROOT).as_posix(),
                    "channel": channel,
                    "srgb": is_srgb,
                    "compression": comp_name,
                    "status": "ok",
                })
            except Exception as exc:
                report["errors"].append({
                    "step": "StepA_PBRTextures",
                    "name": name,
                    "package": package,
                    "error": str(exc),
                })
                unreal.log_error(f"[StepA] Failed {package}: {exc}")
    return textures


# ---------------------------------------------------------------------------
# Step B: PBR & Emissive UMaterial Assets
# ---------------------------------------------------------------------------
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


def build_pbr_materials(unreal, textures: dict[str, object], report: dict) -> dict[str, object]:
    materials: dict[str, object] = {}
    mp = unreal.MaterialProperty
    mel = unreal.MaterialEditingLibrary

    for spec in MATERIAL_SPECS:
        name = spec["name"]
        package = f"/Game/ShipArt/Materials/{name}"
        try:
            mat = _get_or_create_asset(unreal, package, unreal.Material, unreal.MaterialFactoryNew())
            mel.delete_all_material_expressions(mat)
            family = spec.get("family")

            if family:
                uv_tiling = float(spec.get("uv_tiling", 1.0))
                uv = _mat_expr(unreal, mat, unreal.MaterialExpressionTextureCoordinate, -950, -50)
                _set_prop(uv, "coordinate_index", 0)
                _set_prop(uv, "u_tiling", uv_tiling)
                _set_prop(uv, "v_tiling", uv_tiling)

                # BaseColor (sRGB) with optional tint multiply
                bc_sample = _mat_expr(unreal, mat, unreal.MaterialExpressionTextureSample, -620, -320)
                _set_prop(bc_sample, "texture", textures[f"T_Kit_{family}_BaseColor"])
                _set_prop(bc_sample, "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                _mat_connect(unreal, uv, "", bc_sample, "UVs")

                tint = spec.get("tint", (1.0, 1.0, 1.0))
                if tint != (1.0, 1.0, 1.0):
                    tint_node = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant3Vector, -620, -520)
                    _set_prop(tint_node, "constant", unreal.LinearColor(tint[0], tint[1], tint[2], 1.0), verify=False)
                    mul = _mat_expr(unreal, mat, unreal.MaterialExpressionMultiply, -280, -320)
                    _mat_connect(unreal, bc_sample, "RGB", mul, "A")
                    _mat_connect(unreal, tint_node, "", mul, "B")
                    _mat_prop(unreal, mul, "", mp.MP_BASE_COLOR)
                else:
                    _mat_prop(unreal, bc_sample, "RGB", mp.MP_BASE_COLOR)

                # Normal (TC_Normalmap)
                n_sample = _mat_expr(unreal, mat, unreal.MaterialExpressionTextureSample, -620, 220)
                _set_prop(n_sample, "texture", textures[f"T_Kit_{family}_Normal"])
                _set_prop(n_sample, "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
                _mat_connect(unreal, uv, "", n_sample, "UVs")
                _mat_prop(unreal, n_sample, "RGB", mp.MP_NORMAL)

                # Roughness (linear mask, R channel) with optional scalar scale
                r_sample = _mat_expr(unreal, mat, unreal.MaterialExpressionTextureSample, -620, -40)
                _set_prop(r_sample, "texture", textures[f"T_Kit_{family}_Roughness"])
                _set_prop(r_sample, "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
                _mat_connect(unreal, uv, "", r_sample, "UVs")

                r_scale = spec.get("roughness_scale")
                if r_scale is not None:
                    scale_const = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant, -440, 60)
                    _set_prop(scale_const, "r", float(r_scale))
                    r_mul = _mat_expr(unreal, mat, unreal.MaterialExpressionMultiply, -250, -40)
                    _mat_connect(unreal, r_sample, "R", r_mul, "A")
                    _mat_connect(unreal, scale_const, "", r_mul, "B")
                    _mat_prop(unreal, r_mul, "", mp.MP_ROUGHNESS)
                else:
                    _mat_prop(unreal, r_sample, "R", mp.MP_ROUGHNESS)

                # Metallic: either explicit constant override or B channel of linear MetallicRoughness map
                if "metallic_override" in spec:
                    m_const = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant, -320, 120)
                    _set_prop(m_const, "r", float(spec["metallic_override"]))
                    _mat_prop(unreal, m_const, "", mp.MP_METALLIC)
                else:
                    mr_sample = _mat_expr(unreal, mat, unreal.MaterialExpressionTextureSample, -620, 480)
                    _set_prop(mr_sample, "texture", textures[f"T_Kit_{family}_MetallicRoughness"])
                    _set_prop(mr_sample, "sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
                    _mat_connect(unreal, uv, "", mr_sample, "UVs")
                    _mat_prop(unreal, mr_sample, "B", mp.MP_METALLIC)
            else:
                # Procedural emissive / solid PBR hard-sci-fi material (Luminaires & Extraction Beacons)
                bc = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant3Vector, -420, -240)
                bc_rgb = spec["base_color"]
                _set_prop(bc, "constant", unreal.LinearColor(bc_rgb[0], bc_rgb[1], bc_rgb[2], 1.0), verify=False)
                _mat_prop(unreal, bc, "", mp.MP_BASE_COLOR)

                rough = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant, -420, -40)
                _set_prop(rough, "r", float(spec["roughness"]))
                _mat_prop(unreal, rough, "", mp.MP_ROUGHNESS)

                metal = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant, -420, 100)
                _set_prop(metal, "r", float(spec["metallic"]))
                _mat_prop(unreal, metal, "", mp.MP_METALLIC)

                if "emissive" in spec:
                    em = _mat_expr(unreal, mat, unreal.MaterialExpressionConstant3Vector, -420, 260)
                    em_rgb = spec["emissive"]
                    _set_prop(em, "constant", unreal.LinearColor(em_rgb[0], em_rgb[1], em_rgb[2], 1.0), verify=False)
                    _mat_prop(unreal, em, "", mp.MP_EMISSIVE_COLOR)

            _try_set_prop(mat, "used_with_instanced_static_meshes", True)
            _try_set_prop(mat, "used_with_static_lighting", True)

            if hasattr(mel, "layout_material_expressions"):
                mel.layout_material_expressions(mat)
            mel.recompile_material(mat)
            _save_asset(unreal, mat, package)

            materials[name] = mat
            report["assets"]["materials"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "family": family or "emissive_pbr",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepB_Materials",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepB] Failed {package}: {exc}")

    return materials


# ---------------------------------------------------------------------------
# Step C: Ship-Kit, Doors, and Gameplay Prop Static Meshes
# ---------------------------------------------------------------------------
def _static_mesh_import_options(unreal, auto_collision: bool):
    options = unreal.FbxImportUI()
    _set_prop(options, "automated_import_should_detect_type", False)
    _set_prop(options, "mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    _set_prop(options, "import_mesh", True)
    _set_prop(options, "import_as_skeletal", False)
    _set_prop(options, "import_materials", False)
    _set_prop(options, "import_textures", False)
    data = options.get_editor_property("static_mesh_import_data")
    _set_prop(data, "combine_meshes", True)
    _set_prop(data, "auto_generate_collision", auto_collision)
    _set_prop(data, "generate_lightmap_u_vs", True)
    _set_prop(data, "import_uniform_scale", 1.0)
    _set_prop(data, "normal_import_method", unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS)
    return options


def _try_get_cvar_int(unreal, name: str):
    try:
        return unreal.SystemLibrary.get_console_variable_int_value(name)
    except Exception:
        return None


def import_all_meshes(unreal, materials: dict[str, object], staged_root: Path, report: dict) -> None:
    unreal.load_module("StaticMeshEditor")
    mesh_editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh_editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")

    plan = collect_mesh_plan(staged_root)
    original_obj_cvar = unreal.SystemLibrary.get_console_variable_int_value("Interchange.FeatureFlags.Import.OBJ")
    original_fbx_cvar = _try_get_cvar_int(unreal, "Interchange.FeatureFlags.Import.FBX")
    try:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.OBJ 0")
        if original_fbx_cvar not in (None, 0):
            unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.FBX 0")

        for item in plan:
            name = item["name"]
            package = item["package"]
            category = item["category"]
            try:
                options = _static_mesh_import_options(unreal, auto_collision=False)
                mesh = _import_file(unreal, item["import_obj"], package, options=options, factory=unreal.FbxFactory())
                if not isinstance(mesh, unreal.StaticMesh):
                    raise RuntimeError(f"Expected StaticMesh at {package}, got {type(mesh)}")

                # Validate hinge pivot / exact bounds when specified (e.g. door leaf, frame & verticality kit)
                expected_bounds = item.get("expected_bounds")
                bounds = mesh.get_bounding_box()
                actual_min = (float(bounds.min.x), float(bounds.min.y), float(bounds.min.z))
                actual_max = (float(bounds.max.x), float(bounds.max.y), float(bounds.max.z))
                if expected_bounds is not None:
                    exp_min, exp_max = expected_bounds
                    if not (all(_near(a, b, 0.25) for a, b in zip(actual_min, exp_min))
                            and all(_near(a, b, 0.25) for a, b in zip(actual_max, exp_max))):
                        raise RuntimeError(
                            f"Bounds/pivot mismatch for {name}: got {actual_min}..{actual_max}, "
                            f"expected {exp_min}..{exp_max}"
                        )

                # Assign PBR material to every slot (exact match or case-insensitive fallback)
                slots = mesh.get_editor_property("static_materials")
                assigned_slots = {}
                for idx, slot in enumerate(slots):
                    slot_name = str(slot.get_editor_property("material_slot_name"))
                    mat_name = (
                        item["slot_map"].get(slot_name)
                        or item["slot_map"].get(slot_name.lower())
                        or item["default_material"]
                    )
                    mat_asset = materials.get(mat_name)
                    if not mat_asset:
                        raise RuntimeError(f"Missing material '{mat_name}' for {name} slot '{slot_name}'")
                    mesh.set_material(idx, mat_asset)
                    assigned_slots[slot_name] = f"/Game/ShipArt/Materials/{mat_name}"

                # Configure deterministic collision per asset role
                mesh_editor.remove_collisions(mesh)
                if item["collision"] == "box":
                    if mesh_editor.add_simple_collisions(mesh, unreal.ScriptCollisionShapeType.BOX) < 0:
                        raise RuntimeError(f"Failed adding box collision to {name}")
                    body = mesh.get_editor_property("body_setup")
                    if body:
                        _set_prop(body, "collision_trace_flag",
                                  unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AND_COMPLEX)
                    count = mesh_editor.get_simple_collision_count(mesh)
                    if count != 1:
                        raise RuntimeError(f"Expected 1 simple box collision on {name}, got {count}")
                elif item["collision"] == "complex":
                    body = mesh.get_editor_property("body_setup")
                    if body:
                        _set_prop(body, "collision_trace_flag",
                                  unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)

                _save_asset(unreal, mesh, package)
                entry = {
                    "name": name,
                    "package": package,
                    "object_path": _object_path(package),
                    "source": item["source_obj"].relative_to(PROJECT_ROOT).as_posix(),
                    "collision": item["collision"],
                    "bounds_min_cm": [round(v, 2) for v in actual_min],
                    "bounds_max_cm": [round(v, 2) for v in actual_max],
                    "material_slots": assigned_slots,
                    "status": "ok",
                }
                if "style" in item:
                    entry["style"] = item["style"]
                report["assets"][category].append(entry)
            except Exception as exc:
                report["errors"].append({
                    "step": f"StepC_{category}",
                    "name": name,
                    "package": package,
                    "error": str(exc),
                })
                unreal.log_error(f"[StepC] Failed {package}: {exc}")
    finally:
        if original_obj_cvar != 0:
            unreal.SystemLibrary.execute_console_command(
                None, f"Interchange.FeatureFlags.Import.OBJ {original_obj_cvar}"
            )
        if original_fbx_cvar not in (None, 0):
            unreal.SystemLibrary.execute_console_command(
                None, f"Interchange.FeatureFlags.Import.FBX {original_fbx_cvar}"
            )


# ---------------------------------------------------------------------------
# Step D: Crew UMaterialInstanceConstant Assets
# ---------------------------------------------------------------------------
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
    _set_prop(p_accent, "default_value", unreal.LinearColor(0.1, 0.7, 0.8, 1.0), verify=False)

    p_em_pow = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -650, 420)
    _set_prop(p_em_pow, "parameter_name", "EmissivePower", verify=False)
    _set_prop(p_em_pow, "default_value", 0.15)

    em_mul = _mat_expr(unreal, mat, unreal.MaterialExpressionMultiply, -300, 260)
    _mat_connect(unreal, p_accent, "", em_mul, "A")
    _mat_connect(unreal, p_em_pow, "", em_mul, "B")
    _mat_prop(unreal, em_mul, "", mp.MP_EMISSIVE_COLOR)

    p_metal = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -450, -40)
    _set_prop(p_metal, "parameter_name", "Metallic", verify=False)
    _set_prop(p_metal, "default_value", 0.3)
    _mat_prop(unreal, p_metal, "", mp.MP_METALLIC)

    p_rough = _mat_expr(unreal, mat, unreal.MaterialExpressionScalarParameter, -450, 90)
    _set_prop(p_rough, "parameter_name", "Roughness", verify=False)
    _set_prop(p_rough, "default_value", 0.55)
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
        if any(tok in low for tok in ("accent", "logo", "emissive", "trim", "highlight")):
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


def build_crew_material_instances(unreal, report: dict) -> None:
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
            f"[StepD] {MANNEQUIN_PARENT_PACKAGE} unavailable or exposed no tint vector parameters; "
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

    for spec in CREW_MATERIAL_SPECS:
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
                if key == "emissive_power" and parent_package == CREW_FALLBACK_BASE_PACKAGE:
                    val = min(val, 0.25)
                if mel.set_material_instance_scalar_parameter_value(mi, pname, val):
                    applied[pname] = val

            mel.update_material_instance(mi)
            _save_asset(unreal, mi, package)
            report["assets"]["crew_material_instances"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "parent": parent_package,
                "applied_parameters": applied,
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepD_CrewMaterials",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepD] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step E: UI Icons
# ---------------------------------------------------------------------------
def import_ui_icons(unreal, report: dict) -> None:
    manifest = json.loads(ICON_MANIFEST_PATH.read_text(encoding="utf-8"))
    compression = getattr(
        unreal.TextureCompressionSettings,
        "TC_EDITOR_ICON",
        unreal.TextureCompressionSettings.TC_DEFAULT,
    )
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", None)

    for entry in manifest.get("assets", []):
        name = icon_asset_name(entry)
        package = f"/Game/UI/Icons/{name}"
        src = PROJECT_ROOT / entry["source_path"]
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
            _save_asset(unreal, tex, package)
            report["assets"]["ui_icons"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "definition_id": entry["definition_id"],
                "icon_key": entry["icon_key"],
                "source": entry["source_path"],
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepE_UIIcons",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepE] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step F: Audio WAV Files
# ---------------------------------------------------------------------------
def import_audio_waves(unreal, report: dict) -> None:
    manifest = json.loads(AUDIO_MANIFEST_PATH.read_text(encoding="utf-8"))
    for entry in manifest.get("assets", []):
        event = entry["event"]
        package = f"/Game/Audio/{event}"
        src = AUDIO_DIR / entry["file"]
        try:
            wave = _import_file(unreal, src, package)
            if not isinstance(wave, unreal.SoundWave):
                raise RuntimeError(f"Expected SoundWave for {package}, got {type(wave)}")
            _save_asset(unreal, wave, package)
            report["assets"]["audio_waves"].append({
                "name": event,
                "package": package,
                "object_path": _object_path(package),
                "event": event,
                "route": entry.get("route"),
                "category": entry.get("category"),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepF_Audio",
                "name": event,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepF] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step G: Helios Arc Frontend UI Textures
# ---------------------------------------------------------------------------
def import_helios_ui_textures(unreal, report: dict) -> None:
    compression = getattr(
        unreal.TextureCompressionSettings,
        "TC_EDITOR_ICON",
        unreal.TextureCompressionSettings.TC_DEFAULT,
    )
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", None)

    for name in HELIOS_UI_TEXTURE_NAMES:
        package = f"/Game/UI/Frontend/{name}"
        src = HELIOS_UI_DIR / f"{name}.png"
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
            _set_prop(tex, "never_stream", True)
            _save_asset(unreal, tex, package)
            report["assets"]["helios_ui_textures"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "srgb": True,
                "lod_group": "TEXTUREGROUP_UI",
                "never_stream": True,
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepG_HeliosUITextures",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepG] Failed {package}: {exc}")


# ---------------------------------------------------------------------------
# Step H: Helios Arc UI Art (/Game/UI/HeliosArc/)
# ---------------------------------------------------------------------------
def import_helios_ui_art(unreal, report: dict) -> None:
    compression = unreal.TextureCompressionSettings.TC_DEFAULT
    lod_group = unreal.TextureGroup.TEXTUREGROUP_UI
    mip_gen = getattr(unreal.TextureMipGenSettings, "TMGS_NO_MIPMAPS", None)

    for name in HELIOS_UI_ART_NAMES:
        package = f"/Game/UI/HeliosArc/{name}"
        src = HELIOS_ARC_UI_ART_DIR / f"{name}.png"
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
            _save_asset(unreal, tex, package)
            report["assets"]["ui_helios_arc"].append({
                "name": name,
                "package": package,
                "object_path": _object_path(package),
                "source": src.relative_to(PROJECT_ROOT).as_posix(),
                "srgb": True,
                "lod_group": "TEXTUREGROUP_UI",
                "compression": "TC_DEFAULT",
                "mip_gen": "TMGS_NO_MIPMAPS",
                "status": "ok",
            })
        except Exception as exc:
            report["errors"].append({
                "step": "StepH_HeliosUIArt",
                "name": name,
                "package": package,
                "error": str(exc),
            })
            unreal.log_error(f"[StepH] Failed {package}: {exc}")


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
    report_path = project_dir / "Saved" / "Logs" / "asset_import_report.json"
    staged_root = project_dir / "Saved" / "ShipArtImport"

    report: dict = {
        "schema": 1,
        "project_dir": str(project_dir),
        "status": "running",
        "summary": {},
        "assets": {
            "pbr_textures": [],
            "materials": [],
            "structural_meshes": [],
            "door_meshes": [],
            "kit_props": [],
            "gameplay_props": [],
            "weapons": [],
            "verticality_meshes": [],
            "style_meshes": [],
            "crew_material_instances": [],
            "ui_icons": [],
            "audio_waves": [],
            "helios_ui_textures": [],
            "ui_helios_arc": [],
        },
        "errors": [],
    }

    try:
        textures = import_pbr_textures(unreal, report)
        materials = build_pbr_materials(unreal, textures, report)
        import_all_meshes(unreal, materials, staged_root, report)
        build_crew_material_instances(unreal, report)
        import_ui_icons(unreal, report)
        import_audio_waves(unreal, report)
        import_helios_ui_textures(unreal, report)
        import_helios_ui_art(unreal, report)
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "name": "import_all_production_assets",
            "package": "",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[ProductionImport] Fatal error: {exc}")
    finally:
        counts = {k: len(v) for k, v in report["assets"].items()}
        counts["total_imported"] = sum(counts.values())
        counts["error_count"] = len(report["errors"])
        report["summary"] = counts
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"PROXIMA_PRODUCTION_ASSET_IMPORT status={report['status']} "
            f"total={counts['total_imported']} errors={counts['error_count']} "
            f"report={report_path}"
        )

    return report


def main() -> None:
    report = run()
    if report["errors"]:
        sys.exit(1)


if __name__ == "__main__":
    main()

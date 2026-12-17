"""Offline unit tests for tools/ship-art/import_all_production_assets.py."""
from __future__ import annotations

import json
import re
import shutil
import sys
import types
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import import_all_production_assets as importer  # noqa: E402


class _FakeEnum:
    def __init__(self, **members):
        for key, value in members.items():
            setattr(self, key, value)


class _PropObj:
    def __init__(self, path_name: str = "", **props):
        self._path_name = path_name
        self._props = dict(props)

    def get_path_name(self) -> str:
        return self._path_name

    def set_editor_property(self, name: str, value) -> None:
        self._props[name] = value

    def get_editor_property(self, name: str):
        return self._props[name]


class _FakeTexture2D(_PropObj):
    pass


class _FakeSoundWave(_PropObj):
    pass


class _FakeMaterial(_PropObj):
    def __init__(self, path_name: str):
        super().__init__(path_name)
        self.expressions: list = []
        self.connections: list = []
        self.property_links: list = []
        self.recompiled = 0
        self.props_at_recompile: dict = {}


class _FakeMaterialInstanceConstant(_PropObj):
    def __init__(self, path_name: str):
        super().__init__(path_name)
        self.parent = None
        self.vectors: dict = {}
        self.scalars: dict = {}
        self.updated = 0


class _FakeStaticMesh(_PropObj):
    def __init__(self, path_name: str, slot_names: list[str], bounds_min, bounds_max):
        slots = [_PropObj(material_slot_name=s) for s in slot_names]
        body = _PropObj(collision_trace_flag=None)
        super().__init__(path_name, static_materials=slots, body_setup=body)
        self._bounds = types.SimpleNamespace(
            min=types.SimpleNamespace(x=bounds_min[0], y=bounds_min[1], z=bounds_min[2]),
            max=types.SimpleNamespace(x=bounds_max[0], y=bounds_max[1], z=bounds_max[2]),
        )
        self.assigned: dict[int, object] = {}
        self.collisions = 0

    def get_bounding_box(self):
        return self._bounds

    def set_material(self, index: int, material) -> None:
        self.assigned[index] = material


def _parse_obj_slots_and_bounds(obj_path: Path):
    slots: list[str] = []
    seen = set()
    mins = [float("inf")] * 3
    maxs = [float("-inf")] * 3
    for line in obj_path.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "v":
            xyz = [float(x) for x in parts[1:4]]
            for i in range(3):
                mins[i] = min(mins[i], xyz[i])
                maxs[i] = max(maxs[i], xyz[i])
        elif parts[0] == "usemtl" and parts[1] not in seen:
            seen.add(parts[1])
            slots.append(parts[1])
    # Legacy UE OBJ import mirrors Y back from the pre-mirrored OBJ
    y_min, y_max = -maxs[1], -mins[1]
    mins[1], maxs[1] = y_min, y_max
    return slots, mins, maxs


def _parse_fbx_slots(fbx_path: Path) -> list[str]:
    data = fbx_path.read_bytes()
    slots = sorted(
        set(m.decode("ascii", "ignore") for m in re.findall(rb"([A-Za-z0-9_.\-]{2,50})\x00\x01Material", data))
    )
    return slots or ["DefaultMaterial"]


def _build_fake_unreal(include_mannequin_parent: bool = True):
    assets: dict[str, object] = {}
    dirs: set[str] = set()
    cvars = {
        "Interchange.FeatureFlags.Import.OBJ": 1,
        "Interchange.FeatureFlags.Import.FBX": 1,
    }
    import_tasks_log: list[dict] = []

    class LinearColor:
        def __init__(self, r, g, b, a=1.0):
            self.r, self.g, self.b, self.a = r, g, b, a

    class AssetImportTask(_PropObj):
        def __init__(self):
            super().__init__(imported_object_paths=[])

    class FbxImportUI(_PropObj):
        def __init__(self):
            super().__init__(static_mesh_import_data=_PropObj())

    class FbxFactory:
        pass

    class MaterialFactoryNew:
        pass

    class MaterialInstanceConstantFactoryNew:
        pass

    class MaterialExpressionTextureCoordinate(_PropObj):
        pass

    class MaterialExpressionTextureSample(_PropObj):
        pass

    class MaterialExpressionConstant3Vector(_PropObj):
        pass

    class MaterialExpressionConstant(_PropObj):
        pass

    class MaterialExpressionMultiply(_PropObj):
        pass

    class MaterialExpressionVectorParameter(_PropObj):
        pass

    class MaterialExpressionScalarParameter(_PropObj):
        pass

    if include_mannequin_parent:
        m_mannequin = _FakeMaterial("/Game/Characters/Mannequins/Materials/M_Mannequin.M_Mannequin")
        assets[m_mannequin.get_path_name()] = m_mannequin

    class EditorAssetLibrary:
        @staticmethod
        def does_directory_exist(folder: str) -> bool:
            return folder in dirs

        @staticmethod
        def make_directory(folder: str) -> bool:
            dirs.add(folder)
            return True

        @staticmethod
        def does_asset_exist(obj_path: str) -> bool:
            return obj_path in assets

        @staticmethod
        def load_asset(obj_path: str):
            return assets.get(obj_path)

        @staticmethod
        def delete_asset(obj_path: str) -> bool:
            return assets.pop(obj_path, None) is not None

        @staticmethod
        def save_loaded_asset(asset, only_if_is_dirty: bool = False) -> bool:
            return asset.get_path_name() in assets

    class _AssetTools:
        @staticmethod
        def import_asset_tasks(tasks):
            for task in tasks:
                src = Path(task.get_editor_property("filename"))
                folder = task.get_editor_property("destination_path")
                name = task.get_editor_property("destination_name")
                obj_path = f"{folder}/{name}.{name}"
                suffix = src.suffix.lower()
                if suffix == ".png":
                    asset = _FakeTexture2D(obj_path)
                elif suffix == ".wav":
                    asset = _FakeSoundWave(obj_path)
                elif suffix == ".obj":
                    slots, bmin, bmax = _parse_obj_slots_and_bounds(src)
                    asset = _FakeStaticMesh(obj_path, slots, bmin, bmax)
                elif suffix == ".fbx":
                    slots = _parse_fbx_slots(src)
                    asset = _FakeStaticMesh(obj_path, slots, (-50.0, -50.0, 0.0), (50.0, 50.0, 100.0))
                else:
                    raise RuntimeError(f"Unsupported extension: {src}")
                import_tasks_log.append({
                    "source": src,
                    "object_path": obj_path,
                    "factory": task._props.get("factory"),
                    "options": task._props.get("options"),
                })
                assets[obj_path] = asset
                task.set_editor_property("imported_object_paths", [obj_path])

        @staticmethod
        def create_asset(name: str, folder: str, asset_class, factory):
            obj_path = f"{folder}/{name}.{name}"
            asset = asset_class(obj_path)
            assets[obj_path] = asset
            return asset

    class AssetToolsHelpers:
        @staticmethod
        def get_asset_tools():
            return _AssetTools

    class MaterialEditingLibrary:
        @staticmethod
        def delete_all_material_expressions(mat):
            mat.expressions.clear()
            mat.connections.clear()
            mat.property_links.clear()

        @staticmethod
        def create_material_expression(mat, cls, x, y):
            expr = cls()
            mat.expressions.append(expr)
            return expr

        @staticmethod
        def connect_material_expressions(src, output, dst, input_name):
            return True

        @staticmethod
        def connect_material_property(src, output, prop):
            return True

        @staticmethod
        def layout_material_expressions(mat):
            pass

        @staticmethod
        def recompile_material(mat):
            mat.props_at_recompile = dict(mat._props)
            mat.recompiled += 1
            return []

        @staticmethod
        def get_vector_parameter_names(mat):
            if mat.get_path_name().endswith("M_Mannequin.M_Mannequin"):
                return ["Paint Tint", "LogoTint", "EmissiveColor"]
            return []

        @staticmethod
        def get_scalar_parameter_names(mat):
            if mat.get_path_name().endswith("M_Mannequin.M_Mannequin"):
                return ["MetalPaintMetallic", "MetalPaintRoughness", "EmissivePower"]
            return []

        @staticmethod
        def set_material_instance_parent(mi, parent):
            mi.parent = parent

        @staticmethod
        def set_material_instance_vector_parameter_value(mi, name, color):
            mi.vectors[name] = (color.r, color.g, color.b, color.a)
            return True

        @staticmethod
        def set_material_instance_scalar_parameter_value(mi, name, value):
            mi.scalars[name] = value
            return True

        @staticmethod
        def update_material_instance(mi):
            mi.updated += 1

    class StaticMeshEditorSubsystem:
        @staticmethod
        def remove_collisions(mesh):
            mesh.collisions = 0

        @staticmethod
        def add_simple_collisions(mesh, shape):
            mesh.collisions += 1
            return mesh.collisions

        @staticmethod
        def get_simple_collision_count(mesh):
            return mesh.collisions

    class SystemLibrary:
        @staticmethod
        def get_console_variable_int_value(name: str) -> int:
            return cvars[name]

        @staticmethod
        def execute_console_command(ctx, cmd: str) -> None:
            key, val = cmd.split()
            cvars[key] = int(val)

    fake = types.SimpleNamespace(
        Texture2D=_FakeTexture2D,
        SoundWave=_FakeSoundWave,
        Material=_FakeMaterial,
        MaterialInstanceConstant=_FakeMaterialInstanceConstant,
        StaticMesh=_FakeStaticMesh,
        LinearColor=LinearColor,
        AssetImportTask=AssetImportTask,
        FbxImportUI=FbxImportUI,
        FbxFactory=FbxFactory,
        MaterialFactoryNew=MaterialFactoryNew,
        MaterialInstanceConstantFactoryNew=MaterialInstanceConstantFactoryNew,
        MaterialExpressionTextureCoordinate=MaterialExpressionTextureCoordinate,
        MaterialExpressionTextureSample=MaterialExpressionTextureSample,
        MaterialExpressionConstant3Vector=MaterialExpressionConstant3Vector,
        MaterialExpressionConstant=MaterialExpressionConstant,
        MaterialExpressionMultiply=MaterialExpressionMultiply,
        MaterialExpressionVectorParameter=MaterialExpressionVectorParameter,
        MaterialExpressionScalarParameter=MaterialExpressionScalarParameter,
        EditorAssetLibrary=EditorAssetLibrary,
        AssetToolsHelpers=AssetToolsHelpers,
        MaterialEditingLibrary=MaterialEditingLibrary,
        StaticMeshEditorSubsystem=StaticMeshEditorSubsystem,
        SystemLibrary=SystemLibrary,
        TextureCompressionSettings=_FakeEnum(
            TC_DEFAULT="TC_DEFAULT",
            TC_NORMALMAP="TC_NORMALMAP",
            TC_MASKS="TC_MASKS",
            TC_EDITOR_ICON="TC_EDITOR_ICON",
        ),
        TextureGroup=_FakeEnum(TEXTUREGROUP_UI="TEXTUREGROUP_UI"),
        TextureMipGenSettings=_FakeEnum(TMGS_NO_MIPMAPS="TMGS_NO_MIPMAPS"),
        MaterialProperty=_FakeEnum(
            MP_BASE_COLOR="MP_BASE_COLOR",
            MP_NORMAL="MP_NORMAL",
            MP_ROUGHNESS="MP_ROUGHNESS",
            MP_METALLIC="MP_METALLIC",
            MP_EMISSIVE_COLOR="MP_EMISSIVE_COLOR",
        ),
        MaterialSamplerType=_FakeEnum(
            SAMPLERTYPE_COLOR="SAMPLERTYPE_COLOR",
            SAMPLERTYPE_NORMAL="SAMPLERTYPE_NORMAL",
            SAMPLERTYPE_MASKS="SAMPLERTYPE_MASKS",
        ),
        FBXImportType=_FakeEnum(FBXIT_STATIC_MESH="FBXIT_STATIC_MESH"),
        FBXNormalImportMethod=_FakeEnum(FBXNIM_IMPORT_NORMALS="FBXNIM_IMPORT_NORMALS"),
        ScriptCollisionShapeType=_FakeEnum(BOX="BOX"),
        CollisionTraceFlag=_FakeEnum(
            CTF_USE_SIMPLE_AND_COMPLEX="CTF_USE_SIMPLE_AND_COMPLEX",
            CTF_USE_COMPLEX_AS_SIMPLE="CTF_USE_COMPLEX_AS_SIMPLE",
        ),
        load_module=lambda name: None,
        get_editor_subsystem=lambda cls: cls,
        log=lambda msg: None,
        log_warning=lambda msg: None,
        log_error=lambda msg: None,
        _assets=assets,
        _cvars=cvars,
        _import_tasks_log=import_tasks_log,
    )
    return fake


class ProductionAssetImporterTests(unittest.TestCase):
    def setUp(self):
        self.scratch = HERE / "_test_import_scratch"
        if self.scratch.exists():
            shutil.rmtree(self.scratch)
        self.scratch.mkdir(parents=True, exist_ok=True)

    def tearDown(self):
        if self.scratch.exists():
            shutil.rmtree(self.scratch)

    def test_full_import_and_idempotent_rerun(self):
        fake = _build_fake_unreal(include_mannequin_parent=True)
        report1 = importer.run(unreal_module=fake, project_dir_override=self.scratch)
        self.assertEqual(report1["status"], "ok", report1["errors"])
        self.assertEqual(report1["summary"]["pbr_textures"], 24)
        self.assertEqual(report1["summary"]["materials"], 15)
        self.assertEqual(report1["summary"]["structural_meshes"], 17)
        self.assertEqual(report1["summary"]["door_meshes"], 2)
        self.assertEqual(report1["summary"]["kit_props"], 13)
        self.assertEqual(report1["summary"]["gameplay_props"], 2)
        self.assertEqual(report1["summary"]["weapons"], 1)
        self.assertEqual(report1["summary"]["verticality_meshes"], 9)
        self.assertEqual(report1["summary"]["style_meshes"], 33)
        self.assertEqual(report1["summary"]["crew_material_instances"], 3)
        self.assertEqual(report1["summary"]["ui_icons"], 11)
        self.assertEqual(report1["summary"]["audio_waves"], 12)
        self.assertEqual(report1["summary"]["helios_ui_textures"], 34)
        self.assertEqual(report1["summary"]["ui_helios_arc"], 15)
        self.assertEqual(report1["summary"]["total_imported"], 191)
        self.assertEqual(fake._cvars["Interchange.FeatureFlags.Import.OBJ"], 1)
        self.assertEqual(fake._cvars["Interchange.FeatureFlags.Import.FBX"], 1)

        # Verify all 15 PBR materials exist and set InstancedStaticMeshes + StaticLighting usage flags before recompile
        expected_materials = (
            "M_ShipDeck",
            "M_ShipHull",
            "M_ShipMetal",
            "M_ShipReclamation",
            "M_ShipSafety",
            "M_ShipTransit",
            "M_ShipClean",
            "M_ShipOrganic",
            "M_ShipGantry",
            "M_ShipDoorLeaf",
            "M_ShipDoorFrame",
            "M_ShipLootCrate",
            "M_ShipWeapon",
            "M_ShipLuminaire",
            "M_ExtractionBeacon",
        )
        self.assertEqual(len(expected_materials), 15)
        for mat_name in expected_materials:
            obj_path = f"/Game/ShipArt/Materials/{mat_name}.{mat_name}"
            self.assertIn(obj_path, fake._assets, mat_name)
            mat = fake._assets[obj_path]
            self.assertTrue(mat.get_editor_property("used_with_instanced_static_meshes"), mat_name)
            self.assertTrue(mat.get_editor_property("used_with_static_lighting"), mat_name)
            self.assertTrue(mat.props_at_recompile.get("used_with_instanced_static_meshes"), mat_name)
            self.assertTrue(mat.props_at_recompile.get("used_with_static_lighting"), mat_name)

        # Verify door frame has complex-as-simple (non-blocking doorway) and weapon has no collision
        door_frame = fake._assets["/Game/ShipLayouts/Geometry/SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400"]
        self.assertEqual(door_frame.collisions, 0)
        self.assertEqual(
            door_frame.get_editor_property("body_setup").get_editor_property("collision_trace_flag"),
            "CTF_USE_COMPLEX_AS_SIMPLE",
        )
        weapon = fake._assets["/Game/ShipArt/Weapons/SM_PressureRivetCarbine.SM_PressureRivetCarbine"]
        self.assertEqual(weapon.collisions, 0)

        # Verify verticality mesh collision roles (complex on ramps/gantries/scaffolding/vents/doorway walls,
        # box on flat open gantry/deck spans/solid bulkhead spans/columns)
        complex_verticality = (
            "SM_ShipRamp_900x300x450",
            "SM_ShipGantry_600x300",
            "SM_ShipScaffolding_300x300x450",
            "SM_ShipVentConduit_600x180x160",
            "SM_ShipDoorwayWall_1200x60x450",
        )
        box_verticality = (
            "SM_ShipGantryOpen_600x300",
            "SM_ShipColumn_100x100x450",
            "SM_ShipDeckSpan_1200x1200",
            "SM_ShipBulkheadSpan_1200x60x450",
        )
        for vname in complex_verticality:
            mesh = fake._assets[f"/Game/ShipArt/Verticality/{vname}.{vname}"]
            self.assertEqual(mesh.collisions, 0, vname)
            self.assertEqual(
                mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag"),
                "CTF_USE_COMPLEX_AS_SIMPLE",
                vname,
            )
        for vname in box_verticality:
            mesh = fake._assets[f"/Game/ShipArt/Verticality/{vname}.{vname}"]
            self.assertEqual(mesh.collisions, 1, vname)
            self.assertEqual(
                mesh.get_editor_property("body_setup").get_editor_property("collision_trace_flag"),
                "CTF_USE_SIMPLE_AND_COMPLEX",
                vname,
            )

        # Verify all 33 Blender FBX style meshes imported with FbxFactory, import_materials=False, combine_meshes=True
        style_counts = {"clean": 0, "industrial": 0, "organic": 0}
        for entry in report1["assets"]["style_meshes"]:
            style_counts[entry["style"]] += 1
        self.assertEqual(style_counts, {"clean": 10, "industrial": 12, "organic": 11})

        fbx_tasks = [t for t in fake._import_tasks_log if t["source"].suffix.lower() == ".fbx"]
        self.assertEqual(len(fbx_tasks), 33)
        for t in fbx_tasks:
            self.assertIsInstance(t["factory"], fake.FbxFactory)
            self.assertFalse(t["options"].get_editor_property("import_materials"))
            self.assertTrue(t["options"].get_editor_property("static_mesh_import_data").get_editor_property("combine_meshes"))

        # Verify SM_Clean_DoorFrame gets complex collision while other style modules get box collision
        clean_door_frame = fake._assets["/Game/ShipArt/Styles/Clean/SM_Clean_DoorFrame.SM_Clean_DoorFrame"]
        self.assertEqual(clean_door_frame.collisions, 0)
        self.assertEqual(
            clean_door_frame.get_editor_property("body_setup").get_editor_property("collision_trace_flag"),
            "CTF_USE_COMPLEX_AS_SIMPLE",
        )
        clean_wall = fake._assets["/Game/ShipArt/Styles/Clean/SM_Clean_Wall.SM_Clean_Wall"]
        self.assertEqual(clean_wall.collisions, 1)

        # Verify style PBR material assignments including M_ShipLuminaire on Light/GrowLight meshes
        style_by_name = {entry["name"]: entry for entry in report1["assets"]["style_meshes"]}
        self.assertEqual(style_by_name["SM_Clean_Wall"]["material_slots"]["enamel"], "/Game/ShipArt/Materials/M_ShipClean")
        self.assertEqual(style_by_name["SM_Clean_Case"]["material_slots"]["accent"], "/Game/ShipArt/Materials/M_ShipTransit")
        self.assertEqual(style_by_name["SM_Clean_Light"]["material_slots"]["diffuser"], "/Game/ShipArt/Materials/M_ShipLuminaire")
        self.assertEqual(style_by_name["SM_Industrial_Wall"]["material_slots"]["enamel"], "/Game/ShipArt/Materials/M_ShipHull")
        self.assertEqual(style_by_name["SM_Industrial_BulkCrate"]["material_slots"]["accent"], "/Game/ShipArt/Materials/M_ShipSafety")
        self.assertEqual(style_by_name["SM_Industrial_Light"]["material_slots"]["diffuser"], "/Game/ShipArt/Materials/M_ShipLuminaire")
        self.assertEqual(style_by_name["SM_Organic_Wall"]["material_slots"]["enamel"], "/Game/ShipArt/Materials/M_ShipOrganic")
        self.assertEqual(style_by_name["SM_Organic_GrowRack"]["material_slots"]["foliage"], "/Game/ShipArt/Materials/M_ShipReclamation")
        self.assertEqual(style_by_name["SM_Organic_GrowLight"]["material_slots"]["diffuser"], "/Game/ShipArt/Materials/M_ShipLuminaire")

        # Verify all 34 Helios Arc UI textures imported into /Game/UI/Frontend/ with UI texture settings
        self.assertEqual(len(importer.HELIOS_UI_TEXTURE_NAMES), 34)
        for tex_name in importer.HELIOS_UI_TEXTURE_NAMES:
            obj_path = f"/Game/UI/Frontend/{tex_name}.{tex_name}"
            self.assertIn(obj_path, fake._assets, tex_name)
            tex = fake._assets[obj_path]
            self.assertTrue(tex.get_editor_property("srgb"), tex_name)
            self.assertFalse(tex.get_editor_property("compression_no_alpha"), tex_name)
            self.assertEqual(tex.get_editor_property("lod_group"), "TEXTUREGROUP_UI", tex_name)
            self.assertEqual(tex.get_editor_property("compression_settings"), "TC_EDITOR_ICON", tex_name)
            self.assertEqual(tex.get_editor_property("mip_gen_settings"), "TMGS_NO_MIPMAPS", tex_name)
            self.assertTrue(tex.get_editor_property("never_stream"), tex_name)

        # Verify all 15 Helios Arc UI art textures imported into /Game/UI/HeliosArc/ with clean UI texture settings
        self.assertEqual(len(importer.HELIOS_UI_ART_NAMES), 15)
        for ui_name in importer.HELIOS_UI_ART_NAMES:
            obj_path = f"/Game/UI/HeliosArc/{ui_name}.{ui_name}"
            self.assertIn(obj_path, fake._assets, ui_name)
            tex = fake._assets[obj_path]
            self.assertIsInstance(tex, fake.Texture2D, ui_name)
            self.assertTrue(tex.get_editor_property("srgb"), ui_name)
            self.assertFalse(tex.get_editor_property("compression_no_alpha"), ui_name)
            self.assertEqual(tex.get_editor_property("lod_group"), "TEXTUREGROUP_UI", ui_name)
            self.assertEqual(tex.get_editor_property("compression_settings"), "TC_DEFAULT", ui_name)
            self.assertEqual(tex.get_editor_property("mip_gen_settings"), "TMGS_NO_MIPMAPS", ui_name)

        # Verify JSON report written to Saved/Logs/asset_import_report.json
        report_file = self.scratch / "Saved" / "Logs" / "asset_import_report.json"
        self.assertTrue(report_file.is_file())
        parsed = json.loads(report_file.read_text(encoding="utf-8"))
        self.assertEqual(parsed["summary"]["total_imported"], 191)

        # Second run is 100% idempotent with zero errors
        report2 = importer.run(unreal_module=fake, project_dir_override=self.scratch)
        self.assertEqual(report2["status"], "ok", report2["errors"])
        self.assertEqual(report2["summary"]["total_imported"], 191)

    def test_crew_material_fallback_when_mannequin_parent_missing(self):
        fake = _build_fake_unreal(include_mannequin_parent=False)
        report = importer.run(unreal_module=fake, project_dir_override=self.scratch)
        self.assertEqual(report["status"], "ok", report["errors"])
        crew_base_path = "/Game/Characters/ShipCrew/M_ShipCrewBase.M_ShipCrewBase"
        self.assertIn(crew_base_path, fake._assets)
        crew_base = fake._assets[crew_base_path]
        self.assertTrue(crew_base.get_editor_property("used_with_instanced_static_meshes"))
        self.assertTrue(crew_base.get_editor_property("used_with_static_lighting"))
        self.assertTrue(crew_base.get_editor_property("used_with_skeletal_mesh"))
        self.assertTrue(crew_base.props_at_recompile.get("used_with_instanced_static_meshes"))
        self.assertTrue(crew_base.props_at_recompile.get("used_with_static_lighting"))
        self.assertTrue(crew_base.props_at_recompile.get("used_with_skeletal_mesh"))
        for item in report["assets"]["crew_material_instances"]:
            self.assertEqual(item["parent"], "/Game/Characters/ShipCrew/M_ShipCrewBase")
            self.assertIn("PrimaryColor", item["applied_parameters"])


if __name__ == "__main__":
    unittest.main()

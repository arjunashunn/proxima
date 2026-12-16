"""Offline unit tests for tools/ship-art/import_all_production_assets.py."""
from __future__ import annotations

import json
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


def _build_fake_unreal(include_mannequin_parent: bool = True):
    assets: dict[str, object] = {}
    dirs: set[str] = set()
    cvars = {"Interchange.FeatureFlags.Import.OBJ": 1}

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
                else:
                    raise RuntimeError(f"Unsupported extension: {src}")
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
        self.assertEqual(report1["summary"]["materials"], 12)
        self.assertEqual(report1["summary"]["structural_meshes"], 17)
        self.assertEqual(report1["summary"]["door_meshes"], 2)
        self.assertEqual(report1["summary"]["kit_props"], 13)
        self.assertEqual(report1["summary"]["gameplay_props"], 2)
        self.assertEqual(report1["summary"]["weapons"], 1)
        self.assertEqual(report1["summary"]["crew_material_instances"], 3)
        self.assertEqual(report1["summary"]["ui_icons"], 11)
        self.assertEqual(report1["summary"]["audio_waves"], 12)
        self.assertEqual(report1["summary"]["total_imported"], 97)
        self.assertEqual(fake._cvars["Interchange.FeatureFlags.Import.OBJ"], 1)

        # Verify door frame has complex-as-simple (non-blocking doorway) and weapon has no collision
        door_frame = fake._assets["/Game/ShipLayouts/Geometry/SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400"]
        self.assertEqual(door_frame.collisions, 0)
        self.assertEqual(
            door_frame.get_editor_property("body_setup").get_editor_property("collision_trace_flag"),
            "CTF_USE_COMPLEX_AS_SIMPLE",
        )
        weapon = fake._assets["/Game/ShipArt/Weapons/SM_PressureRivetCarbine.SM_PressureRivetCarbine"]
        self.assertEqual(weapon.collisions, 0)

        # Verify JSON report written to Saved/Logs/asset_import_report.json
        report_file = self.scratch / "Saved" / "Logs" / "asset_import_report.json"
        self.assertTrue(report_file.is_file())
        parsed = json.loads(report_file.read_text(encoding="utf-8"))
        self.assertEqual(parsed["summary"]["total_imported"], 97)

        # Second run is 100% idempotent with zero errors
        report2 = importer.run(unreal_module=fake, project_dir_override=self.scratch)
        self.assertEqual(report2["status"], "ok", report2["errors"])
        self.assertEqual(report2["summary"]["total_imported"], 97)

    def test_crew_material_fallback_when_mannequin_parent_missing(self):
        fake = _build_fake_unreal(include_mannequin_parent=False)
        report = importer.run(unreal_module=fake, project_dir_override=self.scratch)
        self.assertEqual(report["status"], "ok", report["errors"])
        self.assertIn("/Game/Characters/ShipCrew/M_ShipCrewBase.M_ShipCrewBase", fake._assets)
        for item in report["assets"]["crew_material_instances"]:
            self.assertEqual(item["parent"], "/Game/Characters/ShipCrew/M_ShipCrewBase")
            self.assertIn("PrimaryColor", item["applied_parameters"])


if __name__ == "__main__":
    unittest.main()

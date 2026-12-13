import copy
import types
import unittest
from unittest import mock

import import_ship_art as pipeline
import prepare_ue_obj
import ship_import_contract as contract


class Properties:
    def __init__(self, **values):
        self.values = values

    def get_editor_property(self, key):
        return self.values[key]


class PipelineTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.manifest = contract.verify_manifest()

    def test_locked_sources_match_tiler_and_destinations(self):
        contract.verify_layout_contract()
        meshes = {m["name"]: m for m in self.manifest["meshes"]}
        for name in contract.SIZES:
            self.assertEqual(meshes[name]["package"], "/Game/ShipLayouts/Assets/" + name)
            self.assertEqual(meshes[name]["collision"], "box")
        for name in ("SM_ShipDoor_Leaf", "SM_ShipDoor_Frame"):
            self.assertEqual(meshes[name]["collision"], "none")
        self.assertEqual(meshes["SM_ShipDoor_Leaf"]["bounds_cm"],
                         [[-4, 0, 0], [4, 296, 396]])

    def test_source_drift_refused(self):
        changed = copy.deepcopy(self.manifest)
        changed["textures"][0]["source"]["sha256"] = "0" * 64
        with mock.patch.object(contract, "build_manifest", return_value=changed):
            with self.assertRaisesRegex(ValueError, "differs from source"):
                contract.verify_manifest()

    def test_material_coverage_and_texture_color_spaces(self):
        mats = {(m["group"], m["slot"]) for m in self.manifest["materials"]}
        for mesh in self.manifest["meshes"]:
            self.assertTrue(all((mesh["group"], slot) in mats for slot in mesh["slots"]))
        for texture in self.manifest["textures"]:
            self.assertEqual(texture["srgb"], texture["channel"] == "BaseColor")

    def test_box_bounds_and_rotation(self):
        bounds = [[-25, -150, -300], [25, 150, 300]]
        center = types.SimpleNamespace(x=0, y=0, z=0)
        rotation = types.SimpleNamespace(roll=0, pitch=0, yaw=0)
        box = Properties(center=center, rotation=rotation, x=50, y=300, z=600)
        pipeline.check_box(box, bounds)
        box.values["y"] = 299
        with self.assertRaisesRegex(RuntimeError, "dimensions"):
            pipeline.check_box(box, bounds)
        box.values["y"] = 300
        rotation.yaw = 90
        with self.assertRaisesRegex(RuntimeError, "rotation"):
            pipeline.check_box(box, bounds)
        rotation.yaw = 0
        center.x = 2
        with self.assertRaisesRegex(RuntimeError, "center"):
            pipeline.check_box(box, bounds)

    def test_existing_destination_rejected(self):
        lib = types.SimpleNamespace(does_asset_exist=lambda path: True)
        unreal = types.SimpleNamespace(EditorAssetLibrary=lib)
        with self.assertRaisesRegex(RuntimeError, "refusing overwrite"):
            pipeline._check_destination(unreal, self.manifest["meshes"][0], contract.ROOT)

    def test_project_must_match_explicit_sandbox(self):
        project = contract.ROOT / "tools" / "first-raid-level" / "editor-sandbox" / "probe"
        self.assertEqual(pipeline._project_directory(project, str(project)), project.resolve())
        with self.assertRaisesRegex(RuntimeError, "Unexpected sandbox"):
            pipeline._project_directory(contract.ROOT, str(project))
        with self.assertRaisesRegex(RuntimeError, "Unexpected sandbox"):
            pipeline._project_directory(contract.ROOT, str(contract.ROOT))
        with self.assertRaisesRegex(RuntimeError, "Wrong Unreal project"):
            pipeline._project_directory(project, None)

    def test_float_property_accepts_unreal_float_rounding(self):
        class FloatProperty:
            def set_editor_property(self, key, value):
                self.value = 0.699999988
            def get_editor_property(self, key):
                return self.value
        pipeline._set(FloatProperty(), "r", 0.7)

    def test_generated_uv_channel_is_checked_in_render_data(self):
        class Mesh:
            def __init__(self, count, lightmap):
                self.count, self.lightmap = count, lightmap
            def get_num_tex_coords(self, lod):
                return self.count
            def get_editor_property(self, key):
                return self.lightmap
        lib = types.SimpleNamespace(get_num_uv_channels=lambda mesh, lod: 1)
        pipeline._check_mesh_uvs(Mesh(2, 1), lib, "module")
        for mesh in (Mesh(1, 1), Mesh(2, 0), Mesh(2, 2)):
            with self.assertRaisesRegex(RuntimeError, "lightmap UV missing"):
                pipeline._check_mesh_uvs(mesh, lib, "module")
        lib.get_num_uv_channels = lambda mesh, lod: 0
        with self.assertRaisesRegex(RuntimeError, "lightmap UV missing"):
            pipeline._check_mesh_uvs(Mesh(2, 1), lib, "module")

    def test_reflection_preserves_winding_normals_and_face_uv_references(self):
        source = (b"mtllib x.mtl\nv 1 2 3\nv 0 -2 1\nv 2 1 0\n"
                  b"vn 0 1 0\nvt 0 1\nf 1/1/1 2/1/1 3/1/1\n")
        expected = (b"mtllib x.mtl\nv 1 -2 3\nv 0 2 1\nv 2 -1 0\n"
                    b"vn 0 -1 0\nvt 0 1\nf 1/1/1 3/1/1 2/1/1\n")
        self.assertEqual(prepare_ue_obj.mirror_obj(source), expected)
        self.assertEqual(prepare_ue_obj.mirror_obj(expected), source)
        with self.assertRaisesRegex(ValueError, "triangles"):
            prepare_ue_obj.mirror_obj(b"f 1 2 3 4\n")


if __name__ == "__main__":
    unittest.main()

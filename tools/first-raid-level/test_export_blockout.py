import copy
import hashlib
import json
import unittest
from unittest.mock import patch

import export_blockout as exporter
from tile_ship_geometry import plan_layout
from validate_ship_layouts import LAYOUTS_DIR, load_layouts


class BlockoutExportTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.layouts = load_layouts()
        cls.outputs = exporter.make_outputs()

    def test_all_boxes_match_layout_tiles_and_faces_point_outward(self):
        manifest = json.loads(self.outputs["manifest.json"])
        for area, layout in self.layouts.items():
            lines = self.outputs[manifest["areas"][area]["obj"]].decode("ascii").splitlines()
            vertices, faces, objects = [], [], []
            for line in lines:
                parts = line.split()
                if parts[0] == "v":
                    vertices.append(tuple(map(float, parts[1:])))
                elif parts[0] == "f":
                    faces.append(tuple(int(v) - 1 for v in parts[1:]))
                elif parts[0] == "o":
                    objects.append(parts[1])
            tiles = plan_layout(layout)
            self.assertEqual(len(objects), len(tiles))
            self.assertEqual(len(vertices), 8 * len(tiles))
            self.assertEqual(len(faces), 12 * len(tiles))
            for index, tile in enumerate(tiles):
                points = vertices[index * 8:(index + 1) * 8]
                for axis in range(3):
                    self.assertEqual(min(p[axis] for p in points),
                                     tile["center"][axis] - tile["size"][axis] / 2)
                    self.assertEqual(max(p[axis] for p in points),
                                     tile["center"][axis] + tile["size"][axis] / 2)
                for face in faces[index * 12:(index + 1) * 12]:
                    self.assertTrue(all(index * 8 <= v < index * 8 + 8 for v in face))
                    a, b, c = [vertices[v] for v in face]
                    ab = [b[i] - a[i] for i in range(3)]
                    ac = [c[i] - a[i] for i in range(3)]
                    normal = (ab[1]*ac[2] - ab[2]*ac[1], ab[2]*ac[0] - ab[0]*ac[2],
                              ab[0]*ac[1] - ab[1]*ac[0])
                    self.assertGreater(sum(normal[i] * (a[i] - tile["center"][i]) for i in range(3)), 0)
            self.assertEqual(manifest["areas"][area]["tile_count"], len(tiles))
            self.assertEqual(manifest["areas"][area]["obj_sha256"],
                             hashlib.sha256(self.outputs[manifest["areas"][area]["obj"]]).hexdigest())

    def test_preflight_failure_and_unsafe_names_are_rejected(self):
        with patch.object(exporter, "validate_all", return_value=["broken catalog"]):
            with self.assertRaisesRegex(ValueError, "broken catalog"):
                exporter.make_outputs()
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["walls"][0]["name"] = "bad\nname"
        with self.assertRaisesRegex(ValueError, "Unsafe tile owner"):
            exporter.render_obj(layout)

    def test_existing_file_is_never_overwritten_and_check_detects_staleness(self):
        name = "ship_maintenance_bay.json"
        original = (LAYOUTS_DIR / name).read_bytes()
        with self.assertRaises(FileExistsError):
            exporter.write_new({name: b"not a layout"}, LAYOUTS_DIR)
        self.assertEqual((LAYOUTS_DIR / name).read_bytes(), original)
        self.assertEqual(exporter.check({name: original}, LAYOUTS_DIR), [])
        self.assertEqual(exporter.check({name: b"stale", "missing.obj": b""}, LAYOUTS_DIR),
                         [name, "missing.obj"])


if __name__ == "__main__":
    unittest.main()

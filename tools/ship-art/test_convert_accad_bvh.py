import math
import struct
import unittest

import convert_accad_bvh as converter
from render_accad_bvh import world_pose


class BVHConversionTests(unittest.TestCase):
    def test_skeleton_quaternion_and_in_place_translation(self):
        source = b"""HIERARCHY
ROOT Hips
{
OFFSET 0 100 0
CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation
JOINT Arm
{
OFFSET 0 50 0
CHANNELS 3 Zrotation Xrotation Yrotation
End Site
{
OFFSET 0 10 0
}
}
}
MOTION
Frames: 2
Frame Time: 0.1
20 100 30 0 0 0 0 0 0
60 90 40 90 0 0 0 0 0
"""
        bones, step, frames = converter.parse(source)
        rotations, translations = converter.poses(bones, frames)
        self.assertEqual(translations, [[0, 1, 0], [0, .9, 0]])
        points = world_pose(bones, rotations, translations, 1)
        self.assertAlmostEqual(points[1][0], -.5)
        self.assertAlmostEqual(points[1][1], .9)
        doc, buf = converter.gltf(bones, step, frames, "test")
        self.assertEqual(len(buf), doc["buffers"][0]["byteLength"])
        self.assertEqual(len(doc["animations"][0]["channels"]), 3)
        time = doc["accessors"][doc["animations"][0]["samplers"][0]["input"]]
        view = doc["bufferViews"][time["bufferView"]]
        self.assertEqual(time["count"], 2)
        self.assertAlmostEqual(struct.unpack_from("<f", buf, view["byteOffset"]+4)[0], .1)
        self.assertAlmostEqual(sum(x*x for x in rotations[0][1]), 1)
        self.assertTrue(math.isfinite(points[1][2]))


if __name__ == "__main__":
    unittest.main()

import math
import unittest
import zipfile

import convert_accad_bvh as source
import retarget_accad_crew as retarget


class RetargetTests(unittest.TestCase):
    def test_alignment_handles_opposite_directions(self):
        for a in ((1, 0, 0), (0, 1, 0)):
            b = tuple(-v for v in a)
            actual = retarget.rotate(retarget.shortest(a, b), a)
            for x, y in zip(actual, b):
                self.assertAlmostEqual(x, y)

    def test_loop_blend_closes_rotation_and_height(self):
        q = [retarget.IDENTITY, (0, 0, math.sin(.3), math.cos(.3)),
             (0, 0, math.sin(.6), math.cos(.6)), (0, 0, math.sin(.9), math.cos(.9))]
        rotations = {"hips": q}
        hips = [(0, 1, 0), (0, .9, 0), (0, .8, 0), (0, .7, 0)]
        retarget.close_loop(rotations, hips, 3)
        self.assertAlmostEqual(retarget.seam_angle(q[0], q[-1]), 0, places=5)
        self.assertEqual(hips[0], hips[-1])
        self.assertEqual(q[0], retarget.IDENTITY)
        with self.assertRaises(ValueError):
            retarget.close_loop(rotations, hips, 1)

    def test_original_rig_and_real_crawl_produce_finite_closed_motion(self):
        doc = retarget.verify_crew()
        with zipfile.ZipFile(retarget.ROOT/"content/ship-art/characters/accad-female1-source.zip") as archive:
            bones, step, frames = source.parse(archive.read("Female1_A11_CrawlForward.bvh"))
        q, roots = source.poses(bones, frames)
        tracks, hips = retarget.retarget(bones, q, roots, doc, 1)
        self.assertGreater(max(retarget.seam_angle(v[0], v[-1]) for v in tracks.values()), 1)
        retarget.close_loop(tracks, hips, 30)
        self.assertLess(max(retarget.seam_angle(v[0], v[-1]) for v in tracks.values()), .001)
        self.assertTrue(all(abs(sum(x*x for x in v)-1)<1e-8 for values in tracks.values() for v in values))
        diagnostics = retarget.diagnostics(doc, tracks, hips, step)
        self.assertEqual(diagnostics["frame_count"], len(frames))
        self.assertTrue(math.isfinite(diagnostics["foot_joint_proxies"]["foot_l"]["minimum_y_m"]))


if __name__ == "__main__":
    unittest.main()

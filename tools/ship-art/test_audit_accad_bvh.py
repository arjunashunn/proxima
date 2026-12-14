import importlib.util
from pathlib import Path
import unittest


spec = importlib.util.spec_from_file_location("accad_audit", Path(__file__).with_name("audit_accad_bvh.py"))
audit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)


class BVHPreflightTests(unittest.TestCase):
    def setUp(self):
        self.valid = (
            b"HIERARCHY\nROOT Hips\n{\nCHANNELS 3 Xposition Yposition Zposition\n}\n"
            b"MOTION\nFrames: 2\nFrame Time: 0.1\n0 1 2\n3 4 5\n"
        )

    def test_reads_skeleton_and_frame_counts(self):
        self.assertEqual(audit.inspect_bvh(self.valid), (("Hips",), 3, 2, 0.1))

    def test_rejects_bad_frames_and_hash(self):
        for data in (
            self.valid.replace(b"3 4 5", b"3 nan 5"),
            self.valid.replace(b"3 4 5", b"3 4"),
            self.valid.replace(b"Frames: 2", b"Frames: 3"),
        ):
            with self.subTest(data=data), self.assertRaises(ValueError):
                audit.inspect_bvh(data)
        with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
            audit.inspect_archive(b"not the approved archive")


if __name__ == "__main__":
    unittest.main()

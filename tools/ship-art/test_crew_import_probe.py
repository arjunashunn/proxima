import unittest
from unittest import mock
import crew_import_probe as probe


class CrewProbePreflightTests(unittest.TestCase):
    def test_locked_sources(self):
        self.assertEqual(probe.verify_sources()["status"], "rejected-draft-not-for-game")

    def test_rejects_source_drift(self):
        with mock.patch.object(probe.hashlib, "sha256") as sha:
            sha.return_value.hexdigest.return_value = "0" * 64
            with self.assertRaisesRegex(RuntimeError, "digest mismatch"):
                probe.verify_sources()

    def test_rejects_project_outside_selected_sandbox(self):
        sandbox = probe.ROOT / "tools" / "first-raid-level" / "editor-sandbox" / "crew-study"
        self.assertEqual(probe.verify_project(sandbox, str(sandbox)), sandbox.resolve())
        with self.assertRaisesRegex(RuntimeError, "sandbox"):
            probe.verify_project(probe.ROOT, str(probe.ROOT))
        with self.assertRaisesRegex(RuntimeError, "sandbox"):
            probe.verify_project(sandbox, None)
        with self.assertRaisesRegex(RuntimeError, "sandbox"):
            probe.verify_project(probe.ROOT, str(sandbox))


if __name__ == "__main__":
    unittest.main()

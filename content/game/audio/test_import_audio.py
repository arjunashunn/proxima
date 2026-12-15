import copy
import importlib.util
import json
from pathlib import Path
import types
import unittest

ROOT = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("proxima_audio_import", ROOT / "import_audio.py")
contract = importlib.util.module_from_spec(spec)
spec.loader.exec_module(contract)


class ImportContractTests(unittest.TestCase):
    def setUp(self):
        self.manifest = json.loads((ROOT / "manifest.json").read_text(encoding="utf-8"))

    def test_source_preflight_and_tampering(self):
        self.assertEqual(len(contract.validate_sources(self.manifest)), len(contract.EVENTS))
        for field, value in (("file", "../outside.wav"), ("sha256", "0" * 64),
                             ("unreal_object", "/Game/Wrong"), ("route", "World3D")):
            bad = copy.deepcopy(self.manifest)
            bad["assets"][0][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                contract.validate_sources(bad)

    def test_destination_collision_preflight(self):
        class FakeLibrary:
            @staticmethod
            def does_directory_exist(path):
                return True

            @staticmethod
            def list_assets(path, recursive, include_folder):
                return [contract.DEST.lower() + "/uiconfirm.uiconfirm"]

            @staticmethod
            def does_asset_exist(path):
                return False

        fake = types.SimpleNamespace(EditorAssetLibrary=FakeLibrary)
        with self.assertRaisesRegex(RuntimeError, "Refusing to overwrite"):
            contract.check_destination(fake, contract.PROJECT, self.manifest["assets"])
        FakeLibrary.list_assets = staticmethod(lambda *args: [])
        contract.check_destination(fake, contract.PROJECT, self.manifest["assets"])


if __name__ == "__main__":
    unittest.main()

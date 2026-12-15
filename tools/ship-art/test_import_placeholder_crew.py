import json
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import import_placeholder_crew as probe


class Asset:
    def __init__(self, path, skeleton=None):
        self.path = path
        self.skeleton = skeleton

    def get_path_name(self):
        return self.path

    def get_name(self):
        return self.path.rsplit(".", 1)[-1]

    def get_editor_property(self, name):
        assert name == "skeleton"
        return self.skeleton

    def get_class(self):
        return SimpleNamespace(get_name=lambda: type(self).__name__)


class Mesh(Asset):
    def get_bounds(self):
        return SimpleNamespace(origin=SimpleNamespace(x=0, y=0, z=90),
                               box_extent=SimpleNamespace(x=30, y=20, z=90))


class Animation(Asset):
    def get_play_length(self):
        return 1.0


def fixture(role="civilian"):
    folder = probe.DESTINATION + "/" + role + "/"
    def path(name):
        return folder + name + "." + name
    skeleton = Asset(path("Skeleton"))
    assets = [skeleton, Mesh(path("Mesh"), skeleton)]
    assets += [Animation(path("Crew_" + name), skeleton) for name in probe.CLIPS]
    lookup = {asset.path: asset for asset in assets}
    unreal = SimpleNamespace(SkeletalMesh=Mesh, AnimSequence=Animation,
                             EditorAssetLibrary=SimpleNamespace(load_asset=lookup.get))
    return unreal, assets, lookup


class PlaceholderImportTests(unittest.TestCase):
    def test_locked_original_source(self):
        self.assertEqual(probe.crew_import_probe.verify_sources()["status"],
                         "rejected-draft-not-for-game")

    def test_all_clips_for_both_roles(self):
        for role in probe.ROLES:
            unreal, assets, _ = fixture(role)
            loaded, result = probe.inspect_role(unreal, role, [a.path for a in assets])
            self.assertEqual(len(loaded), len(assets))
            self.assertEqual(set(result["clips"]), set(probe.CLIPS))
            self.assertTrue(result["mesh"].startswith(probe.DESTINATION + "/" + role))

    def test_missing_duplicate_and_wrong_skeleton_rejected(self):
        unreal, assets, lookup = fixture()
        with self.assertRaisesRegex(RuntimeError, "missing clips"):
            probe.inspect_role(unreal, "civilian", [a.path for a in assets[:-1]])
        duplicate = Animation(probe.DESTINATION + "/civilian/Other_idle_breath.Other_idle_breath",
                              assets[0])
        lookup[duplicate.path] = duplicate
        with self.assertRaisesRegex(RuntimeError, "duplicate animation"):
            probe.inspect_role(unreal, "civilian", [a.path for a in assets + [duplicate]])
        assets[-1].skeleton = Asset(probe.DESTINATION + "/civilian/Other.Other")
        with self.assertRaisesRegex(RuntimeError, "incompatible animation skeleton"):
            probe.inspect_role(unreal, "civilian", [a.path for a in assets])

    def test_external_asset_and_invalid_duration_rejected(self):
        unreal, assets, _ = fixture()
        with self.assertRaisesRegex(RuntimeError, "unexpected imported paths"):
            probe.inspect_role(unreal, "civilian", [a.path for a in assets] + ["/Game/Existing.Existing"])
        assets[-1].get_play_length = lambda: float("nan")
        with self.assertRaisesRegex(RuntimeError, "invalid animation duration"):
            probe.inspect_role(unreal, "civilian", [a.path for a in assets])

    def test_project_boundary_and_content_only_preflight(self):
        project = (probe.SANDBOX / "fresh").resolve()
        with self.assertRaisesRegex(RuntimeError, "disposable"):
            probe.verify_project(probe.ROOT, str(probe.ROOT))
        with self.assertRaisesRegex(RuntimeError, "disposable"):
            probe.verify_project(project, None)
        descriptor = project / "Sandbox.uproject"
        with mock.patch.object(Path, "glob", return_value=[descriptor]), \
             mock.patch.object(Path, "read_text", return_value=json.dumps({"Modules": [{"Name": "Game"}]})):
            with self.assertRaisesRegex(RuntimeError, "content-only"):
                probe.verify_project(project, str(project))
        with mock.patch.object(Path, "glob", return_value=[descriptor]), \
             mock.patch.object(Path, "read_text", return_value="{}"), \
             mock.patch.object(Path, "exists", return_value=False), \
             mock.patch.object(Path, "is_symlink", return_value=False):
            self.assertEqual(probe.verify_project(project, str(project)), project)
        with mock.patch.object(Path, "is_symlink", return_value=True):
            with self.assertRaisesRegex(RuntimeError, "root cannot"):
                probe.verify_project(project, str(project))
        with mock.patch.object(Path, "glob", return_value=[descriptor]), \
             mock.patch.object(Path, "read_text", return_value="{}"), \
             mock.patch.object(Path, "is_symlink", return_value=False), \
             mock.patch.object(Path, "exists", autospec=True,
                               side_effect=lambda path: path.name == "Content"), \
             mock.patch.object(Path, "is_dir", return_value=True), \
             mock.patch.object(Path, "iterdir", return_value=iter([project / "Content" / "existing.uasset"])):
            with self.assertRaisesRegex(RuntimeError, "Content must be empty"):
                probe.verify_project(project, str(project))

    def test_import_saves_only_after_both_roles_pass(self):
        project = (probe.SANDBOX / "fresh").resolve()
        all_assets = {}
        role_paths = {}
        for role in probe.ROLES:
            _, assets, lookup = fixture(role)
            all_assets.update(lookup)
            role_paths[role] = list(lookup)

        class Task:
            def __init__(self):
                self.properties = {}

            def set_editor_property(self, key, value):
                self.properties[key] = value

            def get_editor_property(self, key):
                return self.properties[key]

        class FakeLibrary:
            inventory = []
            saved = []

            @staticmethod
            def does_directory_exist(_):
                return False

            @staticmethod
            def list_assets(*args, **kwargs):
                return FakeLibrary.inventory

            @staticmethod
            def load_asset(path):
                return all_assets.get(path)

            @staticmethod
            def save_loaded_asset(asset, **kwargs):
                FakeLibrary.saved.append(asset.path)
                return True

        def import_tasks(tasks):
            task = tasks[0]
            role = task.properties["destination_path"].rsplit("/", 1)[-1]
            self.assertFalse(task.properties["replace_existing"])
            self.assertFalse(task.properties["save"])
            task.properties["imported_object_paths"] = role_paths[role]
            FakeLibrary.inventory += role_paths[role]

        unreal = SimpleNamespace(Paths=SimpleNamespace(project_dir=lambda: str(project)),
                                 AssetImportTask=Task, SkeletalMesh=Mesh, AnimSequence=Animation,
                                 EditorAssetLibrary=FakeLibrary,
                                 AssetToolsHelpers=SimpleNamespace(
                                     get_asset_tools=lambda: SimpleNamespace(import_asset_tasks=import_tasks)),
                                 log_warning=lambda _: None)
        with mock.patch.dict(sys.modules, {"unreal": unreal}), \
             mock.patch.object(probe.crew_import_probe, "verify_sources", return_value={"files": {}}), \
             mock.patch.object(probe, "verify_project", return_value=project), \
             mock.patch.object(Path, "exists", return_value=False), \
             mock.patch.object(Path, "open", mock.mock_open()), \
             mock.patch.object(Path, "write_text") as write:
            role_paths["guard"].pop()
            with self.assertRaisesRegex(RuntimeError, "missing clips"):
                probe.run()
            self.assertEqual(FakeLibrary.saved, [])
            write.assert_not_called()
            role_paths["guard"] = list(fixture("guard")[2])
            FakeLibrary.inventory = []
            probe.run()
            self.assertEqual(set(FakeLibrary.saved), set(all_assets))
            self.assertEqual(json.loads(write.call_args.args[0])["status"],
                             "placeholder-sandbox-only-not-gameplay-approved")


if __name__ == "__main__":
    unittest.main()

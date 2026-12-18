"""Offline unit tests validating rig-manifest.json and tools/ship-art/rig_helios_characters.py.

Run with UE bundled Python:
    UnrealEngine\\Engine\\Binaries\\ThirdParty\\Python3\\Win64\\python.exe -m unittest tools\\ship-art\\test_rig_manifest.py -v
"""
from __future__ import annotations

import ast
import json
import math
import py_compile
import shutil
import sys
import types
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
MANIFEST_PATH = PROJECT_ROOT / "content" / "ship-art" / "characters" / "rig-manifest.json"
RIG_SCRIPT_PATH = HERE / "rig_helios_characters.py"
CONTENT_DIR = PROJECT_ROOT / "Content"

if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import rig_helios_characters as rigger  # noqa: E402


# ---------------------------------------------------------------------------
# Lightweight Mock UE 5.8 Module for End-to-End Offline Testing
# ---------------------------------------------------------------------------
class _PropObj:
    def __init__(self, path_name: str = "", **props):
        self._path_name = path_name
        self._props = dict(props)
        self.modified = 0

    def get_path_name(self) -> str:
        return self._path_name

    def modify(self, always_mark_dirty: bool = True) -> bool:
        self.modified += 1
        return True

    def get_editor_property(self, name: str):
        if name not in self._props:
            raise KeyError(f"Missing property {name!r} on {self._path_name}")
        return self._props[name]

    def set_editor_property(self, name: str, value) -> None:
        self._props[name] = value


class _FakeVector:
    def __init__(self, x: float = 0.0, y: float = 0.0, z: float = 0.0):
        self.x, self.y, self.z = float(x), float(y), float(z)


class _FakeRotator:
    def __init__(self, roll: float = 0.0, pitch: float = 0.0, yaw: float = 0.0):
        self.roll, self.pitch, self.yaw = float(roll), float(pitch), float(yaw)


class _FakeSkeletalMeshSocket(_PropObj):
    def __init__(self, outer=None):
        super().__init__(
            path_name="SkeletalMeshSocket",
            socket_name="",
            bone_name="",
            relative_location=_FakeVector(),
            relative_rotation=_FakeRotator(),
            relative_scale=_FakeVector(1.0, 1.0, 1.0),
            force_always_animated=True,
        )
        self.outer = outer


class _FakeStaticMeshSocket(_PropObj):
    def __init__(self, outer=None):
        super().__init__(
            path_name="StaticMeshSocket",
            socket_name="",
            relative_location=_FakeVector(),
            relative_rotation=_FakeRotator(),
            relative_scale=_FakeVector(1.0, 1.0, 1.0),
        )
        self.outer = outer


class _FakeSkeleton(_PropObj):
    def __init__(self, path_name: str, bones: dict[str, str | None]):
        super().__init__(path_name=path_name, sockets=[])
        self.bones = dict(bones)


class _FakeSkeletalMesh(_PropObj):
    def __init__(self, path_name: str, skeleton: _FakeSkeleton, physics_asset=None, lod_count: int = 4):
        super().__init__(
            path_name=path_name,
            skeleton=skeleton,
            physics_asset=physics_asset,
            sockets=[],
        )
        self.lod_count = lod_count

    def find_socket(self, socket_name: str):
        for sock in self._props.get("sockets", []):
            if str(sock.get_editor_property("socket_name")) == socket_name:
                return sock
        skel = self._props.get("skeleton")
        if skel is not None:
            for sock in skel.get_editor_property("sockets"):
                if str(sock.get_editor_property("socket_name")) == socket_name:
                    return sock
        return None


class _FakeStaticMesh(_PropObj):
    def __init__(self, path_name: str, min_z: float = 0.0):
        super().__init__(path_name=path_name, sockets=[])
        self._bb = types.SimpleNamespace(
            min=_FakeVector(-50.0, -25.0, min_z),
            max=_FakeVector(55.0, 25.0, 95.0),
        )

    def get_bounding_box(self):
        return self._bb


class _FakeAnimSequence(_PropObj):
    def __init__(self, path_name: str, skeleton: _FakeSkeleton, length: float = 1.2):
        super().__init__(path_name=path_name, skeleton=skeleton)
        self._length = length

    def get_play_length(self) -> float:
        return self._length


class _FakeAnimBlueprint(_PropObj):
    def __init__(self, path_name: str, skeleton: _FakeSkeleton):
        super().__init__(path_name=path_name, target_skeleton=skeleton)


class _FakeBlendParameter(_PropObj):
    def __init__(self):
        super().__init__(
            display_name="None",
            min=0.0,
            max=100.0,
            grid_num=4,
            wrap_input=False,
        )


class _FakeBlendSample(_PropObj):
    def __init__(self):
        super().__init__(animation=None, sample_value=_FakeVector(), rate_scale=1.0)


class _FakeBlendSpace(_PropObj):
    def __init__(self, path_name: str, skeleton: _FakeSkeleton | None = None):
        super().__init__(
            path_name=path_name,
            skeleton=skeleton,
            blend_parameters=[_FakeBlendParameter(), _FakeBlendParameter(), _FakeBlendParameter()],
            sample_data=[],
        )


class _FakeAnimMontage(_PropObj):
    def __init__(self, path_name: str, skeleton: _FakeSkeleton | None = None, source_animation=None):
        super().__init__(
            path_name=path_name,
            skeleton=skeleton,
            source_animation=source_animation,
        )


class _FakeIKRigDefinition(_PropObj):
    def __init__(self, path_name: str):
        super().__init__(path_name=path_name)
        self.skeletal_mesh = None
        self.retarget_root = None
        self.chains: list[types.SimpleNamespace] = []


class _FakeIKRetargeter(_PropObj):
    def __init__(self, path_name: str):
        super().__init__(path_name=path_name)
        self.ik_rigs: dict[str, object] = {}
        self.preview_meshes: dict[str, object] = {}
        self.default_ops_added = False
        self.assigned_ops: list[tuple[str, object]] = []


def _build_fake_unreal(manifest: dict, include_ik_rig: bool = True):
    assets: dict[str, object] = {}
    dirs: set[str] = set()
    logs: list[str] = []

    def _reg(pkg: str, obj: object):
        obj_path = rigger._object_path(pkg)
        assets[obj_path] = obj
        dirs.add(pkg.rsplit("/", 1)[0])
        return obj

    canonical = manifest["canonical_rig"]
    sk_mannequin = _reg(
        canonical["skeleton"],
        _FakeSkeleton(rigger._object_path(canonical["skeleton"]), canonical["bone_hierarchy_contract"]),
    )
    # Seed a built-in Epic socket to verify we preserve it untouched
    builtin_sock = _FakeSkeletalMeshSocket(sk_mannequin)
    builtin_sock.set_editor_property("socket_name", "HandGrip_R")
    builtin_sock.set_editor_property("bone_name", "hand_r")
    sk_mannequin.set_editor_property("sockets", [builtin_sock])

    pa_mannequin = _reg(canonical["physics_asset"], _PropObj(rigger._object_path(canonical["physics_asset"])))

    for mspec in canonical["skeletal_meshes"].values():
        _reg(
            mspec["package"],
            _FakeSkeletalMesh(rigger._object_path(mspec["package"]), sk_mannequin, physics_asset=pa_mannequin, lod_count=4),
        )

    for fspec in manifest["factions"]:
        _reg(fspec["primary_material"], _PropObj(rigger._object_path(fspec["primary_material"])))
        for vmat in fspec.get("variant_materials", []):
            _reg(vmat, _PropObj(rigger._object_path(vmat)))
        wmesh = fspec.get("default_weapon_mesh")
        if wmesh:
            _reg(wmesh, _FakeStaticMesh(rigger._object_path(wmesh)))

    for dspec in manifest.get("quadruped_drones", []):
        _reg(dspec["package"], _FakeStaticMesh(rigger._object_path(dspec["package"]), min_z=0.0))
        _reg(dspec["primary_material"], _PropObj(rigger._object_path(dspec["primary_material"])))

    for pkg in rigger._collect_existing_anim_packages(manifest):
        obj_path = rigger._object_path(pkg)
        if "/ABP_" in pkg:
            _reg(pkg, _FakeAnimBlueprint(obj_path, sk_mannequin))
        elif "/BS_" in pkg or "/AO_" in pkg:
            _reg(pkg, _FakeBlendSpace(obj_path, sk_mannequin))
        elif pkg.endswith("_Montage"):
            _reg(pkg, _FakeAnimMontage(obj_path, sk_mannequin))
        else:
            _reg(pkg, _FakeAnimSequence(obj_path, sk_mannequin, length=1.0))

    proto_bones = {b: ("root" if b != "root" else None) for b in manifest["prototype_characters"]["prototype_bones"]}
    for entry in manifest["prototype_characters"]["assets"]:
        pskel = _reg(entry["skeleton"], _FakeSkeleton(rigger._object_path(entry["skeleton"]), proto_bones))
        _reg(entry["skeletal_mesh"], _FakeSkeletalMesh(rigger._object_path(entry["skeletal_mesh"]), pskel, lod_count=1))
        _reg(entry["anim_sequence"], _FakeAnimSequence(rigger._object_path(entry["anim_sequence"]), pskel, length=1.0))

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

    class BlendSpaceFactoryNew(_PropObj):
        def __init__(self):
            super().__init__(target_skeleton=None, preview_skeletal_mesh=None)

    class AnimMontageFactory(_PropObj):
        def __init__(self):
            super().__init__(target_skeleton=None, source_animation=None, preview_skeletal_mesh=None)

    class IKRetargetFactory(_PropObj):
        def __init__(self):
            super().__init__()

    class _AssetTools:
        @staticmethod
        def create_asset(name: str, folder: str, asset_class, factory):
            pkg = f"{folder.rstrip('/')}/{name}"
            obj_path = rigger._object_path(pkg)
            if asset_class is _FakeBlendSpace:
                obj = _FakeBlendSpace(obj_path, skeleton=factory.get_editor_property("target_skeleton"))
            elif asset_class is _FakeAnimMontage:
                obj = _FakeAnimMontage(
                    obj_path,
                    skeleton=factory.get_editor_property("target_skeleton"),
                    source_animation=factory.get_editor_property("source_animation"),
                )
            elif asset_class is _FakeIKRetargeter:
                obj = _FakeIKRetargeter(obj_path)
            else:
                obj = asset_class(obj_path)
            assets[obj_path] = obj
            dirs.add(folder)
            return obj

    class AssetToolsHelpers:
        @staticmethod
        def get_asset_tools():
            return _AssetTools()

    class SkeletalMeshEditorSubsystem:
        @staticmethod
        def get_bone_parent(mesh: _FakeSkeletalMesh, bone_name: str) -> str:
            skel = mesh.get_editor_property("skeleton")
            parent = skel.bones.get(bone_name)
            return "None" if parent is None else parent

        @staticmethod
        def is_physics_asset_compatible(mesh: _FakeSkeletalMesh, pa) -> bool:
            return pa is not None

        @staticmethod
        def assign_physics_asset(mesh: _FakeSkeletalMesh, pa) -> bool:
            mesh.set_editor_property("physics_asset", pa)
            return True

        @staticmethod
        def get_lod_count(mesh: _FakeSkeletalMesh) -> int:
            return mesh.lod_count

    mod = types.SimpleNamespace(
        Vector=_FakeVector,
        Rotator=_FakeRotator,
        SkeletalMeshSocket=_FakeSkeletalMeshSocket,
        StaticMeshSocket=_FakeStaticMeshSocket,
        BlendSpace=_FakeBlendSpace,
        BlendSample=_FakeBlendSample,
        BlendSpaceFactoryNew=BlendSpaceFactoryNew,
        AnimMontage=_FakeAnimMontage,
        AnimMontageFactory=AnimMontageFactory,
        EditorAssetLibrary=EditorAssetLibrary,
        AssetToolsHelpers=AssetToolsHelpers,
        SkeletalMeshEditorSubsystem=SkeletalMeshEditorSubsystem,
        new_object=lambda cls, outer=None: cls(outer=outer),
        log=lambda msg: logs.append(f"LOG: {msg}"),
        log_warning=lambda msg: logs.append(f"WARN: {msg}"),
        log_error=lambda msg: logs.append(f"ERR: {msg}"),
        Paths=types.SimpleNamespace(project_dir=lambda: str(PROJECT_ROOT)),
        _assets=assets,
        _logs=logs,
    )

    if include_ik_rig:
        class IKRigDefinitionFactory:
            @staticmethod
            def create_new_ik_rig_asset(folder: str, name: str):
                pkg = f"{folder.rstrip('/')}/{name}"
                obj = _FakeIKRigDefinition(rigger._object_path(pkg))
                assets[obj.get_path_name()] = obj
                dirs.add(folder)
                return obj

        class _IKRigCtrl:
            def __init__(self, rig: _FakeIKRigDefinition):
                self._rig = rig

            def set_skeletal_mesh(self, mesh):
                self._rig.skeletal_mesh = mesh
                return True

            def set_retarget_root(self, bone: str):
                self._rig.retarget_root = bone
                return True

            def get_retarget_chains(self):
                return list(self._rig.chains)

            def add_retarget_chain(self, name: str, start: str, end: str, goal: str):
                self._rig.chains.append(types.SimpleNamespace(chain_name=name, start=start, end=end, goal=goal))
                return name

        class IKRigController:
            @staticmethod
            def get_controller(rig: _FakeIKRigDefinition):
                return _IKRigCtrl(rig)

        class _IKRetCtrl:
            def __init__(self, ret: _FakeIKRetargeter):
                self._ret = ret

            def set_ik_rig(self, side: str, rig):
                self._ret.ik_rigs[side] = rig

            def set_preview_mesh(self, side: str, mesh):
                self._ret.preview_meshes[side] = mesh

            def add_default_ops(self):
                self._ret.default_ops_added = True

            def assign_ik_rig_to_all_ops(self, side: str, rig):
                self._ret.assigned_ops.append((side, rig))

        class IKRetargeterController:
            @staticmethod
            def get_controller(ret: _FakeIKRetargeter):
                return _IKRetCtrl(ret)

        mod.IKRigDefinitionFactory = IKRigDefinitionFactory
        mod.IKRigController = IKRigController
        mod.IKRetargetFactory = IKRetargetFactory
        mod.IKRetargeterController = IKRetargeterController
        mod.IKRetargeter = _FakeIKRetargeter
        mod.RetargetSourceOrTarget = types.SimpleNamespace(SOURCE="Source", TARGET="Target")

    return mod


# ---------------------------------------------------------------------------
# Test Cases
# ---------------------------------------------------------------------------
class RigManifestAndScriptTests(unittest.TestCase):
    def setUp(self) -> None:
        self.manifest = rigger.load_manifest(MANIFEST_PATH)
        self.test_scratch = PROJECT_ROOT / "Saved" / "_test_rig_manifest_scratch"
        if self.test_scratch.exists():
            shutil.rmtree(self.test_scratch)
        self.test_scratch.mkdir(parents=True, exist_ok=True)

    def tearDown(self) -> None:
        if self.test_scratch.exists():
            shutil.rmtree(self.test_scratch)

    def test_rig_script_syntax_and_no_tmp_paths(self) -> None:
        py_compile.compile(str(RIG_SCRIPT_PATH), doraise=True)
        source = RIG_SCRIPT_PATH.read_text(encoding="utf-8")
        tree = ast.parse(source, filename=str(RIG_SCRIPT_PATH))
        func_names = {node.name for node in tree.body if isinstance(node, ast.FunctionDef)}
        self.assertTrue(
            {
                "load_manifest",
                "configure_mannequin_sockets",
                "configure_factions_and_drones",
                "verify_and_build_animations",
                "audit_prototype_characters_and_ik_retargeter",
                "run",
                "main",
            }.issubset(func_names)
        )
        self.assertNotIn("/tmp/", source)

    def test_manifest_sockets_contract(self) -> None:
        sockets = self.manifest["sockets"]
        names = [s["name"] for s in sockets]
        self.assertEqual(len(names), len(set(names)), "Duplicate socket names in rig-manifest.json")
        for req in rigger.REQUIRED_CANONICAL_SOCKETS:
            self.assertIn(req, names, f"Missing required socket {req}")

        valid_bones = set(self.manifest["canonical_rig"]["bone_hierarchy_contract"].keys())
        for sock in sockets:
            self.assertIn(sock["bone_name"], valid_bones, f"Unknown parent bone on socket {sock['name']}")
            for vec_key in ("relative_location", "relative_rotation", "relative_scale"):
                vec = sock[vec_key]
                self.assertEqual(len(vec), 3, f"{sock['name']}.{vec_key} must have 3 elements")
                self.assertTrue(all(math.isfinite(float(v)) for v in vec))
            self.assertTrue(all(float(v) > 0.0 for v in sock["relative_scale"]))

    def test_manifest_six_factions_and_nine_anim_states(self) -> None:
        faction_ids = [f["faction_id"] for f in self.manifest["factions"]]
        self.assertEqual(
            set(faction_ids),
            {"player_operator", "security", "civilians", "scavengers", "rebels", "elite_units"},
        )
        states = set(self.manifest["animation_contracts"]["state_mappings"].keys())
        self.assertEqual(
            states,
            {"Idle", "Walk", "Run", "Crouch", "Prone", "Fire", "Reload", "HitReact", "Death"},
        )

    def test_manifest_existing_content_uassets_exist_on_disk(self) -> None:
        def _uasset(pkg: str) -> Path:
            self.assertTrue(pkg.startswith("/Game/"), f"Unexpected package path: {pkg}")
            return CONTENT_DIR / (pkg[len("/Game/"):] + ".uasset")

        canonical = self.manifest["canonical_rig"]
        must_exist: set[str] = {
            canonical["skeleton"],
            canonical["physics_asset"],
            canonical["material_parent"],
            *canonical["control_rigs"].values(),
            *(m["package"] for m in canonical["skeletal_meshes"].values()),
            *(f["primary_material"] for f in self.manifest["factions"]),
            *(d["package"] for d in self.manifest["quadruped_drones"]),
            *(d["primary_material"] for d in self.manifest["quadruped_drones"]),
            *rigger._collect_existing_anim_packages(self.manifest),
        }
        for f in self.manifest["factions"]:
            must_exist.update(f.get("variant_materials", []))
            if f.get("default_weapon_mesh"):
                must_exist.add(f["default_weapon_mesh"])
        for entry in self.manifest["prototype_characters"]["assets"]:
            must_exist.update((entry["skeletal_mesh"], entry["skeleton"], entry["anim_sequence"]))

        missing = sorted(pkg for pkg in must_exist if not _uasset(pkg).is_file())
        self.assertEqual(missing, [], f"Referenced existing .uasset files missing on disk: {missing}")

    def test_end_to_end_run_and_idempotency_with_ik_rig(self) -> None:
        fake_ue = _build_fake_unreal(self.manifest, include_ik_rig=True)

        report_1 = rigger.run(
            unreal_module=fake_ue,
            project_dir_override=self.test_scratch,
            manifest_path_override=MANIFEST_PATH,
        )
        self.assertEqual(report_1["status"], "ok", f"Errors: {report_1['errors']}")
        self.assertEqual(report_1["summary"]["sockets_configured"], 6)
        self.assertEqual(report_1["summary"]["factions_verified"], 6)
        self.assertEqual(report_1["summary"]["drones_verified"], 3)
        self.assertEqual(report_1["ik_retargeter"]["status"], "ok")
        self.assertEqual(report_1["generated_anim_assets"]["BS_Rifle_Idle_Walk_Run"]["sample_count"], 21)
        self.assertEqual(report_1["generated_anim_assets"]["BS_Pistol_Idle_Walk_Run"]["sample_count"], 21)
        self.assertEqual(report_1["generated_anim_assets"]["MM_Rifle_Fire_Montage"]["status"], "ok")

        sk_mannequin = fake_ue._assets[rigger._object_path(self.manifest["canonical_rig"]["skeleton"])]
        # 1 pre-existing Epic socket (HandGrip_R) + 6 canonical Helios sockets = 7
        self.assertEqual(len(sk_mannequin.get_editor_property("sockets")), 7)

        # Verify report file was persisted
        report_file = self.test_scratch / rigger.REPORT_REL_PATH
        self.assertTrue(report_file.is_file())
        persisted = json.loads(report_file.read_text(encoding="utf-8"))
        self.assertEqual(persisted["status"], "ok")

        # Second run must be strictly idempotent: no duplicate sockets, updated cleanly
        report_2 = rigger.run(
            unreal_module=fake_ue,
            project_dir_override=self.test_scratch,
            manifest_path_override=MANIFEST_PATH,
        )
        self.assertEqual(report_2["status"], "ok", f"Second-run errors: {report_2['errors']}")
        self.assertEqual(len(sk_mannequin.get_editor_property("sockets")), 7)
        for sname in rigger.REQUIRED_CANONICAL_SOCKETS:
            self.assertEqual(report_2["sockets"][sname]["action"], "updated")
            self.assertTrue(report_2["sockets"][sname]["inherited_by"]["manny"]["ok"])
            self.assertTrue(report_2["sockets"][sname]["inherited_by"]["quinn"]["ok"])

    def test_safe_fallback_when_ik_rig_api_unavailable(self) -> None:
        fake_ue = _build_fake_unreal(self.manifest, include_ik_rig=False)
        report = rigger.run(
            unreal_module=fake_ue,
            project_dir_override=self.test_scratch,
            manifest_path_override=MANIFEST_PATH,
        )
        self.assertEqual(report["status"], "ok", f"Errors: {report['errors']}")
        self.assertEqual(report["ik_retargeter"]["status"], "skipped_api_unavailable")
        for role in ("Player", "Enemy", "Civilian"):
            self.assertFalse(report["prototype_characters"][role]["retargeted_to_mannequin"])
            self.assertTrue(report["prototype_characters"][role]["needs_ik_retargeter"])


if __name__ == "__main__":
    unittest.main()

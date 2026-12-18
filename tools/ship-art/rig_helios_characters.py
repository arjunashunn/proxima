"""Standalone, idempotent UE 5.8 Editor Python rigging & verification script for Helios Arc characters.

Run inside UnrealEditor-Cmd with -ExecutePythonScript=... (never system Python):
    UnrealEngine\\Engine\\Binaries\\Win64\\UnrealEditor-Cmd.exe ^
        proxima.uproject -ExecutePythonScript=tools/ship-art/rig_helios_characters.py ^
        -unattended -nop4 -nosplash -NullRHI

Performs four idempotent stages driven by content/ship-art/characters/rig-manifest.json:
  Step 1: Add/update 6 canonical tactical sockets on SK_Mannequin and verify inheritance
          on SKM_Manny_Simple & SKM_Quinn_Simple:
            - hand_r_weapon, hand_r_pistol, spine_03_holster,
              head_helmet, spine_03_armor, head_headset
  Step 2: Verify/configure SkeletalMesh, MaterialInstance, PhysicsAsset (PA_Mannequin),
          and LOD contracts for all 6 Helios Arc humanoid factions (Player Operator,
          Security, Civilians, Scavengers, Rebels, Elite Units) plus StaticMesh sockets
          on the 3 Quadruped Drones (QD-1 Watcher, QD-2 Warden, QD-3 Carrier).
  Step 3: Verify skeleton compatibility for ABP_Unarmed and all Rifle/Pistol/Unarmed/
          HitReact/Death AnimSequences against SK_Mannequin; idempotently create/update
          BS_Rifle_Idle_Walk_Run, BS_Pistol_Idle_Walk_Run, and Rifle action montages
          (MM_Rifle_Fire_Montage, MM_Rifle_Reload_Montage, MM_Rifle_Equip_Montage), and
          emit the Guards / Bosses / Third-Person Operators animation reference table.
  Step 4: Audit PrototypeCharacters (SK_Player, SK_Enemy, SK_Civilian) skeletons against
          SK_Mannequin and create/verify the optional IKR_PrototypeToMannequin IK Rig /
          IKRetargeter bridge when UE 5.8 IKRigEditor Python APIs are available (with
          safe fallback if the plugin API is unavailable).

Writes Saved/Logs/character_rigging_report.json and exits non-zero on error.
"""
from __future__ import annotations

import json
import math
import sys
import traceback
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
DEFAULT_MANIFEST_PATH = PROJECT_ROOT / "content" / "ship-art" / "characters" / "rig-manifest.json"
REPORT_REL_PATH = Path("Saved") / "Logs" / "character_rigging_report.json"

REQUIRED_CANONICAL_SOCKETS = (
    "hand_r_weapon",
    "hand_r_pistol",
    "spine_03_holster",
    "head_helmet",
    "spine_03_armor",
    "head_headset",
)


def _object_path(package: str) -> str:
    if "." in package.rsplit("/", 1)[-1]:
        return package
    name = package.rsplit("/", 1)[-1]
    return f"{package}.{name}"


def _near(actual: float, expected: float, tol: float = 1e-3) -> bool:
    return math.isfinite(float(actual)) and abs(float(actual) - float(expected)) <= tol


def _try_get_prop(obj: Any, name: str, default: Any = None) -> Any:
    try:
        return obj.get_editor_property(name)
    except Exception:
        return default


def _try_set_prop(obj: Any, name: str, value: Any) -> bool:
    try:
        obj.set_editor_property(name, value)
        return True
    except Exception:
        return False


def _ensure_directory(unreal: Any, folder: str) -> None:
    if not unreal.EditorAssetLibrary.does_directory_exist(folder):
        unreal.EditorAssetLibrary.make_directory(folder)


def _load_asset(unreal: Any, package: str) -> Any:
    obj_path = _object_path(package)
    if not unreal.EditorAssetLibrary.does_asset_exist(obj_path):
        return None
    return unreal.EditorAssetLibrary.load_asset(obj_path)


def _save_asset(unreal: Any, asset: Any, package: str) -> None:
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"Failed to save asset: {package}")


def _new_object(unreal: Any, cls: Any, outer: Any) -> Any:
    if hasattr(unreal, "new_object"):
        return unreal.new_object(cls, outer=outer)
    return cls(outer=outer)


def _make_vector(unreal: Any, xyz: list[float]) -> Any:
    return unreal.Vector(float(xyz[0]), float(xyz[1]), float(xyz[2]))


def _make_rotator(unreal: Any, pyr: list[float]) -> Any:
    # Manifest stores [pitch, yaw, roll] in degrees; pass keyword args to avoid
    # UE Python's positional (roll, pitch, yaw) ordering trap.
    return unreal.Rotator(pitch=float(pyr[0]), yaw=float(pyr[1]), roll=float(pyr[2]))


def _same_asset(a: Any, b: Any) -> bool:
    if a is None or b is None:
        return False
    if a == b:
        return True
    try:
        return str(a.get_path_name()) == str(b.get_path_name())
    except Exception:
        return False


def _get_or_create_asset(unreal: Any, package: str, asset_class: Any, factory: Any) -> tuple[Any, bool]:
    folder, name = package.rsplit("/", 1)
    _ensure_directory(unreal, folder)
    obj_path = _object_path(package)
    if unreal.EditorAssetLibrary.does_asset_exist(obj_path):
        existing = unreal.EditorAssetLibrary.load_asset(obj_path)
        if existing and isinstance(existing, asset_class):
            return existing, False
        unreal.EditorAssetLibrary.delete_asset(obj_path)
    created = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, asset_class, factory
    )
    if not created or not isinstance(created, asset_class):
        raise RuntimeError(f"Could not create {asset_class} at {package}")
    return created, True


def load_manifest(manifest_path: Path = DEFAULT_MANIFEST_PATH) -> dict[str, Any]:
    if not manifest_path.is_file():
        raise FileNotFoundError(f"Missing rig manifest: {manifest_path}")
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    if data.get("schema_version") != 1:
        raise ValueError(f"Unsupported rig manifest schema_version: {data.get('schema_version')!r}")
    return data


# ---------------------------------------------------------------------------
# Step 1: Canonical Tactical Sockets on SK_Mannequin + Mesh Inheritance
# ---------------------------------------------------------------------------
def configure_mannequin_sockets(
    unreal: Any,
    manifest: dict[str, Any],
    report: dict[str, Any],
) -> tuple[Any, dict[str, Any]]:
    canonical = manifest["canonical_rig"]
    skel_pkg = canonical["skeleton"]
    skeleton = _load_asset(unreal, skel_pkg)
    if skeleton is None:
        raise RuntimeError(f"Canonical skeleton not found: {skel_pkg}")

    if hasattr(skeleton, "modify"):
        skeleton.modify()

    existing_sockets = list(_try_get_prop(skeleton, "sockets", []) or [])
    by_name: dict[str, Any] = {}
    for sock in existing_sockets:
        sname = str(_try_get_prop(sock, "socket_name", ""))
        if sname:
            by_name[sname.lower()] = sock

    updated_sockets = list(existing_sockets)
    manny_mesh = _load_asset(unreal, canonical["skeletal_meshes"]["manny"]["package"])
    skel_sub = getattr(unreal, "SkeletalMeshEditorSubsystem", None)
    for spec in manifest["sockets"]:
        sname = str(spec["name"])
        bone_name = str(spec["bone_name"])
        loc = _make_vector(unreal, spec["relative_location"])
        rot = _make_rotator(unreal, spec["relative_rotation"])
        scale = _make_vector(unreal, spec["relative_scale"])
        force_anim = bool(spec.get("force_always_animated", True))

        existing = by_name.get(sname.lower())
        if existing is not None:
            sock = existing
            action = "updated"
        else:
            sock = _new_object(unreal, unreal.SkeletalMeshSocket, skeleton)
            updated_sockets.append(sock)
            by_name[sname.lower()] = sock
            action = "created"

        if hasattr(sock, "modify"):
            sock.modify()
        name_set = _try_set_prop(sock, "socket_name", sname)
        bone_set = _try_set_prop(sock, "bone_name", bone_name)
        if not bone_set and manny_mesh is not None and hasattr(sock, "set_socket_parent"):
            try:
                sock.set_socket_parent(manny_mesh, bone_name)
                bone_set = True
            except Exception:
                pass
        if not name_set and manny_mesh is not None and skel_sub is not None and hasattr(skel_sub, "rename_socket"):
            try:
                cur_name = str(_try_get_prop(sock, "socket_name", ""))
                if cur_name and cur_name != sname:
                    skel_sub.rename_socket(manny_mesh, cur_name, sname)
                    name_set = True
            except Exception:
                pass
        _try_set_prop(sock, "relative_location", loc)
        _try_set_prop(sock, "relative_rotation", rot)
        _try_set_prop(sock, "relative_scale", scale)
        _try_set_prop(sock, "force_always_animated", force_anim)

        report["sockets"][sname] = {
            "action": action if (name_set and bone_set) else "manifest_documented_readonly_py",
            "skeleton": skel_pkg,
            "bone_name": bone_name,
            "relative_location": list(spec["relative_location"]),
            "relative_rotation": list(spec["relative_rotation"]),
            "relative_scale": list(spec["relative_scale"]),
            "force_always_animated": force_anim,
            "inherited_by": {},
            "status": "ok" if (name_set and bone_set) else "readonly_python_property",
        }

    _try_set_prop(skeleton, "sockets", updated_sockets)
    _save_asset(unreal, skeleton, skel_pkg)

    skel_subsystem = getattr(unreal, "SkeletalMeshEditorSubsystem", None)
    loaded_meshes: dict[str, Any] = {}
    for mesh_key, mesh_spec in canonical["skeletal_meshes"].items():
        mesh_pkg = mesh_spec["package"]
        mesh = _load_asset(unreal, mesh_pkg)
        if mesh is None:
            report["errors"].append({
                "step": "Step1_CanonicalSockets",
                "asset": mesh_pkg,
                "error": f"Canonical skeletal mesh missing: {mesh_pkg}",
            })
            continue

        loaded_meshes[mesh_pkg] = mesh
        mesh_skel = _try_get_prop(mesh, "skeleton")
        if not _same_asset(mesh_skel, skeleton):
            report["errors"].append({
                "step": "Step1_CanonicalSockets",
                "asset": mesh_pkg,
                "error": f"SkeletalMesh {mesh_pkg} skeleton mismatch (expected {skel_pkg})",
            })

        for spec in manifest["sockets"]:
            sname = str(spec["name"])
            expected_bone = str(spec["bone_name"])
            inherited_sock = mesh.find_socket(sname) if hasattr(mesh, "find_socket") else None
            bone_parent_ok = True
            if skel_subsystem is not None and hasattr(skel_subsystem, "get_bone_parent"):
                try:
                    parent_name = str(skel_subsystem.get_bone_parent(mesh, expected_bone))
                    bone_parent_ok = expected_bone == "root" or parent_name not in ("", "None")
                except Exception:
                    bone_parent_ok = True

            inherited_ok = (
                inherited_sock is not None
                and str(_try_get_prop(inherited_sock, "bone_name", "")) == expected_bone
                and bone_parent_ok
            )
            report["sockets"][sname]["inherited_by"][mesh_key] = {
                "mesh": mesh_pkg,
                "found": inherited_sock is not None,
                "bone_matches": (
                    inherited_sock is not None
                    and str(_try_get_prop(inherited_sock, "bone_name", "")) == expected_bone
                ),
                "bone_exists_on_mesh": bone_parent_ok,
                "ok": inherited_ok,
            }
            if not inherited_ok:
                report["sockets"][sname]["status"] = "failed"
                report["errors"].append({
                    "step": "Step1_CanonicalSockets",
                    "asset": mesh_pkg,
                    "error": f"Socket '{sname}' on bone '{expected_bone}' not cleanly inherited by {mesh_pkg}",
                })

    return skeleton, loaded_meshes


# ---------------------------------------------------------------------------
# Step 2: Faction Kits (Mesh / Material / PhysicsAsset / LOD) & Drone Sockets
# ---------------------------------------------------------------------------
def configure_factions_and_drones(
    unreal: Any,
    manifest: dict[str, Any],
    loaded_meshes: dict[str, Any],
    report: dict[str, Any],
) -> None:
    canonical = manifest["canonical_rig"]
    pa_pkg = canonical["physics_asset"]
    physics_asset = _load_asset(unreal, pa_pkg)
    if physics_asset is None:
        report["errors"].append({
            "step": "Step2_FactionsAndPhysics",
            "asset": pa_pkg,
            "error": f"Canonical PhysicsAsset missing: {pa_pkg}",
        })

    skel_subsystem = getattr(unreal, "SkeletalMeshEditorSubsystem", None)

    for mesh_key, mesh_spec in canonical["skeletal_meshes"].items():
        mesh_pkg = mesh_spec["package"]
        mesh = loaded_meshes.get(mesh_pkg) or _load_asset(unreal, mesh_pkg)
        if mesh is None:
            continue

        mesh_dirty = False
        pa_compatible = True
        if physics_asset is not None:
            if skel_subsystem is not None and hasattr(skel_subsystem, "is_physics_asset_compatible"):
                pa_compatible = bool(skel_subsystem.is_physics_asset_compatible(mesh, physics_asset))
            current_pa = _try_get_prop(mesh, "physics_asset")
            if not pa_compatible:
                report["errors"].append({
                    "step": "Step2_FactionsAndPhysics",
                    "asset": mesh_pkg,
                    "error": f"PhysicsAsset {pa_pkg} incompatible with {mesh_pkg}",
                })
            elif not _same_asset(current_pa, physics_asset):
                if skel_subsystem is not None and hasattr(skel_subsystem, "assign_physics_asset"):
                    assigned = bool(skel_subsystem.assign_physics_asset(mesh, physics_asset))
                else:
                    assigned = _try_set_prop(mesh, "physics_asset", physics_asset)
                if not assigned:
                    report["errors"].append({
                        "step": "Step2_FactionsAndPhysics",
                        "asset": mesh_pkg,
                        "error": f"Failed assigning PhysicsAsset {pa_pkg} to {mesh_pkg}",
                    })
                else:
                    mesh_dirty = True

        lod_count = 1
        if skel_subsystem is not None and hasattr(skel_subsystem, "get_lod_count"):
            lod_count = int(skel_subsystem.get_lod_count(mesh))
        min_lods = int(mesh_spec["lod_policy"]["min_lod_count"])
        if lod_count < min_lods:
            report["errors"].append({
                "step": "Step2_FactionsAndPhysics",
                "asset": mesh_pkg,
                "error": f"LOD count {lod_count} below minimum {min_lods} on {mesh_pkg}",
            })

        if mesh_dirty:
            _save_asset(unreal, mesh, mesh_pkg)

        report["meshes"][mesh_key] = {
            "package": mesh_pkg,
            "silhouette": mesh_spec["silhouette"],
            "physics_asset": pa_pkg,
            "physics_asset_compatible": pa_compatible,
            "lod_count": lod_count,
            "target_lod_count": int(mesh_spec["lod_policy"]["target_lod_count"]),
            "saved": mesh_dirty,
            "status": "ok" if (pa_compatible and lod_count >= min_lods) else "failed",
        }

    # Verify all 6 Helios Arc humanoid faction visual kits
    for fspec in manifest["factions"]:
        fid = str(fspec["faction_id"])
        missing: list[str] = []

        for m_pkg in fspec["skeletal_meshes"]:
            if _load_asset(unreal, m_pkg) is None:
                missing.append(m_pkg)

        mat_pkgs = [fspec["primary_material"], *fspec.get("variant_materials", [])]
        for mat_pkg in mat_pkgs:
            if _load_asset(unreal, mat_pkg) is None:
                missing.append(mat_pkg)

        if _load_asset(unreal, fspec["physics_asset"]) is None:
            missing.append(fspec["physics_asset"])

        if _load_asset(unreal, fspec["default_anim_blueprint"]) is None:
            missing.append(fspec["default_anim_blueprint"])

        weapon_pkg = fspec.get("default_weapon_mesh")
        if weapon_pkg and _load_asset(unreal, weapon_pkg) is None:
            missing.append(weapon_pkg)

        status = "ok" if not missing else "failed"
        if missing:
            report["errors"].append({
                "step": "Step2_FactionsAndPhysics",
                "asset": fid,
                "error": f"Faction '{fid}' missing required assets: {missing}",
            })

        report["factions"][fid] = {
            "display_name": fspec["display_name"],
            "role_profile": fspec["role_profile"],
            "hostility": fspec["hostility"],
            "skeletal_meshes": list(fspec["skeletal_meshes"]),
            "primary_material": fspec["primary_material"],
            "variant_materials": list(fspec.get("variant_materials", [])),
            "physics_asset": fspec["physics_asset"],
            "lod_group": fspec["lod_group"],
            "max_lods": int(fspec["max_lods"]),
            "default_weapon_mesh": weapon_pkg,
            "active_sockets": list(fspec["active_sockets"]),
            "archetype_count": len(fspec.get("archetypes", [])),
            "missing_assets": missing,
            "status": status,
        }

    # Verify Quadruped Drones (StaticMeshes) + optional StaticMesh sockets
    for dspec in manifest.get("quadruped_drones", []):
        dname = str(dspec["name"])
        dpkg = str(dspec["package"])
        dmesh = _load_asset(unreal, dpkg)
        if dmesh is None:
            report["errors"].append({
                "step": "Step2_QuadrupedDrones",
                "asset": dpkg,
                "error": f"Quadruped drone StaticMesh missing: {dpkg}",
            })
            report["drones"][dname] = {"package": dpkg, "status": "failed"}
            continue

        mat_ok = _load_asset(unreal, dspec["primary_material"]) is not None
        if not mat_ok:
            report["errors"].append({
                "step": "Step2_QuadrupedDrones",
                "asset": dspec["primary_material"],
                "error": f"Drone primary material missing: {dspec['primary_material']}",
            })

        sockets_status: dict[str, str] = {}
        static_socket_cls = getattr(unreal, "StaticMeshSocket", None)
        existing_sm_sockets = _try_get_prop(dmesh, "sockets", None)
        if static_socket_cls is not None and existing_sm_sockets is not None:
            sm_list = list(existing_sm_sockets)
            sm_by_name = {
                str(_try_get_prop(s, "socket_name", "")).lower(): s for s in sm_list
            }
            for sspec in dspec.get("static_sockets", []):
                sname = str(sspec["name"])
                sock = sm_by_name.get(sname.lower())
                if sock is None:
                    sock = _new_object(unreal, static_socket_cls, dmesh)
                    sm_list.append(sock)
                    sm_by_name[sname.lower()] = sock
                    action = "created"
                else:
                    action = "updated"
                _try_set_prop(sock, "socket_name", sname)
                _try_set_prop(sock, "relative_location", _make_vector(unreal, sspec["relative_location"]))
                sock.set_editor_property("relative_rotation", _make_rotator(unreal, sspec["relative_rotation"]))
                sock.set_editor_property("relative_scale", _make_vector(unreal, sspec["relative_scale"]))
                sockets_status[sname] = action
            if _try_set_prop(dmesh, "sockets", sm_list):
                _save_asset(unreal, dmesh, dpkg)
        else:
            for sspec in dspec.get("static_sockets", []):
                sockets_status[str(sspec["name"])] = "skipped_api_unavailable"

        bounds_min_z = None
        if hasattr(dmesh, "get_bounding_box"):
            bb = dmesh.get_bounding_box()
            bounds_min_z = float(bb.min.z)

        report["drones"][dname] = {
            "archetype_id": dspec["archetype_id"],
            "package": dpkg,
            "mesh_type": dspec["mesh_type"],
            "primary_material": dspec["primary_material"],
            "primary_material_ok": mat_ok,
            "bounds_min_z_cm": bounds_min_z,
            "static_sockets": sockets_status,
            "status": "ok" if mat_ok else "failed",
        }


# ---------------------------------------------------------------------------
# Step 3: Animation Compatibility + Armed BlendSpaces & Montages
# ---------------------------------------------------------------------------
def _collect_existing_anim_packages(manifest: dict[str, Any]) -> list[str]:
    contracts = manifest["animation_contracts"]
    generated_pkgs = {
        *(b["package"] for b in contracts.get("generated_blendspaces", [])),
        *(m["package"] for m in contracts.get("generated_montages", [])),
    }
    packages: set[str] = set()
    for pkg in contracts.get("anim_blueprints", {}).values():
        if pkg:
            packages.add(pkg)
    for pkg in contracts.get("existing_blendspaces_and_aim_offsets", {}).values():
        if pkg:
            packages.add(pkg)
    for bspec in contracts.get("generated_blendspaces", []):
        for sample in bspec.get("samples", []):
            packages.add(sample["animation"])
    for mspec in contracts.get("generated_montages", []):
        packages.add(mspec["source_sequence"])
    for state_entry in contracts.get("state_mappings", {}).values():
        for key, val in state_entry.items():
            if key in ("status", "fallback_strategy"):
                continue
            if isinstance(val, str) and val.startswith("/Game/") and val not in generated_pkgs:
                packages.add(val)
            elif isinstance(val, list):
                for item in val:
                    if isinstance(item, str) and item.startswith("/Game/") and item not in generated_pkgs:
                        packages.add(item)
    return sorted(packages)


def _configure_blendspace_asset(
    unreal: Any,
    bspec: dict[str, Any],
    skeleton: Any,
    preview_mesh: Any,
) -> dict[str, Any]:
    pkg = str(bspec["package"])
    factory_cls = getattr(unreal, "BlendSpaceFactoryNew", None)
    bs_cls = getattr(unreal, "BlendSpace", None)
    if factory_cls is None or bs_cls is None:
        return {"package": pkg, "status": "skipped_api_unavailable", "sample_count": 0}

    factory = factory_cls()
    _try_set_prop(factory, "target_skeleton", skeleton)
    if preview_mesh is not None:
        _try_set_prop(factory, "preview_skeletal_mesh", preview_mesh)

    bs, created = _get_or_create_asset(unreal, pkg, bs_cls, factory)
    if hasattr(bs, "modify"):
        bs.modify()

    _try_set_prop(bs, "skeleton", skeleton)

    # Configure X (Direction) and Y (Speed) blend parameters when struct props are exposed
    params = _try_get_prop(bs, "blend_parameters", None)
    axis_configured = False
    if params is not None and len(params) >= 2:
        for idx, axis_key in ((0, "axis_x"), (1, "axis_y")):
            ax = bspec[axis_key]
            p = params[idx]
            _try_set_prop(p, "display_name", str(ax["display_name"]))
            _try_set_prop(p, "min", float(ax["min"]))
            _try_set_prop(p, "max", float(ax["max"]))
            _try_set_prop(p, "grid_num", int(ax["grid_num"]))
            _try_set_prop(p, "wrap_input", bool(ax.get("wrap_input", False)))
        axis_configured = _try_set_prop(bs, "blend_parameters", params)

    # Populate samples idempotently
    sample_cls = getattr(unreal, "BlendSample", None)
    samples_written = 0
    if sample_cls is not None:
        built_samples = []
        for sspec in bspec["samples"]:
            seq = _load_asset(unreal, sspec["animation"])
            if seq is None:
                raise RuntimeError(f"Missing sample AnimSequence {sspec['animation']} for {pkg}")
            sample = sample_cls()
            sample.set_editor_property("animation", seq)
            sample.set_editor_property(
                "sample_value",
                unreal.Vector(float(sspec["x"]), float(sspec["y"]), 0.0),
            )
            _try_set_prop(sample, "rate_scale", float(sspec.get("rate_scale", 1.0)))
            built_samples.append(sample)
        if _try_set_prop(bs, "sample_data", built_samples):
            samples_written = len(built_samples)

    _save_asset(unreal, bs, pkg)
    return {
        "package": pkg,
        "action": "created" if created else "updated",
        "skeleton": str(bspec["skeleton"]),
        "axis_configured": axis_configured,
        "sample_count": samples_written,
        "expected_samples": len(bspec["samples"]),
        "status": "ok",
    }


def _configure_montage_asset(
    unreal: Any,
    mspec: dict[str, Any],
    skeleton: Any,
    preview_mesh: Any,
) -> dict[str, Any]:
    pkg = str(mspec["package"])
    src_pkg = str(mspec["source_sequence"])
    factory_cls = getattr(unreal, "AnimMontageFactory", None)
    montage_cls = getattr(unreal, "AnimMontage", None)
    if factory_cls is None or montage_cls is None:
        return {"package": pkg, "source_sequence": src_pkg, "status": "skipped_api_unavailable"}

    src_seq = _load_asset(unreal, src_pkg)
    if src_seq is None:
        raise RuntimeError(f"Missing source AnimSequence {src_pkg} for montage {pkg}")

    factory = factory_cls()
    _try_set_prop(factory, "target_skeleton", skeleton)
    _try_set_prop(factory, "source_animation", src_seq)
    if preview_mesh is not None:
        _try_set_prop(factory, "preview_skeletal_mesh", preview_mesh)

    montage, created = _get_or_create_asset(unreal, pkg, montage_cls, factory)
    _try_set_prop(montage, "skeleton", skeleton)
    _save_asset(unreal, montage, pkg)
    return {
        "package": pkg,
        "source_sequence": src_pkg,
        "action": "created" if created else "updated",
        "slot_name": mspec.get("slot_name", "DefaultSlot"),
        "status": "ok",
    }


def verify_and_build_animations(
    unreal: Any,
    manifest: dict[str, Any],
    skeleton: Any,
    loaded_meshes: dict[str, Any],
    report: dict[str, Any],
) -> None:
    anim_packages = _collect_existing_anim_packages(manifest)
    compatible_count = 0

    for pkg in anim_packages:
        asset = _load_asset(unreal, pkg)
        if asset is None:
            report["errors"].append({
                "step": "Step3_Animations",
                "asset": pkg,
                "error": f"Required animation asset missing: {pkg}",
            })
            report["animations"][pkg] = {"loaded": False, "compatible": False, "status": "failed"}
            continue

        asset_skel = _try_get_prop(asset, "skeleton") or _try_get_prop(asset, "target_skeleton")
        compat = _same_asset(asset_skel, skeleton)
        play_len = None
        if hasattr(asset, "get_play_length"):
            try:
                play_len = float(asset.get_play_length())
            except Exception:
                play_len = None

        length_ok = play_len is None or play_len > 0.0
        ok = compat and length_ok
        if ok:
            compatible_count += 1
        else:
            report["errors"].append({
                "step": "Step3_Animations",
                "asset": pkg,
                "error": (
                    f"Animation compatibility check failed for {pkg} "
                    f"(skeleton_match={compat}, play_length={play_len})"
                ),
            })

        report["animations"][pkg] = {
            "loaded": True,
            "class": type(asset).__name__,
            "skeleton_match": compat,
            "play_length_s": round(play_len, 4) if play_len is not None else None,
            "status": "ok" if ok else "failed",
        }

    # Build armed Rifle & Pistol BlendSpaces
    contracts = manifest["animation_contracts"]
    for bspec in contracts.get("generated_blendspaces", []):
        bname = str(bspec["name"])
        preview_mesh = loaded_meshes.get(bspec.get("preview_mesh", "")) or _load_asset(
            unreal, bspec.get("preview_mesh", "")
        )
        try:
            report["generated_anim_assets"][bname] = _configure_blendspace_asset(
                unreal, bspec, skeleton, preview_mesh
            )
        except Exception as exc:
            report["errors"].append({
                "step": "Step3_GeneratedBlendSpaces",
                "asset": bspec["package"],
                "error": str(exc),
            })
            report["generated_anim_assets"][bname] = {
                "package": bspec["package"],
                "status": "failed",
                "error": str(exc),
            }

    # Build Rifle Action Montages (Fire, Reload, Equip)
    for mspec in contracts.get("generated_montages", []):
        mname = str(mspec["name"])
        preview_mesh = loaded_meshes.get(mspec.get("preview_mesh", "")) or _load_asset(
            unreal, mspec.get("preview_mesh", "")
        )
        try:
            report["generated_anim_assets"][mname] = _configure_montage_asset(
                unreal, mspec, skeleton, preview_mesh
            )
        except Exception as exc:
            report["errors"].append({
                "step": "Step3_GeneratedMontages",
                "asset": mspec["package"],
                "error": str(exc),
            })
            report["generated_anim_assets"][mname] = {
                "package": mspec["package"],
                "status": "failed",
                "error": str(exc),
            }

    report["anim_reference_table"] = {
        "verified_compatible_count": compatible_count,
        "verified_total_count": len(anim_packages),
        "role_profiles": contracts.get("role_reference_profiles", {}),
        "state_mappings": contracts.get("state_mappings", {}),
    }


# ---------------------------------------------------------------------------
# Step 4: PrototypeCharacters Audit & Optional IKR_PrototypeToMannequin Bridge
# ---------------------------------------------------------------------------
def _build_ik_rig_asset(
    unreal: Any,
    package: str,
    preview_mesh: Any,
    retarget_root: str,
    chains: list[tuple[str, str, str]],
) -> tuple[Any, str]:
    folder, name = package.rsplit("/", 1)
    _ensure_directory(unreal, folder)
    obj_path = _object_path(package)
    created = False
    ik_rig = None

    if unreal.EditorAssetLibrary.does_asset_exist(obj_path):
        ik_rig = unreal.EditorAssetLibrary.load_asset(obj_path)
    if ik_rig is None:
        ik_rig = unreal.IKRigDefinitionFactory.create_new_ik_rig_asset(folder, name)
        created = True
    if ik_rig is None:
        raise RuntimeError(f"Failed creating IK Rig at {package}")

    controller = unreal.IKRigController.get_controller(ik_rig)
    if controller is None:
        raise RuntimeError(f"IKRigController unavailable for {package}")

    controller.set_skeletal_mesh(preview_mesh)
    if hasattr(controller, "set_retarget_root"):
        controller.set_retarget_root(retarget_root)
    elif hasattr(controller, "set_pelvis_bone"):
        controller.set_pelvis_bone(retarget_root)

    existing_chains: set[str] = set()
    if hasattr(controller, "get_retarget_chains"):
        for chain in controller.get_retarget_chains() or []:
            cname = str(_try_get_prop(chain, "chain_name", getattr(chain, "chain_name", "")))
            if cname:
                existing_chains.add(cname)

    for chain_name, start_bone, end_bone in chains:
        if chain_name not in existing_chains:
            controller.add_retarget_chain(chain_name, start_bone, end_bone, "None")

    _save_asset(unreal, ik_rig, package)
    return ik_rig, ("created" if created else "updated")


def audit_prototype_characters_and_ik_retargeter(
    unreal: Any,
    manifest: dict[str, Any],
    mannequin_skeleton: Any,
    loaded_meshes: dict[str, Any],
    report: dict[str, Any],
) -> None:
    proto_spec = manifest["prototype_characters"]
    proto_meshes: dict[str, Any] = {}

    for entry in proto_spec["assets"]:
        role = str(entry["role"])
        mesh_pkg = str(entry["skeletal_mesh"])
        skel_pkg = str(entry["skeleton"])
        anim_pkg = str(entry["anim_sequence"])

        mesh = _load_asset(unreal, mesh_pkg)
        skel = _load_asset(unreal, skel_pkg)
        anim = _load_asset(unreal, anim_pkg)

        if mesh is not None:
            proto_meshes[mesh_pkg] = mesh

        retargeted = _same_asset(skel, mannequin_skeleton)
        mesh_skel_matches_own = _same_asset(_try_get_prop(mesh, "skeleton"), skel) if (mesh and skel) else False
        anim_skel_matches_own = _same_asset(_try_get_prop(anim, "skeleton"), skel) if (anim and skel) else False

        report["prototype_characters"][role] = {
            "skeletal_mesh": mesh_pkg,
            "skeleton": skel_pkg,
            "anim_sequence": anim_pkg,
            "mesh_loaded": mesh is not None,
            "skeleton_loaded": skel is not None,
            "anim_loaded": anim is not None,
            "mesh_matches_own_skeleton": mesh_skel_matches_own,
            "anim_matches_own_skeleton": anim_skel_matches_own,
            "retargeted_to_mannequin": retargeted,
            "needs_ik_retargeter": not retargeted,
            "status": "ok" if (mesh is not None and skel is not None) else "missing",
        }

    # Optional IK Rig + IKRetargeter bridge with safe fallback
    bridge = proto_spec["ik_retarget_bridge"]
    required_ik_symbols = (
        "IKRigDefinitionFactory",
        "IKRigController",
        "IKRetargetFactory",
        "IKRetargeterController",
        "IKRetargeter",
        "RetargetSourceOrTarget",
    )
    missing_symbols = [sym for sym in required_ik_symbols if not hasattr(unreal, sym)]
    if missing_symbols:
        unreal.log_warning(
            f"[CharacterRigging] IKRigEditor Python APIs unavailable ({missing_symbols}); "
            "skipping IKR_PrototypeToMannequin creation."
        )
        report["ik_retargeter"] = {
            "retargeter": bridge["retargeter"],
            "status": "skipped_api_unavailable",
            "missing_api_symbols": missing_symbols,
        }
        return

    src_mesh = proto_meshes.get(bridge["source_preview_mesh"]) or _load_asset(
        unreal, bridge["source_preview_mesh"]
    )
    dst_mesh = loaded_meshes.get(bridge["target_preview_mesh"]) or _load_asset(
        unreal, bridge["target_preview_mesh"]
    )
    if src_mesh is None or dst_mesh is None:
        report["ik_retargeter"] = {
            "retargeter": bridge["retargeter"],
            "status": "skipped_missing_preview_mesh",
        }
        return

    try:
        src_chains = [(c["name"], c["source_start"], c["source_end"]) for c in bridge["chains"]]
        dst_chains = [(c["name"], c["target_start"], c["target_end"]) for c in bridge["chains"]]

        src_rig, src_action = _build_ik_rig_asset(
            unreal, bridge["source_ik_rig"], src_mesh, bridge["retarget_root"], src_chains
        )
        dst_rig, dst_action = _build_ik_rig_asset(
            unreal, bridge["target_ik_rig"], dst_mesh, bridge["retarget_root"], dst_chains
        )

        retargeter, ret_created = _get_or_create_asset(
            unreal, bridge["retargeter"], unreal.IKRetargeter, unreal.IKRetargetFactory()
        )
        ret_ctrl = unreal.IKRetargeterController.get_controller(retargeter)
        if ret_ctrl is None:
            raise RuntimeError(f"IKRetargeterController unavailable for {bridge['retargeter']}")

        src_enum = unreal.RetargetSourceOrTarget.SOURCE
        dst_enum = unreal.RetargetSourceOrTarget.TARGET
        ret_ctrl.set_ik_rig(src_enum, src_rig)
        ret_ctrl.set_ik_rig(dst_enum, dst_rig)
        ret_ctrl.set_preview_mesh(src_enum, src_mesh)
        ret_ctrl.set_preview_mesh(dst_enum, dst_mesh)
        if hasattr(ret_ctrl, "add_default_ops"):
            ret_ctrl.add_default_ops()
        if hasattr(ret_ctrl, "assign_ik_rig_to_all_ops"):
            ret_ctrl.assign_ik_rig_to_all_ops(src_enum, src_rig)
            ret_ctrl.assign_ik_rig_to_all_ops(dst_enum, dst_rig)

        _save_asset(unreal, retargeter, bridge["retargeter"])
        report["ik_retargeter"] = {
            "source_ik_rig": bridge["source_ik_rig"],
            "source_ik_rig_action": src_action,
            "target_ik_rig": bridge["target_ik_rig"],
            "target_ik_rig_action": dst_action,
            "retargeter": bridge["retargeter"],
            "retargeter_action": "created" if ret_created else "updated",
            "chains": [c["name"] for c in bridge["chains"]],
            "status": "ok",
        }
    except Exception as exc:
        unreal.log_warning(f"[CharacterRigging] IKRetargeter build fell back with error: {exc}")
        report["ik_retargeter"] = {
            "retargeter": bridge["retargeter"],
            "status": "fallback_error",
            "error": str(exc),
        }


# ---------------------------------------------------------------------------
# Entrypoint
# ---------------------------------------------------------------------------
def run(
    unreal_module: Any = None,
    project_dir_override: Path | None = None,
    manifest_path_override: Path | None = None,
) -> dict[str, Any]:
    if unreal_module is None:
        import unreal as unreal_module  # type: ignore[no-redef]
    unreal = unreal_module

    project_dir = (
        Path(project_dir_override).resolve()
        if project_dir_override is not None
        else Path(unreal.Paths.project_dir()).resolve()
    )
    manifest_path = Path(manifest_path_override) if manifest_path_override else DEFAULT_MANIFEST_PATH
    report_path = project_dir / REPORT_REL_PATH

    report: dict[str, Any] = {
        "schema": 1,
        "tool": "rig_helios_characters",
        "project_dir": str(project_dir),
        "manifest": str(manifest_path),
        "status": "running",
        "summary": {},
        "sockets": {},
        "meshes": {},
        "factions": {},
        "drones": {},
        "animations": {},
        "generated_anim_assets": {},
        "anim_reference_table": {},
        "prototype_characters": {},
        "ik_retargeter": {},
        "errors": [],
    }

    try:
        manifest = load_manifest(manifest_path)
        skeleton, loaded_meshes = configure_mannequin_sockets(unreal, manifest, report)
        configure_factions_and_drones(unreal, manifest, loaded_meshes, report)
        verify_and_build_animations(unreal, manifest, skeleton, loaded_meshes, report)
        audit_prototype_characters_and_ik_retargeter(
            unreal, manifest, skeleton, loaded_meshes, report
        )
    except Exception as exc:
        report["errors"].append({
            "step": "Fatal",
            "asset": "rig_helios_characters",
            "error": f"{exc}\n{traceback.format_exc()}",
        })
        unreal.log_error(f"[CharacterRigging] Fatal error: {exc}")
    finally:
        report["summary"] = {
            "sockets_configured": len(report["sockets"]),
            "meshes_verified": len(report["meshes"]),
            "factions_verified": len(report["factions"]),
            "drones_verified": len(report["drones"]),
            "animations_verified": len(report["animations"]),
            "generated_anim_assets": len(report["generated_anim_assets"]),
            "prototype_characters_audited": len(report["prototype_characters"]),
            "ik_retargeter_status": report["ik_retargeter"].get("status", "not_run"),
            "error_count": len(report["errors"]),
        }
        report["status"] = "ok" if not report["errors"] else "failed"
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        unreal.log(
            f"[CharacterRigging] {report['status']} | summary={json.dumps(report['summary'])} | report={report_path}"
        )

    return report


def main() -> int:
    report = run()
    return 0 if report.get("status") == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())

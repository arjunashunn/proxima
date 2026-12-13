"""Invoke the art owner's importer only in the explicitly selected sandbox."""
import json
import os
import runpy
import sys
from pathlib import Path

import unreal


project = Path(unreal.Paths.project_dir()).resolve()
root = Path(__file__).resolve().parents[2]
sandbox = (root / "tools" / "first-raid-level" / "editor-sandbox").resolve()
selected = Path(os.environ["SHIP_ART_SANDBOX_DIR"]).resolve()
if project != selected or project.parent != sandbox or not (project / "ShipProbe.uproject").is_file():
    raise RuntimeError("Only the explicitly selected disposable project may be used")
unreal.SystemLibrary.execute_console_command(None, "Interchange.FeatureFlags.Import.OBJ 0")
mode = os.environ.get("SHIP_PROBE_MODE")
if mode == "create":
    runpy.run_path(str(root / "tools" / "ship-art" / "import_ship_art.py"), run_name="__main__")
elif mode == "verify":
    sys.path.insert(0, str(root / "tools" / "ship-art"))
    import import_ship_art as art
    import ship_import_contract as contract

    manifest = contract.verify_manifest()
    unreal.load_module("StaticMeshEditor")
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not editor:
        raise RuntimeError("StaticMeshEditorSubsystem unavailable")
    for entry in manifest["textures"] + manifest["materials"]:
        if not unreal.EditorAssetLibrary.load_asset(entry["package"]):
            raise RuntimeError("Imported asset unavailable: " + entry["package"])
    materials = {(item["group"], item["slot"]): unreal.EditorAssetLibrary.load_asset(item["package"])
                 for item in manifest["materials"]}
    for entry in manifest["meshes"]:
        mesh = unreal.EditorAssetLibrary.load_asset(entry["package"])
        if not mesh or not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError("Imported mesh unavailable: " + entry["package"])
        bounds = mesh.get_bounding_box()
        actual = ((bounds.min.x, bounds.min.y, bounds.min.z), (bounds.max.x, bounds.max.y, bounds.max.z))
        if any(not art._near(a, b) for aa, bb in zip(actual, entry["bounds_cm"]) for a, b in zip(aa, bb)):
            raise RuntimeError("Reloaded mesh bounds mismatch: " + entry["name"])
        art._check_mesh_uvs(mesh, editor, entry["name"])
        slots = mesh.get_editor_property("static_materials")
        names = [str(slot.get_editor_property("material_slot_name")) for slot in slots]
        if sorted(names) != entry["slots"] or len(set(names)) != len(names):
            raise RuntimeError("Reloaded mesh slot mismatch: " + entry["name"])
        for index, name in enumerate(names):
            if mesh.get_material(index) != materials[(entry["group"], name)]:
                raise RuntimeError("Reloaded material mismatch: " + entry["name"])
        box_expected = entry["collision"] == "box"
        if editor.get_simple_collision_count(mesh) != int(box_expected):
            raise RuntimeError("Reloaded collision count mismatch: " + entry["name"])
        if box_expected:
            body = mesh.get_editor_property("body_setup")
            boxes = body.get_editor_property("agg_geom").get_editor_property("box_elems")
            if len(boxes) != 1:
                raise RuntimeError("Reloaded box unavailable: " + entry["name"])
            art.check_box(boxes[0], entry["bounds_cm"])
else:
    raise RuntimeError("Invalid probe mode")
attempt = os.environ.get("SHIP_PROBE_ATTEMPT", "1")
if not attempt.isdigit():
    raise RuntimeError("Invalid probe attempt")
(project / f"result-art-{mode}-{attempt}.json").write_text(json.dumps({
    "project": str(project),
    "mode": mode,
    "status": "draft assets only; no approval or runtime validation",
    "native_game_classes_present": {
        name: bool(unreal.find_object(None, "/Script/proxima." + name))
        for name in ("ProximaDoor", "ProximaGuardActor", "ProximaExtractionZone", "ProximaLootSource")
    },
}, indent=2) + "\n", encoding="utf-8")
unreal.log("SHIP_SANDBOX_ART_COMPLETE " + mode)

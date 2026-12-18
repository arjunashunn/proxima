"""UE 5.8 Editor Python QA validator for all 12 approved Proxima shipboard raid maps.

Usage:
    UnrealEditor-Cmd.exe proxima.uproject -ExecutePythonScript=tools\\verify-all-12-maps.py

Optional flags (after script path or via environment):
    --strict-civilian-actors   Require placed AProximaCivilianActor >= 1 instead of
                               accepting authored CivilianPostAnchor ATargetPoint markers.
    --report-path <path>       Override JSON report output path
                               (default: Saved\\Logs\\all_12_maps_qa_report.json).
"""

import datetime
import json
import os
import sys
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[1]
CATALOG_PATH = REPO_ROOT / "content" / "game" / "shipboard-catalog.json"
DEFAULT_REPORT_PATH = REPO_ROOT / "Saved" / "Logs" / "all_12_maps_qa_report.json"

APPROVED_RAID_MAPS = (
    ("ship_maintenance_bay", "L_MaintenanceBayRaid", "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid"),
    ("ship_transit_concourse", "L_TransitConcourseRaid", "/Game/ShipLayouts/Maps/L_TransitConcourseRaid"),
    ("ship_reclamation_plant", "L_ReclamationPlantRaid", "/Game/ShipLayouts/Maps/L_ReclamationPlantRaid"),
    ("ship_hydroponics_ring", "L_HydroponicsRingRaid", "/Game/ShipLayouts/Maps/L_HydroponicsRingRaid"),
    ("ship_cargo_spine", "L_CargoSpineRaid", "/Game/ShipLayouts/Maps/L_CargoSpineRaid"),
    ("ship_hab_terrace", "L_HabTerraceRaid", "/Game/ShipLayouts/Maps/L_HabTerraceRaid"),
    ("ship_medbay_quarantine", "L_MedbayQuarantineRaid", "/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid"),
    ("ship_agronomy_vault", "L_AgronomyVaultRaid", "/Game/ShipLayouts/Maps/L_AgronomyVaultRaid"),
    ("ship_reactor_annulus", "L_ReactorAnnulusRaid", "/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid"),
    ("ship_security_citadel", "L_SecurityCitadelRaid", "/Game/ShipLayouts/Maps/L_SecurityCitadelRaid"),
    ("ship_cryo_vaults", "L_CryoVaultsRaid", "/Game/ShipLayouts/Maps/L_CryoVaultsRaid"),
    ("ship_command_deck", "L_CommandDeckRaid", "/Game/ShipLayouts/Maps/L_CommandDeckRaid"),
)

NATIVE_CLASS_PATHS = {
    "door": "/Script/proxima.ProximaDoor",
    "extraction": "/Script/proxima.ProximaExtractionZone",
    "guard": "/Script/proxima.ProximaGuardActor",
    "civilian": "/Script/proxima.ProximaCivilianActor",
}


def _parse_args(argv):
    strict_civilian_actors = "--strict-civilian-actors" in argv or (
        os.environ.get("PROXIMA_QA_STRICT_CIVILIAN_ACTORS", "").strip() == "1"
    )
    report_path = DEFAULT_REPORT_PATH
    if "--report-path" in argv:
        idx = argv.index("--report-path")
        if idx + 1 >= len(argv):
            raise RuntimeError("--report-path requires a file path argument")
        report_path = Path(argv[idx + 1])
        if not report_path.is_absolute():
            report_path = REPO_ROOT / report_path
    return strict_civilian_actors, report_path


def _load_catalog_loot_by_map(catalog_path):
    if not catalog_path.is_file():
        raise RuntimeError(f"Shipboard catalog not found: {catalog_path}")
    catalog = json.loads(catalog_path.read_text(encoding="utf-8"))
    loot_sources = catalog.get("loot_sources")
    if not isinstance(loot_sources, list):
        raise RuntimeError(f"Invalid catalog loot_sources section in {catalog_path}")
    by_map = {}
    for entry in loot_sources:
        map_id = entry.get("map_id")
        marker_id = entry.get("marker_id")
        loot_id = entry.get("loot_id")
        if not isinstance(map_id, str) or not isinstance(marker_id, str) or not isinstance(loot_id, str):
            continue
        by_map.setdefault(map_id, []).append({
            "marker_id": marker_id,
            "loot_id": loot_id,
        })
    return by_map


def _get_editor_world(unreal_mod):
    if hasattr(unreal_mod, "get_editor_subsystem") and hasattr(unreal_mod, "UnrealEditorSubsystem"):
        try:
            ue_subsys = unreal_mod.get_editor_subsystem(unreal_mod.UnrealEditorSubsystem)
            if ue_subsys is not None:
                world = ue_subsys.get_editor_world()
                if world is not None:
                    return world
        except Exception:
            pass
    if hasattr(unreal_mod, "EditorLevelLibrary"):
        try:
            return unreal_mod.EditorLevelLibrary.get_editor_world()
        except Exception:
            pass
    return None


def _get_all_level_actors(unreal_mod, world):
    if hasattr(unreal_mod, "get_editor_subsystem") and hasattr(unreal_mod, "EditorActorSubsystem"):
        try:
            actor_subsys = unreal_mod.get_editor_subsystem(unreal_mod.EditorActorSubsystem)
            if actor_subsys is not None:
                return list(actor_subsys.get_all_level_actors())
        except Exception:
            pass
    return list(unreal_mod.GameplayStatics.get_all_actors_of_class(world, unreal_mod.Actor))


def _get_actors_of_class(unreal_mod, world, actor_class):
    if actor_class is None:
        return []
    try:
        return list(unreal_mod.GameplayStatics.get_all_actors_of_class(world, actor_class))
    except Exception:
        return []


def _actor_tags(actor):
    try:
        return [str(tag) for tag in actor.get_editor_property("tags")]
    except Exception:
        return []


def _count_static_meshes(unreal_mod, world, actors):
    sm_actors = _get_actors_of_class(unreal_mod, world, getattr(unreal_mod, "StaticMeshActor", None))
    sm_actor_with_mesh = 0
    for actor in sm_actors:
        try:
            comp = actor.static_mesh_component
            if comp is not None and comp.get_editor_property("static_mesh") is not None:
                sm_actor_with_mesh += 1
        except Exception:
            continue

    smc_cls = getattr(unreal_mod, "StaticMeshComponent", None)
    hism_cls = getattr(unreal_mod, "HierarchicalInstancedStaticMeshComponent", None)
    ism_cls = getattr(unreal_mod, "InstancedStaticMeshComponent", None)

    sm_component_count = 0
    hism_component_count = 0
    hism_instance_count = 0

    for actor in actors:
        if smc_cls is not None:
            try:
                comps = actor.get_components_by_class(smc_cls) or []
            except Exception:
                comps = []
            for comp in comps:
                try:
                    if comp.get_editor_property("static_mesh") is not None:
                        sm_component_count += 1
                except Exception:
                    continue
        inst_cls = hism_cls or ism_cls
        if inst_cls is not None:
            try:
                inst_comps = actor.get_components_by_class(inst_cls) or []
            except Exception:
                inst_comps = []
            for comp in inst_comps:
                try:
                    if comp.get_editor_property("static_mesh") is not None:
                        hism_component_count += 1
                        hism_instance_count += int(comp.get_instance_count())
                except Exception:
                    continue

    effective_count = max(sm_actor_with_mesh, sm_component_count)
    return {
        "static_mesh_count": effective_count,
        "static_mesh_actor_count": len(sm_actors),
        "static_mesh_actors_with_mesh": sm_actor_with_mesh,
        "static_mesh_component_count": sm_component_count,
        "hism_component_count": hism_component_count,
        "hism_instance_count": hism_instance_count,
    }


def _count_lighting_actors(unreal_mod, world):
    unique_paths = set()
    light_classes = []
    for attr in ("Light", "PointLight", "RectLight", "SpotLight", "DirectionalLight", "SkyLight"):
        cls = getattr(unreal_mod, attr, None)
        if cls is not None:
            light_classes.append(cls)
    for cls in light_classes:
        for actor in _get_actors_of_class(unreal_mod, world, cls):
            try:
                unique_paths.add(actor.get_path_name())
            except Exception:
                unique_paths.add(id(actor))
    return len(unique_paths)


def _check_loot_markers(target_points, map_id, expected_loot_sources):
    area_tag = f"ShipLayout.{map_id}"
    missing = []
    duplicate = []
    tag_mismatches = []
    matched = []

    for entry in expected_loot_sources:
        marker_id = entry["marker_id"]
        loot_id = entry["loot_id"]
        marker_tag = f"ShipMarker.{marker_id}"
        catalog_tag = f"ShipCatalog.Loot.{loot_id}"

        candidates = []
        for actor in target_points:
            tags = set(_actor_tags(actor))
            if area_tag in tags and marker_tag in tags:
                candidates.append((actor, tags))
            elif marker_tag in tags:
                candidates.append((actor, tags))

        if len(candidates) == 0:
            missing.append(f"{marker_id} ({loot_id})")
        elif len(candidates) > 1:
            duplicate.append(f"{marker_id} ({loot_id}) x{len(candidates)}")
        else:
            _actor, tags = candidates[0]
            if area_tag not in tags or catalog_tag not in tags:
                tag_mismatches.append(f"{marker_id} missing expected tags ({area_tag}, {catalog_tag})")
            else:
                matched.append(f"{marker_id} ({loot_id})")

    return {
        "expected_count": len(expected_loot_sources),
        "matched_count": len(matched),
        "matched": matched,
        "missing": missing,
        "duplicate": duplicate,
        "tag_mismatches": tag_mismatches,
    }


def _count_civilian_anchors(target_points, map_id):
    area_tag = f"ShipLayout.{map_id}"
    count = 0
    for actor in target_points:
        tags = set(_actor_tags(actor))
        has_civilian_tag = (
            "ShipMarker.CivilianPostAnchor" in tags
            or any(tag.startswith("ShipCatalog.Provider.") for tag in tags)
        )
        if has_civilian_tag and (area_tag in tags or not any(tag.startswith("ShipLayout.") for tag in tags)):
            count += 1
    return count


def _validate_single_map(unreal_mod, level_subsystem, native_classes, recast_cls,
                         map_id, map_name, map_package, expected_loot_sources,
                         strict_civilian_actors):
    result = {
        "map_id": map_id,
        "map_name": map_name,
        "map_package": map_package,
        "asset_exists": False,
        "loaded": False,
        "actor_count": 0,
        "static_mesh_count": 0,
        "static_mesh_details": {},
        "player_start_count": 0,
        "door_count": 0,
        "extraction_zone_count": 0,
        "guard_actor_count": 0,
        "civilian_actor_count": 0,
        "civilian_anchor_count": 0,
        "civilian_mode": "missing",
        "loot_markers": {},
        "nav_mesh_bounds_volume_count": 0,
        "recast_navmesh_count": 0,
        "recast_navmesh_present": False,
        "lighting_actor_count": 0,
        "missing_items": [],
        "passed": False,
    }

    if not unreal_mod.EditorAssetLibrary.does_asset_exist(map_package):
        result["missing_items"].append(f"Map asset does not exist: {map_package}")
        return result
    result["asset_exists"] = True

    if not level_subsystem.load_level(map_package):
        result["missing_items"].append(f"Failed to load level: {map_package}")
        return result
    result["loaded"] = True

    world = _get_editor_world(unreal_mod)
    if world is None:
        result["missing_items"].append("Editor world unavailable after loading level")
        return result

    actors = _get_all_level_actors(unreal_mod, world)
    result["actor_count"] = len(actors)
    if result["actor_count"] <= 0:
        result["missing_items"].append("Actor count must be > 0 (got 0)")

    mesh_stats = _count_static_meshes(unreal_mod, world, actors)
    result["static_mesh_count"] = mesh_stats["static_mesh_count"]
    result["static_mesh_details"] = mesh_stats
    if result["static_mesh_count"] <= 0:
        result["missing_items"].append("Static mesh count must be > 0 (got 0)")

    player_starts = _get_actors_of_class(unreal_mod, world, getattr(unreal_mod, "PlayerStart", None))
    result["player_start_count"] = len(player_starts)
    if result["player_start_count"] < 1:
        result["missing_items"].append("PlayerStart count < 1")

    doors = _get_actors_of_class(unreal_mod, world, native_classes["door"])
    result["door_count"] = len(doors)
    if native_classes["door"] is None:
        result["missing_items"].append("Native class /Script/proxima.ProximaDoor could not be loaded")
    elif result["door_count"] < 1:
        result["missing_items"].append("AProximaDoor count < 1")

    extractions = _get_actors_of_class(unreal_mod, world, native_classes["extraction"])
    result["extraction_zone_count"] = len(extractions)
    if native_classes["extraction"] is None:
        result["missing_items"].append("Native class /Script/proxima.ProximaExtractionZone could not be loaded")
    elif result["extraction_zone_count"] < 1:
        result["missing_items"].append("AProximaExtractionZone count < 1")

    guards = _get_actors_of_class(unreal_mod, world, native_classes["guard"])
    result["guard_actor_count"] = len(guards)
    if native_classes["guard"] is None:
        result["missing_items"].append("Native class /Script/proxima.ProximaGuardActor could not be loaded")
    elif result["guard_actor_count"] < 1:
        result["missing_items"].append("AProximaGuardActor count < 1")

    target_points = _get_actors_of_class(unreal_mod, world, getattr(unreal_mod, "TargetPoint", None))

    civilians = _get_actors_of_class(unreal_mod, world, native_classes["civilian"])
    result["civilian_actor_count"] = len(civilians)
    result["civilian_anchor_count"] = _count_civilian_anchors(target_points, map_id)
    if native_classes["civilian"] is None:
        result["missing_items"].append("Native class /Script/proxima.ProximaCivilianActor could not be loaded")
    elif result["civilian_actor_count"] >= 1:
        result["civilian_mode"] = "placed"
    elif not strict_civilian_actors and result["civilian_anchor_count"] >= 1:
        result["civilian_mode"] = "runtime_anchor"
    else:
        result["civilian_mode"] = "missing"
        if strict_civilian_actors:
            result["missing_items"].append(
                f"AProximaCivilianActor count < 1 (got {result['civilian_actor_count']}; "
                f"runtime anchors={result['civilian_anchor_count']})"
            )
        else:
            result["missing_items"].append(
                "AProximaCivilianActor count < 1 and no CivilianPostAnchor ATargetPoint found"
            )

    loot_report = _check_loot_markers(target_points, map_id, expected_loot_sources)
    result["loot_markers"] = loot_report
    if loot_report["expected_count"] < 1:
        result["missing_items"].append(f"No loot_sources defined in shipboard-catalog.json for {map_id}")
    for missing_marker in loot_report["missing"]:
        result["missing_items"].append(f"Missing loot ATargetPoint marker: {missing_marker}")
    for dup_marker in loot_report["duplicate"]:
        result["missing_items"].append(f"Duplicate loot ATargetPoint marker: {dup_marker}")
    for mismatch in loot_report["tag_mismatches"]:
        result["missing_items"].append(f"Loot ATargetPoint tag mismatch: {mismatch}")

    nav_volumes = _get_actors_of_class(unreal_mod, world, getattr(unreal_mod, "NavMeshBoundsVolume", None))
    result["nav_mesh_bounds_volume_count"] = len(nav_volumes)
    if result["nav_mesh_bounds_volume_count"] < 1:
        result["missing_items"].append("NavMeshBoundsVolume count < 1")

    recast_actors = _get_actors_of_class(unreal_mod, world, recast_cls)
    result["recast_navmesh_count"] = len(recast_actors)
    result["recast_navmesh_present"] = len(recast_actors) >= 1
    if not result["recast_navmesh_present"]:
        result["missing_items"].append("RecastNavMesh actor not present in level")

    result["lighting_actor_count"] = _count_lighting_actors(unreal_mod, world)
    if result["lighting_actor_count"] < 1:
        result["missing_items"].append("Lighting actors count < 1")

    result["passed"] = len(result["missing_items"]) == 0
    return result


def _format_summary_table(results):
    headers = (
        "Map",
        "Status",
        "Actors",
        "Meshes",
        "Start",
        "Doors",
        "Exfil",
        "Guard",
        "Civ",
        "Loot",
        "Nav/Recast",
        "Lights",
    )
    rows = []
    for item in results:
        loot = item.get("loot_markers", {})
        loot_col = f"{loot.get('matched_count', 0)}/{loot.get('expected_count', 0)}"
        civ_col = (
            str(item["civilian_actor_count"])
            if item["civilian_actor_count"] > 0
            else f"0(a:{item['civilian_anchor_count']})"
        )
        nav_col = f"{item['nav_mesh_bounds_volume_count']}/{'Y' if item['recast_navmesh_present'] else 'N'}"
        rows.append((
            item["map_name"],
            "PASS" if item["passed"] else "FAIL",
            str(item["actor_count"]),
            str(item["static_mesh_count"]),
            str(item["player_start_count"]),
            str(item["door_count"]),
            str(item["extraction_zone_count"]),
            str(item["guard_actor_count"]),
            civ_col,
            loot_col,
            nav_col,
            str(item["lighting_actor_count"]),
        ))

    widths = [
        max(len(headers[col]), max((len(row[col]) for row in rows), default=0))
        for col in range(len(headers))
    ]
    sep = "+-" + "-+-".join("-" * w for w in widths) + "-+"
    fmt = "| " + " | ".join(f"{{:<{w}}}" for w in widths) + " |"

    lines = [sep, fmt.format(*headers), sep]
    for row in rows:
        lines.append(fmt.format(*row))
    lines.append(sep)
    return "\n".join(lines)


def _log(unreal_mod, message, error=False):
    print(message, flush=True)
    if unreal_mod is not None:
        if error and hasattr(unreal_mod, "log_error"):
            unreal_mod.log_error(message)
        elif hasattr(unreal_mod, "log"):
            unreal_mod.log(message)


def main(argv=None):
    args = sys.argv[1:] if argv is None else list(argv)
    strict_civilian_actors, report_path = _parse_args(args)

    import unreal  # Imported inside main so py_compile and standalone import checks succeed.

    loot_by_map = _load_catalog_loot_by_map(CATALOG_PATH)
    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if level_subsystem is None:
        raise RuntimeError("LevelEditorSubsystem is unavailable")

    native_classes = {
        key: unreal.load_class(None, path)
        for key, path in NATIVE_CLASS_PATHS.items()
    }
    recast_cls = getattr(unreal, "RecastNavMesh", None)
    if recast_cls is None:
        recast_cls = unreal.load_class(None, "/Script/NavigationSystem.RecastNavMesh")

    results = []
    for map_id, map_name, map_package in APPROVED_RAID_MAPS:
        expected_loot = loot_by_map.get(map_id, [])
        item = _validate_single_map(
            unreal,
            level_subsystem,
            native_classes,
            recast_cls,
            map_id,
            map_name,
            map_package,
            expected_loot,
            strict_civilian_actors,
        )
        results.append(item)

    passed_count = sum(1 for item in results if item["passed"])
    failed_items = [item for item in results if not item["passed"]]
    overall_passed = len(failed_items) == 0 and len(results) == len(APPROVED_RAID_MAPS)

    report = {
        "schema_version": 1,
        "generated_at_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "project_root": str(REPO_ROOT),
        "catalog_path": str(CATALOG_PATH),
        "strict_civilian_actors": strict_civilian_actors,
        "total_maps": len(results),
        "passed_count": passed_count,
        "failed_count": len(failed_items),
        "overall_passed": overall_passed,
        "maps": results,
    }

    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    table = _format_summary_table(results)
    _log(unreal, "\nProxima All-12 Shipboard Raid Maps QA Summary:\n" + table)
    _log(unreal, f"JSON QA report written to: {report_path}")

    if not overall_passed:
        _log(
            unreal,
            f"ALL_12_MAPS_QA_FAILED: {passed_count}/{len(results)} maps passed; {len(failed_items)} failed.",
            error=True,
        )
        for item in failed_items:
            _log(unreal, f"  FAIL {item['map_name']} ({item['map_id']}):", error=True)
            for missing in item["missing_items"]:
                _log(unreal, f"    - {missing}", error=True)
        sys.exit(1)

    _log(unreal, f"ALL_12_MAPS_QA_PASSED: {passed_count}/{len(results)} maps passed all structural checks.")
    return 0


if __name__ == "__main__":
    main()

import copy
import json
import unittest
from types import SimpleNamespace

from collision_study import (checks_passed, door_crossing, extraction_targets, plan_paths,
                             run_engine_checks, validate_study_records)
from tile_ship_geometry import plan_layout
from validate_ship_layouts import CATALOG_PATH, load_layouts


class CollisionStudyTests(unittest.TestCase):
    def setUp(self):
        self.layouts = load_layouts()
        self.catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))

    def test_plans_preserve_exact_marker_and_door_endpoints(self):
        for layout in self.layouts.values():
            plans = plan_paths(layout)
            markers = {m["name"]: m for m in layout["markers"]}
            start = tuple(markers["PlayerStart"]["position"][:2])
            for name, points in plans["marker_routes"].items():
                self.assertEqual(points[0], start)
                self.assertEqual(points[-1], tuple(markers[name]["position"][:2]))
            for door in layout["doors"]:
                self.assertEqual(plans["door_routes"][door["name"]][-1], tuple(door["center"][:2]))
                a, b = door_crossing(door)
                self.assertEqual(abs(a[0] - b[0]) + abs(a[1] - b[1]), 250)

    def test_blocked_spawn_fails_instead_of_inventing_route(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        start = next(m["position"] for m in layout["markers"] if m["name"] == "PlayerStart")
        layout["walls"].append({"center": start, "size": [400, 400, 600]})
        with self.assertRaisesRegex(ValueError, "PlayerStart"):
            plan_paths(layout)

    def test_engine_hit_is_reported_as_blocked_and_los_does_not_override_it(self):
        class Hit:
            def __init__(self, blocked):
                self.blocked = blocked

        calls = []

        class System:
            @staticmethod
            def capsule_trace_single_for_objects(*args):
                calls.append(args)
                return Hit(True) if len(calls) in (1, 3) else None

            @staticmethod
            def capsule_overlap_actors(*args):
                return None

            @staticmethod
            def line_trace_single(*args):
                return Hit(True) if args[2][2] < 0 else None

            @staticmethod
            def line_trace_single_for_objects(*args):
                return Hit(True)

        fake = SimpleNamespace(
            SystemLibrary=System, Vector=lambda *values: values,
            HitResult=Hit,
            ObjectTypeQuery=SimpleNamespace(OBJECT_TYPE_QUERY1=1),
            TraceTypeQuery=SimpleNamespace(TRACE_TYPE_QUERY1=1),
            DrawDebugTrace=SimpleNamespace(NONE=0), StaticMeshActor=object)
        result = run_engine_checks(fake, object(), self.layouts["ship_maintenance_bay"], self.catalog)
        self.assertTrue(any(not path["clear"] for path in result["marker_paths"].values()))
        self.assertTrue(any(item["has_clear_sample"] for item in result["marker_approach_visibility"].values()))
        self.assertEqual(calls[0][3:5], (42.0, 96.0))
        self.assertFalse(checks_passed(result))
        self.assertFalse(checks_passed({"error": "probe failed"}))
        calls.clear()
        start_x = next(
            m["position"][0] for m in self.layouts["ship_maintenance_bay"]["markers"]
            if m["name"] == "PlayerStart"
        )
        System.line_trace_single_for_objects = staticmethod(
            lambda *args: Hit(True) if args[1][0] <= start_x + 400 else None)
        unsupported = run_engine_checks(fake, object(), self.layouts["ship_maintenance_bay"], self.catalog)
        self.assertTrue(any(path["unsupported_samples"] for path in unsupported["marker_paths"].values()))
        self.assertFalse(checks_passed(unsupported))
        System.line_trace_single_for_objects = staticmethod(lambda *args: Hit(True))
        System.capsule_trace_single_for_objects = staticmethod(
            lambda *args: Hit(True) if args[2][2] < 0 else None)
        narrow = copy.deepcopy(self.catalog)
        narrow["loot_policy"]["interaction"]["max_range_cm"] = 100
        out_of_range = run_engine_checks(fake, object(), self.layouts["ship_maintenance_bay"], narrow)
        extraction_checks = [v for v in out_of_range["marker_approach_visibility"].values()
                             if v["extraction_contract"] is not None]
        self.assertTrue(all(not v["has_clear_sample"] for v in extraction_checks))
        self.assertFalse(checks_passed(out_of_range))

    def test_extraction_contract_uses_matching_marker_and_catalog(self):
        layout = self.layouts["ship_maintenance_bay"]
        targets = extraction_targets(layout, self.catalog)
        self.assertEqual(len(targets), 2)
        for marker in (m for m in layout["markers"] if m["kind"] == "extraction"):
            target = targets[marker["name"]]
            self.assertEqual(target["root_cm"], marker["position"])
            self.assertEqual((target["radius_cm"], target["hold_seconds"],
                              target["max_interaction_range_cm"]), (250, 8, 250))
        bad = copy.deepcopy(self.catalog)
        bad["extractions"][0]["endpoint_id"] = "wrong"
        with self.assertRaisesRegex(ValueError, "contract mismatch"):
            extraction_targets(layout, bad)
        bad = copy.deepcopy(self.catalog)
        bad["loot_policy"]["interaction"]["max_range_cm"] = float("nan")
        with self.assertRaisesRegex(ValueError, "interaction range"):
            extraction_targets(layout, bad)

    def test_reload_verification_rejects_moved_marker_or_tile(self):
        layout = self.layouts["ship_maintenance_bay"]
        prefix = "/Game/ShipLayouts/Assets/"
        tiles = [{"label": "Study_%s_%04d" % (t["owner"], i), "position": list(t["center"]),
                  "rotation": [0, 0, t["yaw"]], "scale": [1, 1, 1],
                  "mesh": prefix + t["module"] + "." + t["module"], "collision": "BlockAll"}
                 for i, t in enumerate(plan_layout(layout))]
        markers = [{"label": "Study_" + m["name"], "position": list(m["position"])}
                   for m in layout["markers"]]
        validate_study_records(layout, tiles, markers, prefix)
        altered = copy.deepcopy(markers)
        altered[0]["position"][0] += 1
        with self.assertRaisesRegex(ValueError, "marker position changed"):
            validate_study_records(layout, tiles, altered, prefix)
        altered_tiles = copy.deepcopy(tiles)
        altered_tiles[0]["position"][0] += 1
        with self.assertRaisesRegex(ValueError, "tile transform"):
            validate_study_records(layout, altered_tiles, markers, prefix)
        with self.assertRaisesRegex(ValueError, "duplicated"):
            validate_study_records(layout, tiles, markers + markers[:1], prefix)


if __name__ == "__main__":
    unittest.main()

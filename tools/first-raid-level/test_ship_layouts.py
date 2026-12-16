import copy
import json
import unittest
from pathlib import Path

import author_level
from author_level import _validate_runtime_contracts
from runtime_contracts import BLOCKERS, validate_drafts
from validate_ship_layouts import (
    EXPECTED_MAPS,
    CATALOG_PATH,
    MAX_FOOTPRINT_CM,
    MIN_FOOTPRINT_CM,
    analyze_door_closures,
    load_layouts,
    runtime_contract_gaps,
    validate_all,
    validate_catalog_bindings,
    validate_door_closures,
    validate_layout,
)


class ShipLayoutTests(unittest.TestCase):
    def setUp(self):
        self.layouts = load_layouts()

    def test_three_distinct_ship_interiors_are_geometrically_navigable(self):
        self.assertEqual(validate_all(self.layouts), [])

    def test_each_single_door_closure_preserves_access_to_all_objectives_and_exits(self):
        for area_id, layout in self.layouts.items():
            with self.subTest(area=area_id):
                closures = analyze_door_closures(layout)
                self.assertGreaterEqual(len(closures), 3)
                self.assertTrue(all(not disconnected for disconnected in closures.values()), closures)

    def test_validator_rejects_a_single_door_closure_that_severs_objectives(self):
        layouts = copy.deepcopy(self.layouts)
        layout = layouts["ship_reclamation_plant"]
        # Replace WestEntryBulkhead with a single-door partition spanning the full map depth
        # so EntryDoorSouth becomes a true single-door bottleneck.
        entry_south = next(d for d in layout["doors"] if d["name"] == "EntryDoorSouth")
        wall_x = entry_south["center"][0]
        ey = entry_south["center"][1]
        depth = layout["floor"]["size"][1]
        layout["walls"] = [
            w for w in layout["walls"]
            if not (w.get("deck", 0) == 0 and abs(w["center"][0] - wall_x) < 1)
        ]
        south_len = ey - 150
        north_len = depth - (ey + 150)
        layout["walls"].extend([
            {
                "name": "BottleneckSouthWall",
                "center": [wall_x, south_len / 2, 225],
                "size": [60, south_len, 450],
                "deck": 0,
            },
            {
                "name": "BottleneckNorthWall",
                "center": [wall_x, ey + 150 + north_len / 2, 225],
                "size": [60, north_len, 450],
                "deck": 0,
            },
        ])
        layout["doors"] = [
            door for door in layout["doors"] if door["name"] != "EntryDoorNorth"
        ]
        closure_errors = validate_door_closures(layout)
        self.assertTrue(any(
            "closing door EntryDoorSouth disconnects objective markers" in error
            for error in closure_errors
        ), closure_errors)

    def test_area_ids_and_map_packages_are_the_agreed_stable_interfaces(self):
        self.assertEqual(set(self.layouts), set(EXPECTED_MAPS))
        for layout in self.layouts.values():
            self.assertEqual(layout["map"], EXPECTED_MAPS[layout["area_id"]])

    def test_extraction_bindings_cover_distinct_marker_ids(self):
        for layout in self.layouts.values():
            markers = {m["name"] for m in layout["markers"] if m["kind"] == "extraction"}
            contracts = layout["runtime_contracts"]
            ids = contracts["extraction_endpoint_ids"]
            self.assertEqual(set(ids), markers)
            self.assertEqual(len(set(ids.values())), len(markers))
            self.assertTrue(all(isinstance(value, str) and value.strip() for value in ids.values()))
            self.assertGreater(contracts["extraction_radius_cm"], 0)
            self.assertGreater(contracts["extraction_hold_seconds"], 0)

    def test_canonical_catalog_binds_every_layout(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        for layout in self.layouts.values():
            self.assertEqual(validate_catalog_bindings(layout, catalog), [])

    def test_catalog_binding_rejects_missing_or_duplicate_markers_and_tuning_drift(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        layout = self.layouts["ship_maintenance_bay"]
        catalog["loot_sources"] = [
            item for item in catalog["loot_sources"]
            if item["marker_id"] != "PrimaryParcel"
        ]
        catalog["extractions"][0]["radius_cm"] += 1
        catalog["extractions"].append(copy.deepcopy(catalog["extractions"][1]))
        errors = validate_catalog_bindings(layout, catalog)
        self.assertTrue(any("loot_sources must bind every loot marker" in e for e in errors))
        self.assertTrue(any("extractions must bind every extraction marker" in e for e in errors))
        self.assertTrue(any("extraction binding or tuning mismatch" in e for e in errors))

    def test_catalog_binding_rejects_version_and_ordered_npc_route_drift(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["catalog_reference"]["catalog_version"] = "0.0.0"
        catalog["encounters"][0]["waypoint_markers"] = ["NotPatrol"]
        catalog["npc_providers"][0]["waypoint_markers"].reverse()
        errors = validate_catalog_bindings(layout, catalog)
        self.assertTrue(any("catalog reference" in e for e in errors))
        self.assertTrue(any("guard route" in e for e in errors))
        self.assertTrue(any("ordered civilian route" in e for e in errors))

    def test_explicit_catalog_ids_must_match_marker_records(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["catalog_bindings"]["loot_sources"]["PrimaryParcel"] = "wrong.loot"
        layout["catalog_bindings"]["guard_encounters"]["GuardPost"] = "wrong.guard"
        layout["catalog_bindings"]["npc_providers"]["CivilianPostAnchor"] = "wrong.provider"
        errors = validate_catalog_bindings(layout, catalog)
        for binding in ("loot_sources", "guard_encounters", "npc_providers"):
            self.assertTrue(any(binding + " catalog IDs must match" in e for e in errors))

    def test_extraction_ids_are_unique_across_all_layouts_even_if_catalog_matches(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        layouts = copy.deepcopy(self.layouts)
        first_id = layouts["ship_maintenance_bay"]["runtime_contracts"]["extraction_endpoint_ids"]["ApronReturn"]
        layouts["ship_transit_concourse"]["runtime_contracts"]["extraction_endpoint_ids"]["ConcourseReturn"] = first_id
        endpoint = next(item for item in catalog["extractions"]
                        if item["map_id"] == "ship_transit_concourse" and item["marker_id"] == "ConcourseReturn")
        endpoint["endpoint_id"] = first_id
        self.assertTrue(any("globally unique" in e for e in validate_all(layouts, catalog)))

    def test_each_layout_contains_open_doorways_separate_returns_loot_and_guard_route(self):
        for layout in self.layouts.values():
            with self.subTest(area=layout["area_id"]):
                self.assertGreaterEqual(len(layout["doors"]), 3)
                self.assertEqual(sum(m["kind"] == "extraction" for m in layout["markers"]), 2)
                self.assertEqual(sum(m["kind"] == "loot" for m in layout["markers"]), 2)
                self.assertEqual(sum(m["kind"] == "guard" for m in layout["markers"]), 1)
                self.assertEqual(sum(m["kind"] == "patrol" for m in layout["markers"]), 1)
                self.assertEqual(validate_layout(layout), [])

    def test_solid_partition_that_severs_the_interior_route_is_rejected(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        w, d, _ = layout["floor"]["size"]
        total_h = layout["verticality"]["total_height_cm"]
        layout["walls"].append({
            "name": "InvalidFullPartition",
            "center": [w / 2, d / 2, total_h / 2],
            "size": [60, d, total_h],
            "deck": -1,
        })
        self.assertTrue(any("unreachable from PlayerStart" in error for error in validate_layout(layout)))

    def test_door_leaf_must_fit_an_actual_opening(self):
        layout = copy.deepcopy(self.layouts["ship_transit_concourse"])
        solid_wall = next(
            w for w in layout["walls"]
            if w.get("deck", 0) == 0 and w.get("mesh_role") == "bulkhead"
        )
        layout["doors"][0]["center"] = [
            solid_wall["center"][0], solid_wall["center"][1], layout["doors"][0]["center"][2]
        ]
        self.assertTrue(any("overlaps wall" in error for error in validate_layout(layout)))

    def test_twelve_maps_enforce_quarter_km_to_one_km_and_multi_story_verticality(self):
        self.assertEqual(len(self.layouts), 12)
        for area_id, layout in self.layouts.items():
            with self.subTest(area=area_id):
                w, d, _ = layout["floor"]["size"]
                self.assertGreaterEqual(w, MIN_FOOTPRINT_CM)
                self.assertLessEqual(w, MAX_FOOTPRINT_CM)
                self.assertGreaterEqual(d, MIN_FOOTPRINT_CM)
                self.assertLessEqual(d, MAX_FOOTPRINT_CM)
                self.assertEqual(w % 1200, 0)
                self.assertEqual(d % 1200, 0)
                v = layout["verticality"]
                self.assertGreaterEqual(v["stories"], 3)
                self.assertGreaterEqual(len(v["ramps"]), 6)
                self.assertGreaterEqual(len(v["gantries"]), 4)
                self.assertGreaterEqual(len(v["scaffolding"]), 4)
                self.assertGreaterEqual(len(v["vents_conduits"]), 4)
                batches = author_level.build_hism_plan(layout)
                batch_names = {b["label"] for b in batches}
                for expected_hism in (
                    "ShipDecks_HISM", "ShipCeilings_HISM", "ShipBulkheads_HISM",
                    "ShipDoorwayWalls_HISM", "ShipRamps_HISM", "ShipGantries_HISM",
                    "ShipScaffolding_HISM", "ShipVents_HISM", "ShipColumns_HISM",
                    "ShipLuminaires_HISM",
                ):
                    self.assertIn(expected_hism, batch_names)

        # Negative bounds checks: reject < 0.25 km, > 1.0 km, < 3 stories, < 4 ramps, < 2 vents
        too_small = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        too_small["floor"]["size"] = [24000, 26400, 50]
        self.assertTrue(any("0.25 km - 1.0 km" in e for e in validate_layout(too_small)))

        too_large = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        too_large["floor"]["size"] = [102000, 26400, 50]
        self.assertTrue(any("0.25 km - 1.0 km" in e for e in validate_layout(too_large)))

        flat = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        flat["verticality"]["stories"] = 2
        self.assertTrue(any("stories >=" in e for e in validate_layout(flat)))

        no_vents = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        no_vents["verticality"]["vents_conduits"] = no_vents["verticality"]["vents_conduits"][:1]
        self.assertTrue(any("vents_conduits" in e for e in validate_layout(no_vents)))

    def test_incomplete_door_position_is_reported_without_crashing(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["doors"][0]["center"] = []
        self.assertTrue(any("center must" in error for error in validate_layout(layout)))

    def test_isolated_unblocked_door_and_objective_markers_are_unreachable(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["walls"].extend([
            {"name": "EnclosureSouth", "center": [2800, 300, 300], "size": [650, 50, 600]},
            {"name": "EnclosureNorth", "center": [2800, 1050, 300], "size": [650, 50, 600]},
            {"name": "EnclosureWest", "center": [2475, 675, 300], "size": [50, 750, 600]},
            {"name": "EnclosureEast", "center": [3125, 675, 300], "size": [50, 750, 600]},
        ])
        layout["doors"].append({
            "name": "IsolatedDoor", "center": [2800, 675, 200],
            "axis": "x", "clear_width_cm": 300, "clear_height_cm": 400,
        })
        layout["markers"].append({"name": "IsolatedLoot", "kind": "loot", "position": [2800, 750, 100]})
        layout["markers"].append({"name": "IsolatedExit", "kind": "extraction", "position": [2800, 600, 100]})
        errors = validate_layout(layout)
        self.assertTrue(any("door opening is unreachable" in e and "IsolatedDoor" in e for e in errors))
        for marker in ("IsolatedLoot", "IsolatedExit"):
            self.assertTrue(any("marker is unreachable" in e and marker in e for e in errors))

    def test_empty_bindings_are_reported_as_missing(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["runtime_contracts"]["guard_configuration"] = {}
        layout["runtime_contracts"]["extraction_endpoint_ids"] = []
        layout["runtime_contracts"]["playable_startup_contract"] = "  "
        layout["runtime_contracts"]["dynamic_navigation"] = False
        gaps = runtime_contract_gaps(layout)
        for name in ("guard_configuration", "extraction_endpoint_ids", "playable_startup_contract",
                     "dynamic_navigation"):
            self.assertIn(name, gaps)

    def test_civilian_route_rejects_missing_waypoint_and_intersecting_segments(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["civilian_route_proposal"]["waypoints"][0] = "UnknownWaypoint"
        self.assertTrue(any("civilian route needs" in error for error in validate_layout(layout)))

        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        waypoint = next(m for m in layout["markers"] if m["name"] == "CivilianRoute01")
        waypoint["position"] = [3700, 2600, 100]
        self.assertTrue(any("civilian route segment intersects" in error for error in validate_layout(layout)))

    def test_civilian_actor_post_tag_must_not_collide_with_anchor_tag(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["civilian_route_proposal"]["actor_post_marker"] = "CivilianPostAnchor"
        self.assertTrue(any("post tag must be" in error for error in validate_layout(layout)))

    def test_all_fourteen_runtime_contracts_are_approved_with_zero_gaps(self):
        for area_id, layout in self.layouts.items():
            with self.subTest(area=area_id):
                self.assertEqual(runtime_contract_gaps(layout), [])
                contracts = layout["runtime_contracts"]
                for name in BLOCKERS:
                    self.assertEqual(contracts[name]["status"], "approved")
                self.assertEqual(contracts["geometry_assets"]["collision_owner"], "ship_environments")
                self.assertTrue(contracts["geometry_assets"]["owner_approved"])
                self.assertTrue(contracts["door_mesh_asset"]["owner_approved"])
                self.assertTrue(contracts["door_frame_asset"]["owner_approved"])
                self.assertEqual(contracts["door_swing_clearance"]["collision_owner"], "ship_environments")
                self.assertTrue(contracts["door_swing_clearance"]["verified"])
                self.assertTrue(contracts["guard_configuration"]["spawn_enabled"])
                self.assertEqual(contracts["civilian_configuration"]["route_proposal"]["status"], "approved")
                self.assertTrue(contracts["environmental_object_bindings"]["owner_approved"])
                self.assertGreater(len(contracts["environmental_object_bindings"]["bindings"]), 0)
                self.assertTrue(contracts["dynamic_navigation"]["verified"])

    def test_map_authoring_contract_gate_accepts_approved_layouts_and_rejects_blocked_ones(self):
        selected = _validate_runtime_contracts(self.layouts, None)
        self.assertEqual(set(selected), set(self.layouts))
        blocked = copy.deepcopy(self.layouts)
        blocked["ship_maintenance_bay"]["runtime_contracts"]["dynamic_navigation"]["status"] = "blocked"
        with self.assertRaisesRegex(RuntimeError, "dynamic_navigation"):
            _validate_runtime_contracts(blocked, "ship_maintenance_bay")

    def test_approved_contracts_reject_blocked_or_drifted_values(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        for area, original in self.layouts.items():
            for name in BLOCKERS:
                layout = copy.deepcopy(original)
                layout["runtime_contracts"][name]["status"] = "blocked"
                with self.subTest(area=area, contract=name):
                    self.assertTrue(any(name in error for error in validate_drafts(layout, catalog)))
                    with self.assertRaisesRegex(RuntimeError, name):
                        _validate_runtime_contracts({area: layout}, area)
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        layout["runtime_contracts"]["loot_interaction_policy"]["max_range_cm"] = True
        self.assertTrue(any("loot_interaction_policy" in error for error in validate_all(
            {**self.layouts, layout["area_id"]: layout}, catalog)))

    def test_catalog_interaction_limits_cannot_be_bypassed_by_matching_draft(self):
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        catalog["loot_policy"]["interaction"]["max_range_cm"] = 1001
        layouts = copy.deepcopy(self.layouts)
        for layout in layouts.values():
            layout["runtime_contracts"]["loot_interaction_policy"]["max_range_cm"] = 1001
        self.assertTrue(any("outside the native server limits" in e for e in validate_all(layouts, catalog)))

    def test_asset_contract_rejects_wrong_module_or_destination(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        mesh = next(iter(layout["runtime_contracts"]["geometry_assets"]["modules"].values()))
        mesh["asset_path"] = "/Game/ShipLayouts/Assets/Fake.Fake"
        self.assertTrue(any("geometry_assets contract" in e for e in validate_all(
            {**self.layouts, layout["area_id"]: layout})))

    def test_environmental_bindings_are_unique_in_bounds_and_source_backed(self):
        for area_id, layout in self.layouts.items():
            with self.subTest(area=area_id):
                bindings = layout["runtime_contracts"]["environmental_object_bindings"]["bindings"]
                ids = [item["id"] for item in bindings]
                self.assertEqual(len(ids), len(set(ids)))
                categories = {item["category"] for item in bindings}
                self.assertIn("luminaire", categories)
                self.assertIn("signage", categories)
                for item in bindings:
                    self.assertTrue((author_level.ROOT / item["source_path"]).is_file(), item["source_path"])

    def test_map_authoring_has_no_engine_cube_or_graybox_fallback(self):
        source = Path(author_level.__file__).read_text(encoding="utf-8")
        self.assertNotIn("/Engine/BasicShapes/Cube.Cube", source)
        self.assertEqual(author_level.ASSET_ROOT, "/Game/ShipLayouts/Geometry/")


if __name__ == "__main__":
    unittest.main()

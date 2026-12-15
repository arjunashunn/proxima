import unittest
from pathlib import Path

from author_preflight import collect_report, module_observation, separated_loot_pairs
from validate_ship_layouts import LAYOUTS_DIR, load_layouts, validate_all


class AuthorPreflightTests(unittest.TestCase):
    def test_all_areas_report_real_gaps_without_claiming_editor_readiness(self):
        layouts = load_layouts()
        report = collect_report(layouts, validate_all(layouts), LAYOUTS_DIR / "nonexistent.dll")
        self.assertEqual(report["layout_validation_errors"], [])
        self.assertEqual(report["catalog_interaction_range_cm"], 250)
        self.assertFalse(report["project_module"]["present"])
        self.assertEqual(set(report["areas"]), set(layouts))
        expected_pairs = {
            "ship_maintenance_bay": ("PrimaryParcel", "OptionalSalvage", 1300.0),
            "ship_transit_concourse": ("PrimaryManifest", "OptionalParcel", 1358.3077707206126),
            "ship_reclamation_plant": ("PrimaryRecovery", "OptionalRecovery", 2126.02916254693),
        }
        for area_id, area in report["areas"].items():
            self.assertGreater(area["tile_count"], 0)
            self.assertIn("geometry_assets", area["missing_contracts"])
            self.assertIn("door_swing_clearance", area["missing_contracts"])
            self.assertIn("playable_startup_contract", area["missing_contracts"])
            self.assertIn("unresolved gameplay-owned contracts", area["first_authorer_gate"])
            self.assertEqual(set(area["contract_blockers"]), set(area["missing_contracts"]))
            self.assertIsInstance(area["map_package_file_present"], bool)
            if area_id != "ship_maintenance_bay":
                self.assertIn("no catalog civilian provider", area["contract_blockers"]["civilian_configuration"])
            self.assertTrue(all("asset_path" in value and isinstance(value["package_file_present"], bool)
                                for value in area["asset_package_observations"].values()))
            self.assertEqual(len(area["loot_pairs_beyond_twice_interaction_range"]), 1)
            pair = area["loot_pairs_beyond_twice_interaction_range"][0]
            first, second, distance = expected_pairs[area_id]
            self.assertEqual(pair["markers"], [first, second])
            self.assertAlmostEqual(pair["distance_cm"], distance)
        self.assertIn("not permission", report["scope"])

    def test_loot_pair_test_only_identifies_mathematically_impossible_range(self):
        layout = {"markers": [
            {"kind": "loot", "name": "a", "position": [0, 0, 0]},
            {"kind": "loot", "name": "b", "position": [500, 0, 0]},
            {"kind": "loot", "name": "c", "position": [0, 0, 501]},
            {"kind": "route", "name": "not_loot", "position": [5000, 0, 0]},
        ]}
        pairs = separated_loot_pairs(layout, 250)
        self.assertEqual([pair["markers"] for pair in pairs], [["a", "c"], ["b", "c"]])
        layout["markers"][2]["position"][2] = float("nan")
        with self.assertRaisesRegex(ValueError, "finite and three-dimensional"):
            separated_loot_pairs(layout, 250)
        for invalid in (0, float("nan"), True):
            with self.assertRaisesRegex(ValueError, "positive and finite"):
                separated_loot_pairs(layout, invalid)

    def test_binary_string_probe_is_only_an_observation(self):
        report = module_observation(Path(__file__))
        self.assertTrue(report["present"])
        self.assertEqual(len(report["sha256"]), 64)
        self.assertIn("does not prove", report["interpretation"])
        self.assertTrue(all(isinstance(value, bool) for value in report["ascii_symbol_strings_present"].values()))


if __name__ == "__main__":
    unittest.main()

import copy
import unittest

from validate_layout import load_layout, validate


class LayoutTests(unittest.TestCase):
    def setUp(self):
        self.layout = load_layout()

    def test_authored_layout(self):
        self.assertEqual(validate(self.layout), [])

    def test_blocked_vestibule_detected(self):
        self.layout["walls"].append({"name": "BadWall", "center": [800, 750, 150],
                                     "size": [50, 400, 300]})
        self.assertIn("direct apron route is blocked", validate(self.layout))

    def test_lost_cover_detected(self):
        self.layout["walls"] = [w for w in self.layout["walls"] if w["name"] != "LoopEastScreen"]
        self.assertIn("service route lacks a sightline break from guard post", validate(self.layout))

    def test_blocked_service_corridor_detected(self):
        self.layout["walls"].append({"name": "BadServiceWall", "center": [1600, 2050, 300],
                                     "size": [50, 700, 600]})
        self.assertIn("service-loop route is blocked", validate(self.layout))

    def test_out_of_bounds_marker_detected(self):
        marker = next(m for m in self.layout["markers"] if m["name"] == "PrimaryParcel")
        marker["position"] = [5000, 5000, 100]
        errors = validate(self.layout)
        self.assertIn("marker lacks floor clearance: PrimaryParcel", errors)
        self.assertIn("marker outside nav bounds: PrimaryParcel", errors)

    def test_duplicate_marker_rejected(self):
        self.layout["markers"].append(copy.deepcopy(self.layout["markers"][0]))
        self.assertIn("marker names must be unique", validate(self.layout))


if __name__ == "__main__":
    unittest.main()

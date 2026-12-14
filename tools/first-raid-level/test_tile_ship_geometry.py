import copy
import unittest
from collections import defaultdict
from types import SimpleNamespace
from unittest.mock import patch

import author_level
from tile_ship_geometry import MODULE_SIZES, plan_layout, plan_slab, plan_wall
from validate_ship_layouts import load_layouts


def bounds(center, size):
    return tuple((center[i] - size[i] / 2, center[i] + size[i] / 2) for i in range(3))


def intersection(a, b):
    volume = 1
    for (lo_a, hi_a), (lo_b, hi_b) in zip(a, b):
        volume *= max(0, min(hi_a, hi_b) - max(lo_a, lo_b))
    return volume


def volume(box):
    result = 1
    for low, high in box:
        result *= high - low
    return result


class TileGeometryTests(unittest.TestCase):
    def setUp(self):
        self.layouts = load_layouts()

    def test_complete_exact_tiling_has_no_intra_record_overlaps_or_gaps(self):
        for layout in self.layouts.values():
            groups = defaultdict(list)
            for tile in plan_layout(layout):
                groups[tile["owner"]].append(tile)
                self.assertIn(tile["yaw"], (0, 90))
                local = MODULE_SIZES[tile["module"]]
                expected = local if tile["yaw"] == 0 else (local[1], local[0], local[2])
                self.assertEqual(tile["size"], expected)

            floor = layout["floor"]
            top = floor["center"][2] + floor["size"][2] / 2
            parents = {
                "ShipDeck": bounds(floor["center"], floor["size"]),
                "ShipOverhead": bounds(
                    [floor["center"][0], floor["center"][1], top + layout["clearance_height_cm"] + 50],
                    [floor["size"][0], floor["size"][1], 100],
                ),
            }
            parents.update({wall["name"]: bounds(wall["center"], wall["size"])
                            for wall in layout["walls"]})
            self.assertEqual(set(groups), set(parents))
            for name, tiles in groups.items():
                with self.subTest(area=layout["area_id"], parent=name):
                    boxes = [bounds(tile["center"], tile["size"]) for tile in tiles]
                    parent = parents[name]
                    self.assertTrue(all(intersection(box, parent) == volume(box) for box in boxes))
                    self.assertEqual(sum(volume(box) for box in boxes), volume(parent))
                    for index, box in enumerate(boxes):
                        self.assertTrue(all(intersection(box, other) == 0 for other in boxes[index + 1:]))

    def test_existing_corner_overlaps_are_preserved_not_multiplied(self):
        for layout in self.layouts.values():
            groups = {wall["name"]: plan_wall(wall) for wall in layout["walls"]}
            walls = layout["walls"]
            for index, a in enumerate(walls):
                for b in walls[index + 1:]:
                    expected = intersection(bounds(a["center"], a["size"]), bounds(b["center"], b["size"]))
                    if not expected:
                        continue
                    actual = sum(
                        intersection(bounds(x["center"], x["size"]), bounds(y["center"], y["size"]))
                        for x in groups[a["name"]] for y in groups[b["name"]]
                    )
                    self.assertEqual(actual, expected, (layout["area_id"], a["name"], b["name"]))

    def test_door_apertures_stay_clear_of_all_wall_tiles(self):
        for layout in self.layouts.values():
            tiles = [tile for wall in layout["walls"] for tile in plan_wall(wall)]
            for door in layout["doors"]:
                size = ([50, door["clear_width_cm"], door["clear_height_cm"]]
                        if door["axis"] == "x"
                        else [door["clear_width_cm"], 50, door["clear_height_cm"]])
                opening = bounds(door["center"], size)
                for tile in tiles:
                    self.assertEqual(intersection(opening, bounds(tile["center"], tile["size"])), 0,
                                     (layout["area_id"], door["name"], tile["owner"]))

    def test_twenty_five_cm_end_and_two_cover_heights_have_correct_transforms(self):
        tiles = plan_wall({"name": "end", "center": [337.5, 0, 300], "size": [675, 50, 600]})
        self.assertEqual([t["module"] for t in tiles],
                         ["SM_Bulkhead_300x600", "SM_Bulkhead_300x600",
                          "SM_Bulkhead_50x600", "SM_Bulkhead_25x600"])
        self.assertEqual(tiles[-1]["center"], (662.5, 0, 300))
        self.assertEqual(tiles[-1]["yaw"], 90)
        for height, names in (
            (200, ["SM_Cover_300", "SM_Cover_50"]),
            (250, ["SM_Cover_300x250", "SM_Cover_50x250"]),
        ):
            tiles = plan_wall({"name": "cover", "center": [0, 175, 100],
                               "size": [50, 350, height], "mesh_role": "cover"})
            self.assertEqual([t["module"] for t in tiles], names)
            self.assertEqual([t["center"] for t in tiles], [(0, 150, 100), (0, 325, 100)])
            self.assertEqual([t["yaw"] for t in tiles], [0, 0])

    def test_slab_strips_rotate_without_scaling_and_unsupported_sizes_fail(self):
        tiles = plan_slab("deck", [175, 175, -50], [350, 350, 100], "deck")
        self.assertEqual([(t["module"], t["center"], t["yaw"]) for t in tiles], [
            ("SM_Deck_300", (150, 150, -50), 0),
            ("SM_Deck_50x300", (150, 325, -50), 90),
            ("SM_Deck_50x300", (325, 150, -50), 0),
            ("SM_Deck_50", (325, 325, -50), 0),
        ])
        with self.assertRaisesRegex(ValueError, "unsupported tile length"):
            plan_slab("deck", [0, 0, 0], [325, 300, 100], "deck")
        with self.assertRaisesRegex(ValueError, "unsupported wall role/height"):
            plan_wall({"name": "bad", "center": [0, 0, 0], "size": [50, 300, 225], "mesh_role": "cover"})

    def test_spawn_uses_owned_mesh_collision_and_unscaled_tile_transform(self):
        calls = []

        class Component:
            def set_static_mesh(self, mesh):
                calls.append(("mesh", mesh))

            def set_collision_profile_name(self, name):
                calls.append(("collision", name))

        class Actor:
            static_mesh_component = Component()

            def set_actor_label(self, name):
                calls.append(("label", name))

            def set_editor_property(self, key, value):
                calls.append((key, value))

            def set_actor_scale3d(self, value):
                calls.append(("scale", value))

        class Actors:
            def spawn_actor_from_class(self, cls, position, rotation):
                calls.append(("spawn", position, rotation))
                return Actor()

        fake = SimpleNamespace(StaticMeshActor=object, Vector=lambda *v: v,
                               Rotator=lambda **v: v, Name=lambda value: value)
        tile = plan_wall({"name": "wall", "center": [150, 0, 300], "size": [300, 50, 600]})[0]
        with patch.object(author_level, "unreal", fake, create=True):
            author_level._spawn_geometry(Actors(), {tile["module"]: "approved mesh"}, tile, 3, "area")
        self.assertIn(("spawn", (150, 0, 300), {"yaw": 90}), calls)
        self.assertIn(("mesh", "approved mesh"), calls)
        self.assertIn(("scale", (1, 1, 1)), calls)
        self.assertIn(("collision", "BlockAll"), calls)

    def test_imported_mesh_requires_centered_exact_bounds_and_simple_collision(self):
        def vector(x, y, z):
            return SimpleNamespace(x=x, y=y, z=z)

        mesh = SimpleNamespace(get_bounding_box=lambda: SimpleNamespace(
            min=vector(-25, -150, -300), max=vector(25, 150, 300)))
        fake = SimpleNamespace(EditorStaticMeshLibrary=SimpleNamespace(
            get_simple_collision_count=lambda _: 1))
        author_level._validate_loaded_geometry_asset(fake, mesh, "SM_Bulkhead_300x600")
        mesh.get_bounding_box = lambda: SimpleNamespace(
            min=vector(-25, 0, -300), max=vector(25, 300, 300))
        with self.assertRaisesRegex(RuntimeError, "bounds/pivot"):
            author_level._validate_loaded_geometry_asset(fake, mesh, "SM_Bulkhead_300x600")
        mesh.get_bounding_box = lambda: SimpleNamespace(
            min=vector(-25, -150, -300), max=vector(25, 150, 300))
        fake.EditorStaticMeshLibrary.get_simple_collision_count = lambda _: 0
        with self.assertRaisesRegex(RuntimeError, "simple collision"):
            author_level._validate_loaded_geometry_asset(fake, mesh, "SM_Bulkhead_300x600")

    def test_authored_extraction_stays_unavailable_until_server_activation(self):
        changes = []

        class Endpoint:
            def set_editor_property(self, key, value):
                changes.append(("endpoint", key, value))

        class Sphere:
            def set_sphere_radius(self, value):
                changes.append(("radius", value))

        class Zone:
            def set_editor_property(self, key, value):
                if key not in {"available", "endpoint_id", "zone_radius", "hold_duration_seconds"}:
                    raise AssertionError("Unexpected Unreal Python property: " + key)
                changes.append(("zone", key, value))

            def get_editor_property(self, key):
                if key != "trigger_volume":
                    raise AssertionError(key)
                return Sphere()

        author_level._configure_extraction_zone(
            SimpleNamespace(ProximaExtractionId=Endpoint), Zone(), "test.endpoint", 250, 8)
        self.assertIn(("endpoint", "value", "test.endpoint"), changes)
        self.assertIn(("zone", "available", False), changes)
        self.assertNotIn(("zone", "available", True), changes)
        self.assertIn(("zone", "zone_radius", 250), changes)
        self.assertIn(("zone", "hold_duration_seconds", 8), changes)
        self.assertIn(("radius", 250), changes)

    def test_extraction_zone_uses_marker_root_and_matching_catalog_identity(self):
        for layout in self.layouts.values():
            for marker in (m for m in layout["markers"] if m["kind"] == "extraction"):
                endpoint = layout["runtime_contracts"]["extraction_endpoint_ids"][marker["name"]]
                zone = object()
                with patch.object(author_level, "_spawn_actor", return_value=zone) as spawn, \
                     patch.object(author_level, "_configure_extraction_zone") as configure, \
                     patch.object(author_level, "_validate_extraction_zone") as verify, \
                     patch.object(author_level, "unreal", "ue", create=True):
                    self.assertIs(author_level._spawn_extraction_zone("actors", "class", "interface", layout, marker), zone)
                spawn.assert_called_once_with(
                    "actors", "class", marker["name"], marker["position"], area_id=layout["area_id"],
                    marker_name=marker["name"], catalog_tag="ShipCatalog.Extraction." + endpoint)
                configure.assert_called_once_with("ue", zone, endpoint, 250, 8)
                verify.assert_called_once_with("ue", zone, "interface", layout, marker)

    def test_all_extractions_are_configured_and_reject_bad_reflected_state(self):
        def vector(x, y, z):
            return SimpleNamespace(x=x, y=y, z=z)

        class Endpoint:
            def set_editor_property(self, key, value):
                if key != "value":
                    raise AssertionError(key)
                self.value = value

            def get_editor_property(self, key):
                if key != "value":
                    raise AssertionError(key)
                return self.value

        class Sphere:
            def __init__(self):
                self.radius = 0
                self.responses = {"pawn": "overlap", "visibility": "ignore"}

            def set_sphere_radius(self, value):
                self.radius = value

            def get_unscaled_sphere_radius(self):
                return self.radius

            def get_scaled_sphere_radius(self):
                return self.radius

            def get_collision_enabled(self):
                return "query"

            def get_collision_object_type(self):
                return "dynamic"

            def get_collision_response_to_channel(self, channel):
                return self.responses.get(channel, "ignore")

            def get_editor_property(self, name):
                if name != "generate_overlap_events":
                    raise AssertionError(name)
                return True

        class Zone:
            def __init__(self, pos):
                self.pos, self.sphere, self.values = pos, Sphere(), {}
                self.implements = True

            def set_actor_label(self, name):
                self.label = name

            def set_editor_property(self, name, value):
                if name not in {"tags", "available", "endpoint_id", "zone_radius", "hold_duration_seconds"}:
                    raise AssertionError(name)
                self.values[name] = value

            def get_editor_property(self, name):
                if name in ("trigger_volume", "root_component"):
                    return self.sphere
                return self.values[name]

            def get_actor_location(self):
                return self.pos

            def get_actor_scale3d(self):
                return vector(1, 1, 1)

        class Actors:
            def spawn_actor_from_class(self, cls, position, rotation):
                return Zone(position)

        fake = SimpleNamespace(
            Vector=vector, Rotator=lambda **kwargs: kwargs, Name=lambda value: value,
            ProximaExtractionId=Endpoint, SphereComponent=Sphere,
            SystemLibrary=SimpleNamespace(does_implement_interface=lambda zone, interface: zone.implements),
            CollisionEnabled=SimpleNamespace(QUERY_ONLY="query"),
            CollisionChannel=SimpleNamespace(
                ECC_WORLD_STATIC="static", ECC_WORLD_DYNAMIC="dynamic", ECC_PAWN="pawn",
                ECC_VISIBILITY="visibility", ECC_CAMERA="camera", ECC_PHYSICS_BODY="physics",
                ECC_VEHICLE="vehicle", ECC_DESTRUCTIBLE="destructible"),
            CollisionResponseType=SimpleNamespace(ECR_OVERLAP="overlap", ECR_IGNORE="ignore"))
        with patch.object(author_level, "unreal", fake, create=True):
            for layout in self.layouts.values():
                saved = []
                for marker in (m for m in layout["markers"] if m["kind"] == "extraction"):
                    zone = author_level._spawn_extraction_zone(Actors(), Zone, "interface", layout, marker)
                    saved.append(zone)
                    self.assertFalse(zone.values["available"])
                    self.assertEqual(zone.sphere.radius, 250)
                    zone.sphere.responses["visibility"] = "block"
                    with self.assertRaisesRegex(RuntimeError, "trigger collision"):
                        author_level._validate_extraction_zone(fake, zone, "interface", layout, marker)
                    zone.sphere.responses["visibility"] = "ignore"
                    zone.values["zone_radius"] = float("nan")
                    with self.assertRaisesRegex(RuntimeError, "identity or tuning"):
                        author_level._validate_extraction_zone(fake, zone, "interface", layout, marker)
                    zone.values["zone_radius"] = 250
                    zone.implements = False
                    with self.assertRaisesRegex(RuntimeError, "interactable"):
                        author_level._validate_extraction_zone(fake, zone, "interface", layout, marker)
                    zone.implements = True
                fake.EditorLevelLibrary = SimpleNamespace(get_editor_world=lambda: "world")
                fake.GameplayStatics = SimpleNamespace(get_all_actors_of_class=lambda world, cls: saved)
                classes = {"extraction": "class", "interactable": "interface"}
                author_level._verify_saved_extraction_zones(fake, layout, classes)
                saved[1].values["tags"] = saved[0].values["tags"]
                with self.assertRaisesRegex(RuntimeError, "duplicated"):
                    author_level._verify_saved_extraction_zones(fake, layout, classes)

    def test_catalog_marker_metadata_preserves_runtime_locator_tags(self):
        layout = self.layouts["ship_maintenance_bay"]
        marker = next(m for m in layout["markers"] if m["name"] == "PrimaryParcel")
        changes = {}

        class Actor:
            def set_actor_label(self, name):
                pass

            def set_editor_property(self, key, value):
                changes[key] = value

        fake = SimpleNamespace(Vector=lambda *v: v, Rotator=lambda **v: v, Name=lambda value: value)
        actors = SimpleNamespace(spawn_actor_from_class=lambda *args: Actor())
        with patch.object(author_level, "unreal", fake, create=True):
            author_level._spawn_actor(
                actors, object, marker["name"], marker["position"], area_id=layout["area_id"],
                marker_name=marker["name"], catalog_tag=author_level._catalog_marker_tag(layout, marker))
        self.assertEqual(changes["tags"], [
            "ShipLayout.ship_maintenance_bay", "ShipMarker.PrimaryParcel",
            "ShipCatalog.Loot.shipboard.loot.maintenance_primary_parcel",
        ])
        for name, tag in (
            ("GuardPost", "ShipCatalog.Encounter.shipboard.encounter.maintenance_watch"),
            ("CivilianPostAnchor", "ShipCatalog.Provider.shipboard.npc.iven_daro"),
            ("ApronReturn", "ShipCatalog.Extraction.ship_maintenance_bay.apron_return"),
        ):
            target = next(m for m in layout["markers"] if m["name"] == name)
            self.assertEqual(author_level._catalog_marker_tag(layout, target), tag)

    def test_unapproved_or_incomplete_tiled_collision_contract_is_rejected(self):
        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        contracts = layout["runtime_contracts"]
        for key in ("extraction_endpoint_ids", "extraction_radius_cm", "extraction_hold_seconds",
                    "guard_configuration", "civilian_configuration", "environmental_object_bindings",
                    "loot_interaction_policy", "approved_loot_catalog", "npc_corpse_drop_policy",
                    "corpse_custody_consequence_provider", "playable_startup_contract",
                    "dynamic_navigation", "door_swing_clearance"):
            contracts[key] = "test only"
        for key in ("door_mesh_asset", "door_frame_asset"):
            contracts[key] = {"test": "test only"}
        contracts["loot_target"] = {"test": "test only"}
        names = {tile["module"] for tile in plan_layout(layout)}
        modules = {
            name: {"asset_path": f"/Game/ShipLayouts/Assets/{name}.{name}",
                   "source_path": f"content/ship-art/kit/{name}.obj",
                   "base_size_cm": list(MODULE_SIZES[name]), "owner_approved": True,
                   "collision_box_matches_bounds": True}
            for name in names
        }
        contracts["geometry_assets"] = {"owner_approved": True,
                                        "collision_owner": "static_mesh_components", "modules": modules}
        chosen = next(iter(names))
        modules[chosen]["collision_box_matches_bounds"] = False
        with self.assertRaisesRegex(RuntimeError, "simple-box collision contract"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        modules[chosen]["collision_box_matches_bounds"] = True
        modules[chosen]["base_size_cm"][0] += 1
        with self.assertRaisesRegex(RuntimeError, "unscaled authored dimensions"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        modules[chosen]["base_size_cm"][0] -= 1
        contracts["door_mesh_asset"] = {
            "asset_path": "/Game/ShipArt/Doors/SM_ShipDoor_Leaf.SM_ShipDoor_Leaf",
            "owner_approved": True, "bounds_min_cm": [-4, 0, 0], "bounds_max_cm": [4, 296, 396],
            "source_path": "content/ship-art/doors/SM_ShipDoor_Leaf.obj",
        }
        contracts["door_frame_asset"] = {
            "asset_path": "/Game/ShipArt/Doors/SM_ShipDoor_Frame.SM_ShipDoor_Frame",
            "owner_approved": True, "bounds_min_cm": [-12, -16, 0], "bounds_max_cm": [12, 316, 416],
            "source_path": "content/ship-art/doors/SM_ShipDoor_Frame.obj",
        }
        contracts["door_swing_clearance"] = "verified_for_tiled_collision"
        contracts["extraction_endpoint_ids"] = {"ApronReturn": "same", "ServiceReturn": " same "}
        with self.assertRaisesRegex(RuntimeError, "distinct approved extraction"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["extraction_endpoint_ids"] = {"ApronReturn": "test-only-one"}
        with self.assertRaisesRegex(RuntimeError, "bind every extraction marker"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["extraction_endpoint_ids"] = {
            "ApronReturn": "test-only-one", "ServiceReturn": "test-only-two", "Other": "test-only-three"}
        with self.assertRaisesRegex(RuntimeError, "bind every extraction marker"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["extraction_endpoint_ids"] = {"ApronReturn": "test-only-one", "ServiceReturn": "test-only-two"}
        contracts["extraction_radius_cm"] = True
        with self.assertRaisesRegex(RuntimeError, "extraction_radius_cm"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["extraction_radius_cm"] = 100
        contracts["extraction_hold_seconds"] = 1
        with self.assertRaisesRegex(RuntimeError, "composition and binding are not fully implemented and verified"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])


if __name__ == "__main__":
    unittest.main()

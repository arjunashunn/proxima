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
            slab_h = floor["size"][2]
            top = floor["center"][2] + slab_h / 2
            parents = {
                "ShipDeck": bounds(floor["center"], floor["size"]),
                "ShipOverhead": bounds(
                    [floor["center"][0], floor["center"][1], top + layout["clearance_height_cm"] + slab_h / 2],
                    [floor["size"][0], floor["size"][1], slab_h],
                ),
            }
            for deck in (layout.get("verticality") or {}).get("decks", []):
                if deck.get("deck_index", 0) > 0:
                    for slab in deck.get("slabs", []):
                        parents[slab["name"]] = bounds(slab["center"], slab["size"])
            parents.update({wall["name"]: bounds(wall["center"], wall["size"])
                            for wall in layout["walls"]})
            self.assertEqual(set(groups), set(parents))
            for name, tiles in groups.items():
                with self.subTest(area=layout["area_id"], parent=name):
                    boxes = sorted(
                        (bounds(tile["center"], tile["size"]) for tile in tiles),
                        key=lambda b: (b[0][0], b[1][0], b[2][0]),
                    )
                    parent = parents[name]
                    self.assertTrue(all(intersection(box, parent) == volume(box) for box in boxes))
                    self.assertEqual(sum(volume(box) for box in boxes), volume(parent))
                    for index, box in enumerate(boxes):
                        hi_x = box[0][1]
                        for other in boxes[index + 1:]:
                            if other[0][0] >= hi_x:
                                break
                            self.assertEqual(intersection(box, other), 0)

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

            def set_editor_property(self, key, value):
                calls.append((key, value))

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
        calls.clear()
        deck = plan_layout(self.layouts["ship_maintenance_bay"])[0]
        with patch.object(author_level, "unreal", fake, create=True):
            author_level._spawn_geometry(Actors(), {deck["module"]: "mesh"}, deck, 0, "area", True)
        self.assertIn(("collision", "NoCollision"), calls)
        self.assertIn(("can_ever_affect_navigation", False), calls)

    def test_imported_mesh_requires_centered_exact_bounds_and_simple_collision(self):
        def vector(x, y, z):
            return SimpleNamespace(x=x, y=y, z=z)

        class Props:
            def __init__(self, **values):
                self.values = values

            def get_editor_property(self, key):
                return self.values[key]

        box = Props(center=vector(0, 0, 0), rotation=SimpleNamespace(roll=0, pitch=0, yaw=0),
                    x=50, y=300, z=600)
        aggregate = Props(box_elems=[box])
        mesh = SimpleNamespace(get_bounding_box=lambda: SimpleNamespace(
            min=vector(-25, -150, -300), max=vector(25, 150, 300)),
            get_editor_property=lambda key: Props(agg_geom=aggregate) if key == "body_setup" else None)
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
        fake.EditorStaticMeshLibrary.get_simple_collision_count = lambda _: 1
        aggregate.values["box_elems"] = []
        with self.assertRaisesRegex(RuntimeError, "cannot be inspected"):
            author_level._validate_loaded_geometry_asset(fake, mesh, "SM_Bulkhead_300x600")
        aggregate.values["box_elems"] = [box]
        for key, bad in (("x", 49), ("center", vector(1, 0, 0)),
                         ("rotation", SimpleNamespace(roll=0, pitch=0, yaw=float("nan")))):
            good = box.values[key]
            box.values[key] = bad
            with self.subTest(key=key), self.assertRaisesRegex(RuntimeError, "collision box does not match"):
                author_level._validate_loaded_geometry_asset(fake, mesh, "SM_Bulkhead_300x600")
            box.values[key] = good

    def test_door_bounds_use_hinge_pivot_not_just_dimensions(self):
        def vector(x, y, z):
            return SimpleNamespace(x=x, y=y, z=z)
        mesh = SimpleNamespace(get_bounding_box=lambda: SimpleNamespace(
            min=vector(-4, 0, 0), max=vector(4, 296, 396)))
        author_level._validate_mesh_bounds(mesh, "leaf", [-4, 0, 0], [4, 296, 396])
        mesh.get_bounding_box = lambda: SimpleNamespace(
            min=vector(-4, -148, 0), max=vector(4, 148, 396))
        with self.assertRaisesRegex(RuntimeError, "bounds/pivot"):
            author_level._validate_mesh_bounds(mesh, "leaf", [-4, 0, 0], [4, 296, 396])

    def test_continuous_deck_matches_each_layout_and_rejects_bad_collision(self):
        def vector(x, y, z):
            return SimpleNamespace(x=x, y=y, z=z)

        class Box:
            def __init__(self):
                self.extent = vector(0, 0, 0)
                self.values = {}
                self.profile = ""
                self.responses = {"pawn": "block", "visibility": "block", "camera": "block"}
                self.simulating = False

            def set_mobility(self, mobility): self.values["mobility"] = mobility
            def set_box_extent(self, value): self.extent = value
            def set_collision_profile_name(self, value): self.profile = value
            def set_editor_property(self, key, value): self.values[key] = value
            def get_editor_property(self, key): return self.values[key]
            def get_unscaled_box_extent(self): return self.extent
            def get_scaled_box_extent(self): return self.extent
            def get_collision_enabled(self): return "query_physics"
            def get_collision_object_type(self): return "world_static"
            def get_collision_profile_name(self): return self.profile
            def get_collision_response_to_channel(self, channel): return self.responses[channel]
            def is_simulating_physics(self): return self.simulating

        class Actor:
            def __init__(self, pos):
                self.pos, self.box, self.values = pos, Box(), {}

            def set_actor_label(self, value): self.label = value
            def get_actor_label(self): return self.label
            def set_editor_property(self, key, value): self.values[key] = value
            def get_editor_property(self, key):
                return self.box if key == "root_component" else self.values[key]
            def get_actor_location(self): return self.pos
            def get_actor_rotation(self): return SimpleNamespace(roll=0, pitch=0, yaw=0)
            def get_actor_scale3d(self): return vector(1, 1, 1)
            def get_actor_enable_collision(self): return True

        fake = SimpleNamespace(
            Vector=vector, Rotator=lambda **kwargs: kwargs, Name=lambda value: value,
            TriggerBox=object, BoxComponent=Box, ComponentMobility=SimpleNamespace(STATIC="static"),
            CollisionEnabled=SimpleNamespace(QUERY_AND_PHYSICS="query_physics"),
            CollisionChannel=SimpleNamespace(ECC_WORLD_STATIC="world_static", ECC_PAWN="pawn",
                                             ECC_VISIBILITY="visibility", ECC_CAMERA="camera"),
            CollisionResponseType=SimpleNamespace(ECR_BLOCK="block"))
        actors = []
        subsystem = SimpleNamespace(spawn_actor_from_class=lambda cls, pos, rotation: (
            actors.append(Actor(pos)) or actors[-1]))
        fake.EditorLevelLibrary = SimpleNamespace(get_editor_world=lambda: "world")
        fake.GameplayStatics = SimpleNamespace(get_all_actors_of_class=lambda world, cls: actors)
        with patch.object(author_level, "unreal", fake, create=True):
            for layout in self.layouts.values():
                actors.clear()
                actor = author_level._spawn_box_deck(fake, subsystem, layout)
                self.assertEqual((actor.box.extent.x, actor.box.extent.y, actor.box.extent.z),
                                 tuple(v / 2 for v in layout["floor"]["size"]))
                author_level._verify_saved_box_deck(fake, layout)
                actor.box.values["can_ever_affect_navigation"] = False
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._verify_saved_box_deck(fake, layout)
                actor.box.values["can_ever_affect_navigation"] = True
                actor.box.simulating = True
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._validate_box_deck(fake, actor, layout)
                actor.box.simulating = False
                actor.box.responses["visibility"] = "ignore"
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._validate_box_deck(fake, actor, layout)
                actor.box.responses["visibility"] = "block"
                actor.box.responses["camera"] = "ignore"
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._validate_box_deck(fake, actor, layout)
                actor.box.responses["camera"] = "block"
                actor.box.extent.x += 1
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._validate_box_deck(fake, actor, layout)
                actor.box.extent.x -= 1
                actor.values["is_editor_only_actor"] = True
                with self.assertRaisesRegex(RuntimeError, "deck box differs"):
                    author_level._validate_box_deck(fake, actor, layout)

    def test_reloaded_geometry_requires_exact_mesh_transform_collision_and_identity(self):
        def vector(values):
            return SimpleNamespace(x=values[0], y=values[1], z=values[2])

        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        tiles = plan_layout(layout)[:2]
        modules = {tile["module"]: {"asset_path": "/Game/Kit/" + tile["module"]}
                   for tile in tiles}
        layout["runtime_contracts"]["geometry_assets"] = {"modules": modules}

        class Actor:
            def __init__(self, index, tile):
                self.label = f"{tile['owner']}_{index:04d}"
                self.location = vector(tile["center"])
                self.rotation = SimpleNamespace(roll=0, pitch=0, yaw=tile["yaw"])
                self.scale = vector((1, 1, 1))
                self.tags = ["ShipLayout." + layout["area_id"]]
                self.profile = "BlockAll"
                self.can_nav = False
                self.mesh = SimpleNamespace(get_path_name=lambda: modules[tile["module"]]["asset_path"])
                self.static_mesh_component = self

            def get_actor_label(self): return self.label
            def get_actor_location(self): return self.location
            def get_actor_rotation(self): return self.rotation
            def get_actor_scale3d(self): return self.scale
            def get_collision_profile_name(self): return self.profile
            def get_collision_enabled(self): return "none" if self.profile == "NoCollision" else "query"
            def get_editor_property(self, key):
                return {"tags": self.tags, "static_mesh": self.mesh,
                        "can_ever_affect_navigation": self.can_nav}[key]

        actors = [Actor(index, tile) for index, tile in enumerate(tiles)]
        fake = SimpleNamespace(
            EditorLevelLibrary=SimpleNamespace(get_editor_world=lambda: "world"),
            GameplayStatics=SimpleNamespace(get_all_actors_of_class=lambda world, cls: actors),
            StaticMeshActor=object, CollisionEnabled=SimpleNamespace(NO_COLLISION="none"))
        author_level._verify_saved_geometry(fake, layout, tiles)
        layout["runtime_contracts"]["geometry_assets"]["collision_owner"] = author_level.BOX_DECK_OWNER
        for actor in actors:
            actor.profile = "NoCollision"
        author_level._verify_saved_geometry(fake, layout, tiles)
        actors[0].can_nav = True
        with self.assertRaisesRegex(RuntimeError, "collision differs"):
            author_level._verify_saved_geometry(fake, layout, tiles)
        actors[0].can_nav = False
        layout["runtime_contracts"]["geometry_assets"]["collision_owner"] = "static_mesh_components"
        for actor in actors:
            actor.profile = "BlockAll"
        actors[0].profile = "NoCollision"
        with self.assertRaisesRegex(RuntimeError, "collision differs"):
            author_level._verify_saved_geometry(fake, layout, tiles)
        actors[0].profile = "BlockAll"
        actors[0].location.x += 1
        with self.assertRaisesRegex(RuntimeError, "transform"):
            author_level._verify_saved_geometry(fake, layout, tiles)
        actors[0].location.x -= 1
        actors[0].mesh = None
        with self.assertRaisesRegex(RuntimeError, "mesh"):
            author_level._verify_saved_geometry(fake, layout, tiles)
        actors.pop()
        with self.assertRaisesRegex(RuntimeError, "missing, extra or duplicated"):
            author_level._verify_saved_geometry(fake, layout, tiles)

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

    @patch("author_level.validate_drafts", return_value=[])
    def test_unapproved_or_incomplete_tiled_collision_contract_is_rejected(self, _draft_gate):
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
        from tile_ship_geometry import MACRO_MODULES
        names = {tile["module"] for tile in plan_layout(layout)}
        modules = {
            name: {
                "asset_path": (
                    f"/Game/ShipArt/Verticality/{name}.{name}"
                    if name in MACRO_MODULES
                    else f"/Game/ShipLayouts/Geometry/{name}.{name}"
                ),
                "source_path": (
                    f"content/ship-art/verticality/{name}.fbx"
                    if name in MACRO_MODULES
                    else f"content/ship-art/kit/{name}.obj"
                ),
                "base_size_cm": list(MODULE_SIZES[name]),
                "owner_approved": True,
                "collision_box_matches_bounds": True,
            }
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
            "asset_path": "/Game/ShipLayouts/Geometry/SM_RaidDoor_300x400.SM_RaidDoor_300x400",
            "owner_approved": True, "bounds_min_cm": [-4, 0, 0], "bounds_max_cm": [4, 296, 396],
            "source_path": "content/ship-art/doors/SM_ShipDoor_Leaf.obj",
        }
        contracts["door_frame_asset"] = {
            "asset_path": "/Game/ShipLayouts/Geometry/SM_RaidDoorFrame_300x400.SM_RaidDoorFrame_300x400",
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
        contracts["environmental_object_bindings"] = {
            "status": "approved", "owner_approved": True, "bindings": [{"id": "Prop1"}],
        }
        contracts["dynamic_navigation"] = {
            "status": "approved", "runtime_generation": "Dynamic", "verified": True,
        }
        self.assertIn(
            layout["area_id"],
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"]),
        )
        contracts["geometry_assets"]["collision_owner"] = author_level.BOX_DECK_OWNER
        with self.assertRaisesRegex(RuntimeError, "continuous box deck requires explicit owner approval"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["geometry_assets"]["box_deck_owner_approved"] = True
        with self.assertRaisesRegex(RuntimeError, "door sweeps against the selected collision layout"):
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"])
        contracts["door_swing_clearance"] = "verified_for_box_deck_and_tiled_walls"
        self.assertIn(
            layout["area_id"],
            author_level._validate_runtime_contracts({layout["area_id"]: layout}, layout["area_id"]),
        )

    def test_author_level_cli_flags_and_sector_materials_and_door_bindings(self):
        self.assertIsNone(author_level._selected_area_id(["author_level.py", "--all"]))
        self.assertEqual(
            author_level._selected_area_id(["author_level.py", "--layout", "content/ship-layouts/ship_transit_concourse.json"]),
            "ship_transit_concourse",
        )
        self.assertEqual(
            author_level._selected_area_id(["author_level.py", "--area-id", "ship_reclamation_plant"]),
            "ship_reclamation_plant",
        )
        for area_id, layout in self.layouts.items():
            self.assertTrue(author_level._uses_box_deck(layout))
            self.assertIn(area_id, author_level.SECTOR_LIGHTING_PROFILES)
            self.assertIn(area_id, author_level.SECTOR_MATERIAL_ROLES)

        assigned = {}

        class MeshComp:
            def __init__(self, label):
                self.label = label

            def set_static_mesh(self, mesh):
                assigned[self.label + "_mesh"] = mesh

        class DoorActor:
            def __init__(self):
                self.comps = {"door_frame_mesh": MeshComp("frame"), "door_mesh": MeshComp("leaf")}

            def get_editor_property(self, key):
                return self.comps[key]

            def set_editor_property(self, key, value):
                assigned[key] = value

        author_level._configure_door_actor(
            DoorActor(), {"frame": "FRAME_ASSET", "leaf": "LEAF_ASSET"}, {"editor_properties": {}}, "EntryDoor",
        )
        self.assertEqual(assigned["door_frame_asset"], "FRAME_ASSET")
        self.assertEqual(assigned["door_mesh_asset"], "LEAF_ASSET")
        self.assertEqual(assigned["frame_mesh"], "FRAME_ASSET")
        self.assertEqual(assigned["leaf_mesh"], "LEAF_ASSET")

    def test_reloaded_geometry_ignores_decorative_ship_prop_actors(self):
        def vector(values):
            return SimpleNamespace(x=values[0], y=values[1], z=values[2])

        layout = copy.deepcopy(self.layouts["ship_maintenance_bay"])
        tiles = plan_layout(layout)[:1]
        tile = tiles[0]
        expected_path = layout["runtime_contracts"]["geometry_assets"]["modules"][tile["module"]]["asset_path"]

        class StructuralActor:
            def __init__(self):
                self.static_mesh_component = self
                self.mesh = SimpleNamespace(get_path_name=lambda: expected_path)

            def get_actor_label(self): return f"{tile['owner']}_0000"
            def get_actor_location(self): return vector(tile["center"])
            def get_actor_rotation(self): return SimpleNamespace(roll=0, pitch=0, yaw=tile["yaw"])
            def get_actor_scale3d(self): return vector((1, 1, 1))
            def get_collision_profile_name(self): return "NoCollision"
            def get_collision_enabled(self): return "none"
            def get_editor_property(self, key):
                return {
                    "tags": ["ShipLayout." + layout["area_id"]],
                    "static_mesh": self.mesh,
                    "can_ever_affect_navigation": False,
                }[key]

        class PropActor:
            def get_editor_property(self, key):
                return ["ShipLayout." + layout["area_id"], "ShipProp.Maint_Bench_EntryWest"]

        fake = SimpleNamespace(
            EditorLevelLibrary=SimpleNamespace(get_editor_world=lambda: "world"),
            GameplayStatics=SimpleNamespace(get_all_actors_of_class=lambda w, c: [StructuralActor(), PropActor()]),
            StaticMeshActor=object,
            CollisionEnabled=SimpleNamespace(NO_COLLISION="none"),
        )
        author_level._verify_saved_geometry(fake, layout, tiles)

    def test_fps_capture_views_cover_all_maps_at_eye_level_inside_interior(self):
        import capture_fps_views

        plan = capture_fps_views.build_capture_plan(["capture_fps_views.py"])
        self.assertEqual(plan["width"], 1920)
        self.assertEqual(plan["height"], 1080)
        covered_areas = {view["area_id"] for view in plan["views"]}
        self.assertEqual(covered_areas, set(self.layouts))
        for view in plan["views"]:
            layout = self.layouts[view["area_id"]]
            self.assertEqual(view["map"], layout["map"])
            self.assertEqual(view["position"][2], 165.0)
            floor = layout["floor"]
            xmin = floor["center"][0] - floor["size"][0] / 2 + 50
            xmax = floor["center"][0] + floor["size"][0] / 2 - 50
            ymin = floor["center"][1] - floor["size"][1] / 2 + 50
            ymax = floor["center"][1] + floor["size"][1] / 2 - 50
            x, y, _ = view["position"]
            self.assertTrue(xmin <= x <= xmax and ymin <= y <= ymax, view["id"])
            for wall in layout["walls"]:
                wx, wy, _ = wall["center"]
                wsx, wsy, _ = wall["size"]
                self.assertFalse(
                    abs(x - wx) < wsx / 2 + 20 and abs(y - wy) < wsy / 2 + 20,
                    f"{view['id']} camera overlaps wall {wall['name']}",
                )


    def test_hism_plan_and_actor_spawner_batch_multi_story_geometry(self):
        class FakeHISM:
            def __init__(self):
                self.mesh = None
                self.profile = None
                self.props = {}
                self.instances = []

            def set_static_mesh(self, mesh):
                self.mesh = mesh

            def set_collision_profile_name(self, profile):
                self.profile = profile

            def set_editor_property(self, key, value):
                self.props[key] = value

            def add_instances(self, transforms, _ret, _world, _nav):
                self.instances.extend(transforms)

            def get_instance_count(self):
                return len(self.instances)

        class FakeActor:
            def __init__(self):
                self.label = ""
                self.tags = []
                self.hism = FakeHISM()

            def set_actor_label(self, label):
                self.label = label

            def get_actor_label(self):
                return self.label

            def set_editor_property(self, key, value):
                if key == "tags":
                    self.tags = value

            def get_editor_property(self, key):
                return self.tags if key == "tags" else None

            def get_component_by_class(self, _cls):
                return self.hism

        spawned = []

        class FakeActors:
            def spawn_actor_from_class(self, _cls, _pos, _rot):
                actor = FakeActor()
                spawned.append(actor)
                return actor

        class FakeSubsys:
            def k2_gather_subobject_data_for_instance(self, actor):
                return [actor]

            def add_new_subobject(self, params):
                return params.parent_handle, ""

        fake = SimpleNamespace(
            Actor=FakeActor,
            HierarchicalInstancedStaticMeshComponent=FakeHISM,
            SubobjectDataSubsystem=FakeSubsys,
            AddNewSubobjectParams=lambda **kw: SimpleNamespace(**kw),
            get_engine_subsystem=lambda _cls: FakeSubsys(),
            ComponentMobility=SimpleNamespace(STATIC="static"),
            Vector=lambda *v: v,
            Rotator=lambda **kw: kw,
            Transform=lambda **kw: kw,
            Name=lambda s: s,
            EditorLevelLibrary=SimpleNamespace(get_editor_world=lambda: "world"),
            GameplayStatics=SimpleNamespace(get_all_actors_of_class=lambda _w, _c: spawned),
        )
        layout = self.layouts["ship_command_deck"]
        batches = author_level.build_hism_plan(layout)
        self.assertGreaterEqual(len(batches), 12)
        self.assertLessEqual(len(batches), 30)
        expected_counts = {}
        with patch.object(author_level, "unreal", fake, create=True):
            for batch in batches:
                author_level._spawn_hism_actor(
                    fake, FakeActors(), batch, "MESH_" + batch["mesh_key"], (1.0, 1.0, 1.0), layout["area_id"],
                )
                expected_counts[batch["label"]] = len(batch["instances"])
            author_level._verify_saved_hism_actors(fake, layout, expected_counts)
            # Confirm mismatch detection fails loudly
            spawned[0].hism.instances.pop()
            with self.assertRaisesRegex(RuntimeError, "instance count mismatch"):
                author_level._verify_saved_hism_actors(fake, layout, expected_counts)


if __name__ == "__main__":
    unittest.main()

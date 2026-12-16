"""Plan and exercise explicitly bounded static-geometry capsule/LOS probes."""
from collections import deque
import math

from tile_ship_geometry import plan_layout


RADIUS = 42.0
HALF_HEIGHT = 96.0
FOOT_GAP = 1.0


from validate_ship_layouts import _door_deck, _grid_model, _marker_deck


def plan_paths(layout):
    """Use padded multi-deck layout geometry only to propose routes, not certify them."""
    floor = layout["floor"]
    step = layout["grid_cm"]
    xmin = floor["center"][0] - floor["size"][0] / 2
    ymin = floor["center"][1] - floor["size"][1] / 2
    story_h = (layout.get("verticality") or {}).get("story_height_cm", 450)

    cell, walkable, _door_cells, ramp_edges, origin, nx, ny, plane = _grid_model(layout)
    if origin < 0 or not walkable[origin]:
        raise ValueError("PlayerStart has no proposed clearance cell")

    def center_xy(idx):
        rem = idx % plane
        gx, gy = divmod(rem, ny)
        return (xmin + (gx + 0.5) * step, ymin + (gy + 0.5) * step)

    markers = {m["name"]: m for m in layout["markers"]}
    start = markers["PlayerStart"]["position"]
    parents = {origin: None}
    pending = deque([origin])
    while pending:
        idx = pending.popleft()
        rem = idx % plane
        gx, gy = divmod(rem, ny)
        if gx + 1 < nx:
            n = idx + ny
            if walkable[n] and n not in parents:
                parents[n] = idx
                pending.append(n)
        if gx > 0:
            n = idx - ny
            if walkable[n] and n not in parents:
                parents[n] = idx
                pending.append(n)
        if gy + 1 < ny:
            n = idx + 1
            if walkable[n] and n not in parents:
                parents[n] = idx
                pending.append(n)
        if gy > 0:
            n = idx - 1
            if walkable[n] and n not in parents:
                parents[n] = idx
                pending.append(n)
        if idx in ramp_edges:
            for linked in ramp_edges[idx]:
                if walkable[linked] and linked not in parents:
                    parents[linked] = idx
                    pending.append(linked)

    def path_to(pos, deck):
        goal = cell(pos, deck)
        if goal not in parents:
            raise ValueError("Target has no proposed padded route: " + repr(pos))
        nodes = []
        while goal is not None:
            nodes.append(goal)
            goal = parents[goal]
        nodes.reverse()
        points = [tuple(start[:2])] + [center_xy(n) for n in nodes] + [tuple(pos[:2])]
        compact = [points[0]]
        for point in points[1:]:
            if point == compact[-1]:
                continue
            if len(compact) >= 2:
                a, b = compact[-2:]
                if ((b[0] - a[0]) * (point[1] - b[1]) ==
                        (b[1] - a[1]) * (point[0] - b[0]) and
                        (b[0] - a[0]) * (point[0] - b[0]) +
                        (b[1] - a[1]) * (point[1] - b[1]) >= 0):
                    compact[-1] = point
                    continue
            compact.append(point)
        return compact

    return {
        "marker_routes": {
            name: path_to(marker["position"], _marker_deck(marker, story_h))
            for name, marker in markers.items()
        },
        "door_routes": {
            door["name"]: path_to(door["center"], _door_deck(door, story_h))
            for door in layout["doors"]
        },
    }


def door_crossing(door):
    x, y, _ = door["center"]
    return ([(x - 125, y), (x + 125, y)] if door["axis"] == "x"
            else [(x, y - 125), (x, y + 125)])


def validate_study_records(layout, tile_records, marker_records, mesh_prefix):
    expected_tiles = {"Study_%s_%04d" % (tile["owner"], index): tile
                      for index, tile in enumerate(plan_layout(layout))}
    expected_markers = {"Study_" + marker["name"]: marker for marker in layout["markers"]}

    def unique(records, expected):
        mapped = {entry["label"]: entry for entry in records}
        if len(mapped) != len(records) or set(mapped) != set(expected):
            raise ValueError("Study actor labels are missing, extra or duplicated")
        return mapped

    def close(actual, expected):
        return len(actual) == len(expected) and all(abs(a - b) <= 0.1 for a, b in zip(actual, expected))

    for label, actual in unique(tile_records, expected_tiles).items():
        expected = expected_tiles[label]
        rotation = actual["rotation"]
        yaw_error = (rotation[2] - expected["yaw"] + 180) % 360 - 180
        if (not close(actual["position"], expected["center"]) or
                not close(actual["scale"], (1, 1, 1)) or
                not close((rotation[0], rotation[1], yaw_error), (0, 0, 0)) or
                actual["mesh"] != mesh_prefix + expected["module"] + "." + expected["module"] or
                actual["collision"] != "BlockAll"):
            raise ValueError("Study tile transform, mesh or collision changed: " + label)
    for label, actual in unique(marker_records, expected_markers).items():
        if not close(actual["position"], expected_markers[label]["position"]):
            raise ValueError("Study marker position changed: " + label)


def extraction_targets(layout, catalog):
    range_cm = catalog["loot_policy"]["interaction"]["max_range_cm"]
    if isinstance(range_cm, bool) or not isinstance(range_cm, (int, float)) or not math.isfinite(range_cm) or range_cm <= 0:
        raise ValueError("Invalid catalog interaction range")
    contracts = layout["runtime_contracts"]
    markers = {m["name"]: m for m in layout["markers"] if m["kind"] == "extraction"}
    records = [entry for entry in catalog["extractions"] if entry["map_id"] == layout["area_id"]]
    if len(records) != len(markers):
        raise ValueError("Extraction catalog/marker count mismatch")
    results = {}
    for record in records:
        name = record["marker_id"]
        if (name not in markers or name in results or
                record["endpoint_id"] != contracts["extraction_endpoint_ids"].get(name) or
                record["radius_cm"] != contracts["extraction_radius_cm"] or
                record["hold_seconds"] != contracts["extraction_hold_seconds"] or
                record["availability_policy"] != "server_validated"):
            raise ValueError("Extraction endpoint contract mismatch: " + name)
        if any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v) or v <= 0
               for v in (record["radius_cm"], record["hold_seconds"])):
            raise ValueError("Invalid extraction tuning: " + name)
        results[name] = {"endpoint_id": record["endpoint_id"], "root_cm": markers[name]["position"],
                         "radius_cm": record["radius_cm"], "hold_seconds": record["hold_seconds"],
                         "max_interaction_range_cm": range_cm}
    return results


def checks_passed(checks):
    if "error" in checks:
        return False
    for group in ("marker_paths", "door_paths", "door_crossings", "explicit_routes"):
        if not checks.get(group) or not all(item.get("clear") is True for item in checks[group].values()):
            return False
    if not checks.get("marker_obstruction") or not all(
            item.get("capsule_clear") is True for item in checks["marker_obstruction"].values()):
        return False
    if not checks.get("marker_approach_visibility") or not all(
            item.get("has_clear_sample") is True for item in checks["marker_approach_visibility"].values()):
        return False
    return bool(checks.get("calibration")) and all(checks["calibration"].values())


def run_engine_checks(unreal, world, layout, catalog):
    plans = plan_paths(layout)
    extractions = extraction_targets(layout, catalog)
    floor_z = layout["floor"]["center"][2] + layout["floor"]["size"][2] / 2
    z = floor_z + HALF_HEIGHT + FOOT_GAP
    object_types = [unreal.ObjectTypeQuery.OBJECT_TYPE_QUERY1]
    draw_none = unreal.DrawDebugTrace.NONE

    def vec2(point, height=z):
        return unreal.Vector(point[0], point[1], height)

    def label(hit):
        return str(hit) if hit is not None else None

    def blocked(hit):
        if hit is None:
            return False
        if not isinstance(hit, unreal.HitResult):
            raise RuntimeError("Unexpected Unreal trace result type")
        return True

    def sweep(a, b):
        hit = unreal.SystemLibrary.capsule_trace_single_for_objects(
            world, vec2(a), vec2(b), RADIUS, HALF_HEIGHT, object_types,
            False, [], draw_none, True)
        return {"clear": not blocked(hit), "hit": label(hit)}

    def path_check(points):
        failures = []
        unsupported = []
        sample_count = 0
        for a, b in zip(points, points[1:]):
            result = sweep(a, b)
            if not result["clear"]:
                failures.append({"from": a, "to": b, "hit": result["hit"]})
            steps = max(1, math.ceil(math.dist(a[:2], b[:2]) / 100))
            for index in range(steps + 1):
                position = (a[0] + (b[0] - a[0]) * index / steps,
                            a[1] + (b[1] - a[1]) * index / steps)
                sample_count += 1
                if not has_floor(position):
                    unsupported.append(position)
        return {"clear": not failures and not unsupported, "segments": len(points) - 1,
                "failures": failures, "floor_samples": sample_count, "unsupported_samples": unsupported}

    floor_cache = {}

    def has_floor(pos):
        key = tuple(round(v, 4) for v in pos[:2])
        if key not in floor_cache:
            hit = unreal.SystemLibrary.line_trace_single_for_objects(
                world, vec2(pos, floor_z + 10), vec2(pos, floor_z - 10), object_types,
                False, [], draw_none, True)
            floor_cache[key] = blocked(hit)
        return floor_cache[key]

    def overlap(pos):
        hits = unreal.SystemLibrary.capsule_overlap_actors(
            world, vec2(pos), RADIUS, HALF_HEIGHT, object_types, unreal.StaticMeshActor, [])
        return [actor.get_actor_label() for actor in hits] if hits else []

    markers = {m["name"]: m for m in layout["markers"]}
    spawn = markers["PlayerStart"]["position"]
    floor_sweep = unreal.SystemLibrary.capsule_trace_single_for_objects(
        world, vec2(spawn), vec2(spawn, floor_z - 10), RADIUS, HALF_HEIGHT, object_types,
        False, [], draw_none, True)
    floor_ray = unreal.SystemLibrary.line_trace_single(
        world, vec2(spawn, floor_z + 160), vec2(spawn, floor_z - 10),
        unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], draw_none, True)
    clear_sweep = unreal.SystemLibrary.capsule_trace_single_for_objects(
        world, vec2(spawn), vec2((spawn[0] + 1, spawn[1])), RADIUS, HALF_HEIGHT, object_types,
        False, [], draw_none, True)
    clear_ray = unreal.SystemLibrary.line_trace_single(
        world, vec2(spawn, floor_z + 160), vec2((spawn[0] + 1, spawn[1]), floor_z + 160),
        unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], draw_none, True)
    if not blocked(floor_sweep) or not blocked(floor_ray) or blocked(clear_sweep) or blocked(clear_ray):
        raise RuntimeError("Trace calibration failed: expected deck hits and clear spawn-space traces")
    if not has_floor(spawn):
        raise RuntimeError("Trace calibration failed: WorldStatic floor sample missed deck")
    marker_checks = {}
    for name, marker in markers.items():
        hits = overlap(marker["position"])
        marker_checks[name] = {"kind": marker["kind"], "capsule_clear": not hits, "hits": hits}

    marker_routes = {name: path_check(points) for name, points in plans["marker_routes"].items()}
    door_routes = {name: path_check(points) for name, points in plans["door_routes"].items()}
    doors = {door["name"]: path_check(door_crossing(door)) for door in layout["doors"]}
    route_names = [layout["civilian_route_proposal"]["post_anchor"]]
    route_names += layout["civilian_route_proposal"]["waypoints"] + route_names
    explicit = {}
    for start, end in zip(route_names, route_names[1:]):
        explicit[start + " -> " + end] = path_check([markers[start]["position"], markers[end]["position"]])
    explicit["GuardPost -> GuardPatrolEast"] = path_check(
        [markers["GuardPost"]["position"], markers["GuardPatrolEast"]["position"]])

    los = {}
    for name, marker in markers.items():
        if marker["kind"] not in ("loot", "extraction"):
            continue
        target = marker["position"]
        samples = []
        for dx, dy in ((150, 0), (-150, 0), (0, 150), (0, -150)):
            approach = (target[0] + dx, target[1] + dy)
            if overlap(approach):
                samples.append({"offset": [dx, dy], "capsule_clear": False, "line_clear": None})
                continue
            approach_route = path_check([target, approach])
            hit = unreal.SystemLibrary.line_trace_single(
                world, vec2(approach, floor_z + 160), unreal.Vector(*target),
                unreal.TraceTypeQuery.TRACE_TYPE_QUERY1, False, [], draw_none, True)
            distance = math.dist((approach[0], approach[1], z), target)
            extraction = extractions.get(name)
            samples.append({"offset": [dx, dy], "capsule_clear": True,
                            "line_clear": not blocked(hit),
                            "approach_path_clear": marker_routes[name]["clear"] and approach_route["clear"],
                            "pawn_center_to_root_cm": distance,
                            "within_interaction_range": (distance <= extraction["max_interaction_range_cm"]
                                                         if extraction else None),
                            "pawn_center_inside_zone_sphere": (distance <= extraction["radius_cm"]
                                                               if extraction else None),
                            "hit": label(hit)})
        los[name] = {"samples": samples, "extraction_contract": extractions.get(name),
                     "has_clear_sample": any(
                         item.get("line_clear") is True and item["approach_path_clear"] and
                         (name not in extractions or
                          (item["within_interaction_range"] and item["pawn_center_inside_zone_sphere"]))
                         for item in samples)}

    return {"calibration": {"capsule_hits_deck": True, "visibility_hits_deck": True,
                             "capsule_clear_in_spawn_space": True, "visibility_clear_in_spawn_space": True},
            "capsule_cm": {"radius": RADIUS, "half_height": HALF_HEIGHT, "floor_gap": FOOT_GAP},
            "marker_obstruction": marker_checks, "marker_paths": marker_routes,
            "door_paths": door_routes, "door_crossings": doors, "explicit_routes": explicit,
            "marker_approach_visibility": los,
            "limits": "Static WorldStatic study only; routes are sampled sweeps, not navmesh or gameplay. "
                      "Floor support is sampled at up to 100 cm intervals. Door openings have no native "
                      "door/frame. Extraction sphere-center inclusion is geometric, not a component overlap. "
                      "LOS probes omit actual target actors, trusted view origin and policies."}

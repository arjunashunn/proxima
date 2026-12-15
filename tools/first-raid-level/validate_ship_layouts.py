"""Engine-independent geometric checks for ship-interior raid layout data."""

import json
import math
from collections import Counter, deque
from pathlib import Path

from runtime_contracts import validate_drafts


ROOT = Path(__file__).resolve().parents[2]
LAYOUTS_DIR = ROOT / "content" / "ship-layouts"
CATALOG_PATH = ROOT / "content" / "game" / "shipboard-catalog.json"
CATALOG_REFERENCE_PATH = "content/game/shipboard-catalog.json"
EXPECTED_MAPS = {
    "ship_maintenance_bay": "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid",
    "ship_transit_concourse": "/Game/ShipLayouts/Maps/L_TransitConcourseRaid",
    "ship_reclamation_plant": "/Game/ShipLayouts/Maps/L_ReclamationPlantRaid",
}
REQUIRED_MARKERS = {
    "spawn": 1,
    "guard": 1,
    "patrol": 1,
    "loot": 2,
    "extraction": 2,
}
RUNTIME_CONTRACTS = (
    "geometry_assets",
    "door_actor",
    "door_mesh_asset",
    "door_frame_asset",
    "door_swing_clearance",
    "loot_target",
    "loot_interaction_policy",
    "extraction_endpoint_ids",
    "extraction_radius_cm",
    "extraction_hold_seconds",
    "guard_configuration",
    "civilian_configuration",
    "environmental_object_bindings",
    "approved_loot_catalog",
    "npc_corpse_drop_policy",
    "corpse_custody_consequence_provider",
    "playable_startup_contract",
    "dynamic_navigation",
)


def load_layouts():
    return {
        path.stem: json.loads(path.read_text(encoding="utf-8"))
        for path in sorted(LAYOUTS_DIR.glob("ship_*.json"))
    }


def runtime_contract_gaps(layout):
    contracts = layout.get("runtime_contracts", {})
    def missing(value):
        return (value is None or value is False
                or isinstance(value, str) and not value.strip()
                or isinstance(value, (list, dict)) and not value
                or isinstance(value, dict) and value.get("status") == "blocked")
    return [name for name in RUNTIME_CONTRACTS if missing(contracts.get(name))]


def validate_catalog_bindings(layout, catalog):
    """Cross-check spatial markers against the authoritative content manifest."""
    area = layout.get("area_id", "<unknown>")
    errors = []
    if not isinstance(catalog, dict):
        return [f"{area}: shipboard catalog must be an object"]
    reference = layout.get("catalog_reference")
    if (not isinstance(reference, dict)
            or reference.get("path") != CATALOG_REFERENCE_PATH
            or catalog.get("schema_version") != 1
            or not catalog.get("catalog_id")
            or not catalog.get("catalog_version")
            or reference.get("catalog_id") != catalog.get("catalog_id")
            or reference.get("catalog_version") != catalog.get("catalog_version")):
        errors.append(f"{area}: catalog reference, schema, ID or version mismatch")

    def entries(section):
        values = catalog.get(section)
        if not isinstance(values, list) or any(not isinstance(value, dict) for value in values):
            errors.append(f"{area}: catalog {section} must be an array of objects")
            return []
        return [value for value in values if value.get("map_id") == area]

    markers = layout.get("markers", [])
    by_name = {m.get("name"): m.get("kind") for m in markers}
    bindings = layout.get("catalog_bindings")
    if not isinstance(bindings, dict):
        errors.append(f"{area}: catalog_bindings must be an object")
        bindings = {}

    def check_ids(binding_key, records, marker_key, id_key):
        authored = bindings.get(binding_key)
        if not isinstance(authored, dict):
            errors.append(f"{area}: {binding_key} catalog bindings must be a marker-keyed object")
            return
        pairs = []
        for record in records:
            marker, record_id = record.get(marker_key), record.get(id_key)
            if (not isinstance(marker, str) or not marker.strip()
                    or not isinstance(record_id, str) or not record_id.strip()
                    or marker != marker.strip() or record_id != record_id.strip()):
                errors.append(f"{area}: invalid {binding_key} catalog record ID or marker")
                return
            pairs.append((marker, record_id))
        if (len(pairs) != len(authored) or len({marker for marker, _ in pairs}) != len(pairs)
                or dict(pairs) != authored):
            errors.append(f"{area}: {binding_key} catalog IDs must match marker-keyed layout bindings")

    for section, kind in (("loot_sources", "loot"), ("extractions", "extraction")):
        source = entries(section)
        expected = Counter(m["name"] for m in markers if m.get("kind") == kind)
        actual = Counter(item.get("marker_id") if isinstance(item.get("marker_id"), str) else None
                         for item in source)
        if actual != expected:
            errors.append(f"{area}: catalog {section} must bind every {kind} marker exactly once")
        if section == "loot_sources":
            check_ids("loot_sources", source, "marker_id", "loot_id")
        if section == "extractions":
            contracts = layout.get("runtime_contracts", {})
            endpoints = contracts.get("extraction_endpoint_ids")
            endpoints = endpoints if isinstance(endpoints, dict) else {}
            if set(endpoints) != set(expected):
                errors.append(f"{area}: extraction ID dictionary must exactly match extraction markers")
            for item in source:
                marker = item.get("marker_id")
                expected_id = endpoints.get(marker) if isinstance(marker, str) else None
                if (not expected_id or item.get("endpoint_id") != expected_id
                        or item.get("radius_cm") != contracts.get("extraction_radius_cm")
                        or item.get("hold_seconds") != contracts.get("extraction_hold_seconds")
                        or item.get("availability_policy") != "server_validated"):
                    errors.append(f"{area}: catalog extraction binding or tuning mismatch: {marker}")

    guards = entries("encounters")
    check_ids("guard_encounters", guards, "post_marker", "encounter_id")
    guard_posts = Counter(item.get("post_marker") if isinstance(item.get("post_marker"), str) else None
                          for item in guards)
    expected_posts = Counter(m["name"] for m in markers if m.get("kind") == "guard")
    if guard_posts != expected_posts:
        errors.append(f"{area}: catalog encounters must bind every guard post exactly once")
    for guard in guards:
        waypoints = guard.get("waypoint_markers")
        if (not isinstance(waypoints, list) or not waypoints
                or any(not isinstance(name, str) for name in waypoints)
                or any(by_name.get(name) != "patrol" for name in waypoints)
                or len(set(waypoints)) != len(waypoints)):
            errors.append(f"{area}: catalog guard route must use unique patrol markers")

    providers = catalog.get("npc_providers")
    if not isinstance(providers, list) or any(not isinstance(value, dict) for value in providers):
        errors.append(f"{area}: catalog npc_providers must be an array of objects")
    else:
        proposal = layout.get("civilian_route_proposal", {})
        area_providers = [provider for provider in providers if provider.get("area_id") == area]
        check_ids("npc_providers", area_providers, "post_anchor_marker", "npc_provider_id")
        for provider in area_providers:
            if (provider.get("post_anchor_marker") != proposal.get("post_anchor")
                    or provider.get("actor_post_marker") != proposal.get("actor_post_marker")
                    or provider.get("waypoint_markers") != proposal.get("waypoints")):
                errors.append(f"{area}: catalog provider must match the ordered civilian route proposal")
    return errors


def _segment_hits_wall(start, end, wall, padding):
    low, high = 0.0, 1.0
    for axis in (0, 1):
        minimum = wall["center"][axis] - wall["size"][axis] / 2 - padding
        maximum = wall["center"][axis] + wall["size"][axis] / 2 + padding
        delta = end[axis] - start[axis]
        if delta == 0:
            if not minimum <= start[axis] <= maximum:
                return False
            continue
        first, last = sorted(((minimum - start[axis]) / delta, (maximum - start[axis]) / delta))
        low, high = max(low, first), min(high, last)
        if low > high:
            return False
    return True


def _grid_model(layout):
    floor = layout["floor"]
    center, size = floor["center"], floor["size"]
    step, clearance = layout["grid_cm"], layout["clearance_cm"]
    xmin, xmax = center[0] - size[0] / 2, center[0] + size[0] / 2
    ymin, ymax = center[1] - size[1] / 2, center[1] + size[1] / 2
    nx, ny = int(size[0] / step), int(size[1] / step)
    walls = layout.get("walls", [])
    def cell(pos):
        return int((pos[0] - xmin) // step), int((pos[1] - ymin) // step)

    available = set()
    for grid_x in range(nx):
        x = xmin + (grid_x + 0.5) * step
        if not xmin + clearance <= x <= xmax - clearance:
            continue
        for grid_y in range(ny):
            y = ymin + (grid_y + 0.5) * step
            if (ymin + clearance <= y <= ymax - clearance and
                    not any(abs(x - wall["center"][0]) < wall["size"][0] / 2 + clearance and
                            abs(y - wall["center"][1]) < wall["size"][1] / 2 + clearance
                            for wall in walls)):
                available.add((grid_x, grid_y))

    door_cells = {}
    for door in layout.get("doors", []):
        name, axis, width = door.get("name"), door.get("axis"), door.get("clear_width_cm")
        door_center = door.get("center", [])
        if (not isinstance(name, str) or axis not in ("x", "y") or len(door_center) != 3
                or not isinstance(width, (int, float)) or width <= 0):
            continue
        door_size = (50, width) if axis == "x" else (width, 50)
        door_cells[name] = {
            grid_cell for grid_cell in available
            if (abs(xmin + (grid_cell[0] + 0.5) * step - door_center[0])
                < door_size[0] / 2 + clearance
                and abs(ymin + (grid_cell[1] + 0.5) * step - door_center[1])
                < door_size[1] / 2 + clearance)
        }

    start = next(marker["position"] for marker in layout["markers"] if marker["name"] == "PlayerStart")
    return cell, available, door_cells, cell(start)


def _grid_access(layout, closed_door_names=(), model=None):
    cell, available, door_cells, start_cell = model or _grid_model(layout)
    closed = set().union(*(door_cells.get(name, set()) for name in closed_door_names))
    available = available - closed

    def traversable(grid_cell):
        return grid_cell in available

    if start_cell not in available:
        return cell, traversable, set()
    queue = deque([start_cell])
    reachable = {start_cell}
    while queue:
        current = queue.popleft()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            neighbor = current[0] + dx, current[1] + dy
            if neighbor not in reachable and traversable(neighbor):
                reachable.add(neighbor)
                queue.append(neighbor)
    return cell, traversable, reachable


def analyze_door_closures(layout):
    """Return objective markers disconnected by sealing each aperture individually."""
    objectives = [
        marker["name"] for marker in layout.get("markers", [])
        if marker.get("kind") in ("loot", "extraction")
    ]
    report = {}
    model = _grid_model(layout)
    for door in layout.get("doors", []):
        name = door.get("name")
        if not isinstance(name, str) or not name:
            continue
        cell, _, reachable = _grid_access(layout, {name}, model=model)
        report[name] = [
            marker_name for marker_name in objectives
            if cell(next(marker["position"] for marker in layout["markers"]
                        if marker["name"] == marker_name)) not in reachable
        ]
    return report


def validate_door_closures(layout):
    """Require each individual door failure to preserve objective access."""
    area_id = layout.get("area_id", "<unknown>")
    return [
        f"{area_id}: closing door {door_name} disconnects objective markers: "
        + ", ".join(disconnected)
        for door_name, disconnected in analyze_door_closures(layout).items()
        if disconnected
    ]


def validate_layout(layout):
    errors = []
    area_id = layout.get("area_id", "<unknown>")
    if layout.get("schema_version") != 1:
        errors.append(f"{area_id}: unsupported schema_version")
    if EXPECTED_MAPS.get(area_id) != layout.get("map"):
        errors.append(f"{area_id}: map package does not match the agreed ship map path")

    floor = layout.get("floor", {})
    center = floor.get("center", [])
    size = floor.get("size", [])
    if len(center) != 3 or len(size) != 3 or any(not math.isfinite(v) for v in center + size):
        return errors + [f"{area_id}: floor center and size must be finite 3D vectors"]
    if any(v <= 0 for v in size):
        return errors + [f"{area_id}: floor dimensions must be positive"]

    step = layout.get("grid_cm", 0)
    clearance = layout.get("clearance_cm", -1)
    if not isinstance(step, (int, float)) or step <= 0 or clearance < 0:
        return errors + [f"{area_id}: grid and clearance must be positive/nonnegative"]
    if clearance < 63:
        errors.append(f"{area_id}: horizontal clearance must fit the 42cm capsule plus 21cm margin")
    if layout.get("clearance_height_cm", 0) < 192:
        errors.append(f"{area_id}: overhead clearance must fit the 96cm standing capsule half-height")

    xmin, xmax = center[0] - size[0] / 2, center[0] + size[0] / 2
    ymin, ymax = center[1] - size[1] / 2, center[1] + size[1] / 2
    nx, ny = int((xmax - xmin) / step), int((ymax - ymin) / step)
    if nx <= 0 or ny <= 0 or abs(nx * step - size[0]) > 1e-6 or abs(ny * step - size[1]) > 1e-6:
        return errors + [f"{area_id}: floor dimensions must be exact multiples of grid_cm"]

    walls = layout.get("walls", [])
    wall_names = [wall.get("name") for wall in walls]
    if not walls or len(set(wall_names)) != len(wall_names) or None in wall_names:
        errors.append(f"{area_id}: wall names must be nonempty and unique")

    def valid_box(box, label):
        box_center, box_size = box.get("center", []), box.get("size", [])
        if (len(box_center) != 3 or len(box_size) != 3 or
                any(not math.isfinite(v) for v in box_center + box_size) or
                any(v <= 0 for v in box_size)):
            errors.append(f"{area_id}: {label} must have finite center and positive size")
            return False
        if (box_center[0] - box_size[0] / 2 < xmin or box_center[0] + box_size[0] / 2 > xmax or
                box_center[1] - box_size[1] / 2 < ymin or box_center[1] + box_size[1] / 2 > ymax):
            errors.append(f"{area_id}: {label} lies outside the floor footprint")
        return True

    for wall in walls:
        valid_box(wall, f"wall {wall.get('name', '<unnamed>')}")

    markers = layout.get("markers", [])
    marker_names = [marker.get("name") for marker in markers]
    if len(set(marker_names)) != len(marker_names) or None in marker_names:
        errors.append(f"{area_id}: marker names must be nonempty and unique")
    counts = {}
    marker_by_name = {}
    for marker in markers:
        kind = marker.get("kind")
        counts[kind] = counts.get(kind, 0) + 1
        marker_by_name[marker.get("name")] = marker
        pos = marker.get("position", [])
        if len(pos) != 3 or any(not math.isfinite(v) for v in pos):
            errors.append(f"{area_id}: marker {marker.get('name')} must have a finite 3D position")
    for kind, count in REQUIRED_MARKERS.items():
        if counts.get(kind, 0) < count:
            errors.append(f"{area_id}: requires at least {count} {kind} marker(s)")
    if "PlayerStart" not in marker_by_name:
        errors.append(f"{area_id}: missing PlayerStart marker")
    proposal = layout.get("civilian_route_proposal")
    route_names = []
    if not isinstance(proposal, dict) or proposal.get("status") != "prototype_spatial_only":
        errors.append(f"{area_id}: civilian route must be explicitly marked prototype_spatial_only")
    else:
        anchor, post_tag, waypoints = (proposal.get("post_anchor"), proposal.get("actor_post_marker"),
                                       proposal.get("waypoints"))
        if not isinstance(anchor, str) or marker_by_name.get(anchor, {}).get("kind") != "civilian_post_anchor":
            errors.append(f"{area_id}: civilian post anchor must reference a civilian_post_anchor marker")
        if not isinstance(post_tag, str) or not post_tag.strip() or post_tag in marker_by_name:
            errors.append(f"{area_id}: civilian actor post tag must be nonempty and distinct from map markers")
        if (not isinstance(waypoints, list) or len(waypoints) < 2 or
                any(not isinstance(name, str) for name in waypoints) or
                len(set(waypoints)) != len(waypoints) or
                any(marker_by_name.get(name, {}).get("kind") != "civilian_waypoint" for name in waypoints)):
            errors.append(f"{area_id}: civilian route needs at least two unique civilian_waypoint markers")
        elif isinstance(anchor, str) and anchor in marker_by_name:
            route_names = [anchor] + waypoints + [anchor]
    if errors:
        return errors

    doors = layout.get("doors", [])
    door_names = [door.get("name") for door in doors]
    if len(doors) < 3 or len(set(door_names)) != len(door_names) or None in door_names:
        errors.append(f"{area_id}: requires at least three uniquely named door openings")

    def intersects_xy(a_center, a_size, b_center, b_size):
        return (abs(a_center[0] - b_center[0]) < (a_size[0] + b_size[0]) / 2 and
                abs(a_center[1] - b_center[1]) < (a_size[1] + b_size[1]) / 2)

    for door in doors:
        axis = door.get("axis")
        width = door.get("clear_width_cm")
        height = door.get("clear_height_cm")
        if axis not in ("x", "y"):
            errors.append(f"{area_id}: door {door.get('name')} needs an x/y axis")
            continue
        if width != 300 or height != 400:
            errors.append(f"{area_id}: door {door.get('name')} must use the approved 300x400cm clear aperture")
        if not isinstance(width, (int, float)) or not isinstance(height, (int, float)) or width <= 0 or height <= 0:
            errors.append(f"{area_id}: door {door.get('name')} needs positive clear dimensions")
            continue
        center = door.get("center", [])
        door_box = {
            "center": center,
            "size": [50, width, height] if axis == "x" else [width, 50, height],
        }
        if (len(center) != 3 or
                any(not isinstance(value, (int, float)) or not math.isfinite(value) for value in center) or
                abs(center[2] - height / 2) > 1e-6):
            errors.append(f"{area_id}: door {door.get('name')} center must be at half opening height")
            continue
        if not valid_box(door_box, f"door opening {door.get('name', '<unnamed>')}"):
            continue
        for wall in walls:
            if intersects_xy(door_box["center"], door_box["size"], wall["center"], wall["size"]):
                errors.append(f"{area_id}: door {door['name']} overlaps wall {wall['name']}")
                break

    nav = layout.get("nav", {})
    nav_center, nav_extent = nav.get("center", []), nav.get("extent", [])
    if len(nav_center) != 3 or len(nav_extent) != 3:
        errors.append(f"{area_id}: nav center/extent must be 3D vectors")
        return errors
    if any(not math.isfinite(v) for v in nav_center + nav_extent) or any(v <= 0 for v in nav_extent):
        errors.append(f"{area_id}: nav center must be finite and nav extents positive")
        return errors

    cell, traversable, reachable = _grid_access(layout)

    for marker in markers:
        pos = marker["position"]
        if any(abs(pos[i] - nav_center[i]) > nav_extent[i] for i in range(3)):
            errors.append(f"{area_id}: marker lies outside nav bounds: {marker['name']}")
        if not traversable(cell(pos)):
            errors.append(f"{area_id}: marker lacks floor clearance: {marker['name']}")

    for start_name, end_name in zip(route_names, route_names[1:]):
        start, end = marker_by_name[start_name]["position"], marker_by_name[end_name]["position"]
        if any(_segment_hits_wall(start, end, wall, clearance) for wall in walls):
            errors.append(f"{area_id}: civilian route segment intersects padded geometry: {start_name} -> {end_name}")

    for marker in markers:
        if marker["name"] != "PlayerStart" and cell(marker["position"]) not in reachable:
            errors.append(f"{area_id}: marker is unreachable from PlayerStart: {marker['name']}")
    for door in doors:
        pos = door.get("center", [])
        if (len(pos) != 3 or
                any(not isinstance(value, (int, float)) or not math.isfinite(value) for value in pos)):
            continue
        door_cell = cell(pos)
        if not traversable(door_cell):
            errors.append(f"{area_id}: door opening is not traversable when open: {door['name']}")
        elif door_cell not in reachable:
            errors.append(f"{area_id}: door opening is unreachable from PlayerStart: {door['name']}")

    endpoints = [marker for marker in markers if marker["kind"] == "extraction"]
    if math.dist(endpoints[0]["position"], endpoints[1]["position"]) < 400:
        errors.append(f"{area_id}: extraction markers are not meaningfully separated")

    return errors


def validate_all(layouts=None, catalog=None):
    layouts = layouts if layouts is not None else load_layouts()
    errors = []
    if catalog is None:
        try:
            catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            return [f"shipboard catalog unavailable or invalid JSON: {error}"]
    if isinstance(catalog, dict):
        for section, id_key in (("loot_sources", "loot_id"), ("encounters", "encounter_id"),
                                ("npc_providers", "npc_provider_id"), ("extractions", "endpoint_id")):
            records = catalog.get(section)
            if not isinstance(records, list) or any(not isinstance(record, dict) for record in records):
                continue
            ids = [record.get(id_key) for record in records]
            if (any(not isinstance(value, str) or not value.strip() or value != value.strip() for value in ids)
                    or len(ids) != len(set(value for value in ids if isinstance(value, str)))):
                errors.append(f"catalog {section}: {id_key} values must be globally unique nonempty strings")
    if set(layouts) != set(EXPECTED_MAPS):
        errors.append("layout file set must contain exactly the three agreed ship raid areas")
    seen_areas = set()
    seen_maps = set()
    seen_endpoint_ids = set()
    footprints = set()
    for filename, layout in layouts.items():
        if layout.get("area_id") in seen_areas:
            errors.append(f"{filename}: duplicate area_id")
        seen_areas.add(layout.get("area_id"))
        if layout.get("map") in seen_maps:
            errors.append(f"{filename}: duplicate map package")
        seen_maps.add(layout.get("map"))
        floor = layout.get("floor", {})
        footprints.add(tuple(floor.get("size", [])))
        layout_errors = validate_layout(layout)
        errors.extend(layout_errors)
        if not layout_errors:
            errors.extend(validate_door_closures(layout))
        errors.extend(validate_catalog_bindings(layout, catalog))
        errors.extend(validate_drafts(layout, catalog))
        expected_door = {"class_path": "/Script/proxima.ProximaDoor",
                         "owner_verified_interactable": True, "editor_properties": {}}
        if json.dumps(layout.get("runtime_contracts", {}).get("door_actor"), sort_keys=True) != json.dumps(
                expected_door, sort_keys=True):
            errors.append(f"{filename}: door actor contract must match its source-owned class")
        endpoints = layout.get("runtime_contracts", {}).get("extraction_endpoint_ids")
        if isinstance(endpoints, dict):
            for endpoint_id in endpoints.values():
                if (not isinstance(endpoint_id, str) or not endpoint_id.strip()
                        or endpoint_id != endpoint_id.strip() or endpoint_id in seen_endpoint_ids):
                    errors.append(f"{filename}: extraction endpoint IDs must be globally unique nonempty strings")
                else:
                    seen_endpoint_ids.add(endpoint_id)
    if len(footprints) != 3:
        errors.append("the three areas must have meaningfully distinct floor footprints")
    return errors


def main():
    layouts = load_layouts()
    errors = validate_all(layouts)
    if errors:
        print("\n".join(errors))
        return 1
    print("Static single-door closure study; this is not Unreal navigation or gameplay validation.")
    for layout in layouts.values():
        print(f"{layout['area_id']}:")
        for door_name, disconnected in analyze_door_closures(layout).items():
            result = ", ".join(disconnected) if disconnected else "all loot/extraction markers stay connected"
            print(f"  {door_name}: {result}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

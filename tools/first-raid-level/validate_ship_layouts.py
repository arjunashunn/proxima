"""Engine-independent geometric and multi-story verticality checks for all 12 ship raid layouts."""

import json
import math
from collections import Counter, deque
from pathlib import Path

from runtime_contracts import validate_drafts


ROOT = Path(__file__).resolve().parents[2]
LAYOUTS_DIR = ROOT / "content" / "ship-layouts"
CATALOG_PATH = ROOT / "content" / "game" / "shipboard-catalog.json"
CATALOG_REFERENCE_PATH = "content/game/shipboard-catalog.json"

MIN_FOOTPRINT_CM = 25000   # 0.25 km minimum per axis
MAX_FOOTPRINT_CM = 100000  # 1.00 km maximum per axis
MIN_STORIES = 3
MIN_RAMPS = 4
MIN_GANTRIES_AND_SCAFFOLDING = 4
MIN_VENTS_CONDUITS = 2

EXPECTED_MAPS = {
    "ship_maintenance_bay": "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid",
    "ship_transit_concourse": "/Game/ShipLayouts/Maps/L_TransitConcourseRaid",
    "ship_reclamation_plant": "/Game/ShipLayouts/Maps/L_ReclamationPlantRaid",
    "ship_hydroponics_ring": "/Game/ShipLayouts/Maps/L_HydroponicsRingRaid",
    "ship_cargo_spine": "/Game/ShipLayouts/Maps/L_CargoSpineRaid",
    "ship_hab_terrace": "/Game/ShipLayouts/Maps/L_HabTerraceRaid",
    "ship_medbay_quarantine": "/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid",
    "ship_agronomy_vault": "/Game/ShipLayouts/Maps/L_AgronomyVaultRaid",
    "ship_reactor_annulus": "/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid",
    "ship_security_citadel": "/Game/ShipLayouts/Maps/L_SecurityCitadelRaid",
    "ship_cryo_vaults": "/Game/ShipLayouts/Maps/L_CryoVaultsRaid",
    "ship_command_deck": "/Game/ShipLayouts/Maps/L_CommandDeckRaid",
}

REQUIRED_MARKERS = {
    "spawn": 1,
    "guard": 1,
    "patrol": 1,
    "boss": 1,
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

    loot_entries = entries("loot_sources")
    ext_entries = entries("extractions")
    guard_entries = entries("encounters")
    in_catalog = bool(loot_entries or ext_entries or guard_entries)

    contracts = layout.get("runtime_contracts", {})
    endpoints = contracts.get("extraction_endpoint_ids")
    endpoints = endpoints if isinstance(endpoints, dict) else {}
    expected_ext = Counter(m["name"] for m in markers if m.get("kind") == "extraction")
    if set(endpoints) != set(expected_ext):
        errors.append(f"{area}: extraction ID dictionary must exactly match extraction markers")

    if not in_catalog:
        expected_loot = {m["name"] for m in markers if m.get("kind") == "loot"}
        authored_loot = bindings.get("loot_sources")
        if (not isinstance(authored_loot, dict) or set(authored_loot) != expected_loot
                or any(not isinstance(v, str) or not v.strip() for v in authored_loot.values())):
            errors.append(f"{area}: loot_sources bindings must bind every loot marker with nonempty IDs")
        expected_guards = {m["name"] for m in markers if m.get("kind") == "guard"}
        authored_guards = bindings.get("guard_encounters")
        if (not isinstance(authored_guards, dict) or set(authored_guards) != expected_guards
                or any(not isinstance(v, str) or not v.strip() for v in authored_guards.values())):
            errors.append(f"{area}: guard_encounters bindings must bind every guard marker with nonempty IDs")
        return errors

    for section, kind, source in (("loot_sources", "loot", loot_entries), ("extractions", "extraction", ext_entries)):
        expected = Counter(m["name"] for m in markers if m.get("kind") == kind)
        actual = Counter(item.get("marker_id") if isinstance(item.get("marker_id"), str) else None
                         for item in source)
        if actual != expected:
            errors.append(f"{area}: catalog {section} must bind every {kind} marker exactly once")
        if section == "loot_sources":
            check_ids("loot_sources", source, "marker_id", "loot_id")
        if section == "extractions":
            for item in source:
                marker = item.get("marker_id")
                expected_id = endpoints.get(marker) if isinstance(marker, str) else None
                if (not expected_id or item.get("endpoint_id") != expected_id
                        or item.get("radius_cm") != contracts.get("extraction_radius_cm")
                        or item.get("hold_seconds") != contracts.get("extraction_hold_seconds")
                        or item.get("availability_policy") != "server_validated"):
                    errors.append(f"{area}: catalog extraction binding or tuning mismatch: {marker}")

    guards = guard_entries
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


def _marker_deck(marker, story_height=450):
    if "deck" in marker:
        return int(marker["deck"])
    z = marker.get("position", [0, 0, 0])[2]
    return max(0, int(z // story_height))


def _door_deck(door, story_height=450):
    if "deck" in door:
        return int(door["deck"])
    z = door.get("center", [0, 0, 200])[2]
    return max(0, int(z // story_height))


def _box_cell_range(xmin, ymin, step, nx, ny, cx, cy, sx, sy, padding):
    lo_x = max(0, int(math.ceil((cx - sx / 2 - padding - xmin) / step - 0.5)))
    hi_x = min(nx - 1, int(math.floor((cx + sx / 2 + padding - xmin) / step - 0.5)))
    lo_y = max(0, int(math.ceil((cy - sy / 2 - padding - ymin) / step - 0.5)))
    hi_y = min(ny - 1, int(math.floor((cy + sy / 2 + padding - ymin) / step - 0.5)))
    return lo_x, hi_x, lo_y, hi_y


def _grid_model(layout):
    """Build a fast flat-indexed multi-deck 3D navigation grid linked by ramps."""
    floor = layout["floor"]
    center, size = floor["center"], floor["size"]
    step, clearance = layout["grid_cm"], layout["clearance_cm"]
    xmin, xmax = center[0] - size[0] / 2, center[0] + size[0] / 2
    ymin, ymax = center[1] - size[1] / 2, center[1] + size[1] / 2
    nx, ny = int(size[0] / step), int(size[1] / step)
    plane = nx * ny
    verticality = layout.get("verticality") or {}
    story_h = verticality.get("story_height_cm", 450)
    stories = verticality.get("stories", 1)
    walls = layout.get("walls", [])

    def cell(pos, deck=None):
        d = max(0, int(pos[2] // story_h)) if deck is None else int(deck)
        gx = int((pos[0] - xmin) // step)
        gy = int((pos[1] - ymin) // step)
        if not (0 <= d < stories and 0 <= gx < nx and 0 <= gy < ny):
            return -1
        return d * plane + gx * ny + gy

    min_gx = max(0, int(math.ceil((clearance / step) - 0.5)))
    max_gx = min(nx - 1, int(math.floor(((size[0] - clearance) / step) - 0.5)))
    min_gy = max(0, int(math.ceil((clearance / step) - 0.5)))
    max_gy = min(ny - 1, int(math.floor(((size[1] - clearance) / step) - 0.5)))

    walkable = bytearray(stories * plane)
    # Deck 0 starts walkable inside hull clearance
    row_span = max(0, max_gy - min_gy + 1)
    if row_span > 0:
        ones_row = bytes([1]) * row_span
        for gx in range(min_gx, max_gx + 1):
            base = gx * ny + min_gy
            walkable[base:base + row_span] = ones_row

    # Upper deck slabs (Deck 1 mezzanines, etc.)
    for deck_info in verticality.get("decks", []):
        d_idx = deck_info.get("deck_index", 0)
        if d_idx <= 0 or d_idx >= stories:
            continue
        d_off = d_idx * plane
        for slab in deck_info.get("slabs", []):
            sx, sy = slab["size"][0], slab["size"][1]
            cx, cy = slab["center"][0], slab["center"][1]
            lo_x, hi_x, lo_y, hi_y = _box_cell_range(xmin, ymin, step, nx, ny, cx, cy, sx, sy, 0.0)
            lo_x, hi_x = max(min_gx, lo_x), min(max_gx, hi_x)
            lo_y, hi_y = max(min_gy, lo_y), min(max_gy, hi_y)
            span = hi_y - lo_y + 1
            if span <= 0:
                continue
            slab_row = bytes([1]) * span
            for gx in range(lo_x, hi_x + 1):
                base = d_off + gx * ny + lo_y
                walkable[base:base + span] = slab_row

    # Elevated catwalks / gantries (Deck 2, Deck 3)
    for gantry in verticality.get("gantries", []):
        d_idx = int(gantry.get("deck", 2))
        if not (0 <= d_idx < stories):
            continue
        d_off = d_idx * plane
        cx, cy = gantry["center"][0], gantry["center"][1]
        sx, sy = gantry["size"][0], gantry["size"][1]
        lo_x, hi_x, lo_y, hi_y = _box_cell_range(xmin, ymin, step, nx, ny, cx, cy, sx, sy, step * 0.5)
        lo_x, hi_x = max(min_gx, lo_x), min(max_gx, hi_x)
        lo_y, hi_y = max(min_gy, lo_y), min(max_gy, hi_y)
        span = hi_y - lo_y + 1
        if span <= 0:
            continue
        g_row = bytes([1]) * span
        for gx in range(lo_x, hi_x + 1):
            base = d_off + gx * ny + lo_y
            walkable[base:base + span] = g_row

    # Carve out padded walls per deck
    for wall in walls:
        wd = wall.get("deck", 0)
        cx, cy = wall["center"][0], wall["center"][1]
        sx, sy = wall["size"][0], wall["size"][1]
        lo_x, hi_x, lo_y, hi_y = _box_cell_range(xmin, ymin, step, nx, ny, cx, cy, sx, sy, clearance)
        target_decks = range(stories) if wd == -1 else ([wd] if 0 <= wd < stories else [])
        hx, hy = sx / 2 + clearance, sy / 2 + clearance
        valid_ys = [gy for gy in range(lo_y, hi_y + 1) if abs(ymin + (gy + 0.5) * step - cy) < hy]
        if not valid_ys:
            continue
        y0, y1 = valid_ys[0], valid_ys[-1]
        zero_row = bytes(y1 - y0 + 1)
        for gx in range(lo_x, hi_x + 1):
            if abs(xmin + (gx + 0.5) * step - cx) >= hx:
                continue
            for d in target_decks:
                base = d * plane + gx * ny + y0
                walkable[base:base + (y1 - y0 + 1)] = zero_row

    # Walkable ramp portals linking (from_deck, cell) <-> (to_deck, cell)
    ramp_edges = {}
    for ramp in verticality.get("ramps", []):
        fd = int(ramp["from_deck"])
        td = int(ramp["to_deck"])
        if not (0 <= fd < stories and 0 <= td < stories):
            continue
        cx, cy = ramp["center"][0], ramp["center"][1]
        sx, sy = ramp["size"][0], ramp["size"][1]
        lo_x, hi_x, lo_y, hi_y = _box_cell_range(xmin, ymin, step, nx, ny, cx, cy, sx, sy, step * 1.5)
        lo_x, hi_x = max(min_gx, lo_x), min(max_gx, hi_x)
        lo_y, hi_y = max(min_gy, lo_y), min(max_gy, hi_y)
        from_nodes = []
        to_nodes = []
        fd_off, td_off = fd * plane, td * plane
        for gx in range(lo_x, hi_x + 1):
            row_off = gx * ny
            for gy in range(lo_y, hi_y + 1):
                fi = fd_off + row_off + gy
                ti = td_off + row_off + gy
                if walkable[fi]:
                    from_nodes.append(fi)
                if walkable[ti]:
                    to_nodes.append(ti)
        if from_nodes and to_nodes:
            a, b = from_nodes[0], to_nodes[0]
            ramp_edges.setdefault(a, []).append(b)
            ramp_edges.setdefault(b, []).append(a)
            if len(from_nodes) > 1 and len(to_nodes) > 1:
                a2, b2 = from_nodes[-1], to_nodes[-1]
                ramp_edges.setdefault(a2, []).append(b2)
                ramp_edges.setdefault(b2, []).append(a2)

    door_cells = {}
    thickness = 60 if size[2] == 50 else 50
    for door in layout.get("doors", []):
        name, axis, width = door.get("name"), door.get("axis"), door.get("clear_width_cm")
        door_center = door.get("center", [])
        if (not isinstance(name, str) or axis not in ("x", "y") or len(door_center) != 3
                or not isinstance(width, (int, float)) or width <= 0):
            continue
        dd = _door_deck(door, story_h)
        if not (0 <= dd < stories):
            continue
        door_size = (thickness, width) if axis == "x" else (width, thickness)
        lo_x, hi_x, lo_y, hi_y = _box_cell_range(
            xmin, ymin, step, nx, ny, door_center[0], door_center[1], door_size[0], door_size[1], clearance
        )
        hx, hy = door_size[0] / 2 + clearance, door_size[1] / 2 + clearance
        d_off = dd * plane
        cells = []
        for gx in range(lo_x, hi_x + 1):
            if abs(xmin + (gx + 0.5) * step - door_center[0]) >= hx:
                continue
            row_off = d_off + gx * ny
            for gy in range(lo_y, hi_y + 1):
                if abs(ymin + (gy + 0.5) * step - door_center[1]) < hy:
                    idx = row_off + gy
                    if walkable[idx]:
                        cells.append(idx)
        door_cells[name] = cells

    start_marker = next(marker for marker in layout["markers"] if marker["name"] == "PlayerStart")
    start_cell = cell(start_marker["position"], _marker_deck(start_marker, story_h))
    return cell, walkable, door_cells, ramp_edges, start_cell, nx, ny, plane


def _grid_access(layout, closed_door_names=(), model=None, targets=None):
    cell, walkable, door_cells, ramp_edges, start_cell, nx, ny, plane = model or _grid_model(layout)
    total = len(walkable)
    visited = bytearray(total)
    # Mark closed door cells as already visited (impassable) without copying walkable
    closed_set = set()
    for name in closed_door_names:
        for idx in door_cells.get(name, ()):
            visited[idx] = 1
            closed_set.add(idx)

    def traversable(grid_idx):
        return 0 <= grid_idx < total and walkable[grid_idx] == 1 and grid_idx not in closed_set

    if start_cell < 0 or not walkable[start_cell] or visited[start_cell]:
        return cell, traversable, set()

    remaining = set(targets) if targets is not None else None
    visited[start_cell] = 1
    if remaining is not None:
        remaining.discard(start_cell)
    queue = deque([start_cell])
    while queue:
        if remaining is not None and not remaining:
            break
        idx = queue.popleft()
        rem = idx % plane
        gx, gy = divmod(rem, ny)
        if gx + 1 < nx:
            n = idx + ny
            if walkable[n] and not visited[n]:
                visited[n] = 1
                queue.append(n)
                if remaining is not None:
                    remaining.discard(n)
        if gx > 0:
            n = idx - ny
            if walkable[n] and not visited[n]:
                visited[n] = 1
                queue.append(n)
                if remaining is not None:
                    remaining.discard(n)
        if gy + 1 < ny:
            n = idx + 1
            if walkable[n] and not visited[n]:
                visited[n] = 1
                queue.append(n)
                if remaining is not None:
                    remaining.discard(n)
        if gy > 0:
            n = idx - 1
            if walkable[n] and not visited[n]:
                visited[n] = 1
                queue.append(n)
                if remaining is not None:
                    remaining.discard(n)
        if idx in ramp_edges:
            for linked in ramp_edges[idx]:
                if walkable[linked] and not visited[linked]:
                    visited[linked] = 1
                    queue.append(linked)
                    if remaining is not None:
                        remaining.discard(linked)

    class _ReachableView:
        def __contains__(self, grid_idx):
            return 0 <= grid_idx < total and visited[grid_idx] == 1 and grid_idx not in closed_set

    return cell, traversable, _ReachableView()


def analyze_door_closures(layout):
    """Return objective markers disconnected by sealing each aperture individually."""
    story_h = (layout.get("verticality") or {}).get("story_height_cm", 450)
    objectives = [
        marker for marker in layout.get("markers", [])
        if marker.get("kind") in ("loot", "extraction")
    ]
    model = _grid_model(layout)
    cell, walkable, door_cells, ramp_edges, start_cell, nx, ny, plane = model
    obj_cells = [
        (marker["name"], cell(marker["position"], _marker_deck(marker, story_h)))
        for marker in objectives
    ]
    target_set = {idx for _, idx in obj_cells if idx >= 0}

    # One open-grid BFS finds a witness path from PlayerStart to every objective.
    # If closing a door does not touch a witness path P_i, P_i remains open and valid.
    parent = {}
    if 0 <= start_cell < len(walkable) and walkable[start_cell]:
        parent[start_cell] = -1
        remaining = set(target_set)
        remaining.discard(start_cell)
        queue = deque([start_cell])
        while queue and remaining:
            idx = queue.popleft()
            rem = idx % plane
            gx, gy = divmod(rem, ny)
            if gx + 1 < nx:
                n = idx + ny
                if walkable[n] and n not in parent:
                    parent[n] = idx
                    queue.append(n)
                    remaining.discard(n)
            if gx > 0:
                n = idx - ny
                if walkable[n] and n not in parent:
                    parent[n] = idx
                    queue.append(n)
                    remaining.discard(n)
            if gy + 1 < ny:
                n = idx + 1
                if walkable[n] and n not in parent:
                    parent[n] = idx
                    queue.append(n)
                    remaining.discard(n)
            if gy > 0:
                n = idx - 1
                if walkable[n] and n not in parent:
                    parent[n] = idx
                    queue.append(n)
                    remaining.discard(n)
            if idx in ramp_edges:
                for linked in ramp_edges[idx]:
                    if walkable[linked] and linked not in parent:
                        parent[linked] = idx
                        queue.append(linked)
                        remaining.discard(linked)

    witness_paths = {}
    for m_name, m_idx in obj_cells:
        if m_idx in parent:
            path_nodes = set()
            cur = m_idx
            while cur != -1:
                path_nodes.add(cur)
                cur = parent[cur]
            witness_paths[m_name] = path_nodes

    report = {}
    for door in layout.get("doors", []):
        name = door.get("name")
        if not isinstance(name, str) or not name:
            continue
        closed = set(door_cells.get(name, ()))
        affected = [
            (m_name, m_idx) for m_name, m_idx in obj_cells
            if m_name not in witness_paths or not closed.isdisjoint(witness_paths[m_name])
        ]
        if not affected:
            report[name] = []
            continue
        affected_targets = {m_idx for _, m_idx in affected if m_idx >= 0}
        _, _, reachable = _grid_access(layout, {name}, model=model, targets=affected_targets)
        report[name] = [
            m_name for m_name, m_idx in affected if m_idx not in reachable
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


def validate_verticality(layout):
    """Enforce strict multi-story verticality requirements on every ship map."""
    area_id = layout.get("area_id", "<unknown>")
    errors = []
    vert = layout.get("verticality")
    if not isinstance(vert, dict):
        return [f"{area_id}: missing verticality specification (3+ stories required)"]
    stories = vert.get("stories")
    story_h = vert.get("story_height_cm")
    total_h = vert.get("total_height_cm")
    if not isinstance(stories, int) or stories < MIN_STORIES:
        errors.append(f"{area_id}: verticality requires stories >= {MIN_STORIES} (got {stories!r})")
    if story_h != 450:
        errors.append(f"{area_id}: verticality story_height_cm must be 450 (got {story_h!r})")
    if isinstance(stories, int) and isinstance(story_h, int) and total_h != stories * story_h:
        errors.append(f"{area_id}: verticality total_height_cm must equal stories * story_height_cm")

    decks = vert.get("decks", [])
    if not isinstance(decks, list) or (isinstance(stories, int) and len(decks) < stories):
        errors.append(f"{area_id}: verticality must define at least {stories} decks")
    else:
        for expected_idx in range(stories if isinstance(stories, int) else MIN_STORIES):
            matching = [d for d in decks if d.get("deck_index") == expected_idx]
            if len(matching) != 1 or matching[0].get("z_cm") != expected_idx * 450:
                errors.append(f"{area_id}: deck {expected_idx} must be declared at z_cm={expected_idx * 450}")

    ramps = vert.get("ramps", [])
    if not isinstance(ramps, list) or len(ramps) < MIN_RAMPS:
        errors.append(f"{area_id}: requires at least {MIN_RAMPS} walkable ramps")
    else:
        connected_pairs = {(r.get("from_deck"), r.get("to_deck")) for r in ramps}
        for d in range((stories if isinstance(stories, int) else MIN_STORIES) - 1):
            if (d, d + 1) not in connected_pairs:
                errors.append(f"{area_id}: missing walkable ramp connecting Deck {d} -> Deck {d + 1}")

    gantries = vert.get("gantries", [])
    scaffolding = vert.get("scaffolding", [])
    g_count = len(gantries) if isinstance(gantries, list) else 0
    s_count = len(scaffolding) if isinstance(scaffolding, list) else 0
    if g_count + s_count < MIN_GANTRIES_AND_SCAFFOLDING or g_count == 0 or s_count == 0:
        errors.append(f"{area_id}: requires gantries and scaffolding (>= {MIN_GANTRIES_AND_SCAFFOLDING} combined)")

    vents = vert.get("vents_conduits", [])
    if not isinstance(vents, list) or len(vents) < MIN_VENTS_CONDUITS:
        errors.append(f"{area_id}: requires at least {MIN_VENTS_CONDUITS} crouch/prone vents_conduits")
    return errors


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

    if not (MIN_FOOTPRINT_CM <= size[0] <= MAX_FOOTPRINT_CM):
        errors.append(
            f"{area_id}: floor width {size[0]} cm violates strict 0.25 km - 1.0 km "
            f"[{MIN_FOOTPRINT_CM}, {MAX_FOOTPRINT_CM}] cm bounds"
        )
    if not (MIN_FOOTPRINT_CM <= size[1] <= MAX_FOOTPRINT_CM):
        errors.append(
            f"{area_id}: floor depth {size[1]} cm violates strict 0.25 km - 1.0 km "
            f"[{MIN_FOOTPRINT_CM}, {MAX_FOOTPRINT_CM}] cm bounds"
        )

    errors.extend(validate_verticality(layout))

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
    if not isinstance(proposal, dict) or proposal.get("status") != "approved":
        errors.append(f"{area_id}: civilian route must be explicitly marked approved")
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

    story_h = (layout.get("verticality") or {}).get("story_height_cm", 450)
    door_thickness = 60 if size[2] == 50 else 50
    doors = layout.get("doors", [])
    door_names = [door.get("name") for door in doors]
    if len(doors) < 6 or len(set(door_names)) != len(door_names) or None in door_names:
        errors.append(f"{area_id}: requires at least six uniquely named door openings")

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
        d_center = door.get("center", [])
        dd = _door_deck(door, story_h)
        expected_z = dd * story_h + height / 2
        door_box = {
            "center": d_center,
            "size": [door_thickness, width, height] if axis == "x" else [width, door_thickness, height],
        }
        if (len(d_center) != 3 or
                any(not isinstance(value, (int, float)) or not math.isfinite(value) for value in d_center) or
                abs(d_center[2] - expected_z) > 1e-6):
            errors.append(f"{area_id}: door {door.get('name')} center must be at half opening height")
            continue
        if not valid_box(door_box, f"door opening {door.get('name', '<unnamed>')}"):
            continue
        for wall in walls:
            wd = wall.get("deck", 0)
            if wd not in (-1, dd):
                continue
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
    total_h = (layout.get("verticality") or {}).get("total_height_cm", layout.get("clearance_height_cm", 1350))
    if (nav_extent[0] * 2 < size[0] - 1e-6 or nav_extent[1] * 2 < size[1] - 1e-6
            or nav_extent[2] * 2 < total_h - 1e-6):
        errors.append(f"{area_id}: nav volume must cover the entire 3D [width, depth, total_height] volume")

    cell, traversable, reachable = _grid_access(layout)

    for marker in markers:
        pos = marker["position"]
        md = _marker_deck(marker, story_h)
        if any(abs(pos[i] - nav_center[i]) > nav_extent[i] for i in range(3)):
            errors.append(f"{area_id}: marker lies outside nav bounds: {marker['name']}")
        if not traversable(cell(pos, md)):
            errors.append(f"{area_id}: marker lacks floor clearance: {marker['name']}")

    deck0_walls = [w for w in walls if w.get("deck", 0) in (-1, 0)]
    for start_name, end_name in zip(route_names, route_names[1:]):
        start, end = marker_by_name[start_name]["position"], marker_by_name[end_name]["position"]
        if any(_segment_hits_wall(start, end, wall, clearance) for wall in deck0_walls):
            errors.append(f"{area_id}: civilian route segment intersects padded geometry: {start_name} -> {end_name}")

    for marker in markers:
        md = _marker_deck(marker, story_h)
        if marker["name"] != "PlayerStart" and cell(marker["position"], md) not in reachable:
            errors.append(f"{area_id}: marker is unreachable from PlayerStart: {marker['name']}")
    for door in doors:
        pos = door.get("center", [])
        if (len(pos) != 3 or
                any(not isinstance(value, (int, float)) or not math.isfinite(value) for value in pos)):
            continue
        dd = _door_deck(door, story_h)
        door_cell = cell(pos, dd)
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
    if len(layouts) != 12 or set(layouts) != set(EXPECTED_MAPS):
        errors.append(f"layout file set must contain exactly the 12 agreed ship raid areas (got {len(layouts)})")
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
    if len(footprints) != 12:
        errors.append(f"all 12 areas must have meaningfully distinct floor footprints (got {len(footprints)})")
    return errors


def main():
    layouts = load_layouts()
    errors = validate_all(layouts)
    if errors:
        print("\n".join(errors))
        return 1
    print("Validated all 12 multi-story large-scale ship layouts (0.25 km - 1.0 km, 3-4 stories, zero single-door bottlenecks).")
    for area_id in sorted(layouts):
        layout = layouts[area_id]
        w, d, _ = layout["floor"]["size"]
        v = layout["verticality"]
        print(
            f"  {area_id:26s} {w/100000:.3f}x{d/100000:.3f} km | "
            f"{v['stories']} stories | doors={len(layout['doors'])} (all redundant) | "
            f"ramps={len(v['ramps'])} gantries={len(v['gantries'])} "
            f"scaff={len(v['scaffolding'])} vents={len(v['vents_conduits'])}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

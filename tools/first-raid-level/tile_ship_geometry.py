"""Plan unscaled, centered ship-kit instances from rectangular layout records."""

import math


# Structural and verticality ship-kit source dimensions (centimeters).
MODULE_SIZES = {
    # Legacy 300cm/50cm/25cm modular kit
    "SM_Deck_300": (300, 300, 100),
    "SM_Deck_50x300": (50, 300, 100),
    "SM_Deck_50": (50, 50, 100),
    "SM_Overhead_300": (300, 300, 100),
    "SM_Overhead_50x300": (50, 300, 100),
    "SM_Overhead_50": (50, 50, 100),
    "SM_Bulkhead_300x600": (50, 300, 600),
    "SM_Bulkhead_50x600": (50, 50, 600),
    "SM_Bulkhead_25x600": (50, 25, 600),
    "SM_Cover_300": (50, 300, 200),
    "SM_Cover_50": (50, 50, 200),
    "SM_Cover_300x250": (50, 300, 250),
    "SM_Cover_50x250": (50, 50, 250),
    # Macro 1200cm multi-story HISM ship-span kit (450cm story height)
    "SM_ShipDeckSpan_1200x1200": (1200, 1200, 50),
    "SM_ShipBulkheadSpan_1200x60x450": (60, 1200, 450),
    "SM_ShipBulkheadJamb_450x60x450": (60, 450, 450),
    "SM_ShipDoorwayWall_1200x60x450": (60, 1200, 450),
}

VERTICALITY_SIZES = {
    "SM_ShipRamp_900x300x450": (900, 300, 450),
    "SM_ShipGantry_600x300": (600, 300, 120),
    "SM_ShipGantryOpen_600x300": (600, 300, 40),
    "SM_ShipScaffolding_300x300x450": (300, 300, 450),
    "SM_ShipVentConduit_600x180x160": (600, 180, 160),
}

MACRO_MODULES = frozenset({
    "SM_ShipDeckSpan_1200x1200",
    "SM_ShipBulkheadSpan_1200x60x450",
    "SM_ShipBulkheadJamb_450x60x450",
    "SM_ShipDoorwayWall_1200x60x450",
})


def _segments(length, sizes):
    if not isinstance(length, (int, float)) or not math.isfinite(length) or length <= 0:
        raise ValueError("tile length must be positive and finite")
    remaining = length
    result = []
    for size in sizes:
        count = int((remaining + 1e-8) // size)
        result.extend([size] * count)
        remaining -= count * size
    if abs(remaining) > 1e-8:
        raise ValueError(f"unsupported tile length {length}; no stretching or overlap allowed")
    return result


def _record(module, center, yaw, owner):
    local = MODULE_SIZES[module]
    size = local if yaw == 0 else (local[1], local[0], local[2])
    return {"module": module, "center": tuple(center), "size": size,
            "yaw": yaw, "owner": owner}


def plan_slab(role, center, size, owner):
    if role not in ("deck", "overhead") or len(center) != 3 or len(size) != 3:
        raise ValueError("slab needs a supported role and 3D center and size")
    if any(not isinstance(v, (int, float)) or not math.isfinite(v) for v in center):
        raise ValueError("slab center must be finite")
    if size[2] == 50:
        result = []
        x = center[0] - size[0] / 2
        for width in _segments(size[0], (1200,)):
            y = center[1] - size[1] / 2
            for depth in _segments(size[1], (1200,)):
                result.append(_record(
                    "SM_ShipDeckSpan_1200x1200",
                    (x + width / 2, y + depth / 2, center[2]),
                    0,
                    owner,
                ))
                y += depth
            x += width
        return result
    if size[2] != 100:
        raise ValueError("deck/overhead thickness must match the 50 cm macro or 100 cm kit")
    prefix = "SM_Deck" if role == "deck" else "SM_Overhead"
    result = []
    x = center[0] - size[0] / 2
    for width in _segments(size[0], (300, 50)):
        y = center[1] - size[1] / 2
        for depth in _segments(size[1], (300, 50)):
            if width == depth == 300:
                module, yaw = prefix + "_300", 0
            elif width == depth == 50:
                module, yaw = prefix + "_50", 0
            else:
                module, yaw = prefix + "_50x300", 90 if width == 300 else 0
            result.append(_record(module, (x + width / 2, y + depth / 2, center[2]), yaw, owner))
            y += depth
        x += width
    return result


def plan_wall(wall):
    center, size = wall["center"], wall["size"]
    if len(center) != 3 or len(size) != 3 or any(
        not isinstance(v, (int, float)) or not math.isfinite(v) for v in list(center) + list(size)
    ):
        raise ValueError("wall center and size must be finite 3D vectors")
    role = wall.get("mesh_role", "bulkhead")
    height = size[2]

    # Macro 60cm-thick 450cm-story multi-story bulkhead spans
    if (size[1] == 60 and size[0] != 60) or size[0] == 60:
        if size[1] == 60 and size[0] != 60:
            axis, yaw = 0, 90
        else:
            axis, yaw = 1, 0
        if role not in ("bulkhead", "doorway_jamb") or height <= 0 or abs(height % 450) > 1e-8:
            raise ValueError(f"unsupported macro wall role/height: {role}/{height}")
        stories = int(round(height / 450))
        names = {1200: "SM_ShipBulkheadSpan_1200x60x450", 450: "SM_ShipBulkheadJamb_450x60x450"}
        lengths = _segments(size[axis], (1200, 450))
        z_bottom = center[2] - height / 2
        result = []
        for story in range(stories):
            z_mid = z_bottom + story * 450 + 225
            start = center[axis] - size[axis] / 2
            for length in lengths:
                pos = [center[0], center[1], z_mid]
                pos[axis] = start + length / 2
                result.append(_record(names[length], pos, yaw, wall["name"]))
                start += length
        return result

    # Legacy 50cm-thick bulkheads and tactical cover
    if size[1] == 50 and size[0] != 50:
        axis, yaw = 0, 90
    elif size[0] == 50:
        axis, yaw = 1, 0
    else:
        raise ValueError("wall thickness must be 50 cm or 60 cm")
    if role == "bulkhead" and height == 600:
        names = {300: "SM_Bulkhead_300x600", 50: "SM_Bulkhead_50x600",
                 25: "SM_Bulkhead_25x600"}
    elif role == "cover" and height == 200:
        names = {300: "SM_Cover_300", 50: "SM_Cover_50"}
    elif role == "cover" and height == 250:
        names = {300: "SM_Cover_300x250", 50: "SM_Cover_50x250"}
    else:
        raise ValueError(f"unsupported wall role/height: {role}/{height}")
    start = center[axis] - size[axis] / 2
    result = []
    for length in _segments(size[axis], tuple(names)):
        pos = list(center)
        pos[axis] = start + length / 2
        result.append(_record(names[length], pos, yaw, wall["name"]))
        start += length
    return result


def plan_layout(layout):
    floor = layout["floor"]
    slab_thickness = floor["size"][2]
    floor_top = floor["center"][2] + slab_thickness / 2
    roof = [floor["center"][0], floor["center"][1],
            floor_top + layout["clearance_height_cm"] + slab_thickness / 2]
    tiles = (
        plan_slab("deck", floor["center"], floor["size"], "ShipDeck")
        + plan_slab("overhead", roof, [floor["size"][0], floor["size"][1], slab_thickness], "ShipOverhead")
    )
    verticality = layout.get("verticality") or {}
    for deck in verticality.get("decks", []):
        if deck.get("deck_index", 0) == 0:
            continue
        for slab in deck.get("slabs", []):
            tiles.extend(plan_slab("deck", slab["center"], slab["size"], slab["name"]))
    tiles.extend(tile for wall in layout["walls"] for tile in plan_wall(wall))
    return tiles

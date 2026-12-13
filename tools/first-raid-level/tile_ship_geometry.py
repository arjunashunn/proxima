"""Plan unscaled, centered ship-kit instances from rectangular layout records."""

import math


# Draft source dimensions, not approval of any imported asset.
MODULE_SIZES = {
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
}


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
    if size[2] != 100:
        raise ValueError("deck/overhead thickness must match the 100 cm kit")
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
    if size[1] == 50 and size[0] != 50:
        axis, yaw = 0, 90
    elif size[0] == 50:
        axis, yaw = 1, 0
    else:
        raise ValueError("wall thickness must be 50 cm")
    role = wall.get("mesh_role", "bulkhead")
    height = size[2]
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
    floor_top = floor["center"][2] + floor["size"][2] / 2
    roof = [floor["center"][0], floor["center"][1],
            floor_top + layout["clearance_height_cm"] + 50]
    return (
        plan_slab("deck", floor["center"], floor["size"], "ShipDeck")
        + plan_slab("overhead", roof, [floor["size"][0], floor["size"][1], 100], "ShipOverhead")
        + [tile for wall in layout["walls"] for tile in plan_wall(wall)]
    )

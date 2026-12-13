"""Engine-independent checks of the proposed graybox footprint, not UE navmesh tests."""

import json
import math
from collections import deque
from pathlib import Path


HERE = Path(__file__).resolve().parent


def load_layout():
    return json.loads((HERE / "layout.json").read_text(encoding="utf-8"))


def validate(layout):
    errors = []
    walls = layout["walls"]
    markers = {m["name"]: m for m in layout["markers"]}
    names = [m["name"] for m in layout["markers"]]
    if len(set(names)) != len(names):
        errors.append("marker names must be unique")
    required = {
        "PlayerStart": "spawn", "InspectionNook": "observation",
        "ServiceEntry": "route", "ServiceFar": "route", "GuardPost": "guard",
        "GuardPatrolEast": "patrol", "PrimaryParcel": "loot",
        "OptionalSalvage": "loot", "ApronReturn": "extraction", "ServiceReturn": "extraction",
    }
    for name, kind in required.items():
        if name not in markers or markers[name]["kind"] != kind:
            errors.append(f"missing or incorrect marker: {name}")
    if errors:
        return errors

    floor = layout["floor"]
    step = layout["grid_cm"]
    clearance = layout["clearance_cm"]
    if step <= 0 or clearance < 0:
        return ["grid and clearance must be positive"]
    xmin = floor["center"][0] - floor["size"][0] / 2
    ymin = floor["center"][1] - floor["size"][1] / 2
    xmax = floor["center"][0] + floor["size"][0] / 2
    ymax = floor["center"][1] + floor["size"][1] / 2
    nx, ny = int((xmax - xmin) / step), int((ymax - ymin) / step)

    def blocked(x, y, padding):
        return any(abs(x - w["center"][0]) <= w["size"][0] / 2 + padding and
                   abs(y - w["center"][1]) <= w["size"][1] / 2 + padding for w in walls)

    def cell(pos):
        return (int((pos[0] - xmin) // step), int((pos[1] - ymin) // step))

    def center(c):
        return (xmin + (c[0] + .5) * step, ymin + (c[1] + .5) * step)

    def traversable(c):
        if not (0 <= c[0] < nx and 0 <= c[1] < ny):
            return False
        x, y = center(c)
        return (xmin + clearance <= x <= xmax - clearance and
                ymin + clearance <= y <= ymax - clearance and not blocked(x, y, clearance))

    def distance(start, end, restrict=None):
        start, end = cell(markers[start]["position"]), cell(markers[end]["position"])
        if not traversable(start) or not traversable(end):
            return None
        queue = deque([(start, 0)])
        seen = {start}
        while queue:
            current, d = queue.popleft()
            if current == end:
                return d * step
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nxt = (current[0] + dx, current[1] + dy)
                if nxt not in seen and traversable(nxt) and (restrict is None or restrict(center(nxt))):
                    seen.add(nxt)
                    queue.append((nxt, d + 1))
        return None

    for marker in layout["markers"]:
        if not traversable(cell(marker["position"])):
            errors.append(f"marker lacks floor clearance: {marker['name']}")
        pos = marker["position"]
        if any(abs(pos[i] - layout["nav"]["center"][i]) > layout["nav"]["extent"][i] for i in range(3)):
            errors.append(f"marker outside nav bounds: {marker['name']}")

    direct = distance("PlayerStart", "PrimaryParcel", lambda p: p[1] < 1550)
    legs = [distance("PlayerStart", "ServiceEntry"),
            distance("ServiceEntry", "ServiceFar", lambda p: p[1] > 1700),
            distance("ServiceFar", "PrimaryParcel")]
    if direct is None:
        errors.append("direct apron route is blocked")
    if any(d is None for d in legs):
        errors.append("service-loop route is blocked")
    elif direct is not None and sum(legs) <= direct:
        errors.append("service loop must be longer than the direct route")
    for target in ("OptionalSalvage", "ApronReturn", "ServiceReturn", "GuardPost", "GuardPatrolEast"):
        if distance("PlayerStart", target) is None:
            errors.append(f"unreachable marker: {target}")
    if distance("GuardPost", "GuardPatrolEast") is None:
        errors.append("guard patrol is disconnected")

    def visible(a, b):
        # Conservative 2D segment-box intersection; sufficient for these eye-height walls.
        a, b = markers[a]["position"], markers[b]["position"]
        for w in walls:
            if w["center"][2] + w["size"][2] / 2 < min(a[2], b[2]):
                continue
            lo, hi = 0.0, 1.0
            for axis in (0, 1):
                low = w["center"][axis] - w["size"][axis] / 2
                high = w["center"][axis] + w["size"][axis] / 2
                delta = b[axis] - a[axis]
                if abs(delta) < 1e-9:
                    if not low <= a[axis] <= high:
                        lo, hi = 1.0, 0.0
                        break
                else:
                    t1, t2 = (low - a[axis]) / delta, (high - a[axis]) / delta
                    lo, hi = max(lo, min(t1, t2)), min(hi, max(t1, t2))
            if lo <= hi:
                return False
        return True

    if not visible("InspectionNook", "GuardPost"):
        errors.append("inspection nook cannot see guard post")
    if visible("GuardPost", "ServiceFar"):
        errors.append("service route lacks a sightline break from guard post")
    if math.dist(markers["ApronReturn"]["position"], markers["ServiceReturn"]["position"]) < 400:
        errors.append("return points are not distinct")
    return errors


if __name__ == "__main__":
    failures = validate(load_layout())
    if failures:
        raise SystemExit("\n".join(failures))
    print("Graybox geometric preflight passed; Unreal collision, navigation and gameplay remain unverified.")

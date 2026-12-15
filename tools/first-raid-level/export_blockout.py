"""Export disposable source blockouts, never Unreal gameplay packages."""

import argparse
import hashlib
import json
import re

from tile_ship_geometry import plan_layout
from validate_ship_layouts import CATALOG_PATH, LAYOUTS_DIR, validate_all


OUTPUT_DIR = LAYOUTS_DIR / "blockout"

# Triangles wind outwards in the source coordinate system.
FACES = (
    (0, 2, 1), (0, 3, 2),  # bottom
    (4, 5, 6), (4, 6, 7),  # top
    (0, 1, 5), (0, 5, 4),  # -Y
    (1, 2, 6), (1, 6, 5),  # +X
    (2, 3, 7), (2, 7, 6),  # +Y
    (3, 0, 4), (3, 4, 7),  # -X
)


def _number(value):
    return format(value, ".17g")


def render_obj(layout):
    """Render independent box tiles in layout-space centimetres, Z up."""
    lines = [
        "# Proxima source blockout: placeholder only; not a gameplay map",
        "# Coordinates: layout X Y Z in centimetres, Z up; no UE axis conversion",
        "# No collision, materials, UVs, doors or gameplay actors are supplied",
    ]
    for index, tile in enumerate(plan_layout(layout)):
        if not re.fullmatch(r"[A-Za-z0-9_]+", tile["owner"]):
            raise ValueError(f"Unsafe tile owner name: {tile['owner']!r}")
        center, size = tile["center"], tile["size"]
        lo = [center[i] - size[i] / 2 for i in range(3)]
        hi = [center[i] + size[i] / 2 for i in range(3)]
        vertices = (
            (lo[0], lo[1], lo[2]), (hi[0], lo[1], lo[2]),
            (hi[0], hi[1], lo[2]), (lo[0], hi[1], lo[2]),
            (lo[0], lo[1], hi[2]), (hi[0], lo[1], hi[2]),
            (hi[0], hi[1], hi[2]), (lo[0], hi[1], hi[2]),
        )
        lines.append(f"o Tile_{index:04d}_{tile['owner']}_{tile['module']}")
        lines.extend("v " + " ".join(_number(v) for v in vertex) for vertex in vertices)
        lines.extend("f " + " ".join(str(index * 8 + n + 1) for n in face) for face in FACES)
    return ("\n".join(lines) + "\n").encode("ascii")


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def make_outputs():
    sources = {path.stem: path.read_bytes() for path in sorted(LAYOUTS_DIR.glob("ship_*.json"))}
    layouts = {area: json.loads(data) for area, data in sources.items()}
    catalog_bytes = CATALOG_PATH.read_bytes()
    errors = validate_all(layouts, json.loads(catalog_bytes))
    if errors:
        raise ValueError("Layout/catalog preflight failed: " + "; ".join(errors))
    outputs = {}
    areas = {}
    for area, layout in sorted(layouts.items()):
        filename = area + "_blockout.obj"
        data = render_obj(layout)
        outputs[filename] = data
        areas[area] = {
            "layout_sha256": _sha(sources[area]),
            "obj": filename,
            "obj_sha256": _sha(data),
            "tile_count": len(plan_layout(layout)),
        }
    manifest = {
        "format": "proxima.source-blockout.v1",
        "status": "placeholder_not_playable",
        "coordinate_system": "layout centimetres, Z up; no Unreal import-axis conversion",
        "catalog_sha256": _sha(catalog_bytes),
        "areas": areas,
    }
    outputs["manifest.json"] = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    return outputs


def write_new(outputs, directory=OUTPUT_DIR):
    """Create only new files; never replace an existing user's source."""
    if directory.is_symlink():
        raise FileExistsError(f"Refusing symlink output directory: {directory}")
    existing = [directory / name for name in outputs if (directory / name).exists()
                or (directory / name).is_symlink()]
    if existing:
        raise FileExistsError("Refusing to overwrite: " + ", ".join(map(str, existing)))
    directory.mkdir(parents=True, exist_ok=True)
    for name, data in outputs.items():
        with (directory / name).open("xb") as file:
            file.write(data)


def check(outputs, directory=OUTPUT_DIR):
    return [name for name, data in outputs.items()
            if not (directory / name).is_file() or (directory / name).read_bytes() != data]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--write", action="store_true", help="create fresh blockouts without overwriting")
    group.add_argument("--check", action="store_true", help="compare saved blockouts with current inputs")
    args = parser.parse_args()
    try:
        outputs = make_outputs()
        if args.write:
            write_new(outputs)
            print(f"Created {len(outputs)} source blockout files in {OUTPUT_DIR}")
        else:
            mismatches = check(outputs)
            if mismatches:
                raise ValueError("Missing or stale blockout files: " + ", ".join(mismatches))
            print("Source blockouts match validated layouts and catalog.")
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"Blockout export failed: {error}\n")


if __name__ == "__main__":
    main()

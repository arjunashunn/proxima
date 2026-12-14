"""Reproducible, offline source lock for the draft ship-art import."""
import ast
import hashlib
import json
import math
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "content" / "ship-art" / "import-manifest.json"
SIZES = {
    "SM_Deck_300": (300, 300, 100), "SM_Deck_50x300": (50, 300, 100),
    "SM_Deck_50": (50, 50, 100), "SM_Overhead_300": (300, 300, 100),
    "SM_Overhead_50x300": (50, 300, 100), "SM_Overhead_50": (50, 50, 100),
    "SM_Bulkhead_300x600": (50, 300, 600), "SM_Bulkhead_50x600": (50, 50, 600),
    "SM_Bulkhead_25x600": (50, 25, 600), "SM_Cover_300": (50, 300, 200),
    "SM_Cover_50": (50, 50, 200), "SM_Cover_300x250": (50, 300, 250),
    "SM_Cover_50x250": (50, 50, 250),
}
VARIANTS = {
    "SM_Deck_300_Service": "SM_Deck_300",
    "SM_Overhead_300_Service": "SM_Overhead_300",
    "SM_Bulkhead_300x600_Conduit": "SM_Bulkhead_300x600",
    "SM_Bulkhead_300x600_Intake": "SM_Bulkhead_300x600",
}
FAMILIES = {
    "kit": {
        "Hull": "Hull", "Panel": "Hull", "Frame": "Hull",
        "Deck": "Deck", "DeckPanel": "Deck", "Grip": "Deck",
        "Seal": None, "Metal": "Metal", "Fastener": "Metal",
        "Diffuser": None, "Screen": None, "Safety": "Safety",
        "Transit": "Transit", "Reclamation": "Reclamation", "Marking": None,
    },
    "doors": {
        "PaintedMetal": "Hull", "Panel": "Hull", "Seal": None,
        "Reinforcement": "Metal", "Handle": "Safety", "Frame": "Hull",
    },
}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source(path):
    path = Path(path)
    return {"path": path.relative_to(ROOT).as_posix(), "sha256": sha(path)}


def read_mtl(path):
    result = {}
    current = None
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if not parts or parts[0].startswith("#"):
            continue
        if parts[0] == "newmtl":
            if len(parts) != 2 or parts[1] in result:
                raise ValueError(f"{path}: duplicate or invalid material")
            current = parts[1]
            result[current] = None
        elif parts[0] == "Kd":
            if current is None or len(parts) != 4 or result[current] is not None:
                raise ValueError(f"{path}: invalid Kd")
            color = [float(v) for v in parts[1:]]
            if not all(math.isfinite(v) and 0 <= v <= 1 for v in color):
                raise ValueError(f"{path}: invalid color")
            result[current] = color
    if any(v is None for v in result.values()):
        raise ValueError(f"{path}: missing Kd")
    return result


def read_obj(path, mtl):
    vertices, slots, libraries = [], set(), []
    for line in path.read_text(encoding="utf-8").splitlines():
        p = line.split()
        if not p:
            continue
        if p[0] == "v":
            xyz = [float(v) for v in p[1:]]
            if len(xyz) != 3 or not all(math.isfinite(v) for v in xyz):
                raise ValueError(f"{path}: invalid vertex")
            vertices.append(xyz)
        elif p[0] == "usemtl":
            if len(p) != 2:
                raise ValueError(f"{path}: invalid material slot")
            slots.add(p[1])
        elif p[0] == "mtllib":
            libraries.extend(p[1:])
    if libraries != [mtl] or not vertices or not slots:
        raise ValueError(f"{path}: missing vertices, slots, or expected material library")
    return sorted(slots), [[min(v[i] for v in vertices) for i in range(3)],
                           [max(v[i] for v in vertices) for i in range(3)]]


def texture(path):
    head = path.read_bytes()[:24]
    if len(head) != 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        raise ValueError(f"Invalid PNG: {path}")
    if struct.unpack(">II", head[16:24]) != (512, 512):
        raise ValueError(f"Unexpected texture dimensions: {path}")
    return source(path)


def build_manifest():
    assets = ROOT / "content" / "ship-art"
    materials_doc = assets / "materials" / "materials.json"
    families = json.loads(materials_doc.read_text(encoding="utf-8"))["materials"]
    if set(families) != {"Hull", "Deck", "Safety", "Transit", "Reclamation", "Metal"}:
        raise ValueError("Unexpected texture families")
    textures, materials, meshes = [], [], []
    for family in sorted(families):
        if families[family]["metallic"] not in (0, 1):
            raise ValueError("Unexpected metallic")
        for channel in ("BaseColor", "Normal", "Roughness"):
            name = f"T_Kit_{family}_{channel}"
            textures.append({
                "name": name, "package": f"/Game/ShipArt/Materials/Textures/{name}",
                "source": texture(assets / "materials" / (name + ".png")),
                "channel": channel, "srgb": channel == "BaseColor",
            })
    libraries = []
    for group, mtl_name in (("kit", "ShipKit.mtl"), ("doors", "ShipDoor.mtl")):
        mtl = assets / group / mtl_name
        colors = read_mtl(mtl)
        if set(colors) != set(FAMILIES[group]):
            raise ValueError(f"{group}: source slots and material mapping differ")
        libraries.append(source(mtl))
        for slot in sorted(colors):
            family = FAMILIES[group][slot]
            name = f"M_Ship_{group}_{slot}"
            reference = colors[family] if group == "kit" and family else None
            if group == "doors" and family:
                reference = read_mtl(assets / "kit" / "ShipKit.mtl")[family]
            tint = [min(4.0, c / r) for c, r in zip(colors[slot], reference)] if family else None
            materials.append({
                "name": name, "package": f"/Game/ShipArt/Materials/{name}",
                "group": group, "slot": slot, "family": family,
                "color": colors[slot], "tint": tint,
                "metallic": families[family]["metallic"] if family else 0,
            })
        for obj in sorted((assets / group).glob("*.obj")):
            name = obj.stem
            slots, bounds = read_obj(obj, mtl_name)
            if not set(slots) <= set(colors):
                raise ValueError(f"{name}: unknown slots")
            structural = name in SIZES or name in VARIANTS
            if structural:
                size = SIZES[VARIANTS.get(name, name)]
                if bounds != [[-n / 2 for n in size], [n / 2 for n in size]]:
                    raise ValueError(f"{name}: structural bounds differ")
            package_root = "/Game/ShipLayouts/Assets" if name in SIZES else (
                "/Game/ShipArt/Doors" if group == "doors" else "/Game/ShipArt/Kit")
            meshes.append({
                "name": name, "package": f"{package_root}/{name}", "source": source(obj),
                "group": group, "slots": slots, "bounds_cm": bounds,
                "collision": "box" if structural else "none",
            })
    names = {m["name"] for m in meshes}
    if len(meshes) != 32 or not (set(SIZES) | set(VARIANTS) |
            {"SM_ShipDoor_Leaf", "SM_ShipDoor_Frame"}) <= names:
        raise ValueError("Unexpected mesh source set")
    paths = [a["package"].lower() for a in meshes + textures + materials]
    if len(paths) != len(set(paths)):
        raise ValueError("Duplicate destination")
    return {"schema": 1, "status": "draft", "units": "cm", "kit_uv_cm_per_unit": 100,
            "sources": libraries + [source(materials_doc)], "textures": textures,
            "materials": materials, "meshes": meshes}


def verify_manifest():
    locked = json.loads(MANIFEST.read_text(encoding="utf-8"))
    if locked != build_manifest():
        raise ValueError("Import manifest differs from source; inspect changes before regenerating")
    return locked


def verify_layout_contract():
    path = ROOT / "tools" / "first-raid-level" / "tile_ship_geometry.py"
    tree = ast.parse(path.read_text(encoding="utf-8"))
    matches = [node for node in tree.body if isinstance(node, ast.Assign)
               and any(isinstance(t, ast.Name) and t.id == "MODULE_SIZES" for t in node.targets)]
    if len(matches) != 1 or ast.literal_eval(matches[0].value) != SIZES:
        raise ValueError("Layout MODULE_SIZES differs from import contract")


def main():
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--write-manifest", action="store_true",
                        help="replace the reviewed lock after deliberately changing sources")
    args = parser.parse_args()
    verify_layout_contract()
    if args.write_manifest:
        MANIFEST.write_text(json.dumps(build_manifest(), indent=2) + "\n", encoding="utf-8")
        print(f"Wrote {MANIFEST}")
    verify_manifest()
    print("Source lock and 13 layout dimensions match; Unreal import remains unverified.")


if __name__ == "__main__":
    main()

"""Convert pinned ACCAD BVH takes to glTF source-rig inspection assets, not game content."""

import argparse
import io
import json
import math
import re
import struct
import zipfile
from pathlib import Path

from audit_accad_bvh import CLIPS, inspect_archive


ROOT = Path(__file__).resolve().parents[2]
OUTPUT_ROOT = (ROOT / "content" / "ship-art" / "characters").resolve()
AXES = {"Xrotation": (1, 0, 0), "Yrotation": (0, 1, 0), "Zrotation": (0, 0, 1)}


def multiply(a, b):
    x, y, z, w = a
    X, Y, Z, W = b
    return (w*X+x*W+y*Z-z*Y, w*Y-x*Z+y*W+z*X, w*Z+x*Y-y*X+z*W, w*W-x*X-y*Y-z*Z)


def parse(data):
    header, motion = data.decode("ascii").split("MOTION", 1)
    tokens = iter(re.findall(r"[{}]|[^\s{}]+", header))
    if next(tokens) != "HIERARCHY" or next(tokens) != "ROOT":
        raise ValueError("Invalid BVH root")
    bones = []

    def bone(name, parent):
        index = len(bones)
        bones.append({"name": name, "parent": parent, "offset": None, "channels": []})
        if next(tokens) != "{":
            raise ValueError("Missing bone brace")
        while True:
            token = next(tokens)
            if token == "}":
                return
            if token == "OFFSET":
                bones[index]["offset"] = [float(next(tokens)) / 100 for _ in range(3)]
            elif token == "CHANNELS":
                bones[index]["channels"] = [next(tokens) for _ in range(int(next(tokens)))]
            elif token == "JOINT":
                bone(next(tokens), index)
            elif token == "End":
                if next(tokens) != "Site" or next(tokens) != "{" or next(tokens) != "OFFSET":
                    raise ValueError("Invalid end site")
                for _ in range(3):
                    float(next(tokens))
                if next(tokens) != "}":
                    raise ValueError("Invalid end site close")
            else:
                raise ValueError("Unexpected BVH token: " + token)

    bone(next(tokens), None)
    lines = motion.strip().splitlines()
    step = float(lines[1].split(":", 1)[1])
    frames = [[float(v) for v in line.split()] for line in lines[2:]]
    for b in bones:
        if b["offset"] is None or any(c not in AXES and c not in ("Xposition", "Yposition", "Zposition") for c in b["channels"]):
            raise ValueError("Unsupported bone channels")
    return bones, step, frames


def poses(bones, frames):
    sequences = [[] for _ in bones]
    translations = []
    for frame in frames:
        cursor = 0
        root_position = [0.0, 0.0, 0.0]
        for i, b in enumerate(bones):
            q = (0.0, 0.0, 0.0, 1.0)
            for channel in b["channels"]:
                value = frame[cursor]
                cursor += 1
                if channel.endswith("position"):
                    if i != 0:
                        raise ValueError("Non-root position channels are unsupported")
                    root_position["XYZ".index(channel[0])] = value / 100
                else:
                    angle = math.radians(value) / 2
                    axis = AXES[channel]
                    q = multiply(q, (*(v * math.sin(angle) for v in axis), math.cos(angle)))
            if sequences[i] and sum(a*b for a, b in zip(q, sequences[i][-1])) < 0:
                q = tuple(-v for v in q)
            sequences[i].append(q)
        if cursor != len(frame):
            raise ValueError("Frame channel mismatch")
        translations.append([0, root_position[1], 0])
    return sequences, translations


def gltf(bones, step, frames, name):
    rotations, translations = poses(bones, frames)
    buf, views, accessors = bytearray(), [], []

    def accessor(values, kind, component, count, extrema=False):
        while len(buf) % 4:
            buf.append(0)
        values = list(values)
        offset = len(buf)
        code = {5121: "B", 5123: "H", 5126: "f"}[component]
        buf.extend(struct.pack("<" + code*len(values), *values))
        view = len(views)
        views.append({"buffer": 0, "byteOffset": offset, "byteLength": len(buf)-offset})
        entry = {"bufferView": view, "componentType": component, "count": len(values)//count, "type": kind}
        if extrema:
            encoded = struct.unpack("<" + code*len(values), buf[offset:])
            entry["min"] = [min(encoded[i::count]) for i in range(count)]
            entry["max"] = [max(encoded[i::count]) for i in range(count)]
        accessors.append(entry)
        return len(accessors)-1

    bind = []
    nodes = []
    for i, b in enumerate(bones):
        position = [0, translations[0][1], 0] if i == 0 else b["offset"]
        world = position if b["parent"] is None else [a+c for a, c in zip(bind[b["parent"]], position)]
        bind.append(world)
        children = [j for j, child in enumerate(bones) if child["parent"] == i]
        node = {"name": b["name"], "translation": position}
        if children:
            node["children"] = children
        nodes.append(node)

    # Original rigid marker boxes are only a visible skeletal import carrier.
    vertices, joints, weights, indices = [], [], [], []
    for i, point in enumerate(bind):
        start = len(vertices)//3
        for x, y, z in ((-1,-1,-1), (1,-1,-1), (1,1,-1), (-1,1,-1), (-1,-1,1), (1,-1,1), (1,1,1), (-1,1,1)):
            vertices.extend([point[0]+x*.025, point[1]+y*.025, point[2]+z*.025])
            joints.extend([i, 0, 0, 0])
            weights.extend([1, 0, 0, 0])
        indices.extend(start+n for n in (0,2,1,0,3,2,4,5,6,4,6,7,0,1,5,0,5,4,3,7,6,3,6,2,0,4,7,0,7,3,1,2,6,1,6,5))
    matrices = []
    for x, y, z in bind:
        matrices.extend((1,0,0,0,0,1,0,0,0,0,1,0,-x,-y,-z,1))
    primitive = {"attributes": {
        "POSITION": accessor(vertices, "VEC3", 5126, 3, True),
        "JOINTS_0": accessor(joints, "VEC4", 5121, 4),
        "WEIGHTS_0": accessor(weights, "VEC4", 5126, 4),
    }, "indices": accessor(indices, "SCALAR", 5123, 1)}
    inverse = accessor(matrices, "MAT4", 5126, 16)
    times = accessor((i*step for i in range(len(frames))), "SCALAR", 5126, 1, True)
    samplers, channels = [], []
    for i, sequence in enumerate(rotations):
        output = accessor((v for q in sequence for v in q), "VEC4", 5126, 4)
        samplers.append({"input": times, "output": output, "interpolation": "LINEAR"})
        channels.append({"sampler": len(samplers)-1, "target": {"node": i, "path": "rotation"}})
    output = accessor((v for row in translations for v in row), "VEC3", 5126, 3)
    samplers.append({"input": times, "output": output, "interpolation": "LINEAR"})
    channels.append({"sampler": len(samplers)-1, "target": {"node": 0, "path": "translation"}})
    nodes.append({"name": "InspectionMarkers_NotACharacter", "mesh": 0, "skin": 0})
    doc = {
        "asset": {"version": "2.0", "generator": "Proxima ACCAD inspection converter",
                  "copyright": "Motion: Open Motion Project by ACCAD / The Ohio State University, CC BY 3.0; converted from BVH and made in-place. https://accad.osu.edu/research/motion-lab/mocap-system-and-data https://creativecommons.org/licenses/by/3.0/"},
        "scene": 0, "scenes": [{"nodes": [0, len(bones)]}], "nodes": nodes,
        "meshes": [{"name": "InspectionMarkers_NotACharacter", "primitives": [primitive]}],
        "skins": [{"joints": list(range(len(bones))), "skeleton": 0, "inverseBindMatrices": inverse}],
        "animations": [{"name": name, "channels": channels, "samplers": samplers}],
        "buffers": [{"uri": name + ".bin", "byteLength": len(buf)}],
        "bufferViews": views, "accessors": accessors,
    }
    return doc, buf


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, help="Pinned ACCAD Female1_bvh.zip")
    parser.add_argument("--output", required=True, help="New directory inside content/ship-art/characters")
    args = parser.parse_args()
    output = Path(args.output).absolute()
    if output.exists() or output.parent.resolve() != OUTPUT_ROOT:
        raise ValueError("Output must be a new direct child of content/ship-art/characters")
    with open(args.archive, "rb") as source:
        data = source.read()
    inspect_archive(data)
    converted = []
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for filename in CLIPS:
            bones, step, frames = parse(archive.read(filename))
            name = Path(filename).stem
            doc, buf = gltf(bones, step, frames, name)
            converted.append((name, doc, buf))
    output.mkdir()
    for name, doc, buf in converted:
        (output / (name + ".gltf")).write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
        (output / (name + ".bin")).write_bytes(buf)
    print(f"Generated {len(converted)} source-rig inspection clips in {output}; not retargeted or UE-verified.")


if __name__ == "__main__":
    main()

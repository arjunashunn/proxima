"""Offline exploratory retarget to the rejected original crew rig; never game content."""

import argparse
import hashlib
import io
import json
import math
import zipfile
from pathlib import Path

from audit_accad_bvh import ARCHIVE_SHA256, inspect_archive
from convert_accad_bvh import OUTPUT_ROOT, multiply, parse, poses
from render_accad_bvh import rotate


ROOT = Path(__file__).resolve().parents[2]
CREW = ROOT / "content" / "ship-art" / "characters" / "original-crew"
FILES = {
    "crouch_transition": "Female1_A07_Crouch.bvh",
    "crouch_to_lying": "Female1_A08_CrouchToLie.bvh",
    "lying_transition": "Female1_A09_LieT2.bvh",
    "lying_to_crouch": "Female1_A10_LieToCrouch.bvh",
    "crawl_forward_loop": "Female1_A11_CrawlForward.bvh",
    "crawl_backward_loop": "Female1_A12_CrawlBackwards.bvh",
}
MAP = {
    "hips": "Hips", "spine": "Spine", "chest": "Spine1", "neck": "Neck", "head": "Head",
    "thigh_l": "LeftUpLeg", "shin_l": "LeftLeg", "foot_l": "LeftFoot",
    "thigh_r": "RightUpLeg", "shin_r": "RightLeg", "foot_r": "RightFoot",
    "upperarm_l": "LeftArm", "forearm_l": "LeftForeArm", "hand_l": "LeftHand",
    "upperarm_r": "RightArm", "forearm_r": "RightForeArm", "hand_r": "RightHand",
}
CHILD = {
    "hips": "spine", "spine": "chest", "chest": "neck", "neck": "head",
    "thigh_l": "shin_l", "shin_l": "foot_l", "thigh_r": "shin_r", "shin_r": "foot_r",
    "upperarm_l": "forearm_l", "forearm_l": "hand_l",
    "upperarm_r": "forearm_r", "forearm_r": "hand_r",
}
YAW = (0, 1, 0, 0)
IDENTITY = (0, 0, 0, 1)


def norm(v):
    length = math.sqrt(sum(x*x for x in v))
    if length < 1e-10:
        raise ValueError("Degenerate bone direction")
    return tuple(x/length for x in v)


def inverse(q):
    return (-q[0], -q[1], -q[2], q[3])


def shortest(a, b):
    a, b = norm(a), norm(b)
    dot = max(-1, min(1, sum(x*y for x, y in zip(a, b))))
    if dot < -0.999999:
        axis = norm((0, -a[2], a[1]) if abs(a[0]) < 0.9 else (-a[2], 0, a[0]))
        return (*axis, 0.0)
    cross = (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])
    return norm((*cross, 1+dot))


def slerp(a, b, t):
    dot = sum(x*y for x, y in zip(a, b))
    if dot < 0:
        b, dot = tuple(-x for x in b), -dot
    dot = max(-1, min(1, dot))
    if dot > .9995:
        return norm(tuple(x+(y-x)*t for x, y in zip(a, b)))
    angle = math.acos(dot)
    return tuple((math.sin((1-t)*angle)*x + math.sin(t*angle)*y)/math.sin(angle) for x, y in zip(a, b))


def seam_angle(a, b):
    return math.degrees(2*math.acos(min(1, abs(sum(x*y for x, y in zip(a, b))))))


def close_loop(rotations, hips, blend_frames):
    count = len(hips)
    if not 2 <= blend_frames < count:
        raise ValueError("Loop blend window must contain at least two frames and be shorter than the take")
    for k in range(blend_frames):
        i = count-blend_frames+k
        t = k/(blend_frames-1)
        t = t*t*(3-2*t)
        for sequence in rotations.values():
            sequence[i] = slerp(sequence[i], sequence[0], t)
        hips[i] = tuple(a+(b-a)*t for a, b in zip(hips[i], hips[0]))


def source_world(bones, rotations, frame):
    result = []
    for i, b in enumerate(bones):
        q = rotations[i][frame]
        result.append(q if b["parent"] is None else multiply(result[b["parent"]], q))
    return [multiply(multiply(YAW, q), inverse(YAW)) for q in result]


def bind_positions(bones):
    positions = []
    for b in bones:
        local = (0, 0, 0) if b["parent"] is None else b["offset"]
        positions.append(tuple(local) if b["parent"] is None else tuple(a+c for a, c in zip(positions[b["parent"]], local)))
    return positions


def target_skeleton(doc):
    nodes = doc["nodes"]
    indices = doc["skins"][0]["joints"]
    names = {nodes[i]["name"]: i for i in indices}
    if set(names) != set(MAP) | {"root"}:
        raise ValueError("Unexpected original target skeleton")
    parents = {child: i for i, node in enumerate(nodes) for child in node.get("children", [])}
    for i in indices:
        if i and parents.get(i, i) >= i:
            raise ValueError("Target skeleton order is unsupported")
    return names, parents


def retarget(bones, source_rotations, source_translations, doc, height_scale):
    names, parents = target_skeleton(doc)
    source_names = {b["name"]: i for i, b in enumerate(bones)}
    if not set(MAP.values()) <= set(source_names):
        raise ValueError("Source skeleton is missing mapped joints")
    source_bind = bind_positions(bones)
    correction = {}
    for target, child in CHILD.items():
        src = source_bind[source_names[MAP[target]]]
        dst = source_bind[source_names[MAP[child]]]
        vector = rotate(YAW, tuple(y-x for x, y in zip(src, dst)))
        correction[target] = shortest(doc["nodes"][names[child]]["translation"], vector)
    for target in MAP:
        if target not in correction:
            parent = doc["nodes"][parents[names[target]]]["name"]
            correction[target] = correction[parent]
    rotations = {name: [] for name in MAP}
    hips = []
    for frame, translation in enumerate(source_translations):
        src_global = source_world(bones, source_rotations, frame)
        target_global = {"root": IDENTITY}
        for index in doc["skins"][0]["joints"]:
            name = doc["nodes"][index]["name"]
            if name == "root":
                continue
            parent = doc["nodes"][parents[index]]["name"]
            world = multiply(src_global[source_names[MAP[name]]], correction[name])
            local = norm(multiply(inverse(target_global[parent]), world))
            if rotations[name] and sum(a*b for a, b in zip(rotations[name][-1], local)) < 0:
                local = tuple(-x for x in local)
            rotations[name].append(local)
            target_global[name] = world
        hips.append((0, translation[1]*height_scale, 0))
    return rotations, hips


def target_points(doc, rotations, hips, frame):
    names, parents = target_skeleton(doc)
    result, world_rot = {}, {}
    for index in doc["skins"][0]["joints"]:
        name = doc["nodes"][index]["name"]
        local = hips[frame] if name == "hips" else doc["nodes"][index].get("translation", [0, 0, 0])
        q = rotations[name][frame] if name in rotations else IDENTITY
        if index not in parents:
            result[name], world_rot[name] = local, q
        else:
            parent = doc["nodes"][parents[index]]["name"]
            delta = rotate(world_rot[parent], local)
            result[name] = tuple(a+b for a, b in zip(result[parent], delta))
            world_rot[name] = multiply(world_rot[parent], q)
    return result


def diagnostics(doc, rotations, hips, step):
    poses_by_frame = [target_points(doc, rotations, hips, i) for i in range(len(hips))]
    result = {"frame_count": len(hips), "seam_max_joint_degrees": max(seam_angle(q[0], q[-1]) for q in rotations.values()),
              "seam_hips_distance_m": math.dist(hips[0], hips[-1]), "foot_joint_proxies": {}}
    for name in ("foot_l", "foot_r"):
        points = [pose[name] for pose in poses_by_frame]
        speeds = [math.dist(a, b)/step for a, b in zip(points, points[1:])]
        near = [i for i in range(len(speeds)) if min(points[i][1], points[i+1][1]) <= .15]
        result["foot_joint_proxies"][name] = {
            "minimum_y_m": min(p[1] for p in points), "maximum_y_m": max(p[1] for p in points),
            "near_floor_threshold_m": .15, "near_floor_frame_pairs": len(near),
            "max_near_floor_joint_speed_m_per_s": max((speeds[i] for i in near), default=None),
        }
    return result


def verify_crew():
    lock = json.loads((CREW / "source-lock.json").read_text(encoding="utf-8"))
    if lock["status"] != "rejected-draft-not-for-game":
        raise ValueError("Unexpected target status")
    for name, expected in lock["files"].items():
        if Path(name).name != name or hashlib.sha256((CREW/name).read_bytes()).hexdigest() != expected:
            raise ValueError("Target source lock mismatch")
    return json.loads((CREW/"crew_civilian.gltf").read_text(encoding="utf-8"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True)
    parser.add_argument("--output", required=True, help="New direct child of content/ship-art/characters")
    parser.add_argument("--blend-frames", type=int, default=30)
    args = parser.parse_args()
    output = Path(args.output).absolute()
    if output.exists() or output.parent.resolve() != OUTPUT_ROOT:
        raise ValueError("Output must be a new direct child of content/ship-art/characters")
    source = Path(args.archive).read_bytes()
    inspect_archive(source)
    doc = verify_crew()
    import struct
    binary = bytearray((CREW/"crew.bin").read_bytes())

    def accessor(values, kind, n, extrema=False):
        values = list(values)
        while len(binary) % 4:
            binary.append(0)
        raw = struct.pack("<"+"f"*len(values), *values)
        start = len(binary)
        binary.extend(raw)
        view = len(doc["bufferViews"])
        doc["bufferViews"].append({"buffer": 0, "byteOffset": start, "byteLength": len(raw)})
        entry = {"bufferView": view, "componentType": 5126, "count": len(values)//n, "type": kind}
        if extrema:
            packed = struct.unpack("<"+"f"*len(values), raw)
            entry["min"] = [min(packed[i::n]) for i in range(n)]
            entry["max"] = [max(packed[i::n]) for i in range(n)]
        doc["accessors"].append(entry)
        return len(doc["accessors"])-1

    reports = {}
    doc["animations"] = []
    names, _ = target_skeleton(doc)
    with zipfile.ZipFile(io.BytesIO(source)) as archive:
        reference_bones, _, reference_frames = parse(archive.read(FILES["crouch_transition"]))
        _, reference_roots = poses(reference_bones, reference_frames)
        height_scale = doc["nodes"][names["hips"]]["translation"][1] / reference_roots[0][1]
        for name, filename in FILES.items():
            bones, step, frames = parse(archive.read(filename))
            src_q, src_p = poses(bones, frames)
            target_q, hips = retarget(bones, src_q, src_p, doc, height_scale)
            before = diagnostics(doc, target_q, hips, step)
            if name.endswith("_loop"):
                close_loop(target_q, hips, args.blend_frames)
            after = diagnostics(doc, target_q, hips, step)
            reports[name] = {"source": filename, "before": before, "after": after,
                             "seam_blend_frames": args.blend_frames if name.endswith("_loop") else 0}
            time = accessor((i*step for i in range(len(frames))), "SCALAR", 1, True)
            samplers, channels = [], []
            for joint, sequence in target_q.items():
                out = accessor((value for q in sequence for value in q), "VEC4", 4)
                samplers.append({"input": time, "output": out, "interpolation": "LINEAR"})
                channels.append({"sampler": len(samplers)-1, "target": {"node": names[joint], "path": "rotation"}})
            out = accessor((value for p in hips for value in p), "VEC3", 3)
            samplers.append({"input": time, "output": out, "interpolation": "LINEAR"})
            channels.append({"sampler": len(samplers)-1, "target": {"node": names["hips"], "path": "translation"}})
            doc["animations"].append({"name": name, "samplers": samplers, "channels": channels,
                                      "extras": {"looping": name.endswith("_loop"), "status": "unapproved_retarget_experiment"}})
    doc["asset"]["copyright"] = ("Original rejected crew mesh/rig by project; motion adapted from Open Motion Project "
        "by ACCAD / The Ohio State University, CC BY 3.0, retargeted and loop-blended. "
        "https://accad.osu.edu/research/motion-lab/mocap-system-and-data https://creativecommons.org/licenses/by/3.0/")
    doc["buffers"][0] = {"uri": "retargeted.bin", "byteLength": len(binary)}
    output.mkdir()
    (output/"retargeted.gltf").write_text(json.dumps(doc, indent=2)+"\n", encoding="utf-8")
    (output/"retargeted.bin").write_bytes(binary)
    for image in doc["images"]:
        name = image["uri"]
        (output/name).write_bytes((CREW/name).read_bytes())
    report = {"status": "rejected_target_unapproved_experiment", "source_archive_sha256": ARCHIVE_SHA256,
              "height_scale": height_scale, "source_to_target": MAP, "source_yaw_degrees": 180,
              "warning": "Joint proxies, not contact, skinned floor, loop quality or gameplay verification.",
              "clips": reports}
    (output/"diagnostics.json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")
    print(f"Generated six experimental retargets in {output}; not production or UE verified.")


if __name__ == "__main__":
    main()

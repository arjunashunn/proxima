"""Read-only preflight for the ACCAD Female 1 BVH archive; never extracts assets."""

import argparse
import hashlib
import io
import math
import re
import zipfile


ARCHIVE_SHA256 = "84543297a24fe9900449675837b5b7758c5208d0f56b699d10a3eb362a46530a"
CLIPS = {
    "Female1_A07_Crouch.bvh": "a1639e579ed0948f6d5c1fb30e916bfa643baa426db4ee4c1fc1a51af2c72b85",
    "Female1_A08_CrouchToLie.bvh": "5a889b714e9c91800c60c8cb4fd64a2935f0a72fb2a47737ebf2694e8d286fc8",
    "Female1_A09_LieT2.bvh": "6db688e8659c91461bd8fec58a3ea4392966abedbd09fed0b786fc7849b38272",
    "Female1_A10_LieToCrouch.bvh": "2bfeba5e4904feb107f154861de8558f574f02be4aea8d875df7f85233e09fd0",
    "Female1_A11_CrawlForward.bvh": "696771079cc0e9600605ad9f505e9456ef98fee345144a6578e684fdfa0df5e3",
    "Female1_A12_CrawlBackwards.bvh": "15604ac8bfad4a9773aeff5130a699ca9139201c69fe55b1ae027573627e4427",
    "Female1_B24_WalkToCrouch.bvh": "176a965c406458367862d149ac857ecfb6708594538157223bf8d6c48812d24a",
    "Female1_B25_CrouchToWalk.bvh": "c2688d72907239ca658e8dca04aa5cbb898da5febae890d265a6363d89b78236",
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def inspect_bvh(data):
    header, motion = data.decode("ascii").split("MOTION", 1)
    if not header.lstrip().startswith("HIERARCHY"):
        raise ValueError("Missing BVH hierarchy")
    joints = tuple(re.findall(r"(?m)^\s*(?:ROOT|JOINT)\s+(\S+)", header))
    channels = sum(map(int, re.findall(r"(?m)^\s*CHANNELS\s+(\d+)", header)))
    lines = motion.strip().splitlines()
    if len(lines) < 3 or not lines[0].startswith("Frames:") or not lines[1].startswith("Frame Time:"):
        raise ValueError("Missing BVH frame metadata")
    count = int(lines[0].split(":", 1)[1])
    step = float(lines[1].split(":", 1)[1])
    if not joints or channels <= 0 or count < 2 or not math.isfinite(step) or step <= 0:
        raise ValueError("Invalid BVH frame metadata")
    if len(lines) - 2 != count:
        raise ValueError("Frame count mismatch")
    for line in lines[2:]:
        values = [float(value) for value in line.split()]
        if len(values) != channels or not all(math.isfinite(value) for value in values):
            raise ValueError("Invalid BVH channel data")
    return joints, channels, count, step


def inspect_archive(data):
    if digest(data) != ARCHIVE_SHA256:
        raise ValueError("Archive SHA-256 mismatch; review provenance and version before use")
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        entries = archive.namelist()
        if len(entries) != len(set(entries)):
            raise ValueError("Duplicate archive entry")
        skeleton = None
        result = []
        for name, expected in CLIPS.items():
            clip = archive.read(name)
            if digest(clip) != expected:
                raise ValueError("Clip SHA-256 mismatch: " + name)
            joints, channels, count, step = inspect_bvh(clip)
            if skeleton is None:
                skeleton = (joints, channels)
            elif (joints, channels) != skeleton:
                raise ValueError("Clip joint names or channel counts differ: " + name)
            result.append((name, len(joints), channels, count, step))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", help="Locally acquired, unmodified Female1_bvh.zip")
    args = parser.parse_args()
    with open(args.archive, "rb") as source:
        rows = inspect_archive(source.read())
    print("Source: Open Motion Project, ACCAD / The Ohio State University; CC BY 3.0")
    print("https://accad.osu.edu/research/motion-lab/mocap-system-and-data")
    for name, joints, channels, count, step in rows:
        print(f"{name}: {joints} joints, {channels} channels, {count} frames, {step:g}s/frame")
    print("Metadata checks only: no pose, rig mapping, root motion, quality, import or runtime approval.")


if __name__ == "__main__":
    main()

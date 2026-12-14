"""Render source BVH skeleton samples as an offline, non-production PNG contact sheet."""

import argparse
import io
import struct
import zipfile
import zlib
from pathlib import Path

from audit_accad_bvh import CLIPS, inspect_archive
from convert_accad_bvh import OUTPUT_ROOT, multiply, parse, poses


def rotate(q, v):
    p = multiply(multiply(q, (v[0], v[1], v[2], 0)), (-q[0], -q[1], -q[2], q[3]))
    return p[:3]


def world_pose(bones, rotations, root, frame):
    positions, orientations = [], []
    for i, bone in enumerate(bones):
        parent = bone["parent"]
        if parent is None:
            positions.append(root[frame])
            orientations.append(rotations[i][frame])
        else:
            delta = rotate(orientations[parent], bone["offset"])
            positions.append([a+b for a, b in zip(positions[parent], delta)])
            orientations.append(multiply(orientations[parent], rotations[i][frame]))
    return positions


def png(width, height, rgb):
    def chunk(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data) & 0xffffffff)
    lines = b"".join(b"\0" + rgb[y*width*3:(y+1)*width*3] for y in range(height))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(lines, 9)) + chunk(b"IEND", b""))


def sheet(data):
    cell_w, cell_h, width, height = 190, 190, 1140, 1520
    pixels = bytearray([19, 27, 31] * (width*height))

    def put(x, y, color):
        if 0 <= x < width and 0 <= y < height:
            k = (y*width+x)*3
            pixels[k:k+3] = bytes(color)

    def line(x1, y1, x2, y2, color):
        dx, dy = abs(x2-x1), -abs(y2-y1)
        sx, sy, err = (1 if x1 < x2 else -1), (1 if y1 < y2 else -1), dx+dy
        while True:
            for ox, oy in ((0,0), (1,0), (0,1)):
                put(x1+ox, y1+oy, color)
            if x1 == x2 and y1 == y2:
                break
            twice = 2*err
            if twice >= dy:
                err += dy
                x1 += sx
            if twice <= dx:
                err += dx
                y1 += sy

    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        for row, name in enumerate(CLIPS):
            bones, _, frames = parse(archive.read(name))
            rotations, root = poses(bones, frames)
            for sample, frame in enumerate((0, (len(frames)-1)//2, len(frames)-1)):
                points = world_pose(bones, rotations, root, frame)
                for axis in (0, 2):
                    col = sample*2 + (axis == 2)
                    left, top = col*cell_w, row*cell_h
                    line(left, top+170, left+cell_w-1, top+170, (65, 75, 75))
                    coords = [(round(left+cell_w/2+p[axis]*65), round(top+170-p[1]*65)) for p in points]
                    for i, bone in enumerate(bones):
                        if bone["parent"] is not None:
                            c = (227, 155, 88) if bone["name"].startswith("Left") else ((81, 182, 203) if bone["name"].startswith("Right") else (235, 230, 190))
                            line(*coords[bone["parent"]], *coords[i], c)
    return png(width, height, pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True)
    parser.add_argument("--output", required=True, help="New PNG in an existing source inspection directory")
    args = parser.parse_args()
    output = Path(args.output).absolute()
    if output.exists() or output.parent.parent.resolve() != OUTPUT_ROOT or not output.parent.is_dir():
        raise ValueError("Output must be a new file within a direct child of content/ship-art/characters")
    data = Path(args.archive).read_bytes()
    inspect_archive(data)
    output.write_bytes(sheet(data))
    print("Wrote source skeleton contact sheet; not a skinned character, Unreal render or quality approval.")


if __name__ == "__main__":
    main()

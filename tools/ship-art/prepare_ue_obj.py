"""Prepare deterministic handedness-compensated OBJ sources for legacy UE import."""
from pathlib import Path
import argparse
import ship_import_contract as contract

DEST = contract.ROOT / "content" / "ship-art" / "ue-obj"
LIBS = {"kit": "ShipKit.mtl", "doors": "ShipDoor.mtl"}


def _negate(token):
    if token.startswith("-"):
        return token[1:]
    if token.startswith("+"):
        return "-" + token[1:]
    return "-" + token


def mirror_obj(data):
    output = []
    for line in data.decode("utf-8").splitlines(keepends=True):
        body = line.rstrip("\r\n")
        end = line[len(body):]
        fields = body.split()
        if fields and fields[0] in ("v", "vn"):
            if len(fields) != 4:
                raise ValueError(f"Unexpected {fields[0]} record: {body}")
            fields[2] = _negate(fields[2])
            body = " ".join(fields)
        elif fields and fields[0] == "f":
            if len(fields) != 4:
                raise ValueError(f"Expected triangles: {body}")
            body = " ".join((fields[0], fields[1], fields[3], fields[2]))
        output.append(body + end)
    return "".join(output).encode("utf-8")


def expected_files(manifest):
    for group, filename in LIBS.items():
        yield DEST / group / filename, (contract.ROOT / "content" / "ship-art" / group / filename).read_bytes()
    for entry in manifest["meshes"]:
        source = contract.ROOT / entry["source"]["path"]
        yield DEST / entry["group"] / source.name, mirror_obj(source.read_bytes())


def prepare(manifest):
    # Never overwrite modified or unrelated user files.
    for path, data in expected_files(manifest):
        if path.exists() and path.read_bytes() != data:
            raise RuntimeError(f"Prepared OBJ conflict; inspect manually: {path}")
    for path, data in expected_files(manifest):
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists():
            path.write_bytes(data)


def verify(manifest):
    for path, data in expected_files(manifest):
        if not path.is_file() or path.read_bytes() != data:
            raise RuntimeError(f"Prepared OBJ missing or differs from locked source: {path}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prepare", action="store_true")
    args = parser.parse_args()
    manifest = contract.verify_manifest()
    if args.prepare:
        prepare(manifest)
    verify(manifest)
    print("Handedness-compensated OBJ sources match locked originals; UE import remains unverified.")


if __name__ == "__main__":
    main()

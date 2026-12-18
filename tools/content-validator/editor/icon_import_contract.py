"""Source-locked, sandbox-only icon import contract. No Unreal dependency."""
import hashlib
import json
import re
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
MANIFEST = ROOT / "content" / "game" / "icons" / "icon-manifest.json"
SANDBOX_ROOT = ROOT / "tools" / "first-raid-level" / "editor-sandbox"
MANIFEST_SHA256 = "a18a34985a6346c0365b819c12a51a4697e0075e435739566f9cedfc81082f16"
KEY = re.compile(r"icon\.shipboard\.([a-z0-9][a-z0-9_]*)\.v1\Z")
DEFINITION = re.compile(r"(?:shipboard|helios)\.[a-z][a-z0-9_]*(?:\.[a-z0-9][a-z0-9_]*)+\Z")
SOURCE = re.compile(r"content/game/icons/shipboard/[A-Za-z0-9_.-]+\.png\Z")
PACKAGE = re.compile(r"/Game/(?:ShipArt/ItemIcons/Shipboard/T_Icon_|UI/Equipment/T_Gear_|UI/Lootables/T_Loot_)[A-Za-z0-9_]+\Z")
SHA = re.compile(r"[a-f0-9]{64}\Z")


def validate_entries(root, document):
    root = Path(root).resolve()
    if (document.get("schema_version"), document.get("manifest_id"),
            document.get("manifest_version"), document.get("catalog_id"),
            document.get("catalog_version"), document.get("artifact_status")) != (
            1, "proxima.shipboard.item_icons", "1.2.0",
            "proxima.shipboard.first_playable", "1.0.0", "source_only_not_imported"):
        raise ValueError("Unexpected manifest identity or status")
    if document.get("iconless_definition_ids") != []:
        raise ValueError("Locked manifest must cover all canonical items")
    assets = document.get("assets")
    if not isinstance(assets, list) or len(assets) != 27:
        raise ValueError("Locked manifest must contain twenty-seven assets")
    source_dir = (root / "content/game/icons/shipboard").resolve(strict=True)
    if not source_dir.is_relative_to(root):
        raise ValueError("Source directory escapes repository")
    seen_definitions, seen_keys, seen_packages, seen_sources = set(), set(), set(), set()
    result = []
    for asset in assets:
        if not isinstance(asset, dict):
            raise ValueError("Malformed asset")
        definition, key = asset.get("definition_id"), asset.get("icon_key")
        source, package, digest = asset.get("source_path"), asset.get("proposed_unreal_package"), asset.get("sha256")
        if not all(isinstance(value, str) for value in (definition, key, source, package, digest)):
            raise ValueError("Malformed asset mapping")
        match = KEY.fullmatch(key)
        if (not DEFINITION.fullmatch(definition) or not match
                or match.group(1) != definition.rsplit(".", 1)[-1]
                or not SOURCE.fullmatch(source) or not PACKAGE.fullmatch(package)
                or not SHA.fullmatch(digest) or asset.get("import_status") != "not_imported"):
            raise ValueError("Invalid asset mapping")
        for value, seen in ((definition, seen_definitions), (key, seen_keys),
                            (source.lower(), seen_sources), (package.lower(), seen_packages)):
            if value in seen:
                raise ValueError("Duplicate icon mapping or destination")
            seen.add(value)
        path = (root / source).resolve(strict=True)
        if path.parent != source_dir or not path.is_file():
            raise ValueError("Source escapes approved icon directory")
        raw = path.read_bytes()
        if hashlib.sha256(raw).hexdigest() != digest:
            raise ValueError("Icon source hash mismatch: " + definition)
        if (len(raw) < 33 or raw[:8] != b"\x89PNG\r\n\x1a\n" or raw[12:16] != b"IHDR"
                or struct.unpack(">IIBBBBB", raw[16:29]) != (256, 256, 8, 6, 0, 0, 0)):
            raise ValueError("Icon source is not non-interlaced 256x256 RGBA8 PNG: " + definition)
        result.append({"definition_id": definition, "icon_key": key, "source": str(path),
                       "sha256": digest, "package": package})
    return result


def load_manifest():
    raw = MANIFEST.read_bytes()
    if hashlib.sha256(raw).hexdigest() != MANIFEST_SHA256:
        raise ValueError("Manifest is not the reviewed sandbox import lock")
    return validate_entries(ROOT, json.loads(raw))


def validate_project(actual, selected):
    project = Path(actual).resolve(strict=True)
    sandbox = SANDBOX_ROOT.resolve(strict=True)
    if (project != Path(selected).resolve(strict=True) or project.parent != sandbox
            or not (project / "ShipProbe.uproject").is_file()):
        raise ValueError("Editor must be the explicitly selected isolated ShipProbe sandbox")
    content = (project / "Content").resolve()
    if content.parent != project:
        raise ValueError("Sandbox Content directory escapes the selected project")
    return project

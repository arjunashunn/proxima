"""Report offline map-authoring blockers without starting Unreal or writing files."""

import hashlib
import itertools
import json
import math
from pathlib import Path

from author_level import ROOT, _validate_runtime_contracts
from tile_ship_geometry import plan_layout
from validate_ship_layouts import CATALOG_PATH, EXPECTED_MAPS, load_layouts, runtime_contract_gaps, validate_all
from runtime_contracts import BLOCKERS, asset_observations


MODULE = ROOT / "Binaries" / "Win64" / "UnrealEditor-proxima.dll"
SYMBOLS = (
    "Z_Construct_UClass_AProximaDoor",
    "Z_Construct_UClass_AProximaGuardActor",
    "Z_Construct_UClass_AProximaExtractionZone",
    "Z_Construct_UClass_UProximaInteractable",
)


def module_observation(path):
    path = Path(path)
    if not path.is_file():
        return {"present": False, "path": str(path)}
    data = path.read_bytes()
    return {
        "present": True,
        "path": str(path),
        "sha256": hashlib.sha256(data).hexdigest(),
        "mtime_ns": path.stat().st_mtime_ns,
        "ascii_symbol_strings_present": {name: name.encode("ascii") in data for name in SYMBOLS},
        "interpretation": "String presence or absence does not prove class availability or binary freshness.",
    }


def separated_loot_pairs(layout, interaction_range):
    """Find necessary-condition failures, not accessibility certificates."""
    if (isinstance(interaction_range, bool) or not isinstance(interaction_range, (int, float))
            or not math.isfinite(interaction_range) or interaction_range <= 0):
        raise ValueError("Catalog interaction range must be positive and finite")
    loot = [marker for marker in layout["markers"] if marker["kind"] == "loot"]
    for marker in loot:
        position = marker.get("position")
        if (not isinstance(position, list) or len(position) != 3 or
                any(isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v)
                    for v in position)):
            raise ValueError("Loot marker position must be finite and three-dimensional")
    return [
        {"markers": [first["name"], second["name"]], "distance_cm": distance}
        for first, second in itertools.combinations(loot, 2)
        if (distance := math.dist(first["position"], second["position"])) > 2 * interaction_range
    ]


def collect_report(layouts, validation_errors, module_path=MODULE, catalog=None):
    if catalog is None:
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    interaction_range = catalog["loot_policy"]["interaction"]["max_range_cm"]
    areas = {}
    for area, layout in sorted(layouts.items()):
        gaps = runtime_contract_gaps(layout)
        blockers = {name: BLOCKERS[name] for name in gaps if name in BLOCKERS}
        providers = [p for p in catalog.get("npc_providers", []) if p.get("area_id") == area]
        if not providers and "civilian_configuration" in blockers:
            blockers["civilian_configuration"] += " This area has no catalog civilian provider."
        map_package = layout.get("map", "")
        map_file_present = (map_package == EXPECTED_MAPS.get(area)
                            and (ROOT / "Content" / (map_package[len("/Game/"):] + ".umap")).is_file())
        try:
            _validate_runtime_contracts(layouts, area)
        except RuntimeError as error:
            authorer_gate = str(error)
        else:
            authorer_gate = None
        try:
            tile_count = len(plan_layout(layout))
        except (KeyError, TypeError, ValueError) as error:
            tile_count = None
            authorer_gate = f"Tile planning failed: {error}" + (
                "; " + authorer_gate if authorer_gate else "")
        areas[area] = {"map": layout.get("map"), "tile_count": tile_count,
                       "map_package_file_present": map_file_present,
                       "missing_contracts": gaps, "first_authorer_gate": authorer_gate,
                       "contract_blockers": blockers,
                       "asset_package_observations": asset_observations(layout),
                       "loot_pairs_beyond_twice_interaction_range": separated_loot_pairs(layout, interaction_range)}
    return {
        "scope": "offline diagnostic only; not permission or proof to run an Editor",
        "layout_validation_errors": validation_errors,
        "project_module": module_observation(module_path),
        "loot_witness_diagnostic": (
            "A single position cannot directly interact with both members of a pair beyond twice "
            "the catalog range. The source also has an unverified route-certification path; "
            "this test does not determine whether that path can succeed. No reported pairs "
            "is not proof of reachability, visibility or gameplay."
        ),
        "catalog_interaction_range_cm": interaction_range,
        "areas": areas,
        "external_prerequisites": [
            "Verified current native classes and a demonstrably no-compilation editor workflow",
            "Verified imported assets, physical door sweeps, dynamic navigation and runtime policies",
            "Verified server loot/NPC composition and binding; the authorer has an explicit fail-closed stop",
            "Real in-engine integration, multiplayer and gameplay validation",
        ],
    }


def main():
    try:
        layouts = load_layouts()
        catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
        report = collect_report(layouts, validate_all(layouts, catalog), catalog=catalog)
        print(json.dumps(report, indent=2))
        return int(bool(report["layout_validation_errors"] or
                        any(area["first_authorer_gate"] or area["missing_contracts"]
                            for area in report["areas"].values())))
    except (OSError, ValueError, TypeError, KeyError) as error:
        print("Offline authoring preflight failed: " + str(error))
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

"""Deterministic generator for all 12 multi-story, 0.25 km - 1.0 km ship raid layouts.

Produces all 12 approved ship layout JSONs in content/ship-layouts/ with:
- Strict 25,000 cm - 100,000 cm (0.25 km - 1.0 km) X and Y footprints on exact 1,200 cm bay grids
- 3 or 4 vertical stories (Deck 0 Z=0, Deck 1 Z=450, Deck 2 Z=900, Deck 3 Z=1350)
- Walkable ramps (SM_ShipRamp_900x300x450), elevated catwalks/gantries
  (SM_ShipGantry_600x300, SM_ShipGantryOpen_600x300), structural scaffolding
  (SM_ShipScaffolding_300x300x450), and crouch/prone flanking vents
  (SM_ShipVentConduit_600x180x160)
- Interactive AProximaDoor bulkhead doors across Deck 0 and Deck 1 with zero single-door bottlenecks
- Sector-authentic Blender FBX props (/Game/ShipArt/Styles/{Clean,Industrial,Organic}/*)
  and ship-kit props (/Game/ShipArt/Props/*)
- All 14 runtime_contracts approved and cross-checked against content/game/shipboard-catalog.json
"""

from __future__ import annotations

import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

LAYOUTS_DIR = ROOT / "content" / "ship-layouts"
CATALOG_PATH = ROOT / "content" / "game" / "shipboard-catalog.json"

BAY_CM = 1200
STORY_HEIGHT_CM = 450
WALL_THICKNESS_CM = 60
FLOOR_THICKNESS_CM = 50
DOOR_WIDTH_CM = 300
DOOR_HEIGHT_CM = 400
JAMB_LENGTH_CM = (BAY_CM - DOOR_WIDTH_CM) // 2  # 450 cm

GEOMETRY_ROOT = "/Game/ShipLayouts/Geometry/"
VERTICALITY_ROOT = "/Game/ShipArt/Verticality/"
PROPS_ROOT = "/Game/ShipArt/Props/"
STYLES_ROOT = "/Game/ShipArt/Styles/"

MAP_SPECS = [
    {
        "area_id": "ship_maintenance_bay",
        "display_name": "Maintenance Bay",
        "map": "/Game/ShipLayouts/Maps/L_MaintenanceBayRaid",
        "width_cm": 28800,
        "depth_cm": 26400,
        "stories": 3,
        "style": "industrial",
        "tier": "beginning",
        "bosses": ["boss.foreman_kral"],
        "boss_decks": [0],
        "extractions": [
            ("ApronReturn", "ship_maintenance_bay.apron_return"),
            ("ServiceReturn", "ship_maintenance_bay.service_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.maintenance_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.maintenance_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.maintenance_watch",
        "npc_provider": "shipboard.npc.iven_daro",
        "description": (
            "Three-story enclosed engineering overhaul bay (0.288 x 0.264 km) with a heavy "
            "work apron, mezzanine parts decks, overhead crane gantries, scaffolding towers, "
            "and flanking maintenance conduits."
        ),
        "bays": {"west": 5, "east": 19, "south": 5, "north": 17},
        "sign_mesh": ("SM_Sign_Maintenance", "SM_Sign_Maintenance_Reverse"),
    },
    {
        "area_id": "ship_transit_concourse",
        "display_name": "Transit Concourse",
        "map": "/Game/ShipLayouts/Maps/L_TransitConcourseRaid",
        "width_cm": 31200,
        "depth_cm": 26400,
        "stories": 3,
        "style": "clean",
        "tier": "beginning",
        "bosses": ["boss.marshal_orlov"],
        "boss_decks": [1],
        "extractions": [
            ("ConcourseReturn", "ship_transit_concourse.concourse_return"),
            ("ServiceReturn", "ship_transit_concourse.service_return"),
        ],
        "loot": [
            ("PrimaryManifest", "shipboard.loot.transit_primary_manifest", 1),
            ("OptionalParcel", "shipboard.loot.transit_optional_parcel", 2),
        ],
        "guard_encounter": "shipboard.encounter.transit_watch",
        "npc_provider": None,
        "description": (
            "Three-story enclosed passenger transfer concourse (0.312 x 0.264 km) with a grand "
            "public spine, screened parallel luggage corridors, upper boarding mezzanines, "
            "signal catwalks, and crouchable utility conduits."
        ),
        "bays": {"west": 6, "east": 20, "south": 5, "north": 17},
        "sign_mesh": ("SM_Sign_Transit", "SM_Sign_Transit_Reverse"),
    },
    {
        "area_id": "ship_reclamation_plant",
        "display_name": "Reclamation Plant",
        "map": "/Game/ShipLayouts/Maps/L_ReclamationPlantRaid",
        "width_cm": 26400,
        "depth_cm": 30000,
        "stories": 3,
        "style": "industrial",
        "tier": "beginning",
        "bosses": ["boss.chemist_sara"],
        "boss_decks": [1],
        "extractions": [
            ("SouthReturn", "ship_reclamation_plant.south_return"),
            ("NorthReturn", "ship_reclamation_plant.north_return"),
        ],
        "loot": [
            ("PrimaryRecovery", "shipboard.loot.reclamation_primary_recovery", 1),
            ("OptionalRecovery", "shipboard.loot.reclamation_optional_recovery", 2),
        ],
        "guard_encounter": "shipboard.encounter.reclamation_watch",
        "npc_provider": None,
        "description": (
            "Three-story enclosed chemical and water reclamation plant (0.264 x 0.300 km) "
            "featuring staggered filtration cells, wrap-around valve mezzanines, overhead "
            "scrubber gantries, and bypass coolant ducts."
        ),
        "bays": {"west": 5, "east": 17, "south": 6, "north": 19},
        "sign_mesh": ("SM_Sign_Reclamation", "SM_Sign_Reclamation_Reverse"),
    },
    {
        "area_id": "ship_hydroponics_ring",
        "display_name": "Hydroponics Ring",
        "map": "/Game/ShipLayouts/Maps/L_HydroponicsRingRaid",
        "width_cm": 30000,
        "depth_cm": 27600,
        "stories": 3,
        "style": "organic",
        "tier": "beginning",
        "bosses": ["boss.warden_talo"],
        "boss_decks": [0],
        "extractions": [
            ("SouthReturn", "ship_hydroponics_ring.south_return"),
            ("NorthReturn", "ship_hydroponics_ring.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.hydroponics_ring_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.hydroponics_ring_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.hydroponics_ring_watch",
        "npc_provider": None,
        "description": (
            "Three-story enclosed hydroponics ring (0.300 x 0.276 km) with sunlit-LED "
            "cultivation basins, terraced grow-rack mezzanines, nutrient-delivery gantries, "
            "and humid airflow conduits."
        ),
        "bays": {"west": 5, "east": 20, "south": 5, "north": 18},
        "sign_mesh": ("SM_Sign_Reclamation", "SM_Sign_Reclamation_Reverse"),
    },
    {
        "area_id": "ship_cargo_spine",
        "display_name": "Cargo Spine",
        "map": "/Game/ShipLayouts/Maps/L_CargoSpineRaid",
        "width_cm": 42000,
        "depth_cm": 27600,
        "stories": 4,
        "style": "industrial",
        "tier": "mid_game",
        "bosses": ["boss.rigger_voss", "boss.loader_kane"],
        "boss_decks": [2, 0],
        "extractions": [
            ("SouthReturn", "ship_cargo_spine.south_return"),
            ("NorthReturn", "ship_cargo_spine.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.cargo_spine_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.cargo_spine_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.cargo_spine_watch",
        "npc_provider": None,
        "description": (
            "Four-story longitudinal freight spine (0.420 x 0.276 km) with heavy container "
            "bays, side-loading mezzanines, overhead crane gantries, high structural "
            "scaffolding crown walkways, and recessed cable conduits."
        ),
        "bays": {"west": 7, "east": 28, "south": 5, "north": 18},
        "sign_mesh": ("SM_Sign_Maintenance", "SM_Sign_Maintenance_Reverse"),
    },
    {
        "area_id": "ship_hab_terrace",
        "display_name": "Habitation Terrace",
        "map": "/Game/ShipLayouts/Maps/L_HabTerraceRaid",
        "width_cm": 33600,
        "depth_cm": 31200,
        "stories": 4,
        "style": "clean",
        "tier": "mid_game",
        "bosses": ["boss.broker_mira", "boss.enforcer_dax"],
        "boss_decks": [1, 0],
        "extractions": [
            ("SouthReturn", "ship_hab_terrace.south_return"),
            ("NorthReturn", "ship_hab_terrace.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.hab_terrace_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.hab_terrace_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.hab_terrace_watch",
        "npc_provider": None,
        "description": (
            "Four-story tiered residential atrium (0.336 x 0.312 km) combining civic commons "
            "on Deck 0, interior hab-block mezzanines on Deck 1, skybridge catwalks on "
            "Deck 2, and upper maintenance scaffolding on Deck 3."
        ),
        "bays": {"west": 6, "east": 22, "south": 6, "north": 20},
        "sign_mesh": ("SM_Sign_Transit", "SM_Sign_Transit_Reverse"),
    },
    {
        "area_id": "ship_medbay_quarantine",
        "display_name": "Medbay Quarantine",
        "map": "/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid",
        "width_cm": 27600,
        "depth_cm": 27600,
        "stories": 3,
        "style": "clean",
        "tier": "mid_game",
        "bosses": ["boss.surgeon_helen", "boss.orderly_bren"],
        "boss_decks": [1, 0],
        "extractions": [
            ("SouthReturn", "ship_medbay_quarantine.south_return"),
            ("NorthReturn", "ship_medbay_quarantine.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.medbay_quarantine_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.medbay_quarantine_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.medbay_quarantine_watch",
        "npc_provider": None,
        "description": (
            "Three-story enclosed quarantine medical deck (0.276 x 0.276 km) with sterile "
            "triage wards, surgical observation mezzanines, HEPA filtration gantries, "
            "and pressurized quarantine bypass ducts."
        ),
        "bays": {"west": 5, "east": 18, "south": 5, "north": 18},
        "sign_mesh": ("SM_Sign_Transit", "SM_Sign_Transit_Reverse"),
    },
    {
        "area_id": "ship_agronomy_vault",
        "display_name": "Agronomy Vault",
        "map": "/Game/ShipLayouts/Maps/L_AgronomyVaultRaid",
        "width_cm": 36000,
        "depth_cm": 33600,
        "stories": 3,
        "style": "organic",
        "tier": "mid_game",
        "bosses": ["boss.botanist_ren", "boss.harvester_cove"],
        "boss_decks": [1, 0],
        "extractions": [
            ("SouthReturn", "ship_agronomy_vault.south_return"),
            ("NorthReturn", "ship_agronomy_vault.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.agronomy_vault_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.agronomy_vault_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.agronomy_vault_watch",
        "npc_provider": None,
        "description": (
            "Three-story biological seed-bank and vertical farm (0.360 x 0.336 km) with "
            "terraced cultivation halls, elevated laboratory mezzanines, overhead grow-light "
            "gantries, and biofilter bypass vents."
        ),
        "bays": {"west": 6, "east": 24, "south": 6, "north": 22},
        "sign_mesh": ("SM_Sign_Reclamation", "SM_Sign_Reclamation_Reverse"),
    },
    {
        "area_id": "ship_reactor_annulus",
        "display_name": "Reactor Annulus",
        "map": "/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid",
        "width_cm": 39600,
        "depth_cm": 39600,
        "stories": 4,
        "style": "industrial",
        "tier": "end_game",
        "bosses": ["boss.chief_volkov", "boss.thermist_nia"],
        "boss_decks": [0, 2],
        "extractions": [
            ("SouthReturn", "ship_reactor_annulus.south_return"),
            ("NorthReturn", "ship_reactor_annulus.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.reactor_annulus_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.reactor_annulus_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.reactor_annulus_watch",
        "npc_provider": None,
        "description": (
            "Four-story annular fusion reactor chamber (0.396 x 0.396 km) with radial blast "
            "bulkheads, coolant-exchange mezzanines, concentric overhead maintenance gantries, "
            "magnetic-coil scaffolding crown, and thermal vent conduits."
        ),
        "bays": {"west": 7, "east": 26, "south": 7, "north": 26},
        "sign_mesh": ("SM_Sign_Maintenance", "SM_Sign_Maintenance_Reverse"),
    },
    {
        "area_id": "ship_security_citadel",
        "display_name": "Security Citadel",
        "map": "/Game/ShipLayouts/Maps/L_SecurityCitadelRaid",
        "width_cm": 36000,
        "depth_cm": 36000,
        "stories": 4,
        "style": "clean",
        "tier": "end_game",
        "bosses": ["boss.commander_harrow", "boss.sniper_kestrel"],
        "boss_decks": [1, 3],
        "extractions": [
            ("SouthReturn", "ship_security_citadel.south_return"),
            ("NorthReturn", "ship_security_citadel.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.security_citadel_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.security_citadel_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.security_citadel_watch",
        "npc_provider": None,
        "description": (
            "Four-story fortified internal security citadel (0.360 x 0.360 km) with layered "
            "checkpoint bulkheads, garrison armory mezzanines, overlapping tactical gantries, "
            "high sniper scaffolding crown, and covert ventilation shafts."
        ),
        "bays": {"west": 6, "east": 24, "south": 6, "north": 24},
        "sign_mesh": ("SM_Sign_Transit", "SM_Sign_Transit_Reverse"),
    },
    {
        "area_id": "ship_cryo_vaults",
        "display_name": "Cryo Vaults",
        "map": "/Game/ShipLayouts/Maps/L_CryoVaultsRaid",
        "width_cm": 37200,
        "depth_cm": 31200,
        "stories": 3,
        "style": "organic",
        "tier": "end_game",
        "bosses": ["boss.archivist_sol", "boss.caretaker_jex"],
        "boss_decks": [1, 0],
        "extractions": [
            ("SouthReturn", "ship_cryo_vaults.south_return"),
            ("NorthReturn", "ship_cryo_vaults.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.cryo_vaults_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.cryo_vaults_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.cryo_vaults_watch",
        "npc_provider": None,
        "description": (
            "Three-story deep cryogenic sleeper vaults (0.372 x 0.312 km) with chilled "
            "cryo-pod galleries, thermal-lock bulkheads, monitoring mezzanine wings, "
            "condenser catwalks, and sub-floor refrigerant conduits."
        ),
        "bays": {"west": 6, "east": 25, "south": 6, "north": 20},
        "sign_mesh": ("SM_Sign_Reclamation", "SM_Sign_Reclamation_Reverse"),
    },
    {
        "area_id": "ship_command_deck",
        "display_name": "Command Deck",
        "map": "/Game/ShipLayouts/Maps/L_CommandDeckRaid",
        "width_cm": 43200,
        "depth_cm": 36000,
        "stories": 4,
        "style": "clean",
        "tier": "end_game",
        "bosses": ["boss.admiral_vance", "boss.ai_custodian"],
        "boss_decks": [1, 3],
        "extractions": [
            ("SouthReturn", "ship_command_deck.south_return"),
            ("NorthReturn", "ship_command_deck.north_return"),
        ],
        "loot": [
            ("PrimaryParcel", "shipboard.loot.command_deck_primary_parcel", 1),
            ("OptionalSalvage", "shipboard.loot.command_deck_optional_salvage", 2),
        ],
        "guard_encounter": "shipboard.encounter.command_deck_watch",
        "npc_provider": None,
        "description": (
            "Four-story flagship command complex (0.432 x 0.360 km) with ceremonial "
            "approaches, flag-bridge war-room mezzanines, sweeping telemetry gantries, "
            "a towering AI-core scaffolding crown, and sub-deck service conduits."
        ),
        "bays": {"west": 7, "east": 29, "south": 6, "north": 24},
        "sign_mesh": ("SM_Sign_Transit", "SM_Sign_Transit_Reverse"),
    },
]

KIT_PROP_Z_OFFSET = {
    "SM_ServiceBench": 55,
    "SM_ServiceCart": 65,
    "SM_CoolantManifold": 110,
    "SM_ReclamationVessel": 100,
    "SM_TransitKiosk": 110,
    "SM_TransitBench": 50,
}

STYLE_PROP_PALETTES = {
    "industrial": {
        "style_dir": "Industrial",
        "source_dir": "content/ship-art/environment-studies/industrial",
        "heavy": [
            ("SM_Industrial_EngineModule", "machinery"),
            ("SM_Industrial_PressureVessel", "machinery"),
            ("SM_Industrial_MachineBench", "workstation"),
            ("SM_Industrial_BulkCrate", "prop"),
        ],
        "medium": [
            ("SM_Industrial_ControlPanel", "workstation"),
            ("SM_Industrial_ToolChest", "prop"),
            ("SM_Industrial_Conduit", "machinery"),
            ("SM_Industrial_Vent", "machinery"),
        ],
        "vestibule": [
            ("style", "SM_Industrial_ControlPanel", "workstation"),
            ("style", "SM_Industrial_BulkCrate", "prop"),
            ("kit", "SM_ServiceCart", "prop"),
            ("style", "SM_Industrial_MachineBench", "workstation"),
            ("style", "SM_Industrial_ToolChest", "prop"),
            ("kit", "SM_ServiceBench", "workstation"),
            ("style", "SM_Industrial_PressureVessel", "machinery"),
            ("kit", "SM_CoolantManifold", "machinery"),
            ("style", "SM_Industrial_EngineModule", "machinery"),
            ("style", "SM_Industrial_BulkCrate", "prop"),
            ("style", "SM_Industrial_ControlPanel", "workstation"),
            ("style", "SM_Industrial_ToolChest", "prop"),
        ],
        "luminaire": "SM_Industrial_Light",
        "kit_props": [
            ("SM_ServiceBench", "workstation"),
            ("SM_ServiceCart", "prop"),
            ("SM_CoolantManifold", "machinery"),
            ("SM_ReclamationVessel", "machinery"),
        ],
    },
    "clean": {
        "style_dir": "Clean",
        "source_dir": "content/ship-art/environment-studies/clean",
        "heavy": [
            ("SM_Clean_Terminal", "kiosk"),
            ("SM_Clean_Cabinet", "workstation"),
            ("SM_Clean_Bench", "seating"),
            ("SM_Clean_Case", "prop"),
        ],
        "medium": [
            ("SM_Clean_Terminal", "kiosk"),
            ("SM_Clean_Bench", "seating"),
            ("SM_Clean_Cabinet", "workstation"),
            ("SM_Clean_Case", "prop"),
        ],
        "vestibule": [
            ("style", "SM_Clean_Terminal", "kiosk"),
            ("style", "SM_Clean_Case", "prop"),
            ("kit", "SM_ServiceCart", "prop"),
            ("style", "SM_Clean_Cabinet", "workstation"),
            ("style", "SM_Clean_Bench", "seating"),
            ("kit", "SM_ServiceBench", "workstation"),
            ("style", "SM_Clean_Terminal", "kiosk"),
            ("kit", "SM_CoolantManifold", "machinery"),
            ("style", "SM_Clean_Cabinet", "workstation"),
            ("style", "SM_Clean_Case", "prop"),
            ("style", "SM_Clean_Bench", "seating"),
            ("kit", "SM_TransitKiosk", "kiosk"),
        ],
        "luminaire": "SM_Clean_Light",
        "kit_props": [
            ("SM_TransitKiosk", "kiosk"),
            ("SM_TransitBench", "seating"),
            ("SM_ServiceCart", "prop"),
            ("SM_ServiceBench", "workstation"),
        ],
    },
    "organic": {
        "style_dir": "Organic",
        "source_dir": "content/ship-art/environment-studies/organic",
        "heavy": [
            ("SM_Organic_Basin", "machinery"),
            ("SM_Organic_GrowRack", "machinery"),
            ("SM_Organic_WaterTank", "machinery"),
            ("SM_Organic_Biofilter", "machinery"),
        ],
        "medium": [
            ("SM_Organic_NutrientPump", "machinery"),
            ("SM_Organic_Manifold", "machinery"),
            ("SM_Organic_ControlPanel", "workstation"),
            ("SM_Organic_SeedCase", "prop"),
        ],
        "vestibule": [
            ("style", "SM_Organic_ControlPanel", "workstation"),
            ("style", "SM_Organic_GrowRack", "machinery"),
            ("kit", "SM_ServiceCart", "prop"),
            ("style", "SM_Organic_WaterTank", "machinery"),
            ("style", "SM_Organic_Biofilter", "machinery"),
            ("kit", "SM_ServiceBench", "workstation"),
            ("style", "SM_Organic_Basin", "machinery"),
            ("kit", "SM_CoolantManifold", "machinery"),
            ("style", "SM_Organic_GrowRack", "machinery"),
            ("style", "SM_Organic_WaterTank", "machinery"),
            ("style", "SM_Organic_Biofilter", "machinery"),
            ("style", "SM_Organic_ControlPanel", "workstation"),
        ],
        "luminaire": "SM_Organic_GrowLight",
        "kit_props": [
            ("SM_CoolantManifold", "machinery"),
            ("SM_ServiceBench", "workstation"),
            ("SM_ReclamationVessel", "machinery"),
            ("SM_ServiceCart", "prop"),
        ],
    },
}


def _bay_x(col: int) -> int:
    return col * BAY_CM


def _bay_y(row: int) -> int:
    return row * BAY_CM


def _bay_center_x(col: int) -> int:
    return col * BAY_CM + BAY_CM // 2


def _bay_center_y(row: int) -> int:
    return row * BAY_CM + BAY_CM // 2


def _add_partition_line(
    walls: list[dict],
    doors: list[dict],
    *,
    prefix: str,
    axis: str,
    fixed_coord: int,
    start_bay: int,
    end_bay: int,
    door_bays: dict[int, str],
    open_bays: set[int] | None = None,
    deck: int = 0,
) -> None:
    """Emit solid 1200cm wall runs and 300x400 doorway bays (450+300+450=1200) along a bay line."""
    open_bays = open_bays or set()
    deck_z = deck * STORY_HEIGHT_CM
    wall_z = deck_z + STORY_HEIGHT_CM // 2
    door_z = deck_z + DOOR_HEIGHT_CM // 2

    run_start: int | None = None
    run_idx = 0

    def flush_run(end_exclusive: int) -> None:
        nonlocal run_start, run_idx
        if run_start is None:
            return
        length = (end_exclusive - run_start) * BAY_CM
        mid = run_start * BAY_CM + length // 2
        if axis == "x":
            center = [fixed_coord, mid, wall_z]
            size = [WALL_THICKNESS_CM, length, STORY_HEIGHT_CM]
        else:
            center = [mid, fixed_coord, wall_z]
            size = [length, WALL_THICKNESS_CM, STORY_HEIGHT_CM]
        walls.append({
            "name": f"{prefix}_Seg{run_idx:02d}",
            "center": center,
            "size": size,
            "deck": deck,
            "mesh_role": "bulkhead",
        })
        run_idx += 1
        run_start = None

    for bay in range(start_bay, end_bay):
        if bay in open_bays:
            flush_run(bay)
            continue
        if bay in door_bays:
            flush_run(bay)
            door_name = door_bays[bay]
            bay_lo = bay * BAY_CM
            bay_mid = bay_lo + BAY_CM // 2
            jamb_a_mid = bay_lo + JAMB_LENGTH_CM // 2
            jamb_b_mid = bay_lo + BAY_CM - JAMB_LENGTH_CM // 2
            if axis == "x":
                walls.append({
                    "name": f"{door_name}_JambA",
                    "center": [fixed_coord, jamb_a_mid, wall_z],
                    "size": [WALL_THICKNESS_CM, JAMB_LENGTH_CM, STORY_HEIGHT_CM],
                    "deck": deck,
                    "mesh_role": "doorway_jamb",
                    "doorway_bay": door_name,
                })
                walls.append({
                    "name": f"{door_name}_JambB",
                    "center": [fixed_coord, jamb_b_mid, wall_z],
                    "size": [WALL_THICKNESS_CM, JAMB_LENGTH_CM, STORY_HEIGHT_CM],
                    "deck": deck,
                    "mesh_role": "doorway_jamb",
                    "doorway_bay": door_name,
                })
                doors.append({
                    "name": door_name,
                    "center": [fixed_coord, bay_mid, door_z],
                    "clear_width_cm": DOOR_WIDTH_CM,
                    "clear_height_cm": DOOR_HEIGHT_CM,
                    "axis": "x",
                    "deck": deck,
                })
            else:
                walls.append({
                    "name": f"{door_name}_JambA",
                    "center": [jamb_a_mid, fixed_coord, wall_z],
                    "size": [JAMB_LENGTH_CM, WALL_THICKNESS_CM, STORY_HEIGHT_CM],
                    "deck": deck,
                    "mesh_role": "doorway_jamb",
                    "doorway_bay": door_name,
                })
                walls.append({
                    "name": f"{door_name}_JambB",
                    "center": [jamb_b_mid, fixed_coord, wall_z],
                    "size": [JAMB_LENGTH_CM, WALL_THICKNESS_CM, STORY_HEIGHT_CM],
                    "deck": deck,
                    "mesh_role": "doorway_jamb",
                    "doorway_bay": door_name,
                })
                doors.append({
                    "name": door_name,
                    "center": [bay_mid, fixed_coord, door_z],
                    "clear_width_cm": DOOR_WIDTH_CM,
                    "clear_height_cm": DOOR_HEIGHT_CM,
                    "axis": "y",
                    "deck": deck,
                })
            continue
        if run_start is None:
            run_start = bay

    flush_run(end_bay)


def _slab(name: str, col_lo: int, col_hi: int, row_lo: int, row_hi: int, deck_z: int) -> dict:
    w = (col_hi - col_lo) * BAY_CM
    d = (row_hi - row_lo) * BAY_CM
    cx = col_lo * BAY_CM + w // 2
    cy = row_lo * BAY_CM + d // 2
    return {
        "name": name,
        "center": [cx, cy, deck_z - FLOOR_THICKNESS_CM // 2],
        "size": [w, d, FLOOR_THICKNESS_CM],
    }


def _build_gantry_line(
    gantries: list[dict],
    prefix: str,
    deck: int,
    axis: str,
    fixed_coord: int,
    start_coord: int,
    end_coord: int,
    junction_coords: set[int],
) -> None:
    """Build 600x300 catwalk/gantry segments along an axis at deck Z."""
    z = deck * STORY_HEIGHT_CM
    step = 600
    lo, hi = min(start_coord, end_coord), max(start_coord, end_coord)
    idx = 0
    pos = lo
    while pos + step <= hi:
        mid = pos + step // 2
        is_open = any(abs(mid - j) <= 350 for j in junction_coords)
        asset = "SM_ShipGantryOpen_600x300" if is_open else "SM_ShipGantry_600x300"
        if axis == "x":
            center = [mid, fixed_coord, z]
            yaw = 0
            size = [600, 300, 40 if is_open else 120]
        else:
            center = [fixed_coord, mid, z]
            yaw = 90
            size = [300, 600, 40 if is_open else 120]
        gantries.append({
            "name": f"{prefix}_{idx:02d}",
            "deck": deck,
            "asset": asset,
            "center": center,
            "yaw": yaw,
            "size": size,
        })
        idx += 1
        pos += step


def build_layout(spec: dict, catalog: dict) -> dict:
    area_id = spec["area_id"]
    W = spec["width_cm"]
    D = spec["depth_cm"]
    stories = spec["stories"]
    total_h = stories * STORY_HEIGHT_CM
    cols = W // BAY_CM
    rows = D // BAY_CM
    bays = spec["bays"]
    c_west, c_east = bays["west"], bays["east"]
    r_south, r_north = bays["south"], bays["north"]
    c_mid = (c_west + c_east) // 2
    r_mid = (r_south + r_north) // 2

    walls: list[dict] = [
        {
            "name": "HullSouth",
            "center": [W // 2, WALL_THICKNESS_CM // 2, total_h // 2],
            "size": [W, WALL_THICKNESS_CM, total_h],
            "deck": -1,
            "mesh_role": "bulkhead",
        },
        {
            "name": "HullNorth",
            "center": [W // 2, D - WALL_THICKNESS_CM // 2, total_h // 2],
            "size": [W, WALL_THICKNESS_CM, total_h],
            "deck": -1,
            "mesh_role": "bulkhead",
        },
        {
            "name": "HullWest",
            "center": [WALL_THICKNESS_CM // 2, D // 2, total_h // 2],
            "size": [WALL_THICKNESS_CM, D, total_h],
            "deck": -1,
            "mesh_role": "bulkhead",
        },
        {
            "name": "HullEast",
            "center": [W - WALL_THICKNESS_CM // 2, D // 2, total_h // 2],
            "size": [WALL_THICKNESS_CM, D, total_h],
            "deck": -1,
            "mesh_role": "bulkhead",
        },
    ]
    doors: list[dict] = []

    # Deck 0 structural bulkheads forming distinct interconnected compartments.
    # Every wall dividing sectors has 2+ doors so single-door closure never severs objectives.
    _add_partition_line(
        walls, doors,
        prefix="WestEntryBulkhead",
        axis="x",
        fixed_coord=_bay_x(c_west),
        start_bay=1,
        end_bay=r_north,
        door_bays={
            r_south + 2: "EntryDoorSouth",
            r_north - 2: "EntryDoorNorth",
        },
        open_bays={r_south - 2},
        deck=0,
    )
    _add_partition_line(
        walls, doors,
        prefix="EastVaultBulkhead",
        axis="x",
        fixed_coord=_bay_x(c_east),
        start_bay=1,
        end_bay=r_north,
        door_bays={
            r_south + 2: "EastVaultDoorSouth",
            r_north - 2: "EastVaultDoorNorth",
        },
        open_bays={r_south - 2},
        deck=0,
    )
    _add_partition_line(
        walls, doors,
        prefix="NorthServiceBulkhead",
        axis="y",
        fixed_coord=_bay_y(r_north),
        start_bay=1,
        end_bay=cols - 1,
        door_bays={
            c_west + 2: "ServiceDoorWest",
            c_east - 2: "ServiceDoorEast",
        },
        open_bays={2, cols - 3},
        deck=0,
    )
    _add_partition_line(
        walls, doors,
        prefix="SouthBayBulkhead",
        axis="y",
        fixed_coord=_bay_y(r_south),
        start_bay=c_west + 1,
        end_bay=c_east,
        door_bays={
            c_west + 3: "SouthBayDoorWest",
            c_east - 3: "SouthBayDoorEast",
        },
        deck=0,
    )

    ps_x = _bay_center_x(1)
    ps_y = _bay_center_y(r_south + 2)

    # Tactical waist-high cover islands on Deck 0: arrival vestibule sightline + central atrium apron
    cover_positions = [
        # Arrival vestibule flanking tactical cover barriers (600-3600 cm ahead of PlayerStart, >=600cm clear center lane)
        ("VestibuleCoverForeSouth", ps_x + 800, ps_y - 400, [300, 50, 200]),
        ("VestibuleCoverForeNorth", ps_x + 850, ps_y + 400, [300, 50, 200]),
        ("VestibuleCoverMidSouth", ps_x + 2100, ps_y - 450, [50, 300, 200]),
        ("VestibuleCoverMidNorth", ps_x + 2400, ps_y + 450, [50, 300, 200]),
        ("VestibuleCoverApproachSouth", ps_x + 3150, ps_y - 420, [300, 50, 200]),
        ("VestibuleCoverApproachNorth", ps_x + 3300, ps_y + 420, [300, 50, 200]),
        # Central apron entry & atrium cover islands
        ("ApronEntryCoverSouth", _bay_x(c_west) + 900, ps_y - 450, [50, 300, 200]),
        ("ApronEntryCoverNorth", _bay_x(c_west) + 900, ps_y + 450, [50, 300, 200]),
        ("AtriumCoverWest", _bay_center_x(c_west + 3), _bay_center_y(r_mid - 2), [300, 50, 200]),
        ("AtriumCoverCenter", _bay_center_x(c_mid), _bay_center_y(r_mid - 2), [300, 50, 200]),
        ("AtriumCoverEast", _bay_center_x(c_east - 3), _bay_center_y(r_mid + 2), [300, 50, 200]),
        ("SouthBayCover", _bay_center_x(c_mid), _bay_center_y(r_south - 2), [300, 50, 200]),
    ]
    for cname, cx, cy, csize in cover_positions:
        walls.append({
            "name": cname,
            "center": [cx, cy, csize[2] // 2],
            "size": csize,
            "deck": 0,
            "mesh_role": "cover",
        })

    # Deck 1 mezzanine slabs surrounding the dramatic central multi-story atrium void
    # West mezzanine starts at col (c_west - 2) so cols [1 .. c_west - 2] open into a soaring
    # multi-story arrival vestibule directly ahead of PlayerStart with immediate Frame-1 verticality.
    # Exact non-overlapping 1200cm multiples:
    #   West wing: cols [c_west-2 .. c_west], rows [r_south .. r_north]
    #   East wing: cols [c_east .. cols-1], rows [r_south .. r_north]
    #   North balcony: cols [c_west .. c_east], rows [r_north-2 .. r_north]
    #   South balcony: cols [c_west .. c_east], rows [r_south .. r_south+2]
    d1_slabs = [
        _slab("Deck1_WestMezzanine", c_west - 2, c_west, r_south, r_north, STORY_HEIGHT_CM),
        _slab("Deck1_EastMezzanine", c_east, cols - 1, r_south, r_north, STORY_HEIGHT_CM),
        _slab("Deck1_NorthBalcony", c_west, c_east, r_north - 2, r_north, STORY_HEIGHT_CM),
        _slab("Deck1_SouthBalcony", c_west, c_east, r_south, r_south + 2, STORY_HEIGHT_CM),
    ]

    # Deck 1 interior security bulkheads placed strictly inside West/East mezzanine slabs
    # so both sides of every Deck 1 doorway have solid Deck 1 flooring (2 doors per wing -> no bottleneck)
    _add_partition_line(
        walls, doors,
        prefix="Deck1_WestBulkhead",
        axis="x",
        fixed_coord=_bay_x(c_west - 1),
        start_bay=r_south + 2,
        end_bay=r_north - 2,
        door_bays={
            r_south + 3: "UpperWestDoorSouth",
            r_north - 4: "UpperWestDoorNorth",
        },
        deck=1,
    )
    _add_partition_line(
        walls, doors,
        prefix="Deck1_EastBulkhead",
        axis="x",
        fixed_coord=_bay_x(c_east + 1),
        start_bay=r_south + 2,
        end_bay=r_north - 2,
        door_bays={
            r_south + 3: "UpperEastDoorSouth",
            r_north - 4: "UpperEastDoorNorth",
        },
        deck=1,
    )

    # Walkable ramps (SM_ShipRamp_900x300x450) connecting all consecutive stories
    # Ramp length 900cm along travel axis, width 300cm, rise 450cm (26.5 deg walkable slope)
    ramps: list[dict] = [
        # Deck 0 -> Deck 1 (4 corner atrium ramps)
        {
            "name": "Ramp_D0_D1_SouthWest",
            "from_deck": 0, "to_deck": 1,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_west + 2), _bay_y(r_south + 2) + 450, 225],
            "base_z_cm": 0, "top_z_cm": 450,
            "yaw": 270,
            "size": [300, 900, 450],
        },
        {
            "name": "Ramp_D0_D1_SouthEast",
            "from_deck": 0, "to_deck": 1,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_east - 3), _bay_y(r_south + 2) + 450, 225],
            "base_z_cm": 0, "top_z_cm": 450,
            "yaw": 270,
            "size": [300, 900, 450],
        },
        {
            "name": "Ramp_D0_D1_NorthWest",
            "from_deck": 0, "to_deck": 1,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_west + 2), _bay_y(r_north - 2) - 450, 225],
            "base_z_cm": 0, "top_z_cm": 450,
            "yaw": 90,
            "size": [300, 900, 450],
        },
        {
            "name": "Ramp_D0_D1_NorthEast",
            "from_deck": 0, "to_deck": 1,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_east - 3), _bay_y(r_north - 2) - 450, 225],
            "base_z_cm": 0, "top_z_cm": 450,
            "yaw": 90,
            "size": [300, 900, 450],
        },
        # Deck 1 -> Deck 2 (4 ramps rising from Deck 1 balconies/mezzanines to Deck 2 gantries)
        {
            "name": "Ramp_D1_D2_NorthWest",
            "from_deck": 1, "to_deck": 2,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_west + 1), _bay_y(r_north - 1), 675],
            "base_z_cm": 450, "top_z_cm": 900,
            "yaw": 0,
            "size": [900, 300, 450],
        },
        {
            "name": "Ramp_D1_D2_NorthEast",
            "from_deck": 1, "to_deck": 2,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_east - 2), _bay_y(r_north - 1), 675],
            "base_z_cm": 450, "top_z_cm": 900,
            "yaw": 180,
            "size": [900, 300, 450],
        },
        {
            "name": "Ramp_D1_D2_SouthWest",
            "from_deck": 1, "to_deck": 2,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_west + 1), _bay_y(r_south + 1), 675],
            "base_z_cm": 450, "top_z_cm": 900,
            "yaw": 0,
            "size": [900, 300, 450],
        },
        {
            "name": "Ramp_D1_D2_SouthEast",
            "from_deck": 1, "to_deck": 2,
            "asset": "SM_ShipRamp_900x300x450",
            "center": [_bay_center_x(c_east - 2), _bay_y(r_south + 1), 675],
            "base_z_cm": 450, "top_z_cm": 900,
            "yaw": 180,
            "size": [900, 300, 450],
        },
    ]

    if stories >= 4:
        ramps.extend([
            {
                "name": "Ramp_D2_D3_WestCrown",
                "from_deck": 2, "to_deck": 3,
                "asset": "SM_ShipRamp_900x300x450",
                "center": [_bay_x(c_west + 3) + 450, _bay_center_y(r_mid), 1125],
                "base_z_cm": 900, "top_z_cm": 1350,
                "yaw": 0,
                "size": [900, 300, 450],
            },
            {
                "name": "Ramp_D2_D3_EastCrown",
                "from_deck": 2, "to_deck": 3,
                "asset": "SM_ShipRamp_900x300x450",
                "center": [_bay_x(c_east - 3) - 450, _bay_center_y(r_mid), 1125],
                "base_z_cm": 900, "top_z_cm": 1350,
                "yaw": 180,
                "size": [900, 300, 450],
            },
        ])

    # Deck 2 elevated catwalks & gantries (Z = 900)
    gx_west = _bay_x(c_west + 2)
    gx_east = _bay_x(c_east - 2)
    gx_mid = _bay_center_x(c_mid)
    gy_south = _bay_y(r_south + 1)
    gy_north = _bay_y(r_north - 1)
    gy_mid = _bay_center_y(r_mid)

    gantries: list[dict] = []
    x_juncs = {gx_west, gx_mid, gx_east}
    y_juncs = {gy_south, gy_mid, gy_north}
    _build_gantry_line(gantries, "Gantry_D2_NorthSpan", 2, "x", gy_north, gx_west, gx_east, x_juncs)
    _build_gantry_line(gantries, "Gantry_D2_SouthSpan", 2, "x", gy_south, gx_west, gx_east, x_juncs)
    _build_gantry_line(gantries, "Gantry_D2_MidBridge", 2, "x", gy_mid, gx_west, gx_east, x_juncs)
    _build_gantry_line(gantries, "Gantry_D2_WestRun", 2, "y", gx_west, gy_south, gy_north, y_juncs)
    _build_gantry_line(gantries, "Gantry_D2_EastRun", 2, "y", gx_east, gy_south, gy_north, y_juncs)
    _build_gantry_line(gantries, "Gantry_D2_MidCross", 2, "y", gx_mid, gy_south, gy_north, y_juncs)

    # Deck 3 high scaffolding catwalks (Z = 1350) on 4-story maps
    if stories >= 4:
        d3_x_lo = _bay_x(c_west + 4)
        d3_x_hi = _bay_x(c_east - 4)
        d3_y_lo = _bay_y(r_south + 3)
        d3_y_hi = _bay_y(r_north - 3)
        d3_x_juncs = {d3_x_lo, gx_mid, d3_x_hi}
        d3_y_juncs = {d3_y_lo, gy_mid, d3_y_hi}
        _build_gantry_line(gantries, "Gantry_D3_NorthCrown", 3, "x", d3_y_hi, d3_x_lo, d3_x_hi, d3_x_juncs)
        _build_gantry_line(gantries, "Gantry_D3_SouthCrown", 3, "x", d3_y_lo, d3_x_lo, d3_x_hi, d3_x_juncs)
        _build_gantry_line(gantries, "Gantry_D3_CenterCrown", 3, "x", gy_mid, d3_x_lo, d3_x_hi, d3_x_juncs)
        _build_gantry_line(gantries, "Gantry_D3_WestCrown", 3, "y", d3_x_lo, d3_y_lo, d3_y_hi, d3_y_juncs)
        _build_gantry_line(gantries, "Gantry_D3_EastCrown", 3, "y", d3_x_hi, d3_y_lo, d3_y_hi, d3_y_juncs)

    # Arrival vestibule overhead gantry crossings in PlayerStart opening sightline (Frame-1 verticality)
    vest_gantry_x = ps_x + 1200  # 3000 cm (12m ahead of PlayerStart, exact 600cm grid)
    vest_mezz_x = _bay_x(c_west - 2)
    vest_y_lo = ps_y - 1200
    vest_y_hi = ps_y + 1200
    _build_gantry_line(
        gantries, "Gantry_D1_VestibuleCross", 1, "y",
        vest_gantry_x, vest_y_lo, vest_y_hi, {ps_y - 900, ps_y + 900},
    )
    _build_gantry_line(
        gantries, "Gantry_D1_VestibuleSpurSouth", 1, "x",
        ps_y - 900, vest_gantry_x, vest_mezz_x, {vest_gantry_x, vest_mezz_x},
    )
    _build_gantry_line(
        gantries, "Gantry_D1_VestibuleSpurNorth", 1, "x",
        ps_y + 900, vest_gantry_x, vest_mezz_x, {vest_gantry_x, vest_mezz_x},
    )
    _build_gantry_line(
        gantries, "Gantry_D2_VestibuleHighCross", 2, "y",
        ps_x + 1800, vest_y_lo, vest_y_hi, {ps_y},
    )

    # Structural scaffolding towers (SM_ShipScaffolding_300x300x450) supporting gantries
    scaffolding: list[dict] = []
    # Framing scaffolding towers flanking the arrival vestibule gantry (900cm wide clear center lane)
    for label, ty in (("VestibuleSouth", ps_y - 600), ("VestibuleNorth", ps_y + 600)):
        for d_idx in range(2):
            scaffolding.append({
                "name": f"Scaffold_{label}_D{d_idx}",
                "deck": d_idx,
                "asset": "SM_ShipScaffolding_300x300x450",
                "center": [vest_gantry_x, ty, d_idx * STORY_HEIGHT_CM + 225],
                "yaw": 0,
                "size": [300, 300, 450],
            })
    tower_coords = [
        ("NW", gx_west + 300, gy_north - 300),
        ("NE", gx_east - 300, gy_north - 300),
        ("SW", gx_west + 300, gy_south + 300),
        ("SE", gx_east - 300, gy_south + 300),
        ("MidNorth", gx_mid, gy_north - 300),
        ("MidSouth", gx_mid, gy_south + 300),
    ]
    for label, tx, ty in tower_coords:
        for d_idx in range(stories - 1):
            scaffolding.append({
                "name": f"Scaffold_{label}_D{d_idx}",
                "deck": d_idx,
                "asset": "SM_ShipScaffolding_300x300x450",
                "center": [tx, ty, d_idx * STORY_HEIGHT_CM + 225],
                "yaw": 0,
                "size": [300, 300, 450],
            })

    # Crouch/prone crawlable maintenance vents & conduits (SM_ShipVentConduit_600x180x160)
    vents_conduits: list[dict] = [
        {
            "name": "Vent_D0_WestFlank_South",
            "deck": 0,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_x(c_west), _bay_center_y(r_south + 4), 80],
            "yaw": 0,
            "size": [600, 180, 160],
            "entry_point": [_bay_x(c_west) - 350, _bay_center_y(r_south + 4), 0],
            "exit_point": [_bay_x(c_west) + 350, _bay_center_y(r_south + 4), 0],
        },
        {
            "name": "Vent_D0_EastFlank_South",
            "deck": 0,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_x(c_east), _bay_center_y(r_south + 4), 80],
            "yaw": 0,
            "size": [600, 180, 160],
            "entry_point": [_bay_x(c_east) - 350, _bay_center_y(r_south + 4), 0],
            "exit_point": [_bay_x(c_east) + 350, _bay_center_y(r_south + 4), 0],
        },
        {
            "name": "Vent_D0_NorthService_Mid",
            "deck": 0,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_center_x(c_mid), _bay_y(r_north), 80],
            "yaw": 90,
            "size": [180, 600, 160],
            "entry_point": [_bay_center_x(c_mid), _bay_y(r_north) - 350, 0],
            "exit_point": [_bay_center_x(c_mid), _bay_y(r_north) + 350, 0],
        },
        {
            "name": "Vent_D0_SouthBay_Mid",
            "deck": 0,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_center_x(c_mid), _bay_y(r_south), 80],
            "yaw": 90,
            "size": [180, 600, 160],
            "entry_point": [_bay_center_x(c_mid), _bay_y(r_south) - 350, 0],
            "exit_point": [_bay_center_x(c_mid), _bay_y(r_south) + 350, 0],
        },
        {
            "name": "Vent_D1_WestMezzanine_Bypass",
            "deck": 1,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_x(c_west - 1), _bay_center_y(r_mid), 450 + 80],
            "yaw": 0,
            "size": [600, 180, 160],
            "entry_point": [_bay_x(c_west - 1) - 350, _bay_center_y(r_mid), 450],
            "exit_point": [_bay_x(c_west - 1) + 350, _bay_center_y(r_mid), 450],
        },
        {
            "name": "Vent_D1_EastMezzanine_Bypass",
            "deck": 1,
            "asset": "SM_ShipVentConduit_600x180x160",
            "center": [_bay_x(c_east + 1), _bay_center_y(r_mid), 450 + 80],
            "yaw": 0,
            "size": [600, 180, 160],
            "entry_point": [_bay_x(c_east + 1) - 350, _bay_center_y(r_mid), 450],
            "exit_point": [_bay_x(c_east + 1) + 350, _bay_center_y(r_mid), 450],
        },
    ]

    # Decks manifest
    decks_meta = [
        {
            "deck_index": 0,
            "name": "Deck0_MainFloor",
            "z_cm": 0,
            "slabs": [
                {
                    "name": "ShipDeck",
                    "center": [W // 2, D // 2, -FLOOR_THICKNESS_CM // 2],
                    "size": [W, D, FLOOR_THICKNESS_CM],
                }
            ],
        },
        {
            "deck_index": 1,
            "name": "Deck1_Mezzanine",
            "z_cm": STORY_HEIGHT_CM,
            "slabs": d1_slabs,
        },
        {
            "deck_index": 2,
            "name": "Deck2_OverheadGantries",
            "z_cm": STORY_HEIGHT_CM * 2,
            "slabs": [],
        },
    ]
    if stories >= 4:
        decks_meta.append({
            "deck_index": 3,
            "name": "Deck3_HighScaffolding",
            "z_cm": STORY_HEIGHT_CM * 3,
            "slabs": [],
        })

    # Authoritative catalog-driven IDs (falls back to spec if map not yet in catalog)
    cat_extractions = {
        e["marker_id"]: e["endpoint_id"]
        for e in catalog.get("extractions", [])
        if e.get("map_id") == area_id
    }
    cat_loot = {
        l["marker_id"]: l["loot_id"]
        for l in catalog.get("loot_sources", [])
        if l.get("map_id") == area_id
    }
    cat_guards = {
        g["post_marker"]: g["encounter_id"]
        for g in catalog.get("encounters", [])
        if g.get("map_id") == area_id
    }
    cat_providers = {
        p["post_anchor_marker"]: p["npc_provider_id"]
        for p in catalog.get("npc_providers", [])
        if p.get("area_id") == area_id
    }

    ext_a_name, ext_a_id = spec["extractions"][0]
    ext_b_name, ext_b_id = spec["extractions"][1]
    ext_a_id = cat_extractions.get(ext_a_name, ext_a_id)
    ext_b_id = cat_extractions.get(ext_b_name, ext_b_id)
    loot_primary_name, loot_primary_id, loot_primary_deck = spec["loot"][0]
    loot_opt_name, loot_opt_id, loot_opt_deck = spec["loot"][1]
    loot_primary_id = cat_loot.get(loot_primary_name, loot_primary_id)
    loot_opt_id = cat_loot.get(loot_opt_name, loot_opt_id)
    guard_encounter_id = cat_guards.get("GuardPost", spec["guard_encounter"])
    npc_provider_bindings = (
        cat_providers
        if cat_providers
        else ({"CivilianPostAnchor": spec["npc_provider"]} if spec["npc_provider"] else {})
    )

    # Civilian patrol loop inside the wide open North Service Corridor (rows [r_north+1 .. rows-2])
    civ_y_lo = _bay_center_y(r_north + 1)
    civ_y_hi = _bay_center_y(rows - 2)
    civ_x_west = _bay_center_x(c_west)
    civ_x_mid_w = _bay_center_x(c_west + 4)
    civ_x_mid_e = _bay_center_x(c_east - 4)
    civ_x_east = _bay_center_x(c_east)

    # Boss marker positions on distinct upper/lower decks
    def boss_pos(deck_idx: int, slot: int) -> list[int]:
        z = deck_idx * STORY_HEIGHT_CM + 100
        if deck_idx == 0:
            return [_bay_center_x(c_mid + (2 if slot == 0 else -2)), _bay_center_y(r_mid + (1 if slot == 0 else -1)), z]
        if deck_idx == 1:
            return [_bay_center_x(c_east + 1 if slot == 0 else c_west - 2), _bay_center_y(r_mid), z]
        if deck_idx == 2:
            return [gx_east if slot == 0 else gx_west, gy_mid, z]
        # deck_idx == 3 (4-story high crown overwatch)
        return [gx_mid, gy_mid, z]

    markers: list[dict] = [
        {"name": "PlayerStart", "kind": "spawn", "deck": 0, "position": [_bay_center_x(1), _bay_center_y(r_south + 2), 100]},
        {"name": "InspectionNook", "kind": "observation", "deck": 0, "position": [_bay_center_x(c_west - 1), _bay_center_y(r_mid), 100]},
        {"name": "ServiceEntry", "kind": "route", "deck": 0, "position": [_bay_center_x(c_west + 2), _bay_center_y(r_north + 1), 100]},
        {"name": "ServiceFar", "kind": "route", "deck": 0, "position": [_bay_center_x(c_east - 2), _bay_center_y(r_north + 1), 100]},
        {"name": "GuardPost", "kind": "guard", "deck": 0, "position": [_bay_center_x(c_mid - 2), _bay_center_y(r_mid), 100]},
        {"name": "GuardPatrolEast", "kind": "patrol", "deck": 0, "position": [_bay_center_x(c_mid + 3), _bay_center_y(r_mid), 100]},
        {
            "name": "BossPost",
            "kind": "boss",
            "deck": spec["boss_decks"][0],
            "boss_id": spec["bosses"][0],
            "position": boss_pos(spec["boss_decks"][0], 0),
        },
    ]
    if len(spec["bosses"]) > 1:
        markers.append({
            "name": "BossPostSecondary",
            "kind": "boss",
            "deck": spec["boss_decks"][1],
            "boss_id": spec["bosses"][1],
            "position": boss_pos(spec["boss_decks"][1], 1),
        })

    markers.extend([
        {"name": "CivilianPostAnchor", "kind": "civilian_post_anchor", "deck": 0, "position": [civ_x_west, civ_y_lo, 100]},
        {"name": "CivilianRoute01", "kind": "civilian_waypoint", "deck": 0, "position": [civ_x_mid_w, civ_y_lo, 100]},
        {"name": "CivilianRoute02", "kind": "civilian_waypoint", "deck": 0, "position": [civ_x_mid_w, civ_y_hi, 100]},
        {"name": "CivilianRoute03", "kind": "civilian_waypoint", "deck": 0, "position": [civ_x_mid_e, civ_y_hi, 100]},
        {"name": "CivilianRoute04", "kind": "civilian_waypoint", "deck": 0, "position": [civ_x_east, civ_y_lo, 100]},
        # Primary loot on Deck 1 East Mezzanine
        {
            "name": loot_primary_name,
            "kind": "loot",
            "deck": loot_primary_deck,
            "position": [_bay_center_x(cols - 2), _bay_center_y(r_south + 3), loot_primary_deck * STORY_HEIGHT_CM + 100],
        },
        # Optional loot on Deck 2 central overhead gantry hub
        {
            "name": loot_opt_name,
            "kind": "loot",
            "deck": loot_opt_deck,
            "position": [gx_mid, gy_mid, loot_opt_deck * STORY_HEIGHT_CM + 100],
        },
        # Two widely separated Deck 0 extractions
        {
            "name": ext_a_name,
            "kind": "extraction",
            "deck": 0,
            "position": [_bay_center_x(c_mid), _bay_center_y(2), 100],
        },
        {
            "name": ext_b_name,
            "kind": "extraction",
            "deck": 0,
            "position": [_bay_center_x(cols - 2), _bay_center_y(rows - 2), 100],
        },
    ])

    # Style-authentic environmental prop bindings across Deck 0, Deck 1, and Deck 2
    palette = STYLE_PROP_PALETTES[spec["style"]]
    style_asset_prefix = STYLES_ROOT + palette["style_dir"] + "/"
    style_src_prefix = palette["source_dir"] + "/"
    prop_bindings: list[dict] = []
    placed_floor_props: list[tuple[float, float, int]] = []

    def _resolve_prop(source_kind: str, mesh: str, deck_z: int) -> tuple[str, str, int]:
        if source_kind == "kit":
            return (
                f"{PROPS_ROOT}{mesh}.{mesh}",
                f"content/ship-art/kit/{mesh}.obj",
                deck_z + KIT_PROP_Z_OFFSET.get(mesh, 0),
            )
        return (
            f"{style_asset_prefix}{mesh}.{mesh}",
            f"{style_src_prefix}{mesh}.fbx",
            deck_z,
        )

    def is_prop_clear(px: float, py: float, pz: float, category: str) -> bool:
        if not (200 <= px <= W - 200 and 200 <= py <= D - 200 and 0 <= pz <= total_h):
            return False
        if category in ("luminaire", "signage"):
            return True
        prop_deck = int(pz // STORY_HEIGHT_CM)
        for d in doors:
            if d.get("deck", 0) == prop_deck and math.hypot(px - d["center"][0], py - d["center"][1]) < 420:
                return False
        for m in markers:
            if m.get("deck", 0) == prop_deck and math.hypot(px - m["position"][0], py - m["position"][1]) < 360:
                return False
        for r in ramps:
            if prop_deck in (r.get("from_deck"), r.get("to_deck")):
                if (abs(px - r["center"][0]) < r["size"][0] / 2 + 360 and
                        abs(py - r["center"][1]) < r["size"][1] / 2 + 360):
                    return False
        for v in vents_conduits:
            if v.get("deck", 0) == prop_deck:
                for vpt in (v["center"], v["entry_point"], v["exit_point"]):
                    if math.hypot(px - vpt[0], py - vpt[1]) < 360:
                        return False
        for s in scaffolding:
            if s.get("deck", 0) == prop_deck:
                if (abs(px - s["center"][0]) < s["size"][0] / 2 + 170 and
                        abs(py - s["center"][1]) < s["size"][1] / 2 + 170):
                    return False
        for w in walls:
            wd = w.get("deck", 0)
            if wd in (-1, prop_deck):
                margin = 100 if w.get("mesh_role") == "cover" else 160
                if (abs(px - w["center"][0]) < w["size"][0] / 2 + margin and
                        abs(py - w["center"][1]) < w["size"][1] / 2 + margin):
                    return False
        for ox, oy, odeck in placed_floor_props:
            if odeck == prop_deck and math.hypot(px - ox, py - oy) < 170:
                return False
        return True

    def try_add_prop(prop_id: str, source_kind: str, mesh: str, cat: str, px: float, py: float, deck_z: int, yaw: int) -> None:
        asset_path, source_path, pz = _resolve_prop(source_kind, mesh, deck_z)
        if is_prop_clear(px, py, pz, cat):
            prop_bindings.append({
                "id": prop_id,
                "category": cat,
                "asset_path": asset_path,
                "source_path": source_path,
                "position": [px, py, pz],
                "yaw": yaw,
            })
            if cat not in ("luminaire", "signage"):
                placed_floor_props.append((px, py, int(pz // STORY_HEIGHT_CM)))

    tag_prefix = "".join(part.capitalize() for part in area_id.split("_")[1:])
    vest_palette = palette["vestibule"]

    # Curated FPS-eye-level arrival vestibule & corridor storytelling clusters (600-3600 cm ahead of PlayerStart)
    # Strictly preserves >= 500 cm wide clear central walking lane and >= 360 cm clearance around PlayerStart/doors/markers.
    vestibule_spots = [
        # Foreground arrival band (520-850 cm ahead, flanking both sides of PlayerStart sightline)
        (ps_x + 520, ps_y - 560, 135),
        (ps_x + 760, ps_y - 820, 20),
        (ps_x + 560, ps_y + 560, 210),
        (ps_x + 820, ps_y + 820, 270),
        # Mid-near band flanking Fore Covers & Scaffolding Towers (1100-1400 cm ahead)
        (ps_x + 1180, ps_y - 980, 90),
        (ps_x + 1240, ps_y + 980, 270),
        (ps_x + 1460, ps_y - 980, 45),
        (ps_x + 1460, ps_y + 980, 315),
        # Scaffolding & Gantry threshold band (1700-2050 cm ahead)
        (ps_x + 1780, ps_y - 740, 90),
        (ps_x + 1820, ps_y + 740, 250),
        (ps_x + 2040, ps_y - 980, 45),
        (ps_x + 2040, ps_y + 980, 315),
        # Mid-corridor band flanking Mid Baffle Covers (2550-2950 cm ahead)
        (ps_x + 2600, ps_y - 680, 90),
        (ps_x + 2650, ps_y + 680, 270),
        (ps_x + 2920, ps_y - 960, 0),
        (ps_x + 2920, ps_y + 960, 180),
        # Bulkhead approach band (3350-3650 cm ahead + flanking EntryDoorSouth)
        (ps_x + 3450, ps_y - 720, 120),
        (ps_x + 3500, ps_y + 720, 240),
        (_bay_x(c_west) - 360, ps_y - 580, 180),
        (_bay_x(c_west) - 360, ps_y + 580, 180),
        # Central apron entry flanks immediately past EntryDoorSouth
        (_bay_x(c_west) + 560, ps_y - 780, 45),
        (_bay_x(c_west) + 560, ps_y + 780, 315),
        (_bay_x(c_west) + 1280, ps_y - 660, 90),
        (_bay_x(c_west) + 1280, ps_y + 660, 270),
    ]
    for idx, (px, py, yaw) in enumerate(vestibule_spots):
        src_kind, mesh, cat = vest_palette[idx % len(vest_palette)]
        try_add_prop(f"{tag_prefix}_VestibuleProp_{idx:02d}", src_kind, mesh, cat, px, py, 0, yaw)

    # Place Deck 0 & Deck 1 style-specific heavy & medium machinery/furniture across the wider ship bays
    d0_spots = [
        (_bay_center_x(2), _bay_center_y(2), 0, 0),
        (_bay_center_x(2), _bay_center_y(r_north - 2), 0, 90),
        (_bay_center_x(c_west + 2), _bay_center_y(2), 0, 0),
        (_bay_center_x(c_east - 2), _bay_center_y(2), 0, 180),
        (_bay_center_x(c_west + 3), _bay_center_y(r_mid - 2), 0, 0),
        (_bay_center_x(c_east - 3), _bay_center_y(r_mid + 2), 0, 180),
        (_bay_center_x(c_mid - 1), _bay_center_y(r_mid - 3), 0, 90),
        (_bay_center_x(c_mid + 1), _bay_center_y(r_mid + 3), 0, 270),
        (_bay_center_x(cols - 2), _bay_center_y(2), 0, 270),
        (_bay_center_x(cols - 2), _bay_center_y(r_mid), 0, 270),
        (_bay_center_x(c_west + 3), _bay_center_y(rows - 2), 0, 180),
        (_bay_center_x(c_east - 3), _bay_center_y(rows - 2), 0, 180),
        # Deck 1 mezzanine workstation/machinery props (strictly inside Deck 1 slabs)
        (_bay_center_x(c_west - 2), _bay_center_y(r_mid), STORY_HEIGHT_CM, 90),
        (_bay_center_x(cols - 2), _bay_center_y(r_mid + 2), STORY_HEIGHT_CM, 270),
        (_bay_center_x(c_mid), _bay_center_y(r_north - 1), STORY_HEIGHT_CM, 180),
        (_bay_center_x(c_mid), _bay_center_y(r_south + 1), STORY_HEIGHT_CM, 0),
    ]
    heavy_list = palette["heavy"]
    medium_list = palette["medium"]
    kit_list = palette["kit_props"]
    for idx, (px, py, deck_z, yaw) in enumerate(d0_spots):
        if idx % 3 == 0:
            mesh, cat = heavy_list[idx % len(heavy_list)]
            src_kind = "style"
        elif idx % 3 == 1:
            mesh, cat = medium_list[idx % len(medium_list)]
            src_kind = "style"
        else:
            mesh, cat = kit_list[idx % len(kit_list)]
            src_kind = "kit"
        try_add_prop(f"{tag_prefix}_Prop_{idx:02d}", src_kind, mesh, cat, px, py, deck_z, yaw)

    # Sector signage in arrival vestibule sightline (facing spawning player) + entry & east vault bulkheads
    sign_fwd, sign_rev = spec["sign_mesh"]
    prop_bindings.extend([
        {
            "id": f"{tag_prefix}_Sign_VestibuleSouth",
            "category": "signage",
            "asset_path": f"{PROPS_ROOT}{sign_fwd}.{sign_fwd}",
            "source_path": f"content/ship-art/kit/{sign_fwd}.obj",
            "position": [vest_gantry_x - 160, ps_y - 600, 320],
            "yaw": 180,
        },
        {
            "id": f"{tag_prefix}_Sign_VestibuleNorth",
            "category": "signage",
            "asset_path": f"{PROPS_ROOT}{sign_rev}.{sign_rev}",
            "source_path": f"content/ship-art/kit/{sign_rev}.obj",
            "position": [vest_gantry_x - 160, ps_y + 600, 320],
            "yaw": 180,
        },
        {
            "id": f"{tag_prefix}_Sign_EntryDoorFlank",
            "category": "signage",
            "asset_path": f"{PROPS_ROOT}{sign_fwd}.{sign_fwd}",
            "source_path": f"content/ship-art/kit/{sign_fwd}.obj",
            "position": [_bay_x(c_west) - 40, ps_y - 360, 330],
            "yaw": 180,
        },
        {
            "id": f"{tag_prefix}_Sign_WestEntry",
            "category": "signage",
            "asset_path": f"{PROPS_ROOT}{sign_fwd}.{sign_fwd}",
            "source_path": f"content/ship-art/kit/{sign_fwd}.obj",
            "position": [_bay_x(c_west) - 40, _bay_center_y(r_mid), 340],
            "yaw": 0,
        },
        {
            "id": f"{tag_prefix}_Sign_EastVault",
            "category": "signage",
            "asset_path": f"{PROPS_ROOT}{sign_rev}.{sign_rev}",
            "source_path": f"content/ship-art/kit/{sign_rev}.obj",
            "position": [_bay_x(c_east) - 40, _bay_center_y(r_mid), 340],
            "yaw": 0,
        },
    ])

    # Overhead luminaires across all stories (arrival vestibule + upper hull ceiling)
    lum_cols = [2, c_west + 2, c_mid, c_east - 2, cols - 2]
    lum_rows = [2, r_south + 2, r_mid, r_north - 2, rows - 2]
    lum_mesh = palette["luminaire"]
    lum_idx = 0
    for lc in lum_cols:
        for lr in lum_rows:
            lx = _bay_center_x(lc)
            ly = _bay_center_y(lr)
            # Upper hull ceiling luminaire
            prop_bindings.append({
                "id": f"{tag_prefix}_Luminaire_Top_{lum_idx:02d}",
                "category": "luminaire",
                "asset_path": f"{style_asset_prefix}{lum_mesh}.{lum_mesh}",
                "source_path": f"{style_src_prefix}{lum_mesh}.fbx",
                "position": [lx, ly, total_h - 40],
                "yaw": 0 if (lum_idx % 2 == 0) else 90,
            })
            lum_idx += 1
    for v_idx, (vx, vz) in enumerate(((ps_x + 600, total_h - 40), (_bay_center_x(c_west - 1), STORY_HEIGHT_CM - 60))):
        prop_bindings.append({
            "id": f"{tag_prefix}_Luminaire_Vestibule_{v_idx:02d}",
            "category": "luminaire",
            "asset_path": f"{style_asset_prefix}{lum_mesh}.{lum_mesh}",
            "source_path": f"{style_src_prefix}{lum_mesh}.fbx",
            "position": [vx, ps_y, vz],
            "yaw": 90,
        })

    # Catalog bindings
    boss_bindings = {"BossPost": spec["bosses"][0]}
    if len(spec["bosses"]) > 1:
        boss_bindings["BossPostSecondary"] = spec["bosses"][1]

    catalog_bindings = {
        "guard_encounters": {"GuardPost": guard_encounter_id},
        "boss_encounters": boss_bindings,
        "loot_sources": {
            loot_primary_name: loot_primary_id,
            loot_opt_name: loot_opt_id,
        },
        "npc_providers": npc_provider_bindings,
    }

    civilian_route_proposal = {
        "status": "approved",
        "post_anchor": "CivilianPostAnchor",
        "actor_post_marker": "CivilianPost",
        "waypoints": [
            "CivilianRoute01",
            "CivilianRoute02",
            "CivilianRoute03",
            "CivilianRoute04",
        ],
    }

    nav = {
        "center": [W // 2, D // 2, total_h // 2],
        "extent": [W // 2, D // 2, total_h // 2 + 100],
    }

    layout = {
        "schema_version": 1,
        "area_id": area_id,
        "display_name": spec["display_name"],
        "map": spec["map"],
        "style": spec["style"],
        "tier": spec["tier"],
        "bosses": list(spec["bosses"]),
        "dimensions_km": [round(W / 100000.0, 3), round(D / 100000.0, 3)],
        "catalog_reference": {
            "path": "content/game/shipboard-catalog.json",
            "catalog_id": catalog["catalog_id"],
            "catalog_version": catalog["catalog_version"],
        },
        "catalog_bindings": catalog_bindings,
        "description": spec["description"],
        "floor": {
            "center": [W // 2, D // 2, -FLOOR_THICKNESS_CM // 2],
            "size": [W, D, FLOOR_THICKNESS_CM],
        },
        "verticality": {
            "stories": stories,
            "story_height_cm": STORY_HEIGHT_CM,
            "total_height_cm": total_h,
            "decks": decks_meta,
            "ramps": ramps,
            "gantries": gantries,
            "scaffolding": scaffolding,
            "vents_conduits": vents_conduits,
        },
        "walls": walls,
        "doors": doors,
        "markers": markers,
        "civilian_route_proposal": civilian_route_proposal,
        "nav": nav,
        "grid_cm": 150,
        "clearance_cm": 63,
        "clearance_height_cm": total_h,
    }

    # Build approved runtime_contracts using canonical contract shape
    from runtime_contracts import draft_contracts  # noqa: E402

    # Temporarily attach environmental bindings & extraction endpoints so draft_contracts builds exact approved contracts
    layout["runtime_contracts"] = {
        "door_actor": {
            "class_path": "/Script/proxima.ProximaDoor",
            "owner_verified_interactable": True,
            "editor_properties": {},
        },
        "extraction_endpoint_ids": {
            ext_a_name: ext_a_id,
            ext_b_name: ext_b_id,
        },
        "extraction_radius_cm": 250,
        "extraction_hold_seconds": 8,
        "environmental_object_bindings": {
            "status": "approved",
            "bindings": prop_bindings,
            "owner_approved": True,
        },
    }
    contracts = draft_contracts(layout, catalog)
    layout["runtime_contracts"].update(contracts)
    return layout


def generate_all(output_dir: Path = LAYOUTS_DIR) -> list[Path]:
    catalog = json.loads(CATALOG_PATH.read_text(encoding="utf-8"))
    output_dir.mkdir(parents=True, exist_ok=True)
    written: list[Path] = []
    for spec in MAP_SPECS:
        layout = build_layout(spec, catalog)
        dest = output_dir / f"{spec['area_id']}.json"
        dest.write_text(json.dumps(layout, indent=2) + "\n", encoding="utf-8")
        written.append(dest)
    return written


def main() -> int:
    written = generate_all()
    print(f"Generated {len(written)} multi-story large-scale ship layout JSONs:")
    for path in written:
        data = json.loads(path.read_text(encoding="utf-8"))
        w, d, _ = data["floor"]["size"]
        v = data["verticality"]
        print(
            f"  {data['area_id']:26s} "
            f"{w/100000:.3f} x {d/100000:.3f} km | "
            f"{v['stories']} stories ({v['total_height_cm']}cm) | "
            f"doors={len(data['doors']):2d} ramps={len(v['ramps']):2d} "
            f"gantries={len(v['gantries']):3d} scaff={len(v['scaffolding']):2d} "
            f"vents={len(v['vents_conduits']):2d} | style={data['style']:10s} tier={data['tier']}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

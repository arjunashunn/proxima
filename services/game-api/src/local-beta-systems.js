import { createHmac, randomBytes, randomUUID } from 'node:crypto';
import { existsSync, readFileSync } from 'node:fs';
import {
  createHmacSigner,
  createMatchmaking,
  SCHEMA_VERSION as MATCHMAKING_SCHEMA_VERSION,
} from '../../matchmaking/src/index.js';
import { createVoiceControls } from '../../voice/src/index.js';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const ITEM_INSTANCE_ID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const DEFAULT_DATABASE_DIR = new URL('../../../content/game/database/', import.meta.url);
const DEFAULT_BOSSES_FILE = new URL('../../../content/game/bosses/shipboard-boss-roster.json', import.meta.url);
const DEFAULT_EVENTS_FILE = new URL('../../../content/game/shipboard-events.json', import.meta.url);

const STARTING_CREDITS = 50000;
const MAX_OPERATOR_LEVEL = 60;
const VOICE_CHANNELS = new Set(['proximity', 'squad', 'guild', 'muted']);
const TELEMETRY_SEVERITIES = new Set(['info', 'warn', 'error', 'crash']);

const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const validId = (value) => typeof value === 'string' && ID.test(value);
const validInstanceId = (value) => typeof value === 'string' && ITEM_INSTANCE_ID.test(value);

function newHexInstanceId() {
  let id = randomUUID().replaceAll('-', '').toLowerCase();
  if (!ITEM_INSTANCE_ID.test(id)) id = `${id.slice(0, 31)}1`;
  return id;
}

function readOptionalJson(urlOrPath) {
  if (!urlOrPath) return null;
  try {
    if (!existsSync(urlOrPath)) return null;
    return JSON.parse(readFileSync(urlOrPath, 'utf8'));
  } catch {
    return null;
  }
}

function parsePagination(query = {}, { defaultPageSize = 25, maxPageSize = 100 } = {}) {
  const rawPage = Number(query.page ?? 1);
  const rawSize = Number(query.page_size ?? query.limit ?? defaultPageSize);
  const page = Number.isInteger(rawPage) && rawPage >= 1 ? rawPage : 1;
  const pageSize = Number.isInteger(rawSize) && rawSize >= 1
    ? Math.min(rawSize, maxPageSize)
    : defaultPageSize;
  return { page, pageSize, offset: (page - 1) * pageSize };
}

function computeOperatorLevel(xp) {
  if (!Number.isFinite(xp) || xp <= 0) return 1;
  // Smooth quadratic curve: level 1 at 0 XP, level 20 at ~18,050 XP, level 40 at ~76,050 XP, level 60 at ~174,050 XP
  const level = Math.floor(Math.sqrt(xp / 50)) + 1;
  return Math.max(1, Math.min(MAX_OPERATOR_LEVEL, level));
}

function progressionTierForLevel(level) {
  if (level >= 40) return 'End Game';
  if (level >= 20) return 'Mid Game';
  return 'Beginning';
}

function factionTierForReputation(reputation) {
  if (reputation >= 1500) return { tier: 'Command', tier_level: 3, next_tier_reputation: null };
  if (reputation >= 500) return { tier: 'Trusted', tier_level: 2, next_tier_reputation: 1500 };
  return { tier: 'Neutral', tier_level: 1, next_tier_reputation: 500 };
}

const DEFAULT_FACTIONS = Object.freeze([
  {
    faction_id: 'hull_engineering',
    display_name: 'Hull Engineering Directorate',
    sector_map_id: 'ship_maintenance_bay',
    description: 'Maintains structural bulkheads, pressure doors, and industrial tool yards.',
    perks: {
      Neutral: ['Standard Maintenance Bay supply requisitions'],
      Trusted: ['10% discount on Hull Engineering tools', 'Unlocks heavy rivet alloys'],
      Command: ['Priority bulkhead extraction beacons', '15% discount on industrial schematics'],
    },
  },
  {
    faction_id: 'transit_authority',
    display_name: 'Concourse Transit Authority',
    sector_map_id: 'ship_transit_concourse',
    description: 'Operates spine trams, dispatch lockers, and inter-deck commuter rings.',
    perks: {
      Neutral: ['Standard Concourse route manifests'],
      Trusted: ['Faster insurance courier turnaround', 'Unlocks transit passkeys'],
      Command: ['Reduced marketplace transit fee', 'Priority concourse shuttle slots'],
    },
  },
  {
    faction_id: 'reclamation_guild',
    display_name: 'Reclamation & Salvage Guild',
    sector_map_id: 'ship_reclamation_plant',
    description: 'Recovers air filters, alloys, and lithium cells from shipboard reclamation loops.',
    perks: {
      Neutral: ['Access to basic salvage buyback'],
      Trusted: ['+10% salvage sell payout', 'Unlocks industrial filter schematics'],
      Command: ['+20% salvage sell payout', 'Access to rare lithium cell stock'],
    },
  },
  {
    faction_id: 'hydroponics_collective',
    display_name: 'Hydroponics & Bio-Ring Collective',
    sector_map_id: 'ship_hydroponics_ring',
    description: 'Cultivates oxygen crops, nutrient gel, and bio-medical compounds.',
    perks: {
      Neutral: ['Basic hydration & nutrient packs'],
      Trusted: ['Hydro Synth crafting efficiency +10%', 'Unlocks sterile bio-gels'],
      Command: ['Advanced combat stimulator stock', 'Hydro Synth output bonus'],
    },
  },
  {
    faction_id: 'cargo_syndicate',
    display_name: 'Spine Freight & Logistics Syndicate',
    sector_map_id: 'ship_cargo_spine',
    description: 'Controls heavy container rigs, crane bays, and inter-sector haulage.',
    perks: {
      Neutral: ['Standard container manifests'],
      Trusted: ['Unlocks heavy carrier rigs', 'Reduced freight insurance premiums'],
      Command: ['Priority cargo drop beacons', 'Expanded vendor bulk crates'],
    },
  },
  {
    faction_id: 'habitat_council',
    display_name: 'Habitat Terrace Civic Council',
    sector_map_id: 'ship_hab_terrace',
    description: 'Coordinates civilian quarters, civic water loops, and terrace security.',
    perks: {
      Neutral: ['Civic dispatch contracts'],
      Trusted: ['Habitat utility kit access', 'Improved civic bounty payouts'],
      Command: ['Master keycard requisitions', 'Civic diplomatic immunity token'],
    },
  },
  {
    faction_id: 'medbay_corps',
    display_name: 'Shipboard Medical & Quarantine Corps',
    sector_map_id: 'ship_medbay_quarantine',
    description: 'Staffs trauma bays, quarantine locks, and surgical fabrication units.',
    perks: {
      Neutral: ['Basic pressure seal patches & bandages'],
      Trusted: ['Trauma kit & hemostatic foam stock', 'Medbay passive regen +15%'],
      Command: ['Field surgical kits & anti-toxin vials', 'Medbay passive regen +30%'],
    },
  },
  {
    faction_id: 'agronomy_trust',
    display_name: 'Agronomy Vault Seed Trust',
    sector_map_id: 'ship_agronomy_vault',
    description: 'Safeguards cryogenic seed banks and soil-synthesis reserves.',
    perks: {
      Neutral: ['Vault entry requisitions'],
      Trusted: ['Purified polymer & resin stock', 'Bio-filter crafting schematics'],
      Command: ['Rare genetic stock bounties', 'High-grade nutrient synthesis'],
    },
  },
  {
    faction_id: 'reactor_order',
    display_name: 'Annulus Reactor Maintenance Order',
    sector_map_id: 'ship_reactor_annulus',
    description: 'Maintains fusion coils, thermal baffles, and high-voltage coolant lines.',
    perks: {
      Neutral: ['Thermal shielding requisitions'],
      Trusted: ['High-capacity power cells', 'Power Tap station discount'],
      Command: ['Prototype thermal armor plates', 'Reactor-grade capacitor stock'],
    },
  },
  {
    faction_id: 'security_directorate',
    display_name: 'Shipboard Security Directorate',
    sector_map_id: 'ship_security_citadel',
    description: 'Enforces internal ship law, armory custody, and citadel watch patrols.',
    perks: {
      Neutral: ['Standard security fastener ammunition'],
      Trusted: ['Armor-piercing bolts & tactical rigs', 'Armory Lathe schematics'],
      Command: ['Citadel ballistic armor plates', 'Elite security weapon stock'],
    },
  },
  {
    faction_id: 'cryo_wardens',
    display_name: 'Cryo Vault Custodial Wardens',
    sector_map_id: 'ship_cryo_vaults',
    description: 'Monitors generational sleeper banks and deep-cold stasis manifolds.',
    perks: {
      Neutral: ['Cold-suit liner requisitions'],
      Trusted: ['Cryo-grade sealant & telemetry beacons', 'Reduced thermal drain'],
      Command: ['Deep-vault stasis optics', 'Master cryo access credentials'],
    },
  },
  {
    faction_id: 'bridge_command',
    display_name: 'Bridge & Navigation Command',
    sector_map_id: 'ship_command_deck',
    description: 'Oversees generational trajectory, emergency overrides, and command deck protocols.',
    perks: {
      Neutral: ['Command clearance dossiers'],
      Trusted: ['Encrypted command telemetry uplinks', 'Comms Array efficiency bonus'],
      Command: ['Bridge master-key requisitions', 'End-game command bounties'],
    },
  },
]);

const DEFAULT_MAP_ORDER = Object.freeze([
  'ship_maintenance_bay',
  'ship_transit_concourse',
  'ship_reclamation_plant',
  'ship_hydroponics_ring',
  'ship_cargo_spine',
  'ship_hab_terrace',
  'ship_medbay_quarantine',
  'ship_agronomy_vault',
  'ship_reactor_annulus',
  'ship_security_citadel',
  'ship_cryo_vaults',
  'ship_command_deck',
]);

const HIDEOUT_STATIONS = Object.freeze([
  {
    station_id: 'workbench',
    display_name: 'Fabrication Workbench',
    description: 'Assembles structural parts, weapon attachments, and general utility gear.',
    max_level: 5,
    base_upgrade_cost: 2500,
    material_definition_id: 'shipboard.salvage.cable_spool',
    bonus_summary: (lvl) => ({
      crafting_tier_unlocked: lvl,
      craft_credit_discount_pct: lvl * 4,
    }),
  },
  {
    station_id: 'medbay',
    display_name: 'Shipboard Medbay Unit',
    description: 'Accelerates post-raid health recovery and unlocks trauma medical crafting.',
    max_level: 5,
    base_upgrade_cost: 3000,
    material_definition_id: 'shipboard.medical.seal_patch',
    bonus_summary: (lvl) => ({
      hp_regen_per_minute: lvl * 6,
      medical_tier_unlocked: lvl,
    }),
  },
  {
    station_id: 'air_scrubber',
    display_name: 'Closed-Loop Air Scrubber',
    description: 'Purifies quarters air for faster stamina recovery and filter synthesis.',
    max_level: 5,
    base_upgrade_cost: 2200,
    material_definition_id: 'shipboard.salvage.filter_cartridge',
    bonus_summary: (lvl) => ({
      stamina_recovery_bonus_pct: lvl * 5,
      filter_efficiency_pct: lvl * 8,
    }),
  },
  {
    station_id: 'power_tap',
    display_name: 'Auxiliary Power Tap',
    description: 'Stabilizes hideout current draw, reducing operational costs across all stations.',
    max_level: 5,
    base_upgrade_cost: 3500,
    material_definition_id: 'shipboard.salvage.recovered_lithium_cell',
    bonus_summary: (lvl) => ({
      station_efficiency_pct: lvl * 6,
      passive_scrip_rebate_pct: lvl * 3,
    }),
  },
  {
    station_id: 'stash_rack',
    display_name: 'Modular Stash Rack',
    description: 'Expands secure shipboard locker capacity by +10 slots per upgrade tier.',
    max_level: 5,
    base_upgrade_cost: 4000,
    material_definition_id: 'shipboard.salvage.ceramic_rivet_cache',
    bonus_summary: (lvl) => ({
      bonus_stash_slots: lvl * 10,
    }),
  },
  {
    station_id: 'armory_lathe',
    display_name: 'Armory Precision Lathe',
    description: 'Machines captive bolts, reinforced barrels, and security ballistic plates.',
    max_level: 5,
    base_upgrade_cost: 4500,
    material_definition_id: 'shipboard.salvage.ceramic_rivet_cache',
    bonus_summary: (lvl) => ({
      armory_tier_unlocked: lvl,
      ammo_craft_bonus_pct: lvl * 10,
    }),
  },
  {
    station_id: 'hydro_synth',
    display_name: 'Hydroponic Synth Vat',
    description: 'Synthesizes clean water, nutrient gels, and restorative bio-compounds.',
    max_level: 5,
    base_upgrade_cost: 2800,
    material_definition_id: 'shipboard.salvage.filter_cartridge',
    bonus_summary: (lvl) => ({
      hydration_regen_per_minute: lvl * 5,
      synth_tier_unlocked: lvl,
    }),
  },
  {
    station_id: 'comms_array',
    display_name: 'Encrypted Comms Array',
    description: 'Lowers marketplace fees, speeds insurance recovery, and unlocks deeper contracts.',
    max_level: 5,
    base_upgrade_cost: 3200,
    material_definition_id: 'shipboard.salvage.cable_spool',
    bonus_summary: (lvl) => ({
      marketplace_fee_discount_pct: lvl * 8,
      insurance_recovery_speed_pct: lvl * 10,
      bonus_active_quest_slots: lvl,
    }),
  },
]);

const EXTENDED_SHIPBOARD_ITEMS = Object.freeze([
  { definition_id: 'shipboard.weapon.pressure_rivet_carbine', display_name: 'Pressure Rivet Carbine', description: 'Repair-yard fastening tool rebuilt as a short-range security carbine.', category: 'weapon', rarity: 'common', base_price: 4200, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.ammo.captive_bolt_round', display_name: 'Captive Bolt Round', description: 'Tethered steel fastener cartridge for the pressure rivet carbine.', category: 'ammunition', rarity: 'common', base_price: 45, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 60 },
  { definition_id: 'shipboard.equipment.handlamp', display_name: 'Inspection Handlamp', description: 'Sealed wrist-loop lamp for dim maintenance corridors.', category: 'utility', rarity: 'common', base_price: 650, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.medical.seal_patch', display_name: 'Pressure Seal Patch', description: 'Single-use adhesive patch for suit tears and minor bleeding.', category: 'medical', rarity: 'common', base_price: 380, faction_id: 'medbay_corps', required_standing_tier: 'Neutral', max_stack_quantity: 5 },
  { definition_id: 'shipboard.salvage.filter_cartridge', display_name: 'Particulate Filter Cartridge', description: 'Reusable air loop particulate cartridge.', category: 'salvage', rarity: 'common', base_price: 520, faction_id: 'reclamation_guild', required_standing_tier: 'Neutral', max_stack_quantity: 8 },
  { definition_id: 'shipboard.salvage.cable_spool', display_name: 'Insulated Service Cable', description: 'Heat-resistant service cable spool salvaged from ship runs.', category: 'salvage', rarity: 'common', base_price: 410, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 10 },
  { definition_id: 'shipboard.salvage.ceramic_rivet_cache', display_name: 'Ceramic Rivet Cache', description: 'Nonconductive fasteners from sealed maintenance parcels.', category: 'salvage', rarity: 'common', base_price: 290, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 30 },
  { definition_id: 'shipboard.salvage.recovered_lithium_cell', display_name: 'Recovered Lithium Cell', description: 'Tested low-voltage power cell from reclamation service racks.', category: 'salvage', rarity: 'uncommon', base_price: 1150, faction_id: 'reactor_order', required_standing_tier: 'Neutral', max_stack_quantity: 4 },
  { definition_id: 'shipboard.weapon.concourse_scattergun', display_name: 'Concourse Scattergun', description: 'Pump-action corridor breaching shotgun with tungsten flechettes.', category: 'weapon', rarity: 'uncommon', base_price: 7800, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.weapon.arc_nailer_smg', display_name: 'Arc-Nailer Submachine Gun', description: 'High-cadence electromagnetic fastener SMG used by dock security.', category: 'weapon', rarity: 'uncommon', base_price: 8900, faction_id: 'cargo_syndicate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.weapon.annulus_dmr', display_name: 'Annulus Marksman Rifle', description: 'Long-barrel magnetic rail carbine tuned for reactor sightlines.', category: 'weapon', rarity: 'rare', base_price: 16400, faction_id: 'reactor_order', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'shipboard.weapon.citadel_pulse_rifle', display_name: 'Citadel Pulse Rifle', description: 'Heavy security assault rifle issued to Citadel watch commanders.', category: 'weapon', rarity: 'epic', base_price: 24500, faction_id: 'security_directorate', required_standing_tier: 'Command', max_stack_quantity: 1 },
  { definition_id: 'shipboard.armor.maintenance_vest', display_name: 'Maintenance Padded Vest', description: 'Tier-2 composite work vest rated against low-velocity bolts.', category: 'armor', rarity: 'common', base_price: 2400, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.armor.concourse_rig', display_name: 'Concourse Patrol Rig', description: 'Tier-3 modular tactical vest with integrated pouch frame.', category: 'armor', rarity: 'uncommon', base_price: 5600, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.armor.reactor_baffle_plate', display_name: 'Reactor Baffle Plate Carrier', description: 'Tier-4 thermal ceramic plate carrier built for annulus patrols.', category: 'armor', rarity: 'rare', base_price: 12800, faction_id: 'reactor_order', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'shipboard.armor.citadel_aegis_suit', display_name: 'Citadel Aegis Ballistic Suit', description: 'Tier-5 full-hull security armor reserved for Command operatives.', category: 'armor', rarity: 'epic', base_price: 28000, faction_id: 'security_directorate', required_standing_tier: 'Command', max_stack_quantity: 1 },
  { definition_id: 'shipboard.helmet.welder_visor', display_name: 'Reinforced Welder Visor', description: 'Impact-rated hull visor with low-glare optics.', category: 'armor', rarity: 'common', base_price: 1650, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.helmet.citadel_helm', display_name: 'Citadel Tactical Helmet', description: 'Composite security helm with integrated comms transducer.', category: 'armor', rarity: 'rare', base_price: 9200, faction_id: 'security_directorate', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'shipboard.medical.hemostatic_foam', display_name: 'Hemostatic Foam Canister', description: 'Rapid-clotting trauma foam for severe arterial lacerations.', category: 'medical', rarity: 'uncommon', base_price: 1200, faction_id: 'medbay_corps', required_standing_tier: 'Neutral', max_stack_quantity: 4 },
  { definition_id: 'shipboard.medical.trauma_kit', display_name: 'Field Trauma Kit', description: 'Compact surgical pack restoring limb integrity and health.', category: 'medical', rarity: 'rare', base_price: 3400, faction_id: 'medbay_corps', required_standing_tier: 'Trusted', max_stack_quantity: 2 },
  { definition_id: 'shipboard.medical.bio_stim_injector', display_name: 'Bio-Ring Stim Injector', description: 'Temporary stamina and pain-suppression injector synthesized in Hydroponics.', category: 'medical', rarity: 'rare', base_price: 2800, faction_id: 'hydroponics_collective', required_standing_tier: 'Trusted', max_stack_quantity: 3 },
  { definition_id: 'shipboard.consumable.purified_water', display_name: 'Purified Loop Water Flask', description: 'Clean re-mineralized drinking water from reclamation condensers.', category: 'consumable', rarity: 'common', base_price: 240, faction_id: 'hydroponics_collective', required_standing_tier: 'Neutral', max_stack_quantity: 6 },
  { definition_id: 'shipboard.consumable.nutrient_ration', display_name: 'Algae Nutrient Ration', description: 'Dense calorie bar issued across all generation-ship work shifts.', category: 'consumable', rarity: 'common', base_price: 280, faction_id: 'agronomy_trust', required_standing_tier: 'Neutral', max_stack_quantity: 6 },
  { definition_id: 'shipboard.component.titanium_alloy_bar', display_name: 'Titanium Bulkhead Bar', description: 'Machined high-tensile bar for armory and hideout fabrication.', category: 'component', rarity: 'uncommon', base_price: 1850, faction_id: 'cargo_syndicate', required_standing_tier: 'Neutral', max_stack_quantity: 10 },
  { definition_id: 'shipboard.component.optical_relay', display_name: 'Encrypted Optical Relay', description: 'Fiber-optic transceiver used in shipboard comms arrays.', category: 'component', rarity: 'rare', base_price: 3200, faction_id: 'bridge_command', required_standing_tier: 'Neutral', max_stack_quantity: 5 },
  { definition_id: 'shipboard.component.cryo_sealant', display_name: 'Cryo-Grade Polymer Sealant', description: 'Sub-zero gasket compound harvested from Cryo Vault manifolds.', category: 'component', rarity: 'rare', base_price: 3600, faction_id: 'cryo_wardens', required_standing_tier: 'Trusted', max_stack_quantity: 6 },
  { definition_id: 'shipboard.component.fusion_capacitor', display_name: 'Annulus Fusion Capacitor', description: 'High-discharge capacitor core for high-tier schematics.', category: 'component', rarity: 'epic', base_price: 6800, faction_id: 'reactor_order', required_standing_tier: 'Trusted', max_stack_quantity: 3 },
  { definition_id: 'shipboard.utility.breach_torch', display_name: 'Thermal Breach Torch', description: 'Portable cutting torch for locked bulkheads and salvage grates.', category: 'utility', rarity: 'uncommon', base_price: 2100, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.utility.beacon_transponder', display_name: 'Extraction Beacon Transponder', description: 'Encrypted hand-held beacon confirming shipboard extraction corridors.', category: 'utility', rarity: 'rare', base_price: 4400, faction_id: 'bridge_command', required_standing_tier: 'Neutral', max_stack_quantity: 2 },
  { definition_id: 'shipboard.ammo.flechette_shell', display_name: 'Tungsten Flechette Shell', description: 'High-penetration corridor shotgun cartridge.', category: 'ammunition', rarity: 'uncommon', base_price: 85, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 40 },
  { definition_id: 'shipboard.ammo.ap_rail_slug', display_name: 'Armor-Piercing Rail Slug', description: 'Precision hardened bolt for Annulus Marksman rifles.', category: 'ammunition', rarity: 'rare', base_price: 190, faction_id: 'reactor_order', required_standing_tier: 'Trusted', max_stack_quantity: 40 },
  { definition_id: 'shipboard.mission.maintenance_manifest', display_name: 'Maintenance Work Manifest', description: 'Pressure-control work order left at the bay parcel station.', category: 'mission_record', rarity: 'common', base_price: 900, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.mission.transit_manifest', display_name: 'Transit Route Manifest', description: 'Signed route sheet recovered from the concourse dispatch locker.', category: 'mission_record', rarity: 'common', base_price: 1100, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'shipboard.mission.reclamation_record', display_name: 'Reclamation Batch Record', description: 'Batch ledger identifying usable parts in the reclamation plant.', category: 'mission_record', rarity: 'common', base_price: 1250, faction_id: 'reclamation_guild', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
]);

function normalizeStationId(raw) {
  if (typeof raw !== 'string') return '';
  return raw.trim().replace(/^station\./, '');
}

function normalizePhaseTier(raw, fallback = 'Beginning') {
  const value = String(raw ?? '').trim().toLowerCase().replaceAll('_', ' ');
  if (value === 'end game' || value === 'endgame') return 'End Game';
  if (value === 'mid game' || value === 'midgame') return 'Mid Game';
  if (value === 'beginning' || value === 'early game') return 'Beginning';
  return fallback;
}

function normalizeExternalItem(raw, index, factionsList = DEFAULT_FACTIONS) {
  const defId = raw.definition_id ?? raw.item_id ?? raw.id ?? `shipboard.item.db_${index + 1}`;
  if (!validId(defId)) return null;
  const basePrice = Number(raw.base_value_credits ?? raw.base_price ?? raw.price ?? raw.value ?? raw.credits ?? 500);
  const price = Number.isFinite(basePrice) && basePrice > 0 ? Math.round(basePrice) : 500;
  const sellPrice = Number(raw.sell_price ?? Math.max(10, Math.round(price * 0.55)));
  const maxStack = Number(raw.max_stack_quantity ?? raw.max_stack ?? 10);
  const tagFaction = Array.isArray(raw.loot_tags)
    ? raw.loot_tags.find((t) => typeof t === 'string' && t.startsWith('faction.'))
    : null;
  const factionId = validId(raw.faction_id ?? '')
    ? raw.faction_id
    : (tagFaction && factionsList.some((f) => f.faction_id === tagFaction))
      ? tagFaction
      : factionsList[index % factionsList.length].faction_id;
  const tierNum = Number(raw.tier ?? 1);
  const requiredStanding = ['Neutral', 'Trusted', 'Command'].includes(raw.required_standing_tier)
    ? raw.required_standing_tier
    : tierNum >= 5 ? 'Command' : tierNum >= 3 ? 'Trusted' : 'Neutral';
  return Object.freeze({
    definition_id: defId,
    display_name: String(raw.display_name ?? raw.name ?? defId),
    description: String(raw.description ?? 'Shipboard requisition item.'),
    category: String(raw.category ?? 'salvage').toLowerCase(),
    rarity: String(raw.rarity ?? 'common').toLowerCase(),
    base_price: price,
    sell_price: Number.isFinite(sellPrice) && sellPrice > 0 ? Math.round(sellPrice) : Math.max(10, Math.round(price * 0.55)),
    faction_id: factionId,
    required_standing_tier: requiredStanding,
    max_stack_quantity: Number.isSafeInteger(maxStack) && maxStack > 0 ? maxStack : 10,
  });
}

const HELIOS_ARC_FEATURED_IDS = Object.freeze([
  // 9 Helios Arc Weapons
  'helios.weapon.ar7c',
  'helios.weapon.br47',
  'helios.weapon.kx9',
  'helios.weapon.mcs12',
  'helios.weapon.dm1_762',
  'helios.weapon.lr9s',
  'helios.weapon.hmg556',
  'helios.weapon.cp9',
  'helios.weapon.cp45',
  // 7 Calibers of Helios Arc Ammunition
  'helios.ammo.556x45_fmj',
  'helios.ammo.762x39_fmj',
  'helios.ammo.762x51_fmj',
  'helios.ammo.9x19_fmj',
  'helios.ammo.45acp_fmj',
  'helios.ammo.338lm_match',
  'helios.ammo.12ga_buck',
  // 3 Helios Arc Armor Rigs
  'helios.armor.light_rig',
  'helios.armor.medium_carrier',
  'helios.armor.heavy_carrier',
  // 3 Helios Arc Helmets
  'helios.helmet.base_bump',
  'helios.helmet.tactical_ballistic',
  'helios.helmet.heavy_enforcer',
  // 4 Helios Arc Headsets
  'helios.headset.ear_plugs',
  'helios.headset.passive_earmuff',
  'helios.headset.electronic_earmuff',
  'helios.headset.comms_headset',
]);

const HELIOS_ARC_FALLBACK_ITEMS = Object.freeze([
  { definition_id: 'helios.weapon.ar7c', display_name: 'AR-7C Assault Rifle', description: 'Helios Arc flagship 5.56x45mm modular tactical carbine.', category: 'weapon', rarity: 'rare', base_price: 14500, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.br47', display_name: 'BR-47 Battle Rifle', description: 'Ruggedized 7.62x39mm tactical battle rifle.', category: 'weapon', rarity: 'rare', base_price: 13200, faction_id: 'reclamation_guild', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.kx9', display_name: 'KX-9 Submachine Gun', description: 'Compact 9x19mm shipboard CQB submachine gun.', category: 'weapon', rarity: 'uncommon', base_price: 8600, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.mcs12', display_name: 'MCS-12 Combat Shotgun', description: 'Hardened 12 Gauge tactical breacher shotgun.', category: 'weapon', rarity: 'uncommon', base_price: 7900, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.dm1_762', display_name: 'DM1-762 Designated Marksman Rifle', description: 'Semi-automatic 7.62x51mm precision marksman platform.', category: 'weapon', rarity: 'epic', base_price: 24800, faction_id: 'bridge_command', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.lr9s', display_name: 'LR-9S Precision Rifle', description: 'Long-range .338 Lapua Magnum bolt-action chassis sniper rifle.', category: 'weapon', rarity: 'legendary', base_price: 48500, faction_id: 'bridge_command', required_standing_tier: 'Command', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.hmg556', display_name: 'HMG-556 Light Machine Gun', description: 'Belt-fed 5.56x45mm squad automatic weapon.', category: 'weapon', rarity: 'epic', base_price: 31200, faction_id: 'security_directorate', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.cp9', display_name: 'CP-9 Service Pistol', description: 'Standard-issue 9x19mm striker-fired Helios Arc sidearm.', category: 'weapon', rarity: 'common', base_price: 3200, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.weapon.cp45', display_name: 'CP-45 Tactical Pistol', description: 'Heavy-frame .45 ACP tactical sidearm.', category: 'weapon', rarity: 'uncommon', base_price: 4800, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.ammo.556x45_fmj', display_name: '5.56x45mm FMJ / AP / HP', description: 'Standard Helios Arc intermediate rifle cartridge in 5.56x45mm.', category: 'ammunition', rarity: 'common', base_price: 42, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 60 },
  { definition_id: 'helios.ammo.762x39_fmj', display_name: '7.62x39mm FMJ / HP', description: 'Heavy-hitting Helios Arc intermediate rifle cartridge in 7.62x39mm.', category: 'ammunition', rarity: 'common', base_price: 48, faction_id: 'reclamation_guild', required_standing_tier: 'Neutral', max_stack_quantity: 60 },
  { definition_id: 'helios.ammo.762x51_fmj', display_name: '7.62x51mm FMJ / AP', description: 'Full-power Helios Arc marksman cartridge in 7.62x51mm NATO.', category: 'ammunition', rarity: 'uncommon', base_price: 76, faction_id: 'bridge_command', required_standing_tier: 'Neutral', max_stack_quantity: 40 },
  { definition_id: 'helios.ammo.9x19_fmj', display_name: '9x19mm FMJ / HP', description: 'Compact Helios Arc pistol and SMG cartridge in 9x19mm Parabellum.', category: 'ammunition', rarity: 'common', base_price: 26, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 80 },
  { definition_id: 'helios.ammo.45acp_fmj', display_name: '.45 ACP FMJ / HP', description: 'High-stopping-power subsonic sidearm cartridge in .45 ACP.', category: 'ammunition', rarity: 'common', base_price: 34, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 60 },
  { definition_id: 'helios.ammo.338lm_match', display_name: '.338 LM Match', description: 'Long-range armor-defeating match cartridge in .338 Lapua Magnum.', category: 'ammunition', rarity: 'epic', base_price: 165, faction_id: 'bridge_command', required_standing_tier: 'Trusted', max_stack_quantity: 20 },
  { definition_id: 'helios.ammo.12ga_buck', display_name: '12 Gauge Buck / Slug', description: 'Close-quarters 12 Gauge tactical buckshot and breacher slug shells.', category: 'ammunition', rarity: 'common', base_price: 38, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 40 },
  { definition_id: 'helios.armor.light_rig', display_name: 'Helios Light Chest Rig', description: 'Low-profile modular chest rig built for high mobility.', category: 'armor', rarity: 'common', base_price: 5400, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.armor.medium_carrier', display_name: 'Helios Medium Plate Carrier', description: 'Balanced modular plate carrier housing Class-4 silicon-carbide torso plates.', category: 'armor', rarity: 'rare', base_price: 16800, faction_id: 'security_directorate', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'helios.armor.heavy_carrier', display_name: 'Helios Heavy Reinforced Carrier', description: 'Full-coverage reinforced assault carrier with Class-6 composite armor plates.', category: 'armor', rarity: 'legendary', base_price: 44000, faction_id: 'bridge_command', required_standing_tier: 'Command', max_stack_quantity: 1 },
  { definition_id: 'helios.helmet.base_bump', display_name: 'Helios Base Bump Helmet', description: 'Lightweight modular bump helmet with NVG shroud and side rails.', category: 'armor', rarity: 'common', base_price: 3600, faction_id: 'transit_authority', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.helmet.tactical_ballistic', display_name: 'Helios Tactical Ballistic Helmet', description: 'High-cut Class-4 ballistic helmet with ARC accessory rails.', category: 'armor', rarity: 'rare', base_price: 11200, faction_id: 'security_directorate', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
  { definition_id: 'helios.helmet.heavy_enforcer', display_name: 'Helios Heavy Enhanced Helmet', description: 'Full-enclosure Class-6 assault helmet with armored mandible visor.', category: 'armor', rarity: 'legendary', base_price: 29500, faction_id: 'bridge_command', required_standing_tier: 'Command', max_stack_quantity: 1 },
  { definition_id: 'helios.headset.ear_plugs', display_name: 'Passive Foam Ear Plugs', description: 'Low-profile tethered acoustic ear plugs for gunfire impulse protection.', category: 'armor', rarity: 'common', base_price: 450, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.headset.passive_earmuff', display_name: 'Passive Range Earmuff', description: 'Industrial over-ear passive acoustic earmuffs.', category: 'armor', rarity: 'common', base_price: 1450, faction_id: 'hull_engineering', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.headset.electronic_earmuff', display_name: 'Electronic Active Earmuff', description: 'Active noise-cancelling tactical earmuffs.', category: 'armor', rarity: 'uncommon', base_price: 4200, faction_id: 'security_directorate', required_standing_tier: 'Neutral', max_stack_quantity: 1 },
  { definition_id: 'helios.headset.comms_headset', display_name: 'Active Tactical Comms Headset', description: 'Mil-spec active situational headset with encrypted squad radio relay.', category: 'armor', rarity: 'rare', base_price: 8900, faction_id: 'bridge_command', required_standing_tier: 'Trusted', max_stack_quantity: 1 },
]);

function buildItemsCatalog(gameplayCatalog, databaseDir, factionsCatalog) {
  const byId = new Map();
  const factionsList = factionsCatalog?.list?.length ? factionsCatalog.list : DEFAULT_FACTIONS;
  // 1. Seed from gameplayCatalog first so core shipboard items are always present
  if (gameplayCatalog?.document?.items) {
    for (let i = 0; i < gameplayCatalog.document.items.length; i += 1) {
      const item = gameplayCatalog.document.items[i];
      const extMatch = EXTENDED_SHIPBOARD_ITEMS.find((e) => e.definition_id === item.definition_id)
        ?? HELIOS_ARC_FALLBACK_ITEMS.find((e) => e.definition_id === item.definition_id);
      const normalized = normalizeExternalItem({ ...extMatch, ...item }, i, factionsList);
      if (normalized) byId.set(normalized.definition_id, normalized);
    }
  }
  // 2. Load from content/game/database/items.json if present (5,240+ items!)
  const externalDoc = readOptionalJson(new URL('items.json', databaseDir));
  const externalItems = Array.isArray(externalDoc)
    ? externalDoc
    : Array.isArray(externalDoc?.items) ? externalDoc.items : [];
  for (let i = 0; i < externalItems.length; i += 1) {
    const normalized = normalizeExternalItem(externalItems[i], i, factionsList);
    if (normalized) byId.set(normalized.definition_id, normalized);
  }
  // 3. Ensure all 26 Helios Arc featured weapons, ammo, armor, helmets, and headsets are present
  for (let i = 0; i < HELIOS_ARC_FALLBACK_ITEMS.length; i += 1) {
    const entry = HELIOS_ARC_FALLBACK_ITEMS[i];
    if (!byId.has(entry.definition_id)) {
      const normalized = normalizeExternalItem(entry, i, factionsList);
      if (normalized) byId.set(normalized.definition_id, normalized);
    }
  }
  // 4. Ensure extended shipboard vendor items are present as fallback/enrichment
  for (let i = 0; i < EXTENDED_SHIPBOARD_ITEMS.length; i += 1) {
    const entry = EXTENDED_SHIPBOARD_ITEMS[i];
    if (!byId.has(entry.definition_id)) {
      const normalized = normalizeExternalItem(entry, i, factionsList);
      if (normalized) byId.set(normalized.definition_id, normalized);
    }
  }
  // 5. Order catalog with Helios Arc featured equipment first so Traders & Marketplace lead with Helios Arc gear
  const featuredSet = new Set(HELIOS_ARC_FEATURED_IDS);
  const featuredItems = HELIOS_ARC_FEATURED_IDS.map((id) => byId.get(id)).filter(Boolean);
  const remainingItems = [...byId.values()].filter((item) => !featuredSet.has(item.definition_id));
  return {
    byId,
    list: [...featuredItems, ...remainingItems],
    source: externalItems.length > 0 ? 'database' : 'shipboard_catalog',
  };
}

function buildFactionsCatalog(databaseDir) {
  const externalDoc = readOptionalJson(new URL('factions.json', databaseDir));
  const externalList = Array.isArray(externalDoc)
    ? externalDoc
    : Array.isArray(externalDoc?.factions) ? externalDoc.factions : [];
  if (externalList.length >= 12) {
    const normalized = externalList.slice(0, 12).map((entry, idx) => {
      const fallback = DEFAULT_FACTIONS[idx % DEFAULT_FACTIONS.length];
      const sectorMapId = entry.home_sector_id ?? entry.sector_map_id ?? entry.map_id ?? fallback.sector_map_id;
      const perks = isRecord(entry.perks)
        ? entry.perks
        : {
          Neutral: [`Standard ${entry.display_name ?? fallback.display_name} requisitions`],
          Trusted: [`5% trader & insurance discount from ${entry.trader_name ?? 'Quartermaster'}`, 'Unlocks Tier-3 equipment stock'],
          Command: [`12–20% high-clearance discount`, 'Unlocks Tier-5+ Command schematics & gear'],
        };
      return Object.freeze({
        faction_id: validId(entry.faction_id ?? entry.id ?? '') ? (entry.faction_id ?? entry.id) : fallback.faction_id,
        display_name: String(entry.display_name ?? entry.name ?? fallback.display_name),
        short_code: String(entry.short_code ?? ''),
        trader_name: String(entry.trader_name ?? entry.display_name ?? fallback.display_name),
        sector_map_id: validId(sectorMapId) ? sectorMapId : fallback.sector_map_id,
        description: String(entry.ethos ?? entry.description ?? fallback.description),
        perks,
      });
    });
    return {
      byId: new Map(normalized.map((f) => [f.faction_id, f])),
      list: normalized,
    };
  }
  return {
    byId: new Map(DEFAULT_FACTIONS.map((f) => [f.faction_id, f])),
    list: [...DEFAULT_FACTIONS],
  };
}

function buildCraftingCatalog(itemsCatalog, databaseDir) {
  const externalDoc = readOptionalJson(new URL('crafting-recipes.json', databaseDir));
  const externalList = Array.isArray(externalDoc)
    ? externalDoc
    : Array.isArray(externalDoc?.recipes) ? externalDoc.recipes : [];
  const stationIds = HIDEOUT_STATIONS.map((s) => s.station_id);
  const recipes = [];

  if (externalList.length > 0) {
    for (let i = 0; i < externalList.length; i += 1) {
      const r = externalList[i];
      const recipeId = validId(r.recipe_id ?? r.id ?? '') ? (r.recipe_id ?? r.id) : `craft.recipe.${i + 1}`;
      const normStation = normalizeStationId(r.station_id);
      const stationId = stationIds.includes(normStation) ? normStation : stationIds[i % stationIds.length];
      const reqLevel = Number.isSafeInteger(r.required_station_level) ? Math.max(0, Math.min(5, r.required_station_level)) : 0;
      const creditCost = Number.isSafeInteger(r.credit_cost) && r.credit_cost >= 0
        ? r.credit_cost
        : Math.max(50, (Number.isSafeInteger(r.tier) ? r.tier : 1) * 100);
      const firstOutput = Array.isArray(r.outputs) && r.outputs.length > 0 ? r.outputs[0] : null;
      const outputDef = validId(firstOutput?.definition_id ?? r.output_definition_id ?? r.output?.definition_id ?? '')
        ? (firstOutput?.definition_id ?? r.output_definition_id ?? r.output.definition_id)
        : itemsCatalog.list[i % itemsCatalog.list.length].definition_id;
      const rawOutputQty = firstOutput?.quantity ?? r.output_quantity ?? r.output?.quantity ?? 1;
      const outputQty = Number.isSafeInteger(rawOutputQty) && rawOutputQty > 0 ? rawOutputQty : 1;
      const ingredients = Array.isArray(r.ingredients ?? r.inputs)
        ? (r.ingredients ?? r.inputs).map((ing) => ({
          definition_id: ing.definition_id ?? ing.item_id,
          quantity: Math.max(1, Number(ing.quantity ?? 1)),
        })).filter((ing) => validId(ing.definition_id))
        : [];
      recipes.push(Object.freeze({
        recipe_id: recipeId,
        display_name: String(r.display_name ?? r.name ?? `Fabricate ${outputDef}`),
        station_id: stationId,
        required_station_level: reqLevel,
        credit_cost: creditCost,
        duration_seconds: Number.isFinite(r.craft_time_seconds ?? r.duration_seconds)
          ? (r.craft_time_seconds ?? r.duration_seconds)
          : 30,
        ingredients: Object.freeze(ingredients),
        output_definition_id: outputDef,
        output_quantity: outputQty,
        xp_reward: Number.isSafeInteger(r.xp_reward) ? r.xp_reward : 45,
      }));
    }
  }

  // Ensure at least 1,040 shipboard recipes across all 8 hideout stations
  const baseMaterials = [
    'shipboard.salvage.cable_spool',
    'shipboard.salvage.filter_cartridge',
    'shipboard.salvage.ceramic_rivet_cache',
    'shipboard.salvage.recovered_lithium_cell',
    'shipboard.component.titanium_alloy_bar',
    'shipboard.component.optical_relay',
  ];
  const craftOutputs = itemsCatalog.list.filter((it) => it.category !== 'mission_record');
  const variantPrefixes = [
    'Field', 'Reinforced', 'Calibrated', 'Precision', 'Shipboard', 'Bulkhead',
    'Sealed', 'Tactical', 'Hardened', 'Modular', 'Emergency', 'Survey',
    'Citadel', 'Annulus', 'Cryo-Rated', 'Concourse', 'Reclaimed', 'Heavy',
    'Compact', 'Overclocked', 'Filtered', 'Sterile', 'Shielded', 'Custom',
    'Prototype', 'Masterwork',
  ];
  let idx = recipes.length;
  while (recipes.length < 1040) {
    const station = HIDEOUT_STATIONS[idx % HIDEOUT_STATIONS.length];
    const outputItem = craftOutputs[idx % craftOutputs.length];
    const matA = baseMaterials[idx % baseMaterials.length];
    const matB = baseMaterials[(idx + 2) % baseMaterials.length];
    const tier = Math.floor(idx / 208); // 0..4 (<=5)
    const reqLevel = idx < 16 ? 0 : Math.min(5, tier);
    const prefix = variantPrefixes[Math.floor(idx / HIDEOUT_STATIONS.length) % variantPrefixes.length];
    const recipeId = `shipboard.craft.${station.station_id}.${String(idx + 1).padStart(4, '0')}`;
    const ingredients = idx < 8
      ? [{ definition_id: matA, quantity: 1 }]
      : [
        { definition_id: matA, quantity: 1 + (tier % 3) },
        ...(matB !== matA ? [{ definition_id: matB, quantity: 1 }] : []),
      ];
    recipes.push(Object.freeze({
      recipe_id: recipeId,
      display_name: `${prefix} ${outputItem.display_name} Batch #${idx + 1}`,
      station_id: station.station_id,
      required_station_level: reqLevel,
      credit_cost: 100 + reqLevel * 125 + (idx % 5) * 25,
      duration_seconds: 15 + reqLevel * 20,
      ingredients: Object.freeze(ingredients),
      output_definition_id: outputItem.definition_id,
      output_quantity: outputItem.category === 'ammunition' ? 12 : 1,
      xp_reward: 35 + reqLevel * 25,
    }));
    idx += 1;
  }
  return {
    byId: new Map(recipes.map((r) => [r.recipe_id, r])),
    list: recipes,
  };
}

function buildQuestsCatalog(factionsCatalog, itemsCatalog, databaseDir) {
  const externalDoc = readOptionalJson(new URL('quests.json', databaseDir))
    ?? readOptionalJson(new URL('quest-chains.json', databaseDir));
  const externalQuests = Array.isArray(externalDoc)
    ? externalDoc
    : Array.isArray(externalDoc?.quests) ? externalDoc.quests : [];

  const quests = [];
  const chainIds = new Set();

  const externalChains = Array.isArray(externalDoc?.quest_chains) ? externalDoc.quest_chains : [];
  const chainTitleById = new Map(externalChains.map((c) => [c.chain_id, c.title]));

  if (externalQuests.length >= 500) {
    for (let i = 0; i < externalQuests.length; i += 1) {
      const q = externalQuests[i];
      const questId = validId(q.quest_id ?? q.id ?? '') ? (q.quest_id ?? q.id) : `shipboard.quest.${i + 1}`;
      const chainId = validId(q.chain_id ?? '') ? q.chain_id : `chain.${Math.floor(i / 5) + 1}`;
      chainIds.add(chainId);
      const faction = factionsCatalog.byId.get(q.faction_id) ?? factionsCatalog.list[i % factionsCatalog.list.length];
      const tier = normalizePhaseTier(
        q.tier ?? q.progression_phase,
        i < 180 ? 'Beginning' : i < 360 ? 'Mid Game' : 'End Game',
      );
      const firstObj = Array.isArray(q.objectives) && q.objectives.length > 0 ? q.objectives[0] : null;
      const reqCount = Number.isSafeInteger(q.required_count) && q.required_count > 0
        ? q.required_count
        : (Number.isSafeInteger(firstObj?.count) && firstObj.count > 0 ? firstObj.count : 1);
      const rawRewardItems = q.rewards?.item_rewards ?? q.rewards?.items ?? q.reward_items;
      const rewardItems = Array.isArray(rawRewardItems) && rawRewardItems.length > 0
        ? rawRewardItems
          .filter((it) => validId(it?.definition_id ?? ''))
          .map((it) => ({
            definition_id: it.definition_id,
            quantity: Number.isSafeInteger(it.quantity) && it.quantity > 0 ? it.quantity : 1,
          }))
        : [{ definition_id: 'shipboard.medical.seal_patch', quantity: 1 }];
      const rewardStanding = q.rewards?.faction_standing_delta ?? q.rewards?.standing ?? q.reward_standing ?? 120;
      const prereq = validId(q.prerequisite_quest_id ?? '')
        ? q.prerequisite_quest_id
        : (Array.isArray(q.prerequisite_quest_ids) && validId(q.prerequisite_quest_ids[0] ?? '')
          ? q.prerequisite_quest_ids[0]
          : null);
      quests.push(Object.freeze({
        quest_id: questId,
        chain_id: chainId,
        chain_title: String(q.chain_title ?? chainTitleById.get(chainId) ?? `Operations Chain ${chainId}`),
        chain_step: Number.isSafeInteger(q.chain_step ?? q.chain_order) ? (q.chain_step ?? q.chain_order) : (i % 5) + 1,
        title: String(q.title ?? `Shipboard Contract ${i + 1}`),
        description: String(q.description ?? 'Complete the assigned shipboard sector objective and report back.'),
        tier,
        faction_id: faction.faction_id,
        map_id: validId(q.map_id ?? '') ? q.map_id : faction.sector_map_id,
        objective_kind: String(q.objective_kind ?? firstObj?.type ?? 'extract_sector'),
        required_count: reqCount,
        prerequisite_quest_id: prereq,
        rewards: Object.freeze({
          xp: Number.isSafeInteger(q.rewards?.xp ?? q.reward_xp) ? (q.rewards?.xp ?? q.reward_xp) : 350,
          credits: Number.isSafeInteger(q.rewards?.credits ?? q.reward_credits) ? (q.rewards?.credits ?? q.reward_credits) : 1500,
          standing: Number.isSafeInteger(rewardStanding) ? rewardStanding : 120,
          items: Object.freeze(rewardItems),
        }),
      }));
    }
    return {
      byId: new Map(quests.map((q) => [q.quest_id, q])),
      list: quests,
      totalChains: chainIds.size,
    };
  }

  // Deterministic 108 quest chains x 5 steps = 540 quests across all 12 factions & 12 maps (3 tiers)
  const tiers = [
    { name: 'Beginning', chainsPerFaction: 3, xpBase: 300, creditBase: 1200, standingBase: 90 },
    { name: 'Mid Game', chainsPerFaction: 3, xpBase: 750, creditBase: 3200, standingBase: 160 },
    { name: 'End Game', chainsPerFaction: 3, xpBase: 1500, creditBase: 6800, standingBase: 260 },
  ];
  const chainThemes = [
    'Bulkhead Recovery', 'Supply Corridor Audit', 'Watch Patrol Clearance',
    'Signal Relay Calibration', 'Air Loop Restoration', 'Manifest Retrieval',
    'Quarantine Sweep', 'Reactor Stabilization', 'Command Dossier Op',
  ];
  const stepTemplates = [
    { suffix: 'Recon', verb: 'Survey', objective_kind: 'extract_sector', count: 1 },
    { suffix: 'Salvage', verb: 'Recover parts in', objective_kind: 'deliver_salvage', count: 2 },
    { suffix: 'Clearance', verb: 'Eliminate hostiles in', objective_kind: 'eliminate_hostiles', count: 3 },
    { suffix: 'Calibration', verb: 'Secure instrumentation in', objective_kind: 'secure_cache', count: 2 },
    { suffix: 'Extraction', verb: 'Extract critical asset from', objective_kind: 'extract_sector', count: 1 },
  ];
  const rewardPool = itemsCatalog.list.filter((it) => it.category !== 'mission_record');

  let chainIndex = 0;
  for (const faction of factionsCatalog.list) {
    for (const tierSpec of tiers) {
      for (let c = 0; c < tierSpec.chainsPerFaction; c += 1) {
        chainIndex += 1;
        const theme = chainThemes[(chainIndex - 1) % chainThemes.length];
        const chainId = `shipboard.chain.${faction.faction_id}.${String(chainIndex).padStart(3, '0')}`;
        const chainTitle = `${faction.display_name}: ${theme}`;
        chainIds.add(chainId);
        let prevQuestId = null;
        for (let s = 0; s < stepTemplates.length; s += 1) {
          const step = stepTemplates[s];
          const questId = `${chainId}.step_${s + 1}`;
          const mapId = s === 0
            ? faction.sector_map_id
            : DEFAULT_MAP_ORDER[(DEFAULT_MAP_ORDER.indexOf(faction.sector_map_id) + s) % DEFAULT_MAP_ORDER.length];
          const rewardItem = rewardPool[(chainIndex + s) % rewardPool.length];
          quests.push(Object.freeze({
            quest_id: questId,
            chain_id: chainId,
            chain_title: chainTitle,
            chain_step: s + 1,
            title: `${theme} ${s + 1}: ${step.suffix}`,
            description: `${step.verb} ${mapId.replace(/^ship_/, '').replaceAll('_', ' ')} for ${faction.display_name}.`,
            tier: tierSpec.name,
            faction_id: faction.faction_id,
            map_id: mapId,
            objective_kind: step.objective_kind,
            required_count: step.count,
            prerequisite_quest_id: prevQuestId,
            rewards: Object.freeze({
              xp: tierSpec.xpBase + s * 120,
              credits: tierSpec.creditBase + s * 450,
              standing: tierSpec.standingBase + s * 25,
              items: Object.freeze([{
                definition_id: rewardItem.definition_id,
                quantity: rewardItem.category === 'ammunition' ? 10 : 1,
              }]),
            }),
          }));
          prevQuestId = questId;
        }
      }
    }
  }

  return {
    byId: new Map(quests.map((q) => [q.quest_id, q])),
    list: quests,
    totalChains: chainIds.size,
  };
}

function buildBossesCatalog(gameplayCatalog, databaseDir) {
  const externalDoc = readOptionalJson(new URL('bosses.json', databaseDir));
  const rosterDoc = readOptionalJson(DEFAULT_BOSSES_FILE);
  const rawBosses = Array.isArray(externalDoc)
    ? externalDoc
    : Array.isArray(externalDoc?.bosses)
      ? externalDoc.bosses
      : Array.isArray(rosterDoc?.bosses) ? rosterDoc.bosses : [];
  const abilityProfiles = new Map(
    (rosterDoc?.ability_profiles ?? []).map((profile) => [profile.ability_id, profile]),
  );

  // Build map assignment list matching each map's boss_count (sums to 20)
  const mapAssignments = [];
  const maps = gameplayCatalog?.raidMaps?.length
    ? gameplayCatalog.raidMaps
    : DEFAULT_MAP_ORDER.map((map_id) => ({ map_id, boss_count: 2 }));
  for (const map of maps) {
    const count = Math.max(1, map.boss_count ?? 1);
    for (let i = 0; i < count; i += 1) mapAssignments.push(map.map_id);
  }

  const bosses = rawBosses.map((boss, idx) => {
    const bossId = boss.boss_id ?? boss.id ?? `shipboard.boss.${idx + 1}`;
    const derivedName = bossId
      .replace(/^shipboard\.boss\./, '')
      .split('_')
      .map((part) => part.charAt(0).toUpperCase() + part.slice(1))
      .join(' ');
    const assignedMapId = validId(boss.map_id ?? '')
      ? boss.map_id
      : mapAssignments[idx % mapAssignments.length] ?? DEFAULT_MAP_ORDER[idx % DEFAULT_MAP_ORDER.length];
    return Object.freeze({
      boss_id: bossId,
      display_name: String(boss.display_name ?? boss.name ?? derivedName),
      map_id: assignedMapId,
      revision: Number.isSafeInteger(boss.revision) ? boss.revision : 1,
      role: String(boss.role ?? 'Sector boss encounter.'),
      phases: Array.isArray(boss.phases) ? boss.phases : [],
      ability_profile_count: Array.isArray(boss.phases)
        ? new Set(boss.phases.flatMap((p) => p.ability_profile_ids ?? [])).size
        : 0,
    });
  });

  return {
    list: bosses,
    abilityProfiles: [...abilityProfiles.values()],
  };
}

function buildEventsCatalog(databaseDir) {
  const baseDoc = readOptionalJson(DEFAULT_EVENTS_FILE);
  const extDoc = readOptionalJson(new URL('events.json', databaseDir));
  const baseEvents = Array.isArray(baseDoc?.events) ? baseDoc.events : [];
  const extEvents = Array.isArray(extDoc)
    ? extDoc
    : Array.isArray(extDoc?.events) ? extDoc.events : [];

  const byId = new Map();
  for (const ev of [...baseEvents, ...extEvents]) {
    if (!isRecord(ev) || !validId(ev.event_id ?? '')) continue;
    byId.set(ev.event_id, Object.freeze({
      event_id: ev.event_id,
      map_id: validId(ev.map_id ?? '') ? ev.map_id : DEFAULT_MAP_ORDER[0],
      title: String(ev.title ?? ev.event_id),
      notice: String(ev.notice ?? 'A dynamic shipboard event is active.'),
      category: String(ev.category ?? 'scheduled_check'),
      start_min_ms: Number.isSafeInteger(ev.start_min_ms) ? ev.start_min_ms : 120000,
      start_max_ms: Number.isSafeInteger(ev.start_max_ms) ? ev.start_max_ms : 240000,
      warning_ms: Number.isSafeInteger(ev.warning_ms) ? ev.warning_ms : 30000,
      duration_ms: Number.isSafeInteger(ev.duration_ms) ? ev.duration_ms : 60000,
    }));
  }

  // Ensure 54 rich shipboard dynamic events across all 12 maps (50+ requirement)
  const dynamicTemplates = [
    { slug: 'coolant_surge', title: 'Coolant Pressure Surge', category: 'environmental', notice: 'Coolant lines venting across lower corridors — expect low visibility.', duration_ms: 55000 },
    { slug: 'power_brownout', title: 'Sub-Deck Power Brownout', category: 'lighting', notice: 'Auxiliary lighting offline; emergency red lamps engaged.', duration_ms: 70000 },
    { slug: 'patrol_reinforcement', title: 'Security Sweep Reinforcement', category: 'combat', notice: 'Additional security watch unit entering via bulkhead lock.', duration_ms: 90000 },
    { slug: 'supply_drop_unlock', title: 'Unsealed Freight Locker', category: 'loot', notice: 'Automated cargo manifest unlocked an auxiliary salvage locker.', duration_ms: 85000 },
    { slug: 'bulkhead_lockdown', title: 'Bulkhead Pressure Seal Test', category: 'navigation', notice: 'Secondary bulkhead doors cycling through timed seal checks.', duration_ms: 50000 },
  ];
  for (let m = 0; m < DEFAULT_MAP_ORDER.length; m += 1) {
    const mapId = DEFAULT_MAP_ORDER[m];
    for (let t = 0; t < dynamicTemplates.length; t += 1) {
      if (byId.size >= 54) break;
      const tpl = dynamicTemplates[t];
      const eventId = `shipboard.event.${mapId}.${tpl.slug}`;
      if (byId.has(eventId)) continue;
      byId.set(eventId, Object.freeze({
        event_id: eventId,
        map_id: mapId,
        title: tpl.title,
        notice: tpl.notice,
        category: tpl.category,
        start_min_ms: 90000 + t * 45000,
        start_max_ms: 150000 + t * 60000,
        warning_ms: 25000,
        duration_ms: tpl.duration_ms,
      }));
    }
  }
  return [...byId.values()];
}

const BETA_SCHEMA_SQL = `
  CREATE TABLE IF NOT EXISTS beta_wallets (
    account_id TEXT PRIMARY KEY,
    credits INTEGER NOT NULL CHECK(credits >= 0),
    xp INTEGER NOT NULL CHECK(xp >= 0),
    play_seconds INTEGER NOT NULL CHECK(play_seconds >= 0),
    updated_at TEXT NOT NULL
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_economy_transactions (
    tx_id TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    kind TEXT NOT NULL CHECK(kind IN (
      'BUY', 'SELL', 'MARKET_LIST_FEE', 'MARKET_BUY', 'MARKET_SELL',
      'HIDEOUT_UPGRADE', 'CRAFT', 'INSURANCE_PREMIUM', 'QUEST_REWARD'
    )),
    delta_credits INTEGER NOT NULL,
    balance_after INTEGER NOT NULL,
    reference_id TEXT NOT NULL,
    created_at TEXT NOT NULL
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_marketplace_listings (
    listing_id TEXT PRIMARY KEY,
    seller_account_id TEXT NOT NULL,
    item_instance_id TEXT,
    definition_id TEXT NOT NULL,
    display_name TEXT NOT NULL,
    category TEXT NOT NULL,
    quantity INTEGER NOT NULL CHECK(quantity > 0),
    unit_price INTEGER NOT NULL CHECK(unit_price > 0),
    total_price INTEGER NOT NULL CHECK(total_price > 0),
    listing_fee INTEGER NOT NULL CHECK(listing_fee >= 0),
    status TEXT NOT NULL CHECK(status IN ('ACTIVE', 'SOLD', 'CANCELLED')),
    buyer_account_id TEXT,
    escrow_provenance_json TEXT,
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL
  ) STRICT;
  CREATE INDEX IF NOT EXISTS beta_marketplace_listings_status
    ON beta_marketplace_listings(status, category, created_at);

  CREATE TABLE IF NOT EXISTS beta_hideout_stations (
    account_id TEXT NOT NULL,
    station_id TEXT NOT NULL,
    level INTEGER NOT NULL CHECK(level >= 0 AND level <= 5),
    updated_at TEXT NOT NULL,
    PRIMARY KEY(account_id, station_id)
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_insurance_policies (
    policy_id TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    instance_id TEXT NOT NULL,
    definition_id TEXT NOT NULL,
    quantity INTEGER NOT NULL CHECK(quantity > 0),
    premium_paid INTEGER NOT NULL CHECK(premium_paid > 0),
    status TEXT NOT NULL CHECK(status IN ('ACTIVE', 'RECOVERABLE', 'CLAIMED', 'EXPIRED')),
    insured_at TEXT NOT NULL,
    claimed_at TEXT
  ) STRICT;
  CREATE INDEX IF NOT EXISTS beta_insurance_policies_account
    ON beta_insurance_policies(account_id, status);

  CREATE TABLE IF NOT EXISTS beta_faction_standing (
    account_id TEXT NOT NULL,
    faction_id TEXT NOT NULL,
    reputation INTEGER NOT NULL,
    updated_at TEXT NOT NULL,
    PRIMARY KEY(account_id, faction_id)
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_quest_states (
    account_id TEXT NOT NULL,
    quest_id TEXT NOT NULL,
    status TEXT NOT NULL CHECK(status IN ('AVAILABLE', 'ACTIVE', 'COMPLETED', 'CLAIMED')),
    progress INTEGER NOT NULL CHECK(progress >= 0),
    accepted_at TEXT,
    completed_at TEXT,
    claimed_at TEXT,
    PRIMARY KEY(account_id, quest_id)
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_matchmaking_tickets (
    ticket_id TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    character_id TEXT NOT NULL,
    map_id TEXT NOT NULL,
    region TEXT NOT NULL,
    party_members_json TEXT NOT NULL CHECK(json_valid(party_members_json)),
    status TEXT NOT NULL CHECK(status IN ('QUEUED', 'ALLOCATED', 'CANCELLED')),
    allocation_json TEXT CHECK(allocation_json IS NULL OR json_valid(allocation_json)),
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_social_friends (
    account_id TEXT NOT NULL,
    friend_account_id TEXT NOT NULL,
    display_name TEXT NOT NULL,
    status TEXT NOT NULL CHECK(status IN ('PENDING', 'ACCEPTED', 'BLOCKED')),
    party_invite_state TEXT NOT NULL DEFAULT 'NONE' CHECK(party_invite_state IN ('NONE', 'INVITED', 'IN_PARTY')),
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL,
    PRIMARY KEY(account_id, friend_account_id)
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_social_guilds (
    guild_id TEXT PRIMARY KEY,
    name TEXT NOT NULL UNIQUE,
    tag TEXT NOT NULL,
    owner_account_id TEXT NOT NULL,
    created_at TEXT NOT NULL
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_social_guild_members (
    guild_id TEXT NOT NULL REFERENCES beta_social_guilds(guild_id),
    account_id TEXT NOT NULL,
    role TEXT NOT NULL CHECK(role IN ('OWNER', 'OFFICER', 'MEMBER')),
    joined_at TEXT NOT NULL,
    PRIMARY KEY(guild_id, account_id)
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_voice_sessions (
    account_id TEXT PRIMARY KEY,
    channel TEXT NOT NULL CHECK(channel IN ('proximity', 'squad', 'guild', 'muted')),
    channel_token TEXT NOT NULL,
    self_muted INTEGER NOT NULL CHECK(self_muted IN (0, 1)),
    deafened INTEGER NOT NULL CHECK(deafened IN (0, 1)),
    push_to_talk INTEGER NOT NULL CHECK(push_to_talk IN (0, 1)),
    controls_state TEXT NOT NULL,
    updated_at TEXT NOT NULL
  ) STRICT;

  CREATE TABLE IF NOT EXISTS beta_telemetry_events (
    event_id TEXT PRIMARY KEY,
    account_id TEXT NOT NULL,
    event_type TEXT NOT NULL,
    severity TEXT NOT NULL CHECK(severity IN ('info', 'warn', 'error', 'crash')),
    map_id TEXT,
    payload_json TEXT NOT NULL CHECK(json_valid(payload_json)),
    client_timestamp TEXT,
    received_at TEXT NOT NULL
  ) STRICT;
  CREATE INDEX IF NOT EXISTS beta_telemetry_events_account
    ON beta_telemetry_events(account_id, received_at);
`;

export function createLocalBetaSystems({
  store,
  gameplayCatalog = null,
  databaseDir = DEFAULT_DATABASE_DIR,
  serverEndpoint = '127.0.0.1:7777',
  dedicatedServerMode = false,
} = {}) {
  if (typeof store?.runBetaRead !== 'function' || typeof store?.runBetaTransaction !== 'function') {
    throw new TypeError('LocalBetaSystems requires a LocalPlayerStore with beta database access');
  }

  const factionsCatalog = buildFactionsCatalog(databaseDir);
  const itemsCatalog = buildItemsCatalog(gameplayCatalog, databaseDir, factionsCatalog);
  const craftingCatalog = buildCraftingCatalog(itemsCatalog, databaseDir);
  const questsCatalog = buildQuestsCatalog(factionsCatalog, itemsCatalog, databaseDir);
  const bossesCatalog = buildBossesCatalog(gameplayCatalog, databaseDir);
  const eventsCatalog = buildEventsCatalog(databaseDir);

  const signingSecret = randomBytes(32);
  const voiceControlsByAccount = new Map();

  // Real services/matchmaking instance for queue & dedicated/local server allocation
  const serverCredential = `mm-server-${randomBytes(16).toString('hex')}`;
  let mmServerCounter = 0;
  const supportedMapIds = gameplayCatalog?.raidMaps?.length
    ? gameplayCatalog.raidMaps.map((m) => m.map_id)
    : [...DEFAULT_MAP_ORDER];
  const matchmaking = createMatchmaking({
    config: {
      supportedSchemaVersions: [MATCHMAKING_SCHEMA_VERSION],
      supportedRaidConfigVersions: supportedMapIds,
      supportedPolicyVersions: ['beta-live-v1'],
      minPartySize: 1,
      maxPartySize: 4,
      queueTicketTtlMs: 300000,
      reservationTtlMs: 120000,
      admissionTtlMs: 120000,
      activeLeaseTtlMs: 3600000,
      grantTtlMs: 120000,
      heartbeatTimeoutMs: null,
      drainDeadlineMs: 60000,
    },
    signer: createHmacSigner(signingSecret),
    identity: {
      validateParticipant: ({ accountId, characterId, sessionId }) => ({
        ok: validId(accountId) && validId(characterId) && validId(sessionId),
        identityRevision: 1,
      }),
    },
    serverAuth: {
      verify: ({ credential }) => credential === serverCredential,
    },
  });

  function provisionReadyServer(mapId) {
    mmServerCounter += 1;
    const serverId = dedicatedServerMode
      ? `dedicated-raid-${mmServerCounter}`
      : `local-listen-${mmServerCounter}`;
    const reg = matchmaking.servers.register({
      schemaVersion: MATCHMAKING_SCHEMA_VERSION,
      serverId,
      credential: serverCredential,
      buildId: 'proxima-beta-1.0',
      endpoint: serverEndpoint,
      capabilities: {
        raidConfigVersions: supportedMapIds.includes(mapId) ? [mapId] : supportedMapIds,
        policyVersions: ['beta-live-v1'],
      },
    });
    matchmaking.servers.heartbeat({
      schemaVersion: MATCHMAKING_SCHEMA_VERSION,
      serverId,
      credential: serverCredential,
      leaseVersion: reg.leaseVersion,
      sequence: 1,
      processState: 'READY',
      healthState: 'HEALTHY',
      allocationId: null,
    });
    return { serverId, leaseVersion: reg.leaseVersion, endpoint: serverEndpoint };
  }

  // Initialize additive beta_* schema tables and seed Helios Arc market liquidity once
  store.runBetaTransaction((db) => {
    db.exec(BETA_SCHEMA_SQL);
    const existingLiquidity = db.prepare(
      `SELECT COUNT(*) AS count FROM beta_marketplace_listings WHERE seller_account_id = 'shipboard_exchange'`,
    ).get().count;
    const hasLegacyFeaturedSeed = existingLiquidity > 0 && Boolean(db.prepare(
      `SELECT 1 FROM beta_marketplace_listings
        WHERE seller_account_id = 'shipboard_exchange'
          AND listing_id = 'mkt_seed_001'
          AND definition_id = 'shipboard.weapon.pressure_rivet_carbine'
          AND status = 'ACTIVE'`,
    ).get()) && !db.prepare(
      `SELECT 1 FROM beta_marketplace_listings
        WHERE seller_account_id = 'shipboard_exchange'
          AND definition_id LIKE 'helios.weapon.%'
          AND status = 'ACTIVE' LIMIT 1`,
    ).get();
    if (hasLegacyFeaturedSeed) {
      db.prepare(`DELETE FROM beta_marketplace_listings
        WHERE seller_account_id = 'shipboard_exchange'
          AND status = 'ACTIVE'
          AND listing_id LIKE 'mkt_seed_%'`).run();
    }
    if (existingLiquidity === 0 || hasLegacyFeaturedSeed) {
      const now = new Date().toISOString();
      const seedItems = HELIOS_ARC_FEATURED_IDS
        .map((id) => itemsCatalog.byId.get(id))
        .filter((it) => it && it.category !== 'mission_record' && it.definition_id !== 'shipboard.weapon.pressure_rivet_carbine');
      const insert = db.prepare(`INSERT OR IGNORE INTO beta_marketplace_listings(
        listing_id, seller_account_id, item_instance_id, definition_id, display_name,
        category, quantity, unit_price, total_price, listing_fee, status,
        buyer_account_id, escrow_provenance_json, created_at, updated_at
      ) VALUES (?, 'shipboard_exchange', NULL, ?, ?, ?, ?, ?, ?, 0, 'ACTIVE', NULL, NULL, ?, ?)`);
      for (let i = 0; i < seedItems.length; i += 1) {
        const item = seedItems[i];
        const qty = item.category === 'ammunition' ? 30 : item.category === 'salvage' ? 2 : 1;
        const unitPrice = Math.max(20, Math.round(item.base_price * (0.9 + (i % 4) * 0.08)));
        insert.run(
          `mkt_seed_${String(i + 1).padStart(3, '0')}`,
          item.definition_id,
          item.display_name,
          item.category,
          qty,
          unitPrice,
          unitPrice * qty,
          now,
          now,
        );
      }
    }
  });

  function ensureWalletRow(db, accountId) {
    let row = db.prepare('SELECT account_id, credits, xp, play_seconds, updated_at FROM beta_wallets WHERE account_id = ?')
      .get(accountId);
    if (!row) {
      const now = new Date().toISOString();
      db.prepare(`INSERT INTO beta_wallets(account_id, credits, xp, play_seconds, updated_at)
        VALUES (?, ?, 0, 0, ?)`).run(accountId, STARTING_CREDITS, now);
      row = { account_id: accountId, credits: STARTING_CREDITS, xp: 0, play_seconds: 0, updated_at: now };
    }
    return row;
  }

  function formatWallet(row) {
    const level = computeOperatorLevel(row.xp);
    return {
      account_id: row.account_id,
      currency: 'ship_scrip',
      credits: row.credits,
      xp: row.xp,
      level,
      max_level: MAX_OPERATOR_LEVEL,
      progression_tier: progressionTierForLevel(level),
      play_seconds: row.play_seconds,
      progression_hours: Number((row.play_seconds / 3600).toFixed(2)),
      updated_at: row.updated_at,
    };
  }

  function ensureHideoutRows(db, accountId) {
    const existing = new Map(
      db.prepare('SELECT station_id, level, updated_at FROM beta_hideout_stations WHERE account_id = ?')
        .all(accountId)
        .map((row) => [row.station_id, row]),
    );
    const now = new Date().toISOString();
    const insert = db.prepare(`INSERT OR IGNORE INTO beta_hideout_stations(account_id, station_id, level, updated_at)
      VALUES (?, ?, 0, ?)`);
    for (const station of HIDEOUT_STATIONS) {
      if (!existing.has(station.station_id)) {
        insert.run(accountId, station.station_id, now);
        existing.set(station.station_id, { station_id: station.station_id, level: 0, updated_at: now });
      }
    }
    return existing;
  }

  function effectiveStashCapacity(db, accountId) {
    const base = gameplayCatalog?.stashCapacitySlots ?? 20;
    const rack = db.prepare(
      `SELECT level FROM beta_hideout_stations WHERE account_id = ? AND station_id = 'stash_rack'`,
    ).get(accountId);
    return base + (rack?.level ?? 0) * 10;
  }

  function countStashSlots(db, accountId) {
    return db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
      WHERE account_id = ? AND location_kind = 'account'`).get(accountId).count;
  }

  function insertStashItem(db, { accountId, definitionId, quantity, source, metadata = {} }) {
    const occupied = countStashSlots(db, accountId);
    const capacity = effectiveStashCapacity(db, accountId);
    if (occupied + 1 > capacity) {
      return { ok: false, code: 'STASH_CAPACITY_EXCEEDED' };
    }
    const now = new Date().toISOString();
    const instanceId = newHexInstanceId();
    const originRaidId = newHexInstanceId();
    const provenance = {
      raidInstanceId: originRaidId,
      source,
      transferHistory: [],
      ...metadata,
    };
    db.prepare(`INSERT INTO local_inventory(
      instance_id, account_id, definition_id, quantity, raid_instance_id,
      location_kind, custody_raid_instance_id, provenance_json, acquired_at
    ) VALUES (?, ?, ?, ?, ?, 'account', NULL, ?, ?)`).run(
      instanceId, accountId, definitionId, quantity, originRaidId, JSON.stringify(provenance), now,
    );
    const catalogDef = gameplayCatalog?.items?.get(definitionId);
    if (catalogDef?.category === 'weapon' && catalogDef.weapon) {
      db.prepare(`INSERT OR IGNORE INTO local_weapon_magazines(
        weapon_instance_id, ammo_definition_id, capacity, loaded_rounds, revision
      ) VALUES (?, ?, ?, ?, 1)`).run(
        instanceId,
        catalogDef.weapon.ammo_definition_id,
        catalogDef.weapon.capacity,
        catalogDef.weapon.initial_ammo,
      );
    }
    return {
      ok: true,
      item: {
        instance_id: instanceId,
        definition_id: definitionId,
        quantity,
        raid_instance_id: originRaidId,
        provenance,
        acquired_at: now,
      },
    };
  }

  function unbindSlotIfRemoved(db, accountId, instanceId) {
    const profile = db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?').get(accountId);
    if (!profile) return;
    const slots = JSON.parse(profile.slots_json);
    const filtered = slots.filter((slot) => slot.instance_id !== instanceId);
    if (filtered.length !== slots.length) {
      db.prepare('UPDATE local_profiles SET revision = ?, slots_json = ? WHERE account_id = ?')
        .run(profile.revision + 1, JSON.stringify(filtered), accountId);
    }
  }

  function consumeDefinitionFromStash(db, accountId, definitionId, quantityNeeded) {
    const rows = db.prepare(`SELECT instance_id, quantity FROM local_inventory
      WHERE account_id = ? AND definition_id = ? AND location_kind = 'account'
      ORDER BY quantity ASC, instance_id ASC`).all(accountId, definitionId);
    const totalAvailable = rows.reduce((sum, r) => sum + r.quantity, 0);
    if (totalAvailable < quantityNeeded) return false;
    let remaining = quantityNeeded;
    for (const row of rows) {
      if (remaining <= 0) break;
      if (row.quantity <= remaining) {
        unbindSlotIfRemoved(db, accountId, row.instance_id);
        db.prepare('DELETE FROM local_weapon_magazines WHERE weapon_instance_id = ?').run(row.instance_id);
        db.prepare('DELETE FROM local_inventory WHERE instance_id = ?').run(row.instance_id);
        remaining -= row.quantity;
      } else {
        db.prepare('UPDATE local_inventory SET quantity = quantity - ? WHERE instance_id = ?')
          .run(remaining, row.instance_id);
        remaining = 0;
      }
    }
    return true;
  }

  function recordEconomyTx(db, { accountId, kind, deltaCredits, balanceAfter, referenceId }) {
    const now = new Date().toISOString();
    const txId = `tx_${randomUUID()}`;
    db.prepare(`INSERT INTO beta_economy_transactions(
      tx_id, account_id, kind, delta_credits, balance_after, reference_id, created_at
    ) VALUES (?, ?, ?, ?, ?, ?, ?)`).run(txId, accountId, kind, deltaCredits, balanceAfter, referenceId, now);
    return txId;
  }

  function ensureFactionRows(db, accountId) {
    const existing = new Map(
      db.prepare('SELECT faction_id, reputation, updated_at FROM beta_faction_standing WHERE account_id = ?')
        .all(accountId)
        .map((row) => [row.faction_id, row]),
    );
    const now = new Date().toISOString();
    const insert = db.prepare(`INSERT OR IGNORE INTO beta_faction_standing(account_id, faction_id, reputation, updated_at)
      VALUES (?, ?, 0, ?)`);
    for (const faction of factionsCatalog.list) {
      if (!existing.has(faction.faction_id)) {
        insert.run(accountId, faction.faction_id, now);
        existing.set(faction.faction_id, { faction_id: faction.faction_id, reputation: 0, updated_at: now });
      }
    }
    return existing;
  }

  function tierRank(tierName) {
    if (tierName === 'Command') return 3;
    if (tierName === 'Trusted') return 2;
    return 1;
  }

  function signVoiceToken(accountId, channel, issuedAt) {
    const payload = `${accountId}:${channel}:${issuedAt}`;
    const sig = createHmac('sha256', signingSecret).update(payload).digest('base64url');
    return `pv1.${Buffer.from(payload).toString('base64url')}.${sig}`;
  }

  function getOrCreateVoiceControls(accountId) {
    let controls = voiceControlsByAccount.get(accountId);
    if (!controls) {
      controls = createVoiceControls();
      voiceControlsByAccount.set(accountId, controls);
    }
    return controls;
  }

  function buildHideoutResponse(db, accountId) {
    const rows = ensureHideoutRows(db, accountId);
    const stashCounts = new Map();
    for (const row of db.prepare(`SELECT definition_id, SUM(quantity) AS qty FROM local_inventory
      WHERE account_id = ? AND location_kind = 'account' GROUP BY definition_id`).all(accountId)) {
      stashCounts.set(row.definition_id, row.qty);
    }
    const stations = HIDEOUT_STATIONS.map((spec) => {
      const state = rows.get(spec.station_id);
      const level = state?.level ?? 0;
      const nextLevel = level < spec.max_level ? level + 1 : null;
      const nextUpgradeCost = nextLevel ? spec.base_upgrade_cost * nextLevel : null;
      const materialQty = nextLevel ? nextLevel : 0;
      const ownedMat = stashCounts.get(spec.material_definition_id) ?? 0;
      return {
        station_id: spec.station_id,
        display_name: spec.display_name,
        description: spec.description,
        level,
        max_level: spec.max_level,
        active_upgrade: null,
        passive_bonuses: spec.bonus_summary(level),
        next_upgrade: nextLevel ? {
          target_level: nextLevel,
          credit_cost: nextUpgradeCost,
          materials: [{
            definition_id: spec.material_definition_id,
            quantity: materialQty,
            owned: ownedMat,
          }],
        } : null,
        updated_at: state?.updated_at ?? null,
      };
    });
    const passiveSummary = stations.reduce((acc, st) => ({ ...acc, ...st.passive_bonuses }), {});
    return {
      ok: true,
      account_id: accountId,
      effective_stash_capacity_slots: effectiveStashCapacity(db, accountId),
      stations,
      passive_bonuses: passiveSummary,
    };
  }

  function buildFactionsResponse(db, accountId) {
    const rows = ensureFactionRows(db, accountId);
    const factions = factionsCatalog.list.map((spec) => {
      const row = rows.get(spec.faction_id);
      const reputation = row?.reputation ?? 0;
      const tierInfo = factionTierForReputation(reputation);
      const unlockedPerks = [
        ...(spec.perks.Neutral ?? []),
        ...(tierInfo.tier_level >= 2 ? (spec.perks.Trusted ?? []) : []),
        ...(tierInfo.tier_level >= 3 ? (spec.perks.Command ?? []) : []),
      ];
      return {
        faction_id: spec.faction_id,
        display_name: spec.display_name,
        sector_map_id: spec.sector_map_id,
        description: spec.description,
        reputation,
        tier: tierInfo.tier,
        tier_level: tierInfo.tier_level,
        next_tier_reputation: tierInfo.next_tier_reputation,
        unlocked_perks: unlockedPerks,
        updated_at: row?.updated_at ?? null,
      };
    });
    return { ok: true, account_id: accountId, total_factions: factions.length, factions };
  }

  return Object.freeze({
    // ---------------- Economy & Traders ----------------
    getWallet(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        const wallet = ensureWalletRow(db, accountId);
        return { ok: true, wallet: formatWallet(wallet) };
      });
    },

    getTraders(accountId, query = {}) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      const { page, pageSize, offset } = parsePagination(query, { defaultPageSize: 25, maxPageSize: 100 });
      const search = typeof query.search === 'string' ? query.search.trim().toLowerCase() : '';
      const category = typeof query.category === 'string' ? query.category.trim().toLowerCase() : '';
      const factionFilter = typeof query.faction === 'string' ? query.faction.trim() : '';

      return store.runBetaTransaction((db) => {
        const standingRows = ensureFactionRows(db, accountId);
        const factionRanks = new Map();
        for (const f of factionsCatalog.list) {
          const rep = standingRows.get(f.faction_id)?.reputation ?? 0;
          factionRanks.set(f.faction_id, factionTierForReputation(rep));
        }

        const filtered = itemsCatalog.list
          .filter((item) => {
            if (factionFilter && item.faction_id !== factionFilter) return false;
            if (category && item.category !== category) return false;
            if (search && !item.display_name.toLowerCase().includes(search)
              && !item.definition_id.toLowerCase().includes(search)
              && !item.description.toLowerCase().includes(search)) return false;
            return true;
          })
          .map((item) => {
            const playerTier = factionRanks.get(item.faction_id) ?? { tier: 'Neutral', tier_level: 1 };
            const requiredRank = tierRank(item.required_standing_tier);
            return {
              ...item,
              unlocked: playerTier.tier_level >= requiredRank,
              player_standing_tier: playerTier.tier,
            };
          });

        const items = filtered.slice(offset, offset + pageSize);
        return {
          ok: true,
          account_id: accountId,
          source: itemsCatalog.source,
          traders: factionsCatalog.list.map((f) => ({
            trader_id: `trader.${f.faction_id}`,
            faction_id: f.faction_id,
            display_name: f.display_name,
            sector_map_id: f.sector_map_id,
            standing_tier: factionRanks.get(f.faction_id)?.tier ?? 'Neutral',
          })),
          pagination: {
            page,
            page_size: pageSize,
            total_items: filtered.length,
            total_pages: Math.max(1, Math.ceil(filtered.length / pageSize)),
          },
          items,
        };
      });
    },

    buyItem(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !validId(body.definition_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const quantity = body.quantity === undefined ? 1 : Number(body.quantity);
      if (!Number.isSafeInteger(quantity) || quantity < 1 || quantity > 100) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const item = itemsCatalog.byId.get(body.definition_id);
      if (!item) return { ok: false, code: 'ITEM_NOT_FOUND' };
      if (quantity > item.max_stack_quantity) {
        return { ok: false, code: 'MAX_STACK_EXCEEDED' };
      }
      return store.runBetaTransaction((db) => {
        const standingRows = ensureFactionRows(db, accountId);
        const rep = standingRows.get(item.faction_id)?.reputation ?? 0;
        const playerTier = factionTierForReputation(rep);
        if (playerTier.tier_level < tierRank(item.required_standing_tier)) {
          return { ok: false, code: 'INSUFFICIENT_FACTION_STANDING' };
        }
        const wallet = ensureWalletRow(db, accountId);
        const totalCost = item.base_price * quantity;
        if (wallet.credits < totalCost) {
          return { ok: false, code: 'INSUFFICIENT_CREDITS' };
        }
        const granted = insertStashItem(db, {
          accountId,
          definitionId: item.definition_id,
          quantity,
          source: 'TraderPurchase',
          metadata: { traderFactionId: item.faction_id },
        });
        if (!granted.ok) return granted;

        const now = new Date().toISOString();
        const nextBalance = wallet.credits - totalCost;
        db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, now, accountId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'BUY',
          deltaCredits: -totalCost,
          balanceAfter: nextBalance,
          referenceId: granted.item.instance_id,
        });
        return {
          ok: true,
          transaction_id: txId,
          total_cost: totalCost,
          item: granted.item,
          wallet: formatWallet({ ...wallet, credits: nextBalance, updated_at: now }),
        };
      });
    },

    sellItem(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !validInstanceId(body.instance_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const requestedQty = body.quantity === undefined ? null : Number(body.quantity);
      if (requestedQty !== null && (!Number.isSafeInteger(requestedQty) || requestedQty < 1)) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      return store.runBetaTransaction((db) => {
        const row = db.prepare(`SELECT instance_id, account_id, definition_id, quantity, location_kind
          FROM local_inventory WHERE instance_id = ?`).get(body.instance_id);
        if (!row || row.account_id !== accountId) return { ok: false, code: 'ITEM_NOT_OWNED' };
        if (row.location_kind !== 'account') return { ok: false, code: 'ITEM_NOT_IN_STASH' };
        const sellQty = requestedQty ?? row.quantity;
        if (sellQty > row.quantity) return { ok: false, code: 'INSUFFICIENT_QUANTITY' };

        const catalogItem = itemsCatalog.byId.get(row.definition_id);
        const unitSellPrice = catalogItem?.sell_price ?? 100;
        const totalPayout = unitSellPrice * sellQty;

        if (sellQty === row.quantity) {
          unbindSlotIfRemoved(db, accountId, row.instance_id);
          db.prepare('DELETE FROM local_weapon_magazines WHERE weapon_instance_id = ?').run(row.instance_id);
          db.prepare('DELETE FROM local_inventory WHERE instance_id = ?').run(row.instance_id);
        } else {
          db.prepare('UPDATE local_inventory SET quantity = quantity - ? WHERE instance_id = ?')
            .run(sellQty, row.instance_id);
        }
        const wallet = ensureWalletRow(db, accountId);
        const now = new Date().toISOString();
        const nextBalance = wallet.credits + totalPayout;
        db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, now, accountId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'SELL',
          deltaCredits: totalPayout,
          balanceAfter: nextBalance,
          referenceId: row.instance_id,
        });
        return {
          ok: true,
          transaction_id: txId,
          sold_instance_id: row.instance_id,
          definition_id: row.definition_id,
          sold_quantity: sellQty,
          payout_credits: totalPayout,
          wallet: formatWallet({ ...wallet, credits: nextBalance, updated_at: now }),
        };
      });
    },

    // ---------------- Player Marketplace ----------------
    listMarketplaceListings(accountId, query = {}) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      const { page, pageSize, offset } = parsePagination(query, { defaultPageSize: 25, maxPageSize: 100 });
      const search = typeof query.search === 'string' ? query.search.trim().toLowerCase() : '';
      const category = typeof query.category === 'string' ? query.category.trim().toLowerCase() : '';
      const status = typeof query.status === 'string' && ['ACTIVE', 'SOLD', 'CANCELLED'].includes(query.status.toUpperCase())
        ? query.status.toUpperCase()
        : 'ACTIVE';
      const seller = typeof query.seller === 'string' ? query.seller.trim() : '';

      return store.runBetaRead((db) => {
        const rows = db.prepare(`SELECT * FROM beta_marketplace_listings
          WHERE status = ? ORDER BY created_at DESC, listing_id ASC`).all(status);
        const filtered = rows.filter((row) => {
          if (category && row.category.toLowerCase() !== category) return false;
          if (seller && row.seller_account_id !== seller) return false;
          if (search && !row.display_name.toLowerCase().includes(search)
            && !row.definition_id.toLowerCase().includes(search)) return false;
          return true;
        });
        const listings = filtered.slice(offset, offset + pageSize).map((row) => ({
          listing_id: row.listing_id,
          seller_account_id: row.seller_account_id,
          definition_id: row.definition_id,
          display_name: row.display_name,
          category: row.category,
          quantity: row.quantity,
          unit_price: row.unit_price,
          total_price: row.total_price,
          listing_fee: row.listing_fee,
          status: row.status,
          buyer_account_id: row.buyer_account_id,
          is_own_listing: row.seller_account_id === accountId,
          created_at: row.created_at,
          updated_at: row.updated_at,
        }));
        return {
          ok: true,
          account_id: accountId,
          pagination: {
            page,
            page_size: pageSize,
            total_items: filtered.length,
            total_pages: Math.max(1, Math.ceil(filtered.length / pageSize)),
          },
          listings,
        };
      });
    },

    createMarketplaceListing(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !validInstanceId(body.instance_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const unitPrice = Number(body.unit_price);
      if (!Number.isSafeInteger(unitPrice) || unitPrice < 1 || unitPrice > 10000000) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      return store.runBetaTransaction((db) => {
        const inv = db.prepare(`SELECT * FROM local_inventory WHERE instance_id = ?`).get(body.instance_id);
        if (!inv || inv.account_id !== accountId) return { ok: false, code: 'ITEM_NOT_OWNED' };
        if (inv.location_kind !== 'account') return { ok: false, code: 'ITEM_NOT_IN_STASH' };
        const qty = body.quantity === undefined ? inv.quantity : Number(body.quantity);
        if (!Number.isSafeInteger(qty) || qty < 1 || qty > inv.quantity) {
          return { ok: false, code: 'INSUFFICIENT_QUANTITY' };
        }
        const totalPrice = unitPrice * qty;
        const comms = db.prepare(
          `SELECT level FROM beta_hideout_stations WHERE account_id = ? AND station_id = 'comms_array'`,
        ).get(accountId);
        const discountFactor = 1 - Math.min(0.4, (comms?.level ?? 0) * 0.08);
        const listingFee = Math.max(25, Math.round(totalPrice * 0.05 * discountFactor));

        const wallet = ensureWalletRow(db, accountId);
        if (wallet.credits < listingFee) return { ok: false, code: 'INSUFFICIENT_CREDITS' };

        // Escrow item atomically
        const escrowedInstanceId = qty === inv.quantity ? inv.instance_id : newHexInstanceId();
        if (qty === inv.quantity) {
          unbindSlotIfRemoved(db, accountId, inv.instance_id);
          db.prepare('DELETE FROM local_weapon_magazines WHERE weapon_instance_id = ?').run(inv.instance_id);
          db.prepare('DELETE FROM local_inventory WHERE instance_id = ?').run(inv.instance_id);
        } else {
          db.prepare('UPDATE local_inventory SET quantity = quantity - ? WHERE instance_id = ?')
            .run(qty, inv.instance_id);
        }

        const itemMeta = itemsCatalog.byId.get(inv.definition_id);
        const listingId = `mkt_${randomUUID()}`;
        const now = new Date().toISOString();
        const nextBalance = wallet.credits - listingFee;
        db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, now, accountId);
        recordEconomyTx(db, {
          accountId,
          kind: 'MARKET_LIST_FEE',
          deltaCredits: -listingFee,
          balanceAfter: nextBalance,
          referenceId: listingId,
        });
        db.prepare(`INSERT INTO beta_marketplace_listings(
          listing_id, seller_account_id, item_instance_id, definition_id, display_name,
          category, quantity, unit_price, total_price, listing_fee, status,
          buyer_account_id, escrow_provenance_json, created_at, updated_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'ACTIVE', NULL, ?, ?, ?)`).run(
          listingId,
          accountId,
          escrowedInstanceId,
          inv.definition_id,
          itemMeta?.display_name ?? inv.definition_id,
          itemMeta?.category ?? 'salvage',
          qty,
          unitPrice,
          totalPrice,
          listingFee,
          inv.provenance_json,
          now,
          now,
        );
        return {
          ok: true,
          listing: {
            listing_id: listingId,
            seller_account_id: accountId,
            definition_id: inv.definition_id,
            display_name: itemMeta?.display_name ?? inv.definition_id,
            category: itemMeta?.category ?? 'salvage',
            quantity: qty,
            unit_price: unitPrice,
            total_price: totalPrice,
            listing_fee: listingFee,
            status: 'ACTIVE',
            created_at: now,
          },
          wallet: formatWallet({ ...wallet, credits: nextBalance, updated_at: now }),
        };
      });
    },

    purchaseMarketplaceListing(accountId, listingId) {
      if (!validId(accountId) || !validId(listingId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        const listing = db.prepare('SELECT * FROM beta_marketplace_listings WHERE listing_id = ?').get(listingId);
        if (!listing) return { ok: false, code: 'LISTING_NOT_FOUND' };
        if (listing.status !== 'ACTIVE') return { ok: false, code: 'LISTING_NOT_ACTIVE' };
        if (listing.seller_account_id === accountId) return { ok: false, code: 'CANNOT_BUY_OWN_LISTING' };

        const buyerWallet = ensureWalletRow(db, accountId);
        if (buyerWallet.credits < listing.total_price) return { ok: false, code: 'INSUFFICIENT_CREDITS' };

        const granted = insertStashItem(db, {
          accountId,
          definitionId: listing.definition_id,
          quantity: listing.quantity,
          source: 'MarketplacePurchase',
          metadata: { listingId },
        });
        if (!granted.ok) return granted;

        const now = new Date().toISOString();
        const buyerBalance = buyerWallet.credits - listing.total_price;
        db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
          .run(buyerBalance, now, accountId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'MARKET_BUY',
          deltaCredits: -listing.total_price,
          balanceAfter: buyerBalance,
          referenceId: listingId,
        });

        if (listing.seller_account_id !== 'shipboard_exchange') {
          const sellerWallet = ensureWalletRow(db, listing.seller_account_id);
          const sellerBalance = sellerWallet.credits + listing.total_price;
          db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
            .run(sellerBalance, now, listing.seller_account_id);
          recordEconomyTx(db, {
            accountId: listing.seller_account_id,
            kind: 'MARKET_SELL',
            deltaCredits: listing.total_price,
            balanceAfter: sellerBalance,
            referenceId: listingId,
          });
        }

        db.prepare(`UPDATE beta_marketplace_listings
          SET status = 'SOLD', buyer_account_id = ?, updated_at = ?
          WHERE listing_id = ? AND status = 'ACTIVE'`).run(accountId, now, listingId);

        return {
          ok: true,
          transaction_id: txId,
          listing_id: listingId,
          total_price: listing.total_price,
          item: granted.item,
          wallet: formatWallet({ ...buyerWallet, credits: buyerBalance, updated_at: now }),
        };
      });
    },

    cancelMarketplaceListing(accountId, listingId) {
      if (!validId(accountId) || !validId(listingId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        const listing = db.prepare('SELECT * FROM beta_marketplace_listings WHERE listing_id = ?').get(listingId);
        if (!listing) return { ok: false, code: 'LISTING_NOT_FOUND' };
        if (listing.seller_account_id !== accountId) return { ok: false, code: 'FORBIDDEN' };
        if (listing.status !== 'ACTIVE') return { ok: false, code: 'LISTING_NOT_ACTIVE' };

        const restored = insertStashItem(db, {
          accountId,
          definitionId: listing.definition_id,
          quantity: listing.quantity,
          source: 'MarketplaceEscrowReturn',
          metadata: { listingId },
        });
        if (!restored.ok) return restored;

        const now = new Date().toISOString();
        db.prepare(`UPDATE beta_marketplace_listings
          SET status = 'CANCELLED', updated_at = ?
          WHERE listing_id = ? AND status = 'ACTIVE'`).run(now, listingId);

        return {
          ok: true,
          listing_id: listingId,
          status: 'CANCELLED',
          returned_item: restored.item,
        };
      });
    },

    // ---------------- Hideout & Crafting ----------------
    getHideoutState(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => buildHideoutResponse(db, accountId));
    },

    upgradeHideoutStation(accountId, rawStationId) {
      const stationId = normalizeStationId(rawStationId);
      if (!validId(accountId) || !validId(stationId)) return { ok: false, code: 'INVALID_REQUEST' };
      const spec = HIDEOUT_STATIONS.find((s) => s.station_id === stationId);
      if (!spec) return { ok: false, code: 'STATION_NOT_FOUND' };

      return store.runBetaTransaction((db) => {
        const rows = ensureHideoutRows(db, accountId);
        const current = rows.get(stationId);
        const currentLevel = current?.level ?? 0;
        if (currentLevel >= spec.max_level) {
          return { ok: false, code: 'STATION_MAX_LEVEL' };
        }
        const targetLevel = currentLevel + 1;
        const creditCost = spec.base_upgrade_cost * targetLevel;
        const wallet = ensureWalletRow(db, accountId);
        if (wallet.credits < creditCost) return { ok: false, code: 'INSUFFICIENT_CREDITS' };

        // Optional material requirement: if player has required materials in stash, consume them;
        // if caller passes skip_materials=false (default: require materials only for level >= 2)
        if (targetLevel >= 2) {
          const consumed = consumeDefinitionFromStash(db, accountId, spec.material_definition_id, targetLevel);
          if (!consumed) return { ok: false, code: 'INSUFFICIENT_MATERIALS' };
        }

        const now = new Date().toISOString();
        const nextBalance = wallet.credits - creditCost;
        const nextXp = wallet.xp + targetLevel * 100;
        db.prepare('UPDATE beta_wallets SET credits = ?, xp = ?, play_seconds = play_seconds + 120, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, nextXp, now, accountId);
        db.prepare('UPDATE beta_hideout_stations SET level = ?, updated_at = ? WHERE account_id = ? AND station_id = ?')
          .run(targetLevel, now, accountId, stationId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'HIDEOUT_UPGRADE',
          deltaCredits: -creditCost,
          balanceAfter: nextBalance,
          referenceId: `${stationId}:L${targetLevel}`,
        });

        const hideout = buildHideoutResponse(db, accountId);
        return {
          ok: true,
          transaction_id: txId,
          upgraded_station_id: stationId,
          new_level: targetLevel,
          credit_cost: creditCost,
          wallet: formatWallet({
            ...wallet,
            credits: nextBalance,
            xp: nextXp,
            play_seconds: wallet.play_seconds + 120,
            updated_at: now,
          }),
          hideout,
        };
      });
    },

    getCraftingRecipes(accountId, query = {}) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      const { page, pageSize, offset } = parsePagination(query, { defaultPageSize: 25, maxPageSize: 100 });
      const stationFilter = typeof query.station_id === 'string' ? normalizeStationId(query.station_id) : '';
      const search = typeof query.search === 'string' ? query.search.trim().toLowerCase() : '';
      const craftableOnly = query.craftable_only === 'true' || query.craftable_only === '1';

      return store.runBetaTransaction((db) => {
        const wallet = ensureWalletRow(db, accountId);
        const stationRows = ensureHideoutRows(db, accountId);
        const stashCounts = new Map();
        for (const row of db.prepare(`SELECT definition_id, SUM(quantity) AS qty FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account' GROUP BY definition_id`).all(accountId)) {
          stashCounts.set(row.definition_id, row.qty);
        }

        const annotated = [];
        for (const recipe of craftingCatalog.list) {
          if (stationFilter && recipe.station_id !== stationFilter) continue;
          if (search && !recipe.display_name.toLowerCase().includes(search)
            && !recipe.recipe_id.toLowerCase().includes(search)
            && !recipe.output_definition_id.toLowerCase().includes(search)) continue;

          const stationLevel = stationRows.get(recipe.station_id)?.level ?? 0;
          const stationLevelMet = stationLevel >= recipe.required_station_level;
          const creditsMet = wallet.credits >= recipe.credit_cost;
          const ingredientStatus = recipe.ingredients.map((ing) => {
            const owned = stashCounts.get(ing.definition_id) ?? 0;
            return { ...ing, owned, met: owned >= ing.quantity };
          });
          const materialsMet = ingredientStatus.every((ing) => ing.met);
          const craftable = stationLevelMet && creditsMet && materialsMet;
          if (craftableOnly && !craftable) continue;
          annotated.push({
            ...recipe,
            ingredients: ingredientStatus,
            station_level: stationLevel,
            station_level_met: stationLevelMet,
            credits_met: creditsMet,
            materials_met: materialsMet,
            craftable,
          });
        }

        return {
          ok: true,
          account_id: accountId,
          total_catalog_recipes: craftingCatalog.list.length,
          pagination: {
            page,
            page_size: pageSize,
            total_items: annotated.length,
            total_pages: Math.max(1, Math.ceil(annotated.length / pageSize)),
          },
          recipes: annotated.slice(offset, offset + pageSize),
        };
      });
    },

    executeCraft(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !validId(body.recipe_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const recipe = craftingCatalog.byId.get(body.recipe_id);
      if (!recipe) return { ok: false, code: 'RECIPE_NOT_FOUND' };

      try {
        return store.runBetaTransaction((db) => {
        const stationRows = ensureHideoutRows(db, accountId);
        const stationLevel = stationRows.get(recipe.station_id)?.level ?? 0;
        if (stationLevel < recipe.required_station_level) {
          return { ok: false, code: 'STATION_LEVEL_TOO_LOW' };
        }
        const wallet = ensureWalletRow(db, accountId);
        if (wallet.credits < recipe.credit_cost) {
          return { ok: false, code: 'INSUFFICIENT_CREDITS' };
        }
        // Check all ingredients before mutating
        for (const ing of recipe.ingredients) {
          const owned = db.prepare(`SELECT COALESCE(SUM(quantity), 0) AS qty FROM local_inventory
            WHERE account_id = ? AND definition_id = ? AND location_kind = 'account'`)
            .get(accountId, ing.definition_id).qty;
          if (owned < ing.quantity) {
            return { ok: false, code: 'INSUFFICIENT_MATERIALS', missing_definition_id: ing.definition_id };
          }
        }
        for (const ing of recipe.ingredients) {
          if (!consumeDefinitionFromStash(db, accountId, ing.definition_id, ing.quantity)) {
            return { ok: false, code: 'INSUFFICIENT_MATERIALS', missing_definition_id: ing.definition_id };
          }
        }
        const granted = insertStashItem(db, {
          accountId,
          definitionId: recipe.output_definition_id,
          quantity: recipe.output_quantity,
          source: 'HideoutCraft',
          metadata: { recipeId: recipe.recipe_id, stationId: recipe.station_id },
        });
        if (!granted.ok) {
          // Throw to roll back consumed materials cleanly inside runBetaTransaction
          const err = new Error('stash capacity exceeded');
          err.betaResult = granted;
          throw err;
        }
        const now = new Date().toISOString();
        const nextBalance = wallet.credits - recipe.credit_cost;
        const nextXp = wallet.xp + recipe.xp_reward;
        db.prepare('UPDATE beta_wallets SET credits = ?, xp = ?, play_seconds = play_seconds + 60, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, nextXp, now, accountId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'CRAFT',
          deltaCredits: -recipe.credit_cost,
          balanceAfter: nextBalance,
          referenceId: recipe.recipe_id,
        });
        return {
          ok: true,
          transaction_id: txId,
          recipe_id: recipe.recipe_id,
          credit_cost: recipe.credit_cost,
          xp_gained: recipe.xp_reward,
          crafted_item: granted.item,
          wallet: formatWallet({
            ...wallet,
            credits: nextBalance,
            xp: nextXp,
            play_seconds: wallet.play_seconds + 60,
            updated_at: now,
          }),
        };
      });
      } catch (err) {
        if (err?.betaResult) return err.betaResult;
        throw err;
      }
    },

    // ---------------- Insurance ----------------
    getInsurancePolicies(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        // Reconcile any ACTIVE insured items whose local_inventory location became 'lost' after KIA
        const lostActive = db.prepare(`SELECT p.policy_id FROM beta_insurance_policies p
          JOIN local_inventory i ON i.instance_id = p.instance_id AND i.account_id = p.account_id
          WHERE p.account_id = ? AND p.status = 'ACTIVE' AND i.location_kind = 'lost'`).all(accountId);
        for (const row of lostActive) {
          db.prepare(`UPDATE beta_insurance_policies SET status = 'RECOVERABLE' WHERE policy_id = ?`)
            .run(row.policy_id);
        }
        const all = db.prepare(`SELECT * FROM beta_insurance_policies
          WHERE account_id = ? ORDER BY insured_at DESC, policy_id ASC`).all(accountId);
        return {
          ok: true,
          account_id: accountId,
          active_policies: all.filter((p) => p.status === 'ACTIVE'),
          claimable_policies: all.filter((p) => p.status === 'RECOVERABLE'),
          policies: all,
        };
      });
    },

    insureItems(accountId, body) {
      if (!validId(accountId) || !isRecord(body)
        || !Array.isArray(body.instance_ids) || body.instance_ids.length === 0 || body.instance_ids.length > 32
        || body.instance_ids.some((id) => !validInstanceId(id))) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const uniqueIds = [...new Set(body.instance_ids)];
      return store.runBetaTransaction((db) => {
        const items = [];
        let totalPremium = 0;
        for (const instanceId of uniqueIds) {
          const inv = db.prepare(`SELECT instance_id, account_id, definition_id, quantity, location_kind
            FROM local_inventory WHERE instance_id = ?`).get(instanceId);
          if (!inv || inv.account_id !== accountId || inv.location_kind === 'lost') {
            return { ok: false, code: 'ITEM_NOT_OWNED', instance_id: instanceId };
          }
          const already = db.prepare(`SELECT 1 FROM beta_insurance_policies
            WHERE account_id = ? AND instance_id = ? AND status IN ('ACTIVE', 'RECOVERABLE')`)
            .get(accountId, instanceId);
          if (already) return { ok: false, code: 'ITEM_ALREADY_INSURED', instance_id: instanceId };
          const meta = itemsCatalog.byId.get(inv.definition_id);
          const premium = Math.max(150, Math.round((meta?.base_price ?? 1000) * 0.12 * inv.quantity));
          totalPremium += premium;
          items.push({ ...inv, premium });
        }
        const wallet = ensureWalletRow(db, accountId);
        if (wallet.credits < totalPremium) return { ok: false, code: 'INSUFFICIENT_CREDITS' };

        const now = new Date().toISOString();
        const nextBalance = wallet.credits - totalPremium;
        db.prepare('UPDATE beta_wallets SET credits = ?, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, now, accountId);
        const policies = [];
        const insert = db.prepare(`INSERT INTO beta_insurance_policies(
          policy_id, account_id, instance_id, definition_id, quantity,
          premium_paid, status, insured_at, claimed_at
        ) VALUES (?, ?, ?, ?, ?, ?, 'ACTIVE', ?, NULL)`);
        for (const item of items) {
          const policyId = `ins_${randomUUID()}`;
          insert.run(policyId, accountId, item.instance_id, item.definition_id, item.quantity, item.premium, now);
          policies.push({
            policy_id: policyId,
            account_id: accountId,
            instance_id: item.instance_id,
            definition_id: item.definition_id,
            quantity: item.quantity,
            premium_paid: item.premium,
            status: 'ACTIVE',
            insured_at: now,
          });
        }
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'INSURANCE_PREMIUM',
          deltaCredits: -totalPremium,
          balanceAfter: nextBalance,
          referenceId: policies.map((p) => p.policy_id).join(','),
        });
        return {
          ok: true,
          transaction_id: txId,
          total_premium: totalPremium,
          policies,
          wallet: formatWallet({ ...wallet, credits: nextBalance, updated_at: now }),
        };
      });
    },

    claimInsurance(accountId, body = {}) {
      if (!validId(accountId) || (body !== null && !isRecord(body))) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const requestedIds = Array.isArray(body?.policy_ids) ? body.policy_ids : null;
      if (requestedIds && requestedIds.some((id) => !validId(id))) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      try {
        return store.runBetaTransaction((db) => {
        // Reconcile any newly-lost insured items first
        const lostActive = db.prepare(`SELECT p.policy_id FROM beta_insurance_policies p
          JOIN local_inventory i ON i.instance_id = p.instance_id AND i.account_id = p.account_id
          WHERE p.account_id = ? AND p.status = 'ACTIVE' AND i.location_kind = 'lost'`).all(accountId);
        for (const row of lostActive) {
          db.prepare(`UPDATE beta_insurance_policies SET status = 'RECOVERABLE' WHERE policy_id = ?`)
            .run(row.policy_id);
        }

        let claimable = db.prepare(`SELECT * FROM beta_insurance_policies
          WHERE account_id = ? AND status = 'RECOVERABLE' ORDER BY insured_at ASC`).all(accountId);
        if (requestedIds) {
          const wanted = new Set(requestedIds);
          claimable = claimable.filter((p) => wanted.has(p.policy_id));
        }
        if (claimable.length === 0) {
          return { ok: false, code: 'NO_CLAIMABLE_INSURANCE' };
        }
        const occupied = countStashSlots(db, accountId);
        const capacity = effectiveStashCapacity(db, accountId);
        if (occupied + claimable.length > capacity) {
          return { ok: false, code: 'STASH_CAPACITY_EXCEEDED' };
        }

        const now = new Date().toISOString();
        const claimedItems = [];
        for (const policy of claimable) {
          const inv = db.prepare('SELECT * FROM local_inventory WHERE instance_id = ? AND account_id = ?')
            .get(policy.instance_id, accountId);
          if (inv) {
            db.prepare(`UPDATE local_inventory
              SET location_kind = 'account', custody_raid_instance_id = NULL
              WHERE instance_id = ? AND account_id = ?`).run(policy.instance_id, accountId);
            claimedItems.push({
              policy_id: policy.policy_id,
              instance_id: inv.instance_id,
              definition_id: inv.definition_id,
              quantity: inv.quantity,
            });
          } else {
            const restored = insertStashItem(db, {
              accountId,
              definitionId: policy.definition_id,
              quantity: policy.quantity,
              source: 'InsuranceRecovery',
              metadata: { policyId: policy.policy_id },
            });
            if (!restored.ok) {
              const err = new Error('stash capacity exceeded');
              err.betaResult = restored;
              throw err;
            }
            claimedItems.push({
              policy_id: policy.policy_id,
              instance_id: restored.item.instance_id,
              definition_id: policy.definition_id,
              quantity: policy.quantity,
            });
          }
          db.prepare(`UPDATE beta_insurance_policies
            SET status = 'CLAIMED', claimed_at = ?
            WHERE policy_id = ?`).run(now, policy.policy_id);
        }
        return {
          ok: true,
          account_id: accountId,
          claimed_count: claimedItems.length,
          claimed_items: claimedItems,
        };
      });
      } catch (err) {
        if (err?.betaResult) return err.betaResult;
        throw err;
      }
    },

    // ---------------- Faction Standing & 500+ Quests ----------------
    getFactionStanding(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => buildFactionsResponse(db, accountId));
    },

    getQuestCatalog(accountId, query = {}) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      const { page, pageSize, offset } = parsePagination(query, { defaultPageSize: 25, maxPageSize: 100 });
      const tier = typeof query.tier === 'string' ? query.tier.trim() : '';
      const factionId = typeof query.faction_id === 'string' ? query.faction_id.trim() : '';
      const mapId = typeof query.map_id === 'string' ? query.map_id.trim() : '';
      const chainId = typeof query.chain_id === 'string' ? query.chain_id.trim() : '';
      const statusFilter = typeof query.status === 'string' ? query.status.trim().toUpperCase() : '';
      const search = typeof query.search === 'string' ? query.search.trim().toLowerCase() : '';

      return store.runBetaRead((db) => {
        const stateByQuest = new Map(
          db.prepare('SELECT * FROM beta_quest_states WHERE account_id = ?')
            .all(accountId)
            .map((row) => [row.quest_id, row]),
        );
        const filtered = [];
        for (const quest of questsCatalog.list) {
          if (tier && quest.tier.toLowerCase() !== tier.toLowerCase()) continue;
          if (factionId && quest.faction_id !== factionId) continue;
          if (mapId && quest.map_id !== mapId) continue;
          if (chainId && quest.chain_id !== chainId) continue;
          if (search && !quest.title.toLowerCase().includes(search)
            && !quest.description.toLowerCase().includes(search)
            && !quest.quest_id.toLowerCase().includes(search)) continue;
          const st = stateByQuest.get(quest.quest_id);
          const status = st?.status ?? 'AVAILABLE';
          if (statusFilter && status !== statusFilter) continue;
          filtered.push({
            ...quest,
            status,
            progress: st?.progress ?? 0,
            accepted_at: st?.accepted_at ?? null,
            completed_at: st?.completed_at ?? null,
            claimed_at: st?.claimed_at ?? null,
          });
        }
        return {
          ok: true,
          account_id: accountId,
          total_chains: questsCatalog.totalChains,
          total_quests: questsCatalog.list.length,
          pagination: {
            page,
            page_size: pageSize,
            total_items: filtered.length,
            total_pages: Math.max(1, Math.ceil(filtered.length / pageSize)),
          },
          quests: filtered.slice(offset, offset + pageSize),
        };
      });
    },

    acceptQuest(accountId, questId) {
      if (!validId(accountId) || !validId(questId)) return { ok: false, code: 'INVALID_REQUEST' };
      const quest = questsCatalog.byId.get(questId);
      if (!quest) return { ok: false, code: 'QUEST_NOT_FOUND' };

      return store.runBetaTransaction((db) => {
        // Enforce Security Probation atomically inside the same SQLite transaction!
        const probation = db.prepare(
          `SELECT 1 FROM local_security_probation WHERE account_id = ? AND status = 'ACTIVE'`,
        ).get(accountId);
        if (probation) return { ok: false, code: 'SECURITY_PROBATION_ACTIVE' };

        const existing = db.prepare(
          `SELECT * FROM beta_quest_states WHERE account_id = ? AND quest_id = ?`,
        ).get(accountId, questId);
        if (existing) {
          if (existing.status === 'CLAIMED') return { ok: false, code: 'QUEST_ALREADY_CLAIMED' };
          return {
            ok: true,
            replayed: true,
            quest: {
              ...quest,
              status: existing.status,
              progress: existing.progress,
              accepted_at: existing.accepted_at,
              completed_at: existing.completed_at,
              claimed_at: existing.claimed_at,
            },
          };
        }
        const now = new Date().toISOString();
        db.prepare(`INSERT INTO beta_quest_states(
          account_id, quest_id, status, progress, accepted_at, completed_at, claimed_at
        ) VALUES (?, ?, 'ACTIVE', 0, ?, NULL, NULL)`).run(accountId, questId, now);
        return {
          ok: true,
          replayed: false,
          quest: {
            ...quest,
            status: 'ACTIVE',
            progress: 0,
            accepted_at: now,
            completed_at: null,
            claimed_at: null,
          },
        };
      });
    },

    progressQuest(accountId, questId, body = {}) {
      if (!validId(accountId) || !validId(questId)) return { ok: false, code: 'INVALID_REQUEST' };
      const quest = questsCatalog.byId.get(questId);
      if (!quest) return { ok: false, code: 'QUEST_NOT_FOUND' };
      const delta = body?.delta === undefined ? 1 : Number(body.delta);
      const complete = body?.complete === true;
      if (!Number.isSafeInteger(delta) || delta < 1 || delta > 1000) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }

      return store.runBetaTransaction((db) => {
        const existing = db.prepare(
          `SELECT * FROM beta_quest_states WHERE account_id = ? AND quest_id = ?`,
        ).get(accountId, questId);
        if (!existing) return { ok: false, code: 'QUEST_NOT_ACTIVE' };
        if (existing.status === 'CLAIMED') return { ok: false, code: 'QUEST_ALREADY_CLAIMED' };

        const nextProgress = complete
          ? quest.required_count
          : Math.min(quest.required_count, existing.progress + delta);
        const now = new Date().toISOString();
        const nextStatus = nextProgress >= quest.required_count ? 'COMPLETED' : 'ACTIVE';
        const completedAt = nextStatus === 'COMPLETED' ? (existing.completed_at ?? now) : null;
        db.prepare(`UPDATE beta_quest_states
          SET status = ?, progress = ?, completed_at = ?
          WHERE account_id = ? AND quest_id = ?`).run(nextStatus, nextProgress, completedAt, accountId, questId);
        return {
          ok: true,
          quest: {
            ...quest,
            status: nextStatus,
            progress: nextProgress,
            accepted_at: existing.accepted_at,
            completed_at: completedAt,
            claimed_at: existing.claimed_at,
          },
        };
      });
    },

    claimQuest(accountId, questId) {
      if (!validId(accountId) || !validId(questId)) return { ok: false, code: 'INVALID_REQUEST' };
      const quest = questsCatalog.byId.get(questId);
      if (!quest) return { ok: false, code: 'QUEST_NOT_FOUND' };

      try {
        return store.runBetaTransaction((db) => {
        const existing = db.prepare(
          `SELECT * FROM beta_quest_states WHERE account_id = ? AND quest_id = ?`,
        ).get(accountId, questId);
        if (!existing) return { ok: false, code: 'QUEST_NOT_ACTIVE' };
        if (existing.status === 'CLAIMED') return { ok: false, code: 'QUEST_ALREADY_CLAIMED' };

        let status = existing.status;
        if (status === 'ACTIVE') {
          // Check durable raid extractions for this map as authoritative auto-completion evidence
          const extractions = db.prepare(`SELECT COUNT(*) AS count FROM local_extractions e
            JOIN local_admissions a ON a.raid_instance_id = e.raid_instance_id AND a.participant_id = e.participant_id
            WHERE e.account_id = ? AND a.map_id = ?`).get(accountId, quest.map_id).count;
          if (extractions >= quest.required_count) {
            status = 'COMPLETED';
          }
        }
        if (status !== 'COMPLETED') {
          return { ok: false, code: 'QUEST_NOT_COMPLETED' };
        }

        const now = new Date().toISOString();
        const grantedItems = [];
        for (const rewardItem of quest.rewards.items) {
          const granted = insertStashItem(db, {
            accountId,
            definitionId: rewardItem.definition_id,
            quantity: rewardItem.quantity,
            source: 'QuestReward',
            metadata: { questId },
          });
          if (!granted.ok) {
            const err = new Error('stash capacity exceeded');
            err.betaResult = granted;
            throw err;
          }
          grantedItems.push(granted.item);
        }

        const wallet = ensureWalletRow(db, accountId);
        const nextBalance = wallet.credits + quest.rewards.credits;
        const nextXp = wallet.xp + quest.rewards.xp;
        const nextPlaySeconds = wallet.play_seconds + 300;
        db.prepare('UPDATE beta_wallets SET credits = ?, xp = ?, play_seconds = ?, updated_at = ? WHERE account_id = ?')
          .run(nextBalance, nextXp, nextPlaySeconds, now, accountId);
        const txId = recordEconomyTx(db, {
          accountId,
          kind: 'QUEST_REWARD',
          deltaCredits: quest.rewards.credits,
          balanceAfter: nextBalance,
          referenceId: questId,
        });

        ensureFactionRows(db, accountId);
        db.prepare(`UPDATE beta_faction_standing
          SET reputation = reputation + ?, updated_at = ?
          WHERE account_id = ? AND faction_id = ?`)
          .run(quest.rewards.standing, now, accountId, quest.faction_id);
        const factionRow = db.prepare(
          `SELECT reputation FROM beta_faction_standing WHERE account_id = ? AND faction_id = ?`,
        ).get(accountId, quest.faction_id);

        db.prepare(`UPDATE beta_quest_states
          SET status = 'CLAIMED', progress = ?, completed_at = COALESCE(completed_at, ?), claimed_at = ?
          WHERE account_id = ? AND quest_id = ?`).run(quest.required_count, now, now, accountId, questId);

        const tierInfo = factionTierForReputation(factionRow.reputation);
        return {
          ok: true,
          transaction_id: txId,
          quest_id: questId,
          status: 'CLAIMED',
          rewards_granted: {
            xp: quest.rewards.xp,
            credits: quest.rewards.credits,
            faction_id: quest.faction_id,
            standing: quest.rewards.standing,
            new_reputation: factionRow.reputation,
            new_faction_tier: tierInfo.tier,
            items: grantedItems,
          },
          wallet: formatWallet({
            ...wallet,
            credits: nextBalance,
            xp: nextXp,
            play_seconds: nextPlaySeconds,
            updated_at: now,
          }),
        };
      });
      } catch (err) {
        if (err?.betaResult) return err.betaResult;
        throw err;
      }
    },

    // ---------------- Matchmaking & Dedicated Server Allocation ----------------
    enqueueMatchmaking(accountId, characterId, body = {}) {
      if (!validId(accountId) || !validId(characterId) || !isRecord(body)) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const mapId = body.map_id;
      if (!validId(mapId ?? '') || !supportedMapIds.includes(mapId)) {
        return { ok: false, code: 'RAID_NOT_CONFIGURED' };
      }
      const region = typeof body.region === 'string' && body.region.trim() ? body.region.trim().slice(0, 64) : 'local-loopback';
      const partyMembers = Array.isArray(body.party_members)
        ? body.party_members.filter((m) => validId(m)).slice(0, 3)
        : [];
      const idempotencyKey = validId(body.idempotency_key ?? '') ? body.idempotency_key : `mm_${randomUUID()}`;
      const sessionId = `sess_${randomUUID()}`;

      // Create queue ticket and allocate via real services/matchmaking
      const mmServer = provisionReadyServer(mapId);
      const roster = [
        { accountId, characterId, sessionId, readiness: 'READY' },
        ...partyMembers.map((memberId, index) => ({
          accountId: memberId,
          characterId: `char_${memberId}`,
          sessionId: `sess_${memberId}_${index + 1}`,
          readiness: 'READY',
        })),
      ];
      const partyId = roster.length > 1 ? `party_${randomUUID()}` : null;

      let mmTicket;
      let allocation = null;
      try {
        // Cancel any lingering in-memory ticket for this account in local single-player mode so re-queuing works smoothly
        mmTicket = matchmaking.queue.createTicket({
          schemaVersion: MATCHMAKING_SCHEMA_VERSION,
          idempotencyKey,
          requesterAccountId: accountId,
          requesterCharacterId: characterId,
          ...(partyId ? { partyId, partyLeaderAccountId: accountId } : {}),
          raidConfigVersion: mapId,
          roster,
        });
        const allocated = matchmaking.allocations.allocate({
          schemaVersion: MATCHMAKING_SCHEMA_VERSION,
          queueTicketId: mmTicket.queueTicketId,
          matchmakingPolicyVersion: 'beta-live-v1',
          idempotencyKey: `alloc_${mmTicket.queueTicketId}`,
        });
        matchmaking.allocations.acceptAllocation({
          allocationId: allocated.allocationId,
          serverId: mmServer.serverId,
          credential: serverCredential,
          leaseVersion: mmServer.leaseVersion,
        });
        const grant = matchmaking.allocations.issueAdmissionGrant({
          allocationId: allocated.allocationId,
          accountId,
          sessionId,
        });
        // Release allocation tracking in-memory once grant is issued in local loopback so player can queue another raid later
        matchmaking.allocations.releaseAllocation({
          allocationId: allocated.allocationId,
          reason: 'HANDED_OFF_TO_LOCAL_SESSION',
          idempotencyKey: `release_${allocated.allocationId}`,
        });
        allocation = {
          allocation_id: allocated.allocationId,
          server_id: mmServer.serverId,
          endpoint: grant.endpoint ?? mmServer.endpoint,
          mode: dedicatedServerMode ? 'dedicated-server' : 'local-listen-server',
          map_id: mapId,
          raid_id: mapId,
          admission_grant: grant.token,
          expires_at: grant.expiresAt,
        };
      } catch (error) {
        return { ok: false, code: error?.code ?? 'MATCHMAKING_UNAVAILABLE' };
      }

      return store.runBetaTransaction((db) => {
        const now = new Date().toISOString();
        const status = allocation ? 'ALLOCATED' : 'QUEUED';
        db.prepare(`INSERT INTO beta_matchmaking_tickets(
          ticket_id, account_id, character_id, map_id, region,
          party_members_json, status, allocation_json, created_at, updated_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
          mmTicket.queueTicketId,
          accountId,
          characterId,
          mapId,
          region,
          JSON.stringify(partyMembers),
          status,
          allocation ? JSON.stringify(allocation) : null,
          now,
          now,
        );
        return {
          ok: true,
          ticket: {
            ticket_id: mmTicket.queueTicketId,
            account_id: accountId,
            character_id: characterId,
            map_id: mapId,
            region,
            party_members: partyMembers,
            status,
            allocation,
            created_at: now,
            updated_at: now,
          },
        };
      });
    },

    getMatchmakingTicket(accountId, ticketId) {
      if (!validId(accountId) || !validId(ticketId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaRead((db) => {
        const row = db.prepare('SELECT * FROM beta_matchmaking_tickets WHERE ticket_id = ?').get(ticketId);
        if (!row || row.account_id !== accountId) return { ok: false, code: 'TICKET_NOT_FOUND' };
        return {
          ok: true,
          ticket: {
            ticket_id: row.ticket_id,
            account_id: row.account_id,
            character_id: row.character_id,
            map_id: row.map_id,
            region: row.region,
            party_members: JSON.parse(row.party_members_json),
            status: row.status,
            allocation: row.allocation_json ? JSON.parse(row.allocation_json) : null,
            created_at: row.created_at,
            updated_at: row.updated_at,
          },
        };
      });
    },

    listMatchmakingTickets(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaRead((db) => {
        const rows = db.prepare(`SELECT * FROM beta_matchmaking_tickets
          WHERE account_id = ? ORDER BY created_at DESC LIMIT 20`).all(accountId);
        const tickets = rows.map((row) => ({
          ticket_id: row.ticket_id,
          account_id: row.account_id,
          character_id: row.character_id,
          map_id: row.map_id,
          region: row.region,
          party_members: JSON.parse(row.party_members_json),
          status: row.status,
          allocation: row.allocation_json ? JSON.parse(row.allocation_json) : null,
          created_at: row.created_at,
          updated_at: row.updated_at,
        }));
        return { ok: true, account_id: accountId, active_ticket: tickets.find((t) => t.status !== 'CANCELLED') ?? null, tickets };
      });
    },

    cancelMatchmakingTicket(accountId, ticketId) {
      if (!validId(accountId) || !validId(ticketId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        const row = db.prepare('SELECT * FROM beta_matchmaking_tickets WHERE ticket_id = ?').get(ticketId);
        if (!row || row.account_id !== accountId) return { ok: false, code: 'TICKET_NOT_FOUND' };
        try {
          matchmaking.queue.cancelTicket({
            queueTicketId: ticketId,
            requesterAccountId: accountId,
            idempotencyKey: `cancel_${ticketId}`,
          });
        } catch {
          // Ticket may already be allocated/released in-memory; durable row still transitions cleanly
        }
        const now = new Date().toISOString();
        db.prepare(`UPDATE beta_matchmaking_tickets SET status = 'CANCELLED', updated_at = ?
          WHERE ticket_id = ? AND account_id = ?`).run(now, ticketId, accountId);
        return {
          ok: true,
          ticket_id: ticketId,
          status: 'CANCELLED',
          updated_at: now,
        };
      });
    },

    // ---------------- Social (Friends & Guilds) ----------------
    getSocialOverview(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaRead((db) => {
        const friends = db.prepare(`SELECT friend_account_id, display_name, status, party_invite_state,
          created_at, updated_at FROM beta_social_friends WHERE account_id = ? ORDER BY display_name ASC`)
          .all(accountId);
        const guildRows = db.prepare(`SELECT g.guild_id, g.name, g.tag, g.owner_account_id, g.created_at, m.role
          FROM beta_social_guilds g
          JOIN beta_social_guild_members m ON m.guild_id = g.guild_id
          WHERE m.account_id = ? ORDER BY g.created_at ASC`).all(accountId);
        const guilds = guildRows.map((g) => ({
          ...g,
          members: db.prepare(`SELECT account_id, role, joined_at FROM beta_social_guild_members
            WHERE guild_id = ? ORDER BY joined_at ASC`).all(g.guild_id),
        }));
        return {
          ok: true,
          account_id: accountId,
          friends: friends.filter((f) => f.status === 'ACCEPTED'),
          pending_requests: friends.filter((f) => f.status === 'PENDING'),
          party_invites: friends.filter((f) => f.party_invite_state !== 'NONE'),
          guilds,
        };
      });
    },

    addFriend(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !validId(body.friend_account_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      if (body.friend_account_id === accountId) return { ok: false, code: 'CANNOT_ADD_SELF' };
      const displayName = typeof body.display_name === 'string' && body.display_name.trim()
        ? body.display_name.trim().slice(0, 64)
        : body.friend_account_id;
      const partyInviteState = body.party_invite === true ? 'INVITED' : 'NONE';
      return store.runBetaTransaction((db) => {
        const now = new Date().toISOString();
        db.prepare(`INSERT INTO beta_social_friends(
          account_id, friend_account_id, display_name, status, party_invite_state, created_at, updated_at
        ) VALUES (?, ?, ?, 'ACCEPTED', ?, ?, ?)
        ON CONFLICT(account_id, friend_account_id) DO UPDATE SET
          display_name = excluded.display_name,
          status = 'ACCEPTED',
          party_invite_state = excluded.party_invite_state,
          updated_at = excluded.updated_at`).run(
          accountId, body.friend_account_id, displayName, partyInviteState, now, now,
        );
        return {
          ok: true,
          friend: {
            friend_account_id: body.friend_account_id,
            display_name: displayName,
            status: 'ACCEPTED',
            party_invite_state: partyInviteState,
            updated_at: now,
          },
        };
      });
    },

    removeFriend(accountId, friendAccountId) {
      if (!validId(accountId) || !validId(friendAccountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        const result = db.prepare(`DELETE FROM beta_social_friends
          WHERE account_id = ? AND friend_account_id = ?`).run(accountId, friendAccountId);
        if (Number(result.changes) === 0) return { ok: false, code: 'NOT_FOUND_OR_HIDDEN' };
        return { ok: true, removed_account_id: friendAccountId };
      });
    },

    createGuild(accountId, body) {
      if (!validId(accountId) || !isRecord(body)
        || typeof body.name !== 'string' || body.name.trim().length < 3 || body.name.trim().length > 48) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const name = body.name.trim();
      const tag = typeof body.tag === 'string' && body.tag.trim().length >= 2 && body.tag.trim().length <= 6
        ? body.tag.trim().toUpperCase()
        : name.replace(/[^A-Za-z0-9]/g, '').slice(0, 4).toUpperCase() || 'SHIP';

      return store.runBetaTransaction((db) => {
        if (db.prepare('SELECT 1 FROM beta_social_guilds WHERE lower(name) = lower(?)').get(name)) {
          return { ok: false, code: 'GUILD_NAME_TAKEN' };
        }
        const guildId = `guild_${randomUUID()}`;
        const now = new Date().toISOString();
        db.prepare(`INSERT INTO beta_social_guilds(guild_id, name, tag, owner_account_id, created_at)
          VALUES (?, ?, ?, ?, ?)`).run(guildId, name, tag, accountId, now);
        db.prepare(`INSERT INTO beta_social_guild_members(guild_id, account_id, role, joined_at)
          VALUES (?, ?, 'OWNER', ?)`).run(guildId, accountId, now);
        return {
          ok: true,
          guild: {
            guild_id: guildId,
            name,
            tag,
            owner_account_id: accountId,
            created_at: now,
            members: [{ account_id: accountId, role: 'OWNER', joined_at: now }],
          },
        };
      });
    },

    addGuildMember(accountId, guildId, body) {
      if (!validId(accountId) || !validId(guildId) || !isRecord(body) || !validId(body.member_account_id ?? '')) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const role = ['OFFICER', 'MEMBER'].includes(body.role) ? body.role : 'MEMBER';
      return store.runBetaTransaction((db) => {
        const guild = db.prepare('SELECT * FROM beta_social_guilds WHERE guild_id = ?').get(guildId);
        if (!guild) return { ok: false, code: 'NOT_FOUND_OR_HIDDEN' };
        const actor = db.prepare(`SELECT role FROM beta_social_guild_members
          WHERE guild_id = ? AND account_id = ?`).get(guildId, accountId);
        if (!actor || !['OWNER', 'OFFICER'].includes(actor.role)) {
          return { ok: false, code: 'FORBIDDEN' };
        }
        const now = new Date().toISOString();
        db.prepare(`INSERT INTO beta_social_guild_members(guild_id, account_id, role, joined_at)
          VALUES (?, ?, ?, ?)
          ON CONFLICT(guild_id, account_id) DO UPDATE SET role = excluded.role`)
          .run(guildId, body.member_account_id, role, now);
        const members = db.prepare(`SELECT account_id, role, joined_at FROM beta_social_guild_members
          WHERE guild_id = ? ORDER BY joined_at ASC`).all(guildId);
        return {
          ok: true,
          guild_id: guildId,
          added_member: { account_id: body.member_account_id, role, joined_at: now },
          members,
        };
      });
    },

    // ---------------- Voice Channels ----------------
    getVoiceSession(accountId) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      return store.runBetaTransaction((db) => {
        let row = db.prepare('SELECT * FROM beta_voice_sessions WHERE account_id = ?').get(accountId);
        const controls = getOrCreateVoiceControls(accountId);
        if (!row) {
          const now = new Date().toISOString();
          const token = signVoiceToken(accountId, 'proximity', now);
          const snap = controls.snapshot();
          db.prepare(`INSERT INTO beta_voice_sessions(
            account_id, channel, channel_token, self_muted, deafened, push_to_talk, controls_state, updated_at
          ) VALUES (?, 'proximity', ?, 1, 0, 0, ?, ?)`).run(accountId, token, snap.state, now);
          row = db.prepare('SELECT * FROM beta_voice_sessions WHERE account_id = ?').get(accountId);
        }
        return {
          ok: true,
          account_id: accountId,
          channel: row.channel,
          channel_token: row.channel_token,
          self_muted: row.self_muted === 1,
          deafened: row.deafened === 1,
          push_to_talk: row.push_to_talk === 1,
          controls: controls.snapshot(),
          available_channels: [...VOICE_CHANNELS],
          updated_at: row.updated_at,
        };
      });
    },

    updateVoiceChannel(accountId, body) {
      if (!validId(accountId) || !isRecord(body) || !VOICE_CHANNELS.has(body.channel)) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const controls = getOrCreateVoiceControls(accountId);
      const selfMuted = body.channel === 'muted'
        ? true
        : typeof body.self_muted === 'boolean' ? body.self_muted : false;
      const deafened = typeof body.deafened === 'boolean' ? body.deafened : false;
      const pushToTalk = typeof body.push_to_talk === 'boolean' ? body.push_to_talk : false;

      if (body.channel === 'muted') {
        controls.leave();
      } else {
        controls.join({ ok: true, transport: 'UNAVAILABLE' }, true);
      }
      controls.setSelfMuted(selfMuted);
      controls.setDeafened(deafened);
      controls.setDeviceGranted(true);
      controls.setSendConsent(!selfMuted);
      controls.setReceiveConsent(!deafened);
      controls.setPushToTalk(pushToTalk);
      const snap = controls.snapshot();

      return store.runBetaTransaction((db) => {
        const now = new Date().toISOString();
        const token = signVoiceToken(accountId, body.channel, now);
        db.prepare(`INSERT INTO beta_voice_sessions(
          account_id, channel, channel_token, self_muted, deafened, push_to_talk, controls_state, updated_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(account_id) DO UPDATE SET
          channel = excluded.channel,
          channel_token = excluded.channel_token,
          self_muted = excluded.self_muted,
          deafened = excluded.deafened,
          push_to_talk = excluded.push_to_talk,
          controls_state = excluded.controls_state,
          updated_at = excluded.updated_at`).run(
          accountId,
          body.channel,
          token,
          selfMuted ? 1 : 0,
          deafened ? 1 : 0,
          snap.pushToTalk ? 1 : 0,
          snap.state,
          now,
        );
        return {
          ok: true,
          account_id: accountId,
          channel: body.channel,
          channel_token: token,
          self_muted: selfMuted,
          deafened,
          push_to_talk: snap.pushToTalk,
          controls: snap,
          updated_at: now,
        };
      });
    },

    // ---------------- World Bosses, Dynamic Events & Telemetry ----------------
    getWorldBosses(query = {}) {
      const mapId = typeof query.map_id === 'string' ? query.map_id.trim() : '';
      const bosses = mapId
        ? bossesCatalog.list.filter((b) => b.map_id === mapId)
        : bossesCatalog.list;
      return {
        ok: true,
        total_bosses: bosses.length,
        bosses,
      };
    },

    getWorldEvents(query = {}) {
      const mapId = typeof query.map_id === 'string' ? query.map_id.trim() : '';
      const events = mapId
        ? eventsCatalog.filter((ev) => ev.map_id === mapId)
        : eventsCatalog;
      return {
        ok: true,
        total_events: events.length,
        events,
      };
    },

    ingestTelemetryEvents(accountId, body) {
      if (!validId(accountId) || !isRecord(body)) return { ok: false, code: 'INVALID_REQUEST' };
      const rawEvents = Array.isArray(body.events)
        ? body.events
        : typeof body.event_type === 'string' ? [body] : null;
      if (!rawEvents || rawEvents.length === 0 || rawEvents.length > 100) {
        return { ok: false, code: 'INVALID_REQUEST' };
      }
      const normalized = [];
      for (const ev of rawEvents) {
        if (!isRecord(ev) || typeof ev.event_type !== 'string' || !ev.event_type.trim()
          || ev.event_type.length > 128) {
          return { ok: false, code: 'INVALID_REQUEST' };
        }
        const severity = typeof ev.severity === 'string' && TELEMETRY_SEVERITIES.has(ev.severity.toLowerCase())
          ? ev.severity.toLowerCase()
          : 'info';
        const mapId = validId(ev.map_id ?? '') ? ev.map_id : null;
        const payload = isRecord(ev.payload) ? ev.payload : {};
        const clientTimestamp = typeof ev.timestamp === 'string' && Number.isFinite(Date.parse(ev.timestamp))
          ? ev.timestamp
          : null;
        normalized.push({
          event_id: validId(ev.event_id ?? '') ? ev.event_id : `tel_${randomUUID()}`,
          event_type: ev.event_type.trim(),
          severity,
          map_id: mapId,
          payload_json: JSON.stringify(payload),
          client_timestamp: clientTimestamp,
        });
      }
      return store.runBetaTransaction((db) => {
        const now = new Date().toISOString();
        const insert = db.prepare(`INSERT OR IGNORE INTO beta_telemetry_events(
          event_id, account_id, event_type, severity, map_id, payload_json, client_timestamp, received_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?)`);
        for (const ev of normalized) {
          insert.run(
            ev.event_id,
            accountId,
            ev.event_type,
            ev.severity,
            ev.map_id,
            ev.payload_json,
            ev.client_timestamp,
            now,
          );
        }
        return {
          ok: true,
          accepted_count: normalized.length,
          event_ids: normalized.map((ev) => ev.event_id),
          received_at: now,
        };
      });
    },

    getTelemetrySummary(accountId, query = {}) {
      if (!validId(accountId)) return { ok: false, code: 'INVALID_REQUEST' };
      const mapId = typeof query.map_id === 'string' && validId(query.map_id) ? query.map_id : null;
      return store.runBetaRead((db) => {
        const rows = mapId
          ? db.prepare(`SELECT event_id, event_type, severity, map_id, payload_json, client_timestamp, received_at
            FROM beta_telemetry_events WHERE account_id = ? AND map_id = ? ORDER BY received_at DESC LIMIT 500`)
            .all(accountId, mapId)
          : db.prepare(`SELECT event_id, event_type, severity, map_id, payload_json, client_timestamp, received_at
            FROM beta_telemetry_events WHERE account_id = ? ORDER BY received_at DESC LIMIT 500`)
            .all(accountId);
        const byType = {};
        const bySeverity = { info: 0, warn: 0, error: 0, crash: 0 };
        for (const row of rows) {
          byType[row.event_type] = (byType[row.event_type] ?? 0) + 1;
          bySeverity[row.severity] = (bySeverity[row.severity] ?? 0) + 1;
        }
        return {
          ok: true,
          account_id: accountId,
          total_events: rows.length,
          crash_count: bySeverity.crash,
          error_count: bySeverity.error,
          by_type: byType,
          by_severity: bySeverity,
          recent_events: rows.slice(0, 20).map((row) => ({
            event_id: row.event_id,
            event_type: row.event_type,
            severity: row.severity,
            map_id: row.map_id,
            payload: JSON.parse(row.payload_json),
            client_timestamp: row.client_timestamp,
            received_at: row.received_at,
          })),
        };
      });
    },
  });
}

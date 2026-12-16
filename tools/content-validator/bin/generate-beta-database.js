#!/usr/bin/env node
import { createHash } from 'node:crypto';
import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const GAME_DIR = join(ROOT, 'content', 'game');
const DB_DIR = join(GAME_DIR, 'database');
const BOSS_PATH = join(GAME_DIR, 'bosses', 'shipboard-boss-roster.json');
const EVENTS_PATH = join(GAME_DIR, 'shipboard-events.json');
const CATALOG_PATH = join(GAME_DIR, 'shipboard-catalog.json');
const LOCAL_RAIDS_PATH = join(ROOT, 'Config', 'local-raids.json');

// Deterministic Mulberry32 PRNG for reproducible content generation.
function createRng(seed) {
  let state = seed >>> 0;
  return () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = Math.imul(state ^ (state >>> 15), 1 | state);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

const rng = createRng(0x50524f58); // "PROX"
const pick = (arr) => arr[Math.floor(rng() * arr.length)];
const round2 = (n) => Math.round(n * 100) / 100;
const slug = (text) => text.toLowerCase().replace(/[^a-z0-9]+/g, '_').replace(/^_|_$/g, '');

const MAPS = [
  { map_id: 'ship_maintenance_bay', name: 'Maintenance Bay', package: '/Game/ShipLayouts/Maps/L_MaintenanceBayRaid', phase: 'beginning', tier_min: 1, tier_max: 2, faction_id: 'faction.engineering_guild' },
  { map_id: 'ship_transit_concourse', name: 'Transit Concourse', package: '/Game/ShipLayouts/Maps/L_TransitConcourseRaid', phase: 'beginning', tier_min: 1, tier_max: 2, faction_id: 'faction.transit_authority' },
  { map_id: 'ship_reclamation_plant', name: 'Reclamation Plant', package: '/Game/ShipLayouts/Maps/L_ReclamationPlantRaid', phase: 'beginning', tier_min: 1, tier_max: 3, faction_id: 'faction.reclamation_union' },
  { map_id: 'ship_hydroponics_ring', name: 'Hydroponics Ring', package: '/Game/ShipLayouts/Maps/L_HydroponicsRingRaid', phase: 'beginning', tier_min: 2, tier_max: 3, faction_id: 'faction.hydroponics_collective' },
  { map_id: 'ship_cargo_spine', name: 'Cargo Spine', package: '/Game/ShipLayouts/Maps/L_CargoSpineRaid', phase: 'mid_game', tier_min: 2, tier_max: 4, faction_id: 'faction.deep_keel_salvagers' },
  { map_id: 'ship_hab_terrace', name: 'Habitat Terrace', package: '/Game/ShipLayouts/Maps/L_HabTerraceRaid', phase: 'mid_game', tier_min: 3, tier_max: 4, faction_id: 'faction.free_scavengers' },
  { map_id: 'ship_medbay_quarantine', name: 'Medbay Quarantine', package: '/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid', phase: 'mid_game', tier_min: 3, tier_max: 5, faction_id: 'faction.medical_corps' },
  { map_id: 'ship_agronomy_vault', name: 'Agronomy Vault', package: '/Game/ShipLayouts/Maps/L_AgronomyVaultRaid', phase: 'mid_game', tier_min: 3, tier_max: 5, faction_id: 'faction.quartermaster_syndicate' },
  { map_id: 'ship_reactor_annulus', name: 'Reactor Annulus', package: '/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid', phase: 'end_game', tier_min: 4, tier_max: 6, faction_id: 'faction.astrogation_order' },
  { map_id: 'ship_security_citadel', name: 'Security Citadel', package: '/Game/ShipLayouts/Maps/L_SecurityCitadelRaid', phase: 'end_game', tier_min: 4, tier_max: 6, faction_id: 'faction.hull_security_directorate' },
  { map_id: 'ship_cryo_vaults', name: 'Cryo Vaults', package: '/Game/ShipLayouts/Maps/L_CryoVaultsRaid', phase: 'end_game', tier_min: 5, tier_max: 6, faction_id: 'faction.cryo_stewardship' },
  { map_id: 'ship_command_deck', name: 'Command Deck', package: '/Game/ShipLayouts/Maps/L_CommandDeckRaid', phase: 'end_game', tier_min: 5, tier_max: 6, faction_id: 'faction.command_cadre' },
];

const RARITIES = [
  { id: 'common', weight: 46, value_mult: 1.0 },
  { id: 'uncommon', weight: 28, value_mult: 1.6 },
  { id: 'rare', weight: 15, value_mult: 2.7 },
  { id: 'epic', weight: 7.5, value_mult: 4.5 },
  { id: 'legendary', weight: 2.8, value_mult: 8.0 },
  { id: 'prototype', weight: 0.7, value_mult: 14.0 },
];

function rarityForTier(tier, index = 0) {
  if (tier === 1) return index % 4 === 0 ? 'uncommon' : 'common';
  if (tier === 2) return index % 5 === 0 ? 'rare' : index % 2 === 0 ? 'uncommon' : 'common';
  if (tier === 3) return index % 6 === 0 ? 'epic' : index % 2 === 0 ? 'rare' : 'uncommon';
  if (tier === 4) return index % 7 === 0 ? 'legendary' : index % 2 === 0 ? 'epic' : 'rare';
  if (tier === 5) return index % 8 === 0 ? 'prototype' : index % 3 === 0 ? 'legendary' : 'epic';
  return index % 4 === 0 ? 'prototype' : 'legendary';
}

const RARITY_MULT = Object.fromEntries(RARITIES.map((r) => [r.id, r.value_mult]));

// ============================================================================
// 1. FACTIONS (12)
// ============================================================================
const FACTION_SEEDS = [
  { id: 'faction.engineering_guild', name: 'Engineering Guild', code: 'ENG', home: 'ship_maintenance_bay', trader: 'Chief Fabricator Marek Solis', ethos: 'Preserve hull integrity, machine tolerances, and closed-loop fabrication above deck politics.', allies: ['faction.reclamation_union', 'faction.astrogation_order'], rivals: ['faction.free_scavengers'] },
  { id: 'faction.hull_security_directorate', name: 'Hull Security Directorate', code: 'HSD', home: 'ship_security_citadel', trader: 'Armorer Sgt. Kellen Pryce', ethos: 'Enforce shipboard martial law, bulkhead curfews, and munitions custody across every ring.', allies: ['faction.command_cadre', 'faction.transit_authority'], rivals: ['faction.free_scavengers', 'faction.deep_keel_salvagers'] },
  { id: 'faction.hydroponics_collective', name: 'Hydroponics Collective', code: 'HYD', home: 'ship_hydroponics_ring', trader: 'Agronomist Lin Chao', ethos: 'Guard atmospheric oxygenation, cultivar biodiversity, and caloric rationing for the final century of transit.', allies: ['faction.medical_corps', 'faction.reclamation_union'], rivals: ['faction.quartermaster_syndicate'] },
  { id: 'faction.transit_authority', name: 'Transit Authority', code: 'TRN', home: 'ship_transit_concourse', trader: 'Dispatcher Nola Senn', ethos: 'Keep mag-rail trams, pressure locks, and cargo manifests moving on strict chronometer schedules.', allies: ['faction.hull_security_directorate', 'faction.engineering_guild'], rivals: ['faction.deep_keel_salvagers'] },
  { id: 'faction.cryo_stewardship', name: 'Cryo Stewardship', code: 'CRY', home: 'ship_cryo_vaults', trader: 'Curator Elene Maris', ethos: 'Protect the 40,000 suspended colonists and pre-launch Terran archives from thermal drift and tampering.', allies: ['faction.medical_corps', 'faction.astrogation_order'], rivals: ['faction.quartermaster_syndicate'] },
  { id: 'faction.medical_corps', name: 'Medical Corps', code: 'MED', home: 'ship_medbay_quarantine', trader: 'Dr. Aris Okafor', ethos: 'Contain shipboard pathogens, maintain surgical supply chains, and keep crews radiation-free.', allies: ['faction.hydroponics_collective', 'faction.cryo_stewardship'], rivals: ['faction.free_scavengers'] },
  { id: 'faction.reclamation_union', name: 'Reclamation Union', code: 'REC', home: 'ship_reclamation_plant', trader: 'Steward Toma Vek', ethos: 'Every gram of alloy, lithium, and greywater on the generation ship must cycle back into the hull.', allies: ['faction.engineering_guild', 'faction.hydroponics_collective'], rivals: ['faction.command_cadre'] },
  { id: 'faction.free_scavengers', name: 'Free Scavengers', code: 'FSC', home: 'ship_hab_terrace', trader: 'Fixer Sira Kael', ethos: 'Off-manifest salvage and unrationed barter keep the lower terraces alive when Command locks the valves.', allies: ['faction.deep_keel_salvagers', 'faction.quartermaster_syndicate'], rivals: ['faction.hull_security_directorate', 'faction.command_cadre'] },
  { id: 'faction.command_cadre', name: 'Command Cadre', code: 'CMD', home: 'ship_command_deck', trader: 'Adjutant Corvus Hale', ethos: 'Uphold mission continuity to Proxima Centauri b at any human or material cost.', allies: ['faction.hull_security_directorate', 'faction.astrogation_order'], rivals: ['faction.free_scavengers', 'faction.reclamation_union'] },
  { id: 'faction.quartermaster_syndicate', name: 'Quartermaster Syndicate', code: 'QMS', home: 'ship_agronomy_vault', trader: 'Factor Dorian Bell', ethos: 'Control sealed seed banks, bonded lockers, and inter-deck credit clearinghouses.', allies: ['faction.free_scavengers', 'faction.transit_authority'], rivals: ['faction.hydroponics_collective', 'faction.cryo_stewardship'] },
  { id: 'faction.astrogation_order', name: 'Astrogation Order', code: 'AST', home: 'ship_reactor_annulus', trader: 'Navigator Vespera Cho', ethos: 'Maintain deuterium fusion burn telemetry, relativistic shielding, and deceleration trajectory locks.', allies: ['faction.command_cadre', 'faction.engineering_guild', 'faction.cryo_stewardship'], rivals: ['faction.deep_keel_salvagers'] },
  { id: 'faction.deep_keel_salvagers', name: 'Deep-Keel Salvagers', code: 'DKS', home: 'ship_cargo_spine', trader: 'Rigger-Lead Garret Hoyle', ethos: 'Cut through collapsed truss sections and zero-g freight containers others refuse to enter.', allies: ['faction.free_scavengers', 'faction.reclamation_union'], rivals: ['faction.hull_security_directorate', 'faction.transit_authority'] },
];

const FACTION_IDS = FACTION_SEEDS.map((f) => f.id);

// ============================================================================
// 2. CANONICAL STARTER ITEMS (11) FROM shipboard-catalog.json
// ============================================================================
const shipboardCatalog = JSON.parse(readFileSync(CATALOG_PATH, 'utf8'));

// ============================================================================
// 3. AMMUNITION FAMILIES (320 total ammo items, including canonical captive_bolt_round)
// ============================================================================
const CALIBER_FAMILIES = [
  { key: 'captive_bolt', caliber: '12mm Captive Steel Bolt', weapon_class: 'pneumatic_carbine', base_value: 22, weight: 0.045, stack: 60 },
  { key: 'rail_6mm_sabot', caliber: '6.5mm Ferro-Tungsten Sabot', weapon_class: 'rail_rifle', base_value: 48, weight: 0.022, stack: 60 },
  { key: 'coil_47mm_needle', caliber: '4.7mm Coil Micro-Slug', weapon_class: 'coil_smg', base_value: 28, weight: 0.011, stack: 90 },
  { key: 'flechette_12g', caliber: '12-Gauge Vacuum Flechette', weapon_class: 'flechette_shotgun', base_value: 36, weight: 0.048, stack: 40 },
  { key: 'caseless_556', caliber: '5.56mm Caseless Propellant', weapon_class: 'caseless_carbine', base_value: 32, weight: 0.014, stack: 80 },
  { key: 'zerog_9mm_gyro', caliber: '9mm Gyro-Stabilized Low-Impulse', weapon_class: 'zero_g_sidearm', base_value: 24, weight: 0.013, stack: 80 },
  { key: 'gauss_88mm_dart', caliber: '8.8mm Depleted-Alloy Gauss Dart', weapon_class: 'gauss_marksman', base_value: 74, weight: 0.036, stack: 40 },
  { key: 'plasma_cell_d2', caliber: 'Deuterium-Argon Plasma Cell', weapon_class: 'plasma_cutter', base_value: 88, weight: 0.18, stack: 20 },
  { key: 'bulkhead_762_belt', caliber: '7.62mm Bulkhead Polymer-Cased', weapon_class: 'bulkhead_lmg', base_value: 42, weight: 0.026, stack: 100 },
];

const AMMO_VARIANTS = [
  { code: 'std', label: 'Standard Issue', tier_off: 0, val_mult: 1.0 },
  { code: 'ap', label: 'Armor-Piercing', tier_off: 2, val_mult: 1.7 },
  { code: 'sub', label: 'Subsonic Hull-Safe', tier_off: 1, val_mult: 1.25 },
  { code: 'hp', label: 'Frangible Soft-Point', tier_off: 1, val_mult: 1.2 },
  { code: 'trc', label: 'Telemetry Tracer', tier_off: 1, val_mult: 1.15 },
  { code: 'tung', label: 'Sintered Tungsten Core', tier_off: 3, val_mult: 2.3 },
  { code: 'match', label: 'Match-Grade Precision', tier_off: 2, val_mult: 1.85 },
  { code: 'emp', label: 'Inductive Disruption', tier_off: 3, val_mult: 2.4 },
  { code: 'cryo', label: 'Cryo-Tempered Jacket', tier_off: 3, val_mult: 2.15 },
  { code: 'over', label: 'Overpressure +P', tier_off: 2, val_mult: 1.65 },
  { code: 'shred', label: 'Duplex Fragmentation', tier_off: 2, val_mult: 1.55 },
  { code: 'ceram', label: 'Ceramic-Tipped Penetrator', tier_off: 4, val_mult: 2.9 },
  { code: 'mag', label: 'Ferro-Core Accelerator', tier_off: 3, val_mult: 2.2 },
  { code: 'vac', label: 'Vacuum-Sealed Primer', tier_off: 1, val_mult: 1.3 },
  { code: 'hv', label: 'High-Velocity Sabot', tier_off: 3, val_mult: 2.05 },
  { code: 'lre', label: 'Low-Ricochet Polymer', tier_off: 0, val_mult: 0.95 },
  { code: 'inc', label: 'Thermite-Core Breacher', tier_off: 4, val_mult: 2.8 },
  { code: 'rec', label: 'Reclaimed Yard-Load', tier_off: 0, val_mult: 0.8 },
  { code: 'mil', label: 'Citadel Spec-Grade', tier_off: 4, val_mult: 3.1 },
  { code: 'proto', label: 'Experimental Prototype', tier_off: 5, val_mult: 4.0 },
  { code: 'dpx', label: 'Tandem Penetration', tier_off: 3, val_mult: 2.5 },
  { code: 'sil', label: 'Baffled Whisper-Load', tier_off: 2, val_mult: 1.6 },
  { code: 'carb', label: 'Carbide Core', tier_off: 3, val_mult: 2.35 },
  { code: 'ion', label: 'Ionized Sheath', tier_off: 4, val_mult: 3.25 },
  { code: 'stz', label: 'Fin-Stabilized Long-Rod', tier_off: 4, val_mult: 3.0 },
  { code: 'eco', label: 'Training Ballast', tier_off: 0, val_mult: 0.7 },
  { code: 'hvap', label: 'Hyper-Velocity AP', tier_off: 5, val_mult: 4.2 },
  { code: 'slg', label: 'Heavy Impact Slug', tier_off: 2, val_mult: 1.5 },
  { code: 'rad', label: 'Depleted Isotope Tip', tier_off: 5, val_mult: 4.5 },
  { code: 'flx', label: 'Flux-Coated Rail Round', tier_off: 4, val_mult: 3.15 },
  { code: 'mk2', label: 'Mk.II Improved Charge', tier_off: 1, val_mult: 1.35 },
  { code: 'mk3', label: 'Mk.III Extended Range', tier_off: 2, val_mult: 1.75 },
  { code: 'mk4', label: 'Mk.IV Barrier Blind', tier_off: 3, val_mult: 2.25 },
  { code: 'mk5', label: 'Mk.V Deep-Keel Spec', tier_off: 4, val_mult: 2.95 },
  { code: 'mk6', label: 'Mk.VI Command Issue', tier_off: 5, val_mult: 3.9 },
  { code: 'brz', label: 'Bronze-Alloy Jacket', tier_off: 1, val_mult: 1.2 },
];

const generatedAmmoItems = [];
const primaryAmmoByClass = new Map();
primaryAmmoByClass.set('pneumatic_carbine', 'shipboard.ammo.captive_bolt_round');

for (let cIdx = 0; cIdx < CALIBER_FAMILIES.length; cIdx += 1) {
  const fam = CALIBER_FAMILIES[cIdx];
  const variantsToMake = cIdx < 5 ? 36 : 35; // 5*36 + 4*35 = 320 ammo items!
  for (let vIdx = 0; vIdx < variantsToMake; vIdx += 1) {
    const v = AMMO_VARIANTS[vIdx];
    const id = `proxima.ammo.${fam.key}.${v.code}`;
    if (vIdx === 0 && !primaryAmmoByClass.has(fam.weapon_class)) {
      primaryAmmoByClass.set(fam.weapon_class, id);
    }
    const tier = Math.min(6, Math.max(1, 1 + v.tier_off));
    const rarity = rarityForTier(tier, cIdx + vIdx);
    generatedAmmoItems.push({
      definition_id: id,
      display_name: `${fam.caliber} — ${v.label}`,
      description: `Shipboard-certified ${v.label.toLowerCase()} cartridge in ${fam.caliber} for ${fam.weapon_class.replace(/_/g, ' ')} platforms.`,
      category: 'ammunition',
      rarity,
      base_value_credits: Math.round(fam.base_value * v.val_mult * (1 + (tier - 1) * 0.15)),
      weight_kg: round2(fam.weight),
      max_stack_quantity: fam.stack,
      tier,
      loot_tags: ['ammunition', fam.weapon_class, `tier_${tier}`, rarity],
      source_collection: 'items',
    });
  }
}

// ============================================================================
// 4. WEAPONS (520 total, including shipboard.weapon.pressure_rivet_carbine)
// ============================================================================
const WEAPON_CLASSES = [
  { key: 'pneumatic_carbine', label: 'Pneumatic Rivet Carbine', count: 60, rpm: [75, 160], vel: [260, 410], range: [45, 95], dmg: [24, 52], pen: [14, 38], mag: [6, 16], reload: [1.6, 2.5], ergo: [58, 82], rv: [45, 85], rh: [28, 55], weight: [2.8, 4.1], modes: ['semi'], slots: ['optic', 'underbarrel', 'muzzle', 'stock', 'rail'], base_val: 1800 },
  { key: 'rail_rifle', label: 'Rail Rifle', count: 65, rpm: [240, 520], vel: [980, 1550], range: [160, 340], dmg: [42, 74], pen: [38, 72], mag: [15, 30], reload: [2.1, 3.1], ergo: [42, 70], rv: [55, 115], rh: [30, 68], weight: [4.2, 6.1], modes: ['semi', 'burst'], slots: ['optic', 'thermal_sight', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 9500 },
  { key: 'coil_smg', label: 'Coil SMG', count: 65, rpm: [680, 1050], vel: [480, 690], range: [55, 125], dmg: [19, 34], pen: [18, 46], mag: [24, 50], reload: [1.5, 2.3], ergo: [68, 92], rv: [32, 68], rh: [26, 58], weight: [2.1, 3.2], modes: ['semi', 'auto'], slots: ['optic', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 4600 },
  { key: 'flechette_shotgun', label: 'Flechette Shotgun', count: 55, rpm: [90, 260], vel: [410, 580], range: [25, 65], dmg: [58, 96], pen: [22, 48], mag: [6, 14], reload: [2.4, 3.8], ergo: [48, 74], rv: [95, 155], rh: [55, 92], weight: [3.4, 4.9], modes: ['semi'], slots: ['optic', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 4200 },
  { key: 'caseless_carbine', label: 'Caseless Carbine', count: 65, rpm: [580, 820], vel: [760, 940], range: [110, 230], dmg: [30, 48], pen: [28, 58], mag: [25, 45], reload: [1.8, 2.6], ergo: [56, 84], rv: [46, 90], rh: [30, 64], weight: [2.9, 4.2], modes: ['semi', 'burst', 'auto'], slots: ['optic', 'thermal_sight', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 6200 },
  { key: 'zero_g_sidearm', label: 'Zero-G Sidearm', count: 60, rpm: [320, 560], vel: [340, 470], range: [30, 75], dmg: [22, 40], pen: [16, 42], mag: [12, 24], reload: [1.2, 1.8], ergo: [78, 98], rv: [22, 48], rh: [16, 36], weight: [0.85, 1.45], modes: ['semi'], slots: ['optic', 'muzzle', 'underbarrel', 'magazine', 'rail'], base_val: 2400 },
  { key: 'gauss_marksman', label: 'Gauss Marksman Rifle', count: 55, rpm: [90, 220], vel: [1250, 1850], range: [240, 520], dmg: [68, 118], pen: [52, 92], mag: [5, 15], reload: [2.4, 3.5], ergo: [32, 60], rv: [78, 145], rh: [36, 72], weight: [4.8, 7.2], modes: ['semi'], slots: ['optic', 'thermal_sight', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 13500 },
  { key: 'plasma_cutter', label: 'Industrial Plasma Cutter', count: 45, rpm: [140, 320], vel: [600, 950], range: [35, 90], dmg: [48, 86], pen: [45, 84], mag: [10, 24], reload: [2.2, 3.4], ergo: [44, 68], rv: [38, 72], rh: [28, 54], weight: [3.6, 5.4], modes: ['semi', 'burst'], slots: ['optic', 'underbarrel', 'magazine', 'barrel', 'rail'], base_val: 8800 },
  { key: 'bulkhead_lmg', label: 'Bulkhead LMG', count: 50, rpm: [520, 780], vel: [780, 960], range: [120, 260], dmg: [38, 60], pen: [36, 68], mag: [60, 120], reload: [3.6, 5.2], ergo: [24, 50], rv: [70, 130], rh: [50, 95], weight: [6.5, 9.8], modes: ['auto'], slots: ['optic', 'thermal_sight', 'muzzle', 'underbarrel', 'magazine', 'barrel', 'stock', 'rail'], base_val: 11800 },
];

const WEAPON_MAKERS = [
  { prefix: 'Kestrel', faction: 'faction.hull_security_directorate' },
  { prefix: 'Vanguard', faction: 'faction.command_cadre' },
  { prefix: 'Keel-Works', faction: 'faction.engineering_guild' },
  { prefix: 'Borealis', faction: 'faction.astrogation_order' },
  { prefix: 'Torus', faction: 'faction.transit_authority' },
  { prefix: 'Sump-Forge', faction: 'faction.reclamation_union' },
  { prefix: 'Verve', faction: 'faction.hydroponics_collective' },
  { prefix: 'Cairn', faction: 'faction.cryo_stewardship' },
  { prefix: 'Aegis-Med', faction: 'faction.medical_corps' },
  { prefix: 'Rivet-Run', faction: 'faction.deep_keel_salvagers' },
  { prefix: 'Terrace-Lab', faction: 'faction.free_scavengers' },
  { prefix: 'Syndic', faction: 'faction.quartermaster_syndicate' },
];

const WEAPON_MODELS = [
  'Mk.I', 'Mk.II', 'Mk.III', 'Mk.IV', 'Mk.V', 'Mk.VI',
  'EVA-Compact', 'Bulkhead-Spec', 'Breacher', 'Watchman',
  'Deck-Sweeper', 'Zero-G', 'Long-Rail', 'CQB-Short',
  'Carbine-Mod', 'Tactical', 'Custom-Lathe', 'Heavy-Frame',
  'Suppressor-Ready', 'Recon', 'Citadel-Guard', 'Annulus-Rated',
  'Cryo-Hardened', 'Precision', 'Squad-Auto', 'Retrofit',
  'Prototype-X', 'Deck-Ops', 'Hull-Defender', 'Field-Service',
  'Thermal-Baffle', 'High-Cap', 'Low-Impulse', 'Stabilized',
  'Command-Issue', 'Deep-Keel', 'Vent-Runner', 'Quarantine',
  'Vault-Keeper', 'Transit-Escort', 'Spine-Hauler', 'Relay-Guard',
  'Salvage-Rig', 'Militia-Cut', 'Orbital-Spec', 'Carbon-Frame',
  'Tungsten-Lined', 'Pulse-Tuned', 'Overclocked', 'Modular',
  'Compact-B', 'Sealed-Action', 'Twin-Coil', 'Counter-Recoil',
  'Ballistic-S', 'Armory-Select', 'Sector-Nine', 'Night-Watch',
  'Mag-Lock', 'Pressure-Rated', 'Sub-Deck', 'Flank-Spec',
  'Interceptor', 'Suppressor-Int', 'Apex-Mod',
];

const lerp = (min, max, t) => min + (max - min) * t;
const weapons = [];

// Include canonical first-playable weapon as weapon #1
weapons.push({
  definition_id: 'shipboard.weapon.pressure_rivet_carbine',
  display_name: 'Pressure Rivet Carbine',
  description: 'A repair-yard fastening tool rebuilt as a short-range, single-shot security weapon.',
  weapon_class: 'pneumatic_carbine',
  manufacturer_faction_id: 'faction.engineering_guild',
  caliber: '12mm Captive Steel Bolt',
  ammo_definition_id: 'shipboard.ammo.captive_bolt_round',
  fire_modes: ['semi'],
  fire_rate_rpm: 75,
  muzzle_velocity_mps: 280,
  effective_range_m: 22,
  base_damage: 18,
  armor_penetration: 16,
  magazine_capacity: 6,
  reload_seconds: 1.8,
  ergonomics: 66,
  recoil_vertical: 64,
  recoil_horizontal: 38,
  weight_kg: 3.1,
  attachment_slots: ['optic', 'underbarrel', 'muzzle', 'stock', 'rail'],
  rarity: 'common',
  tier: 1,
  base_value_credits: 1650,
  loot_tags: ['weapon', 'pneumatic_carbine', 'tier_1', 'common', 'starter'],
});

for (const wc of WEAPON_CLASSES) {
  const toGenerate = wc.key === 'pneumatic_carbine' ? wc.count - 1 : wc.count;
  const caliberFam = CALIBER_FAMILIES.find((c) => c.weapon_class === wc.key);
  const classAmmoIds = generatedAmmoItems
    .filter((a) => a.loot_tags.includes(wc.key))
    .map((a) => a.definition_id);

  for (let i = 0; i < toGenerate; i += 1) {
    const maker = WEAPON_MAKERS[(i + wc.key.length) % WEAPON_MAKERS.length];
    const model = WEAPON_MODELS[i % WEAPON_MODELS.length];
    const series = Math.floor(i / 10) + 1;
    const tier = Math.min(6, Math.max(1, Math.floor((i / toGenerate) * 6) + 1));
    const t = (tier - 1) / 5;
    const jitter = (rng() - 0.5) * 0.14;
    const frac = Math.min(1, Math.max(0, t + jitter));
    const rarity = rarityForTier(tier, i);
    const id = `proxima.weapon.${wc.key}.${slug(maker.prefix)}_${slug(model)}_${String(i + 1).padStart(2, '0')}`;
    const ammoId = wc.key === 'pneumatic_carbine' && i % 3 === 0
      ? 'shipboard.ammo.captive_bolt_round'
      : classAmmoIds[i % classAmmoIds.length];

    weapons.push({
      definition_id: id,
      display_name: `${maker.prefix} ${wc.label} ${model} S${series}`,
      description: `Generation-ship ${wc.label.toLowerCase()} manufactured by ${maker.prefix} (${caliberFam.caliber}, Tier ${tier}).`,
      weapon_class: wc.key,
      manufacturer_faction_id: maker.faction,
      caliber: caliberFam.caliber,
      ammo_definition_id: ammoId,
      fire_modes: wc.modes,
      fire_rate_rpm: Math.round(lerp(wc.rpm[0], wc.rpm[1], frac)),
      muzzle_velocity_mps: Math.round(lerp(wc.vel[0], wc.vel[1], frac)),
      effective_range_m: Math.round(lerp(wc.range[0], wc.range[1], frac)),
      base_damage: Math.round(lerp(wc.dmg[0], wc.dmg[1], frac)),
      armor_penetration: Math.round(lerp(wc.pen[0], wc.pen[1], frac)),
      magazine_capacity: Math.round(lerp(wc.mag[0], wc.mag[1], frac)),
      reload_seconds: round2(lerp(wc.reload[1], wc.reload[0], frac)),
      ergonomics: Math.round(lerp(wc.ergo[0], wc.ergo[1], frac)),
      recoil_vertical: Math.round(lerp(wc.rv[1], wc.rv[0], frac)),
      recoil_horizontal: Math.round(lerp(wc.rh[1], wc.rh[0], frac)),
      weight_kg: round2(lerp(wc.weight[0], wc.weight[1], 1 - frac * 0.4)),
      attachment_slots: wc.slots,
      rarity,
      tier,
      base_value_credits: Math.round(wc.base_val * (0.7 + tier * 0.45) * RARITY_MULT[rarity]),
      loot_tags: ['weapon', wc.key, `tier_${tier}`, rarity, maker.faction],
    });
  }
}

// ============================================================================
// 5. ATTACHMENTS (1,050 total across 8 slots)
// ============================================================================
const ATTACHMENT_SLOTS = [
  { slot: 'optic', count: 180, names: ['Reflex Ring Sight', 'Holo-Grid Optic', '2x Prism Sight', '1-4x Variable LPVO', '3-9x Corridor Scope', 'Ballistic Rangefinder', 'Micro Red-Dot', 'Wide-FOV Collimator', 'Cantilever 6x Scope', 'Zero-G Gyro Sight'], compat: ['pneumatic_carbine', 'rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'zero_g_sidearm', 'gauss_marksman', 'plasma_cutter', 'bulkhead_lmg'], base_val: 1400, weight: [0.12, 0.65] },
  { slot: 'thermal_sight', count: 90, names: ['LWIR Thermal Scope', 'Dual-Band IR Optic', 'Low-Light Intensifier', 'Coolant-Leak Thermal', 'Cryo-Contrast Sight', 'Fusion-Overlay Scope'], compat: ['rail_rifle', 'caseless_carbine', 'gauss_marksman', 'bulkhead_lmg'], base_val: 6800, weight: [0.42, 0.95] },
  { slot: 'muzzle', count: 150, names: ['Baffled Acoustic Suppressor', 'Ported Recoil Brake', 'Vacuum Flash Arrestor', 'EM Muzzle Stabilizer', 'Titanium Compensator', 'Bulkhead Breacher Choke', 'Cryo-Vented Shroud', 'Linear Blast Diverter'], compat: ['pneumatic_carbine', 'rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'zero_g_sidearm', 'gauss_marksman', 'bulkhead_lmg'], base_val: 1650, weight: [0.14, 0.58] },
  { slot: 'underbarrel', count: 140, names: ['Angled EVA Foregrip', 'Vertical Torque Grip', 'Tactical Inspection Lamp', 'IR Laser Designator', 'Zero-G Recoil Tether', 'Foldable Bipod Mount', 'Magnetic Deck Clamp', 'Capacitor Stabilizer Grip'], compat: ['pneumatic_carbine', 'rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'zero_g_sidearm', 'gauss_marksman', 'plasma_cutter', 'bulkhead_lmg'], base_val: 1150, weight: [0.11, 0.52] },
  { slot: 'magazine', count: 140, names: ['Extended Feed Magazine', 'Twin-Drum Box Feed', 'High-Discharge Capacitor Pack', 'Polymer Fast-Swap Mag', 'Armored Belt Cassette', 'Helical Coil Magazine', 'Reinforced Cell Cartridge', 'Telemetry-Counter Mag'], compat: ['rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'zero_g_sidearm', 'gauss_marksman', 'plasma_cutter', 'bulkhead_lmg'], base_val: 1250, weight: [0.18, 0.95] },
  { slot: 'barrel', count: 130, names: ['Fluted Precision Barrel', 'Cryo-Jacketed Rail Barrel', 'Heavy Heat-Sink Shroud', 'Short CQB Bull-Barrel', 'Tungsten-Lined Bore', 'Harmonic Dampened Tube', 'Segmented Coil Barrel', 'Vented Industrial Emitter'], compat: ['rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'gauss_marksman', 'plasma_cutter', 'bulkhead_lmg'], base_val: 2200, weight: [0.55, 1.85] },
  { slot: 'stock', count: 110, names: ['Folding EVA Wire Stock', 'Hydraulic Recoil Buttstock', 'Cheek-Riser Marksman Stock', 'Polymer Bullpup Brace', 'Zero-G Mag-Lock Shoulder Pad', 'Skeletonized Carbon Stock', 'Shock-Absorbing Buffer Frame'], compat: ['pneumatic_carbine', 'rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'gauss_marksman', 'bulkhead_lmg'], base_val: 1350, weight: [0.28, 0.88] },
  { slot: 'rail', count: 110, names: ['Monolithic Ballistic Rail', 'Carbon Vent Handguard', 'Gyro-Stabilized Mount', 'Quad-Slot Telemetry Shroud', 'Thermal-Insulated Forend', 'Modular M-Lock Chassis', 'Titanium Receiver Bridge'], compat: ['pneumatic_carbine', 'rail_rifle', 'coil_smg', 'flechette_shotgun', 'caseless_carbine', 'zero_g_sidearm', 'gauss_marksman', 'plasma_cutter', 'bulkhead_lmg'], base_val: 1300, weight: [0.16, 0.62] },
];

const ATT_TIERS_LABEL = ['Gen-1', 'Gen-2', 'Gen-3', 'Gen-4', 'Gen-5', 'Prototype'];
const attachments = [];

for (const as of ATTACHMENT_SLOTS) {
  for (let i = 0; i < as.count; i += 1) {
    const maker = WEAPON_MAKERS[(i + as.slot.length) % WEAPON_MAKERS.length];
    const baseName = as.names[i % as.names.length];
    const tier = Math.min(6, Math.max(1, Math.floor((i / as.count) * 6) + 1));
    const rarity = rarityForTier(tier, i);
    const id = `proxima.attachment.${as.slot}.${slug(maker.prefix)}_${slug(baseName)}_${String(i + 1).padStart(3, '0')}`;
    const power = 0.6 + tier * 0.25;

    attachments.push({
      definition_id: id,
      display_name: `${maker.prefix} ${baseName} ${ATT_TIERS_LABEL[tier - 1]} #${String(i + 1).padStart(3, '0')}`,
      description: `Tier ${tier} ${as.slot.replace(/_/g, ' ')} module engineered by ${maker.prefix} for shipboard combat platforms.`,
      slot: as.slot,
      compatible_weapon_classes: as.compat,
      stat_deltas: {
        recoil_vertical_pct: ['muzzle', 'underbarrel', 'stock', 'barrel', 'rail'].includes(as.slot) ? round2(-1.5 * power - (i % 5) * 0.6) : 0,
        recoil_horizontal_pct: ['muzzle', 'underbarrel', 'stock', 'rail'].includes(as.slot) ? round2(-1.2 * power - (i % 4) * 0.5) : 0,
        ergonomics_delta: ['underbarrel', 'stock', 'rail'].includes(as.slot) ? Math.round(2 + tier * 1.6) : ['thermal_sight', 'magazine', 'barrel'].includes(as.slot) ? -Math.round(1 + (i % 4)) : Math.round(1 - (i % 3)),
        accuracy_moa_delta: ['optic', 'thermal_sight', 'barrel', 'muzzle'].includes(as.slot) ? round2(-0.12 * power) : 0,
        muzzle_velocity_pct: ['barrel', 'muzzle'].includes(as.slot) ? round2(2.0 * power) : 0,
        reload_speed_pct: as.slot === 'magazine' ? round2((i % 2 === 0 ? 4.5 : -2.5) * (0.8 + tier * 0.15)) : 0,
        magazine_capacity_delta: as.slot === 'magazine' ? Math.round(4 + tier * 3 + (i % 4) * 2) : 0,
        zoom_level: as.slot === 'optic' ? [1.0, 1.5, 2.0, 3.0, 4.0, 6.0, 8.0][i % 7] : as.slot === 'thermal_sight' ? [1.5, 2.5, 4.0, 6.0][i % 4] : 0,
      },
      weight_kg: round2(lerp(as.weight[0], as.weight[1], (i % 10) / 10)),
      rarity,
      tier,
      base_value_credits: Math.round(as.base_val * (0.65 + tier * 0.4) * RARITY_MULT[rarity]),
      manufacturer_faction_id: maker.faction,
      loot_tags: ['attachment', as.slot, `tier_${tier}`, rarity, maker.faction],
    });
  }
}

// ============================================================================
// 6. ARMOR (260 total across 5 armor types & ballistic protection classes 1–6)
// ============================================================================
const ARMOR_TYPES = [
  { slot: 'eva_helmet', label: 'EVA Pressure Helmet', count: 55, dur: [35, 95], weight: [1.1, 2.4], speed_pen: [0, 3], ergo_pen: [2, 12], base_val: 3400, materials: ['Polycarbonate-Kevlar', 'Titanium-Visor Composite', 'Boron-Carbide Shell', 'Alumina-Ceramic Dome'] },
  { slot: 'plate_rig', label: 'Ceramic Plate Rig', count: 60, dur: [55, 145], weight: [4.2, 9.8], speed_pen: [3, 14], ergo_pen: [4, 18], base_val: 6200, materials: ['Silicon-Carbide Plate', 'UHMWPE Ballistic Weave', 'Titanium-Ceramic Matrix', 'Depleted-Carbon Composite'] },
  { slot: 'radiation_vest', label: 'Radiation Shield Vest', count: 45, dur: [40, 110], weight: [3.5, 7.6], speed_pen: [2, 10], ergo_pen: [3, 14], base_val: 5100, materials: ['Borated Polyethylene', 'Lead-Aramid Laminate', 'Hydrogen-Rich Polymer', 'Tungsten-Mesh Lining'] },
  { slot: 'armored_coverall', label: 'Armored Bulkhead Coverall', count: 55, dur: [50, 130], weight: [3.8, 8.2], speed_pen: [2, 11], ergo_pen: [3, 15], base_val: 4800, materials: ['Aramid-Ripstop Hullcloth', 'Nomex-Ceramic Scales', 'Self-Sealing Ballistic Gel', 'Graphene-Reinforced Weave'] },
  { slot: 'exo_brace', label: 'Powered Exo-Brace', count: 45, dur: [60, 160], weight: [5.0, 11.5], speed_pen: [-4, 6], ergo_pen: [1, 10], base_val: 8400, materials: ['Titanium Servo Truss', 'Carbon-Fiber Exoskeleton', 'Actuated Alloy Harness', 'Zero-G Gyro Frame'] },
];

const ARMOR_SUBTYPES = [
  'Deck-Watch', 'Hull-Tech', 'Quarantine', 'Citadel-Guard', 'Annulus-Spec',
  'Cryo-Hardened', 'Breacher', 'Recon-Light', 'Heavy-Bulkhead', 'Command-Issue',
  'Salvage-Rig', 'Zero-G Rated', 'Thermal-Baffle', 'Riot-Response', 'Deep-Keel',
];

const armor = [];
for (const at of ARMOR_TYPES) {
  for (let i = 0; i < at.count; i += 1) {
    const maker = WEAPON_MAKERS[(i + at.slot.length) % WEAPON_MAKERS.length];
    const subtype = ARMOR_SUBTYPES[i % ARMOR_SUBTYPES.length];
    const material = at.materials[i % at.materials.length];
    const protectionClass = Math.min(6, Math.max(1, Math.floor((i / at.count) * 6) + 1));
    const t = (protectionClass - 1) / 5;
    const rarity = rarityForTier(protectionClass, i);
    const id = `proxima.armor.${at.slot}.${slug(maker.prefix)}_${slug(subtype)}_${String(i + 1).padStart(3, '0')}`;

    armor.push({
      definition_id: id,
      display_name: `${maker.prefix} ${subtype} ${at.label} Class-${protectionClass}`,
      description: `Class ${protectionClass} ${at.label.toLowerCase()} built with ${material} for generation-ship survival.`,
      armor_slot: at.slot,
      protection_class: protectionClass,
      max_durability: Math.round(lerp(at.dur[0], at.dur[1], t) + (i % 7)),
      material,
      kinetic_mitigation: round2(0.18 + protectionClass * 0.115),
      thermal_mitigation: round2((at.slot === 'radiation_vest' || at.slot === 'armored_coverall' ? 0.3 : 0.15) + protectionClass * 0.08),
      radiation_mitigation: round2((at.slot === 'radiation_vest' ? 0.45 : at.slot === 'eva_helmet' ? 0.28 : 0.12) + protectionClass * 0.075),
      movement_speed_penalty_pct: round2(lerp(at.speed_pen[0], at.speed_pen[1], t)),
      ergonomics_penalty: Math.round(lerp(at.ergo_pen[0], at.ergo_pen[1], t)),
      weight_kg: round2(lerp(at.weight[0], at.weight[1], t)),
      rarity,
      tier: protectionClass,
      base_value_credits: Math.round(at.base_val * (0.6 + protectionClass * 0.52) * RARITY_MULT[rarity]),
      manufacturer_faction_id: maker.faction,
      loot_tags: ['armor', at.slot, `class_${protectionClass}`, `tier_${protectionClass}`, rarity, maker.faction],
    });
  }
}

// ============================================================================
// 7. NON-EQUIPMENT SHIPBOARD ITEMS (3,080 additional + 320 ammo = 3,400 new items)
//    Combined with 520 weapons + 1,050 attachments + 260 armor + 10 remaining starter items = 5,240 TOTAL ITEMS!
// ============================================================================
const MISC_CATEGORIES = [
  {
    category: 'medical', count: 360, stack: 5, weight: [0.08, 0.9], base_val: 420,
    nouns: ['Trauma Injector', 'Hemostatic Foam Canister', 'Pressure Seal Patch Kit', 'Radiation Chelator Ampoule', 'Cryo-Recovery Stimulant', 'Surgical Suture Cartridge', 'Pneumatic Splint Sleeve', 'Bio-Filter Inhaler', 'Neural Anticonvulsant', 'Plasma Volume Expander', 'Antibiotic Nano-Suspension', 'Burn Hydrogel Dressing'],
    adjs: ['Standard', 'Sterile', 'Field-Grade', 'Quarantine', 'Emergency', 'High-Potency', 'Military', 'Cryo-Stabilized', 'Synthetic', 'Concentrated', 'Auto-Dosing', 'Compact', 'Zero-G', 'Deep-Deck', 'Citadel', 'Clinical', 'Triage', 'Rapid-Set', 'Sealed', 'Bulk', 'Pure', 'Reinforced', 'Dual-Chamber', 'Micro', 'Enhanced', 'Tactical', 'Vented', 'Buffered', 'Isotonic', 'Prototype'],
  },
  {
    category: 'electronics', count: 420, stack: 4, weight: [0.12, 2.2], base_val: 960,
    nouns: ['CAN-Bus Transceiver', 'MEMS Gyro Accelerometer', 'Telemetry Relay Board', 'Optical Fiber Coupler', 'Solid-State Flight Recorder', 'Atomic Clock Module', 'Encrypted Comms Chip', 'Power Bus Controller', 'Thermal Sensor Array', 'LIDAR Range Module', 'Servo Feedback PCB', 'Radiation-Hardened FPGA', 'Bulkhead Logic Gate', 'Capacitor Bank Module'],
    adjs: ['Mil-Spec', 'Shielded', 'Dual-Redundant', 'Hardened', 'Recycled', 'High-Bandwidth', 'Low-Draw', 'Diagnostic', 'Calibration', 'Optical', 'Quantum-Locked', 'Modular', 'Fault-Tolerant', 'Cryo-Rated', 'Vacuum-Potted', 'Gold-Trace', 'Industrial', 'Command-Bus', 'Legacy-Terran', 'Precision', 'Quad-Core', 'Isolated', 'Ruggedized', 'Micro-Scale', 'Filtered', 'High-Freq', 'Buffered', 'Synchronous', 'Auxiliary', 'Prototype'],
  },
  {
    category: 'reactor_parts', count: 340, stack: 2, weight: [0.8, 6.5], base_val: 2400,
    nouns: ['Helium-3 Injector Nozzle', 'Magnetic Diverter Coil', 'Coolant Loop Impeller', 'Neutron Shielding Tile', 'Plasma Regulator Valve', 'Superconducting Busbar', 'Deuterium Cryo-Seal', 'Tritium Scrubber Cartridge', 'Thermal Heat-Exchanger Fin', 'Containment Field Emitter', 'Flux Capacitor Core', 'Fusion Ignition Sensor'],
    adjs: ['Annulus-Grade', 'Tungsten-Clad', 'Cryo-Cooled', 'High-Flux', 'Borated', 'Precision-Milled', 'Refurbished', 'Primary-Loop', 'Secondary-Loop', 'Emergency-Bypass', 'Zero-Leak', 'Isotope-Rated', 'Heavy-Duty', 'Ceramic-Insulated', 'Helical', 'Beryllium-Lined', 'Reinforced', 'Calibrated', 'Sealed', 'Magnetic', 'Sintered', 'Vented', 'Core-Spec', 'Quad-Stage', 'Thermal-Matched', 'Shielded', 'Hardened', 'Decommissioned', 'Experimental'],
  },
  {
    category: 'hydroponics_specimens', count: 340, stack: 6, weight: [0.1, 1.6], base_val: 780,
    nouns: ['Cultivar Seed Pod', 'Nitrogen-Fixing Culture', 'Spirulina Bioreactor Vial', 'Dwarf-Wheat Rootstock', 'Pollination Micro-Drone', 'Mycorrhizal Spore Tube', 'Nutrient Film Cartridge', 'Chlorophyll Growth Lamp', 'Aeroponic Mist Nozzle', 'Genomic Sample Ampoule', 'Soil-Substitute Briquette', 'Oxygen-Moss Mat'],
    adjs: ['Heirloom', 'Rad-Resistant', 'High-Yield', 'Cryo-Preserved', 'Sterile-Vault', 'Fast-Cycle', 'Low-Light', 'Bio-Engineered', 'Pure-Strain', 'Hybrid', 'Sealed', 'Dormant', 'Active-Culture', 'Agronomy-Spec', 'Terran-Origin', 'Hydro-Tuned', 'Enriched', 'Micro-Dosed', 'Nutrient-Dense', 'Compact', 'Fungal-Free', 'Mutant-Screen', 'Canopy-Grade', 'Root-Stabilized', 'Closed-Loop', 'Vault-01', 'Vault-02', 'Vault-03', 'Prototype'],
  },
  {
    category: 'keys_keycards', count: 260, stack: 1, weight: [0.02, 0.15], base_val: 3200,
    nouns: ['Bulkhead Access Keycard', 'Vault Cipher Token', 'Armory Override Fob', 'Cryo-Bay Master Key', 'Maintenance Hatch Key', 'Command Sub-Deck Card', 'Quarantine Airlock Pass', 'Cargo Crane Control Key', 'Reactor Control Dongle', 'Dispatcher Locker Key'],
    adjs: ['Tier-A', 'Tier-B', 'Tier-C', 'Red-Clearance', 'Amber-Clearance', 'Blue-Clearance', 'Master', 'Supervisor', 'Emergency', 'Encrypted', 'Biometric-Bypass', 'Shift-Lead', 'Quartermaster', 'Inspector', 'Chief-Engineer', 'Directorate', 'Night-Watch', 'Auxiliary', 'Restricted', 'Sealed-Sector', 'Backup', 'Foreman', 'Marshal', 'Curator', 'Warden', 'Command'],
  },
  {
    category: 'tools', count: 340, stack: 2, weight: [0.3, 4.2], base_val: 840,
    nouns: ['Calibrated Torque Wrench', 'Laser Micrometer', 'Hull Patch Welder', 'Vacuum Seal Tester', 'Diagnostic Oscilloscope', 'Hydraulic Bolt Cutter', 'Fiber-Optic Splicer', 'Ultrasonic Crack Scanner', 'Pneumatic Rivet Press', 'Thermal Imaging Probe', 'Cryo-Line Crimper', 'Zero-G Tether Ratchet'],
    adjs: ['Precision', 'Heavy-Duty', 'Compact', 'Insulated', 'Spark-Free', 'Vacuum-Rated', 'Magnetic', 'Digital', 'Manual', 'Industrial', 'Guild-Issue', 'Field-Service', 'High-Torque', 'Micro', 'Reinforced', 'Calibrated', 'Modular', 'Cordless', 'Dual-Range', 'Telescoping', 'Titanium', 'Carbide-Tip', 'Emergency', 'Refurbished', 'Master-Tech', 'Hull-Spec', 'Deck-Grade', 'Sealed', 'Prototype'],
  },
  {
    category: 'rations', count: 320, stack: 8, weight: [0.15, 1.1], base_val: 220,
    nouns: ['Nutrient Paste Bar', 'Hydroponic Greens Pack', 'Electrolyte Gel Pouch', 'Reclaimed Coffee Tablet', 'Emergency Water Bladder', 'Algae Protein Biscuit', 'Freeze-Dried Broth Cube', 'Caloric Ration Brick', 'Vitamin-D Chews', 'Soy-Peptide MRE'],
    adjs: ['Standard', 'High-Calorie', 'EVA-Tube', 'Spiced', 'Savory', 'Citrus', 'Unflavored', 'Fortified', 'Officer-Mess', 'Work-Shift', 'Long-Term', 'Vacuum-Sealed', 'Rehydrated', 'Warming', 'Concentrated', 'Low-Sodium', 'Hydro-Fresh', 'Terran-Style', 'Reclamation', 'Citadel-Pack', 'Recovery', 'Endurance', 'Compact', 'Bulk-Issue', 'Double-Ration', 'Emergency', 'Night-Shift', 'Transit-Pack', 'Reserve', 'Cryo-Thaw', 'Quartermaster', 'Premium'],
  },
  {
    category: 'valuables', count: 340, stack: 2, weight: [0.05, 2.5], base_val: 4600,
    nouns: ['Pre-Launch Terran Coin', 'Encrypted Navigation Core', 'Palladium Contact Block', 'Archive Microfilm Reel', 'Gold-Plated Busbar', 'Platinum Catalyst Mesh', 'Diamond Optical Lens', 'Antique Chronometer', 'Colony Charter Seal', 'Rare-Earth Magnet Bar', 'Quantum Storage Crystal', 'Command Signet Chip'],
    adjs: ['Mint', 'Intact', 'Authenticated', 'Sealed', 'Centennial', 'Pre-Departure', 'High-Purity', 'Vault-Grade', 'Encrypted', 'Numbered', 'Commemorative', 'Collector', 'Unblemished', 'Survey-Grade', 'Executive', 'Archival', 'Pristine', 'Certified', 'Polished', 'Monocrystalline', 'Refined', 'Historic', 'Command-Spec', 'First-Gen', 'Irreplaceable', 'Sovereign', 'Pure-Grade', 'Legacy', 'Prototype'],
  },
  {
    category: 'barter_salvage', count: 360, stack: 10, weight: [0.1, 3.0], base_val: 340,
    nouns: ['Ceramic Fastener Pack', 'Titanium Truss Strut', 'Braided Copper Loom', 'Viton Polymer Gasket', 'HEPA Filter Element', 'Reclaimed Lithium Cell', 'Carbon-Fiber Plate Scrap', 'Silicone Sealant Tube', 'Stainless Pressure Fitting', 'Tungsten Filament Spool', 'Aluminum Heat-Sink Block', 'Kevlar Patch Roll'],
    adjs: ['Salvaged', 'Intact', 'Grade-A', 'Grade-B', 'Reclaimed', 'Sealed', 'Cleaned', 'Tested', 'Spool-Wound', 'Bundled', 'Surplus', 'Bulkhead', 'Structural', 'Industrial', 'Thermal-Rated', 'Pressure-Tested', 'High-Density', 'Corrosion-Free', 'Milled', 'Machined', 'Reinforced', 'Flexible', 'Insulated', 'Heavy-Gauge', 'Fine-Mesh', 'Compact', 'Deep-Keel', 'Yard-Sorted', 'Recycled', 'Military-Surplus'],
  },
];

const items = [];
const itemById = new Map();

function pushItem(item) {
  if (itemById.has(item.definition_id)) {
    throw new Error(`Duplicate item definition_id generated: ${item.definition_id}`);
  }
  itemById.set(item.definition_id, item);
  items.push(item);
}

// A) Add all 520 weapons (including canonical shipboard.weapon.pressure_rivet_carbine)
for (const w of weapons) {
  pushItem({
    definition_id: w.definition_id,
    display_name: w.display_name,
    description: w.description,
    category: 'weapon',
    rarity: w.rarity,
    base_value_credits: w.base_value_credits,
    weight_kg: w.weight_kg,
    max_stack_quantity: 1,
    tier: w.tier,
    loot_tags: w.loot_tags,
    source_collection: 'weapons',
  });
}

// B) Add remaining 10 canonical starter items from shipboard-catalog.json
const STARTER_META = {
  'shipboard.ammo.captive_bolt_round': { rarity: 'common', base_value_credits: 18, weight_kg: 0.04, tier: 1, loot_tags: ['ammunition', 'pneumatic_carbine', 'starter', 'tier_1'] },
  'shipboard.equipment.handlamp': { rarity: 'common', base_value_credits: 350, weight_kg: 0.35, tier: 1, loot_tags: ['utility', 'tools', 'starter', 'tier_1'] },
  'shipboard.medical.seal_patch': { rarity: 'common', base_value_credits: 240, weight_kg: 0.08, tier: 1, loot_tags: ['medical', 'starter', 'tier_1'] },
  'shipboard.salvage.filter_cartridge': { rarity: 'common', base_value_credits: 310, weight_kg: 0.45, tier: 1, loot_tags: ['barter_salvage', 'starter', 'tier_1'] },
  'shipboard.salvage.cable_spool': { rarity: 'common', base_value_credits: 280, weight_kg: 0.65, tier: 1, loot_tags: ['barter_salvage', 'starter', 'tier_1'] },
  'shipboard.mission.maintenance_manifest': { rarity: 'uncommon', base_value_credits: 500, weight_kg: 0.05, tier: 1, loot_tags: ['mission_record', 'ship_maintenance_bay', 'tier_1'] },
  'shipboard.mission.transit_manifest': { rarity: 'uncommon', base_value_credits: 550, weight_kg: 0.05, tier: 1, loot_tags: ['mission_record', 'ship_transit_concourse', 'tier_1'] },
  'shipboard.mission.reclamation_record': { rarity: 'uncommon', base_value_credits: 600, weight_kg: 0.05, tier: 1, loot_tags: ['mission_record', 'ship_reclamation_plant', 'tier_1'] },
  'shipboard.salvage.ceramic_rivet_cache': { rarity: 'common', base_value_credits: 190, weight_kg: 0.3, tier: 1, loot_tags: ['barter_salvage', 'starter', 'tier_1'] },
  'shipboard.salvage.recovered_lithium_cell': { rarity: 'uncommon', base_value_credits: 920, weight_kg: 0.42, tier: 2, loot_tags: ['barter_salvage', 'electronics', 'starter', 'tier_2'] },
};

for (const catItem of shipboardCatalog.items) {
  if (catItem.definition_id === 'shipboard.weapon.pressure_rivet_carbine') continue;
  const meta = STARTER_META[catItem.definition_id];
  pushItem({
    definition_id: catItem.definition_id,
    display_name: catItem.display_name,
    description: catItem.description,
    category: catItem.category,
    rarity: meta.rarity,
    base_value_credits: meta.base_value_credits,
    weight_kg: meta.weight_kg,
    max_stack_quantity: catItem.max_stack_quantity,
    tier: meta.tier,
    loot_tags: meta.loot_tags,
    source_collection: 'shipboard_catalog',
  });
}

// C) Add all 1,050 attachments
for (const att of attachments) {
  pushItem({
    definition_id: att.definition_id,
    display_name: att.display_name,
    description: att.description,
    category: 'attachment',
    rarity: att.rarity,
    base_value_credits: att.base_value_credits,
    weight_kg: att.weight_kg,
    max_stack_quantity: 1,
    tier: att.tier,
    loot_tags: att.loot_tags,
    source_collection: 'attachments',
  });
}

// D) Add all 260 armor pieces
for (const arm of armor) {
  pushItem({
    definition_id: arm.definition_id,
    display_name: arm.display_name,
    description: arm.description,
    category: 'armor',
    rarity: arm.rarity,
    base_value_credits: arm.base_value_credits,
    weight_kg: arm.weight_kg,
    max_stack_quantity: 1,
    tier: arm.tier,
    loot_tags: arm.loot_tags,
    source_collection: 'armor',
  });
}

// E) Add all 320 generated ammo items
for (const ammo of generatedAmmoItems) {
  pushItem(ammo);
}

// F) Add 3,080 non-equipment items across the 9 remaining shipboard categories
const itemsByCategory = new Map();
for (const spec of MISC_CATEGORIES) {
  const bucket = [];
  for (let i = 0; i < spec.count; i += 1) {
    const noun = spec.nouns[i % spec.nouns.length];
    const adj = spec.adjs[Math.floor(i / spec.nouns.length) % spec.adjs.length];
    const mapBinding = MAPS[i % MAPS.length];
    const tier = Math.min(6, Math.max(1, Math.floor((i / spec.count) * 6) + 1));
    const rarity = rarityForTier(tier, i);
    const serial = String(i + 1).padStart(3, '0');
    const id = `proxima.item.${spec.category}.${slug(adj)}_${slug(noun)}_${serial}`;
    const displayName = spec.category === 'keys_keycards'
      ? `${mapBinding.name} — ${adj} ${noun} #${serial}`
      : `${adj} ${noun} (T${tier}-${serial})`;
    const item = {
      definition_id: id,
      display_name: displayName,
      description: `Tier ${tier} ${spec.category.replace(/_/g, ' ')} item commonly recovered across ${mapBinding.name} and adjacent shipboard decks.`,
      category: spec.category,
      rarity,
      base_value_credits: Math.round(spec.base_val * (0.65 + tier * 0.42) * RARITY_MULT[rarity]),
      weight_kg: round2(lerp(spec.weight[0], spec.weight[1], (i % 12) / 11)),
      max_stack_quantity: spec.stack,
      tier,
      loot_tags: [spec.category, mapBinding.map_id, `tier_${tier}`, rarity],
      source_collection: 'items',
    };
    pushItem(item);
    bucket.push(item);
  }
  itemsByCategory.set(spec.category, bucket);
}

// ============================================================================
// 8. FINALIZE FACTIONS (12) WITH TRADER UNLOCKS REFERENCING REAL ITEMS
// ============================================================================
const factions = FACTION_SEEDS.map((f, fIdx) => {
  const factionWeapons = weapons.filter((w) => w.manufacturer_faction_id === f.id);
  const factionArmor = armor.filter((a) => a.manufacturer_faction_id === f.id);
  const factionAtts = attachments.filter((a) => a.manufacturer_faction_id === f.id);
  const unlockIds = [
    ...factionWeapons.slice(0, 6).map((w) => w.definition_id),
    ...factionArmor.slice(0, 4).map((a) => a.definition_id),
    ...factionAtts.slice(0, 6).map((a) => a.definition_id),
  ];

  return {
    faction_id: f.id,
    display_name: f.name,
    short_code: f.code,
    home_sector_id: f.home,
    ethos: f.ethos,
    trader_name: f.trader,
    allied_faction_ids: f.allies,
    rival_faction_ids: f.rivals,
    reputation_formula: {
      quest_completion_base: 120,
      boss_elimination_bonus: 250,
      rival_penalty_ratio: 0.25,
      allied_spillover_ratio: 0.15,
      min_standing: -1000,
      max_standing: 5000,
    },
    standing_tiers: [
      { tier_id: 'hostile', level: 0, min_reputation: -1000, price_discount_pct: -15, insurance_discount_pct: 0, max_item_tier: 1 },
      { tier_id: 'neutral', level: 1, min_reputation: 0, price_discount_pct: 0, insurance_discount_pct: 0, max_item_tier: 2 },
      { tier_id: 'trusted', level: 2, min_reputation: 600, price_discount_pct: 5, insurance_discount_pct: 5, max_item_tier: 3 },
      { tier_id: 'allied', level: 3, min_reputation: 1800, price_discount_pct: 12, insurance_discount_pct: 12, max_item_tier: 5 },
      { tier_id: 'quartermaster_cleared', level: 4, min_reputation: 3600, price_discount_pct: 20, insurance_discount_pct: 20, max_item_tier: 6 },
    ],
    trader_unlock_item_ids: unlockIds,
    faction_index: fIdx + 1,
  };
});

// ============================================================================
// 9. 20-BOSS SHIPBOARD ROSTER (content/game/bosses/shipboard-boss-roster.json)
//    Preserves 100% compatibility with tools/boss-encounters/validate_catalog.mjs!
// ============================================================================
const ABILITY_PROFILES = [
  { ability_id: 'shipboard.boss_profile.line_burst', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 400, maximum_range_cm: 2400, telegraph_seconds: 0.9, recovery_seconds: 0.8, cooldown_seconds: 2.4 },
  { ability_id: 'shipboard.boss_profile.advancing_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 500, maximum_range_cm: 2000, telegraph_seconds: 0.7, recovery_seconds: 0.8, cooldown_seconds: 2.2 },
  { ability_id: 'shipboard.boss_profile.overwatch_hold', action_kind: 'defensive_action', target_policy: 'none', minimum_range_cm: 0, maximum_range_cm: 0, telegraph_seconds: 0.5, recovery_seconds: 1.1, cooldown_seconds: 4.0 },
  { ability_id: 'shipboard.boss_profile.delayed_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 300, maximum_range_cm: 2200, telegraph_seconds: 1.6, recovery_seconds: 0.7, cooldown_seconds: 2.8 },
  { ability_id: 'shipboard.boss_profile.short_reposition', action_kind: 'reposition', target_policy: 'optional', minimum_range_cm: 0, maximum_range_cm: 3000, telegraph_seconds: 0.35, recovery_seconds: 0.8, cooldown_seconds: 3.2 },
  { ability_id: 'shipboard.boss_profile.close_pressure', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 0, maximum_range_cm: 500, telegraph_seconds: 0.6, recovery_seconds: 0.9, cooldown_seconds: 2.0 },
  { ability_id: 'shipboard.boss_profile.zone_warning', action_kind: 'area_attack', target_policy: 'required', minimum_range_cm: 250, maximum_range_cm: 1800, telegraph_seconds: 1.5, recovery_seconds: 1.1, cooldown_seconds: 4.2 },
  { ability_id: 'shipboard.boss_profile.staggered_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 450, maximum_range_cm: 2300, telegraph_seconds: 0.8, recovery_seconds: 1.0, cooldown_seconds: 2.6 },
  { ability_id: 'shipboard.boss_profile.retreat_reset', action_kind: 'reposition', target_policy: 'optional', minimum_range_cm: 0, maximum_range_cm: 2600, telegraph_seconds: 0.45, recovery_seconds: 1.0, cooldown_seconds: 4.0 },
  { ability_id: 'shipboard.boss_profile.precision_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 700, maximum_range_cm: 2800, telegraph_seconds: 1.2, recovery_seconds: 0.8, cooldown_seconds: 3.0 },
  { ability_id: 'shipboard.boss_profile.alternating_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 350, maximum_range_cm: 2100, telegraph_seconds: 0.7, recovery_seconds: 0.9, cooldown_seconds: 2.3 },
  { ability_id: 'shipboard.boss_profile.suppressive_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 600, maximum_range_cm: 2400, telegraph_seconds: 0.65, recovery_seconds: 1.0, cooldown_seconds: 2.7 },
  { ability_id: 'shipboard.boss_profile.counter_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 250, maximum_range_cm: 1900, telegraph_seconds: 0.95, recovery_seconds: 0.75, cooldown_seconds: 2.5 },
  { ability_id: 'shipboard.boss_profile.sweeping_fire', action_kind: 'area_attack', target_policy: 'required', minimum_range_cm: 400, maximum_range_cm: 2000, telegraph_seconds: 1.2, recovery_seconds: 1.0, cooldown_seconds: 3.6 },
  { ability_id: 'shipboard.boss_profile.rapid_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 350, maximum_range_cm: 1800, telegraph_seconds: 0.4, recovery_seconds: 1.1, cooldown_seconds: 2.8 },
  { ability_id: 'shipboard.boss_profile.target_switch', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 450, maximum_range_cm: 2200, telegraph_seconds: 0.85, recovery_seconds: 0.85, cooldown_seconds: 2.6 },
  { ability_id: 'shipboard.boss_profile.cross_lane_sweep', action_kind: 'area_attack', target_policy: 'required', minimum_range_cm: 500, maximum_range_cm: 2100, telegraph_seconds: 1.35, recovery_seconds: 1.05, cooldown_seconds: 3.8 },
  { ability_id: 'shipboard.boss_profile.covering_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 450, maximum_range_cm: 2300, telegraph_seconds: 0.9, recovery_seconds: 0.9, cooldown_seconds: 2.5 },
  { ability_id: 'shipboard.boss_profile.measured_advance', action_kind: 'reposition', target_policy: 'optional', minimum_range_cm: 0, maximum_range_cm: 3200, telegraph_seconds: 0.5, recovery_seconds: 0.85, cooldown_seconds: 3.5 },
  { ability_id: 'shipboard.boss_profile.interruptible_fire', action_kind: 'single_target_attack', target_policy: 'required', minimum_range_cm: 300, maximum_range_cm: 2000, telegraph_seconds: 1.8, recovery_seconds: 0.7, cooldown_seconds: 3.1 },
];

const BOSS_SPECS = [
  { slug: 'foreman_kral', name: 'Foreman Kral', sector: 'ship_maintenance_bay', marker: 'BossPost', phase: 'beginning', faction: 'faction.engineering_guild', hp: 420, armor_class: 2, wclass: 'pneumatic_carbine', role: 'Maintenance Bay chief foreman; locks down gantry sightlines with heavy pneumatic rivet bursts and weld-shield overwatch.', phases: [['line_burst', 'overwatch_hold'], ['advancing_fire', 'short_reposition'], ['staggered_fire', 'close_pressure']] },
  { slug: 'marshal_orlov', name: 'Marshal Orlov', sector: 'ship_transit_concourse', marker: 'BossPost', phase: 'beginning', faction: 'faction.transit_authority', hp: 480, armor_class: 2, wclass: 'coil_smg', role: 'Transit Concourse security marshal; commands platform bottlenecks with timed barrier sweeps and tactical advances.', phases: [['delayed_fire', 'short_reposition'], ['zone_warning', 'close_pressure'], ['rapid_fire', 'retreat_reset']] },
  { slug: 'chemist_sara', name: 'Chemist Sara', sector: 'ship_reclamation_plant', marker: 'BossPost', phase: 'beginning', faction: 'faction.reclamation_union', hp: 510, armor_class: 3, wclass: 'plasma_cutter', role: 'Reclamation Plant chemical lead; controls caustic vat corridors via area denial warnings and controlled vent retreats.', phases: [['zone_warning', 'staggered_fire'], ['suppressive_fire', 'retreat_reset'], ['cross_lane_sweep', 'close_pressure']] },
  { slug: 'warden_talo', name: 'Warden Talo', sector: 'ship_hydroponics_ring', marker: 'BossPost', phase: 'beginning', faction: 'faction.hydroponics_collective', hp: 560, armor_class: 3, wclass: 'caseless_carbine', role: 'Hydroponics Ring canopy warden; holds elevated irrigation catwalks with disciplined precision shots and rapid flanking.', phases: [['precision_fire', 'overwatch_hold'], ['alternating_fire', 'short_reposition'], ['target_switch', 'rapid_fire']] },
  { slug: 'rigger_voss', name: 'Rigger Voss', sector: 'ship_cargo_spine', marker: 'BossPost', phase: 'mid_game', faction: 'faction.deep_keel_salvagers', hp: 720, armor_class: 3, wclass: 'flechette_shotgun', role: 'Cargo Spine zero-g rigger boss; punishes container-lane pushers with suppressive corridors and reactive close pressure.', phases: [['suppressive_fire', 'retreat_reset'], ['counter_fire', 'measured_advance'], ['close_pressure', 'staggered_fire']] },
  { slug: 'loader_kane', name: 'Loader Kane', sector: 'ship_cargo_spine', marker: 'BossPostSecondary', phase: 'mid_game', faction: 'faction.deep_keel_salvagers', hp: 780, armor_class: 4, wclass: 'bulkhead_lmg', role: 'Cargo Spine exo-loader enforcer; anchors freight cranes with sweeping bulkhead fire and heavy cross-lane volleys.', phases: [['sweeping_fire', 'short_reposition'], ['close_pressure', 'covering_fire'], ['rapid_fire', 'cross_lane_sweep']] },
  { slug: 'broker_mira', name: 'Broker Mira', sector: 'ship_hab_terrace', marker: 'BossPost', phase: 'mid_game', faction: 'faction.free_scavengers', hp: 690, armor_class: 3, wclass: 'coil_smg', role: 'Habitat Terrace black-market broker; shifts fire across balconies while cycling terrace repositioning routes.', phases: [['target_switch', 'measured_advance'], ['cross_lane_sweep', 'line_burst'], ['advancing_fire', 'retreat_reset']] },
  { slug: 'enforcer_dax', name: 'Enforcer Dax', sector: 'ship_hab_terrace', marker: 'BossPostSecondary', phase: 'mid_game', faction: 'faction.free_scavengers', hp: 820, armor_class: 4, wclass: 'flechette_shotgun', role: 'Habitat Terrace syndicate enforcer; flushes cover with telegraphed breach charges and tight-quarter flechette salvos.', phases: [['zone_warning', 'short_reposition'], ['sweeping_fire', 'target_switch'], ['staggered_fire', 'retreat_reset']] },
  { slug: 'surgeon_helen', name: 'Surgeon Helen', sector: 'ship_medbay_quarantine', marker: 'BossPost', phase: 'mid_game', faction: 'faction.medical_corps', hp: 760, armor_class: 4, wclass: 'rail_rifle', role: 'Medbay Quarantine chief surgeon; fires high-precision rail darts between isolation wards and resets behind cleanroom glass.', phases: [['precision_fire', 'interruptible_fire'], ['retreat_reset', 'covering_fire'], ['delayed_fire', 'close_pressure']] },
  { slug: 'orderly_bren', name: 'Orderly Bren', sector: 'ship_medbay_quarantine', marker: 'BossPostSecondary', phase: 'mid_game', faction: 'faction.medical_corps', hp: 840, armor_class: 4, wclass: 'plasma_cutter', role: 'Medbay Quarantine hazmat orderly; defends decontamination locks with staggered plasma sweeps and measured advances.', phases: [['staggered_fire', 'overwatch_hold'], ['covering_fire', 'measured_advance'], ['sweeping_fire', 'close_pressure']] },
  { slug: 'botanist_ren', name: 'Botanist Ren', sector: 'ship_agronomy_vault', marker: 'BossPost', phase: 'mid_game', faction: 'faction.quartermaster_syndicate', hp: 860, armor_class: 4, wclass: 'caseless_carbine', role: 'Agronomy Vault geneticist; patrols sealed seed galleries with cross-aisle suppression and sudden lane rotations.', phases: [['cross_lane_sweep', 'short_reposition'], ['rapid_fire', 'measured_advance'], ['target_switch', 'staggered_fire']] },
  { slug: 'harvester_cove', name: 'Harvester Cove', sector: 'ship_agronomy_vault', marker: 'BossPostSecondary', phase: 'mid_game', faction: 'faction.hydroponics_collective', hp: 920, armor_class: 4, wclass: 'bulkhead_lmg', role: 'Agronomy Vault automated-harvester operator; forces long-range dispersion before punishing close breach attempts.', phases: [['delayed_fire', 'zone_warning'], ['sweeping_fire', 'retreat_reset'], ['close_pressure', 'rapid_fire']] },
  { slug: 'chief_volkov', name: 'Chief Volkov', sector: 'ship_reactor_annulus', marker: 'BossPost', phase: 'end_game', faction: 'faction.astrogation_order', hp: 1120, armor_class: 5, wclass: 'rail_rifle', role: 'Reactor Annulus chief engineer; commands magnetic containment rings with disciplined overwatch and counter-fire bursts.', phases: [['overwatch_hold', 'precision_fire'], ['alternating_fire', 'short_reposition'], ['target_switch', 'counter_fire']] },
  { slug: 'thermist_nia', name: 'Thermist Nia', sector: 'ship_reactor_annulus', marker: 'BossPostSecondary', phase: 'end_game', faction: 'faction.engineering_guild', hp: 1080, armor_class: 5, wclass: 'plasma_cutter', role: 'Reactor Annulus thermal specialist; floods radiator catwalks with superheated zone warnings before advancing.', phases: [['zone_warning', 'retreat_reset'], ['suppressive_fire', 'short_reposition'], ['cross_lane_sweep', 'advancing_fire']] },
  { slug: 'commander_harrow', name: 'Commander Harrow', sector: 'ship_security_citadel', marker: 'BossPost', phase: 'end_game', faction: 'faction.hull_security_directorate', hp: 1260, armor_class: 6, wclass: 'bulkhead_lmg', role: 'Security Citadel garrison commander; leads coordinated shock breaches with rapid suppressive cadence and armored pushes.', phases: [['rapid_fire', 'short_reposition'], ['counter_fire', 'measured_advance'], ['alternating_fire', 'close_pressure']] },
  { slug: 'sniper_kestrel', name: 'Sniper Kestrel', sector: 'ship_security_citadel', marker: 'BossPostSecondary', phase: 'end_game', faction: 'faction.hull_security_directorate', hp: 980, armor_class: 5, wclass: 'gauss_marksman', role: 'Security Citadel long-range marksman; pins atrium crossways with heavy Gauss overwatch and reactive fallback fire.', phases: [['sweeping_fire', 'overwatch_hold'], ['line_burst', 'short_reposition'], ['close_pressure', 'counter_fire']] },
  { slug: 'archivist_sol', name: 'Archivist Sol', sector: 'ship_cryo_vaults', marker: 'BossPost', phase: 'end_game', faction: 'faction.cryo_stewardship', hp: 1180, armor_class: 5, wclass: 'rail_rifle', role: 'Cryo Vaults senior archivist; stalks sub-zero stasis corridors with methodical advances and high-velocity target switches.', phases: [['measured_advance', 'staggered_fire'], ['advancing_fire', 'target_switch'], ['retreat_reset', 'rapid_fire']] },
  { slug: 'caretaker_jex', name: 'Caretaker Jex', sector: 'ship_cryo_vaults', marker: 'BossPostSecondary', phase: 'end_game', faction: 'faction.cryo_stewardship', hp: 1220, armor_class: 6, wclass: 'flechette_shotgun', role: 'Cryo Vaults thermal caretaker; holds coolant manifolds with covering fire and punishing close-range ambushes.', phases: [['covering_fire', 'overwatch_hold'], ['sweeping_fire', 'short_reposition'], ['alternating_fire', 'close_pressure']] },
  { slug: 'admiral_vance', name: 'Admiral Vance', sector: 'ship_command_deck', marker: 'BossPost', phase: 'end_game', faction: 'faction.command_cadre', hp: 1450, armor_class: 6, wclass: 'gauss_marksman', role: 'Command Deck fleet admiral; executes disciplined bridge defense with interruptible railgun windups and flanking counters.', phases: [['interruptible_fire', 'target_switch'], ['precision_fire', 'retreat_reset'], ['counter_fire', 'close_pressure']] },
  { slug: 'ai_custodian', name: 'AI Custodian Unit-09', sector: 'ship_command_deck', marker: 'BossPostSecondary', phase: 'end_game', faction: 'faction.command_cadre', hp: 1600, armor_class: 6, wclass: 'rail_rifle', role: 'Command Deck autonomous security chassis; escalates multi-lane fire matrices across the bridge without losing telemetry lock.', phases: [['alternating_fire', 'zone_warning'], ['rapid_fire', 'measured_advance'], ['cross_lane_sweep', 'interruptible_fire']] },
];

const valuablesPool = itemsByCategory.get('valuables');
const keycardsPool = itemsByCategory.get('keys_keycards');

const bossRosterDocument = {
  schema_version: 1,
  catalog_id: 'proxima.shipboard.boss_roster',
  catalog_version: '1.0.0',
  content_status: 'proposed',
  setting_scope: 'generation_ship',
  max_candidates: 16,
  ability_profiles: ABILITY_PROFILES,
  bosses: BOSS_SPECS.map((b, idx) => {
    const classWeapons = weapons.filter((w) => w.weapon_class === b.wclass);
    const sigWeapon = classWeapons[Math.min(classWeapons.length - 1, Math.floor((b.armor_class / 6) * (classWeapons.length - 1)))];
    const sidearms = weapons.filter((w) => w.weapon_class === 'zero_g_sidearm');
    const backupWeapon = sidearms[Math.min(sidearms.length - 1, idx * 2)];
    const highValDrop = valuablesPool[(idx * 17) % valuablesPool.length];
    const keyDrop = keycardsPool[(idx * 11) % keycardsPool.length];
    const tierMult = b.phase === 'end_game' ? 3 : b.phase === 'mid_game' ? 2 : 1;

    return {
      boss_id: `shipboard.boss.${b.slug}`,
      short_id: `boss.${b.slug}`,
      display_name: b.name,
      revision: 1,
      assigned_sector_id: b.sector,
      progression_tier: b.phase,
      faction_id: b.faction,
      spawn_marker: b.marker,
      role: b.role,
      combat_profile: {
        health: b.hp,
        armor_class: b.armor_class,
        armor_durability: b.armor_class * 45 + 60,
        signature_weapon_id: sigWeapon.definition_id,
        backup_weapon_id: backupWeapon.definition_id,
        damage_multiplier: round2(0.95 + tierMult * 0.2),
      },
      rewards: {
        credit_bounty: 6000 * tierMult + idx * 750,
        xp_reward: 1800 * tierMult + idx * 220,
        faction_reputation_delta: 250,
        loot_table_id: `loot.boss.${b.slug}`,
        guaranteed_drops: [
          { definition_id: sigWeapon.definition_id, min_qty: 1, max_qty: 1, drop_chance: 1.0 },
          { definition_id: highValDrop.definition_id, min_qty: 1, max_qty: 1, drop_chance: 1.0 },
          { definition_id: keyDrop.definition_id, min_qty: 1, max_qty: 1, drop_chance: 0.65 },
        ],
      },
      phases: [
        { phase_id: 'opening', health_threshold: 1.0, ability_profile_ids: b.phases[0].map((p) => `shipboard.boss_profile.${p}`) },
        { phase_id: 'pressure', health_threshold: 0.66, ability_profile_ids: b.phases[1].map((p) => `shipboard.boss_profile.${p}`) },
        { phase_id: 'last_stand', health_threshold: 0.33, ability_profile_ids: b.phases[2].map((p) => `shipboard.boss_profile.${p}`) },
      ],
    };
  }),
};

// ============================================================================
// 10. 54 DYNAMIC SHIPBOARD EVENTS (content/game/shipboard-events.json)
// ============================================================================
const EVENT_DEFINITIONS = [
  // Preserved original 3 events (enriched with category, trigger, gameplay_effects, reward_modifier)
  ['shipboard.event.maintenance_pressure_check', 'ship_maintenance_bay', 'Pressure check', 'A scheduled pressure-check window is approaching.', 120000, 180000, 30000, 45000, 'pressure_control', 'scheduled_window', 'Bulkhead seals cycle across service apron; low-pressure draft lowers stamina regen.', 1.15, 1.1, 1.15],
  ['shipboard.event.transit_service_check', 'ship_transit_concourse', 'Transit service check', 'A scheduled transit service-check window is approaching.', 150000, 210000, 30000, 45000, 'transit_logistics', 'scheduled_window', 'Express mag-tram pauses at center platform while service lockers unlock.', 1.2, 1.15, 1.15],
  ['shipboard.event.reclamation_filter_check', 'ship_reclamation_plant', 'Filter check', 'A scheduled filter-check window is approaching.', 180000, 240000, 30000, 60000, 'decontamination', 'scheduled_window', 'Particulate scrubbers purge main reclamation vats, creating dense mist.', 1.2, 1.15, 1.2],

  // Map 1: Maintenance Bay (+4 -> 5 total)
  ['shipboard.event.maintenance_bulkhead_drop', 'ship_maintenance_bay', 'Bulkhead Pressure Drop', 'Outer hull valve fault detected in Maintenance Bay; emergency bulkheads closing.', 240000, 360000, 30000, 60000, 'pressure_control', 'valve_fault', 'Auxiliary corridors depressurize slightly; oxygen drain increases outside sealed alcoves.', 1.25, 1.2, 1.25],
  ['shipboard.event.maintenance_welder_drones', 'ship_maintenance_bay', 'Rogue Welder Drones', 'Unregistered repair drones have entered active patrol along the repair apron.', 300000, 480000, 25000, 90000, 'automated_drones', 'subroutine_drift', 'Three automated arc-welding drones sweep gantry lanes and drop spare electronics.', 1.3, 1.25, 1.3],
  ['shipboard.event.maintenance_guild_supply_drop', 'ship_maintenance_bay', 'Engineering Guild Tool Drop', 'Guild hoist lowers a sealed fabrication crate onto the main bay floor.', 360000, 540000, 35000, 120000, 'faction_supply_drop', 'hoist_dispatch', 'High-tier salvage and tool cache unlocks for 120s with audible hoist beacon.', 1.4, 1.25, 1.2],
  ['shipboard.event.maintenance_conduit_arc', 'ship_maintenance_bay', 'Power Conduit Arcing', '400V welding bus overcurrent triggered across south service catwalks.', 420000, 600000, 20000, 55000, 'power_grid', 'bus_overload', 'Intermittent electrical arcs light dim tunnels and stun nearby unshielded targets.', 1.25, 1.2, 1.25],

  // Map 2: Transit Concourse (+4 -> 5 total)
  ['shipboard.event.transit_cargo_tram_arrival', 'ship_transit_concourse', 'Armored Cargo Tram Arrival', 'Unscheduled freight car arriving on Track 2 with bonded containers.', 210000, 330000, 30000, 120000, 'transit_logistics', 'tram_signal', 'Armored tram halts for 120s exposing high-value freight lockers and security escorts.', 1.45, 1.3, 1.25],
  ['shipboard.event.transit_security_sweep', 'ship_transit_concourse', 'Directorate Checkpoint Sweep', 'Hull Security Directorate initiating ticket-gate lockdown sweep.', 300000, 460000, 30000, 90000, 'security_lockdown', 'alarm_escalation', 'Turnstile shutters drop and reinforced patrol squad sweeps concourse mezzanine.', 1.3, 1.35, 1.35],
  ['shipboard.event.transit_blackout_reroute', 'ship_transit_concourse', 'Concourse Lighting Reroute', 'Auxiliary tram draw dims overhead luminaires to emergency amber.', 390000, 540000, 20000, 75000, 'power_grid', 'load_shedding', 'Ambient illumination drops 65%; thermal optics and handlamps gain tactical value.', 1.25, 1.15, 1.25],
  ['shipboard.event.transit_airlock_purge', 'ship_transit_concourse', 'Platform Airlock Decontamination', 'Positive-pressure mist flush active in concourse service bypass.', 480000, 660000, 25000, 50000, 'decontamination', 'sensor_trigger', 'Brief visibility reduction along service bypass; clears surface radiation buildup.', 1.2, 1.15, 1.2],

  // Map 3: Reclamation Plant (+4 -> 5 total)
  ['shipboard.event.reclamation_caustic_vent', 'ship_reclamation_plant', 'Caustic Vapor Venting', 'Digester Tank 4 pressure relief venting acrid vapor across lower floor.', 240000, 360000, 30000, 75000, 'thermal_surge', 'tank_overpressure', 'Lower catwalks fill with irritant vapor requiring masks or elevated routing.', 1.3, 1.2, 1.3],
  ['shipboard.event.reclamation_smelter_surge', 'ship_reclamation_plant', 'Induction Smelter Surge', 'Alloy recovery furnace drawing peak current; thermal signature spikes.', 330000, 490000, 25000, 80000, 'power_grid', 'furnace_cycle', 'Intense heat plumes mask IR sights near furnace core and unlock slag hoppers.', 1.35, 1.25, 1.25],
  ['shipboard.event.reclamation_union_cache', 'ship_reclamation_plant', 'Reclamation Union Recovery Drop', 'Union conveyor drops a reclaimed lithium and alloy pallet into Bay B.', 400000, 570000, 35000, 110000, 'faction_supply_drop', 'conveyor_release', 'High-density crafting salvage crate accessible while beacon strobe runs.', 1.45, 1.3, 1.2],
  ['shipboard.event.reclamation_scrubber_drone', 'ship_reclamation_plant', 'Hazardous Scrubber Drone Sweep', 'Autonomous chemical-neutralizer drones patrolling recovery sumps.', 480000, 660000, 25000, 95000, 'automated_drones', 'hazard_protocol', 'Armored scrubber units aggressively clear intruders around primary recovery racks.', 1.35, 1.3, 1.35],

  // Map 4: Hydroponics Ring (+5 -> 5 total)
  ['shipboard.event.hydro_mist_irrigation', 'ship_hydroponics_ring', 'High-Pressure Mist Irrigation', 'Ring-wide aeroponic misting cycle reducing sightlines across grow beds.', 150000, 240000, 30000, 80000, 'agronomy_cycle', 'scheduled_window', 'Dense nutrient fog cuts visual range by 45% and dampens footstep acoustics.', 1.2, 1.15, 1.2],
  ['shipboard.event.hydro_uv_sterilization', 'ship_hydroponics_ring', 'UV-C Sterilization Pulse', 'Canopy UV arrays cycling to full sterilization intensity in Sector East.', 260000, 390000, 35000, 60000, 'decontamination', 'pathogen_alert', 'Uncovered grow lanes inflict rapid thermal/UV strain; shaded service tunnels stay safe.', 1.35, 1.25, 1.3],
  ['shipboard.event.hydro_pollinator_swarm', 'ship_hydroponics_ring', 'Rogue Pollinator Drone Swarm', 'Micro-drone flock disrupted by RF interference near central trellis.', 340000, 510000, 20000, 70000, 'automated_drones', 'rf_interference', 'Sensor-jamming drone clouds degrade optics and trigger guard alert states.', 1.3, 1.2, 1.25],
  ['shipboard.event.hydro_collective_harvest', 'ship_hydroponics_ring', 'Collective Cultivar Dispatch', 'Sealed heirloom specimen pods unlocked at the ring elevator staging pad.', 420000, 600000, 35000, 120000, 'faction_supply_drop', 'harvest_window', 'High-value hydroponics specimens and medical botanicals available for extraction.', 1.5, 1.3, 1.25],
  ['shipboard.event.hydro_co2_flush', 'ship_hydroponics_ring', 'CO2 Enrichment Flush', 'Elevated carbon dioxide dosing active in lower root galleries.', 510000, 690000, 30000, 65000, 'pressure_control', 'growth_boost', 'Sprint stamina cost increases in lower galleries while rare pods mature.', 1.25, 1.2, 1.25],

  // Map 5: Cargo Spine (+5 -> 5 total)
  ['shipboard.event.cargo_gantry_reposition', 'ship_cargo_spine', 'Overhead Gantry Crane Shift', 'Automated container crane relocating heavy freight stacks across Spine Bay.', 160000, 260000, 30000, 90000, 'transit_logistics', 'manifest_queue', 'Moving containers open new flanking bridges and expose locked cargo bays.', 1.35, 1.25, 1.25],
  ['shipboard.event.cargo_zero_g_pocket', 'ship_cargo_spine', 'Spin-Grav Compensator Dip', 'Localized centrifugal damper fault reducing effective gravity along center truss.', 260000, 400000, 30000, 75000, 'pressure_control', 'gyro_drift', 'Jump arcs lengthen and recoil impulse increases slightly in central spine.', 1.4, 1.3, 1.35],
  ['shipboard.event.cargo_salvager_breach', 'ship_cargo_spine', 'Deep-Keel Salvage Drop', 'Salvager cutting crew breaches a sealed pre-launch freight container.', 360000, 520000, 35000, 130000, 'faction_supply_drop', 'torch_breach', 'High-value industrial parts and military salvage accessible amid fierce guards.', 1.55, 1.35, 1.3],
  ['shipboard.event.cargo_maglock_lockdown', 'ship_cargo_spine', 'Freight Mag-Lock Lockdown', 'Customs telemetry flags contraband; Spine blast shutters engage.', 460000, 630000, 30000, 85000, 'security_lockdown', 'customs_flag', 'Primary axial doors seal for 85s forcing maintenance-duct traversal.', 1.35, 1.3, 1.35],
  ['shipboard.event.cargo_loader_patrol', 'ship_cargo_spine', 'Autonomous Loader Sweep', 'Heavy forklift automatons rerouted onto patrol loop along Track C.', 540000, 720000, 25000, 90000, 'automated_drones', 'route_override', 'Armored logistics units block choke lanes and drop servo electronics.', 1.4, 1.3, 1.3],

  // Map 6: Habitat Terrace (+5 -> 5 total)
  ['shipboard.event.hab_curfew_siren', 'ship_hab_terrace', 'Deck Curfew Lockdown', 'Directorate curfew chimes sound across Habitat Terrace residential rings.', 180000, 290000, 30000, 95000, 'security_lockdown', 'curfew_schedule', 'Security shutters close storefront shortcuts and guard sight range rises 20%.', 1.35, 1.3, 1.3],
  ['shipboard.event.hab_blackmarket_drop', 'ship_hab_terrace', 'Free Scavenger Dead-Drop', 'Unmarked service chute delivers contraband optics and barter stash.', 270000, 420000, 35000, 120000, 'faction_supply_drop', 'chute_ping', 'High-tier attachments and credit chits unlock at terrace plaza.', 1.55, 1.4, 1.25],
  ['shipboard.event.hab_brownout_cascade', 'ship_hab_terrace', 'Residential Grid Brownout', 'Habitation sub-station trips; terrace walkways fall to battery emergency glow.', 360000, 520000, 20000, 85000, 'power_grid', 'peak_draw', 'Low visibility across balconies; powered security cameras go offline.', 1.35, 1.25, 1.3],
  ['shipboard.event.hab_atmos_scrub', 'ship_hab_terrace', 'Atrium Air-Scrubber Purge', 'High-velocity ventilation purge sweeps across central habitat promenade.', 450000, 620000, 25000, 60000, 'pressure_control', 'air_quality_spike', 'Loud airflow masks mid-range movement audio while clearing smoke.', 1.25, 1.2, 1.2],
  ['shipboard.event.hab_tram_express', 'ship_hab_terrace', 'Terrace Express Supply Car', 'Bonded medical and ration shuttle docks at North Terrace platform.', 540000, 720000, 30000, 110000, 'transit_logistics', 'shuttle_docking', 'Temporary lootable shuttle interior with heightened security patrol.', 1.45, 1.35, 1.3],

  // Map 7: Medbay Quarantine (+4 -> 4 total)
  ['shipboard.event.medbay_quarantine_seal', 'ship_medbay_quarantine', 'Emergency Quarantine Seal', 'Bio-containment sensors tripped; Ward C airlocks locking down.', 170000, 280000, 30000, 95000, 'quarantine', 'bio_sensor', 'Primary ward doors seal; bypass vents remain open and bio-hazards intensify.', 1.45, 1.35, 1.4],
  ['shipboard.event.medbay_decon_cycle', 'ship_medbay_quarantine', 'Airlock Decontamination Cycle', 'Vaporized peroxide flush running through main triage vestibules.', 280000, 420000, 30000, 70000, 'decontamination', 'sterile_timer', 'Dense sterilant mist obscures sightlines and clears bleed/toxin effects.', 1.35, 1.25, 1.3],
  ['shipboard.event.medbay_corps_supply', 'ship_medbay_quarantine', 'Medical Corps Trauma Cache', 'Automated pharmacy lift delivers sealed trauma injectors to Triage Hub.', 390000, 560000, 35000, 120000, 'faction_supply_drop', 'pharmacy_dispatch', 'Epic medical supplies and chelation kits unlock under security beacon.', 1.6, 1.35, 1.3],
  ['shipboard.event.medbay_triage_drones', 'ship_medbay_quarantine', 'Rogue Orderly Drones', 'Sterilization drones misclassify armed intruders as bio-contaminants.', 500000, 680000, 25000, 90000, 'automated_drones', 'triage_fault', 'Fast hovering drones patrol corridors with strobe disorientation emitters.', 1.45, 1.35, 1.35],

  // Map 8: Agronomy Vault (+4 -> 4 total)
  ['shipboard.event.agronomy_cryo_seed_cycle', 'ship_agronomy_vault', 'Seed-Bank Cryo Purge', 'Liquid nitrogen transfer venting cold fog across seed-storage aisles.', 180000, 300000, 30000, 80000, 'cryo_leak', 'thermal_balance', 'Floor-level cryogenic mist chills movement and reduces thermal visibility.', 1.45, 1.3, 1.35],
  ['shipboard.event.agronomy_syndicate_auction', 'ship_agronomy_vault', 'Quartermaster Vault Opening', 'Timed vault solenoid unlocks bonded syndicate specimen locker.', 300000, 450000, 40000, 130000, 'faction_supply_drop', 'vault_timer', 'Rare valuables, seed pods, and armor rigs unlocked; alerts nearby patrols.', 1.65, 1.45, 1.35],
  ['shipboard.event.agronomy_harvester_sweep', 'ship_agronomy_vault', 'Automated Harvester Sweep', 'Rail-mounted gantry harvesters sweeping through central vault aisles.', 420000, 580000, 25000, 85000, 'automated_drones', 'harvest_cycle', 'Heavy moving machinery blocks center sightlines and forces lateral movement.', 1.4, 1.3, 1.35],
  ['shipboard.event.agronomy_humidity_spike', 'ship_agronomy_vault', 'Vault Containment Seal', 'Barometric lock engages to preserve negative pressure around pathogen lab.', 530000, 710000, 30000, 80000, 'quarantine', 'barometric_alert', 'Extraction hold extends +2s during containment while loot quality rises.', 1.5, 1.4, 1.4],

  // Map 9: Reactor Annulus (+4 -> 4 total)
  ['shipboard.event.reactor_plasma_surge', 'ship_reactor_annulus', 'Plasma Conduit Surge', 'Magnetic confinement ripple surging across Annulus Ring conduits.', 180000, 300000, 35000, 80000, 'power_grid', 'plasma_ripple', 'High electromagnetic interference scrambles HUD compass; exposed coils arc.', 1.65, 1.5, 1.5],
  ['shipboard.event.reactor_rad_vent', 'ship_reactor_annulus', 'Radiation Shielding Vent', 'Neutron flux spike detected along inner torus inspection gallery.', 310000, 460000, 35000, 90000, 'thermal_surge', 'flux_spike', 'Inner ring requires radiation vests or chelators; rare reactor parts unlock.', 1.75, 1.55, 1.55],
  ['shipboard.event.reactor_coolant_dump', 'ship_reactor_annulus', 'Emergency Coolant Flash', 'Superheated steam clouds erupt across lower heat-exchanger bays.', 440000, 600000, 25000, 75000, 'thermal_surge', 'coolant_relief', 'Thermal optics saturate in steam plumes; lowers fire hazard on upper deck.', 1.55, 1.4, 1.45],
  ['shipboard.event.reactor_astrogation_drop', 'ship_reactor_annulus', 'Astrogation Telemetry Core Drop', 'Shielded core carrier arrives via high-speed reactor rail tube.', 550000, 730000, 40000, 130000, 'faction_supply_drop', 'rail_delivery', 'Prototype electronics and reactor components unlocked under high alert.', 1.85, 1.6, 1.5],

  // Map 10: Security Citadel (+4 -> 4 total)
  ['shipboard.event.citadel_martial_lockdown', 'ship_security_citadel', 'Citadel Martial Lockdown', 'Red-alert garrison protocol sealing outer bulkhead gates.', 190000, 310000, 35000, 100000, 'security_lockdown', 'garrison_alert', 'Blast doors cycle; elite Directorate patrols converge on armory plaza.', 1.7, 1.6, 1.6],
  ['shipboard.event.citadel_armory_unlock', 'ship_security_citadel', 'Directorate Armory Rotation', 'Automated munitions rack rotates fresh rail rifles into issuance bay.', 320000, 470000, 40000, 130000, 'faction_supply_drop', 'armory_cycle', 'High-tier weapons, Class 5-6 armor, and AP ammo available for 130s.', 1.9, 1.6, 1.5],
  ['shipboard.event.citadel_sentry_grid', 'ship_security_citadel', 'Automated Sentry Grid Activation', 'Corridor tracking lasers and turret spotlights sweep inner courtyard.', 450000, 620000, 30000, 90000, 'automated_drones', 'intrusion_detected', 'Laser tripwires mark sightlines; disabling junction panels yields epic tech.', 1.7, 1.55, 1.55],
  ['shipboard.event.citadel_emp_countermeasure', 'ship_security_citadel', 'Citadel EMP Pulse', 'Localized electronic-warfare pulse discharges across central atrium.', 560000, 750000, 30000, 60000, 'power_grid', 'ew_discharge', 'Powered optics flicker for 15s while armored vault locks reset open.', 1.75, 1.5, 1.55],

  // Map 11: Cryo Vaults (+4 -> 4 total)
  ['shipboard.event.cryo_coolant_breach', 'ship_cryo_vaults', 'Cryogenic Manifold Leak', 'Sub-zero helium-nitrogen vapor flooding Stasis Bay 3 walkways.', 190000, 310000, 35000, 90000, 'cryo_leak', 'manifold_rupture', 'Extreme cold degrades weapon reload speed 15% and shrouds stasis pods.', 1.75, 1.55, 1.6],
  ['shipboard.event.cryo_thermal_cycle', 'ship_cryo_vaults', 'Stasis Pod Thermal Check', 'Automated defrost heaters warm maintenance catwalks across vault spine.', 320000, 480000, 30000, 80000, 'thermal_surge', 'pod_diagnostics', 'Warm vapor rises sharply; reveals hidden vault bypass hatches.', 1.6, 1.45, 1.5],
  ['shipboard.event.cryo_steward_archive', 'ship_cryo_vaults', 'Stewardship Archive Release', 'Pre-launch Terran heritage vault opens for routine inspection.', 450000, 620000, 40000, 130000, 'faction_supply_drop', 'archive_window', 'Legendary Terran valuables and prototype data cores spawn inside archive.', 1.95, 1.7, 1.55],
  ['shipboard.event.cryo_vacuum_seal', 'ship_cryo_vaults', 'Outer Hull Pressure Test', 'Cryo perimeter bulkhead isolating outer inspection ring.', 570000, 760000, 35000, 85000, 'pressure_control', 'hull_integrity_test', 'Outer ring drops to partial vacuum; EVA helmets prevent stamina drain.', 1.75, 1.6, 1.6],

  // Map 12: Command Deck (+4 -> 4 total)
  ['shipboard.event.command_override_sweep', 'ship_command_deck', 'Command Override Sweep', 'AI Custodian initiates bridge-wide authorization scan and lockdown.', 200000, 320000, 35000, 105000, 'command_override', 'custodian_protocol', 'Security shutters cycle dynamically; Custodian alert level peaks across bridge.', 1.9, 1.75, 1.75],
  ['shipboard.event.command_tactical_vault', 'ship_command_deck', 'Admiral Tactical Locker Unlock', 'Bridge cipher rotation unlocks Command Cadre prototype weapons vault.', 330000, 490000, 40000, 135000, 'faction_supply_drop', 'cipher_rotation', 'Prototype Gauss rifles, Class 6 exo-braces, and navigation cores accessible.', 2.1, 1.85, 1.7],
  ['shipboard.event.command_decel_burn_tremor', 'ship_command_deck', 'Attitude Thruster Burn Tremor', 'Course-correction RCS burn vibrates upper Command Deck structural ribs.', 460000, 640000, 25000, 65000, 'pressure_control', 'course_correction', 'Low-frequency vibration subtly sways scoped aim and shifts loose cover.', 1.75, 1.6, 1.65],
  ['shipboard.event.command_aux_power_cut', 'ship_command_deck', 'Bridge Tactical Blackout', 'Power diverted to forward shield array; Command Deck drops to red tactical lights.', 580000, 780000, 30000, 95000, 'power_grid', 'shield_diversion', 'Red combat lighting favors thermal sights; unlocks emergency bridge escape vents.', 1.95, 1.75, 1.75],
];

const eventsDocument = {
  schema_version: 1,
  event_catalog_id: 'proxima.shipboard.event-proposals',
  event_catalog_version: '1.0.0',
  gameplay_catalog_id: 'proxima.shipboard.first_playable',
  gameplay_catalog_version: '1.0.0',
  events: EVENT_DEFINITIONS.map(([
    event_id, map_id, title, notice, start_min_ms, start_max_ms, warning_ms, duration_ms,
    category, trigger_type, summary, loot_mult, credit_mult, xp_mult,
  ]) => ({
    event_id,
    map_id,
    title,
    notice,
    start_min_ms,
    start_max_ms,
    warning_ms,
    duration_ms,
    category,
    trigger: {
      type: trigger_type,
      condition: `raid_elapsed_between_${Math.round(start_min_ms / 1000)}s_and_${Math.round(start_max_ms / 1000)}s`,
      probability: category === 'faction_supply_drop' ? 0.45 : category === 'security_lockdown' ? 0.6 : 0.75,
    },
    gameplay_effects: {
      hazard_type: category,
      visibility_modifier: ['decontamination', 'power_grid', 'agronomy_cycle', 'cryo_leak'].includes(category) ? 0.55 : 1.0,
      movement_modifier: ['pressure_control', 'cryo_leak'].includes(category) ? 0.88 : 1.0,
      door_state_override: ['security_lockdown', 'quarantine', 'command_override'].includes(category) ? 'bulkheads_locked' : 'normal',
      ai_alert_delta: ['security_lockdown', 'automated_drones', 'command_override', 'faction_supply_drop'].includes(category) ? 1 : 0,
      extraction_delay_seconds: ['quarantine', 'command_override'].includes(category) ? 2 : 0,
      summary,
    },
    reward_modifier: {
      loot_quality_multiplier: loot_mult,
      credit_bonus_multiplier: credit_mult,
      xp_bonus_multiplier: xp_mult,
      bonus_loot_tags: [category, map_id],
    },
  })),
};

// ============================================================================
// 11. 8 HIDEOUT STATIONS (Levels 1-5 each)
// ============================================================================
const salvagePool = itemsByCategory.get('barter_salvage');
const elecPool = itemsByCategory.get('electronics');
const toolsPool = itemsByCategory.get('tools');
const medPool = itemsByCategory.get('medical');
const reactorPool = itemsByCategory.get('reactor_parts');
const hydroPool = itemsByCategory.get('hydroponics_specimens');

const STATION_SEEDS = [
  { id: 'station.workbench', name: 'Fabrication Workbench', desc: 'Machining bench for repairing gear, converting ammunition, and fabricating weapon parts.', pool: toolsPool, bonus_key: 'craft_speed_bonus_pct', bonus_step: 8 },
  { id: 'station.medbay', name: 'Triage Medbay', desc: 'Sterile recovery bay that synthesizes trauma injectors and accelerates post-raid healing.', pool: medPool, bonus_key: 'health_regen_bonus_pct', bonus_step: 12 },
  { id: 'station.air_scrubber', name: 'Closed-Loop Air Scrubber', desc: 'High-capacity HEPA and chemical scrubber improving oxygen endurance and filter recycling.', pool: salvagePool, bonus_key: 'stamina_recovery_bonus_pct', bonus_step: 10 },
  { id: 'station.power_tap', name: 'Auxiliary Power Tap', desc: 'Ship-bus transformer tap powering all hideout modules and recharging capacitor cells.', pool: reactorPool, bonus_key: 'power_efficiency_bonus_pct', bonus_step: 10 },
  { id: 'station.stash_rack', name: 'Modular Stash Rack', desc: 'Bulkhead-bolted high-density storage lockers expanding durable stash slot capacity.', pool: salvagePool, bonus_key: 'extra_stash_slots', bonus_step: 24 },
  { id: 'station.armory_lathe', name: 'Precision Armory Lathe', desc: 'CNC gunsmithing lathe for machining optics mounts, barrels, and custom firearms.', pool: elecPool, bonus_key: 'weapon_repair_efficiency_pct', bonus_step: 9 },
  { id: 'station.hydro_synth', name: 'Micro Hydro-Synth Bay', desc: 'Compact aeroponic rack growing rations, botanicals, and biochemical precursors.', pool: hydroPool, bonus_key: 'ration_yield_bonus_pct', bonus_step: 15 },
  { id: 'station.comms_relay', name: 'Deck Comms & Intel Relay', desc: 'Encrypted telemetry terminal decoding keycards, reducing insurance returns, and boosting quest XP.', pool: elecPool, bonus_key: 'quest_xp_bonus_pct', bonus_step: 6 },
];

const hideoutStations = STATION_SEEDS.map((st, sIdx) => ({
  station_id: st.id,
  display_name: st.name,
  description: st.desc,
  max_level: 5,
  levels: [1, 2, 3, 4, 5].map((lvl) => {
    const reqItems = [
      { definition_id: st.pool[(sIdx * 13 + lvl * 5) % st.pool.length].definition_id, quantity: Math.min(st.pool[(sIdx * 13 + lvl * 5) % st.pool.length].max_stack_quantity, lvl + 1) },
      { definition_id: salvagePool[(sIdx * 19 + lvl * 7) % salvagePool.length].definition_id, quantity: Math.min(salvagePool[(sIdx * 19 + lvl * 7) % salvagePool.length].max_stack_quantity, lvl * 2) },
      { definition_id: elecPool[(sIdx * 11 + lvl * 9) % elecPool.length].definition_id, quantity: Math.min(elecPool[(sIdx * 11 + lvl * 9) % elecPool.length].max_stack_quantity, lvl) },
    ];
    const prereqs = [];
    if (lvl > 1) prereqs.push({ station_id: st.id, level: lvl - 1 });
    if (st.id !== 'station.power_tap' && lvl >= 2) prereqs.push({ station_id: 'station.power_tap', level: lvl - 1 });

    return {
      level: lvl,
      required_player_level: (lvl - 1) * 10 + 1,
      upgrade_cost_credits: 4500 * lvl * lvl + sIdx * 1000,
      upgrade_time_minutes: lvl * 20,
      prerequisite_stations: prereqs,
      required_items: reqItems,
      passive_bonuses: {
        [st.bonus_key]: st.bonus_step * lvl,
        energy_draw_kw: st.id === 'station.power_tap' ? -15 * lvl : 2 * lvl,
      },
    };
  }),
}));

// ============================================================================
// 12. 1,040 CRAFTING RECIPES (130 per Hideout station across all 8 stations)
// ============================================================================
const rationsPool = itemsByCategory.get('rations');
const craftingRecipes = [];

const STATION_OUTPUT_POOLS = {
  'station.workbench': [...toolsPool, ...salvagePool, ...generatedAmmoItems],
  'station.medbay': medPool,
  'station.air_scrubber': [...salvagePool, ...reactorPool],
  'station.power_tap': [...elecPool, ...reactorPool],
  'station.stash_rack': [...armor, ...salvagePool],
  'station.armory_lathe': [...weapons, ...attachments],
  'station.hydro_synth': [...hydroPool, ...rationsPool],
  'station.comms_relay': [...keycardsPool, ...elecPool, ...valuablesPool],
};

for (let sIdx = 0; sIdx < STATION_SEEDS.length; sIdx += 1) {
  const st = STATION_SEEDS[sIdx];
  const outPool = STATION_OUTPUT_POOLS[st.id];
  for (let i = 0; i < 130; i += 1) {
    const outObj = outPool[(i * 3 + sIdx * 7) % outPool.length];
    const outItem = itemById.get(outObj.definition_id);
    const stationLevel = (i % 5) + 1;
    const tier = Math.min(6, Math.max(1, outItem.tier));

    // Select 2–3 distinct valid input items (never equal to output item)
    const inCandidates = [
      salvagePool[(sIdx * 31 + i * 7) % salvagePool.length],
      elecPool[(sIdx * 23 + i * 5) % elecPool.length],
      toolsPool[(sIdx * 17 + i * 3) % toolsPool.length],
      hydroPool[(sIdx * 13 + i * 11) % hydroPool.length],
      reactorPool[(sIdx * 19 + i * 13) % reactorPool.length],
    ].filter((cand) => cand.definition_id !== outItem.definition_id);

    const inputs = [];
    const usedInputIds = new Set();
    const numInputs = tier >= 4 ? 3 : 2;
    for (const cand of inCandidates) {
      if (inputs.length >= numInputs) break;
      if (usedInputIds.has(cand.definition_id)) continue;
      usedInputIds.add(cand.definition_id);
      inputs.push({
        definition_id: cand.definition_id,
        quantity: Math.min(cand.max_stack_quantity, 1 + ((i + tier) % 3)),
      });
    }

    const outQty = outItem.category === 'ammunition'
      ? Math.min(outItem.max_stack_quantity, 20)
      : outItem.max_stack_quantity >= 4 ? 2 : 1;

    craftingRecipes.push({
      recipe_id: `proxima.recipe.${st.id.split('.')[1]}.${String(i + 1).padStart(3, '0')}`,
      display_name: `Fabricate ${outItem.display_name}`,
      station_id: st.id,
      required_station_level: stationLevel,
      craft_time_seconds: 30 + stationLevel * 45 + (i % 6) * 15,
      inputs,
      outputs: [{ definition_id: outItem.definition_id, quantity: outQty }],
      xp_reward: 60 + tier * 45 + stationLevel * 25,
      tier,
      unlock_source: stationLevel === 1 && i < 20 ? 'default_station_unlock' : 'station_level_or_quest',
    });
  }
}

// ============================================================================
// 13. 105 QUEST CHAINS CONTAINING 525 QUESTS (120+ HOURS TOTAL PROGRESSION)
// ============================================================================
const CHAIN_PHASES = [
  { phase: 'beginning', count: 33, maps: MAPS.slice(0, 4), lvl_start: 1, lvl_end: 18, mins_per_quest: 12 }, // 33*5*12m = 33h
  { phase: 'mid_game', count: 38, maps: MAPS.slice(4, 8), lvl_start: 19, lvl_end: 40, mins_per_quest: 14 }, // 38*5*14m = 44.3h
  { phase: 'end_game', count: 34, maps: MAPS.slice(8, 12), lvl_start: 41, lvl_end: 60, mins_per_quest: 16 }, // 34*5*16m = 45.3h
];
// Total estimated progression hours = ~122.7 hours (>= 110 hours)!

const CHAIN_THEMES = [
  'Pressure Seal Audit', 'Bulkhead Telemetry Sweep', 'Salvage Recovery Contract', 'Air-Loop Diagnostics',
  'Transit Manifest Trail', 'Smuggler Cache Interception', 'Reactor Bus Stabilization', 'Quarantine Sample Extraction',
  'Cryo Pod Integrity Check', 'Armory Inventory Reclamation', 'Hull Patch Logistics', 'Canopy Oxygen Balance',
  'Freight Spine Clearance', 'Terrace Ration Enforcement', 'Black-Box Signal Hunt', 'Directorate Warrant Execution',
  'Astrogation Array Calibration', 'Deep-Keel Cut-and-Run', 'Seed Vault Contingency', 'Command Cipher Recovery',
  'Power Conduit Restoration', 'Thermal Plume Survey', 'Security Beacon Override', 'Emergency Evacuation Drill',
  'Contraband Ledger Seizure', 'Sub-Deck Drone Purge', 'Life-Support Relay Fix', 'Forged Keycard Crackdown',
  'Radiation Scrub Operation', 'Zero-G Tether Extraction', 'Stasis Corridor Sweep', 'Mutiny Intel Dossier',
  'Coolant Manifold Defense', 'Pre-Launch Relic Retrieval', 'Orbital Decel Prep',
];

const QUEST_STEP_TITLES = [
  'Reconnaissance Sweep',
  'Component Acquisition',
  'Hostile Clearance',
  'Event Endurance',
  'High-Value Extraction',
];

const questChains = [];
const quests = [];
const phaseAnchorQuestIds = { beginning: [], mid_game: [], end_game: [] };
let chainCounter = 0;

for (const phaseSpec of CHAIN_PHASES) {
  for (let c = 0; c < phaseSpec.count; c += 1) {
    chainCounter += 1;
    const map = phaseSpec.maps[c % phaseSpec.maps.length];
    const faction = factions[(chainCounter - 1) % factions.length];
    const theme = CHAIN_THEMES[(chainCounter - 1) % CHAIN_THEMES.length];
    const chainId = `proxima.chain.${phaseSpec.phase}.${String(chainCounter).padStart(3, '0')}`;
    const mapBosses = bossRosterDocument.bosses.filter((b) => b.assigned_sector_id === map.map_id);
    const mapEvents = eventsDocument.events.filter((e) => e.map_id === map.map_id);
    const chainQuestIds = [];

    let prevQuestId = null;
    if (phaseSpec.phase === 'mid_game' && phaseAnchorQuestIds.beginning.length > 0) {
      prevQuestId = phaseAnchorQuestIds.beginning[c % phaseAnchorQuestIds.beginning.length];
    } else if (phaseSpec.phase === 'end_game' && phaseAnchorQuestIds.mid_game.length > 0) {
      prevQuestId = phaseAnchorQuestIds.mid_game[c % phaseAnchorQuestIds.mid_game.length];
    }

    const baseLevel = Math.round(lerp(phaseSpec.lvl_start, phaseSpec.lvl_end - 2, c / Math.max(1, phaseSpec.count - 1)));
    let chainMinutes = 0;

    for (let step = 1; step <= 5; step += 1) {
      const questId = `proxima.quest.${String(chainCounter).padStart(3, '0')}_${step}`;
      chainQuestIds.push(questId);
      const recLevel = Math.min(60, baseLevel + Math.floor((step - 1) / 2));
      const estMins = phaseSpec.mins_per_quest + (step === 5 ? 4 : step === 1 ? -2 : 0);
      chainMinutes += estMins;

      const collectItem = items[(chainCounter * 37 + step * 19) % items.length];
      const rewardItem = items[(chainCounter * 43 + step * 29) % items.length];
      const unlockRecipe = craftingRecipes[(chainCounter * 9 + step) % craftingRecipes.length];
      const visitIndex = Math.floor(c / phaseSpec.maps.length);
      const targetBoss = mapBosses[visitIndex % mapBosses.length];
      const targetEvent = mapEvents[visitIndex % mapEvents.length];

      let objectives;
      if (step === 1) {
        objectives = [
          { type: 'interact_marker', map_id: map.map_id, marker_id: map.map_id === 'ship_transit_concourse' ? 'PrimaryManifest' : map.map_id === 'ship_reclamation_plant' ? 'PrimaryRecovery' : 'PrimaryParcel', count: 1 },
          { type: 'extract', map_id: map.map_id, count: 1 },
        ];
      } else if (step === 2) {
        objectives = [
          { type: 'collect_item', definition_id: collectItem.definition_id, count: Math.min(collectItem.max_stack_quantity, 2) },
          { type: 'extract', map_id: map.map_id, count: 1 },
        ];
      } else if (step === 3) {
        objectives = [
          { type: 'eliminate_guards', map_id: map.map_id, count: 3 + (phaseSpec.phase === 'end_game' ? 4 : phaseSpec.phase === 'mid_game' ? 2 : 0) },
          { type: 'extract', map_id: map.map_id, count: 1 },
        ];
      } else if (step === 4) {
        objectives = [
          { type: 'survive_event', map_id: map.map_id, event_id: targetEvent.event_id, count: 1 },
          { type: 'extract', map_id: map.map_id, count: 1 },
        ];
      } else {
        objectives = [
          { type: 'eliminate_boss', map_id: map.map_id, boss_id: targetBoss.boss_id, count: 1 },
          { type: 'extract', map_id: map.map_id, count: 1 },
        ];
      }

      const prereqs = prevQuestId ? [prevQuestId] : [];
      const phaseMult = phaseSpec.phase === 'end_game' ? 3 : phaseSpec.phase === 'mid_game' ? 2 : 1;

      quests.push({
        quest_id: questId,
        chain_id: chainId,
        chain_order: step,
        title: `${theme} — Part ${step}: ${QUEST_STEP_TITLES[step - 1]}`,
        description: `${faction.display_name} directive in ${map.name}: complete ${QUEST_STEP_TITLES[step - 1].toLowerCase()} and return safely to shipboard shelter.`,
        progression_phase: phaseSpec.phase,
        faction_id: faction.faction_id,
        map_id: map.map_id,
        recommended_level: recLevel,
        estimated_minutes: estMins,
        prerequisite_quest_ids: prereqs,
        objectives,
        rewards: {
          xp: 450 * phaseMult + step * 250 + recLevel * 30,
          credits: 1800 * phaseMult + step * 950 + recLevel * 120,
          faction_standing_delta: 60 + step * 30,
          item_rewards: [{ definition_id: rewardItem.definition_id, quantity: 1 }],
          unlocked_item_ids: step === 5 ? [faction.trader_unlock_item_ids[c % faction.trader_unlock_item_ids.length]] : [],
          unlocked_recipe_ids: step >= 3 ? [unlockRecipe.recipe_id] : [],
        },
      });

      prevQuestId = questId;
    }

    if (c < 12) {
      phaseAnchorQuestIds[phaseSpec.phase].push(chainQuestIds[4]);
    }

    questChains.push({
      chain_id: chainId,
      title: `${map.name}: ${theme}`,
      progression_phase: phaseSpec.phase,
      faction_id: faction.faction_id,
      primary_map_id: map.map_id,
      estimated_hours: round2(chainMinutes / 60),
      quest_ids: chainQuestIds,
    });
  }
}

const totalProgressionHours = round2(quests.reduce((sum, q) => sum + q.estimated_minutes, 0) / 60);

// ============================================================================
// 14. BALANCE, XP CURVE (L1-60, 118+h), FORMULAS, & 68 LOOT TABLES
// ============================================================================
const xpCurve = [];
let cumulativeXp = 0;
let cumulativeHours = 0;
for (let level = 1; level <= 60; level += 1) {
  const deltaXp = level === 1 ? 0 : Math.round(650 * Math.pow(level, 1.55));
  const deltaHours = level === 1 ? 0 : round2(0.45 + level * 0.052);
  cumulativeXp += deltaXp;
  cumulativeHours = round2(cumulativeHours + deltaHours);
  xpCurve.push({
    level,
    xp_for_next_level: deltaXp,
    cumulative_xp: cumulativeXp,
    estimated_cumulative_hours: cumulativeHours,
    progression_phase: level <= 18 ? 'beginning' : level <= 40 ? 'mid_game' : 'end_game',
    stash_slot_bonus: level % 10 === 0 ? 10 : 0,
  });
}

const lootTables = [];
const CONTAINER_TIERS = [
  { key: 'industrial_crate', categories: ['barter_salvage', 'tools', 'ammunition', 'weapon'], rolls: [2, 4] },
  { key: 'medical_cabinet', categories: ['medical', 'rations', 'hydroponics_specimens'], rolls: [2, 3] },
  { key: 'tech_locker', categories: ['electronics', 'attachment', 'reactor_parts', 'keys_keycards'], rolls: [2, 4] },
  { key: 'high_value_vault', categories: ['valuables', 'weapon', 'armor', 'keys_keycards', 'reactor_parts'], rolls: [3, 5] },
];

for (const map of MAPS) {
  for (const ct of CONTAINER_TIERS) {
    const eligible = items.filter((it) =>
      ct.categories.includes(it.category)
      && it.tier >= map.tier_min
      && it.tier <= map.tier_max);
    const entries = [];
    const seen = new Set();
    for (let i = 0; i < Math.min(20, eligible.length); i += 1) {
      const candidate = eligible[(i * 7 + map.tier_min * 13) % eligible.length];
      if (seen.has(candidate.definition_id)) continue;
      seen.add(candidate.definition_id);
      const rarityInfo = RARITIES.find((r) => r.id === candidate.rarity);
      entries.push({
        definition_id: candidate.definition_id,
        weight: Math.max(1, Math.round(rarityInfo.weight * 2)),
        min_qty: 1,
        max_qty: Math.min(candidate.max_stack_quantity, candidate.category === 'ammunition' ? 20 : 2),
      });
    }
    lootTables.push({
      loot_table_id: `loot.${map.map_id}.${ct.key}`,
      scope: 'map_container',
      map_id: map.map_id,
      container_type: ct.key,
      tier_range: [map.tier_min, map.tier_max],
      roll_count_min: ct.rolls[0],
      roll_count_max: ct.rolls[1],
      entries,
    });
  }
}

for (const boss of bossRosterDocument.bosses) {
  const tierFloor = boss.progression_tier === 'end_game' ? 4 : boss.progression_tier === 'mid_game' ? 3 : 1;
  const eligible = items.filter((it) => it.tier >= tierFloor && ['weapon', 'armor', 'attachment', 'valuables', 'keys_keycards', 'reactor_parts'].includes(it.category));
  const entries = boss.rewards.guaranteed_drops.map((d) => ({
    definition_id: d.definition_id,
    weight: 100,
    min_qty: d.min_qty,
    max_qty: d.max_qty,
  }));
  const seen = new Set(entries.map((e) => e.definition_id));
  for (let i = 0; i < 12; i += 1) {
    const candidate = eligible[(i * 19 + boss.combat_profile.armor_class * 11) % eligible.length];
    if (!candidate || seen.has(candidate.definition_id)) continue;
    seen.add(candidate.definition_id);
    entries.push({
      definition_id: candidate.definition_id,
      weight: Math.max(5, 45 - i * 3),
      min_qty: 1,
      max_qty: 1,
    });
  }
  lootTables.push({
    loot_table_id: boss.rewards.loot_table_id,
    scope: 'boss_drop',
    map_id: boss.assigned_sector_id,
    boss_id: boss.boss_id,
    tier_range: [tierFloor, 6],
    roll_count_min: 4,
    roll_count_max: 6,
    entries,
  });
}

const balanceDocument = {
  schema_version: 1,
  catalog_id: 'proxima.shipboard.beta_balance',
  catalog_version: '1.0.0',
  rarity_weights: RARITIES,
  progression_xp_curve: {
    max_level: 60,
    total_estimated_hours: xpCurve[xpCurve.length - 1].estimated_cumulative_hours,
    quest_path_estimated_hours: totalProgressionHours,
    levels: xpCurve,
  },
  economy_formulas: {
    insurance: {
      base_premium_rate: 0.14,
      tier_multiplier_per_tier: 0.025,
      standing_discount_cap_pct: 20,
      return_window_hours_min: 12,
      return_window_hours_max: 36,
      base_return_probability_unlooted: 0.95,
      formula_doc: 'premium = item_value * (base_premium_rate + (tier - 1) * tier_multiplier_per_tier) * (1 - standing_discount_pct / 100)',
    },
    marketplace: {
      base_listing_fee_rate: 0.05,
      transaction_tax_rate: 0.08,
      standing_fee_reduction_max_pct: 35,
      min_listing_price_ratio: 0.35,
      max_listing_price_ratio: 4.5,
      listing_duration_hours: 48,
      formula_doc: 'listing_fee = ask_price * base_listing_fee_rate * (1 - standing_fee_reduction_pct / 100) * deviation_factor',
    },
    trader_pricing: {
      sell_to_trader_buyback_ratio: 0.52,
      repair_cost_per_durability_point_ratio: 0.0085,
      formula_doc: 'buy_price = base_value * (1 - faction_discount_pct / 100); sell_price = base_value * sell_to_trader_buyback_ratio',
    },
    ballistics_and_armor: {
      penetration_threshold_per_class: [0, 15, 28, 42, 56, 70, 84],
      blunt_damage_ratio_on_stop: 0.18,
      durability_loss_per_hit_base: 4.5,
    },
  },
  maps: MAPS.map((m) => ({
    map_id: m.map_id,
    display_name: m.name,
    map_package: m.package,
    progression_phase: m.phase,
    loot_tier_range: [m.tier_min, m.tier_max],
    controlling_faction_id: m.faction_id,
    loot_table_ids: CONTAINER_TIERS.map((ct) => `loot.${m.map_id}.${ct.key}`),
  })),
  loot_tables: lootTables,
};

// ============================================================================
// 15. WRITE ALL FILES & COMPUTE SHA-256 MANIFEST
// ============================================================================
mkdirSync(DB_DIR, { recursive: true });

function writeJson(filePath, data) {
  const content = `${JSON.stringify(data, null, 2)}\n`;
  writeFileSync(filePath, content, 'utf8');
  return {
    sha256: createHash('sha256').update(content, 'utf8').digest('hex'),
    bytes: Buffer.byteLength(content, 'utf8'),
  };
}

const filesMeta = {};

function record(relPath, absPath, data, recordCount) {
  const info = writeJson(absPath, data);
  filesMeta[relPath] = { ...info, record_count: recordCount };
}

record('content/game/bosses/shipboard-boss-roster.json', BOSS_PATH, bossRosterDocument, bossRosterDocument.bosses.length);
record('content/game/shipboard-events.json', EVENTS_PATH, eventsDocument, eventsDocument.events.length);
record('content/game/database/factions.json', join(DB_DIR, 'factions.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.factions', catalog_version: '1.0.0', factions }, factions.length);
record('content/game/database/weapons.json', join(DB_DIR, 'weapons.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.weapons', catalog_version: '1.0.0', weapons }, weapons.length);
record('content/game/database/attachments.json', join(DB_DIR, 'attachments.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.attachments', catalog_version: '1.0.0', attachments }, attachments.length);
record('content/game/database/armor.json', join(DB_DIR, 'armor.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.armor', catalog_version: '1.0.0', armor }, armor.length);
record('content/game/database/items.json', join(DB_DIR, 'items.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.items', catalog_version: '1.0.0', items }, items.length);
record('content/game/database/hideout-stations.json', join(DB_DIR, 'hideout-stations.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.hideout_stations', catalog_version: '1.0.0', stations: hideoutStations }, hideoutStations.length);
record('content/game/database/crafting-recipes.json', join(DB_DIR, 'crafting-recipes.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.crafting_recipes', catalog_version: '1.0.0', recipes: craftingRecipes }, craftingRecipes.length);
record('content/game/database/quests.json', join(DB_DIR, 'quests.json'), { schema_version: 1, catalog_id: 'proxima.shipboard.quests', catalog_version: '1.0.0', total_estimated_hours: totalProgressionHours, quest_chains: questChains, quests }, quests.length);
record('content/game/database/balance-and-loot-tables.json', join(DB_DIR, 'balance-and-loot-tables.json'), balanceDocument, lootTables.length);

for (const [rel, abs, count] of [
  ['content/game/shipboard-catalog.json', CATALOG_PATH, shipboardCatalog.missions.length],
  ['Config/local-raids.json', LOCAL_RAIDS_PATH, JSON.parse(readFileSync(LOCAL_RAIDS_PATH, 'utf8')).raids.length],
]) {
  const raw = readFileSync(abs, 'utf8');
  filesMeta[rel] = {
    sha256: createHash('sha256').update(raw, 'utf8').digest('hex'),
    bytes: Buffer.byteLength(raw, 'utf8'),
    record_count: count,
  };
}

const manifest = {
  schema_version: 1,
  catalog_id: 'proxima.shipboard.beta_database_manifest',
  catalog_version: '1.0.0',
  generated_by: 'tools/content-validator/bin/generate-beta-database.js',
  counts: {
    maps: MAPS.length,
    factions: factions.length,
    weapons: weapons.length,
    attachments: attachments.length,
    armor: armor.length,
    items: items.length,
    quest_chains: questChains.length,
    quests: quests.length,
    progression_hours: totalProgressionHours,
    xp_curve_hours: xpCurve[xpCurve.length - 1].estimated_cumulative_hours,
    crafting_recipes: craftingRecipes.length,
    hideout_stations: hideoutStations.length,
    bosses: bossRosterDocument.bosses.length,
    dynamic_events: eventsDocument.events.length,
    loot_tables: lootTables.length,
  },
  files: filesMeta,
};

writeJson(join(DB_DIR, 'manifest.json'), manifest);
console.log('Generated Proxima Beta Content Database:');
console.log(JSON.stringify(manifest.counts, null, 2));

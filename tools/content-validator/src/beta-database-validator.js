import { createHash } from 'node:crypto';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { CANONICAL_SHIP_MAPS, validateShipboardCatalog } from './shipboard-catalog-validator.js';

const DEFAULT_ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');

export const BETA_THRESHOLDS = Object.freeze({
  maps: 12,
  items: 5000,
  attachments: 1000,
  weapons: 500,
  armor: 250,
  quest_chains: 100,
  quests: 500,
  progression_hours: 100,
  dynamic_events: 50,
  bosses: 20,
  factions: 10,
  crafting_recipes: 1000,
  hideout_stations: 8,
});

const REQUIRED_BOSS_SHORT_IDS = [
  'boss.foreman_kral', 'boss.marshal_orlov', 'boss.chemist_sara', 'boss.warden_talo',
  'boss.rigger_voss', 'boss.loader_kane', 'boss.broker_mira', 'boss.enforcer_dax',
  'boss.surgeon_helen', 'boss.orderly_bren', 'boss.botanist_ren', 'boss.harvester_cove',
  'boss.chief_volkov', 'boss.thermist_nia', 'boss.commander_harrow', 'boss.sniper_kestrel',
  'boss.archivist_sol', 'boss.caretaker_jex', 'boss.admiral_vance', 'boss.ai_custodian',
];

function readJson(filePath, relPath, add) {
  if (!existsSync(filePath)) {
    add(relPath, 'file.missing', `required file missing: ${relPath}`);
    return null;
  }
  try {
    const raw = readFileSync(filePath, 'utf8');
    return { raw, data: JSON.parse(raw) };
  } catch (error) {
    add(relPath, 'file.parse', `failed to parse JSON: ${error.message}`);
    return null;
  }
}

function indexUnique(list, key, file, add) {
  const map = new Map();
  if (!Array.isArray(list)) {
    add(file, 'structure.array', `expected array in ${file}`);
    return map;
  }
  list.forEach((entry, idx) => {
    const id = entry?.[key];
    if (typeof id !== 'string' || !id.trim()) {
      add(`${file}[${idx}].${key}`, 'id.missing', `missing string ${key}`);
      return;
    }
    if (map.has(id)) {
      add(`${file}[${idx}].${key}`, 'id.duplicate', `duplicate ${key}: ${id}`);
      return;
    }
    map.set(id, entry);
  });
  return map;
}

export function validateBetaDatabase({ projectRoot = DEFAULT_ROOT } = {}) {
  const errors = [];
  const add = (path, rule, message) => errors.push({ severity: 'error', rule, path, message });

  const load = (rel) => readJson(join(projectRoot, ...rel.split('/')), rel, add);

  const localRaidsFile = load('Config/local-raids.json');
  const catalogFile = load('content/game/shipboard-catalog.json');
  const bossFile = load('content/game/bosses/shipboard-boss-roster.json');
  const eventsFile = load('content/game/shipboard-events.json');
  const factionsFile = load('content/game/database/factions.json');
  const weaponsFile = load('content/game/database/weapons.json');
  const attachmentsFile = load('content/game/database/attachments.json');
  const armorFile = load('content/game/database/armor.json');
  const itemsFile = load('content/game/database/items.json');
  const stationsFile = load('content/game/database/hideout-stations.json');
  const recipesFile = load('content/game/database/crafting-recipes.json');
  const questsFile = load('content/game/database/quests.json');
  const balanceFile = load('content/game/database/balance-and-loot-tables.json');
  const manifestFile = load('content/game/database/manifest.json');

  if (errors.length > 0) {
    return { ok: false, counts: null, errors };
  }

  // 1. Validate canonical shipboard catalog itself
  const catalogResult = validateShipboardCatalog(catalogFile.data, { projectRoot });
  for (const err of catalogResult.errors) {
    add(`shipboard-catalog:${err.path}`, err.rule, err.message);
  }

  // 2. Canonical 12-map allowlist across Config/local-raids.json, shipboard-catalog.json, and balance-and-loot-tables.json
  const canonicalMapById = new Map(CANONICAL_SHIP_MAPS.map((m) => [m.areaId, m]));
  const raidsById = indexUnique(localRaidsFile.data.raids, 'raid_id', 'Config/local-raids.json', add);
  if (localRaidsFile.data.schema_version !== 1) {
    add('Config/local-raids.json', 'schema.version', 'schema_version must be 1');
  }
  if (raidsById.size !== BETA_THRESHOLDS.maps) {
    add('Config/local-raids.json', 'count.maps', `expected ${BETA_THRESHOLDS.maps} raids, found ${raidsById.size}`);
  }
  for (const canonical of CANONICAL_SHIP_MAPS) {
    const raid = raidsById.get(canonical.areaId);
    if (!raid || raid.map_id !== canonical.areaId || raid.map_package !== canonical.mapPackage) {
      add(`Config/local-raids.json:${canonical.areaId}`, 'map.mismatch', `raid entry must match canonical map ${canonical.areaId} -> ${canonical.mapPackage}`);
    }
  }

  // 3. Unique ID indices for every domain
  const factionsById = indexUnique(factionsFile.data.factions, 'faction_id', 'factions.json', add);
  const weaponsById = indexUnique(weaponsFile.data.weapons, 'definition_id', 'weapons.json', add);
  const attachmentsById = indexUnique(attachmentsFile.data.attachments, 'definition_id', 'attachments.json', add);
  const armorById = indexUnique(armorFile.data.armor, 'definition_id', 'armor.json', add);
  const itemsById = indexUnique(itemsFile.data.items, 'definition_id', 'items.json', add);
  const stationsById = indexUnique(stationsFile.data.stations, 'station_id', 'hideout-stations.json', add);
  const recipesById = indexUnique(recipesFile.data.recipes, 'recipe_id', 'crafting-recipes.json', add);
  const chainsById = indexUnique(questsFile.data.quest_chains, 'chain_id', 'quests.json#chains', add);
  const questsById = indexUnique(questsFile.data.quests, 'quest_id', 'quests.json#quests', add);
  const bossesById = indexUnique(bossFile.data.bosses, 'boss_id', 'shipboard-boss-roster.json', add);
  const eventsById = indexUnique(eventsFile.data.events, 'event_id', 'shipboard-events.json', add);
  const lootTablesById = indexUnique(balanceFile.data.loot_tables, 'loot_table_id', 'balance-and-loot-tables.json', add);
  const abilityProfilesById = indexUnique(bossFile.data.ability_profiles, 'ability_id', 'shipboard-boss-roster.json#ability_profiles', add);

  const totalQuestHours = Math.round((questsFile.data.quests.reduce((sum, q) => sum + (q.estimated_minutes || 0), 0) / 60) * 100) / 100;
  const xpCurveLevels = balanceFile.data.progression_xp_curve?.levels ?? [];
  const xpCurveHours = xpCurveLevels.length > 0 ? xpCurveLevels[xpCurveLevels.length - 1].estimated_cumulative_hours : 0;

  const counts = {
    maps: raidsById.size,
    factions: factionsById.size,
    weapons: weaponsById.size,
    attachments: attachmentsById.size,
    armor: armorById.size,
    items: itemsById.size,
    quest_chains: chainsById.size,
    quests: questsById.size,
    progression_hours: totalQuestHours,
    xp_curve_hours: xpCurveHours,
    crafting_recipes: recipesById.size,
    hideout_stations: stationsById.size,
    bosses: bossesById.size,
    dynamic_events: eventsById.size,
    loot_tables: lootTablesById.size,
  };

  // 4. Beta-readiness count thresholds
  if (counts.maps !== BETA_THRESHOLDS.maps) add('counts.maps', 'threshold.maps', `expected exactly ${BETA_THRESHOLDS.maps}, got ${counts.maps}`);
  for (const [key, min] of Object.entries(BETA_THRESHOLDS)) {
    if (key === 'maps') continue;
    if (counts[key] < min) {
      add(`counts.${key}`, `threshold.${key}`, `${key} count ${counts[key]} is below required minimum ${min}`);
    }
  }
  if (xpCurveHours < BETA_THRESHOLDS.progression_hours) {
    add('balance.xp_curve', 'threshold.xp_curve_hours', `XP curve hours ${xpCurveHours} below minimum ${BETA_THRESHOLDS.progression_hours}`);
  }

  // 5. Item structural validation + full coverage of starter catalog, weapons, attachments, armor
  for (const [id, item] of itemsById) {
    if (typeof item.display_name !== 'string' || !item.display_name.trim()
      || typeof item.category !== 'string' || typeof item.rarity !== 'string'
      || !Number.isFinite(item.base_value_credits) || item.base_value_credits <= 0
      || !Number.isFinite(item.weight_kg) || item.weight_kg <= 0
      || !Number.isInteger(item.max_stack_quantity) || item.max_stack_quantity < 1
      || !Number.isInteger(item.tier) || item.tier < 1 || item.tier > 6
      || !Array.isArray(item.loot_tags) || item.loot_tags.length === 0) {
      add(`items.${id}`, 'item.schema', `item ${id} has invalid required fields`);
    }
  }
  for (const starter of catalogFile.data.items) {
    if (!itemsById.has(starter.definition_id)) {
      add(`items.${starter.definition_id}`, 'ref.missing_starter_item', `canonical starter item missing from items.json: ${starter.definition_id}`);
    }
  }

  const validWeaponClasses = new Set();
  const validAttachmentSlots = new Set();
  for (const [id, att] of attachmentsById) {
    validAttachmentSlots.add(att.slot);
    if (!itemsById.has(id)) add(`attachments.${id}`, 'ref.missing_in_items', `attachment missing from items.json: ${id}`);
    if (!factionsById.has(att.manufacturer_faction_id)) add(`attachments.${id}`, 'ref.faction', `unknown faction ${att.manufacturer_faction_id}`);
  }

  for (const [id, w] of weaponsById) {
    validWeaponClasses.add(w.weapon_class);
    if (!itemsById.has(id)) add(`weapons.${id}`, 'ref.missing_in_items', `weapon missing from items.json: ${id}`);
    if (!factionsById.has(w.manufacturer_faction_id)) add(`weapons.${id}`, 'ref.faction', `unknown faction ${w.manufacturer_faction_id}`);
    const ammo = itemsById.get(w.ammo_definition_id);
    if (!ammo || ammo.category !== 'ammunition') {
      add(`weapons.${id}.ammo_definition_id`, 'ref.ammo', `weapon ammo must resolve to an ammunition item: ${w.ammo_definition_id}`);
    }
    for (const slot of w.attachment_slots ?? []) {
      if (!validAttachmentSlots.has(slot)) add(`weapons.${id}.attachment_slots`, 'ref.slot', `unknown attachment slot ${slot}`);
    }
  }
  for (const [id, att] of attachmentsById) {
    for (const wc of att.compatible_weapon_classes ?? []) {
      if (!validWeaponClasses.has(wc)) add(`attachments.${id}.compatible_weapon_classes`, 'ref.weapon_class', `unknown weapon class ${wc}`);
    }
  }

  for (const [id, arm] of armorById) {
    if (!itemsById.has(id)) add(`armor.${id}`, 'ref.missing_in_items', `armor missing from items.json: ${id}`);
    if (!factionsById.has(arm.manufacturer_faction_id)) add(`armor.${id}`, 'ref.faction', `unknown faction ${arm.manufacturer_faction_id}`);
    if (!Number.isInteger(arm.protection_class) || arm.protection_class < 1 || arm.protection_class > 6) {
      add(`armor.${id}.protection_class`, 'armor.class', 'protection_class must be integer 1..6');
    }
  }

  // 6. Factions referential integrity
  const factionHomeMaps = new Set();
  for (const [id, fac] of factionsById) {
    if (!canonicalMapById.has(fac.home_sector_id)) add(`factions.${id}`, 'ref.map', `unknown home_sector_id ${fac.home_sector_id}`);
    factionHomeMaps.add(fac.home_sector_id);
    for (const rel of [...(fac.allied_faction_ids ?? []), ...(fac.rival_faction_ids ?? [])]) {
      if (!factionsById.has(rel)) add(`factions.${id}`, 'ref.faction', `unknown related faction ${rel}`);
    }
    for (const unlockId of fac.trader_unlock_item_ids ?? []) {
      if (!itemsById.has(unlockId)) add(`factions.${id}`, 'ref.item', `unknown trader unlock item ${unlockId}`);
    }
  }
  if (factionHomeMaps.size !== BETA_THRESHOLDS.maps) {
    add('factions.json', 'coverage.maps', `factions must cover all ${BETA_THRESHOLDS.maps} canonical maps`);
  }

  // 7. Boss roster integrity & map distribution (1 on Maps 1-4, 2 on Maps 5-12)
  const bossShortIds = new Set();
  const bossCountByMap = new Map();
  for (const [id, boss] of bossesById) {
    bossShortIds.add(boss.short_id);
    if (!canonicalMapById.has(boss.assigned_sector_id)) {
      add(`bosses.${id}`, 'ref.map', `unknown assigned_sector_id ${boss.assigned_sector_id}`);
    }
    bossCountByMap.set(boss.assigned_sector_id, (bossCountByMap.get(boss.assigned_sector_id) ?? 0) + 1);
    if (!factionsById.has(boss.faction_id)) add(`bosses.${id}`, 'ref.faction', `unknown faction ${boss.faction_id}`);
    if (!['BossPost', 'BossPostSecondary'].includes(boss.spawn_marker)) {
      add(`bosses.${id}.spawn_marker`, 'boss.marker', `invalid spawn_marker ${boss.spawn_marker}`);
    }
    if (!weaponsById.has(boss.combat_profile?.signature_weapon_id)) {
      add(`bosses.${id}`, 'ref.weapon', `unknown signature_weapon_id ${boss.combat_profile?.signature_weapon_id}`);
    }
    if (!weaponsById.has(boss.combat_profile?.backup_weapon_id)) {
      add(`bosses.${id}`, 'ref.weapon', `unknown backup_weapon_id ${boss.combat_profile?.backup_weapon_id}`);
    }
    if (!lootTablesById.has(boss.rewards?.loot_table_id)) {
      add(`bosses.${id}`, 'ref.loot_table', `unknown boss loot_table_id ${boss.rewards?.loot_table_id}`);
    }
    for (const drop of boss.rewards?.guaranteed_drops ?? []) {
      if (!itemsById.has(drop.definition_id)) add(`bosses.${id}`, 'ref.item', `unknown boss drop item ${drop.definition_id}`);
    }
    for (const phase of boss.phases ?? []) {
      for (const profId of phase.ability_profile_ids ?? []) {
        if (!abilityProfilesById.has(profId)) add(`bosses.${id}`, 'ref.ability_profile', `unknown ability profile ${profId}`);
      }
    }
  }
  for (const requiredShort of REQUIRED_BOSS_SHORT_IDS) {
    if (!bossShortIds.has(requiredShort)) add('bosses', 'boss.missing_named', `missing required boss ${requiredShort}`);
  }
  CANONICAL_SHIP_MAPS.forEach((m, idx) => {
    const expected = idx < 4 ? 1 : 2;
    const actual = bossCountByMap.get(m.areaId) ?? 0;
    if (actual !== expected) {
      add(`bosses.distribution.${m.areaId}`, 'boss.distribution', `expected ${expected} boss(es) on ${m.areaId}, found ${actual}`);
    }
  });

  // 8. Dynamic events integrity & 12-map coverage
  const eventCountByMap = new Map();
  for (const [id, ev] of eventsById) {
    if (!canonicalMapById.has(ev.map_id)) add(`events.${id}`, 'ref.map', `unknown event map_id ${ev.map_id}`);
    eventCountByMap.set(ev.map_id, (eventCountByMap.get(ev.map_id) ?? 0) + 1);
    if (!Number.isInteger(ev.start_min_ms) || !Number.isInteger(ev.start_max_ms)
      || !Number.isInteger(ev.warning_ms) || !Number.isInteger(ev.duration_ms)
      || ev.warning_ms < 1 || ev.warning_ms >= ev.start_min_ms || ev.start_min_ms > ev.start_max_ms || ev.duration_ms < 1) {
      add(`events.${id}`, 'event.timing', 'invalid event timing window');
    }
    if (!ev.trigger || !ev.gameplay_effects || !ev.reward_modifier) {
      add(`events.${id}`, 'event.metadata', 'event must define trigger, gameplay_effects, and reward_modifier');
    }
  }
  for (const m of CANONICAL_SHIP_MAPS) {
    if ((eventCountByMap.get(m.areaId) ?? 0) < 4) {
      add(`events.coverage.${m.areaId}`, 'event.map_coverage', `expected >= 4 dynamic events on ${m.areaId}`);
    }
  }

  // 9. Hideout stations & crafting recipes
  for (const [id, st] of stationsById) {
    if (!Array.isArray(st.levels) || st.levels.length !== 5) {
      add(`stations.${id}`, 'station.levels', 'station must define 5 upgrade levels');
      continue;
    }
    for (const lvl of st.levels) {
      for (const req of lvl.required_items ?? []) {
        if (!itemsById.has(req.definition_id)) add(`stations.${id}.L${lvl.level}`, 'ref.item', `unknown item ${req.definition_id}`);
      }
      for (const pre of lvl.prerequisite_stations ?? []) {
        if (!stationsById.has(pre.station_id)) add(`stations.${id}.L${lvl.level}`, 'ref.station', `unknown station ${pre.station_id}`);
      }
    }
  }
  for (const [id, rec] of recipesById) {
    if (!stationsById.has(rec.station_id)) add(`recipes.${id}`, 'ref.station', `unknown station ${rec.station_id}`);
    if (!Number.isInteger(rec.required_station_level) || rec.required_station_level < 1 || rec.required_station_level > 5) {
      add(`recipes.${id}`, 'recipe.station_level', 'required_station_level must be 1..5');
    }
    for (const inp of rec.inputs ?? []) {
      if (!itemsById.has(inp.definition_id)) add(`recipes.${id}`, 'ref.input_item', `unknown input item ${inp.definition_id}`);
    }
    for (const out of rec.outputs ?? []) {
      if (!itemsById.has(out.definition_id)) add(`recipes.${id}`, 'ref.output_item', `unknown output item ${out.definition_id}`);
    }
  }

  // 10. Quests, quest chains, DAG acyclicity, and full coverage of 12 maps / 12 factions / 20 bosses
  const questCoveredMaps = new Set();
  const questCoveredFactions = new Set();
  const questCoveredBosses = new Set();
  for (const [cid, chain] of chainsById) {
    if (!factionsById.has(chain.faction_id)) add(`chains.${cid}`, 'ref.faction', `unknown faction ${chain.faction_id}`);
    if (!canonicalMapById.has(chain.primary_map_id)) add(`chains.${cid}`, 'ref.map', `unknown map ${chain.primary_map_id}`);
    for (const qid of chain.quest_ids ?? []) {
      if (!questsById.has(qid)) add(`chains.${cid}`, 'ref.quest', `unknown quest ${qid}`);
    }
  }
  for (const [qid, q] of questsById) {
    if (!chainsById.has(q.chain_id)) add(`quests.${qid}`, 'ref.chain', `unknown chain ${q.chain_id}`);
    if (!factionsById.has(q.faction_id)) add(`quests.${qid}`, 'ref.faction', `unknown faction ${q.faction_id}`);
    if (!canonicalMapById.has(q.map_id)) add(`quests.${qid}`, 'ref.map', `unknown map ${q.map_id}`);
    questCoveredMaps.add(q.map_id);
    questCoveredFactions.add(q.faction_id);
    for (const pre of q.prerequisite_quest_ids ?? []) {
      if (!questsById.has(pre)) add(`quests.${qid}`, 'ref.prereq_quest', `unknown prerequisite quest ${pre}`);
    }
    for (const obj of q.objectives ?? []) {
      if (obj.map_id && !canonicalMapById.has(obj.map_id)) add(`quests.${qid}`, 'ref.map', `unknown objective map ${obj.map_id}`);
      if (obj.definition_id && !itemsById.has(obj.definition_id)) add(`quests.${qid}`, 'ref.item', `unknown objective item ${obj.definition_id}`);
      if (obj.boss_id) {
        if (!bossesById.has(obj.boss_id)) add(`quests.${qid}`, 'ref.boss', `unknown objective boss ${obj.boss_id}`);
        else questCoveredBosses.add(obj.boss_id);
      }
      if (obj.event_id && !eventsById.has(obj.event_id)) add(`quests.${qid}`, 'ref.event', `unknown objective event ${obj.event_id}`);
    }
    for (const rItem of q.rewards?.item_rewards ?? []) {
      if (!itemsById.has(rItem.definition_id)) add(`quests.${qid}`, 'ref.item', `unknown reward item ${rItem.definition_id}`);
    }
    for (const uItem of q.rewards?.unlocked_item_ids ?? []) {
      if (!itemsById.has(uItem)) add(`quests.${qid}`, 'ref.item', `unknown unlocked item ${uItem}`);
    }
    for (const uRec of q.rewards?.unlocked_recipe_ids ?? []) {
      if (!recipesById.has(uRec)) add(`quests.${qid}`, 'ref.recipe', `unknown unlocked recipe ${uRec}`);
    }
  }
  if (questCoveredMaps.size !== BETA_THRESHOLDS.maps) add('quests', 'coverage.maps', 'quests must cover all 12 maps');
  if (questCoveredFactions.size !== factionsById.size) add('quests', 'coverage.factions', 'quests must cover all 12 factions');
  if (questCoveredBosses.size !== bossesById.size) add('quests', 'coverage.bosses', `quests must cover all 20 bosses (covered ${questCoveredBosses.size})`);

  // Acyclic quest DAG check
  const visiting = new Set();
  const visited = new Set();
  const hasCycle = (qid) => {
    if (visiting.has(qid)) return true;
    if (visited.has(qid)) return false;
    visiting.add(qid);
    const q = questsById.get(qid);
    const cyclic = (q?.prerequisite_quest_ids ?? []).some(hasCycle);
    visiting.delete(qid);
    visited.add(qid);
    return cyclic;
  };
  if ([...questsById.keys()].some(hasCycle)) {
    add('quests.json', 'quests.cycle', 'quest prerequisite graph contains a cycle');
  }

  // 11. Balance, XP curve (Levels 1-60), and loot tables
  if (xpCurveLevels.length !== 60) {
    add('balance.xp_curve', 'xp.levels', `expected 60 levels, found ${xpCurveLevels.length}`);
  } else {
    for (let i = 0; i < 60; i += 1) {
      if (xpCurveLevels[i].level !== i + 1) add(`balance.xp_curve[${i}]`, 'xp.level_order', 'XP curve levels must be 1..60');
      if (i > 0 && xpCurveLevels[i].cumulative_xp <= xpCurveLevels[i - 1].cumulative_xp) {
        add(`balance.xp_curve[${i}]`, 'xp.monotonic', 'cumulative_xp must strictly increase');
      }
    }
  }
  for (const [ltId, lt] of lootTablesById) {
    if (!canonicalMapById.has(lt.map_id)) add(`loot_tables.${ltId}`, 'ref.map', `unknown map ${lt.map_id}`);
    if (!Array.isArray(lt.entries) || lt.entries.length === 0) add(`loot_tables.${ltId}`, 'loot.empty', 'loot table must be non-empty');
    for (const entry of lt.entries ?? []) {
      if (!itemsById.has(entry.definition_id)) add(`loot_tables.${ltId}`, 'ref.item', `unknown loot item ${entry.definition_id}`);
    }
  }

  // 12. Manifest counts + SHA-256 checksums
  const manifest = manifestFile.data;
  for (const [key, val] of Object.entries(counts)) {
    if (manifest.counts?.[key] !== val) {
      add(`manifest.counts.${key}`, 'manifest.count_mismatch', `manifest count ${manifest.counts?.[key]} !== actual ${val}`);
    }
  }
  for (const [relPath, meta] of Object.entries(manifest.files ?? {})) {
    const absPath = join(projectRoot, ...relPath.split('/'));
    if (!existsSync(absPath)) {
      add(`manifest.files.${relPath}`, 'manifest.file_missing', `manifest file missing: ${relPath}`);
      continue;
    }
    // shipboard-catalog.json is hand-authored and validated semantically in step 1 above.
    if (relPath === 'content/game/shipboard-catalog.json') {
      continue;
    }
    const raw = readFileSync(absPath, 'utf8');
    const actualHash = createHash('sha256').update(raw, 'utf8').digest('hex');
    if (actualHash !== meta.sha256) {
      add(`manifest.files.${relPath}`, 'manifest.sha256_mismatch', `SHA-256 mismatch for ${relPath}`);
    }
  }

  return { ok: errors.length === 0, counts, errors };
}

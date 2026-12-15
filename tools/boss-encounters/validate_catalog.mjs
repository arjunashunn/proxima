#!/usr/bin/env node
import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import { dirname, resolve } from 'node:path';

export const EXPECTED_BOSS_COUNT = 20;
const ACTION_KINDS = new Set([
  'single_target_attack',
  'area_attack',
  'reposition',
  'defensive_action',
]);
const TARGET_POLICIES = new Set(['required', 'optional', 'none']);

const isFiniteNumber = (value) => typeof value === 'number' && Number.isFinite(value);
const isPositiveInteger = (value) => Number.isInteger(value) && value > 0;

export function validateCatalog(catalog) {
  const errors = [];
  if (!catalog || typeof catalog !== 'object' || Array.isArray(catalog)) {
    return ['catalog must be an object'];
  }
  if (catalog.schema_version !== 1) errors.push('schema_version must equal 1');
  if (catalog.catalog_id !== 'proxima.shipboard.boss_roster') {
    errors.push('catalog_id must be proxima.shipboard.boss_roster');
  }
  if (typeof catalog.catalog_version !== 'string' || !catalog.catalog_version.trim()) {
    errors.push('catalog_version must be a non-empty string');
  }
  if (catalog.content_status !== 'proposed') {
    errors.push('content_status must remain proposed until canon/content approval');
  }
  if (catalog.setting_scope !== 'generation_ship') {
    errors.push('setting_scope must remain generation_ship');
  }
  if (!Number.isInteger(catalog.max_candidates) || catalog.max_candidates < 1 ||
      catalog.max_candidates > 64) {
    errors.push('max_candidates must be an integer from 1 through 64');
  }

  const profiles = Array.isArray(catalog.ability_profiles) ? catalog.ability_profiles : [];
  if (!profiles.length) errors.push('ability_profiles must be a non-empty array');
  const profileIds = new Set();
  for (const [index, profile] of profiles.entries()) {
    const path = `ability_profiles[${index}]`;
    if (!profile || typeof profile !== 'object' || Array.isArray(profile)) {
      errors.push(`${path} must be an object`);
      continue;
    }
    const profileId = profile.ability_id;
    if (typeof profileId !== 'string' || !profileId.startsWith('shipboard.boss_profile.')) {
      errors.push(`${path}.ability_id must be a stable shipboard boss-profile ID`);
    } else if (profileIds.has(profileId)) {
      errors.push(`${path}.ability_id is duplicated: ${profileId}`);
    } else {
      profileIds.add(profileId);
    }
    if (!ACTION_KINDS.has(profile.action_kind)) errors.push(`${path}.action_kind is unsupported`);
    const targetPolicy = profile.target_policy;
    if (!TARGET_POLICIES.has(targetPolicy)) errors.push(`${path}.target_policy is unsupported`);
    const ranges = [
      ['minimum_range_cm', 0, 100000],
      ['maximum_range_cm', 0, 100000],
      ['telegraph_seconds', 0.05, 60],
      ['recovery_seconds', 0.05, 60],
      ['cooldown_seconds', 0.05, 300],
    ];
    for (const [field, minimum, maximum] of ranges) {
      const value = profile[field];
      if (!isFiniteNumber(value) || value < minimum || value > maximum) {
        errors.push(`${path}.${field} must be finite and in [${minimum}, ${maximum}]`);
      }
    }
    const minimumRange = profile.minimum_range_cm;
    const maximumRange = profile.maximum_range_cm;
    if (isFiniteNumber(minimumRange) && isFiniteNumber(maximumRange) &&
        maximumRange < minimumRange) {
      errors.push(`${path}.maximum_range_cm must be at least minimum_range_cm`);
    }
    if (targetPolicy === 'required' && isFiniteNumber(maximumRange) && maximumRange <= 0) {
      errors.push(`${path} requires a positive range for its target`);
    }
    if (targetPolicy === 'none' && (minimumRange !== 0 || maximumRange !== 0)) {
      errors.push(`${path} must use a zero range when target_policy is none`);
    }
    if (['single_target_attack', 'area_attack'].includes(profile.action_kind) &&
        targetPolicy !== 'required') {
      errors.push(`${path} attacks must require a current server-visible target`);
    }
  }

  const bosses = Array.isArray(catalog.bosses) ? catalog.bosses : [];
  if (bosses.length !== EXPECTED_BOSS_COUNT) {
    errors.push(`bosses must contain exactly ${EXPECTED_BOSS_COUNT} authored definitions`);
  }
  const bossIds = new Set();
  const bossRoles = new Set();
  const usedProfiles = new Set();
  const encounterSchedules = new Set();
  for (const [bossIndex, boss] of bosses.entries()) {
    const path = `bosses[${bossIndex}]`;
    if (!boss || typeof boss !== 'object' || Array.isArray(boss)) {
      errors.push(`${path} must be an object`);
      continue;
    }
    const bossId = boss.boss_id;
    if (typeof bossId !== 'string' || !bossId.startsWith('shipboard.boss.')) {
      errors.push(`${path}.boss_id must be a stable shipboard boss ID`);
    } else if (bossIds.has(bossId)) {
      errors.push(`${path}.boss_id is duplicated: ${bossId}`);
    } else {
      bossIds.add(bossId);
    }
    if (!isPositiveInteger(boss.revision)) errors.push(`${path}.revision must be a positive integer`);
    if (typeof boss.role !== 'string' || !boss.role.trim()) {
      errors.push(`${path}.role must describe an authored encounter role`);
    } else if (bossRoles.has(boss.role)) {
      errors.push(`${path}.role duplicates another encounter role`);
    } else {
      bossRoles.add(boss.role);
    }
    if (['spawn_enabled', 'map_id', 'presentation', 'npc_entity_id'].some((key) => key in boss)) {
      errors.push(`${path} must not enable an unintegrated spawn, map, asset, or runtime identity`);
    }

    const phases = Array.isArray(boss.phases) ? boss.phases : [];
    if (phases.length !== 3) {
      errors.push(`${path}.phases must define the opening, pressure, and last_stand phases`);
      continue;
    }
    const phaseIds = new Set();
    const thresholds = [];
    for (const [phaseIndex, phase] of phases.entries()) {
      const phasePath = `${path}.phases[${phaseIndex}]`;
      if (!phase || typeof phase !== 'object' || Array.isArray(phase)) {
        errors.push(`${phasePath} must be an object`);
        continue;
      }
      if (typeof phase.phase_id !== 'string' || !phase.phase_id.trim()) {
        errors.push(`${phasePath}.phase_id must be non-empty`);
      } else if (phaseIds.has(phase.phase_id)) {
        errors.push(`${phasePath}.phase_id is duplicated`);
      } else {
        phaseIds.add(phase.phase_id);
        const expectedPhaseIds = ['opening', 'pressure', 'last_stand'];
        if (phase.phase_id !== expectedPhaseIds[phaseIndex]) {
          errors.push(`${phasePath}.phase_id must be ${expectedPhaseIds[phaseIndex]}`);
        }
      }
      if (!isFiniteNumber(phase.health_threshold) ||
          phase.health_threshold < 0 || phase.health_threshold > 1) {
        errors.push(`${phasePath}.health_threshold must be in [0, 1]`);
      } else {
        thresholds.push(phase.health_threshold);
      }
      const refs = phase.ability_profile_ids;
      if (!Array.isArray(refs) || !refs.length) {
        errors.push(`${phasePath}.ability_profile_ids must be a non-empty array`);
        continue;
      }
      if (refs.length > 16 || refs.some((ref, index) => refs.indexOf(ref) !== index)) {
        errors.push(`${phasePath}.ability_profile_ids must be unique and capped at 16`);
      }
      for (const abilityId of refs) {
        if (typeof abilityId !== 'string' || !profileIds.has(abilityId)) {
          errors.push(`${phasePath} references an unknown ability profile: ${String(abilityId)}`);
        } else {
          usedProfiles.add(abilityId);
        }
      }
    }
    if (thresholds.length === 3 && (thresholds[0] !== 1 ||
        !(thresholds[0] > thresholds[1] && thresholds[1] > thresholds[2]))) {
      errors.push(`${path}.phases must start at 1.0 and decrease strictly`);
    }
    if (phases.length === 3 && phases.every((phase) =>
      phase && Array.isArray(phase.ability_profile_ids))) {
      const signature = JSON.stringify(phases.map((phase) => phase.ability_profile_ids));
      if (encounterSchedules.has(signature)) {
        errors.push(`${path} duplicates another boss phase schedule`);
      } else {
        encounterSchedules.add(signature);
      }
    }
  }

  const unusedProfiles = [...profileIds].filter((id) => !usedProfiles.has(id)).sort();
  if (unusedProfiles.length) {
    errors.push(`ability profiles are unused: ${unusedProfiles.join(', ')}`);
  }
  return errors;
}

async function main() {
  const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
  const file = process.argv[2] ?? resolve(root, 'content', 'game', 'bosses', 'shipboard-boss-roster.json');
  let catalog;
  try {
    catalog = JSON.parse(await readFile(file, 'utf8'));
  } catch (error) {
    console.error(`catalog read failed: ${error.message}`);
    process.exitCode = 2;
    return;
  }
  const errors = validateCatalog(catalog);
  if (errors.length) {
    console.error(errors.map((error) => `ERROR: ${error}`).join('\n'));
    process.exitCode = 1;
    return;
  }
  console.log(`Boss roster valid: ${EXPECTED_BOSS_COUNT} proposed definitions, 3 phases each.`);
}

if (process.argv[1] && fileURLToPath(import.meta.url) === resolve(process.argv[1])) {
  await main();
}

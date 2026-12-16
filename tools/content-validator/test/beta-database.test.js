import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { cpSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { randomUUID } from 'node:crypto';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { BETA_THRESHOLDS, validateBetaDatabase } from '../src/beta-database-validator.js';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const cli = join(root, 'tools', 'content-validator', 'bin', 'validate-beta-database.js');

test('complete beta content database meets all 013/014 thresholds with 100% referential integrity', () => {
  const result = validateBetaDatabase({ projectRoot: root });
  assert.deepEqual(result.errors, []);
  assert.equal(result.ok, true);
  assert.equal(result.counts.maps, BETA_THRESHOLDS.maps);
  assert.ok(result.counts.items >= BETA_THRESHOLDS.items);
  assert.ok(result.counts.attachments >= BETA_THRESHOLDS.attachments);
  assert.ok(result.counts.weapons >= BETA_THRESHOLDS.weapons);
  assert.ok(result.counts.armor >= BETA_THRESHOLDS.armor);
  assert.ok(result.counts.quest_chains >= BETA_THRESHOLDS.quest_chains);
  assert.ok(result.counts.quests >= BETA_THRESHOLDS.quests);
  assert.ok(result.counts.progression_hours >= BETA_THRESHOLDS.progression_hours);
  assert.ok(result.counts.dynamic_events >= BETA_THRESHOLDS.dynamic_events);
  assert.ok(result.counts.bosses >= BETA_THRESHOLDS.bosses);
  assert.ok(result.counts.factions >= BETA_THRESHOLDS.factions);
  assert.ok(result.counts.crafting_recipes >= BETA_THRESHOLDS.crafting_recipes);
  assert.ok(result.counts.hideout_stations >= BETA_THRESHOLDS.hideout_stations);
});

test('validate-beta-database CLI exits 0 on valid database', () => {
  const run = spawnSync(process.execPath, [cli], { encoding: 'utf8' });
  assert.equal(run.status, 0, run.stdout + run.stderr);
  assert.match(run.stdout, /beta content database validation: 0 error\(s\)/);
});

test('beta database validator catches duplicate IDs, dangling refs, and manifest hash drift', () => {
  const tmpRoot = join(root, 'tools', 'content-validator', 'test', `.beta-db-${randomUUID()}`);
  try {
    mkdirSync(join(tmpRoot, 'Config'), { recursive: true });
    mkdirSync(join(tmpRoot, 'content', 'game'), { recursive: true });
    mkdirSync(join(tmpRoot, 'content', 'ship-layouts'), { recursive: true });
    mkdirSync(join(tmpRoot, 'Content', 'Characters', 'Mannequins', 'Meshes'), { recursive: true });
    mkdirSync(join(tmpRoot, 'Content', 'Characters', 'Mannequins', 'Anims', 'Unarmed'), { recursive: true });
    writeFileSync(join(tmpRoot, 'proxima.uproject'), '{}');
    writeFileSync(join(tmpRoot, 'Content', 'Characters', 'Mannequins', 'Meshes', 'SKM_Manny_Simple.uasset'), '');
    writeFileSync(join(tmpRoot, 'Content', 'Characters', 'Mannequins', 'Meshes', 'SKM_Quinn_Simple.uasset'), '');
    writeFileSync(join(tmpRoot, 'Content', 'Characters', 'Mannequins', 'Anims', 'Unarmed', 'ABP_Unarmed.uasset'), '');
    cpSync(join(root, 'Config', 'local-raids.json'), join(tmpRoot, 'Config', 'local-raids.json'));
    cpSync(join(root, 'content', 'game', 'shipboard-catalog.json'), join(tmpRoot, 'content', 'game', 'shipboard-catalog.json'));
    cpSync(join(root, 'content', 'game', 'shipboard-events.json'), join(tmpRoot, 'content', 'game', 'shipboard-events.json'));
    cpSync(join(root, 'content', 'game', 'bosses'), join(tmpRoot, 'content', 'game', 'bosses'), { recursive: true });
    cpSync(join(root, 'content', 'game', 'database'), join(tmpRoot, 'content', 'game', 'database'), { recursive: true });
    cpSync(join(root, 'content', 'ship-layouts'), join(tmpRoot, 'content', 'ship-layouts'), { recursive: true });

    // Inject duplicate weapon ID, dangling recipe output item, and hash drift
    const weaponsPath = join(tmpRoot, 'content', 'game', 'database', 'weapons.json');
    const weaponsDoc = JSON.parse(readFileSync(weaponsPath, 'utf8'));
    weaponsDoc.weapons[1].definition_id = weaponsDoc.weapons[0].definition_id;
    writeFileSync(weaponsPath, JSON.stringify(weaponsDoc));

    const recipesPath = join(tmpRoot, 'content', 'game', 'database', 'crafting-recipes.json');
    const recipesDoc = JSON.parse(readFileSync(recipesPath, 'utf8'));
    recipesDoc.recipes[0].outputs[0].definition_id = 'proxima.item.nonexistent';
    writeFileSync(recipesPath, JSON.stringify(recipesDoc));

    const result = validateBetaDatabase({ projectRoot: tmpRoot });
    assert.equal(result.ok, false);
    const rules = result.errors.map((e) => e.rule);
    assert.ok(rules.includes('id.duplicate'));
    assert.ok(rules.includes('ref.output_item'));
    assert.ok(rules.includes('manifest.sha256_mismatch'));
  } finally {
    rmSync(tmpRoot, { recursive: true, force: true });
  }
});

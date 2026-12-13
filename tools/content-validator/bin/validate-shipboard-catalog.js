#!/usr/bin/env node
import { existsSync, readFileSync, statSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { validateShipboardCatalogFile } from '../src/shipboard-catalog-validator.js';
import { validateIconManifestFile } from '../src/icon-manifest-validator.js';
import { validateSecurityProbationPolicyFile } from '../src/security-probation-policy-validator.js';
import { validatePlayerHealthPolicyFile } from '../src/player-health-policy-validator.js';

const args = process.argv.slice(2);
if (args.length !== 1 || !existsSync(args[0]) || !statSync(args[0]).isFile()) {
  console.error('usage: validate-shipboard-catalog <catalog.json>');
  process.exit(2);
}

const projectRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const result = validateShipboardCatalogFile(args[0], { projectRoot });
let catalog;
try {
  catalog = JSON.parse(readFileSync(args[0], 'utf8'));
} catch {
  catalog = null;
}
const iconManifestPath = resolve(projectRoot, 'content', 'game', 'icons', 'icon-manifest.json');
const iconResult = validateIconManifestFile(iconManifestPath, catalog, { projectRoot });
const policyPath = resolve(projectRoot, 'content', 'game', 'security-probation-policy.json');
const policyResult = validateSecurityProbationPolicyFile(policyPath, catalog);
const healthPolicyPath = resolve(projectRoot, 'content', 'game', 'player-health-policy.json');
const healthPolicyResult = validatePlayerHealthPolicyFile(healthPolicyPath, catalog);
const errors = [...result.errors, ...iconResult.errors, ...policyResult.errors, ...healthPolicyResult.errors];
for (const error of errors) {
  console.log(`${error.severity.toUpperCase()} [${error.rule}] ${error.file} ${error.path}: ${error.message}`);
}
console.log(`catalog, icon manifest, security and player health policies: ${errors.length} error(s)`);
process.exit(errors.length > 0 ? 1 : 0);

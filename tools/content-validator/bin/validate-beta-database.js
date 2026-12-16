#!/usr/bin/env node
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { validateBetaDatabase } from '../src/beta-database-validator.js';

const projectRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', '..');
const result = validateBetaDatabase({ projectRoot });

if (result.counts) {
  console.log('Proxima Beta Content Database Summary:');
  console.log(JSON.stringify(result.counts, null, 2));
}
for (const error of result.errors) {
  console.error(`${error.severity.toUpperCase()} [${error.rule}] ${error.path}: ${error.message}`);
}
console.log(`beta content database validation: ${result.errors.length} error(s)`);
process.exit(result.ok ? 0 : 1);

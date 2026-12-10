#!/usr/bin/env node
import { existsSync, statSync } from 'node:fs';
import { validateDirectory } from '../src/validate.js';

const args = process.argv.slice(2);
const json = args.includes('--json');
const strict = args.includes('--strict');
const dirs = args.filter((a) => !a.startsWith('--'));

if (dirs.length !== 1 || args.includes('--help')) {
  console.error('usage: validate <directory> [--json] [--strict]\n  exit 0 = clean, 1 = validation errors (or warnings with --strict), 2 = usage error');
  process.exit(2);
}
if (!existsSync(dirs[0]) || !statSync(dirs[0]).isDirectory()) {
  console.error(`not a directory: ${dirs[0]}`);
  process.exit(2);
}

const result = validateDirectory(dirs[0]);
if (json) {
  console.log(JSON.stringify(result, null, 2));
} else {
  for (const f of [...result.errors, ...result.warnings]) {
    console.log(`${f.severity.toUpperCase()} [${f.rule}] ${f.file} ${f.stable_id ?? '-'} ${f.path}: ${f.message}`);
  }
  console.log(`${result.recordCount} record(s), ${result.errors.length} error(s), ${result.warnings.length} warning(s)`);
}
process.exit(result.errors.length > 0 || (strict && result.warnings.length > 0) ? 1 : 0);

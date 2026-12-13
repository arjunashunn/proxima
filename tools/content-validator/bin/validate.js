#!/usr/bin/env node
import { existsSync, statSync } from 'node:fs';
import { validateDirectory } from '../src/validate.js';

const args = process.argv.slice(2);
let json = false;
let strict = false;
let options = true;
let invalidArgument = false;
const dirs = [];
for (const arg of args) {
  if (options && arg === '--') {
    options = false;
  } else if (options && arg.startsWith('--')) {
    if (arg === '--json' && !json) json = true;
    else if (arg === '--strict' && !strict) strict = true;
    else invalidArgument = true;
  } else {
    dirs.push(arg);
  }
}

if (invalidArgument || dirs.length !== 1) {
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

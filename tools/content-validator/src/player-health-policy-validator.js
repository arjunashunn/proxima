import { readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { SchemaSet } from './schema-validator.js';

const schemaPath = join(dirname(fileURLToPath(import.meta.url)), '..', 'schemas', 'player-health-policy.schema.json');

export function validatePlayerHealthPolicy(policy, catalog) {
  const schema = JSON.parse(readFileSync(schemaPath, 'utf8'));
  const errors = new SchemaSet({ 'player-health-policy.schema.json': schema })
    .validate(policy, schema, 'player-health-policy.schema.json').errors
    .map((error) => ({ severity: 'error', file: 'player-health-policy.json', ...error, rule: `schema.${error.rule}` }));
  if (!policy || typeof policy !== 'object' || !catalog || typeof catalog !== 'object'
    || policy.catalog_id !== catalog.catalog_id || policy.catalog_version !== catalog.catalog_version) {
    errors.push({
      severity: 'error', file: 'player-health-policy.json', path: '$',
      rule: 'policy.catalog_binding', message: 'policy must match canonical catalog ID and version',
    });
  }
  return { errors };
}

export function validatePlayerHealthPolicyFile(filename, catalog) {
  try {
    return validatePlayerHealthPolicy(JSON.parse(readFileSync(filename, 'utf8')), catalog);
  } catch (error) {
    return { errors: [{ severity: 'error', file: 'player-health-policy.json', path: '$',
      rule: 'file.parse', message: `could not read player health policy: ${error.message}` }] };
  }
}

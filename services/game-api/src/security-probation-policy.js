import { readFileSync } from 'node:fs';

const DEFAULT_POLICY_FILE = new URL('../../../content/game/security-probation-policy.json', import.meta.url);
const SUPPORTED_POLICY = Object.freeze({
  schema_version: 1,
  policy_id: 'proxima.shipboard.civilian_security_probation',
  policy_version: '1.0.0',
  catalog_id: 'proxima.shipboard.first_playable',
  catalog_version: '1.0.0',
  scope: 'local_development',
  trigger: 'committed_player_attributed_civilian_death',
  effect: 'MISSION_ACCEPTANCE_SUSPENDED',
  repeat_incident: 'latest_committed_death_wins',
  recovery: 'SUCCESSFUL_EXTRACTION_IN_LATER_RAID',
  recovery_raid_requirement: 'distinct_raid_admitted_not_before_latest_death',
  raid_admission: 'allowed',
  extraction: 'allowed',
});

export function loadSecurityProbationPolicy(filename = DEFAULT_POLICY_FILE, catalog = null) {
  let document;
  try {
    document = JSON.parse(readFileSync(filename, 'utf8'));
  } catch {
    throw new Error('security probation policy could not be read as JSON');
  }
  const keys = Object.keys(SUPPORTED_POLICY);
  if (!document || typeof document !== 'object' || Array.isArray(document)
    || Object.keys(document).length !== keys.length
    || keys.some((key) => document[key] !== SUPPORTED_POLICY[key])
    || (catalog && (catalog.catalogId !== document.catalog_id
      || catalog.catalogVersion !== document.catalog_version))) {
    throw new TypeError('security probation policy or catalog identity is unsupported');
  }
  return Object.freeze({ ...document });
}

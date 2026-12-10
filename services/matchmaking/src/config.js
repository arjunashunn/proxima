import { fail } from './errors.js';

export const SCHEMA_VERSION = 1;

const VERSION_LISTS = ['supportedSchemaVersions', 'supportedRaidConfigVersions', 'supportedPolicyVersions'];
const REQUIRED_COUNTS = ['minPartySize', 'maxPartySize'];
// null disables a timeout; every key must still be stated explicitly.
const TIMEOUTS = [
  'queueTicketTtlMs',
  'reservationTtlMs',
  'admissionTtlMs',
  'activeLeaseTtlMs',
  'grantTtlMs',
  'heartbeatTimeoutMs',
  'drainDeadlineMs'
];

// No numeric limit has a default: product/operations values must be injected.
export function validateConfig(config) {
  if (!config || typeof config !== 'object') fail('CONFIG_INVALID', 'config is required');
  for (const key of VERSION_LISTS) {
    const list = config[key];
    if (!Array.isArray(list) || list.length === 0) fail('CONFIG_INVALID', `${key} must be a non-empty array`);
  }
  for (const key of REQUIRED_COUNTS) {
    if (!Number.isInteger(config[key]) || config[key] < 1) fail('CONFIG_INVALID', `${key} must be a positive integer`);
  }
  if (config.minPartySize > config.maxPartySize) fail('CONFIG_INVALID', 'minPartySize exceeds maxPartySize');
  for (const key of TIMEOUTS) {
    const v = config[key];
    if (v === undefined) fail('CONFIG_INVALID', `${key} must be set (positive number or null to disable)`);
    if (v !== null && !(Number.isFinite(v) && v > 0)) fail('CONFIG_INVALID', `${key} must be positive or null`);
  }
  return Object.freeze({ ...config });
}

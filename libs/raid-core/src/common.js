export const SCHEMA_VERSION = 1;
export const RAID_RESULT_VERSION = 1;

export class UnsupportedSchemaVersionError extends Error {
  constructor(domain, version) {
    super(`Unsupported ${domain} schema version: ${String(version)}`);
    this.name = 'UnsupportedSchemaVersionError';
    this.domain = domain;
    this.version = version;
  }
}

export function assertSchemaVersion(version = SCHEMA_VERSION, domain = 'record') {
  if (version !== SCHEMA_VERSION) throw new UnsupportedSchemaVersionError(domain, version);
}

export function assertId(value, label) {
  if (typeof value !== 'string' || value.trim().length === 0) throw new TypeError(`${label} must be a non-empty string`);
  return value;
}

export function assertFinite(value, label) {
  if (typeof value !== 'number' || !Number.isFinite(value)) throw new TypeError(`${label} must be a finite number`);
  return value;
}

export function assertNonNegative(value, label) {
  assertFinite(value, label);
  if (value < 0) throw new RangeError(`${label} must be non-negative`);
  return value;
}

export function assertPositiveInteger(value, label) {
  if (!Number.isSafeInteger(value) || value <= 0) throw new RangeError(`${label} must be a positive safe integer`);
  return value;
}

export function deepFreeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    Object.freeze(value);
    for (const child of Object.values(value)) deepFreeze(child);
  }
  return value;
}

export function clone(value) {
  return structuredClone(value);
}

export function canonical(value) {
  if (value === null || typeof value !== 'object') return JSON.stringify(value);
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  return `{${Object.keys(value).sort().map(key => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
}

export function requirePolicyFunction(policy, property, domain) {
  if (!policy || typeof policy[property] !== 'function') throw new TypeError(`${domain} requires injected ${property} policy`);
}

export function requireDuration(config, property, domain) {
  if (!config || !(property in config)) throw new TypeError(`${domain} requires injected ${property}`);
  return assertNonNegative(config[property], property);
}

export function nextSequence(state) {
  return state.sequence + 1;
}

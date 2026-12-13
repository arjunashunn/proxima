import { createHash } from 'node:crypto';

export const MEDICAL_SCHEMA_VERSION = 1;

export class MedicalValidationError extends Error {
  constructor(message) {
    super(message);
    this.name = 'MedicalValidationError';
  }
}

export class UnsupportedMedicalSchemaVersionError extends Error {
  constructor(version) {
    super(`Unsupported medical schema version: ${String(version)}`);
    this.name = 'UnsupportedMedicalSchemaVersionError';
    this.version = version;
  }
}

export function fail(message) {
  throw new MedicalValidationError(message);
}

export function object(value, label, keys) {
  if (!value || typeof value !== 'object' || Array.isArray(value) ||
      ![Object.prototype, null].includes(Object.getPrototypeOf(value))) {
    fail(`${label} must be a plain object`);
  }
  const actual = Reflect.ownKeys(value);
  if (actual.some(key => typeof key !== 'string' || !keys.includes(key))) {
    fail(`${label} has unsupported fields`);
  }
  if (keys.some(key => !Object.hasOwn(value, key))) fail(`${label} is missing required fields`);
}

export function id(value, label) {
  if (typeof value !== 'string' || value.length === 0 || value.trim() !== value) {
    fail(`${label} must be a non-empty identifier without surrounding whitespace`);
  }
  if (value === '__proto__' || Object.prototype.hasOwnProperty.call(Object.prototype, value)) {
    fail(`${label} uses a reserved identifier`);
  }
  return value;
}

export function nonNegativeInteger(value, label) {
  if (!Number.isSafeInteger(value) || value < 0) fail(`${label} must be a non-negative safe integer`);
  return value;
}

export function positiveInteger(value, label) {
  if (!Number.isSafeInteger(value) || value <= 0) fail(`${label} must be a positive safe integer`);
  return value;
}

export function assertSchemaVersion(version) {
  if (version !== MEDICAL_SCHEMA_VERSION) throw new UnsupportedMedicalSchemaVersionError(version);
}

export function deepFreeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    for (const child of Object.values(value)) deepFreeze(child);
    Object.freeze(value);
  }
  return value;
}

export function canonical(value, ancestors = new WeakSet()) {
  if (value === null || typeof value === 'string' || typeof value === 'boolean') return JSON.stringify(value);
  if (typeof value === 'number') {
    if (!Number.isFinite(value)) fail('Canonical payload numbers must be finite');
    return JSON.stringify(value);
  }
  if (typeof value !== 'object') fail('Canonical payload contains an unsupported value');
  if (ancestors.has(value)) fail('Canonical payload must not contain cycles');
  ancestors.add(value);
  let encoded;
  if (Array.isArray(value)) {
    encoded = `[${value.map(item => canonical(item, ancestors)).join(',')}]`;
  } else {
    const prototype = Object.getPrototypeOf(value);
    if (prototype !== Object.prototype && prototype !== null) fail('Canonical payload must contain only plain objects');
    encoded = `{${Object.keys(value).sort().map(key =>
      `${JSON.stringify(key)}:${canonical(value[key], ancestors)}`).join(',')}}`;
  }
  ancestors.delete(value);
  return encoded;
}

export function fingerprint(value) {
  return createHash('sha256').update(canonical(value)).digest('hex');
}

export function snapshot(value) {
  return deepFreeze(JSON.parse(canonical(value)));
}

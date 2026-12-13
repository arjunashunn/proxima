import { createHash } from 'node:crypto';

export const HIDEOUT_SCHEMA_VERSION = 1;

export class HideoutValidationError extends Error {
  constructor(message) {
    super(message);
    this.name = 'HideoutValidationError';
  }
}

export function fail(message) {
  throw new HideoutValidationError(message);
}

export function object(value, label, keys) {
  if (!value || typeof value !== 'object' || Array.isArray(value) ||
      ![Object.prototype, null].includes(Object.getPrototypeOf(value))) {
    fail(`${label} must be a plain object`);
  }
  const actual = Reflect.ownKeys(value);
  if (actual.some(key => typeof key !== 'string' || !keys.includes(key))) fail(`${label} has unsupported fields`);
  if (keys.some(key => !Object.hasOwn(value, key))) fail(`${label} is missing required fields`);
}

export function identifier(value, label, limits) {
  if (typeof value !== 'string' || value.length === 0 || value.length > limits.maxIdLength ||
      value.trim() !== value || /\p{Cc}/u.test(value) || value === '__proto__' ||
      Object.hasOwn(Object.prototype, value)) {
    fail(`${label} must be a bounded, non-reserved opaque identifier`);
  }
  return value;
}

export function integer(value, label, minimum = 0) {
  if (!Number.isSafeInteger(value) || value < minimum) fail(`${label} must be a safe integer >= ${minimum}`);
  return value;
}

export function boundedArray(value, label, maximum, minimum = 0) {
  if (!Array.isArray(value) || value.length < minimum || value.length > maximum) {
    fail(`${label} must be a bounded array`);
  }
  if (Reflect.ownKeys(value).length !== value.length + 1) fail(`${label} must not have sparse or custom properties`);
  for (let index = 0; index < value.length; index += 1) {
    if (!Object.hasOwn(value, index)) fail(`${label} must not contain holes`);
  }
  return value;
}

export function schema(value, label) {
  if (value !== HIDEOUT_SCHEMA_VERSION) fail(`${label} has an unsupported schema version`);
}

export function validateLimits(limits) {
  const fields = [
    'maxIdLength', 'maxFacilities', 'maxStagesPerFacility',
    'maxUpgrades', 'maxPrerequisites', 'maxEvidenceRefs',
  ];
  object(limits, 'limits', fields);
  for (const field of fields) integer(limits[field], field, 1);
}

export function referenceList(value, label, limits, maximum = limits.maxEvidenceRefs) {
  boundedArray(value, label, maximum);
  const refs = value.map((ref, index) => identifier(ref, `${label}[${index}]`, limits));
  if (new Set(refs).size !== refs.length) fail(`${label} must not contain duplicates`);
  return refs.sort();
}

export function deepFreeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    for (const child of Object.values(value)) deepFreeze(child);
    Object.freeze(value);
  }
  return value;
}

export function clone(value) {
  return structuredClone(value);
}

export function canonical(value, ancestors = new WeakSet()) {
  if (value === null || typeof value !== 'object') {
    if (typeof value === 'number' && !Number.isFinite(value)) fail('Canonical values must be finite');
    if (typeof value === 'function' || typeof value === 'symbol' || typeof value === 'bigint') {
      fail('Canonical values contain an unsupported type');
    }
    return value === undefined ? 'undefined' : JSON.stringify(value);
  }
  if (ancestors.has(value)) fail('Canonical values must not contain cycles');
  ancestors.add(value);
  let encoded;
  if (Array.isArray(value)) {
    encoded = `[${value.map(item => canonical(item, ancestors)).join(',')}]`;
  } else {
    const prototype = Object.getPrototypeOf(value);
    if (prototype !== Object.prototype && prototype !== null) fail('Canonical values must be plain objects');
    encoded = `{${Object.keys(value).sort().map(key =>
      `${JSON.stringify(key)}:${canonical(value[key], ancestors)}`).join(',')}}`;
  }
  ancestors.delete(value);
  return encoded;
}

export function fingerprint(value) {
  return createHash('sha256').update(canonical(value)).digest('hex');
}

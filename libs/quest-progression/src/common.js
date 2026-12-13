import { createHash } from 'node:crypto';

export const QUEST_SCHEMA_VERSION = 1;

export class UnsupportedQuestSchemaVersionError extends Error {
  constructor(version) {
    super(`Unsupported quest schema version: ${String(version)}`);
    this.name = 'UnsupportedQuestSchemaVersionError';
    this.version = version;
  }
}

export function assertQuestSchemaVersion(version = QUEST_SCHEMA_VERSION) {
  if (version !== QUEST_SCHEMA_VERSION) throw new UnsupportedQuestSchemaVersionError(version);
}

export function assertQuestId(value, label) {
  if (typeof value !== 'string' || value.trim().length === 0) {
    throw new TypeError(`${label} must be a non-empty string`);
  }
  if (value === '__proto__' || Object.prototype.hasOwnProperty.call(Object.prototype, value)) {
    throw new TypeError(`${label} uses a reserved identifier`);
  }
  return value;
}

export function assertQuestInteger(value, label) {
  if (!Number.isSafeInteger(value) || value <= 0) {
    throw new RangeError(`${label} must be a positive safe integer`);
  }
  return value;
}

export function requireQuestPolicy(policy, method) {
  if (!policy || typeof policy[method] !== 'function') {
    throw new TypeError(`Quest progression requires injected ${method} policy`);
  }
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

export function canonical(value, ancestors = new WeakSet()) {
  if (value === null || typeof value !== 'object') {
    if (typeof value === 'number' && !Number.isFinite(value)) throw new TypeError('Canonical payload numbers must be finite');
    if (typeof value === 'function' || typeof value === 'symbol' || typeof value === 'bigint') {
      throw new TypeError('Canonical payload contains an unsupported value');
    }
    return value === undefined ? 'undefined' : JSON.stringify(value);
  }
  if (ancestors.has(value)) throw new TypeError('Canonical payload must not contain cycles');
  ancestors.add(value);
  let encoded;
  if (Array.isArray(value)) {
    encoded = `[${value.map(item => canonical(item, ancestors)).join(',')}]`;
  } else {
    const prototype = Object.getPrototypeOf(value);
    if (prototype !== Object.prototype && prototype !== null) {
      throw new TypeError('Canonical payload must contain only plain objects');
    }
    encoded = `{${Object.keys(value).sort().map(key =>
      `${JSON.stringify(key)}:${canonical(value[key], ancestors)}`).join(',')}}`;
  }
  ancestors.delete(value);
  return encoded;
}

export function samePayload(left, right) {
  return payloadFingerprint(left) === payloadFingerprint(right);
}

export function payloadFingerprint(value) {
  return createHash('sha256').update(canonical(value)).digest('hex');
}

export function recordIdempotency(state, key, payload, receipt) {
  const prior = state.idempotency[key];
  if (prior) {
    if (prior.payloadFingerprint !== payloadFingerprint(payload)) {
      return { state, receipt: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', idempotencyKey: key }) };
    }
    return { state, receipt: prior.receipt };
  }
  const next = clone(state);
  next.idempotency[key] = { payloadFingerprint: payloadFingerprint(payload), receipt: clone(receipt) };
  deepFreeze(next);
  return { state: next, receipt: next.idempotency[key].receipt };
}

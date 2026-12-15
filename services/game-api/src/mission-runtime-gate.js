import { isDeepStrictEqual } from 'node:util';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MAX_LEASE_MS = 30000;
const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const exactKeys = (value, keys) => isRecord(value)
  && Object.keys(value).length === keys.length && keys.every((key) => Object.hasOwn(value, key));

function immutableCopy(value) {
  const copy = structuredClone(value);
  const freeze = (item) => {
    if (item && typeof item === 'object') {
      for (const child of Object.values(item)) freeze(child);
      Object.freeze(item);
    }
    return item;
  };
  return freeze(copy);
}

// Host-supplied ports must enforce their own authenticated, durable authority.
export function createMissionRuntimeGate({ readinessAuthority, evidenceAuthority, now = Date.now } = {}) {
  if (typeof readinessAuthority?.withReadiness !== 'function'
    || typeof readinessAuthority?.verifyReadiness !== 'function'
    || typeof evidenceAuthority?.verifyEvidence !== 'function'
    || readinessAuthority === evidenceAuthority || typeof now !== 'function') {
    throw new TypeError('independent readiness and mission-evidence authorities are required');
  }
  function withReady(binding, action, unavailable = null) {
    const expected = immutableCopy(binding);
    let called = false;
    let active = true;
    let callbackResult;
    let actionError;
    try {
      const result = readinessAuthority.withReadiness(expected, (assertion) => {
        if (!active) return unavailable;
        if (called) throw new Error('readiness callback invoked more than once');
        called = true;
        const time = now();
        if (!exactKeys(assertion, ['schema_version', 'binding', 'issued_at_ms', 'expires_at_ms', 'lease_id', 'proof'])
          || assertion.schema_version !== 1 || !isDeepStrictEqual(assertion.binding, expected)
          || !Number.isSafeInteger(time) || !Number.isSafeInteger(assertion.issued_at_ms)
          || !Number.isSafeInteger(assertion.expires_at_ms)
          || assertion.issued_at_ms > time || assertion.expires_at_ms <= time
          || assertion.expires_at_ms - assertion.issued_at_ms > MAX_LEASE_MS
          || typeof assertion.lease_id !== 'string' || !ID.test(assertion.lease_id)
          || typeof assertion.proof !== 'string' || !assertion.proof || assertion.proof.length > 4096
          || readinessAuthority.verifyReadiness({ binding: expected, assertion: immutableCopy(assertion) }) !== true
          || now() >= assertion.expires_at_ms) {
          callbackResult = unavailable;
        } else {
          try {
            callbackResult = action(() => {
              const current = now();
              return Number.isSafeInteger(current) && current < assertion.expires_at_ms;
            });
          } catch (error) {
            actionError = error;
            throw error;
          }
          if (callbackResult && typeof callbackResult.then === 'function') {
            throw new TypeError('mission readiness action must be synchronous');
          }
        }
        return callbackResult;
      });
      return called && result === callbackResult ? result : unavailable;
    } catch {
      if (actionError) throw actionError;
      return unavailable;
    } finally {
      active = false;
    }
  }
  function verifyEvidence(binding, event) {
    try {
      return evidenceAuthority.verifyEvidence({
        binding: immutableCopy(binding),
        event: immutableCopy(event),
      }) === true;
    } catch {
      return false;
    }
  }
  return Object.freeze({ withReady, verifyEvidence });
}

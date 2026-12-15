import { statSync } from 'node:fs';
import { isAbsolute } from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { LocalSocialStore } from './sqlite-store.js';
import { isPairBlocked } from './pair-block.js';

const APPLICATION_ID = 1346916691;
const SCHEMA_VERSION = 2;
const FIELDS = ['allocationId', 'serverId', 'leaseVersion', 'accountIdA', 'accountIdB'];
const text = (value) => typeof value === 'string' && value.length > 0
  && value.length <= 512 && value.trim() === value;

function validBinding(binding) {
  return binding !== null && typeof binding === 'object' && !Array.isArray(binding)
    && Object.keys(binding).length === FIELDS.length
    && FIELDS.every((field) => Object.hasOwn(binding, field))
    && ['allocationId', 'serverId', 'accountIdA', 'accountIdB'].every((field) => text(binding[field]))
    && binding.accountIdA !== binding.accountIdB
    && Number.isSafeInteger(binding.leaseVersion) && binding.leaseVersion > 0;
}

function decision(value) {
  if (value && typeof value.then === 'function') {
    Promise.resolve(value).catch(() => {});
    throw new TypeError('voice privacy ports must be synchronous');
  }
  if (typeof value !== 'boolean') throw new TypeError('voice privacy ports must return a boolean');
  return value;
}

/**
 * Trusted backend-only, point-in-time pairwise policy check. Not a voice grant.
 */
export function createLocalVoicePrivacyDecision({
  filename, serviceAuthorization, privacyPolicy, busyTimeoutMs = 1000,
} = {}) {
  if (typeof serviceAuthorization?.authorize !== 'function'
    || typeof privacyPolicy?.mayCommunicate !== 'function') {
    throw new TypeError('trusted service authorization and privacy policy are required');
  }
  if (typeof filename !== 'string' || !isAbsolute(filename)
    || filename.startsWith('file:') || !statSync(filename).isFile()) {
    throw new TypeError('an existing absolute social database path is required');
  }
  const preflight = new DatabaseSync(filename, { readOnly: true });
  try {
    if (preflight.prepare('PRAGMA application_id').get().application_id !== APPLICATION_ID
      || preflight.prepare('PRAGMA user_version').get().user_version !== SCHEMA_VERSION) {
      throw new Error('an initialized current social database is required');
    }
  } finally {
    preflight.close();
  }
  const store = new LocalSocialStore({ filename, busyTimeoutMs });
  return Object.freeze({
    mayCommunicate({ serviceContext, binding } = {}) {
      if (serviceContext === null || serviceContext === undefined || !validBinding(binding)) return false;
      const request = Object.freeze({ ...binding });
      if (!decision(serviceAuthorization.authorize({ serviceContext, binding: request }))) return false;
      if (!decision(privacyPolicy.mayCommunicate({ binding: request }))) return false;
      return store.read((db) => !isPairBlocked(db, request.accountIdA, request.accountIdB));
    },
    close() {
      store.close();
    },
  });
}

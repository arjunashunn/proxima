import { statSync } from 'node:fs';
import { isAbsolute } from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { LocalDevelopmentSqliteSessions } from '../../identity/src/local-development/sqliteSessions.js';
import { createSocialIdentityAdapter } from './identity-adapter.js';
import { createSocialService } from './service.js';
import { LocalSocialStore } from './sqlite-store.js';
import { createSocialHttpServer } from './http-api.js';

const IDENTITY_APPLICATION_ID = 0x50584944;
const ACKNOWLEDGEMENT = 'local-only-non-atomic-revocation';

function assertExistingIdentityDatabase(filename) {
  if (typeof filename !== 'string' || !isAbsolute(filename)
    || filename.startsWith('file:') || !statSync(filename).isFile()) {
    throw new TypeError('an existing absolute identity database path is required');
  }
  const db = new DatabaseSync(filename, { readOnly: true });
  try {
    if (db.prepare('PRAGMA application_id').get().application_id !== IDENTITY_APPLICATION_ID
      || ![1, 2].includes(db.prepare('PRAGMA user_version').get().user_version)) {
      throw new Error('an initialized identity database is required');
    }
  } finally {
    db.close();
  }
}

/**
 * Local-only composition. All supplied functions are trusted application code.
 * The identity and social files do not share an atomic revocation boundary.
 */
export async function startLocalSocial({
  acknowledge, identityDatabase, socialDatabase, createSessionIdentity,
  provider, providerFactory, ids, authorization, accountEligibility, accountEligibilityFactory,
  clock, onError, port, busyTimeoutMs = 1000,
} = {}) {
  if (acknowledge !== ACKNOWLEDGEMENT) {
    throw new TypeError(`local-only startup requires acknowledge: '${ACKNOWLEDGEMENT}'`);
  }
  if (typeof createSessionIdentity !== 'function'
    || typeof ids?.validate !== 'function' || typeof authorization?.authorize !== 'function'
    || typeof clock?.now !== 'function' || typeof onError !== 'function') {
    throw new TypeError('trusted identity factory, provider, IDs, authorization, account eligibility, clock and error reporter are required');
  }
  if ((provider != null && typeof provider.verify !== 'function')
    || (providerFactory != null && typeof providerFactory !== 'function')
    || (typeof provider?.verify === 'function') === (typeof providerFactory === 'function')) {
    throw new TypeError('exactly one trusted synchronous provider or providerFactory is required');
  }
  if ((accountEligibility != null && typeof accountEligibility.canReceive !== 'function')
    || (accountEligibilityFactory != null && typeof accountEligibilityFactory !== 'function')
    || (typeof accountEligibility?.canReceive === 'function') === (typeof accountEligibilityFactory === 'function')) {
    throw new TypeError('exactly one trusted account eligibility port or factory is required');
  }
  if (!Number.isSafeInteger(port) || port < 0 || port > 65535) {
    throw new TypeError('an explicit local TCP port is required');
  }
  assertExistingIdentityDatabase(identityDatabase);
  let sessions;
  let store;
  let server;
  try {
    sessions = new LocalDevelopmentSqliteSessions({ filename: identityDatabase, clock, busyTimeoutMs });
    const verifier = providerFactory ? providerFactory({ sessions }) : provider;
    if (verifier && typeof verifier.then === 'function') {
      Promise.resolve(verifier).catch(() => {});
      throw new TypeError('providerFactory must be synchronous');
    }
    if (typeof verifier?.verify !== 'function') {
      throw new TypeError('providerFactory must synchronously return a trusted provider');
    }
    const eligibility = accountEligibilityFactory ? accountEligibilityFactory({ sessions }) : accountEligibility;
    if (eligibility && typeof eligibility.then === 'function') {
      Promise.resolve(eligibility).catch(() => {});
      throw new TypeError('accountEligibilityFactory must be synchronous');
    }
    if (typeof eligibility?.canReceive !== 'function') {
      throw new TypeError('accountEligibilityFactory must synchronously return an eligibility port');
    }
    const sessionIdentity = createSessionIdentity({ provider: verifier, sessions, clock, ids });
    const identity = createSocialIdentityAdapter({ sessionIdentity, ids });
    store = new LocalSocialStore({ filename: socialDatabase, busyTimeoutMs });
    const policy = {
      async authorize(request) {
        const principal = request.principal;
        if (!principal || typeof principal.sessionId !== 'string'
          || principal.sessionId.length === 0 || principal.identityRevision === undefined
          || !Number.isSafeInteger(principal.sessionExpiresAt)
          || !Array.isArray(principal.permissions) || !Array.isArray(principal.roles)) {
          return false;
        }
        const allowed = await authorization.authorize(request);
        if (allowed !== true) return allowed === 'NOT_FOUND_OR_HIDDEN' ? allowed : false;
        if (['friends.request.create', 'guild.invite'].includes(request.action)) {
          const eligible = await eligibility.canReceive({
            action: request.action,
            actorAccountId: request.actorAccountId,
            targetAccountId: request.targetAccountId,
          });
          if (typeof eligible !== 'boolean') throw new TypeError('account eligibility must return a boolean');
          if (!eligible) return 'NOT_FOUND_OR_HIDDEN';
        }
        return true;
      },
    };
    const social = createSocialService({ store, identity, authorization: policy, clock });
    server = createSocialHttpServer({ social, mode: 'local-development', onError });
    await new Promise((resolve, reject) => {
      server.once('error', reject);
      server.listen(port, '127.0.0.1', () => {
        server.off('error', reject);
        resolve();
      });
    });
  } catch (error) {
    if (server?.listening) await new Promise((resolve) => server.close(resolve));
    try { store?.close(); } finally { sessions?.close(); }
    throw error;
  }
  const address = server.address();
  let closing;
  return Object.freeze({
    address: Object.freeze({ address: address.address, port: address.port }),
    close() {
      if (!closing) {
        closing = (async () => {
          try {
            await new Promise((resolve, reject) => server.close((error) => error ? reject(error) : resolve()));
          } finally {
            try { store.close(); } finally { sessions.close(); }
          }
        })();
      }
      return closing;
    },
  });
}

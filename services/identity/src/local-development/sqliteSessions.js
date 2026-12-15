import { DatabaseSync } from 'node:sqlite';
import { createHash, randomBytes, scryptSync, timingSafeEqual } from 'node:crypto';
import { isDeepStrictEqual } from 'node:util';

const APPLICATION_ID = 0x50584944;
const SESSION_FIELDS = [
  'schemaVersion', 'sessionId', 'accountId', 'characterId', 'partyId',
  'sessionState', 'accountState', 'expiresAt', 'identityRevision', 'permissions', 'roles'
];
const CLAIM_FIELDS = [
  'schemaVersion', 'grantId', 'accountId', 'characterId', 'sessionId', 'partyId',
  'allocationId', 'raidInstanceId', 'participantId', 'serverId', 'serverAudience',
  'leaseVersion', 'raidConfigVersion', 'matchmakingPolicyVersion', 'identityRevision',
  'permissions', 'issuedAt', 'expiresAt'
];
const object = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
const text = (v) => typeof v === 'string' && v.length > 0 && v.length <= 512 && v.trim() === v;
const time = (v) => Number.isSafeInteger(v) && v >= 0;
const revision = (v) => text(v) || time(v);
const strings = (v) => Array.isArray(v) && v.length <= 128 && v.every(text);
const shape = (v, required, optional = []) => object(v) &&
  required.every((key) => Object.hasOwn(v, key)) &&
  Object.keys(v).every((key) => required.includes(key) || optional.includes(key));
const deny = (reason) => ({ ok: false, reason });
const LOCAL_ISSUER = 'proxima:local-development';
const passwordValid = (v) => typeof v === 'string' && Buffer.byteLength(v) >= 12 && Buffer.byteLength(v) <= 256;
const bearerValid = (v) => typeof v === 'string' && /^proxima_local_[A-Za-z0-9_-]{43}$/.test(v);
const digest = (v) => createHash('sha256').update(v).digest('hex');
const derive = (password, salt) => scryptSync(password, salt, 32, { N: 16384, r: 8, p: 1, maxmem: 64 * 1024 * 1024 });
const accountFields = ['username', 'password', 'accountId', 'characterId', 'partyId', 'permissions', 'roles'];

function validSession(s) {
  return shape(s, SESSION_FIELDS, ['providerIdentity']) && s.schemaVersion === 1 &&
    ['sessionId', 'accountId', 'characterId'].every((key) => text(s[key])) &&
    (s.partyId === null || text(s.partyId)) &&
    ['ACTIVE', 'REVOKED', 'EXPIRED'].includes(s.sessionState) &&
    ['ACTIVE', 'SUSPENDED', 'RESTRICTED', 'DELETED'].includes(s.accountState) &&
    time(s.expiresAt) && revision(s.identityRevision) && strings(s.permissions) && strings(s.roles) &&
    (!Object.hasOwn(s, 'providerIdentity') ||
      (shape(s.providerIdentity, ['issuer', 'subject', 'tenant']) &&
        text(s.providerIdentity.issuer) && text(s.providerIdentity.subject) &&
        (s.providerIdentity.tenant === null || text(s.providerIdentity.tenant))));
}

function validClaim(c) {
  return shape(c, CLAIM_FIELDS) && c.schemaVersion === 1 &&
    ['grantId', 'accountId', 'characterId', 'sessionId', 'allocationId', 'raidInstanceId',
      'participantId', 'serverId', 'serverAudience'].every((key) => text(c[key])) &&
    (c.partyId === null || text(c.partyId)) && revision(c.identityRevision) &&
    revision(c.raidConfigVersion) && revision(c.matchmakingPolicyVersion) &&
    Number.isSafeInteger(c.leaseVersion) && c.leaseVersion > 0 &&
    Array.isArray(c.permissions) && c.permissions.length === 1 && c.permissions[0] === 'raid:admit' &&
    time(c.issuedAt) && time(c.expiresAt) && c.expiresAt > c.issuedAt;
}

function sessionDenial(s, claims, now) {
  if (!s) return 'SESSION_REVOKED';
  if (!validSession(s)) return 'IDENTITY_MISMATCH';
  if (s.sessionState === 'REVOKED') return 'SESSION_REVOKED';
  if (s.sessionState === 'EXPIRED' || now >= s.expiresAt) return 'SESSION_EXPIRED';
  if (s.accountState === 'SUSPENDED') return 'ACCOUNT_SUSPENDED';
  if (s.sessionState !== 'ACTIVE' || s.accountState !== 'ACTIVE' ||
      s.sessionId !== claims.sessionId || s.accountId !== claims.accountId ||
      s.characterId !== claims.characterId || s.partyId !== claims.partyId ||
      s.identityRevision !== claims.identityRevision || !s.permissions.includes('raid:admit')) {
    return 'IDENTITY_MISMATCH';
  }
  return null;
}

/** LOCAL DEVELOPMENT ONLY: one local SQLite file, not a production or distributed identity store. */
export class LocalDevelopmentSqliteSessions {
  #db;
  #clock;
  #transactionActive = false;

  constructor({ filename, clock, busyTimeoutMs = 1000 } = {}) {
    if (!text(filename) || filename === ':memory:' || filename.startsWith('file:') ||
        typeof clock?.now !== 'function' ||
        !Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
      throw new TypeError('Explicit local filename, verification clock and bounded busy timeout required');
    }
    this.#clock = clock;
    try {
      this.#db = new DatabaseSync(filename);
      this.#db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}; PRAGMA foreign_keys = ON;`);
      this.#transaction(() => {
        const version = this.#db.prepare('PRAGMA user_version').get().user_version;
        const application = this.#db.prepare('PRAGMA application_id').get().application_id;
        if (version === 0 && application === 0) {
          const tables = this.#db.prepare("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
          if (tables.length) throw new Error('Unrecognized local database');
          this.#db.exec(`
            CREATE TABLE identity_sessions (
              session_id TEXT PRIMARY KEY NOT NULL,
              record TEXT NOT NULL CHECK(json_valid(record)),
              version INTEGER NOT NULL CHECK(version > 0)
            ) STRICT;
            CREATE TABLE admission_grants (
              grant_id TEXT PRIMARY KEY NOT NULL,
              session_id TEXT NOT NULL REFERENCES identity_sessions(session_id),
              claims TEXT NOT NULL CHECK(json_valid(claims)),
              used INTEGER NOT NULL DEFAULT 0 CHECK(used IN (0, 1)),
              revoked INTEGER NOT NULL DEFAULT 0 CHECK(revoked IN (0, 1))
            ) STRICT;
            CREATE TABLE session_identity_revisions (
              session_id TEXT NOT NULL REFERENCES identity_sessions(session_id),
              revision TEXT NOT NULL,
              PRIMARY KEY (session_id, revision)
            ) STRICT;
            PRAGMA application_id = ${APPLICATION_ID};
            PRAGMA user_version = 1;
          `);
        } else if (![1, 2].includes(version) || application !== APPLICATION_ID) {
          throw new Error('Unsupported local database');
        }
        if (version === 0 || version === 1) {
          this.#db.prepare('SELECT session_id, record, version FROM identity_sessions LIMIT 0').all();
          this.#db.prepare('SELECT grant_id, session_id, claims, used, revoked FROM admission_grants LIMIT 0').all();
          this.#db.prepare('SELECT session_id, revision FROM session_identity_revisions LIMIT 0').all();
          this.#db.exec(`
          CREATE TABLE local_accounts (
            username TEXT PRIMARY KEY NOT NULL,
            account_id TEXT UNIQUE NOT NULL,
            record TEXT NOT NULL CHECK(json_valid(record)),
            salt TEXT NOT NULL,
            password_hash TEXT NOT NULL,
            active INTEGER NOT NULL CHECK(active IN (0, 1))
          ) STRICT;
          CREATE TABLE local_bearers (
            token_hash TEXT PRIMARY KEY NOT NULL,
            session_id TEXT UNIQUE NOT NULL REFERENCES identity_sessions(session_id),
            username TEXT NOT NULL REFERENCES local_accounts(username)
          ) STRICT;
          PRAGMA user_version = 2;
        `);
        }
      });
      this.#db.exec('PRAGMA journal_mode = WAL; PRAGMA synchronous = FULL;');
      // Prepare against the expected schema before accepting any operations.
      this.#db.prepare('SELECT session_id, record, version FROM identity_sessions LIMIT 0').all();
      this.#db.prepare('SELECT grant_id, session_id, claims, used, revoked FROM admission_grants LIMIT 0').all();
      this.#db.prepare('SELECT session_id, revision FROM session_identity_revisions LIMIT 0').all();
      this.#db.prepare('SELECT username, account_id, record, salt, password_hash, active FROM local_accounts LIMIT 0').all();
      this.#db.prepare('SELECT token_hash, session_id, username FROM local_bearers LIMIT 0').all();
    } catch {
      this.#db?.close();
      this.#db = null;
      throw new Error('LOCAL_STORE_UNAVAILABLE');
    }
  }

  #transaction(fn) {
    if (!this.#db || this.#transactionActive) throw new Error('LOCAL_STORE_UNAVAILABLE');
    let begun = false;
    this.#transactionActive = true;
    try {
      this.#db.exec('BEGIN IMMEDIATE');
      begun = true;
      const result = fn();
      this.#db.exec('COMMIT');
      return result;
    } catch {
      if (begun) {
        try { this.#db.exec('ROLLBACK'); }
        catch {
          try { this.#db.close(); } finally { this.#db = null; }
        }
      }
      throw new Error('LOCAL_STORE_UNAVAILABLE');
    } finally {
      this.#transactionActive = false;
    }
  }

  #readSession(sessionId) {
    const row = this.#db.prepare('SELECT record, version FROM identity_sessions WHERE session_id = ?').get(sessionId);
    if (!row) return null;
    const record = JSON.parse(row.record);
    if (!validSession(record) || record.sessionId !== sessionId || !time(row.version) || row.version === 0) {
      throw new Error('LOCAL_STORE_UNAVAILABLE');
    }
    if (!this.#db.prepare('SELECT revision FROM session_identity_revisions WHERE session_id = ? AND revision = ?')
      .get(sessionId, JSON.stringify(record.identityRevision))) throw new Error('LOCAL_STORE_UNAVAILABLE');
    return { record, version: row.version };
  }

  resolve(sessionId) {
    return this.sessionSnapshot(sessionId)?.record ?? null;
  }

  sessionSnapshot(sessionId) {
    if (!text(sessionId)) return null;
    try { return this.#readSession(sessionId); }
    catch { throw new Error('LOCAL_STORE_UNAVAILABLE'); }
  }

  sessionVersion(sessionId) {
    return this.sessionSnapshot(sessionId)?.version ?? null;
  }

  // Trusted operator provisioning; never expose this as an unauthenticated registration endpoint.
  createLocalAccount(input) {
    if (!shape(input, accountFields) || !text(input.username) || !passwordValid(input.password) ||
        !text(input.accountId) || !text(input.characterId) ||
        !(input.partyId === null || text(input.partyId)) || !strings(input.permissions) || !strings(input.roles)) {
      throw new TypeError('Invalid local account');
    }
    const salt = randomBytes(16).toString('hex');
    const hash = derive(input.password, salt).toString('hex');
    const record = {
      accountId: input.accountId, characterId: input.characterId, partyId: input.partyId,
      permissions: [...input.permissions], roles: [...input.roles]
    };
    return this.#transaction(() => {
      const result = this.#db.prepare(`
        INSERT INTO local_accounts (username, account_id, record, salt, password_hash, active)
        VALUES (?, ?, ?, ?, ?, 1) ON CONFLICT DO NOTHING
      `).run(input.username, input.accountId, JSON.stringify(record), salt, hash);
      return result.changes === 1 ? { ok: true } : deny('ACCOUNT_CONFLICT');
    });
  }

  // Trusted backend lookup only; this does not evaluate social policy.
  isLocalAccountActive(accountId) {
    if (!text(accountId)) return false;
    try {
      const row = this.#db.prepare('SELECT active FROM local_accounts WHERE account_id = ?').get(accountId);
      return row?.active === 1;
    } catch { throw new Error('LOCAL_STORE_UNAVAILABLE'); }
  }

  // ttlMs is trusted local service configuration, never a request-controlled policy.
  createLocalSession(credentials, { ttlMs } = {}) {
    if (!shape(credentials, ['username', 'password']) || !text(credentials.username) ||
        !passwordValid(credentials.password) || !Number.isSafeInteger(ttlMs) || ttlMs <= 0 ||
        ttlMs > 24 * 60 * 60 * 1000) return deny('AUTHENTICATION_FAILED');
    try {
      const account = this.#db.prepare('SELECT * FROM local_accounts WHERE username = ?').get(credentials.username);
      const salt = account?.salt ?? '00000000000000000000000000000000';
      const expected = account?.password_hash ?? '0'.repeat(64);
      if (!/^[a-f0-9]{32}$/.test(salt) || !/^[a-f0-9]{64}$/.test(expected)) throw new Error('Invalid credentials record');
      const actual = derive(credentials.password, salt);
      if (!timingSafeEqual(actual, Buffer.from(expected, 'hex')) || !account || account.active !== 1) {
        return deny('AUTHENTICATION_FAILED');
      }
      return this.#transaction(() => {
        const current = this.#db.prepare('SELECT * FROM local_accounts WHERE username = ?').get(credentials.username);
        if (!current || current.active !== 1 || current.password_hash !== account.password_hash ||
            current.salt !== account.salt || current.record !== account.record) return deny('AUTHENTICATION_FAILED');
        const at = this.#clock.now();
        if (!time(at) || !time(at + ttlMs)) throw new Error('Invalid clock');
        const profile = JSON.parse(current.record);
        const sessionId = `session_${randomBytes(32).toString('hex')}`;
        const token = `proxima_local_${randomBytes(32).toString('base64url')}`;
        const record = {
          schemaVersion: 1, sessionId, ...profile, sessionState: 'ACTIVE', accountState: 'ACTIVE',
          expiresAt: at + ttlMs, identityRevision: 1,
          providerIdentity: { issuer: LOCAL_ISSUER, subject: current.account_id, tenant: null }
        };
        if (!validSession(record) || record.accountId !== current.account_id) throw new Error('Invalid account');
        this.#db.prepare('INSERT INTO identity_sessions (session_id, record, version) VALUES (?, ?, 1)')
          .run(sessionId, JSON.stringify(record));
        this.#db.prepare('INSERT INTO session_identity_revisions (session_id, revision) VALUES (?, ?)')
          .run(sessionId, JSON.stringify(record.identityRevision));
        this.#db.prepare('INSERT INTO local_bearers (token_hash, session_id, username) VALUES (?, ?, ?)')
          .run(digest(token), sessionId, credentials.username);
        return { ok: true, token, expiresAt: record.expiresAt };
      });
    } catch { throw new Error('LOCAL_STORE_UNAVAILABLE'); }
  }

  // Synchronous provider.verify adapter for createSessionIdentity; bearer is not a session ID.
  verifyLocalBearer(token) {
    if (!bearerValid(token)) return { ok: false };
    try {
      const row = this.#db.prepare(`
        SELECT b.session_id, a.active, a.account_id FROM local_bearers b
        JOIN local_accounts a ON a.username = b.username WHERE b.token_hash = ?
      `).get(digest(token));
      if (!row || row.active !== 1) return { ok: false };
      const session = this.#readSession(row.session_id)?.record;
      const at = this.#clock.now();
      if (!time(at) || !session || session.accountId !== row.account_id ||
          session.sessionState !== 'ACTIVE' || session.accountState !== 'ACTIVE' || session.expiresAt <= at ||
          session.providerIdentity?.issuer !== LOCAL_ISSUER ||
          session.providerIdentity?.subject !== row.account_id || session.providerIdentity?.tenant !== null) return { ok: false };
      return { ok: true, schemaVersion: 1, ...session.providerIdentity, sessionId: session.sessionId, expiresAt: session.expiresAt };
    } catch { throw new Error('LOCAL_STORE_UNAVAILABLE'); }
  }

  revokeLocalBearer(token) {
    if (!bearerValid(token)) return false;
    return this.#transaction(() => {
      const row = this.#db.prepare('SELECT session_id FROM local_bearers WHERE token_hash = ?').get(digest(token));
      if (!row) return false;
      const current = this.#readSession(row.session_id);
      if (!current) throw new Error('Missing session');
      if (current.record.sessionState !== 'REVOKED') {
        if (!Number.isSafeInteger(current.version + 1)) throw new Error('Invalid session version');
        current.record.sessionState = 'REVOKED';
        this.#db.prepare('UPDATE identity_sessions SET record = ?, version = version + 1 WHERE session_id = ?')
          .run(JSON.stringify(current.record), row.session_id);
      }
      return true;
    });
  }

  #revokeLocalSessions(username) {
    const rows = this.#db.prepare('SELECT session_id FROM local_bearers WHERE username = ?').all(username);
    for (const row of rows) {
      const current = this.#readSession(row.session_id);
      if (!current) throw new Error('Invalid session');
      if (current.record.sessionState !== 'REVOKED') {
        if (!Number.isSafeInteger(current.version + 1)) throw new Error('Invalid session version');
        current.record.sessionState = 'REVOKED';
        this.#db.prepare('UPDATE identity_sessions SET record = ?, version = version + 1 WHERE session_id = ?')
          .run(JSON.stringify(current.record), row.session_id);
      }
    }
  }

  changeLocalPassword(credentials, newPassword) {
    if (!shape(credentials, ['username', 'password']) || !text(credentials.username) ||
        !passwordValid(credentials.password) || !passwordValid(newPassword)) return deny('AUTHENTICATION_FAILED');
    try {
      const account = this.#db.prepare('SELECT * FROM local_accounts WHERE username = ?').get(credentials.username);
      const salt = account?.salt ?? '00000000000000000000000000000000';
      const expected = account?.password_hash ?? '0'.repeat(64);
      if (!/^[a-f0-9]{32}$/.test(salt) || !/^[a-f0-9]{64}$/.test(expected)) throw new Error('Invalid credentials record');
      if (!timingSafeEqual(derive(credentials.password, salt), Buffer.from(expected, 'hex')) ||
          !account || account.active !== 1) return deny('AUTHENTICATION_FAILED');
      const newSalt = randomBytes(16).toString('hex');
      const newHash = derive(newPassword, newSalt).toString('hex');
      return this.#transaction(() => {
        const current = this.#db.prepare('SELECT salt, password_hash, active FROM local_accounts WHERE username = ?')
          .get(credentials.username);
        if (!current || current.active !== 1 || current.salt !== account.salt ||
            current.password_hash !== account.password_hash) return deny('AUTHENTICATION_FAILED');
        this.#revokeLocalSessions(credentials.username);
        this.#db.prepare('UPDATE local_accounts SET salt = ?, password_hash = ? WHERE username = ?')
          .run(newSalt, newHash, credentials.username);
        return { ok: true };
      });
    } catch { throw new Error('LOCAL_STORE_UNAVAILABLE'); }
  }

  // Trusted operator action. Revokes every existing session in the same SQLite transaction.
  disableLocalAccount(username) {
    if (!text(username)) return false;
    return this.#transaction(() => {
      const account = this.#db.prepare('SELECT username FROM local_accounts WHERE username = ?').get(username);
      if (!account) return false;
      this.#revokeLocalSessions(username);
      this.#db.prepare('UPDATE local_accounts SET active = 0 WHERE username = ?').run(username);
      return true;
    });
  }

  // Trusted local maintenance, not login/session issuance. CAS prevents lost updates or resurrection.
  setSession(record, { expectedVersion = 0 } = {}) {
    if (!validSession(record) || !time(expectedVersion)) throw new TypeError('Invalid local session record');
    const snapshot = structuredClone(record);
    return this.#transaction(() => {
      const current = this.#readSession(snapshot.sessionId);
      if ((current?.version ?? 0) !== expectedVersion) return deny('SESSION_CONFLICT');
      if (current?.record.sessionState === 'REVOKED') return deny('SESSION_REVOKED');
      const encodedRevision = JSON.stringify(snapshot.identityRevision);
      if (this.#db.prepare('SELECT revision FROM session_identity_revisions WHERE session_id = ? AND revision = ?')
        .get(snapshot.sessionId, encodedRevision)) return deny('SESSION_CONFLICT');
      const version = expectedVersion + 1;
      if (!Number.isSafeInteger(version)) return deny('SESSION_CONFLICT');
      this.#db.prepare(`
        INSERT INTO identity_sessions (session_id, record, version) VALUES (?, ?, ?)
        ON CONFLICT(session_id) DO UPDATE SET record = excluded.record, version = excluded.version
      `).run(snapshot.sessionId, JSON.stringify(snapshot), version);
      this.#db.prepare('INSERT INTO session_identity_revisions (session_id, revision) VALUES (?, ?)')
        .run(snapshot.sessionId, encodedRevision);
      return { ok: true, version };
    });
  }

  revokeSession(sessionId) {
    if (!text(sessionId)) return false;
    return this.#transaction(() => {
      const current = this.#readSession(sessionId);
      if (!current) return false;
      if (current.record.sessionState === 'REVOKED') return true;
      if (!Number.isSafeInteger(current.version + 1)) throw new Error('Invalid session version');
      current.record.sessionState = 'REVOKED';
      this.#db.prepare('UPDATE identity_sessions SET record = ?, version = version + 1 WHERE session_id = ?')
        .run(JSON.stringify(current.record), sessionId);
      return true;
    });
  }

  revokeGrant(grantId) {
    if (!text(grantId)) return false;
    return this.#transaction(() => {
      const row = this.#db.prepare('SELECT grant_id FROM admission_grants WHERE grant_id = ?').get(grantId);
      if (!row) return false;
      this.#db.prepare('UPDATE admission_grants SET revoked = 1 WHERE grant_id = ?').run(grantId);
      return true;
    });
  }

  registerGrant(claims) {
    if (!validClaim(claims)) return false;
    const snapshot = structuredClone(claims);
    return this.#transaction(() => {
      const at = this.#clock.now();
      if (!time(at) || at < snapshot.issuedAt || at >= snapshot.expiresAt) return false;
      const s = this.#readSession(snapshot.sessionId)?.record;
      if (sessionDenial(s, snapshot, at)) return false;
      const result = this.#db.prepare(`
        INSERT INTO admission_grants (grant_id, session_id, claims) VALUES (?, ?, ?)
        ON CONFLICT(grant_id) DO NOTHING
      `).run(snapshot.grantId, snapshot.sessionId, JSON.stringify(snapshot));
      return result.changes === 1;
    });
  }

  consumeGrant({ claims, now } = {}) {
    if (!validClaim(claims) || !time(now) || now < claims.issuedAt) return deny('GRANT_INVALID');
    const snapshot = structuredClone(claims);
    return this.#transaction(() => {
      const g = this.#db.prepare('SELECT session_id, claims, used, revoked FROM admission_grants WHERE grant_id = ?')
        .get(snapshot.grantId);
      if (!g || g.session_id !== snapshot.sessionId) return deny('GRANT_INVALID');
      const registered = JSON.parse(g.claims);
      if (!validClaim(registered) || !isDeepStrictEqual(registered, snapshot)) return deny('GRANT_INVALID');
      if (g.revoked !== 0) return deny('GRANT_REVOKED');
      if (g.used !== 0) return deny('GRANT_REPLAYED');
      const at = this.#clock.now();
      if (!time(at) || at < now) return deny('GRANT_INVALID');
      if (at >= snapshot.expiresAt) return deny('GRANT_EXPIRED');
      const reason = sessionDenial(this.#readSession(snapshot.sessionId)?.record, snapshot, at);
      if (reason) return deny(reason);
      const result = this.#db.prepare('UPDATE admission_grants SET used = 1 WHERE grant_id = ? AND used = 0 AND revoked = 0')
        .run(snapshot.grantId);
      return result.changes === 1 ? { ok: true } : deny('GRANT_REPLAYED');
    });
  }

  close() {
    if (this.#transactionActive) throw new Error('LOCAL_STORE_UNAVAILABLE');
    this.#db?.close();
    this.#db = null;
  }
}

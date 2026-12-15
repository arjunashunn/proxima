import { DatabaseSync } from 'node:sqlite';
import { isAbsolute } from 'node:path';
import { GUILD_OBJECTS, GUILD_SCHEMA } from './guild-schema.js';

const APPLICATION_ID = 1346916691;
const SCHEMA_VERSION = 2;
const MAX_BUSY_TIMEOUT_MS = 60_000;

const SCHEMA = `
  CREATE TABLE friend_requests (
    request_id TEXT PRIMARY KEY,
    requester_account_id TEXT NOT NULL,
    recipient_account_id TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('PENDING', 'ACCEPTED', 'DECLINED', 'WITHDRAWN', 'BLOCKED')),
    created_at INTEGER NOT NULL CHECK(created_at >= 0),
    updated_at INTEGER NOT NULL CHECK(updated_at >= created_at),
    CHECK(requester_account_id <> recipient_account_id)
  ) STRICT;

  CREATE UNIQUE INDEX one_pending_friend_request_per_pair
    ON friend_requests (
      CASE WHEN requester_account_id < recipient_account_id
        THEN requester_account_id ELSE recipient_account_id END,
      CASE WHEN requester_account_id < recipient_account_id
        THEN recipient_account_id ELSE requester_account_id END
    )
    WHERE state = 'PENDING';

  CREATE TABLE friend_relationships (
    relationship_id TEXT PRIMARY KEY,
    account_a TEXT NOT NULL,
    account_b TEXT NOT NULL,
    state TEXT NOT NULL CHECK(state IN ('ACTIVE', 'REMOVED')),
    established_at INTEGER NOT NULL CHECK(established_at >= 0),
    updated_at INTEGER NOT NULL CHECK(updated_at >= established_at),
    removed_at INTEGER,
    removed_by_account_id TEXT,
    CHECK(account_a < account_b),
    CHECK(
      (state = 'ACTIVE' AND removed_at IS NULL AND removed_by_account_id IS NULL)
      OR (state = 'REMOVED' AND removed_at IS NOT NULL AND removed_by_account_id IS NOT NULL)
    ),
    UNIQUE(account_a, account_b)
  ) STRICT;

  CREATE TABLE account_blocks (
    blocker_account_id TEXT NOT NULL,
    blocked_account_id TEXT NOT NULL,
    created_at INTEGER NOT NULL CHECK(created_at >= 0),
    CHECK(blocker_account_id <> blocked_account_id),
    PRIMARY KEY(blocker_account_id, blocked_account_id)
  ) STRICT;

  CREATE TABLE social_idempotency (
    actor_account_id TEXT NOT NULL,
    idempotency_key TEXT NOT NULL,
    action TEXT NOT NULL,
    payload_digest TEXT NOT NULL,
    response_json TEXT NOT NULL CHECK(json_valid(response_json)),
    created_at INTEGER NOT NULL CHECK(created_at >= 0),
    PRIMARY KEY(actor_account_id, idempotency_key)
  ) STRICT;
`;

export class LocalSocialStore {
  #db;
  #inTransaction = false;

  constructor({ filename, busyTimeoutMs = 1000 }) {
    if (typeof filename !== 'string' || !isAbsolute(filename)
      || filename === ':memory:' || filename.startsWith('file:')) {
      throw new TypeError('filename must be an explicit absolute local SQLite file path');
    }
    if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0
      || busyTimeoutMs > MAX_BUSY_TIMEOUT_MS) {
      throw new TypeError(`busyTimeoutMs must be between 0 and ${MAX_BUSY_TIMEOUT_MS}`);
    }

    this.#db = new DatabaseSync(filename, { timeout: busyTimeoutMs });
    try {
      this.#db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}`);
      this.#db.exec('PRAGMA foreign_keys = ON');
      this.#db.exec('PRAGMA synchronous = FULL');
      this.#initialize();
      this.#db.exec('PRAGMA journal_mode = WAL');
    } catch (error) {
      this.#db.close();
      throw error;
    }
  }

  #initialize() {
    this.transaction((db) => {
      const appId = db.prepare('PRAGMA application_id').get().application_id;
      const version = db.prepare('PRAGMA user_version').get().user_version;
      if (appId === 0 && version === 0) {
        const schemaObjects = db.prepare(`
          SELECT COUNT(*) AS count FROM sqlite_master
          WHERE type IN ('table', 'index', 'view', 'trigger') AND name NOT LIKE 'sqlite_%'
        `).get().count;
        if (schemaObjects !== 0) {
          throw new Error('SOCIAL_STORE_UNAVAILABLE: refusing to adopt an unmarked database');
        }
        db.exec(SCHEMA);
        db.exec(GUILD_SCHEMA);
        db.exec(`PRAGMA application_id = ${APPLICATION_ID}`);
        db.exec(`PRAGMA user_version = ${SCHEMA_VERSION}`);
        return;
      }
      if (appId !== APPLICATION_ID || ![1, SCHEMA_VERSION].includes(version)) {
        throw new Error('SOCIAL_STORE_UNAVAILABLE: unsupported or unrelated database');
      }
      const requiredObjects = [
        'friend_requests', 'friend_relationships', 'account_blocks', 'social_idempotency',
        'one_pending_friend_request_per_pair',
      ];
      const existing = new Set(db.prepare(`
        SELECT name FROM sqlite_master WHERE type IN ('table', 'index')
      `).all().map((row) => row.name));
      if (requiredObjects.some((object) => !existing.has(object))) {
        throw new Error('SOCIAL_STORE_UNAVAILABLE: incomplete social database');
      }
      if (version === 1) {
        db.exec(GUILD_SCHEMA);
        db.exec(`PRAGMA user_version = ${SCHEMA_VERSION}`);
      } else if (GUILD_OBJECTS.some((object) => !existing.has(object))) {
        throw new Error('SOCIAL_STORE_UNAVAILABLE: incomplete guild database');
      }
    });
  }

  transaction(operation) {
    if (this.#inTransaction) {
      throw new Error('SOCIAL_STORE_UNAVAILABLE: nested transactions are not supported');
    }
    this.#db.exec('BEGIN IMMEDIATE');
    this.#inTransaction = true;
    try {
      const result = operation(this.#db);
      if (result && typeof result.then === 'function') {
        throw new TypeError('SQLite transaction callbacks must be synchronous');
      }
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try {
        this.#db.exec('ROLLBACK');
      } catch {
        // Preserve the operation error; the connection is closed by the caller if needed.
      }
      throw error;
    } finally {
      this.#inTransaction = false;
    }
  }

  read(operation) {
    if (this.#inTransaction) {
      return operation(this.#db);
    }
    this.#db.exec('BEGIN');
    try {
      const result = operation(this.#db);
      if (result && typeof result.then === 'function') {
        throw new TypeError('SQLite read callbacks must be synchronous');
      }
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try {
        this.#db.exec('ROLLBACK');
      } catch {
        // Preserve the operation error.
      }
      throw error;
    }
  }

  close() {
    if (this.#inTransaction) {
      throw new Error('SOCIAL_STORE_UNAVAILABLE: cannot close during a transaction');
    }
    this.#db.close();
  }
}

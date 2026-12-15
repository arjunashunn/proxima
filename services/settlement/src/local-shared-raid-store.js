import { DatabaseSync } from 'node:sqlite';
import { createHash, randomBytes, randomUUID, timingSafeEqual } from 'node:crypto';
import { createLocalSqliteStore, LOCAL_SETTLEMENT_SCHEMA } from './sqlite-store.js';
import { canonicalize, createSettlementService, SUBMIT_PERMISSION } from './service.js';
import { systemClock } from './adapters.js';
import { raidCoreResultToSettlement } from './raid-core-adapter.js';
import { createSqliteMatchmakingStore, LOCAL_MATCHMAKING_SCHEMA } from '../../matchmaking/src/adapters/sqliteMatchmakingStore.js';
import { createTransactionalMatchmaking } from '../../matchmaking/src/index.js';

const APPLICATION_ID = 1347572804;
const VERSION = 6;
const META = `CREATE TABLE shared_raid_versions (
  service TEXT PRIMARY KEY, version INTEGER NOT NULL
) STRICT`;
const BINDINGS = `CREATE TABLE raid_instance_bindings (
  raid_instance_id TEXT PRIMARY KEY, raid_id TEXT NOT NULL, allocation_id TEXT NOT NULL UNIQUE,
  server_id TEXT NOT NULL, lease_version INTEGER NOT NULL CHECK(lease_version > 0), created_by TEXT NOT NULL
) STRICT`;
const NO_UPDATE = `CREATE TRIGGER raid_binding_no_update BEFORE UPDATE ON raid_instance_bindings BEGIN SELECT RAISE(ABORT, 'raid bindings are immutable'); END`;
const NO_DELETE = `CREATE TRIGGER raid_binding_no_delete BEFORE DELETE ON raid_instance_bindings BEGIN SELECT RAISE(ABORT, 'raid bindings are immutable'); END`;
const CREDENTIALS = `CREATE TABLE raid_server_credentials (
  credential_id TEXT PRIMARY KEY, secret_hash TEXT NOT NULL,
  raid_instance_id TEXT NOT NULL, allocation_id TEXT NOT NULL, server_id TEXT NOT NULL,
  lease_version INTEGER NOT NULL CHECK(lease_version > 0),
  issued_at INTEGER NOT NULL CHECK(issued_at >= 0),
  expires_at INTEGER NOT NULL CHECK(expires_at > issued_at),
  issued_by TEXT NOT NULL, revoked INTEGER NOT NULL CHECK(revoked IN (0, 1)),
  FOREIGN KEY(raid_instance_id) REFERENCES raid_instance_bindings(raid_instance_id)
) STRICT`;
const ONE_CURRENT = `CREATE UNIQUE INDEX raid_credential_one_current ON raid_server_credentials (raid_instance_id) WHERE revoked = 0`;
const CREDENTIAL_NO_DELETE = `CREATE TRIGGER raid_credential_no_delete BEFORE DELETE ON raid_server_credentials BEGIN SELECT RAISE(ABORT, 'credential records are immutable'); END`;
const CREDENTIAL_REVOKE_ONLY = `CREATE TRIGGER raid_credential_revoke_only BEFORE UPDATE ON raid_server_credentials
  WHEN OLD.revoked != 0 OR NEW.revoked != 1
    OR NEW.credential_id IS NOT OLD.credential_id OR NEW.secret_hash IS NOT OLD.secret_hash
    OR NEW.raid_instance_id IS NOT OLD.raid_instance_id OR NEW.allocation_id IS NOT OLD.allocation_id
    OR NEW.server_id IS NOT OLD.server_id OR NEW.lease_version IS NOT OLD.lease_version
    OR NEW.issued_at IS NOT OLD.issued_at OR NEW.expires_at IS NOT OLD.expires_at OR NEW.issued_by IS NOT OLD.issued_by
  BEGIN SELECT RAISE(ABORT, 'credential records may only be revoked'); END`;
const PARTICIPANTS = `CREATE TABLE raid_participant_bindings (
  raid_instance_id TEXT NOT NULL, participant_id TEXT NOT NULL,
  account_id TEXT NOT NULL, character_id TEXT NOT NULL, created_by TEXT NOT NULL,
  PRIMARY KEY(raid_instance_id, participant_id),
  UNIQUE(raid_instance_id, account_id), UNIQUE(raid_instance_id, character_id),
  FOREIGN KEY(raid_instance_id) REFERENCES raid_instance_bindings(raid_instance_id)
) STRICT`;
const PARTICIPANT_NO_UPDATE = `CREATE TRIGGER raid_participant_no_update BEFORE UPDATE ON raid_participant_bindings BEGIN SELECT RAISE(ABORT, 'participant bindings are immutable'); END`;
const PARTICIPANT_NO_DELETE = `CREATE TRIGGER raid_participant_no_delete BEFORE DELETE ON raid_participant_bindings BEGIN SELECT RAISE(ABORT, 'participant bindings are immutable'); END`;
const ATTESTATIONS = `CREATE TABLE raid_result_attestations (
  source_id TEXT NOT NULL, evidence_id TEXT NOT NULL, result_digest TEXT NOT NULL,
  raid_instance_id TEXT NOT NULL, participant_id TEXT NOT NULL, outcome TEXT NOT NULL,
  settlement_id TEXT NOT NULL UNIQUE,
  PRIMARY KEY(source_id, evidence_id),
  FOREIGN KEY(raid_instance_id, participant_id) REFERENCES raid_participant_bindings(raid_instance_id, participant_id),
  FOREIGN KEY(settlement_id) REFERENCES settlements(id)
) STRICT`;
const ATTESTATION_NO_UPDATE = `CREATE TRIGGER raid_attestation_no_update BEFORE UPDATE ON raid_result_attestations BEGIN SELECT RAISE(ABORT, 'result attestations are immutable'); END`;
const ATTESTATION_NO_DELETE = `CREATE TRIGGER raid_attestation_no_delete BEFORE DELETE ON raid_result_attestations BEGIN SELECT RAISE(ABORT, 'result attestations are immutable'); END`;
const SNAPSHOT_ATTESTATIONS = `CREATE TABLE raid_snapshot_attestations (
  source_id TEXT NOT NULL, evidence_id TEXT NOT NULL, snapshot_digest TEXT NOT NULL,
  snapshot_version INTEGER,
  PRIMARY KEY(source_id, evidence_id),
  FOREIGN KEY(source_id, evidence_id) REFERENCES raid_result_attestations(source_id, evidence_id)
) STRICT`;
const SNAPSHOT_NO_UPDATE = `CREATE TRIGGER raid_snapshot_attestation_no_update BEFORE UPDATE ON raid_snapshot_attestations BEGIN SELECT RAISE(ABORT, 'snapshot attestations are immutable'); END`;
const SNAPSHOT_NO_DELETE = `CREATE TRIGGER raid_snapshot_attestation_no_delete BEFORE DELETE ON raid_snapshot_attestations BEGIN SELECT RAISE(ABORT, 'snapshot attestations are immutable'); END`;
const v3Schemas = Object.freeze({
  settlement: LOCAL_SETTLEMENT_SCHEMA, matchmaking: LOCAL_MATCHMAKING_SCHEMA,
  raid_binding: Object.freeze({ version: 1, statements: Object.freeze([BINDINGS, NO_UPDATE, NO_DELETE]) }),
  raid_credential: Object.freeze({ version: 1, statements: Object.freeze([CREDENTIALS, ONE_CURRENT, CREDENTIAL_NO_DELETE, CREDENTIAL_REVOKE_ONLY]) }),
});
const v4Schemas = Object.freeze({ ...v3Schemas,
  raid_participant: Object.freeze({ version: 1, statements: Object.freeze([PARTICIPANTS, PARTICIPANT_NO_UPDATE, PARTICIPANT_NO_DELETE]) }),
});
const v5Schemas = Object.freeze({ ...v4Schemas,
  raid_attestation: Object.freeze({ version: 1, statements: Object.freeze([ATTESTATIONS, ATTESTATION_NO_UPDATE, ATTESTATION_NO_DELETE]) }),
});
const schemas = Object.freeze({ ...v5Schemas,
  raid_snapshot_attestation: Object.freeze({ version: 1, statements: Object.freeze([SNAPSHOT_ATTESTATIONS, SNAPSHOT_NO_UPDATE, SNAPSHOT_NO_DELETE]) }),
});
const normalize = (sql) => sql.replace(/\s+/g, ' ').trim().toLowerCase();
const validId = (value) => typeof value === 'string' && /^[A-Za-z0-9_.:-]{1,128}$/.test(value);
const digestSecret = (secret) => createHash('sha256').update(secret).digest('hex');
const RAID_CORE_FIELDS = new Set(['schemaVersion', 'resultVersion', 'raidInstanceId', 'participantId',
  'outcome', 'reason', 'lootSnapshotRef', 'finalizedSequence', 'idempotencyKey']);
const SNAPSHOT_FIELDS = new Set(['schemaVersion', 'snapshotVersion', 'reference', 'raidInstanceId', 'participantId', 'finalizedSequence', 'items']);
const ATTESTATION_CLAIMS = new Set(['verified', 'sourceId', 'evidenceId', 'resultDigest', 'raidInstanceId',
  'participantId', 'outcome', 'snapshotDigest', 'snapshotVersion']);

function assertCanonicalJson(value, ancestors = new Set(), depth = 0) {
  if (depth > 64) throw new TypeError('snapshot nesting too deep');
  if (value === null || typeof value === 'string' || typeof value === 'boolean') return;
  if (typeof value === 'number' && Number.isFinite(value) && !Object.is(value, -0)
    && (!Number.isInteger(value) || Number.isSafeInteger(value))) return;
  if (typeof value !== 'object' || ancestors.has(value)) throw new TypeError('snapshot must be canonical JSON');
  const isArray = Array.isArray(value);
  if (isArray && Object.getPrototypeOf(value) !== Array.prototype) throw new TypeError('snapshot must contain plain JSON arrays');
  if (!isArray && Object.getPrototypeOf(value) !== Object.prototype && Object.getPrototypeOf(value) !== null) {
    throw new TypeError('snapshot must contain plain JSON objects');
  }
  const props = Object.getOwnPropertyDescriptors(value);
  const keys = Reflect.ownKeys(value);
  if (isArray) {
    if (keys.length !== value.length + 1 || !keys.includes('length')) throw new TypeError('invalid snapshot array');
    for (let i = 0; i < value.length; i++) if (!Object.hasOwn(props, String(i))) throw new TypeError('invalid snapshot array');
  }
  ancestors.add(value);
  for (const key of keys) {
    if (isArray && key === 'length') continue;
    const prop = props[key];
    if (typeof key !== 'string' || !prop.enumerable || !Object.hasOwn(prop, 'value')) throw new TypeError('invalid snapshot property');
    assertCanonicalJson(prop.value, ancestors, depth + 1);
  }
  ancestors.delete(value);
}

// Null explicitly denotes no snapshot; otherwise this hashes the entire versioned JSON snapshot.
export function raidCoreSnapshotDigest(snapshot) {
  assertCanonicalJson(snapshot);
  if (snapshot !== null && (Array.isArray(snapshot) || typeof snapshot !== 'object'
    || Object.keys(snapshot).length !== SNAPSHOT_FIELDS.size || Object.keys(snapshot).some((key) => !SNAPSHOT_FIELDS.has(key))
    || snapshot.schemaVersion !== 1 || snapshot.snapshotVersion !== 1
    || typeof snapshot.reference !== 'string' || !snapshot.reference.trim()
    || !validId(snapshot.raidInstanceId) || !validId(snapshot.participantId)
    || !Number.isSafeInteger(snapshot.finalizedSequence) || snapshot.finalizedSequence < 0
    || !Array.isArray(snapshot.items))) throw new TypeError('invalid raid-core snapshot');
  return createHash('sha256').update(canonicalize(snapshot), 'utf8').digest('hex');
}

// SHA-256 of UTF-8 canonical JSON: sorted keys, JSON.stringify primitives, no whitespace.
export function raidCoreResultDigest(result) {
  const props = result && typeof result === 'object' && !Array.isArray(result) ? Object.getOwnPropertyDescriptors(result) : {};
  if (Object.keys(props).length !== RAID_CORE_FIELDS.size
    || Object.keys(props).some((key) => !RAID_CORE_FIELDS.has(key))
    || Object.values(props).some((prop) => !Object.hasOwn(prop, 'value'))) throw new TypeError('invalid raid-core result');
  const data = Object.fromEntries(Object.entries(props).map(([key, prop]) => [key, prop.value]));
  if (data.schemaVersion !== 1 || data.resultVersion !== 1 || !validId(data.raidInstanceId)
    || !validId(data.participantId) || !validId(data.idempotencyKey) || !['Extracted', 'Killed'].includes(data.outcome)
    || (data.reason !== null && typeof data.reason !== 'string')
    || (data.lootSnapshotRef !== null && typeof data.lootSnapshotRef !== 'string')
    || !Number.isSafeInteger(data.finalizedSequence) || data.finalizedSequence < 0) throw new TypeError('invalid raid-core result');
  return createHash('sha256').update(canonicalize(data), 'utf8').digest('hex');
}

// Internal local-development storage primitive, not an authorization boundary.
export function createLocalSharedRaidStore({ filename, config, busyTimeoutMs = 1000, lifecycleAuthority, matchmakingPorts, resultAttestor }) {
  if (typeof filename !== 'string' || !filename.trim() || filename === ':memory:' || filename.startsWith('file:')) {
    throw new TypeError('a local database filename is required');
  }
  if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
    throw new TypeError('invalid SQLite busy timeout');
  }
  if ((lifecycleAuthority !== undefined || matchmakingPorts !== undefined)
    && (typeof lifecycleAuthority?.authenticate !== 'function' || typeof lifecycleAuthority?.authorize !== 'function'
      || typeof matchmakingPorts?.clock?.now !== 'function' || typeof matchmakingPorts?.signer?.sign !== 'function'
      || typeof matchmakingPorts?.signer?.verify !== 'function'
      || typeof matchmakingPorts?.identity?.validateParticipant !== 'function'
      || typeof matchmakingPorts?.serverAuth?.verify !== 'function')) {
    throw new TypeError('lifecycle authority and trusted matchmaking ports are required together');
  }
  if (resultAttestor !== undefined && typeof resultAttestor?.verify !== 'function') throw new TypeError('invalid result attestor');
  const db = new DatabaseSync(filename, { allowExtension: false });
  let closed = false;
  let active = false;
  let writable = false;
  let rollbackOnly = false;
  let settlement;
  let matchmaking;
  let bindingMatchmaking;
  let bindingClock;
  let lifecycleBusy = false;
  const validators = new Map();
  const ensureOpen = () => { if (closed) throw new Error('shared raid store is closed'); };
  const synchronous = (fn) => {
    if (typeof fn !== 'function' || fn.constructor?.name === 'AsyncFunction') {
      throw new TypeError('shared transaction callback must be synchronous');
    }
    const result = fn();
    if (result && typeof result.then === 'function') {
      if (result instanceof Promise) result.catch(() => {});
      throw new TypeError('shared transaction callback must be synchronous');
    }
    return result;
  };
  function validate(expectedSchemas = schemas, expectedVersion = VERSION) {
    if (db.prepare('PRAGMA application_id').get().application_id !== APPLICATION_ID
      || db.prepare('PRAGMA user_version').get().user_version !== expectedVersion
      || db.prepare('PRAGMA foreign_keys').get().foreign_keys !== 1
      || db.prepare('PRAGMA synchronous').get().synchronous !== 2) {
      throw new Error('invalid shared raid store');
    }
    const expected = new Map([['shared_raid_versions', META]]);
    for (const schema of Object.values(expectedSchemas)) {
      for (const sql of schema.statements) expected.set(/^CREATE (?:UNIQUE )?(?:TABLE|INDEX|TRIGGER) (\w+)/.exec(sql)[1], sql);
    }
    const objects = db.prepare("SELECT name, type, sql FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
    if (objects.length !== expected.size || objects.some((row) =>
      normalize(row.sql ?? '') !== normalize(expected.get(row.name) ?? ''))) {
      throw new Error('invalid shared raid schema');
    }
    const versions = db.prepare('SELECT service, version FROM shared_raid_versions').all();
    if (versions.length !== Object.keys(expectedSchemas).length
      || versions.some((row) => expectedSchemas[row.service]?.version !== row.version)) {
      throw new Error('invalid shared raid versions');
    }
    if (db.prepare('PRAGMA foreign_key_check').get()) throw new Error('invalid shared raid foreign key');
    for (const binding of db.prepare('SELECT * FROM raid_instance_bindings').all()) {
      if (!validId(binding.raid_instance_id) || !validId(binding.raid_id) || !validId(binding.allocation_id)
        || !validId(binding.server_id) || !validId(binding.created_by)
        || !Number.isSafeInteger(binding.lease_version) || binding.lease_version < 1) {
        throw new Error('invalid shared raid binding');
      }
    }
    for (const credential of db.prepare(`SELECT c.*, b.allocation_id AS bound_allocation, b.server_id AS bound_server,
      b.lease_version AS bound_lease FROM raid_server_credentials c
      LEFT JOIN raid_instance_bindings b ON b.raid_instance_id = c.raid_instance_id`).all()) {
      if (!validId(credential.credential_id) || !/^[a-f0-9]{64}$/.test(credential.secret_hash)
        || !validId(credential.raid_instance_id) || !validId(credential.allocation_id)
        || !validId(credential.server_id) || !validId(credential.issued_by)
        || !Number.isSafeInteger(credential.lease_version) || credential.lease_version < 1
        || !Number.isSafeInteger(credential.issued_at) || credential.issued_at < 0
        || !Number.isSafeInteger(credential.expires_at) || credential.expires_at <= credential.issued_at
        || ![0, 1].includes(credential.revoked) || credential.bound_allocation !== credential.allocation_id
        || credential.bound_server !== credential.server_id || credential.bound_lease !== credential.lease_version) {
        throw new Error('invalid shared raid credential');
      }
    }
    if (expectedSchemas.raid_participant) {
      for (const participant of db.prepare('SELECT * FROM raid_participant_bindings').all()) {
        if (!validId(participant.raid_instance_id) || !validId(participant.participant_id)
          || !validId(participant.account_id) || !validId(participant.character_id)
          || !validId(participant.created_by)) throw new Error('invalid shared raid participant binding');
      }
      if (expectedSchemas.raid_attestation) {
        for (const row of db.prepare(`SELECT a.*, s.record, p.account_id, p.character_id FROM raid_result_attestations a
          JOIN settlements s ON s.id = a.settlement_id
          JOIN raid_participant_bindings p ON p.raid_instance_id = a.raid_instance_id AND p.participant_id = a.participant_id`).all()) {
          const record = JSON.parse(row.record);
          const core = record.raid_core;
          const original = {
            schemaVersion: core?.schema_version, resultVersion: core?.result_version,
            raidInstanceId: record.raid_instance_id, participantId: core?.participant_id,
            outcome: core?.outcome, reason: core?.reason, lootSnapshotRef: core?.loot_snapshot_ref,
            finalizedSequence: record.server_sequence, idempotencyKey: record.idempotency_key,
          };
          let resultDigest;
          try { resultDigest = raidCoreResultDigest(original); } catch { throw new Error('invalid shared raid attestation'); }
          if (!validId(row.source_id) || !validId(row.evidence_id) || !validId(row.settlement_id)
            || row.result_digest !== resultDigest || row.raid_instance_id !== original.raidInstanceId
            || row.participant_id !== original.participantId || row.outcome !== original.outcome
            || record.account_id !== row.account_id || record.character_id !== row.character_id
            || record.outcome !== (row.outcome === 'Extracted' ? 'EXTRACTED' : 'DIED')) {
            throw new Error('invalid shared raid attestation');
          }
        }
        if (expectedSchemas.raid_snapshot_attestation) {
          for (const row of db.prepare(`SELECT s.*, a.outcome FROM raid_snapshot_attestations s
            JOIN raid_result_attestations a ON a.source_id = s.source_id AND a.evidence_id = s.evidence_id`).all()) {
            if (!/^[a-f0-9]{64}$/.test(row.snapshot_digest)
              || (row.outcome === 'Extracted' ? row.snapshot_version !== 1 : row.snapshot_version !== null)
              || (row.outcome === 'Killed' && row.snapshot_digest !== raidCoreSnapshotDigest(null))) {
              throw new Error('invalid shared raid snapshot attestation');
            }
          }
        }
      }
    }
    for (const validateService of validators.values()) validateService();
  }
  function transaction(fn, write = true) {
    ensureOpen();
    if (active) {
      try {
        if (write && !writable) throw new Error('cannot write in a shared read transaction');
        return synchronous(fn);
      } catch (error) {
        rollbackOnly = true;
        throw error;
      }
    }
    active = true;
    writable = write;
    rollbackOnly = false;
    let begun = false;
    try {
      db.exec(write ? 'BEGIN IMMEDIATE' : 'BEGIN');
      begun = true;
      validate();
      const result = synchronous(fn);
      if (rollbackOnly) throw new Error('shared transaction is rollback-only');
      if (write) validate();
      db.exec('COMMIT');
      return result;
    } catch (error) {
      if (begun) {
        try { db.exec('ROLLBACK'); }
        catch { closed = true; try { db.close(); } catch {} }
      }
      throw error;
    } finally {
      active = false;
      writable = false;
      rollbackOnly = false;
    }
  }
  const shared = {
    database: db,
    transaction,
    initializeMatchmaking: false,
    version: (name) => db.prepare('SELECT version FROM shared_raid_versions WHERE service = ?').get(name)?.version,
    register(name, validator) {
      if (!Object.hasOwn(schemas, name) || validators.has(name) || typeof validator !== 'function') {
        throw new Error('invalid shared raid validator');
      }
      validators.set(name, validator);
    },
  };
  try {
    db.exec(`PRAGMA foreign_keys = ON; PRAGMA trusted_schema = OFF; PRAGMA synchronous = FULL; PRAGMA busy_timeout = ${busyTimeoutMs}`);
    db.exec('BEGIN IMMEDIATE');
    active = true;
    writable = true;
    const app = db.prepare('PRAGMA application_id').get().application_id;
    const version = db.prepare('PRAGMA user_version').get().user_version;
    const objects = db.prepare("SELECT name FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'").all();
    const isNew = app === 0 && version === 0 && objects.length === 0;
    if (!isNew && (app !== APPLICATION_ID || ![3, 4, 5, VERSION].includes(version))) throw new Error('invalid shared raid store');
    if (isNew) {
      db.exec(META);
      for (const [name, schema] of Object.entries(schemas)) {
        for (const sql of schema.statements) db.exec(sql);
        db.prepare('INSERT INTO shared_raid_versions VALUES (?, ?)').run(name, schema.version);
      }
      db.exec(`PRAGMA application_id = ${APPLICATION_ID}; PRAGMA user_version = ${VERSION}`);
    }
    shared.initializeMatchmaking = isNew;
    settlement = createLocalSqliteStore(filename, { shared });
    matchmaking = createSqliteMatchmakingStore({ filename, config, shared });
    shared.initializeMatchmaking = false;
    if (!isNew && version === 3) {
      validate(v3Schemas, 3);
      for (const sql of v4Schemas.raid_participant.statements) db.exec(sql);
      db.prepare('INSERT INTO shared_raid_versions VALUES (?, ?)').run('raid_participant', v4Schemas.raid_participant.version);
      db.exec('PRAGMA user_version = 4');
    }
    if (!isNew && (version === 3 || version === 4)) {
      validate(v4Schemas, 4);
      for (const sql of v5Schemas.raid_attestation.statements) db.exec(sql);
      db.prepare('INSERT INTO shared_raid_versions VALUES (?, ?)').run('raid_attestation', v5Schemas.raid_attestation.version);
      db.exec('PRAGMA user_version = 5');
    }
    if (!isNew && [3, 4, 5].includes(version)) {
      validate(v5Schemas, 5);
      for (const sql of schemas.raid_snapshot_attestation.statements) db.exec(sql);
      db.prepare('INSERT INTO shared_raid_versions VALUES (?, ?)').run('raid_snapshot_attestation', schemas.raid_snapshot_attestation.version);
      db.exec(`PRAGMA user_version = ${VERSION}`);
    }
    if (lifecycleAuthority) {
      const { clock, ids, signer, identity, serverAuth } = matchmakingPorts;
      bindingClock = { now() {
        const now = synchronous(() => clock.now());
        if (!Number.isSafeInteger(now) || now < 0) throw new Error('invalid matchmaking clock');
        return now;
      } };
      bindingMatchmaking = createTransactionalMatchmaking({ config, clock: bindingClock, ids, signer, identity, serverAuth, store: matchmaking });
    }
    validate();
    if (rollbackOnly) throw new Error('shared transaction is rollback-only');
    db.exec('COMMIT');
    active = false;
    writable = false;
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch {}
    try { db.close(); } catch {}
    throw error;
  }

  function assignment(allocationId) {
    let allocation;
    try { allocation = bindingMatchmaking.allocations.getAllocation(allocationId); }
    catch (error) {
      if (error?.code === 'ALLOCATION_NOT_FOUND') return null;
      throw error;
    }
    if (allocation.state !== 'ACTIVE' || !Array.isArray(allocation.participantRoster)
      || allocation.participantRoster.length === 0
      || !allocation.participantRoster.every((member) => member?.admission === 'ACCEPTED'
        && validId(member.accountId) && validId(member.characterId))) return null;
    const participant = allocation.participantRoster[0];
    const { serverId, leaseVersion } = allocation.serverAssignment;
    const server = bindingMatchmaking.servers.getServer(serverId);
    const now = bindingClock.now();
    if (!participant || !validId(serverId) || !Number.isSafeInteger(leaseVersion) || leaseVersion < 1
      || !Number.isSafeInteger(server.lastHeartbeatAt) || server.lastHeartbeatAt > now
      || bindingMatchmaking.allocations.checkSettlementAssignment({
        allocationId, serverId, leaseVersion, accountId: participant.accountId, characterId: participant.characterId,
      }) !== true) return null;
    return { serverId, leaseVersion };
  }

  const raidBindings = Object.freeze({
    create(credential, input) {
      if (!lifecycleAuthority || !bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (lifecycleBusy) throw new Error('lifecycle binding operation cannot be reentered');
      const props = input && typeof input === 'object' && !Array.isArray(input) ? Object.getOwnPropertyDescriptors(input) : {};
      if (Object.keys(props).sort().join('|') !== 'allocationId|raidId|raidInstanceId'
        || Object.values(props).some((prop) => !Object.hasOwn(prop, 'value') || !validId(prop.value))) {
        return { ok: false, code: 'INVALID_BINDING' };
      }
      const { raidId, raidInstanceId, allocationId } = Object.fromEntries(Object.entries(props).map(([key, prop]) => [key, prop.value]));
      lifecycleBusy = true;
      try {
        return transaction(() => {
          let principal;
          try {
            principal = synchronous(() => lifecycleAuthority.authenticate(credential));
            if (principal && typeof principal === 'object') principal = structuredClone(principal);
          }
          catch { return { ok: false, code: 'LIFECYCLE_AUTHENTICATION_UNAVAILABLE' }; }
          if (!principal || typeof principal !== 'object' || Array.isArray(principal) || !validId(principal.id)) {
            return { ok: false, code: 'LIFECYCLE_UNAUTHENTICATED' };
          }
          const creatorId = principal.id;
          const authorize = (phase, binding) => {
            try {
              const decision = synchronous(() => lifecycleAuthority.authorize({
                principal: structuredClone(principal), action: 'raid.binding.create', phase, binding: { ...binding },
              }));
              return decision === true ? null : 'LIFECYCLE_FORBIDDEN';
            } catch { return 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE'; }
          };
          const requestDenial = authorize('REQUEST', { raidId, raidInstanceId, allocationId });
          if (requestDenial) return { ok: false, code: requestDenial };
          const current = assignment(allocationId);
          if (!current) return { ok: false, code: 'ALLOCATION_NOT_ACTIVE' };
          const binding = { raidId, raidInstanceId, allocationId, ...current };
          const assignmentDenial = authorize('ASSIGNMENT', binding);
          if (assignmentDenial) return { ok: false, code: assignmentDenial };
          const rechecked = assignment(allocationId);
          if (!rechecked || rechecked.serverId !== current.serverId || rechecked.leaseVersion !== current.leaseVersion) {
            return { ok: false, code: 'ALLOCATION_NOT_ACTIVE' };
          }
          const existing = db.prepare('SELECT * FROM raid_instance_bindings WHERE raid_instance_id = ? OR allocation_id = ?').all(raidInstanceId, allocationId);
          if (existing.length) {
            const same = existing.length === 1 && existing[0].raid_instance_id === raidInstanceId
              && existing[0].raid_id === raidId && existing[0].allocation_id === allocationId
              && existing[0].server_id === current.serverId && existing[0].lease_version === current.leaseVersion;
            return same ? { ok: true, replayed: true, binding } : { ok: false, code: 'BINDING_CONFLICT' };
          }
          db.prepare('INSERT INTO raid_instance_bindings VALUES (?, ?, ?, ?, ?, ?)')
            .run(raidInstanceId, raidId, allocationId, current.serverId, current.leaseVersion, creatorId);
          return { ok: true, replayed: false, binding };
        });
      } finally {
        lifecycleBusy = false;
      }
    },
    check(binding, context) {
      const { raid_id: raidId, raid_instance_id: raidInstanceId, server_id: serverId } = binding ?? {};
      const leaseVersion = context?.serverLeaseVersion;
      if (!validId(raidId) || !validId(raidInstanceId) || !validId(serverId)
        || !Number.isSafeInteger(leaseVersion) || leaseVersion < 1) return { allowed: false };
      return transaction(() => {
        const row = db.prepare('SELECT * FROM raid_instance_bindings WHERE raid_instance_id = ?').get(raidInstanceId);
        if (!row || row.raid_id !== raidId || row.server_id !== serverId
          || row.lease_version !== leaseVersion) return { allowed: false };
        return { allowed: true, allocationId: row.allocation_id };
      }, false);
    },
  });

  function lifecyclePrincipal(credential) {
    let principal;
    try {
      principal = synchronous(() => lifecycleAuthority.authenticate(credential));
      if (principal && typeof principal === 'object') principal = structuredClone(principal);
    } catch { return { code: 'LIFECYCLE_AUTHENTICATION_UNAVAILABLE' }; }
    if (!principal || typeof principal !== 'object' || Array.isArray(principal) || !validId(principal.id)) {
      return { code: 'LIFECYCLE_UNAUTHENTICATED' };
    }
    return { principal };
  }
  function lifecycleDecision(principal, action, phase, binding) {
    try {
      return synchronous(() => lifecycleAuthority.authorize({
        principal: structuredClone(principal), action, phase, binding: { ...binding },
      })) === true ? null : 'LIFECYCLE_FORBIDDEN';
    } catch { return 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE'; }
  }
  function admittedParticipant(raid, accountId) {
    const current = assignment(raid.allocation_id);
    if (!current || current.serverId !== raid.server_id || current.leaseVersion !== raid.lease_version) return null;
    const allocation = bindingMatchmaking.allocations.getAllocation(raid.allocation_id);
    const matches = allocation.participantRoster.filter((member) => member.accountId === accountId && member.admission === 'ACCEPTED');
    if (matches.length !== 1 || !validId(matches[0].characterId)
      || bindingMatchmaking.allocations.checkSettlementAssignment({
        allocationId: raid.allocation_id, serverId: raid.server_id, leaseVersion: raid.lease_version,
        accountId, characterId: matches[0].characterId,
      }) !== true) return null;
    return matches[0].characterId;
  }
  const raidParticipants = Object.freeze({
    create(credential, input) {
      if (!lifecycleAuthority || !bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (lifecycleBusy) throw new Error('lifecycle binding operation cannot be reentered');
      const props = input && typeof input === 'object' && !Array.isArray(input) ? Object.getOwnPropertyDescriptors(input) : {};
      if (Object.keys(props).sort().join('|') !== 'accountId|participantId|raidInstanceId'
        || Object.values(props).some((prop) => !Object.hasOwn(prop, 'value') || !validId(prop.value))) {
        return { ok: false, code: 'INVALID_PARTICIPANT_BINDING' };
      }
      const { raidInstanceId, participantId, accountId } = Object.fromEntries(Object.entries(props).map(([key, prop]) => [key, prop.value]));
      lifecycleBusy = true;
      try {
        return transaction(() => {
          const auth = lifecyclePrincipal(credential);
          if (auth.code) return { ok: false, code: auth.code };
          const action = 'raid.participant.bind';
          const requestDenial = lifecycleDecision(auth.principal, action, 'REQUEST', { raidInstanceId, participantId, accountId });
          if (requestDenial) return { ok: false, code: requestDenial };
          const raid = db.prepare('SELECT * FROM raid_instance_bindings WHERE raid_instance_id = ?').get(raidInstanceId);
          if (!raid) return { ok: false, code: 'BINDING_NOT_FOUND' };
          const characterId = admittedParticipant(raid, accountId);
          if (!characterId) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
          const binding = { raidId: raid.raid_id, raidInstanceId, participantId, accountId, characterId,
            allocationId: raid.allocation_id, serverId: raid.server_id, leaseVersion: raid.lease_version };
          const assignmentDenial = lifecycleDecision(auth.principal, action, 'ASSIGNMENT', binding);
          if (assignmentDenial) return { ok: false, code: assignmentDenial };
          if (admittedParticipant(raid, accountId) !== characterId) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
          const existing = db.prepare(`SELECT * FROM raid_participant_bindings WHERE raid_instance_id = ?
            AND (participant_id = ? OR account_id = ? OR character_id = ?)`).all(raidInstanceId, participantId, accountId, characterId);
          if (existing.length) {
            const same = existing.length === 1 && existing[0].participant_id === participantId
              && existing[0].account_id === accountId && existing[0].character_id === characterId;
            return same ? { ok: true, replayed: true, binding } : { ok: false, code: 'PARTICIPANT_BINDING_CONFLICT' };
          }
          db.prepare('INSERT INTO raid_participant_bindings VALUES (?, ?, ?, ?, ?)')
            .run(raidInstanceId, participantId, accountId, characterId, auth.principal.id);
          return { ok: true, replayed: false, binding };
        });
      } finally { lifecycleBusy = false; }
    },
    check(input) {
      const { raidInstanceId, participantId } = input ?? {};
      if (!validId(raidInstanceId) || !validId(participantId)) return { allowed: false };
      return transaction(() => {
        const row = db.prepare('SELECT account_id, character_id FROM raid_participant_bindings WHERE raid_instance_id = ? AND participant_id = ?')
          .get(raidInstanceId, participantId);
        return row ? { allowed: true, accountId: row.account_id, characterId: row.character_id } : { allowed: false };
      }, false);
    },
  });
  const serverCredentials = Object.freeze({
    issue(credential, input) {
      if (!lifecycleAuthority || !bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (active || lifecycleBusy) throw new Error('credential issuance requires an outermost transaction');
      const props = input && typeof input === 'object' && !Array.isArray(input) ? Object.getOwnPropertyDescriptors(input) : {};
      if (Object.keys(props).sort().join('|') !== 'expiresAt|raidInstanceId'
        || !Object.hasOwn(props.raidInstanceId, 'value') || !validId(props.raidInstanceId.value)
        || !Object.hasOwn(props.expiresAt, 'value') || !Number.isSafeInteger(props.expiresAt.value) || props.expiresAt.value < 0) {
        return { ok: false, code: 'INVALID_CREDENTIAL_REQUEST' };
      }
      const raidInstanceId = props.raidInstanceId.value;
      const expiresAt = props.expiresAt.value;
      lifecycleBusy = true;
      try {
        return transaction(() => {
          const auth = lifecyclePrincipal(credential);
          if (auth.code) return { ok: false, code: auth.code };
          const action = 'raid.server_credential.issue';
          const requestDenial = lifecycleDecision(auth.principal, action, 'REQUEST', { raidInstanceId, expiresAt });
          if (requestDenial) return { ok: false, code: requestDenial };
          const row = db.prepare('SELECT * FROM raid_instance_bindings WHERE raid_instance_id = ?').get(raidInstanceId);
          if (!row) return { ok: false, code: 'BINDING_NOT_FOUND' };
          const current = assignment(row.allocation_id);
          if (!current || current.serverId !== row.server_id || current.leaseVersion !== row.lease_version) {
            return { ok: false, code: 'ALLOCATION_NOT_ACTIVE' };
          }
          const binding = { raidId: row.raid_id, raidInstanceId, allocationId: row.allocation_id,
            serverId: row.server_id, leaseVersion: row.lease_version, expiresAt };
          const assignmentDenial = lifecycleDecision(auth.principal, action, 'ASSIGNMENT', binding);
          if (assignmentDenial) return { ok: false, code: assignmentDenial };
          const rechecked = assignment(row.allocation_id);
          const issuedAt = bindingClock.now();
          if (!rechecked || rechecked.serverId !== row.server_id || rechecked.leaseVersion !== row.lease_version) {
            return { ok: false, code: 'ALLOCATION_NOT_ACTIVE' };
          }
          if (expiresAt <= issuedAt) return { ok: false, code: 'INVALID_EXPIRY' };
          const credentialId = `cred_${randomUUID()}`;
          const secret = randomBytes(32).toString('base64url');
          const secretHash = digestSecret(secret);
          db.prepare('UPDATE raid_server_credentials SET revoked = 1 WHERE raid_instance_id = ? AND revoked = 0').run(raidInstanceId);
          db.prepare('INSERT INTO raid_server_credentials VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 0)')
            .run(credentialId, secretHash, raidInstanceId, row.allocation_id, row.server_id, row.lease_version,
              issuedAt, expiresAt, auth.principal.id);
          return { ok: true, credentialId, credential: `rsc1.${credentialId}.${secret}`, expiresAt };
        });
      } finally { lifecycleBusy = false; }
    },
    revoke(credential, input) {
      if (!lifecycleAuthority || !bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (active || lifecycleBusy) throw new Error('credential revocation requires an outermost transaction');
      const props = input && typeof input === 'object' && !Array.isArray(input) ? Object.getOwnPropertyDescriptors(input) : {};
      if (Object.keys(props).join('|') !== 'credentialId' || !Object.hasOwn(props.credentialId, 'value')
        || !validId(props.credentialId.value)) return { ok: false, code: 'INVALID_CREDENTIAL_REQUEST' };
      const credentialId = props.credentialId.value;
      lifecycleBusy = true;
      try {
        return transaction(() => {
          const auth = lifecyclePrincipal(credential);
          if (auth.code) return { ok: false, code: auth.code };
          const action = 'raid.server_credential.revoke';
          const requestDenial = lifecycleDecision(auth.principal, action, 'REQUEST', { credentialId });
          if (requestDenial) return { ok: false, code: requestDenial };
          const row = db.prepare('SELECT * FROM raid_server_credentials WHERE credential_id = ?').get(credentialId);
          if (!row) return { ok: false, code: 'CREDENTIAL_NOT_FOUND' };
          const binding = { credentialId, raidInstanceId: row.raid_instance_id, allocationId: row.allocation_id,
            serverId: row.server_id, leaseVersion: row.lease_version };
          const assignmentDenial = lifecycleDecision(auth.principal, action, 'ASSIGNMENT', binding);
          if (assignmentDenial) return { ok: false, code: assignmentDenial };
          if (row.revoked === 1) return { ok: true, replayed: true };
          db.prepare('UPDATE raid_server_credentials SET revoked = 1 WHERE credential_id = ?').run(credentialId);
          return { ok: true, replayed: false };
        });
      } finally { lifecycleBusy = false; }
    },
  });

  function credentialRow(credentialId) {
    return db.prepare('SELECT * FROM raid_server_credentials WHERE credential_id = ?').get(credentialId);
  }
  const serverAuthenticator = {
    authenticate(credential) {
      if (typeof credential !== 'string') return null;
      const parts = /^rsc1\.([A-Za-z0-9_.:-]{1,128})\.([A-Za-z0-9_-]{43})$/.exec(credential);
      if (!parts) return null;
      return transaction(() => {
        const row = credentialRow(parts[1]);
        if (!row || row.revoked !== 0) return null;
        const now = bindingClock.now();
        if (now < row.issued_at || now >= row.expires_at) return null;
        const actual = Buffer.from(digestSecret(parts[2]), 'hex');
        const expected = Buffer.from(row.secret_hash, 'hex');
        if (actual.length !== expected.length || !timingSafeEqual(actual, expected)) return null;
        return { id: row.server_id, kind: 'dedicated_server', trusted: true, permissions: [SUBMIT_PERMISSION],
          serverLeaseVersion: row.lease_version, serverCredentialId: row.credential_id };
      }, false);
    },
  };
  const transactionBindingAuthorizer = {
    authorize(binding, context) {
      const row = credentialRow(context.serverCredentialId);
      if (!row || row.revoked !== 0) return { allowed: false };
      const now = bindingClock.now();
      if (now < row.issued_at || row.expires_at <= now
        || row.lease_version !== context.serverLeaseVersion || row.server_id !== binding.server_id
        || row.raid_instance_id !== binding.raid_instance_id) return { allowed: false };
      const mapped = raidBindings.check(binding, context);
      if (!mapped.allowed || mapped.allocationId !== row.allocation_id) return { allowed: false };
      const assigned = bindingMatchmaking.allocations.checkSettlementAssignment({
        allocationId: row.allocation_id, serverId: row.server_id, leaseVersion: row.lease_version,
        accountId: binding.account_id, characterId: binding.character_id,
      });
      if (assigned !== true) return { allowed: false };
      const server = bindingMatchmaking.servers.getServer(row.server_id);
      return { allowed: Number.isSafeInteger(server.lastHeartbeatAt) && server.lastHeartbeatAt <= bindingClock.now() };
    },
  };
  const rejectRaidCore = (code, detail, submitter = null) => {
    settlement.transaction((tx) => tx.appendAudit({ at: systemClock.now(), event: 'SETTLEMENT_REJECTED', code, submitter }));
    return { ok: false, code, detail };
  };
  function verifyResultAttestation(evidence, source, digest, snapshotDigest, snapshotVersion) {
    try {
      const verified = synchronous(() => resultAttestor.verify(structuredClone(evidence)));
      const claims = structuredClone(verified);
      if (!claims || typeof claims !== 'object' || Array.isArray(claims)
        || Object.keys(claims).length !== ATTESTATION_CLAIMS.size
        || Object.keys(claims).some((key) => !ATTESTATION_CLAIMS.has(key))
        || claims.verified !== true || !validId(claims.sourceId) || !validId(claims.evidenceId)
        || claims.resultDigest !== digest || claims.raidInstanceId !== source.raidInstanceId
        || claims.participantId !== source.participantId || claims.outcome !== source.outcome
        || claims.snapshotDigest !== snapshotDigest || claims.snapshotVersion !== snapshotVersion) return null;
      return { sourceId: claims.sourceId, evidenceId: claims.evidenceId, resultDigest: claims.resultDigest,
        raidInstanceId: claims.raidInstanceId, participantId: claims.participantId, outcome: claims.outcome,
        snapshotDigest: claims.snapshotDigest, snapshotVersion: claims.snapshotVersion };
    } catch { return null; }
  }
  return Object.freeze({
    settlement,
    matchmaking,
    raidBindings,
    raidParticipants,
    serverCredentials,
    serverAuthenticator,
    settleRaidResult(credential, result, idempotencyKey) {
      ensureOpen();
      if (!bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (active) throw new Error('settlement requires an outermost transaction');
      return rejectRaidCore('ATTESTATION_REQUIRED', 'base results lack independently attested raid-core evidence');
    },
    settleRaidCoreResult(credential, result, options = {}) {
      ensureOpen();
      if (!bindingMatchmaking) return { ok: false, code: 'LIFECYCLE_AUTHORITY_ABSENT' };
      if (active) throw new Error('settlement requires an outermost transaction');
      if (!resultAttestor) return { ok: false, code: 'ATTESTOR_ABSENT' };
      let source;
      let supplied;
      let snapshotDigest;
      try {
        const props = options && typeof options === 'object' && !Array.isArray(options) ? Object.getOwnPropertyDescriptors(options) : {};
        if (!Object.hasOwn(props, 'snapshot') || Reflect.ownKeys(props).some((key) => typeof key !== 'string'
          || !['snapshot', 'attestation'].includes(key) || !props[key].enumerable || !Object.hasOwn(props[key], 'value'))) throw new TypeError('invalid options');
        snapshotDigest = raidCoreSnapshotDigest(props.snapshot.value);
        source = structuredClone(result);
        supplied = structuredClone(options);
        if (snapshotDigest !== raidCoreSnapshotDigest(supplied.snapshot)) throw new TypeError('snapshot changed');
      } catch { source = null; supplied = null; }
      if (!source || typeof source !== 'object' || Array.isArray(source)
        || Object.keys(source).some((key) => !RAID_CORE_FIELDS.has(key))
        || !validId(source.raidInstanceId) || !validId(source.participantId) || !validId(source.idempotencyKey)
        || !supplied || typeof supplied !== 'object' || Array.isArray(supplied)
        || Object.keys(supplied).some((key) => key !== 'snapshot' && key !== 'attestation')
        || !snapshotDigest
        || (source.outcome === 'Extracted' && (supplied.snapshot === null
          || supplied.snapshot.reference !== source.lootSnapshotRef || supplied.snapshot.raidInstanceId !== source.raidInstanceId
          || supplied.snapshot.participantId !== source.participantId || supplied.snapshot.finalizedSequence !== source.finalizedSequence))
        || (source.outcome === 'Killed' && (supplied.snapshot !== null || source.lootSnapshotRef !== null))) {
        return rejectRaidCore('INVALID_RESULT', 'unsupported raid-core result or context');
      }
      if (supplied.attestation == null) return rejectRaidCore('ATTESTATION_REQUIRED', 'result attestation required');
      if (Array.isArray(supplied.attestation) || !['object', 'string'].includes(typeof supplied.attestation)) {
        return rejectRaidCore('INVALID_RESULT', 'exactly one attestation is required');
      }
      return transaction(() => {
        const principal = serverAuthenticator.authenticate(credential);
        if (!principal) return rejectRaidCore('UNAUTHENTICATED', 'submitter not authenticated');
        let resultDigest;
        try { resultDigest = raidCoreResultDigest(source); }
        catch { return rejectRaidCore('INVALID_RESULT', 'invalid raid-core result', principal.id); }
        const snapshotVersion = supplied.snapshot === null ? null : supplied.snapshot.snapshotVersion;
        const claims = verifyResultAttestation(supplied.attestation, source, resultDigest, snapshotDigest, snapshotVersion);
        if (!claims) return rejectRaidCore('ATTESTATION_DENIED', 'result attestation not verified', principal.id);
        const prior = db.prepare('SELECT * FROM raid_result_attestations WHERE source_id = ? AND evidence_id = ?')
          .get(claims.sourceId, claims.evidenceId);
        if (prior && (prior.result_digest !== resultDigest || prior.raid_instance_id !== source.raidInstanceId
          || prior.participant_id !== source.participantId || prior.outcome !== source.outcome)) {
          return rejectRaidCore('ATTESTATION_REPLAYED', 'evidence already bound to another result', principal.id);
        }
        const priorSnapshot = prior && db.prepare('SELECT * FROM raid_snapshot_attestations WHERE source_id = ? AND evidence_id = ?')
          .get(claims.sourceId, claims.evidenceId);
        if (prior && !priorSnapshot) return rejectRaidCore('ATTESTATION_UNBOUND_REPLAY', 'existing evidence does not bind a snapshot', principal.id);
        if (priorSnapshot && (priorSnapshot.snapshot_digest !== snapshotDigest || priorSnapshot.snapshot_version !== snapshotVersion)) {
          return rejectRaidCore('ATTESTATION_REPLAYED', 'evidence already bound to another snapshot', principal.id);
        }
        const participant = db.prepare(`SELECT p.*, r.raid_id FROM raid_participant_bindings p
          JOIN raid_instance_bindings r ON r.raid_instance_id = p.raid_instance_id
          WHERE p.raid_instance_id = ? AND p.participant_id = ?`).get(source.raidInstanceId, source.participantId);
        if (!participant) return rejectRaidCore('BINDING_DENIED', 'raid participant binding not authorized', principal.id);
        let proposal;
        try {
          proposal = raidCoreResultToSettlement(source, {
            raidId: participant.raid_id, participantId: source.participantId, accountId: participant.account_id,
            characterId: participant.character_id, serverId: principal.id, snapshot: supplied.snapshot,
          });
        } catch { return rejectRaidCore('INVALID_RESULT', 'raid-core result or snapshot invalid', principal.id); }
        if (!prior) {
          const existing = db.prepare('SELECT digest FROM idempotency WHERE key = ?').get(source.idempotencyKey);
          const { idempotency_key: _key, ...payload } = proposal;
          const proposalDigest = createHash('sha256').update(canonicalize(payload), 'utf8').digest('hex');
          if (existing?.digest === proposalDigest) {
            const binding = { raid_id: proposal.raid_id, raid_instance_id: proposal.raid_instance_id,
              server_id: proposal.server_id, account_id: proposal.account_id, character_id: proposal.character_id };
            const context = { serverLeaseVersion: principal.serverLeaseVersion, serverCredentialId: principal.serverCredentialId };
            let allowed = false;
            try { allowed = transactionBindingAuthorizer.authorize(binding, context).allowed === true; } catch {}
            if (!allowed) return rejectRaidCore('BINDING_DENIED', 'raid/server/participant binding not authorized', principal.id);
            return rejectRaidCore('ATTESTATION_UNBOUND_REPLAY', 'existing settlement has no matching evidence', principal.id);
          }
        }
        const authorizer = {
          authorize(binding, context) {
            const checked = verifyResultAttestation(supplied.attestation, source, resultDigest, snapshotDigest, snapshotVersion);
            if (!checked || canonicalize(checked) !== canonicalize(claims)) return { allowed: false };
            const evidence = db.prepare('SELECT * FROM raid_result_attestations WHERE source_id = ? AND evidence_id = ?')
              .get(claims.sourceId, claims.evidenceId);
            if (prior ? (!evidence || evidence.settlement_id !== prior.settlement_id
              || evidence.result_digest !== resultDigest) : !!evidence) return { allowed: false };
            const snapshotEvidence = db.prepare('SELECT * FROM raid_snapshot_attestations WHERE source_id = ? AND evidence_id = ?')
              .get(claims.sourceId, claims.evidenceId);
            if (prior ? (!snapshotEvidence || snapshotEvidence.snapshot_digest !== snapshotDigest
              || snapshotEvidence.snapshot_version !== snapshotVersion) : !!snapshotEvidence) return { allowed: false };
            const current = db.prepare('SELECT account_id, character_id FROM raid_participant_bindings WHERE raid_instance_id = ? AND participant_id = ?')
              .get(source.raidInstanceId, source.participantId);
            if (!current || binding.raid_instance_id !== source.raidInstanceId
              || current.account_id !== binding.account_id || current.character_id !== binding.character_id) return { allowed: false };
            return transactionBindingAuthorizer.authorize(binding, context);
          },
        };
        const service = createSettlementService({ store: settlement, authenticator: serverAuthenticator,
          transactionBindingAuthorizer: authorizer, clock: systemClock, ids: { next: (prefix) => `${prefix}_${randomUUID()}` } });
        const response = service.settleRaidResult(credential, proposal, source.idempotencyKey);
        if (response.ok && prior && response.settlement_id !== prior.settlement_id) {
          throw new Error('attestation settlement mismatch');
        }
        if (response.ok && !prior) {
          if (response.replayed) throw new Error('attestation required for existing settlement');
          db.prepare('INSERT INTO raid_result_attestations VALUES (?, ?, ?, ?, ?, ?, ?)')
            .run(claims.sourceId, claims.evidenceId, resultDigest, source.raidInstanceId, source.participantId, source.outcome, response.settlement_id);
          db.prepare('INSERT INTO raid_snapshot_attestations VALUES (?, ?, ?, ?)')
            .run(claims.sourceId, claims.evidenceId, snapshotDigest, snapshotVersion);
        }
        return response;
      });
    },
    transaction,
    close() {
      if (active) throw new Error('cannot close shared raid store during a transaction');
      if (!closed) {
        settlement.close();
        matchmaking.close();
        db.close();
        closed = true;
      }
    },
  });
}

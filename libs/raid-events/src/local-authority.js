import { createHash, randomBytes, randomUUID } from 'node:crypto';
import { isAbsolute } from 'node:path';
import { DatabaseSync } from 'node:sqlite';

const MAX_TIME = 24 * 60 * 60 * 1000;
const MAX_REVISION = Number.MAX_SAFE_INTEGER - 1;
const RAID_ID = /^(?!0{32}$)[0-9a-f]{32}$/;
const ID = /^[a-z0-9][a-z0-9._-]{0,127}$/;
const DIGEST = /^[0-9a-f]{64}$/;

function assert(condition, message) {
  if (!condition) throw new Error(message);
}
function keys(value, expected) {
  return value && typeof value === 'object' && !Array.isArray(value) &&
    Object.keys(value).length === expected.length && expected.every((key) => Object.hasOwn(value, key));
}
function id(value) { return typeof value === 'string' && ID.test(value); }
function raidId(value) { return typeof value === 'string' && RAID_ID.test(value); }
function digest(value) { return typeof value === 'string' && DIGEST.test(value); }
function integer(value, min, max = MAX_REVISION) {
  return Number.isSafeInteger(value) && value >= min && value <= max;
}
function hash(value) { return createHash('sha256').update(value, 'utf8').digest('hex'); }
function gate(fn, ...args) {
  assert(typeof fn === 'function' && fn(...args) === true, 'Required authority unavailable or rejected');
}
function open(filename) {
  assert(typeof filename === 'string' && isAbsolute(filename), 'Absolute database path required');
  const db = new DatabaseSync(filename);
  try {
    db.exec(`PRAGMA busy_timeout = 1000; PRAGMA synchronous = FULL;
      CREATE TABLE IF NOT EXISTS event_local_lease (
        singleton INTEGER PRIMARY KEY CHECK(singleton = 1), epoch INTEGER NOT NULL,
        credential_hash TEXT NOT NULL UNIQUE, active INTEGER NOT NULL CHECK(active IN (0, 1))
      ) STRICT;
      CREATE TABLE IF NOT EXISTS event_local_credential_history (
        credential_hash TEXT PRIMARY KEY, epoch INTEGER NOT NULL UNIQUE
      ) STRICT;
      CREATE TABLE IF NOT EXISTS event_local_raid_clock (
        raid_id TEXT PRIMARY KEY, map_id TEXT NOT NULL, admission_id TEXT NOT NULL,
        catalog_hash TEXT NOT NULL, elapsed_ms INTEGER NOT NULL,
        revision INTEGER NOT NULL, status TEXT NOT NULL
          CHECK(status IN ('PAUSED', 'RUNNING', 'RECOVERY_REQUIRED', 'STOPPED')),
        owner_id TEXT
      ) STRICT;
      CREATE TABLE IF NOT EXISTS event_local_world_target (
        raid_id TEXT NOT NULL, target_id TEXT NOT NULL, target_kind TEXT NOT NULL,
        locked INTEGER NOT NULL CHECK(locked IN (0, 1)), revision INTEGER NOT NULL,
        PRIMARY KEY (raid_id, target_id)
      ) STRICT;
      CREATE TABLE IF NOT EXISTS event_local_world_command (
        command_id TEXT PRIMARY KEY, raid_id TEXT NOT NULL, target_id TEXT NOT NULL,
        request_json TEXT NOT NULL, world_revision INTEGER NOT NULL,
        accepted_elapsed_ms INTEGER NOT NULL, accepted_lease_epoch INTEGER NOT NULL,
        status TEXT NOT NULL CHECK(status IN ('PENDING', 'PROJECTED')),
        receipt_id TEXT UNIQUE, receipt_json TEXT,
        CHECK ((status = 'PENDING' AND receipt_id IS NULL AND receipt_json IS NULL) OR
          (status = 'PROJECTED' AND receipt_id IS NOT NULL AND receipt_json IS NOT NULL))
      ) STRICT`);
    return db;
  } catch (error) {
    db.close();
    throw error;
  }
}
function transaction(db, fn) {
  db.exec('BEGIN IMMEDIATE');
  try {
    const result = fn();
    db.exec('COMMIT');
    return result;
  } catch (error) {
    db.exec('ROLLBACK');
    throw error;
  }
}

// Privileged local launcher operation, never expose to a player or network request.
export function issueEventLocalLease(filename) {
  const db = open(filename);
  try {
    return transaction(db, () => {
      const previous = db.prepare('SELECT epoch FROM event_local_lease WHERE singleton = 1').get();
      const epoch = (previous?.epoch ?? 0) + 1;
      assert(integer(epoch, 1), 'Lease epoch exhausted');
      assert(!db.prepare(`SELECT 1 FROM event_local_raid_clock
        WHERE status != 'STOPPED' AND revision >= ?`).get(MAX_REVISION), 'Clock revision exhausted');
      const credential = randomBytes(32).toString('hex');
      const credentialHash = hash(credential);
      db.prepare(`INSERT INTO event_local_lease VALUES (1, ?, ?, 1)
        ON CONFLICT(singleton) DO UPDATE SET epoch = excluded.epoch,
          credential_hash = excluded.credential_hash, active = 1`).run(epoch, credentialHash);
      db.prepare('INSERT INTO event_local_credential_history VALUES (?, ?)').run(credentialHash, epoch);
      db.prepare(`UPDATE event_local_raid_clock SET status = 'RECOVERY_REQUIRED',
        owner_id = NULL, revision = revision + 1 WHERE status != 'STOPPED'`).run();
      return { epoch, credential };
    });
  } finally { db.close(); }
}

export function revokeEventLocalLease(filename, session) {
  assert(session && integer(session.epoch, 1) &&
    typeof session.credential === 'string' && DIGEST.test(session.credential), 'Invalid local lease');
  const db = open(filename);
  try {
    return transaction(db, () => {
      const current = db.prepare('SELECT * FROM event_local_lease WHERE singleton = 1').get();
      if (!current || current.active !== 1 || current.epoch !== session.epoch ||
        current.credential_hash !== hash(session.credential)) return false;
      assert(!db.prepare(`SELECT 1 FROM event_local_raid_clock
        WHERE status != 'STOPPED' AND revision >= ?`).get(MAX_REVISION), 'Clock revision exhausted');
      db.prepare('UPDATE event_local_lease SET active = 0 WHERE singleton = 1').run();
      db.prepare(`UPDATE event_local_raid_clock SET status = 'RECOVERY_REQUIRED',
        owner_id = NULL, revision = revision + 1 WHERE status != 'STOPPED'`).run();
      return true;
    });
  } finally { db.close(); }
}

/**
 * Trusted in-process local authority. Gate functions must be server-owned, synchronous,
 * and independently verify their dependencies. No gates default to approval.
 */
export class LocalRaidEventAuthority {
  #db; #epoch; #credentialHash; #owner = randomUUID(); #anchors = new Map(); #gates; #now;

  constructor(filename, session, gates = {}) {
    assert(session && integer(session.epoch, 1) &&
      typeof session.credential === 'string' && DIGEST.test(session.credential), 'Invalid local lease');
    assert(gates && typeof gates === 'object' &&
      (gates.monotonicNow === undefined || typeof gates.monotonicNow === 'function'), 'Invalid monotonic clock');
    this.#db = open(filename);
    this.#epoch = session.epoch;
    this.#credentialHash = hash(session.credential);
    this.#gates = gates;
    this.#now = gates.monotonicNow ?? (() => process.hrtime.bigint());
  }

  close() { this.#db.close(); }

  #lease() {
    const row = this.#db.prepare('SELECT epoch, credential_hash, active FROM event_local_lease WHERE singleton = 1').get();
    assert(row && row.active === 1 && row.epoch === this.#epoch && row.credential_hash === this.#credentialHash,
      'Event lease fenced');
  }

  #raid(raid) {
    assert(raidId(raid), 'Invalid raid ID');
    const row = this.#db.prepare('SELECT * FROM event_local_raid_clock WHERE raid_id = ?').get(raid);
    assert(row && id(row.map_id) && id(row.admission_id) && digest(row.catalog_hash) &&
      integer(row.elapsed_ms, 0, MAX_TIME) && integer(row.revision, 0), 'Unknown or corrupt raid clock');
    return row;
  }

  #time() {
    const now = this.#now();
    assert(typeof now === 'bigint' && now >= 0n, 'Invalid monotonic clock');
    return now;
  }

  #sample(row) {
    assert(row.status === 'RUNNING' && row.owner_id === this.#owner, 'Clock not owned or not running');
    const anchor = this.#anchors.get(row.raid_id);
    const now = this.#time();
    assert(anchor && now >= anchor.at, 'Clock recovery required');
    const delta = (now - anchor.at) / 1000000n;
    assert(delta <= BigInt(MAX_TIME), 'Clock limit exceeded');
    const elapsed = anchor.elapsed + Number(delta);
    assert(integer(elapsed, row.elapsed_ms, MAX_TIME), 'Clock regressed or limit exceeded');
    return elapsed;
  }

  #view(row) {
    return { raid_id: row.raid_id, map_id: row.map_id, admission_id: row.admission_id,
      catalog_hash: row.catalog_hash, elapsed_ms: row.elapsed_ms, revision: row.revision, status: row.status };
  }

  createRaid(binding) {
    assert(keys(binding, ['raid_id', 'map_id', 'admission_id', 'catalog_hash']) &&
      raidId(binding.raid_id) && id(binding.map_id) && id(binding.admission_id) &&
      digest(binding.catalog_hash), 'Invalid raid binding');
    return transaction(this.#db, () => {
      this.#lease();
      const prior = this.#db.prepare('SELECT * FROM event_local_raid_clock WHERE raid_id = ?').get(binding.raid_id);
      if (prior) {
        assert(prior.map_id === binding.map_id && prior.admission_id === binding.admission_id &&
          prior.catalog_hash === binding.catalog_hash, 'Raid binding conflict');
        return this.#view(this.#raid(binding.raid_id));
      }
      gate(this.#gates.admission, structuredClone(binding), this.#epoch);
      this.#db.prepare(`INSERT INTO event_local_raid_clock
        VALUES (?, ?, ?, ?, 0, 0, 'PAUSED', NULL)`)
        .run(binding.raid_id, binding.map_id, binding.admission_id, binding.catalog_hash);
      return this.#view(this.#raid(binding.raid_id));
    });
  }

  clock(raid) {
    return transaction(this.#db, () => { this.#lease(); return this.#view(this.#raid(raid)); });
  }

  recoverClock(raid, expectedRevision) {
    return transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(raid);
      assert(integer(expectedRevision, 0) && row.revision === expectedRevision &&
        row.revision < MAX_REVISION && row.status === 'RECOVERY_REQUIRED', 'Clock recovery conflict');
      assert(!this.#db.prepare(`SELECT 1 FROM event_local_world_command
        WHERE raid_id = ? AND status = 'PENDING'`).get(raid), 'World projection unresolved');
      const targets = this.#db.prepare(`SELECT target_id FROM event_local_world_target
        WHERE raid_id = ? ORDER BY target_id`).all(raid).map((target) => this.#target(raid, target.target_id));
      gate(this.#gates.recovery, { clock: this.#view(row), targets }, this.#epoch);
      this.#db.prepare(`UPDATE event_local_raid_clock SET status = 'PAUSED', revision = revision + 1
        WHERE raid_id = ?`).run(raid);
      return this.#view(this.#raid(raid));
    });
  }

  startClock(raid, expectedRevision) {
    const now = this.#time();
    const result = transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(raid);
      assert(integer(expectedRevision, 0) && row.revision === expectedRevision &&
        row.revision < MAX_REVISION && row.status === 'PAUSED', 'Clock start conflict');
      assert(!this.#db.prepare(`SELECT 1 FROM event_local_world_command
        WHERE raid_id = ? AND status = 'PENDING'`).get(raid), 'World projection unresolved');
      gate(this.#gates.raidActive, this.#view(row), this.#epoch);
      this.#db.prepare(`UPDATE event_local_raid_clock SET status = 'RUNNING', owner_id = ?,
        revision = revision + 1 WHERE raid_id = ?`).run(this.#owner, raid);
      return this.#view(this.#raid(raid));
    });
    this.#anchors.set(raid, { at: now, elapsed: result.elapsed_ms });
    return result;
  }

  checkpointClock(raid, expectedRevision, pause = false) {
    assert(typeof pause === 'boolean', 'Invalid pause flag');
    const result = transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(raid);
      assert(integer(expectedRevision, 0) && row.revision === expectedRevision, 'Clock revision conflict');
      assert(pause || !this.#db.prepare(`SELECT 1 FROM event_local_world_command
        WHERE raid_id = ? AND status = 'PENDING'`).get(raid), 'World projection unresolved');
      gate(pause ? this.#gates.raidCanPause : this.#gates.raidActive, this.#view(row), this.#epoch);
      const elapsed = this.#sample(row);
      if (elapsed !== row.elapsed_ms || pause) {
        assert(row.revision < MAX_REVISION, 'Clock revision exhausted');
        this.#db.prepare(`UPDATE event_local_raid_clock SET elapsed_ms = ?, revision = revision + 1,
          status = ?, owner_id = ? WHERE raid_id = ?`)
          .run(elapsed, pause ? 'PAUSED' : 'RUNNING', pause ? null : this.#owner, raid);
      }
      return this.#view(this.#raid(raid));
    });
    if (pause) this.#anchors.delete(raid);
    return result;
  }

  stopClock(raid, expectedRevision) {
    return transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(raid);
      assert(integer(expectedRevision, 0) && row.revision === expectedRevision &&
        row.revision < MAX_REVISION && row.status === 'PAUSED', 'Clock stop conflict');
      assert(!this.#db.prepare(`SELECT 1 FROM event_local_world_command
        WHERE raid_id = ? AND status = 'PENDING'`).get(raid), 'World projection unresolved');
      assert(!this.#db.prepare(`SELECT 1 FROM event_local_world_target
        WHERE raid_id = ? AND locked = 1`).get(raid), 'World overlay still active');
      gate(this.#gates.raidStopped, this.#view(row), this.#epoch);
      this.#db.prepare(`UPDATE event_local_raid_clock SET status = 'STOPPED', revision = revision + 1
        WHERE raid_id = ?`).run(raid);
      return this.#view(this.#raid(raid));
    });
  }

  registerTarget(raid, targetId) {
    assert(id(targetId), 'Invalid target ID');
    return transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(raid);
      assert(row.status === 'PAUSED', 'Target registration requires a paused raid');
      const binding = { ...this.#view(row), target_id: targetId, target_kind: 'door_lock_overlay' };
      gate(this.#gates.worldBinding, binding, this.#epoch);
      this.#db.prepare(`INSERT INTO event_local_world_target VALUES (?, ?, 'door_lock_overlay', 0, 0)
        ON CONFLICT(raid_id, target_id) DO NOTHING`).run(raid, targetId);
      return this.#target(raid, targetId);
    });
  }

  #target(raid, targetId) {
    const target = this.#db.prepare(`SELECT * FROM event_local_world_target
      WHERE raid_id = ? AND target_id = ?`).get(raid, targetId);
    assert(target && target.target_kind === 'door_lock_overlay' && integer(target.revision, 0) &&
      (target.locked === 0 || target.locked === 1), 'Unknown or corrupt world target');
    return { raid_id: raid, target_id: targetId, target_kind: target.target_kind,
      locked: target.locked === 1, revision: target.revision };
  }

  worldState(raid, targetId) {
    assert(id(targetId), 'Invalid target ID');
    return transaction(this.#db, () => {
      this.#lease(); this.#raid(raid);
      return this.#target(raid, targetId);
    });
  }

  submitEffect(request) {
    const fields = ['command_id', 'raid_id', 'target_id', 'event_id', 'locked',
      'expected_world_revision', 'not_before_ms', 'expires_ms'];
    assert(keys(request, fields) && raidId(request.command_id) && raidId(request.raid_id) &&
      id(request.target_id) && id(request.event_id) && typeof request.locked === 'boolean' &&
      integer(request.expected_world_revision, 0) && integer(request.not_before_ms, 0, MAX_TIME) &&
      integer(request.expires_ms, request.not_before_ms + 1, MAX_TIME), 'Invalid event effect');
    const input = Object.fromEntries(fields.map((field) => [field, request[field]]));
    const serialized = JSON.stringify(input);
    return transaction(this.#db, () => {
      this.#lease();
      const row = this.#raid(input.raid_id);
      const prior = this.#db.prepare('SELECT * FROM event_local_world_command WHERE command_id = ?')
        .get(input.command_id);
      if (prior) {
        assert(prior.request_json === serialized, 'Event command ID conflict');
        return this.#command(prior);
      }
      const target = this.#target(input.raid_id, input.target_id);
      assert(target.revision === input.expected_world_revision && target.revision < MAX_REVISION,
        'World revision conflict');
      assert(!this.#db.prepare(`SELECT 1 FROM event_local_world_command
        WHERE raid_id = ? AND status = 'PENDING'`).get(input.raid_id), 'World projection unresolved');
      const elapsed = this.#sample(row);
      assert(elapsed >= input.not_before_ms && elapsed < input.expires_ms, 'Event effect outside authorized window');
      gate(this.#gates.raidActive, this.#view(row), this.#epoch);
      gate(this.#gates.effect, structuredClone(input), this.#view(row), elapsed, this.#epoch);
      assert(row.revision < MAX_REVISION, 'Clock revision exhausted');
      if (elapsed !== row.elapsed_ms) this.#db.prepare(`UPDATE event_local_raid_clock
        SET elapsed_ms = ?, revision = revision + 1 WHERE raid_id = ?`).run(elapsed, input.raid_id);
      this.#db.prepare(`UPDATE event_local_world_target SET locked = ?, revision = revision + 1
        WHERE raid_id = ? AND target_id = ?`).run(input.locked ? 1 : 0, input.raid_id, input.target_id);
      this.#db.prepare(`INSERT INTO event_local_world_command VALUES (?, ?, ?, ?, ?, ?, ?, 'PENDING', NULL, NULL)`)
        .run(input.command_id, input.raid_id, input.target_id, serialized, target.revision + 1, elapsed, this.#epoch);
      return this.#command(this.#db.prepare('SELECT * FROM event_local_world_command WHERE command_id = ?')
        .get(input.command_id));
    });
  }

  #command(row) {
    return { request: JSON.parse(row.request_json), world_revision: row.world_revision,
      accepted_elapsed_ms: row.accepted_elapsed_ms, accepted_lease_epoch: row.accepted_lease_epoch, status: row.status,
      receipt: row.receipt_json === null ? null : JSON.parse(row.receipt_json) };
  }

  command(raid, commandId) {
    assert(raidId(commandId), 'Invalid command ID');
    return transaction(this.#db, () => {
      this.#lease(); this.#raid(raid);
      const row = this.#db.prepare(`SELECT * FROM event_local_world_command
        WHERE raid_id = ? AND command_id = ?`).get(raid, commandId);
      assert(row, 'Unknown event command');
      return this.#command(row);
    });
  }

  confirmProjection(raid, commandId) {
    assert(raidId(commandId), 'Invalid command ID');
    return transaction(this.#db, () => {
      this.#lease();
      const clock = this.#raid(raid);
      const row = this.#db.prepare(`SELECT * FROM event_local_world_command
        WHERE raid_id = ? AND command_id = ?`).get(raid, commandId);
      assert(row, 'Unknown event command');
      if (row.status === 'PROJECTED') return this.#command(row);
      const command = this.#command(row);
      const target = this.#target(raid, row.target_id);
      assert(target.revision === row.world_revision && target.locked === command.request.locked,
        'World projection state conflict');
      assert(typeof this.#gates.projection === 'function', 'Projection verifier unavailable');
      const observedElapsed = clock.status === 'RUNNING' ? this.#sample(clock) : clock.elapsed_ms;
      const proof = this.#gates.projection(structuredClone(command), this.#view(clock), this.#epoch, observedElapsed);
      const fields = ['raid_id', 'map_id', 'admission_id', 'catalog_hash', 'command_id',
        'target_id', 'world_revision', 'locked', 'request_digest', 'accepted_elapsed_ms', 'applied_elapsed_ms',
        'accepted_lease_epoch', 'projection_lease_epoch', 'receipt_id', 'projection_digest'];
      assert(keys(proof, fields) && proof.raid_id === raid && proof.command_id === commandId &&
        proof.map_id === clock.map_id && proof.admission_id === clock.admission_id &&
        proof.catalog_hash === clock.catalog_hash &&
        proof.target_id === target.target_id && proof.world_revision === target.revision &&
        proof.locked === target.locked && proof.request_digest === hash(row.request_json) &&
        proof.accepted_elapsed_ms === row.accepted_elapsed_ms &&
        integer(proof.applied_elapsed_ms, row.accepted_elapsed_ms, observedElapsed) &&
        proof.applied_elapsed_ms >= command.request.not_before_ms &&
        proof.applied_elapsed_ms < command.request.expires_ms &&
        proof.accepted_lease_epoch === row.accepted_lease_epoch &&
        integer(proof.projection_lease_epoch, row.accepted_lease_epoch, this.#epoch) &&
        this.#db.prepare('SELECT 1 FROM event_local_credential_history WHERE epoch = ?')
          .get(proof.projection_lease_epoch) &&
        id(proof.receipt_id) && digest(proof.projection_digest),
      'World projection receipt unverified');
      if (observedElapsed !== clock.elapsed_ms) {
        assert(clock.revision < MAX_REVISION, 'Clock revision exhausted');
        this.#db.prepare(`UPDATE event_local_raid_clock SET elapsed_ms = ?, revision = revision + 1
          WHERE raid_id = ?`).run(observedElapsed, raid);
      }
      const receipt = { schema_version: 1, kind: 'WORLD_PROJECTION_CONFIRMED',
        ...Object.fromEntries(fields.map((field) => [field, proof[field]])) };
      this.#db.prepare(`UPDATE event_local_world_command SET status = 'PROJECTED',
        receipt_id = ?, receipt_json = ? WHERE command_id = ?`)
        .run(proof.receipt_id, JSON.stringify(receipt), commandId);
      return this.#command(this.#db.prepare('SELECT * FROM event_local_world_command WHERE command_id = ?')
        .get(commandId));
    });
  }
}

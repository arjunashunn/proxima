import { createHash, timingSafeEqual } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { isAbsolute } from 'node:path';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const GUID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const HASH = /^[0-9a-f]{64}$/;
const record = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const exact = (value, keys) => record(value) && Object.keys(value).length === keys.length
  && keys.every((key) => Object.hasOwn(value, key));
const canonical = (value) => Array.isArray(value) ? `[${value.map(canonical).join(',')}]`
  : record(value) ? `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`
    : JSON.stringify(value);
const digest = (value) => createHash('sha256').update(canonical(value)).digest('hex');
const validId = (value) => typeof value === 'string' && ID.test(value);
const validGuid = (value) => typeof value === 'string' && GUID.test(value);
const positive = (value) => Number.isSafeInteger(value) && value > 0;

const SCHEMA = `
  CREATE TABLE local_combat_schema (
    singleton INTEGER PRIMARY KEY CHECK(singleton = 1), version INTEGER NOT NULL CHECK(version = 1)
  ) STRICT;
  INSERT INTO local_combat_schema(singleton, version) VALUES (1, 1);
  CREATE TABLE local_combat_targets (
    raid_instance_id TEXT NOT NULL, target_id TEXT NOT NULL, entity_kind TEXT NOT NULL,
    baseline_json TEXT NOT NULL CHECK(json_valid(baseline_json)),
    health INTEGER NOT NULL CHECK(health >= 0),
    revision INTEGER NOT NULL CHECK(revision > 0),
    PRIMARY KEY (raid_instance_id, target_id)
  ) STRICT;
  CREATE TABLE local_combat_effects (
    operation_id TEXT PRIMARY KEY REFERENCES local_ammo_operations(operation_id),
    effect_id TEXT NOT NULL UNIQUE, evidence_id TEXT NOT NULL UNIQUE,
    binding_json TEXT NOT NULL CHECK(json_valid(binding_json)),
    evidence_json TEXT NOT NULL CHECK(json_valid(evidence_json)),
    result_json TEXT NOT NULL CHECK(json_valid(result_json))
  ) STRICT;
  CREATE TABLE local_combat_deaths (
    operation_id TEXT PRIMARY KEY REFERENCES local_combat_effects(operation_id),
    raid_instance_id TEXT NOT NULL, target_id TEXT NOT NULL,
    death_json TEXT NOT NULL CHECK(json_valid(death_json)),
    UNIQUE (raid_instance_id, target_id)
  ) STRICT;
`;

const PROJECTION_SCHEMA = `
  CREATE TABLE local_combat_projection_schema (
    singleton INTEGER PRIMARY KEY CHECK(singleton = 1), version INTEGER NOT NULL CHECK(version = 1)
  ) STRICT;
  INSERT INTO local_combat_projection_schema(singleton, version) VALUES (1, 1);
  CREATE TABLE local_combat_projection_receipts (
    operation_id TEXT NOT NULL REFERENCES local_combat_effects(operation_id),
    lease_epoch INTEGER NOT NULL CHECK(lease_epoch > 0),
    projection_id TEXT NOT NULL,
    recovery_digest TEXT NOT NULL CHECK(length(recovery_digest) = 64),
    receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json)),
    PRIMARY KEY(operation_id, lease_epoch)
  ) STRICT;
`;

export class LocalCombatLedger {
  #db;
  #session;
  #source;
  #projectionSource;

  constructor(filename, { session, evidenceSource, projectionSource = null } = {}) {
    if (typeof filename !== 'string' || !isAbsolute(filename)
      || !positive(session?.epoch) || typeof session?.credential !== 'string' || session.credential.length < 32
      || typeof evidenceSource?.resolveTargetBaseline !== 'function'
      || typeof evidenceSource?.getValidatedShot !== 'function') {
      throw new TypeError('persistent database, lease and trusted evidence source are required');
    }
    if (projectionSource !== null && typeof projectionSource.verifyDurableProjection !== 'function') {
      throw new TypeError('trusted projection source is invalid');
    }
    this.#source = evidenceSource;
    this.#projectionSource = projectionSource;
    this.#session = { epoch: session.epoch, hash: createHash('sha256').update(session.credential).digest('hex') };
    this.#db = new DatabaseSync(filename);
    try {
      this.#db.exec('PRAGMA foreign_keys = ON; PRAGMA busy_timeout = 1000; PRAGMA synchronous = FULL');
      if (this.#db.prepare('PRAGMA application_id').get().application_id !== 1346916689) {
        throw new Error('unrecognized player database');
      }
      this.#transaction(() => {
        const tables = this.#db.prepare(`SELECT name FROM sqlite_master WHERE type = 'table'
          AND name IN ('local_combat_schema', 'local_combat_targets', 'local_combat_effects', 'local_combat_deaths')`).all();
        if (tables.length === 0) this.#db.exec(SCHEMA);
        else if (tables.length !== 4
          || this.#db.prepare('SELECT version FROM local_combat_schema WHERE singleton = 1').get()?.version !== 1) {
          throw new Error('incomplete or unsupported combat ledger schema');
        }
        const projectionTables = this.#db.prepare(`SELECT name FROM sqlite_master WHERE type = 'table'
          AND name IN ('local_combat_projection_schema', 'local_combat_projection_receipts')`).all();
        if (projectionTables.length === 0) this.#db.exec(PROJECTION_SCHEMA);
        else if (projectionTables.length !== 2
          || this.#db.prepare('SELECT version FROM local_combat_projection_schema WHERE singleton = 1').get()?.version !== 1) {
          throw new Error('incomplete or unsupported combat projection schema');
        }
      });
    } catch (error) {
      this.#db.close();
      throw error;
    }
  }

  close() {
    this.#db.close();
  }

  isOwnerSession(credential) {
    if (typeof credential !== 'string') return false;
    const candidate = createHash('sha256').update(credential).digest();
    const expected = Buffer.from(this.#session.hash, 'hex');
    return this.#transaction(() => timingSafeEqual(candidate, expected));
  }

  #assertLease() {
    const lease = this.#db.prepare('SELECT epoch, credential_hash, active FROM local_session_lease WHERE singleton = 1').get();
    if (!lease || lease.active !== 1 || lease.epoch !== this.#session.epoch || lease.credential_hash !== this.#session.hash) {
      const error = new Error('local combat owner is fenced');
      error.code = 'LOCAL_LEASE_FENCED';
      throw error;
    }
  }

  #transaction(callback) {
    this.#db.exec('BEGIN IMMEDIATE');
    try {
      this.#assertLease();
      const result = callback();
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try { this.#db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  async registerTarget({ raidInstanceId, targetId }) {
    if (!validGuid(raidInstanceId) || !validGuid(targetId)) throw new TypeError('invalid combat target identity');
    this.#transaction(() => {});
    const baseline = await this.#source.resolveTargetBaseline({ raid_instance_id: raidInstanceId, target_id: targetId,
      recovery_lease_epoch: this.#session.epoch });
    const keys = ['schema_version', 'raid_instance_id', 'target_id', 'entity_kind',
      'initial_health', 'max_health', 'baseline_id', 'baseline_digest'];
    if (!exact(baseline, keys) || baseline.schema_version !== 1 || baseline.raid_instance_id !== raidInstanceId
      || baseline.target_id !== targetId || !['PLAYER', 'GUARD', 'CIVILIAN'].includes(baseline.entity_kind)
      || !positive(baseline.initial_health) || !positive(baseline.max_health)
      || baseline.initial_health > baseline.max_health || !validId(baseline.baseline_id)
      || !HASH.test(baseline.baseline_digest ?? '')) return { ok: false, code: 'TARGET_BASELINE_UNVERIFIED' };
    const stable = structuredClone(baseline);
    return this.#transaction(() => {
      const existing = this.#db.prepare(`SELECT baseline_json FROM local_combat_targets
        WHERE raid_instance_id = ? AND target_id = ?`).get(raidInstanceId, targetId);
      if (existing) return canonical(JSON.parse(existing.baseline_json)) === canonical(stable)
        ? { ok: true, replayed: true } : { ok: false, code: 'TARGET_BASELINE_CONFLICT' };
      if (!this.#db.prepare(`SELECT 1 FROM local_admissions
        WHERE raid_instance_id = ? AND state = 'ADMITTED' LIMIT 1`).get(raidInstanceId)) {
        return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      }
      this.#db.prepare(`INSERT INTO local_combat_targets
        (raid_instance_id, target_id, entity_kind, baseline_json, health, revision) VALUES (?, ?, ?, ?, ?, 1)`)
        .run(raidInstanceId, targetId, stable.entity_kind, JSON.stringify(stable), stable.initial_health);
      return { ok: true, replayed: false };
    });
  }

  #operation({ raidId, raidInstanceId, participantId, operationId }) {
    const row = this.#db.prepare(`SELECT o.*, a.character_id, a.state AS admission_state,
      EXISTS (SELECT 1 FROM local_shot_effect_completions c WHERE c.operation_id = o.operation_id) AS completed
      FROM local_ammo_operations o JOIN local_admissions a
        ON a.raid_id = o.raid_id AND a.raid_instance_id = o.raid_instance_id
        AND a.participant_id = o.participant_id AND a.account_id = o.account_id
      WHERE o.raid_id = ? AND o.raid_instance_id = ? AND o.participant_id = ? AND o.operation_id = ?`)
      .get(raidId, raidInstanceId, participantId, operationId);
    if (!row || row.status !== 'COMMITTED' || row.effect_status !== 'PENDING') return null;
    const operation = JSON.parse(row.request_json);
    if (operation.kind !== 'FIRE' || operation.operation_id !== row.operation_id
      || operation.raid_instance_id !== row.raid_instance_id || operation.participant_id !== row.participant_id
      || operation.weapon_instance_id !== row.weapon_instance_id || operation.effect?.effect_id !== row.effect_id
      || !record(operation.effect.payload)
      || row.payload_digest !== digest({ raid_id: row.raid_id, account_id: row.account_id,
        character_id: row.character_id, request: operation })) return null;
    return { operation, state: row.admission_state, completed: row.completed === 1, binding: {
      raid_id: row.raid_id, raid_instance_id: row.raid_instance_id, participant_id: row.participant_id,
      account_id: row.account_id, character_id: row.character_id, operation_id: row.operation_id,
      effect_id: row.effect_id, weapon_instance_id: row.weapon_instance_id, payload_digest: row.payload_digest,
      effect_payload_digest: digest(operation.effect.payload), operation_lease_epoch: operation.lease_epoch,
    } };
  }

  async applyShot(identity) {
    if (!exact(identity, ['raidId', 'raidInstanceId', 'participantId', 'operationId'])
      || !validId(identity.raidId) || !validGuid(identity.raidInstanceId)
      || !validId(identity.participantId) || !validGuid(identity.operationId)) throw new TypeError('invalid shot identity');
    identity = structuredClone(identity);
    const inspect = () => {
      const shot = this.#operation(identity);
      if (!shot) return { error: 'SHOT_NOT_COMMITTED' };
      const prior = this.#db.prepare('SELECT result_json FROM local_combat_effects WHERE operation_id = ?')
        .get(identity.operationId);
      if (prior) return { result: JSON.parse(prior.result_json) };
      if (shot.completed) return { error: 'SHOT_ALREADY_COMPLETED' };
      if (shot.state !== 'ADMITTED') return { error: 'ADMISSION_ALREADY_FINALIZED' };
      return shot;
    };
    const first = this.#transaction(inspect);
    if (first.error) return { ok: false, code: first.error };
    if (first.result) return { ...first.result, replayed: true };
    const evidence = await this.#source.getValidatedShot({
      binding: structuredClone(first.binding), operation: structuredClone(first.operation),
      recovery_lease_epoch: this.#session.epoch,
    });
    const keys = ['schema_version', 'binding', 'outcome', 'target_id', 'damage', 'evidence_id', 'evidence_digest'];
    if (!exact(evidence, keys) || evidence.schema_version !== 1 || !record(evidence.binding)
      || canonical(evidence.binding) !== canonical(first.binding) || !validId(evidence.evidence_id)
      || !HASH.test(evidence.evidence_digest ?? '')
      || !((evidence.outcome === 'MISS' && evidence.target_id === null && evidence.damage === 0)
        || (evidence.outcome === 'HIT' && validGuid(evidence.target_id) && positive(evidence.damage)))) {
      return { ok: false, code: 'SHOT_EVIDENCE_UNVERIFIED' };
    }
    const stable = structuredClone(evidence);
    return this.#transaction(() => {
      const current = inspect();
      if (current.error) return { ok: false, code: current.error };
      if (current.result) return { ...current.result, replayed: true };
      if (canonical(current.binding) !== canonical(first.binding)) return { ok: false, code: 'SHOT_IDENTITY_CONFLICT' };
      if (this.#db.prepare('SELECT 1 FROM local_combat_effects WHERE effect_id = ? OR evidence_id = ?')
        .get(current.binding.effect_id, stable.evidence_id)) return { ok: false, code: 'SHOT_IDENTITY_CONFLICT' };
      let target = null;
      if (stable.outcome === 'HIT') {
        target = this.#db.prepare(`SELECT * FROM local_combat_targets WHERE raid_instance_id = ? AND target_id = ?`)
          .get(identity.raidInstanceId, stable.target_id);
        if (!target) return { ok: false, code: 'TARGET_BASELINE_UNAVAILABLE' };
        if (target.health === 0) return { ok: false, code: 'TARGET_ALREADY_DEAD' };
        if (!Number.isSafeInteger(target.revision + 1)) return { ok: false, code: 'HEALTH_REVISION_EXHAUSTED' };
      }
      const resultingHealth = target ? Math.max(0, target.health - stable.damage) : null;
      const result = {
        ok: true, operation_id: identity.operationId, effect_id: current.binding.effect_id,
        outcome: stable.outcome, target_id: stable.target_id, damage: stable.damage,
        previous_health: target?.health ?? null, resulting_health: resultingHealth,
        health_revision: target ? target.revision + 1 : null, death: !!target && resultingHealth === 0,
        death_event_id: target && resultingHealth === 0 ? current.binding.effect_id : null,
        replayed: false,
      };
      if (target) {
        this.#db.prepare(`UPDATE local_combat_targets SET health = ?, revision = revision + 1
          WHERE raid_instance_id = ? AND target_id = ?`).run(resultingHealth, identity.raidInstanceId, stable.target_id);
      }
      this.#db.prepare(`INSERT INTO local_combat_effects
        (operation_id, effect_id, evidence_id, binding_json, evidence_json, result_json) VALUES (?, ?, ?, ?, ?, ?)`)
        .run(identity.operationId, current.binding.effect_id, stable.evidence_id,
          JSON.stringify(current.binding), JSON.stringify(stable), JSON.stringify(result));
      if (result.death) {
        this.#db.prepare(`INSERT INTO local_combat_deaths (operation_id, raid_instance_id, target_id, death_json)
          VALUES (?, ?, ?, ?)`).run(identity.operationId, identity.raidInstanceId, stable.target_id,
          JSON.stringify({ ...result, entity_kind: target.entity_kind }));
      }
      return result;
    });
  }

  getTarget({ raidInstanceId, targetId }) {
    if (!validGuid(raidInstanceId) || !validGuid(targetId)) throw new TypeError('invalid combat target identity');
    return this.#transaction(() => {
      const row = this.#db.prepare(`SELECT entity_kind, baseline_json, health, revision FROM local_combat_targets
        WHERE raid_instance_id = ? AND target_id = ?`).get(raidInstanceId, targetId);
      return row ? { ok: true, target: { raid_instance_id: raidInstanceId, target_id: targetId,
        entity_kind: row.entity_kind, baseline: JSON.parse(row.baseline_json), health: row.health, revision: row.revision } }
        : { ok: false, code: 'TARGET_BASELINE_UNAVAILABLE' };
    });
  }

  getShot({ operationId }) {
    if (!validGuid(operationId)) throw new TypeError('invalid shot identity');
    return this.#transaction(() => {
      const row = this.#db.prepare(`SELECT binding_json, evidence_json, result_json,
        (SELECT death_json FROM local_combat_deaths d WHERE d.operation_id = e.operation_id) AS death_json
        FROM local_combat_effects e WHERE operation_id = ?`).get(operationId);
      return row ? { ok: true, binding: JSON.parse(row.binding_json), evidence: JSON.parse(row.evidence_json),
        result: JSON.parse(row.result_json), death: row.death_json ? JSON.parse(row.death_json) : null }
        : { ok: false, code: 'SHOT_NOT_FOUND' };
    });
  }

  #readRecovery(operationId) {
    const row = this.#db.prepare(`SELECT binding_json, evidence_json, result_json,
      (SELECT death_json FROM local_combat_deaths d WHERE d.operation_id = e.operation_id) AS death_json
      FROM local_combat_effects e WHERE operation_id = ?`).get(operationId);
    if (!row) return null;
    const binding = JSON.parse(row.binding_json);
    const evidence = JSON.parse(row.evidence_json);
    const result = JSON.parse(row.result_json);
    const death = row.death_json ? JSON.parse(row.death_json) : null;
    const shot = this.#operation({
      raidId: binding.raid_id, raidInstanceId: binding.raid_instance_id,
      participantId: binding.participant_id, operationId,
    });
    if (!shot || canonical(shot.binding) !== canonical(binding)
      || result.operation_id !== operationId || result.effect_id !== binding.effect_id
      || canonical(evidence.binding) !== canonical(binding) || result.outcome !== evidence.outcome
      || result.target_id !== evidence.target_id || result.damage !== evidence.damage
      || (result.death && (!death || death.death_event_id !== binding.effect_id))
      || (!result.death && death)) {
      throw new Error('combat recovery record is inconsistent');
    }
    let target = null;
    if (result.target_id !== null) {
      const current = this.#db.prepare(`SELECT * FROM local_combat_targets
        WHERE raid_instance_id = ? AND target_id = ?`).get(binding.raid_instance_id, result.target_id);
      if (!current) throw new Error('combat recovery target is missing');
      target = {
        raid_instance_id: binding.raid_instance_id, target_id: result.target_id,
        entity_kind: current.entity_kind, baseline: JSON.parse(current.baseline_json),
        health: current.health, revision: current.revision,
      };
    }
    return { binding, operation: shot.operation, evidence, result, death, target };
  }

  getRecoveryRecord({ operationId }) {
    if (!validGuid(operationId)) throw new TypeError('invalid shot identity');
    return this.#transaction(() => {
      const recovery = this.#readRecovery(operationId);
      return recovery ? { ok: true, lease_epoch: this.#session.epoch,
        recovery, recovery_canonical: canonical(recovery), recovery_digest: digest(recovery) }
        : { ok: false, code: 'SHOT_NOT_FOUND' };
    });
  }

  async verifyCommittedEffect({ binding, operation, recovery_lease_epoch: epoch }) {
    if (!record(binding) || !validGuid(binding.operation_id) || !record(operation)
      || !positive(epoch)) throw new TypeError('invalid combat verification identity');
    const initial = this.getRecoveryRecord({ operationId: binding.operation_id });
    if (!initial.ok || initial.lease_epoch !== epoch
      || canonical(initial.recovery.binding) !== canonical(binding)
      || canonical(initial.recovery.operation) !== canonical(operation)
      || !this.#projectionSource) return null;
    const { result, target } = initial.recovery;
    if (target && (target.health !== result.resulting_health || target.revision !== result.health_revision)) return null;
    const shotDigest = digest({
      binding: initial.recovery.binding, evidence: initial.recovery.evidence,
      result: initial.recovery.result, death: initial.recovery.death,
    });
    const projection = await this.#projectionSource.verifyDurableProjection({
      recovery: structuredClone(initial.recovery), recovery_digest: initial.recovery_digest,
      shot_digest: shotDigest, recovery_lease_epoch: epoch,
    });
    const keys = ['schema_version', 'status', 'operation_id', 'effect_id', 'raid_instance_id',
      'shot_digest', 'recovery_digest', 'lease_epoch', 'projection_id', 'projection_digest', 'high_water_revision'];
    if (!exact(projection, keys) || projection.schema_version !== 1 || projection.status !== 'COMMITTED'
      || projection.operation_id !== binding.operation_id || projection.effect_id !== binding.effect_id
      || projection.raid_instance_id !== binding.raid_instance_id || projection.shot_digest !== shotDigest
      || projection.recovery_digest !== initial.recovery_digest || projection.lease_epoch !== epoch
      || !validId(projection.projection_id) || !HASH.test(projection.projection_digest ?? '')
      || !positive(projection.high_water_revision)) return null;
    const stable = structuredClone(projection);
    return this.#transaction(() => {
      const current = this.#readRecovery(binding.operation_id);
      if (!current || digest(current) !== initial.recovery_digest) return null;
      const other = this.#db.prepare(`SELECT 1 FROM local_combat_projection_receipts
        WHERE projection_id = ? AND operation_id != ? LIMIT 1`).get(stable.projection_id, binding.operation_id);
      if (other) return null;
      const prior = this.#db.prepare(`SELECT recovery_digest, receipt_json FROM local_combat_projection_receipts
        WHERE operation_id = ? AND lease_epoch = ?`).get(binding.operation_id, epoch);
      if (prior) {
        if (prior.recovery_digest !== initial.recovery_digest
          || canonical(JSON.parse(prior.receipt_json)) !== canonical(stable)) return null;
      } else {
        this.#db.prepare(`INSERT INTO local_combat_projection_receipts
          (operation_id, lease_epoch, projection_id, recovery_digest, receipt_json) VALUES (?, ?, ?, ?, ?)`)
          .run(binding.operation_id, epoch, stable.projection_id, initial.recovery_digest, JSON.stringify(stable));
      }
      return { schema_version: 2, status: 'COMMITTED', binding: structuredClone(binding),
        commit_id: binding.effect_id, commit_digest: shotDigest,
        local_projection: { schema_version: 1, lease_epoch: epoch,
          projection_id: stable.projection_id, recovery_digest: initial.recovery_digest } };
    });
  }
}

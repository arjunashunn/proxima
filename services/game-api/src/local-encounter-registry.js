import { createHash, createHmac, timingSafeEqual } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { isAbsolute } from 'node:path';

const GUID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const HASH = /^[0-9a-f]{64}$/;
const KEY = /^[a-z0-9._:-]{1,128}$/;
const ID = /^[A-Za-z0-9._:-]{1,128}$/;
const object = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
const exact = (v, keys) => object(v) && Object.keys(v).length === keys.length
  && keys.every((key) => Object.hasOwn(v, key));
const canonical = (v) => Array.isArray(v) ? `[${v.map(canonical).join(',')}]`
  : object(v) ? `{${Object.keys(v).sort().map((k) => `${JSON.stringify(k)}:${canonical(v[k])}`).join(',')}}`
    : JSON.stringify(v);
const digest = (v) => createHash('sha256').update(canonical(v)).digest('hex');
const validGuid = (v) => typeof v === 'string' && GUID.test(v);
const revision = (v) => Number.isSafeInteger(v) && v >= 0;
const failure = (code) => ({ ok: false, code });
const compareText = (a, b) => a < b ? -1 : a > b ? 1 : 0;

function normalizeManifest(input, raidInstanceId, catalogDigest) {
  if (!exact(input, ['schema_version', 'raid_instance_id', 'catalog_digest', 'manifest_id', 'issuance_key', 'encounters'])
    || input.schema_version !== 1 || input.raid_instance_id !== raidInstanceId
    || input.catalog_digest !== catalogDigest || typeof input.manifest_id !== 'string'
    || !ID.test(input.manifest_id) || typeof input.issuance_key !== 'string' || !HASH.test(input.issuance_key)
    || !Array.isArray(input.encounters) || input.encounters.length > 4096) return null;
  const keys = new Set();
  const encounters = [];
  for (const encounter of input.encounters) {
    if (!exact(encounter, ['encounter_key', 'role', 'equipment'])
      || typeof encounter.encounter_key !== 'string' || !KEY.test(encounter.encounter_key)
      || keys.has(encounter.encounter_key) || !['GUARD', 'CIVILIAN'].includes(encounter.role)
      || !Array.isArray(encounter.equipment) || encounter.equipment.length > 64) return null;
    keys.add(encounter.encounter_key);
    let weapons = 0;
    const equipment = [];
    for (const item of encounter.equipment) {
      if (!exact(item, ['definition_id', 'quantity', 'weapon'])
        || typeof item.definition_id !== 'string' || !ID.test(item.definition_id)
        || !Number.isSafeInteger(item.quantity) || item.quantity < 1 || item.quantity > 2147483647
        || typeof item.weapon !== 'boolean' || (item.weapon && item.quantity !== 1)) return null;
      if (item.weapon) weapons++;
      equipment.push({ definition_id: item.definition_id, quantity: item.quantity, weapon: item.weapon });
    }
    if (encounter.role === 'GUARD' ? weapons !== 1 : equipment.length !== 0) return null;
    equipment.sort((a, b) => compareText(canonical(a), canonical(b)));
    encounters.push({ encounter_key: encounter.encounter_key, role: encounter.role, equipment });
  }
  encounters.sort((a, b) => compareText(a.encounter_key, b.encounter_key));
  return { schema_version: 1, raid_instance_id: raidInstanceId, catalog_digest: catalogDigest,
    manifest_id: input.manifest_id, issuance_key_digest: createHash('sha256')
      .update(Buffer.from(input.issuance_key, 'hex')).digest('hex'), encounters };
}

const SCHEMA = `
  CREATE TABLE IF NOT EXISTS local_encounter_registry_version (
    singleton INTEGER PRIMARY KEY CHECK(singleton = 1), version INTEGER NOT NULL
  ) STRICT;
  CREATE TABLE IF NOT EXISTS local_encounter_raids (
    raid_instance_id TEXT PRIMARY KEY, catalog_digest TEXT NOT NULL, manifest_digest TEXT NOT NULL,
    manifest_json TEXT NOT NULL CHECK(json_valid(manifest_json)),
    revision INTEGER NOT NULL CHECK(revision > 0)
  ) STRICT;
  CREATE TABLE IF NOT EXISTS local_encounter_identities (
    raid_instance_id TEXT NOT NULL REFERENCES local_encounter_raids(raid_instance_id),
    encounter_key TEXT NOT NULL, npc_entity_id TEXT NOT NULL UNIQUE,
    role TEXT NOT NULL CHECK(role IN ('GUARD','CIVILIAN')),
    weapon_instance_id TEXT, equipment_json TEXT NOT NULL CHECK(json_valid(equipment_json)),
    lifecycle TEXT NOT NULL CHECK(lifecycle IN ('ALIVE','DEATH_PENDING')),
    death_event_id TEXT UNIQUE,
    CHECK((lifecycle = 'ALIVE' AND death_event_id IS NULL)
      OR (lifecycle = 'DEATH_PENDING' AND death_event_id IS NOT NULL)),
    PRIMARY KEY (raid_instance_id, encounter_key)
  ) STRICT;
  CREATE TABLE IF NOT EXISTS local_encounter_issued_ids (
    id TEXT PRIMARY KEY, raid_instance_id TEXT NOT NULL REFERENCES local_encounter_raids(raid_instance_id)
  ) STRICT;
`;

// Local SQLite adapter only. The injected manifest source is an independent trusted authority.
export class LocalEncounterRegistry {
  #db;
  #session;
  #source;

  constructor(filename, { session, manifestSource } = {}) {
    if (typeof filename !== 'string' || !isAbsolute(filename)
      || !Number.isSafeInteger(session?.epoch) || session.epoch < 1
      || typeof session?.credential !== 'string' || session.credential.length < 32
      || typeof manifestSource?.resolveEncounterManifest !== 'function') {
      throw new TypeError('persistent player database, lease and trusted manifest source are required');
    }
    this.#source = manifestSource;
    this.#session = { epoch: session.epoch, hash: createHash('sha256').update(session.credential).digest('hex') };
    this.#db = new DatabaseSync(filename);
    try {
      this.#db.exec('PRAGMA foreign_keys = ON; PRAGMA busy_timeout = 1000; PRAGMA synchronous = FULL');
      if (this.#db.prepare('PRAGMA application_id').get().application_id !== 1346916689) {
        throw new Error('unrecognized player database');
      }
      this.#transaction(() => {
        this.#db.exec(SCHEMA);
        this.#db.prepare('INSERT OR IGNORE INTO local_encounter_registry_version VALUES (1, 1)').run();
        if (this.#db.prepare('SELECT version FROM local_encounter_registry_version WHERE singleton = 1').get()?.version !== 1)
          throw new Error('unsupported encounter registry version');
      });
    } catch (error) {
      this.#db.close();
      throw error;
    }
  }

  close() { this.#db.close(); }

  isOwnerSession({ epoch, credential }) {
    if (epoch !== this.#session.epoch || typeof credential !== 'string' || credential.length < 32) return false;
    const hash = createHash('sha256').update(credential).digest();
    if (!timingSafeEqual(hash, Buffer.from(this.#session.hash, 'hex'))) return false;
    return this.#transaction(() => true);
  }

  #transaction(callback) {
    this.#db.exec('BEGIN IMMEDIATE');
    try {
      const lease = this.#db.prepare('SELECT epoch, credential_hash, active FROM local_session_lease WHERE singleton = 1').get();
      if (!lease || lease.active !== 1 || lease.epoch !== this.#session.epoch
        || lease.credential_hash !== this.#session.hash) {
        const error = new Error('local encounter owner is fenced');
        error.code = 'LOCAL_LEASE_FENCED';
        throw error;
      }
      const result = callback();
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try { this.#db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  #issueId(raidInstanceId, issuanceKey, domain, encounterKey, index) {
    const id = createHmac('sha256', Buffer.from(issuanceKey, 'hex'))
      .update(canonical(['proxima.encounter.identity.v1', raidInstanceId, domain, encounterKey, index]))
      .digest('hex').slice(0, 32);
    if (!validGuid(id)) throw new Error('invalid generated identity');
    if (this.#db.prepare('SELECT 1 FROM local_inventory WHERE instance_id = ?').get(id))
      throw new Error('encounter identity collision');
    if (this.#db.prepare(`SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'local_combat_targets'`).get()
      && this.#db.prepare('SELECT 1 FROM local_combat_targets WHERE target_id = ?').get(id))
      throw new Error('encounter identity collision');
    this.#db.prepare('INSERT INTO local_encounter_issued_ids(id, raid_instance_id) VALUES (?, ?)')
      .run(id, raidInstanceId);
    return id;
  }

  #snapshot(raidInstanceId, minimumRevision) {
    const raid = this.#db.prepare('SELECT * FROM local_encounter_raids WHERE raid_instance_id = ?').get(raidInstanceId);
    if (!raid) return failure('ENCOUNTER_NOT_FOUND');
    if (raid.revision < minimumRevision) return failure('ENCOUNTER_REVISION_ROLLBACK');
    const records = this.#db.prepare(`SELECT * FROM local_encounter_identities
      WHERE raid_instance_id = ? ORDER BY encounter_key`).all(raidInstanceId);
    const manifest = JSON.parse(raid.manifest_json);
    if (digest(manifest) !== raid.manifest_digest || manifest.raid_instance_id !== raidInstanceId
      || manifest.catalog_digest !== raid.catalog_digest || records.length !== manifest.encounters.length)
      throw new Error('encounter registry integrity failure');
    const issued = new Set(this.#db.prepare('SELECT id FROM local_encounter_issued_ids WHERE raid_instance_id = ?')
      .all(raidInstanceId).map((r) => r.id));
    const seen = new Set();
    const take = (id) => {
      if (!validGuid(id) || !issued.has(id) || seen.has(id)) throw new Error('encounter identity integrity failure');
      seen.add(id);
    };
    const encounters = records.map((r, index) => {
      const expected = manifest.encounters[index];
      const equipment = JSON.parse(r.equipment_json);
      if (r.encounter_key !== expected.encounter_key || r.role !== expected.role
        || !Array.isArray(equipment) || equipment.length !== expected.equipment.length
        || (r.lifecycle === 'DEATH_PENDING' && !validGuid(r.death_event_id)))
        throw new Error('encounter record integrity failure');
      take(r.npc_entity_id);
      let weapon = null;
      equipment.forEach((item, itemIndex) => {
        const definition = expected.equipment[itemIndex];
        if (!exact(item, ['instance_id', 'definition_id', 'quantity', 'raid_instance_id',
          'provenance_source', 'transfer_history']) || item.definition_id !== definition.definition_id
          || item.quantity !== definition.quantity || item.raid_instance_id !== raidInstanceId
          || item.provenance_source !== 'NpcEquipment' || !Array.isArray(item.transfer_history)
          || item.transfer_history.length !== 0) throw new Error('encounter equipment integrity failure');
        take(item.instance_id);
        if (definition.weapon) weapon = item.instance_id;
      });
      if (weapon !== r.weapon_instance_id) throw new Error('encounter weapon integrity failure');
      return { encounter_key: r.encounter_key, npc_entity_id: r.npc_entity_id,
        role: r.role, weapon_instance_id: r.weapon_instance_id, original_equipment: equipment,
        lifecycle: r.lifecycle, death_event_id: r.death_event_id };
    });
    if (seen.size !== issued.size) throw new Error('encounter issued identity integrity failure');
    return { ok: true, snapshot: {
      schema_version: 1, raid_instance_id: raidInstanceId, catalog_digest: raid.catalog_digest,
      manifest_id: manifest.manifest_id, revision: raid.revision, lease_epoch: this.#session.epoch,
      encounters,
    } };
  }

  async initialize({ raidInstanceId, catalogDigest, minimumRevision }) {
    if (!validGuid(raidInstanceId) || typeof catalogDigest !== 'string' || !HASH.test(catalogDigest)
      || !revision(minimumRevision)) throw new TypeError('invalid encounter initialization identity');
    this.#transaction(() => {});
    const supplied = structuredClone(await this.#source.resolveEncounterManifest({
      raid_instance_id: raidInstanceId, catalog_digest: catalogDigest, recovery_lease_epoch: this.#session.epoch,
    }));
    const manifest = normalizeManifest(supplied, raidInstanceId, catalogDigest);
    if (!manifest) return failure('ENCOUNTER_MANIFEST_UNVERIFIED');
    return this.#transaction(() => {
      const existing = this.#db.prepare('SELECT manifest_digest FROM local_encounter_raids WHERE raid_instance_id = ?')
        .get(raidInstanceId);
      if (existing) {
        if (existing.manifest_digest !== digest(manifest)) return failure('ENCOUNTER_MANIFEST_CONFLICT');
        return this.#snapshot(raidInstanceId, minimumRevision);
      }
      if (minimumRevision > 0) return failure('ENCOUNTER_REVISION_ROLLBACK');
      if (!this.#db.prepare(`SELECT 1 FROM local_admissions
        WHERE raid_instance_id = ? AND state = 'ADMITTED' LIMIT 1`).get(raidInstanceId))
        return failure('ADMISSION_NOT_FOUND');
      this.#db.prepare(`INSERT INTO local_encounter_raids
        (raid_instance_id, catalog_digest, manifest_digest, manifest_json, revision) VALUES (?, ?, ?, ?, 1)`)
        .run(raidInstanceId, catalogDigest, digest(manifest), JSON.stringify(manifest));
      for (const encounter of manifest.encounters) {
        const npc = this.#issueId(raidInstanceId, supplied.issuance_key, 'npc', encounter.encounter_key, 0);
        let weapon = null;
        const equipment = encounter.equipment.map((item, index) => {
          const instance = this.#issueId(raidInstanceId, supplied.issuance_key, 'equipment', encounter.encounter_key, index);
          if (item.weapon) weapon = instance;
          return { instance_id: instance, definition_id: item.definition_id, quantity: item.quantity,
            raid_instance_id: raidInstanceId, provenance_source: 'NpcEquipment', transfer_history: [] };
        });
        this.#db.prepare(`INSERT INTO local_encounter_identities
          (raid_instance_id, encounter_key, npc_entity_id, role, weapon_instance_id, equipment_json, lifecycle)
          VALUES (?, ?, ?, ?, ?, ?, 'ALIVE')`)
          .run(raidInstanceId, encounter.encounter_key, npc, encounter.role, weapon, JSON.stringify(equipment));
      }
      return this.#snapshot(raidInstanceId, minimumRevision);
    });
  }

  getSnapshot({ raidInstanceId, minimumRevision }) {
    if (!validGuid(raidInstanceId) || !revision(minimumRevision)) throw new TypeError('invalid snapshot identity');
    return this.#transaction(() => this.#snapshot(raidInstanceId, minimumRevision));
  }

  recordCombatDeath({ raidInstanceId, targetId, deathEventId, expectedRevision }) {
    if (!validGuid(raidInstanceId) || !validGuid(targetId) || !validGuid(deathEventId)
      || !revision(expectedRevision) || expectedRevision === 0) throw new TypeError('invalid death identity');
    return this.#transaction(() => {
      const raid = this.#db.prepare('SELECT revision FROM local_encounter_raids WHERE raid_instance_id = ?')
        .get(raidInstanceId);
      if (!raid) return failure('ENCOUNTER_NOT_FOUND');
      const identity = this.#db.prepare(`SELECT * FROM local_encounter_identities
        WHERE raid_instance_id = ? AND npc_entity_id = ?`).get(raidInstanceId, targetId);
      if (!identity) return failure('TARGET_NOT_FOUND');
      if (identity.lifecycle === 'DEATH_PENDING') {
        if (identity.death_event_id !== deathEventId) return failure('DEATH_IDENTITY_CONFLICT');
        if (raid.revision < expectedRevision) return failure('ENCOUNTER_REVISION_ROLLBACK');
        return this.#snapshot(raidInstanceId, expectedRevision);
      }
      if (raid.revision !== expectedRevision) return failure('ENCOUNTER_REVISION_CONFLICT');
      if (!Number.isSafeInteger(raid.revision + 1)) return failure('ENCOUNTER_REVISION_EXHAUSTED');
      const exists = this.#db.prepare(`SELECT 1 FROM sqlite_master
        WHERE type = 'table' AND name = 'local_combat_deaths'`).get();
      if (!exists) return failure('COMBAT_DEATH_UNAVAILABLE');
      const death = this.#db.prepare(`SELECT death_json FROM local_combat_deaths
        WHERE raid_instance_id = ? AND target_id = ?`).get(raidInstanceId, targetId);
      if (!death) return failure('COMBAT_DEATH_UNAVAILABLE');
      const payload = JSON.parse(death.death_json);
      if (payload.death !== true || payload.resulting_health !== 0 || payload.target_id !== targetId
        || payload.death_event_id !== deathEventId || payload.effect_id !== deathEventId
        || payload.entity_kind !== identity.role) return failure('COMBAT_DEATH_CONFLICT');
      if (this.#db.prepare('SELECT 1 FROM local_encounter_identities WHERE death_event_id = ?').get(deathEventId))
        return failure('DEATH_IDENTITY_CONFLICT');
      this.#db.prepare(`UPDATE local_encounter_identities SET lifecycle = 'DEATH_PENDING', death_event_id = ?
        WHERE raid_instance_id = ? AND npc_entity_id = ?`).run(deathEventId, raidInstanceId, targetId);
      this.#db.prepare('UPDATE local_encounter_raids SET revision = revision + 1 WHERE raid_instance_id = ?')
        .run(raidInstanceId);
      return this.#snapshot(raidInstanceId, expectedRevision);
    });
  }
}

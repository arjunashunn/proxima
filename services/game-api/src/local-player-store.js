import { createHash, randomUUID } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { isAbsolute } from 'node:path';
import { loadSecurityProbationPolicy } from './security-probation-policy.js';

const APPLICATION_ID = 1346916689;
const SCHEMA_VERSION = 18;
const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const ITEM_INSTANCE_ID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const PENDING_EFFECT_PAGE_SIZE = 100;
const MAP_PACKAGE = /^\/Game\/(?:[A-Za-z0-9_]+\/)*[A-Za-z0-9_]+$/;
const NON_WEAPON_ITEM_CATEGORIES = new Set([
  'ammunition', 'utility', 'medical', 'salvage', 'mission_record',
  'armor', 'helmet', 'headset', 'consumable', 'component', 'attachment',
]);
const LEGACY_STARTER_DEFINITION_IDS = new Set([
  'shipboard.weapon.pressure_rivet_carbine',
  'shipboard.ammo.captive_bolt_round',
]);
const own = (value, key) => Object.prototype.hasOwnProperty.call(value, key);
const isRecord = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);

function canonical(value) {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (isRecord(value)) {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
}

function digest(value) {
  return createHash('sha256').update(canonical(value)).digest('hex');
}

function lootOperationDigest({
  raid_id, raid_instance_id, participant_id, account_id, character_id,
  source_kind, custody_id, request,
}) {
  return digest({
    raid_id,
    raid_instance_id,
    participant_id,
    account_id,
    character_id,
    source_kind,
    custody_id,
    request,
  });
}

const CREATE_LOOT_OPERATIONS_SQL = `
  CREATE TABLE local_loot_operations (
    operation_id TEXT PRIMARY KEY,
    payload_digest TEXT NOT NULL,
    raid_id TEXT NOT NULL,
    raid_instance_id TEXT NOT NULL,
    participant_id TEXT NOT NULL,
    account_id TEXT NOT NULL,
    character_id TEXT NOT NULL,
    source_kind TEXT NOT NULL CHECK(source_kind IN ('NpcEquipment', 'WorldLoot')),
    custody_id TEXT NOT NULL,
    request_json TEXT NOT NULL CHECK(json_valid(request_json) AND json_type(request_json) = 'object'),
    status TEXT NOT NULL CHECK(status IN ('Pending', 'Committed')),
    mutation_applied INTEGER NOT NULL CHECK(mutation_applied IN (0, 1)),
    receipt_json TEXT CHECK(receipt_json IS NULL OR (json_valid(receipt_json) AND json_type(receipt_json) = 'object')),
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL,
    CHECK((status = 'Pending' AND receipt_json IS NULL AND mutation_applied = 0)
      OR (status = 'Committed' AND receipt_json IS NOT NULL))
  ) STRICT;
  CREATE INDEX local_loot_operations_by_participant
    ON local_loot_operations(raid_id, raid_instance_id, participant_id, created_at, operation_id);
`;

const CREATE_SECURITY_PROBATION_SQL = `
  CREATE TABLE local_security_probation (
    account_id TEXT PRIMARY KEY,
    status TEXT NOT NULL CHECK(status IN ('ACTIVE', 'CLEARED')),
    source_event_id TEXT,
    source_raid_id TEXT,
    source_raid_instance_id TEXT,
    participant_id TEXT,
    started_at TEXT,
    cleared_in_raid_instance_id TEXT,
    cleared_at TEXT,
    revision INTEGER NOT NULL CHECK(revision >= 1),
    CHECK((status = 'ACTIVE' AND source_event_id IS NOT NULL AND source_raid_id IS NOT NULL
      AND source_raid_instance_id IS NOT NULL AND participant_id IS NOT NULL
      AND started_at IS NOT NULL AND cleared_in_raid_instance_id IS NULL AND cleared_at IS NULL)
      OR (status = 'CLEARED' AND source_event_id IS NOT NULL AND source_raid_id IS NOT NULL
      AND source_raid_instance_id IS NOT NULL AND participant_id IS NOT NULL
      AND started_at IS NOT NULL AND cleared_in_raid_instance_id IS NOT NULL AND cleared_at IS NOT NULL))
  ) STRICT;
`;

const CREATE_EXTRACTION_AMMO_CONSUMPTION_SQL = `
  CREATE TABLE local_extraction_ammo_consumption (
    settlement_id TEXT NOT NULL REFERENCES local_extractions(settlement_id),
    instance_id TEXT NOT NULL,
    definition_id TEXT NOT NULL,
    previous_quantity INTEGER NOT NULL CHECK(previous_quantity > 0),
    retained_quantity INTEGER NOT NULL CHECK(retained_quantity > 0),
    consumed_quantity INTEGER NOT NULL CHECK(consumed_quantity > 0),
    CHECK(previous_quantity = retained_quantity + consumed_quantity),
    PRIMARY KEY(settlement_id, instance_id)
  ) STRICT;
`;

const CREATE_MISSION_ELIGIBILITY_SQL = `
  CREATE TABLE local_mission_event_eligibility (
    event_id TEXT PRIMARY KEY REFERENCES local_mission_outbox(event_id),
    state TEXT NOT NULL CHECK(state IN ('ELIGIBLE', 'INELIGIBLE', 'UNMAPPED')),
    goal_id TEXT,
    goal_version INTEGER,
    acceptance_id TEXT,
    objective_id TEXT,
    event_type TEXT,
    CHECK((state = 'ELIGIBLE' AND goal_id IS NOT NULL AND goal_version > 0
      AND acceptance_id IS NOT NULL AND objective_id IS NOT NULL AND event_type IS NOT NULL)
      OR (state IN ('INELIGIBLE', 'UNMAPPED') AND goal_id IS NULL AND goal_version IS NULL
        AND acceptance_id IS NULL AND objective_id IS NULL AND event_type IS NULL))
  ) STRICT;
`;

const CREATE_LOCAL_LEASE_SQL = `
  CREATE TABLE local_session_lease (
    singleton INTEGER PRIMARY KEY CHECK(singleton = 1),
    epoch INTEGER NOT NULL CHECK(epoch > 0),
    credential_hash TEXT NOT NULL CHECK(length(credential_hash) = 64),
    active INTEGER NOT NULL CHECK(active IN (0, 1))
  ) STRICT;
  CREATE TABLE local_custody_clock (
    singleton INTEGER PRIMARY KEY CHECK(singleton = 1),
    revision INTEGER NOT NULL CHECK(revision >= 0)
  ) STRICT;
  INSERT INTO local_custody_clock(singleton, revision) VALUES (1, 0);
`;

const CREATE_LOCAL_CREDENTIAL_HISTORY_SQL = `
  CREATE TABLE local_session_credential_history (
    credential_hash TEXT PRIMARY KEY CHECK(length(credential_hash) = 64),
    epoch INTEGER NOT NULL UNIQUE CHECK(epoch > 0)
  ) STRICT;
`;

const CREATE_AMMO_AUTHORITY_SQL = `
  CREATE TABLE local_weapon_magazines (
    weapon_instance_id TEXT PRIMARY KEY REFERENCES local_inventory(instance_id),
    ammo_definition_id TEXT NOT NULL,
    capacity INTEGER NOT NULL CHECK(capacity > 0),
    loaded_rounds INTEGER NOT NULL CHECK(loaded_rounds >= 0 AND loaded_rounds <= capacity),
    revision INTEGER NOT NULL CHECK(revision >= 1)
  ) STRICT;
  CREATE TABLE local_ammo_operations (
    operation_id TEXT PRIMARY KEY,
    payload_digest TEXT NOT NULL,
    raid_id TEXT NOT NULL,
    raid_instance_id TEXT NOT NULL,
    participant_id TEXT NOT NULL,
    account_id TEXT NOT NULL,
    weapon_instance_id TEXT NOT NULL,
    status TEXT NOT NULL CHECK(status IN ('COMMITTED', 'NOT_COMMITTED')),
    effect_status TEXT NOT NULL CHECK(effect_status IN ('NONE', 'PENDING')),
    effect_id TEXT UNIQUE,
    request_json TEXT NOT NULL CHECK(json_valid(request_json)),
    receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json)),
    created_at TEXT NOT NULL
  ) STRICT;
  CREATE INDEX local_ammo_operations_by_participant
    ON local_ammo_operations(raid_instance_id, participant_id, created_at, operation_id);
`;

const ADD_AMMO_PROJECTION_SQL = `
  ALTER TABLE local_ammo_operations ADD COLUMN projection_status TEXT NOT NULL DEFAULT 'PENDING'
    CHECK(projection_status IN ('PENDING', 'ACKNOWLEDGED'));
  ALTER TABLE local_ammo_operations ADD COLUMN acknowledged_epoch INTEGER;
  ALTER TABLE local_ammo_operations ADD COLUMN acknowledged_revision INTEGER;
  ALTER TABLE local_ammo_operations ADD COLUMN acknowledged_digest TEXT;
  ALTER TABLE local_ammo_operations ADD COLUMN acknowledgement_json TEXT
    CHECK(acknowledgement_json IS NULL OR json_valid(acknowledgement_json));
`;

const CREATE_SHOT_EFFECT_COMPLETIONS_SQL = `
  CREATE TABLE local_shot_effect_completions (
    operation_id TEXT PRIMARY KEY REFERENCES local_ammo_operations(operation_id),
    effect_id TEXT NOT NULL UNIQUE,
    commit_id TEXT NOT NULL UNIQUE,
    proof_json TEXT NOT NULL CHECK(json_valid(proof_json) AND json_type(proof_json) = 'object'),
    completion_json TEXT NOT NULL CHECK(json_valid(completion_json) AND json_type(completion_json) = 'object')
  ) STRICT;
`;

function validId(value) {
  return typeof value === 'string' && ID.test(value);
}

function backfillLootOperation(db, {
  operation_id, raid_id, raid_instance_id, participant_id, account_id, character_id,
  source_kind, custody_id, receipt_json, created_at,
}) {
  const receipt = JSON.parse(receipt_json);
  const request = {
    schema_version: 1,
    operation_id,
    participant_id,
    expected_revision: receipt.committed_custody_revision - 1,
    source_container_id: receipt.source_container_id,
    destination_container_id: receipt.destination_container_id,
    item: receipt.item,
  };
  const record = {
    raid_id,
    raid_instance_id,
    participant_id,
    account_id,
    character_id,
    source_kind,
    custody_id,
    request,
  };
  db.prepare(`INSERT INTO local_loot_operations(
    operation_id, payload_digest, raid_id, raid_instance_id, participant_id,
    account_id, character_id, source_kind, custody_id, request_json, status,
    mutation_applied, receipt_json, created_at, updated_at
  ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'Committed', 0, ?, ?, ?)`).run(
    operation_id,
    lootOperationDigest(record),
    raid_id,
    raid_instance_id,
    participant_id,
    account_id,
    character_id,
    source_kind,
    custody_id,
    JSON.stringify(request),
    receipt_json,
    created_at,
    created_at,
  );
}

function validItemInstanceId(value) {
  return typeof value === 'string' && ITEM_INSTANCE_ID.test(value);
}

function normalizeNpcEquipmentItems(items, raidInstanceId, operationId = null, allowedSources = ['NpcEquipment']) {
  if (!Array.isArray(items) || items.length > 128) {
    throw new TypeError('NPC equipment items must be a bounded array');
  }
  const instanceIds = new Set();
  return items.map((item) => {
    const itemFields = ['schemaVersion', 'instanceId', 'definitionId', 'quantity', 'provenance'];
    if (!isRecord(item) || Object.keys(item).length !== itemFields.length
      || Object.keys(item).some((key) => !itemFields.includes(key))
      || item.schemaVersion !== 1 || !validItemInstanceId(item.instanceId)
      || !validId(item.definitionId) || !Number.isSafeInteger(item.quantity) || item.quantity < 1
      || !isRecord(item.provenance)
      || Object.keys(item.provenance).length !== 3
      || Object.keys(item.provenance).some((key) =>
        !['raidInstanceId', 'source', 'transferHistory'].includes(key))
      || item.provenance.raidInstanceId !== raidInstanceId
      || !allowedSources.includes(item.provenance.source)
      || !Array.isArray(item.provenance.transferHistory)
      || item.provenance.transferHistory.length > 128
      || item.provenance.transferHistory.some((id) => !validItemInstanceId(id))
      || new Set(item.provenance.transferHistory).size !== item.provenance.transferHistory.length
      || (operationId === null && item.provenance.transferHistory.length !== 0)
      || (operationId !== null
        && item.provenance.transferHistory.at(-1) !== operationId)
      || instanceIds.has(item.instanceId)) {
      throw new TypeError('NPC equipment item snapshot is invalid');
    }
    instanceIds.add(item.instanceId);
    return structuredClone(item);
  });
}

function requireId(value, label) {
  if (!validId(value)) throw new TypeError(`${label} is invalid`);
}

function normalizeAmmoOperation(request) {
  const keys = ['schema_version', 'operation_id', 'raid_instance_id', 'participant_id',
    'weapon_instance_id', 'lease_epoch', 'expected_custody_revision', 'expected_magazine_revision',
    'kind', 'rounds', 'debits', 'effect'];
  if (!isRecord(request) || Object.keys(request).length !== keys.length
    || keys.some((key) => !own(request, key)) || request.schema_version !== 1
    || !validItemInstanceId(request.operation_id) || !validItemInstanceId(request.raid_instance_id)
    || !validItemInstanceId(request.weapon_instance_id) || !validId(request.participant_id)
    || !Number.isSafeInteger(request.lease_epoch) || request.lease_epoch < 1
    || !Number.isSafeInteger(request.expected_custody_revision) || request.expected_custody_revision < 0
    || !Number.isSafeInteger(request.expected_magazine_revision) || request.expected_magazine_revision < 1
    || !['RELOAD', 'FIRE'].includes(request.kind)
    || !Number.isSafeInteger(request.rounds) || request.rounds < 1
    || !Array.isArray(request.debits) || request.debits.length > 128) {
    throw new TypeError('ammo operation request is invalid');
  }
  const seen = new Set();
  for (const debit of request.debits) {
    if (!isRecord(debit) || Object.keys(debit).length !== 4
      || !validItemInstanceId(debit.instance_id) || !validId(debit.definition_id)
      || !Number.isSafeInteger(debit.expected_quantity) || debit.expected_quantity < 1
      || !Number.isSafeInteger(debit.quantity) || debit.quantity < 1
      || debit.quantity > debit.expected_quantity || seen.has(debit.instance_id)) {
      throw new TypeError('ammo debit is invalid');
    }
    seen.add(debit.instance_id);
  }
  if ((request.kind === 'RELOAD' && (request.effect !== null || request.debits.length === 0
      || request.debits.reduce((total, debit) => total + debit.quantity, 0) !== request.rounds))
    || (request.kind === 'FIRE' && (request.rounds !== 1 || request.debits.length !== 0
      || !isRecord(request.effect) || Object.keys(request.effect).length !== 2
      || !validItemInstanceId(request.effect.effect_id) || !isRecord(request.effect.payload)
      || JSON.stringify(request.effect.payload).length > 8192))) {
    throw new TypeError('ammo operation content is invalid');
  }
  return structuredClone(request);
}

export function normalizeShotCompletionRequest(request) {
  const keys = ['schema_version', 'operation_id', 'effect_id', 'raid_instance_id',
    'participant_id', 'lease_epoch', 'payload_digest'];
  if (!isRecord(request) || Object.keys(request).length !== keys.length
    || keys.some((key) => !own(request, key)) || request.schema_version !== 1
    || !validItemInstanceId(request.operation_id) || !validItemInstanceId(request.effect_id)
    || !validItemInstanceId(request.raid_instance_id) || !validId(request.participant_id)
    || !Number.isSafeInteger(request.lease_epoch) || request.lease_epoch < 1
    || !/^[0-9a-f]{64}$/.test(request.payload_digest ?? '')) {
    throw new TypeError('shot effect completion request is invalid');
  }
  return structuredClone(request);
}

function normalizeSlots(slots) {
  if (!Array.isArray(slots) || slots.length > 128) throw new TypeError('slots must be an array');
  const slotIds = new Set();
  const itemIds = new Set();
  return slots.map((slot) => {
    if (!isRecord(slot) || Object.keys(slot).length !== 2
      || !validId(slot.slot_id) || !validItemInstanceId(slot.instance_id)) {
      throw new TypeError('loadout slot is invalid');
    }
    if (slotIds.has(slot.slot_id) || itemIds.has(slot.instance_id)) {
      throw new TypeError('loadout slots and item instances must be unique');
    }
    slotIds.add(slot.slot_id);
    itemIds.add(slot.instance_id);
    return { slot_id: slot.slot_id, instance_id: slot.instance_id };
  }).sort((a, b) => a.slot_id.localeCompare(b.slot_id));
}

function normalizeExtraction({ raidId, principal, result, snapshot }) {
  requireId(raidId, 'raid id');
  if (!isRecord(principal) || !validId(principal.accountId) || !validId(principal.characterId)) {
    throw new TypeError('authenticated local server participant is invalid');
  }
  const resultFields = [
    'schemaVersion', 'resultVersion', 'raidInstanceId', 'participantId', 'outcome',
    'reason', 'lootSnapshotRef', 'finalizedSequence', 'idempotencyKey',
  ];
  if (!isRecord(result) || Object.keys(result).length !== resultFields.length
    || Object.keys(result).some((key) => !resultFields.includes(key))
    || result.schemaVersion !== 1 || result.resultVersion !== 1
    || !validItemInstanceId(result.raidInstanceId) || !validId(result.participantId)
    || result.outcome !== 'Extracted'
    || (result.reason !== null && typeof result.reason !== 'string')
    || !validId(result.lootSnapshotRef)
    || !Number.isSafeInteger(result.finalizedSequence) || result.finalizedSequence < 0
    || !validId(result.idempotencyKey)) {
    throw new TypeError('raid result is invalid or is not an extraction');
  }

  const snapshotFields = [
    'schemaVersion', 'snapshotVersion', 'reference', 'raidInstanceId',
    'participantId', 'finalizedSequence', 'items',
  ];
  if (!isRecord(snapshot) || Object.keys(snapshot).length !== snapshotFields.length
    || Object.keys(snapshot).some((key) => !snapshotFields.includes(key))
    || snapshot.schemaVersion !== 1 || snapshot.snapshotVersion !== 1
    || !validId(snapshot.reference) || snapshot.raidInstanceId !== result.raidInstanceId
    || snapshot.participantId !== result.participantId
    || snapshot.finalizedSequence !== result.finalizedSequence
    || snapshot.reference !== result.lootSnapshotRef || !Array.isArray(snapshot.items)) {
    throw new TypeError('extraction snapshot does not match the finalized result');
  }

  const seen = new Set();
  const items = snapshot.items.map((item) => {
    if (!isRecord(item) || !validItemInstanceId(item.instanceId) || !validId(item.definitionId)
      || item.schemaVersion !== 1 || !Number.isSafeInteger(item.quantity) || item.quantity < 1
    || !isRecord(item.provenance) || !validItemInstanceId(item.provenance.raidInstanceId)) {
      throw new TypeError('extraction snapshot item is invalid');
    }
    if (seen.has(item.instanceId)) throw new TypeError('extraction snapshot contains duplicate item instances');
    seen.add(item.instanceId);
    return {
      instance_id: item.instanceId,
      definition_id: item.definitionId,
      quantity: item.quantity,
      provenance: structuredClone(item.provenance),
    };
  });

  return {
    raid_id: raidId,
    raid_instance_id: result.raidInstanceId,
    participant_id: result.participantId,
    account_id: principal.accountId,
    character_id: principal.characterId,
    idempotency_key: result.idempotencyKey,
    result: structuredClone(result),
    snapshot: structuredClone(snapshot),
    items,
  };
}

function normalizeRaidLoss({ raidId, principal, result }) {
  requireId(raidId, 'raid id');
  if (!isRecord(principal) || !validId(principal.accountId) || !validId(principal.characterId)) {
    throw new TypeError('authenticated local server participant is invalid');
  }
  const resultFields = [
    'schemaVersion', 'resultVersion', 'raidInstanceId', 'participantId', 'outcome',
    'reason', 'lootSnapshotRef', 'finalizedSequence', 'idempotencyKey',
  ];
  if (!isRecord(result) || Object.keys(result).length !== resultFields.length
    || Object.keys(result).some((key) => !resultFields.includes(key))
    || result.schemaVersion !== 1 || result.resultVersion !== 1
    || !validItemInstanceId(result.raidInstanceId) || !validId(result.participantId)
    || !['Killed', 'Abandoned', 'Disconnected'].includes(result.outcome)
    || (result.reason !== null && (typeof result.reason !== 'string' || result.reason.length > 256))
    || (result.lootSnapshotRef !== '' && !validId(result.lootSnapshotRef))
    || !Number.isSafeInteger(result.finalizedSequence) || result.finalizedSequence < 0
    || !validId(result.idempotencyKey)) {
    throw new TypeError('raid loss result is invalid');
  }
  return {
    raid_id: raidId,
    raid_instance_id: result.raidInstanceId,
    participant_id: result.participantId,
    account_id: principal.accountId,
    character_id: principal.characterId,
    idempotency_key: result.idempotencyKey,
    outcome: result.outcome,
    result: structuredClone(result),
  };
}

export class LocalPlayerStore {
  #db;
  #catalog;
  #securityPolicy;
  #closed = false;
  #missionEligibilityResolver = null;
  #session = null;
  #combatReceiver = null;

  #isValidWeaponDefinition(definition) {
    if (!definition || definition.category !== 'weapon' || !isRecord(definition.weapon)) return false;
    const weapon = definition.weapon;
    const ammo = this.#catalog?.items.get(weapon.ammo_definition_id);
    return ammo?.category === 'ammunition'
      && Number.isSafeInteger(weapon.capacity) && weapon.capacity >= 1
      && Number.isSafeInteger(weapon.initial_ammo) && weapon.initial_ammo >= 0
      && weapon.initial_ammo <= weapon.capacity;
  }

  #getVerifiedWeaponMagazine(item, definition) {
    if (!this.#isValidWeaponDefinition(definition)) return null;
    const mag = this.#db.prepare(`SELECT weapon_instance_id, ammo_definition_id, capacity, loaded_rounds, revision
      FROM local_weapon_magazines WHERE weapon_instance_id = ?`).get(item.instance_id);
    if (!mag || mag.ammo_definition_id !== definition.weapon.ammo_definition_id
      || mag.capacity !== definition.weapon.capacity
      || !Number.isSafeInteger(mag.loaded_rounds) || mag.loaded_rounds < 0 || mag.loaded_rounds > mag.capacity
      || !Number.isSafeInteger(mag.revision) || mag.revision < 1) {
      return null;
    }
    return { ...mag };
  }

  #weaponMagazinesForItems(items) {
    const magazines = [];
    for (const item of items) {
      const definition = this.#catalog?.items.get(item.definition_id);
      if (definition?.category !== 'weapon') continue;
      const mag = this.#getVerifiedWeaponMagazine(item, definition);
      if (mag) magazines.push(mag);
    }
    return magazines;
  }

  #needsMagazineAuthority(items, { allowStarterInit = false } = {}) {
    return items.some((item) => {
      const definition = this.#catalog?.items.get(item.definition_id);
      if (!definition) return true;
      if (NON_WEAPON_ITEM_CATEGORIES.has(definition.category) && definition.weapon == null) {
        return false;
      }
      if (definition.category === 'weapon') {
        if (!this.#isValidWeaponDefinition(definition)) return true;
        if (this.#getVerifiedWeaponMagazine(item, definition) !== null) return false;
        if (allowStarterInit && item.provenance?.source === 'StarterGrant'
          && !this.#db.prepare('SELECT 1 FROM local_weapon_magazines WHERE weapon_instance_id = ?')
            .get(item.instance_id)) {
          return false;
        }
        return true;
      }
      return true;
    });
  }

  constructor(filename, { busyTimeoutMs = 1000, catalog = null, session = null, securityPolicyPath,
    combatReceiver = null } = {}) {
    if (typeof filename !== 'string' || !filename.trim() || !isAbsolute(filename)
      || filename === ':memory:' || filename.startsWith('file:')) {
      throw new TypeError('an absolute persistent local database filename is required');
    }
    if (!Number.isSafeInteger(busyTimeoutMs) || busyTimeoutMs < 0 || busyTimeoutMs > 60000) {
      throw new TypeError('busyTimeoutMs is invalid');
    }
    if (catalog !== null && (!(catalog.items instanceof Map)
      || !Array.isArray(catalog.equipmentSlots)
      || !(catalog.lootSources instanceof Map)
      || !isRecord(catalog.starterGrant)
      || !Number.isSafeInteger(catalog.stashCapacitySlots))) {
      throw new TypeError('validated shipboard gameplay catalog is invalid');
    }

    if (session !== null && (!Number.isSafeInteger(session.epoch) || session.epoch < 1
      || typeof session.credential !== 'string' || session.credential.length < 32)) {
      throw new TypeError('local session credential and epoch are invalid');
    }
    if (combatReceiver !== null && typeof combatReceiver.verifyCommittedEffect !== 'function') {
      throw new TypeError('trusted combat receiver is invalid');
    }
    this.#combatReceiver = combatReceiver;
    this.#session = session && {
      epoch: session.epoch,
      credentialHash: createHash('sha256').update(session.credential).digest('hex'),
    };
    this.#catalog = catalog;
    this.#securityPolicy = loadSecurityProbationPolicy(securityPolicyPath, catalog);
    this.#db = new DatabaseSync(filename);
    try {
      this.#db.exec('PRAGMA foreign_keys = ON');
      this.#db.exec(`PRAGMA busy_timeout = ${busyTimeoutMs}`);
      this.#db.exec('PRAGMA synchronous = FULL');
      this.#initializeOrValidate();
      this.#db.exec('PRAGMA journal_mode = WAL');
    } catch (error) {
      this.#db.close();
      this.#closed = true;
      throw error;
    }
  }

  #initializeOrValidate() {
    const applicationId = this.#db.prepare('PRAGMA application_id').get().application_id;
    const version = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === 0 && version === 0) {
      const tables = this.#db.prepare(`SELECT name FROM sqlite_master
        WHERE type = 'table' AND name NOT LIKE 'sqlite_%'`).all();
      if (tables.length) throw new Error('refusing to initialize an unrecognized local database');
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_profiles (
            account_id TEXT PRIMARY KEY,
            revision INTEGER NOT NULL CHECK(revision >= 0),
            slots_json TEXT NOT NULL CHECK(json_valid(slots_json) AND json_type(slots_json) = 'array')
          ) STRICT;
          CREATE TABLE local_inventory (
            instance_id TEXT PRIMARY KEY,
            account_id TEXT NOT NULL,
            definition_id TEXT NOT NULL,
            quantity INTEGER NOT NULL CHECK(quantity > 0),
            raid_instance_id TEXT NOT NULL,
            location_kind TEXT NOT NULL CHECK(location_kind IN ('account', 'raid', 'lost')),
            custody_raid_instance_id TEXT,
            provenance_json TEXT NOT NULL CHECK(json_valid(provenance_json) AND json_type(provenance_json) = 'object'),
            acquired_at TEXT NOT NULL,
            CHECK((location_kind = 'raid' AND custody_raid_instance_id IS NOT NULL)
              OR (location_kind IN ('account', 'lost') AND custody_raid_instance_id IS NULL))
          ) STRICT;
          CREATE INDEX local_inventory_by_account ON local_inventory(account_id, instance_id);
          CREATE TABLE local_admissions (
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            idempotency_key TEXT NOT NULL UNIQUE,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            admission_id TEXT NOT NULL UNIQUE,
            map_id TEXT NOT NULL,
            map_package TEXT NOT NULL,
            catalog_id TEXT,
            catalog_version TEXT,
            loadout_items_json TEXT NOT NULL CHECK(json_valid(loadout_items_json) AND json_type(loadout_items_json) = 'array'),
            state TEXT NOT NULL CHECK(state IN ('ADMITTED', 'EXTRACTED', 'LOST')),
            created_at TEXT NOT NULL,
            PRIMARY KEY(raid_instance_id, participant_id)
          ) STRICT;
          CREATE TABLE local_extractions (
            settlement_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          CREATE TABLE local_extraction_items (
            settlement_id TEXT NOT NULL REFERENCES local_extractions(settlement_id),
            instance_id TEXT NOT NULL,
            definition_id TEXT NOT NULL,
            quantity INTEGER NOT NULL CHECK(quantity > 0),
            PRIMARY KEY(settlement_id, instance_id)
          ) STRICT;
          ${CREATE_EXTRACTION_AMMO_CONSUMPTION_SQL}
          CREATE TABLE local_audit (
            sequence INTEGER PRIMARY KEY AUTOINCREMENT,
            event TEXT NOT NULL,
            account_id TEXT,
            reference_id TEXT,
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE TABLE local_starter_grants (
            account_id TEXT NOT NULL,
            grant_id TEXT NOT NULL,
            catalog_version TEXT NOT NULL,
            payload_digest TEXT NOT NULL,
            origin_instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            PRIMARY KEY(account_id, grant_id)
          ) STRICT;
          CREATE TABLE local_world_loot_custody (
            loot_custody_id TEXT PRIMARY KEY,
            container_id TEXT NOT NULL UNIQUE,
            loot_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            open_idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, loot_id)
          ) STRICT;
          CREATE TABLE local_world_loot_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            loot_custody_id TEXT NOT NULL REFERENCES local_world_loot_custody(loot_custody_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_world_loot_claims_item
            ON local_world_loot_claims(loot_custody_id, instance_id);
          CREATE TABLE local_npc_deaths (
            event_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            event_json TEXT NOT NULL CHECK(json_valid(event_json) AND json_type(event_json) = 'object'),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            victim_role TEXT NOT NULL CHECK(victim_role IN ('Combatant', 'Civilian')),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, victim_entity_id)
          ) STRICT;
          CREATE TABLE local_corpse_custody (
            corpse_container_id TEXT PRIMARY KEY,
            loot_custody_id TEXT NOT NULL UNIQUE,
            event_id TEXT NOT NULL UNIQUE REFERENCES local_npc_deaths(event_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('EMPTY', 'AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE TABLE local_corpse_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            corpse_container_id TEXT NOT NULL REFERENCES local_corpse_custody(corpse_container_id),
            loot_custody_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_corpse_claims_item ON local_corpse_claims(loot_custody_id, instance_id);
          ${CREATE_LOOT_OPERATIONS_SQL}
          CREATE TABLE local_losses (
            loss_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            outcome TEXT NOT NULL CHECK(outcome IN ('Killed', 'Abandoned', 'Disconnected')),
            lost_item_ids_json TEXT NOT NULL CHECK(json_valid(lost_item_ids_json) AND json_type(lost_item_ids_json) = 'array'),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          CREATE TABLE local_security_incidents (
            consequence_id TEXT PRIMARY KEY,
            event_id TEXT NOT NULL UNIQUE REFERENCES local_npc_deaths(event_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            incident_type TEXT NOT NULL CHECK(incident_type = 'CIVILIAN_DEATH'),
            created_at TEXT NOT NULL
          ) STRICT;
          ${CREATE_SECURITY_PROBATION_SQL}
          CREATE TABLE local_mission_outbox (
            server_sequence INTEGER PRIMARY KEY AUTOINCREMENT,
            event_id TEXT NOT NULL UNIQUE,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            admission_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            event_type TEXT NOT NULL CHECK(event_type = 'shipboard.raid.extracted'),
            status TEXT NOT NULL CHECK(status IN ('PENDING', 'PROCESSED')),
            created_at TEXT NOT NULL,
            processed_at TEXT
          ) STRICT;
          CREATE INDEX local_mission_outbox_pending
            ON local_mission_outbox(account_id, status, server_sequence);
          ${CREATE_MISSION_ELIGIBILITY_SQL}
          ${CREATE_LOCAL_LEASE_SQL}
          ${CREATE_LOCAL_CREDENTIAL_HISTORY_SQL}
          ${CREATE_AMMO_AUTHORITY_SQL}
          ${ADD_AMMO_PROJECTION_SQL}
          ${CREATE_SHOT_EFFECT_COMPLETIONS_SQL}
          PRAGMA application_id = ${APPLICATION_ID};
          PRAGMA user_version = ${SCHEMA_VERSION};
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
      return;
    }
    if (applicationId === APPLICATION_ID && version === 1) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_npc_deaths (
            event_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            event_json TEXT NOT NULL CHECK(json_valid(event_json) AND json_type(event_json) = 'object'),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            victim_role TEXT NOT NULL CHECK(victim_role IN ('Combatant', 'Civilian')),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, victim_entity_id)
          ) STRICT;
          CREATE TABLE local_corpse_custody (
            corpse_container_id TEXT PRIMARY KEY,
            loot_custody_id TEXT NOT NULL UNIQUE,
            event_id TEXT NOT NULL UNIQUE REFERENCES local_npc_deaths(event_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('EMPTY', 'AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE TABLE local_corpse_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            corpse_container_id TEXT NOT NULL REFERENCES local_corpse_custody(corpse_container_id),
            loot_custody_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_corpse_claims_item ON local_corpse_claims(loot_custody_id, instance_id);
          CREATE TABLE local_losses (
            loss_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            outcome TEXT NOT NULL CHECK(outcome IN ('Killed', 'Abandoned', 'Disconnected')),
            lost_item_ids_json TEXT NOT NULL CHECK(json_valid(lost_item_ids_json) AND json_type(lost_item_ids_json) = 'array'),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          CREATE TABLE local_security_incidents (
            consequence_id TEXT PRIMARY KEY,
            event_id TEXT NOT NULL UNIQUE REFERENCES local_npc_deaths(event_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            victim_entity_id TEXT NOT NULL,
            incident_type TEXT NOT NULL CHECK(incident_type = 'CIVILIAN_DEATH'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE TABLE local_mission_outbox (
            server_sequence INTEGER PRIMARY KEY AUTOINCREMENT,
            event_id TEXT NOT NULL UNIQUE,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            admission_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            event_type TEXT NOT NULL CHECK(event_type = 'shipboard.raid.extracted'),
            status TEXT NOT NULL CHECK(status IN ('PENDING', 'PROCESSED')),
            created_at TEXT NOT NULL,
            processed_at TEXT
          ) STRICT;
          CREATE INDEX local_mission_outbox_pending
            ON local_mission_outbox(account_id, status, server_sequence);
          PRAGMA user_version = 5;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId === APPLICATION_ID && version === 2) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`ALTER TABLE local_npc_deaths
          ADD COLUMN event_json TEXT NOT NULL DEFAULT '{}'
          CHECK(json_valid(event_json) AND json_type(event_json) = 'object');
          ALTER TABLE local_corpse_custody
            ADD COLUMN snapshot_revision INTEGER NOT NULL DEFAULT 1 CHECK(snapshot_revision >= 1);
          CREATE TABLE local_corpse_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            corpse_container_id TEXT NOT NULL REFERENCES local_corpse_custody(corpse_container_id),
            loot_custody_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_corpse_claims_item ON local_corpse_claims(loot_custody_id, instance_id);
          CREATE TABLE local_losses (
            loss_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            outcome TEXT NOT NULL CHECK(outcome IN ('Killed', 'Abandoned', 'Disconnected')),
            lost_item_ids_json TEXT NOT NULL CHECK(json_valid(lost_item_ids_json) AND json_type(lost_item_ids_json) = 'array'),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          PRAGMA user_version = 5;`);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId === APPLICATION_ID && version === 3) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          ALTER TABLE local_corpse_custody
            ADD COLUMN snapshot_revision INTEGER NOT NULL DEFAULT 1 CHECK(snapshot_revision >= 1);
          CREATE TABLE local_corpse_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            corpse_container_id TEXT NOT NULL REFERENCES local_corpse_custody(corpse_container_id),
            loot_custody_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_corpse_claims_item ON local_corpse_claims(loot_custody_id, instance_id);
          CREATE TABLE local_losses (
            loss_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            outcome TEXT NOT NULL CHECK(outcome IN ('Killed', 'Abandoned', 'Disconnected')),
            lost_item_ids_json TEXT NOT NULL CHECK(json_valid(lost_item_ids_json) AND json_type(lost_item_ids_json) = 'array'),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          PRAGMA user_version = 5;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId === APPLICATION_ID && version === 4) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_losses (
            loss_id TEXT PRIMARY KEY,
            idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            character_id TEXT NOT NULL,
            outcome TEXT NOT NULL CHECK(outcome IN ('Killed', 'Abandoned', 'Disconnected')),
            lost_item_ids_json TEXT NOT NULL CHECK(json_valid(lost_item_ids_json) AND json_type(lost_item_ids_json) = 'array'),
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, participant_id)
          ) STRICT;
          PRAGMA user_version = 5;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId === APPLICATION_ID && version === 5) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_starter_grants (
            account_id TEXT NOT NULL,
            grant_id TEXT NOT NULL,
            catalog_version TEXT NOT NULL,
            payload_digest TEXT NOT NULL,
            origin_instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            PRIMARY KEY(account_id, grant_id)
          ) STRICT;
          CREATE TABLE local_world_loot_custody (
            loot_custody_id TEXT PRIMARY KEY,
            container_id TEXT NOT NULL UNIQUE,
            loot_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            open_idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, loot_id)
          ) STRICT;
          CREATE TABLE local_world_loot_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            loot_custody_id TEXT NOT NULL REFERENCES local_world_loot_custody(loot_custody_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_world_loot_claims_item
            ON local_world_loot_claims(loot_custody_id, instance_id);
          PRAGMA user_version = 8;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId === APPLICATION_ID && version === 6) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_world_loot_custody (
            loot_custody_id TEXT PRIMARY KEY,
            container_id TEXT NOT NULL UNIQUE,
            loot_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            open_idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, loot_id)
          ) STRICT;
          CREATE TABLE local_world_loot_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            loot_custody_id TEXT NOT NULL REFERENCES local_world_loot_custody(loot_custody_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_world_loot_claims_item
            ON local_world_loot_claims(loot_custody_id, instance_id);
          PRAGMA user_version = 8;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId !== APPLICATION_ID || ![5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, SCHEMA_VERSION].includes(version)) {
      throw new Error('local player database has an unknown application or schema version');
    }
    let upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 5) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          CREATE TABLE local_starter_grants (
            account_id TEXT NOT NULL,
            grant_id TEXT NOT NULL,
            catalog_version TEXT NOT NULL,
            payload_digest TEXT NOT NULL,
            origin_instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL,
            PRIMARY KEY(account_id, grant_id)
          ) STRICT;
          CREATE TABLE local_world_loot_custody (
            loot_custody_id TEXT PRIMARY KEY,
            container_id TEXT NOT NULL UNIQUE,
            loot_id TEXT NOT NULL,
            map_id TEXT NOT NULL,
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            open_idempotency_key TEXT NOT NULL UNIQUE,
            payload_digest TEXT NOT NULL,
            items_json TEXT NOT NULL CHECK(json_valid(items_json) AND json_type(items_json) = 'array'),
            snapshot_revision INTEGER NOT NULL CHECK(snapshot_revision >= 1),
            claim_available INTEGER NOT NULL CHECK(claim_available IN (0, 1)),
            state TEXT NOT NULL CHECK(state IN ('AVAILABLE', 'CLAIMED')),
            created_at TEXT NOT NULL,
            UNIQUE(raid_instance_id, loot_id)
          ) STRICT;
          CREATE TABLE local_world_loot_claims (
            operation_id TEXT PRIMARY KEY,
            payload_digest TEXT NOT NULL,
            loot_custody_id TEXT NOT NULL REFERENCES local_world_loot_custody(loot_custody_id),
            raid_id TEXT NOT NULL,
            raid_instance_id TEXT NOT NULL,
            participant_id TEXT NOT NULL,
            account_id TEXT NOT NULL,
            instance_id TEXT NOT NULL,
            receipt_json TEXT NOT NULL CHECK(json_valid(receipt_json) AND json_type(receipt_json) = 'object'),
            created_at TEXT NOT NULL
          ) STRICT;
          CREATE UNIQUE INDEX local_world_loot_claims_item
            ON local_world_loot_claims(loot_custody_id, instance_id);
          PRAGMA user_version = 8;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && (upgradedVersion === 7 || upgradedVersion === 8)) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`
          ALTER TABLE local_admissions ADD COLUMN catalog_id TEXT;
          ALTER TABLE local_admissions ADD COLUMN catalog_version TEXT;
          PRAGMA user_version = 9;
        `);
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    } else if (applicationId !== APPLICATION_ID || ![9, 10, 11, 12, 13, 14, 15, 16, 17, SCHEMA_VERSION].includes(upgradedVersion)) {
      throw new Error('local player database has an unknown application or schema version');
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 9) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_LOOT_OPERATIONS_SQL);
        const admissionColumns = new Set(this.#db.prepare('PRAGMA table_info(local_admissions)')
          .all().map(({ name }) => name));
        if (admissionColumns.has('character_id')) {
          const corpseClaims = this.#db.prepare(`SELECT c.operation_id, c.raid_id,
            c.raid_instance_id, c.participant_id, c.account_id, a.character_id,
            c.loot_custody_id AS custody_id, c.receipt_json, c.created_at
            FROM local_corpse_claims c
            JOIN local_admissions a ON a.raid_id = c.raid_id
              AND a.raid_instance_id = c.raid_instance_id
              AND a.participant_id = c.participant_id AND a.account_id = c.account_id`).all();
          for (const claim of corpseClaims) {
            backfillLootOperation(this.#db, { ...claim, source_kind: 'NpcEquipment' });
          }
          const worldClaims = this.#db.prepare(`SELECT c.operation_id, c.raid_id,
            c.raid_instance_id, c.participant_id, c.account_id, a.character_id,
            c.loot_custody_id AS custody_id, c.receipt_json, c.created_at
            FROM local_world_loot_claims c
            JOIN local_admissions a ON a.raid_id = c.raid_id
              AND a.raid_instance_id = c.raid_instance_id
              AND a.participant_id = c.participant_id AND a.account_id = c.account_id`).all();
          for (const claim of worldClaims) {
            backfillLootOperation(this.#db, { ...claim, source_kind: 'WorldLoot' });
          }
        } else if (this.#db.prepare(`SELECT 1 FROM local_corpse_claims LIMIT 1`).get()
          || this.#db.prepare(`SELECT 1 FROM local_world_loot_claims LIMIT 1`).get()) {
          throw new Error('cannot migrate committed loot claims without durable admission identities');
        }
        this.#db.exec('PRAGMA user_version = 10;');
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 10) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_SECURITY_PROBATION_SQL);
        this.#db.exec('PRAGMA user_version = 11;');
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 11) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_EXTRACTION_AMMO_CONSUMPTION_SQL);
        this.#db.exec('PRAGMA user_version = 12;');
        this.#db.exec('COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 12) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_MISSION_ELIGIBILITY_SQL);
        this.#db.exec('PRAGMA user_version = 13; COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 13) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_LOCAL_LEASE_SQL);
        this.#db.exec('PRAGMA user_version = 14; COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 14) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(`${CREATE_LOCAL_CREDENTIAL_HISTORY_SQL}
          INSERT INTO local_session_credential_history(credential_hash, epoch)
            SELECT credential_hash, epoch FROM local_session_lease;
          PRAGMA user_version = 15; COMMIT`);
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 15) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_AMMO_AUTHORITY_SQL);
        this.#db.exec('PRAGMA user_version = 16; COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 16) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(ADD_AMMO_PROJECTION_SQL);
        this.#db.exec('PRAGMA user_version = 17; COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    if (applicationId === APPLICATION_ID && upgradedVersion === 17) {
      this.#db.exec('BEGIN IMMEDIATE');
      try {
        this.#db.exec(CREATE_SHOT_EFFECT_COMPLETIONS_SQL);
        this.#db.exec('PRAGMA user_version = 18; COMMIT');
      } catch (error) {
        try { this.#db.exec('ROLLBACK'); } catch {}
        throw error;
      }
    }
    upgradedVersion = this.#db.prepare('PRAGMA user_version').get().user_version;
    const tables = new Set(this.#db.prepare(`SELECT name FROM sqlite_master
      WHERE type = 'table' AND name NOT LIKE 'sqlite_%'`).all().map(({ name }) => name));
    const required = [
      'local_profiles', 'local_inventory', 'local_admissions',
      'local_extractions', 'local_extraction_items', 'local_audit',
      'local_npc_deaths', 'local_corpse_custody', 'local_corpse_claims', 'local_losses',
      'local_security_incidents',
      'local_mission_outbox',
      'local_mission_event_eligibility',
      'local_session_lease', 'local_custody_clock', 'local_session_credential_history',
      'local_weapon_magazines', 'local_ammo_operations', 'local_shot_effect_completions',
      'local_starter_grants', 'local_world_loot_custody', 'local_world_loot_claims',
      'local_loot_operations', 'local_security_probation', 'local_extraction_ammo_consumption',
    ];
    if (required.some((name) => !tables.has(name))) {
      throw new Error('local player database is missing required schema tables');
    }
    const integrity = this.#db.prepare('PRAGMA quick_check').get();
    if (integrity?.quick_check !== 'ok') throw new Error('local player database failed integrity validation');
  }

  #assertOpen() {
    if (this.#closed) throw new Error('local player store is closed');
    const lease = this.#db.prepare('SELECT epoch, credential_hash, active FROM local_session_lease WHERE singleton = 1').get();
    if ((lease && (!this.#session || lease.active !== 1 || lease.epoch !== this.#session.epoch
      || lease.credential_hash !== this.#session.credentialHash)) || (!lease && this.#session)) {
      const error = new Error('local server session is revoked or fenced');
      error.code = 'LOCAL_LEASE_FENCED';
      throw error;
    }
  }

  #transaction(callback, { allowPendingShot = false, allowPendingProjection = false } = {}) {
    this.#assertOpen();
    this.#db.exec('BEGIN IMMEDIATE');
    try {
      this.#assertOpen();
      if (!allowPendingShot && this.#db.prepare(`SELECT 1 FROM local_ammo_operations
        WHERE effect_status = 'PENDING' AND NOT EXISTS
          (SELECT 1 FROM local_shot_effect_completions c WHERE c.operation_id = local_ammo_operations.operation_id)
        LIMIT 1`).get()) {
        const error = new Error('an authoritative shot effect remains unresolved');
        error.code = 'PENDING_SHOT_EFFECT';
        throw error;
      }
      if (!allowPendingProjection && this.#db.prepare(`SELECT 1 FROM local_ammo_operations
        WHERE projection_status = 'PENDING' LIMIT 1`).get()) {
        const error = new Error('an authoritative ammo projection remains unresolved');
        error.code = 'AMMO_PROJECTION_PENDING';
        throw error;
      }
      const previousRevision = this.#db.prepare('SELECT revision FROM local_custody_clock WHERE singleton = 1').get().revision;
      const changesBefore = this.#db.prepare('SELECT total_changes() AS count').get().count;
      const result = callback();
      const changesAfter = this.#db.prepare('SELECT total_changes() AS count').get().count;
      if (changesAfter !== changesBefore) {
        const current = this.#db.prepare('SELECT revision FROM local_custody_clock WHERE singleton = 1').get().revision;
        if (current === previousRevision) {
          if (current >= Number.MAX_SAFE_INTEGER) throw new RangeError('local custody revision exhausted');
          this.#db.prepare('UPDATE local_custody_clock SET revision = revision + 1 WHERE singleton = 1').run();
        }
      }
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try { this.#db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  #effectiveStashCapacity(accountId) {
    let stashCapacitySlots = this.#catalog?.stashCapacitySlots ?? null;
    if (stashCapacitySlots !== null) {
      const hasHideoutTable = this.#db.prepare(
        `SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'beta_hideout_stations'`,
      ).get();
      if (hasHideoutTable) {
        const rack = this.#db.prepare(
          `SELECT level FROM beta_hideout_stations WHERE account_id = ? AND station_id = 'stash_rack'`,
        ).get(accountId);
        if (rack && Number.isSafeInteger(rack.level) && rack.level > 0) {
          stashCapacitySlots += rack.level * 10;
        }
      }
    }
    return stashCapacitySlots;
  }

  #hasActiveRaidCustody(accountId) {
    return Boolean(
      this.#db.prepare(`SELECT 1 FROM local_admissions WHERE account_id = ? AND state = 'ADMITTED' LIMIT 1`)
        .get(accountId)
      || this.#db.prepare(`SELECT 1 FROM local_inventory WHERE account_id = ? AND location_kind = 'raid' LIMIT 1`)
        .get(accountId),
    );
  }

  #hasPendingAmmoOrShotOperations() {
    return Boolean(
      this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE effect_status = 'PENDING'
        AND NOT EXISTS (SELECT 1 FROM local_shot_effect_completions c
          WHERE c.operation_id = local_ammo_operations.operation_id) LIMIT 1`).get()
      || this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE projection_status = 'PENDING' LIMIT 1`).get(),
    );
  }

  #hasWeaponInAccountOrSlots(accountId) {
    if (!this.#catalog) return false;
    const accountItems = this.#db.prepare(`SELECT instance_id, definition_id FROM local_inventory
      WHERE account_id = ? AND location_kind = 'account'`).all(accountId);
    for (const row of accountItems) {
      if (this.#catalog.items.get(row.definition_id)?.category === 'weapon') return true;
    }
    const profile = this.#db.prepare('SELECT slots_json FROM local_profiles WHERE account_id = ?').get(accountId);
    const slots = profile ? JSON.parse(profile.slots_json) : [];
    for (const slot of slots) {
      const row = this.#db.prepare(`SELECT definition_id FROM local_inventory
        WHERE account_id = ? AND instance_id = ? AND location_kind = 'account'`).get(accountId, slot.instance_id);
      if (row && this.#catalog.items.get(row.definition_id)?.category === 'weapon') return true;
    }
    return false;
  }

  #resolveValidatedStarterItems() {
    if (!this.#catalog) return null;
    const grant = this.#catalog.starterGrant;
    const grantItems = grant.items.map((entry) => {
      const definition = this.#catalog.items.get(entry.definition_id);
      const slot = this.#catalog.equipmentSlots.find((candidate) => candidate.slot_id === entry.slot_id);
      if (!definition || !slot || !slot.allowed_definition_ids.includes(entry.definition_id)
        || !Number.isSafeInteger(entry.quantity) || entry.quantity < 1
        || entry.quantity > definition.max_stack_quantity) {
        return null;
      }
      return {
        slot_id: entry.slot_id,
        definition_id: entry.definition_id,
        quantity: entry.quantity,
      };
    });
    if (grantItems.length === 0 || grantItems.some((item) => item === null)
      || new Set(grantItems.map((item) => item.slot_id)).size !== grantItems.length) {
      return null;
    }
    return grantItems;
  }

  #commitStarterKitItems(accountId, grantItems, { originInstanceId, createdAt, replaceLegacySlots = false }) {
    const profile = this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
      .get(accountId);
    const originalSlots = profile ? JSON.parse(profile.slots_json) : [];
    const slotMap = new Map();
    for (const slot of originalSlots) {
      const row = this.#db.prepare(`SELECT definition_id, location_kind FROM local_inventory
        WHERE account_id = ? AND instance_id = ?`).get(accountId, slot.instance_id);
      const supported = this.#catalog?.equipmentSlots.find((candidate) => candidate.slot_id === slot.slot_id);
      if (row && row.location_kind === 'account'
        && (!supported || supported.allowed_definition_ids.includes(row.definition_id))) {
        slotMap.set(slot.slot_id, { slot_id: slot.slot_id, instance_id: slot.instance_id, definition_id: row.definition_id });
      }
    }
    const committedItems = [];
    for (const grantItem of grantItems) {
      const instanceId = randomUUID().replaceAll('-', '').toLowerCase();
      const provenance = {
        raidInstanceId: originInstanceId,
        source: 'StarterGrant',
        transferHistory: [],
      };
      this.#db.prepare(`INSERT INTO local_inventory(
        instance_id, account_id, definition_id, quantity, raid_instance_id,
        location_kind, custody_raid_instance_id, provenance_json, acquired_at
      ) VALUES (?, ?, ?, ?, ?, 'account', NULL, ?, ?)`).run(
        instanceId, accountId, grantItem.definition_id, grantItem.quantity,
        originInstanceId, JSON.stringify(provenance), createdAt,
      );
      const definition = this.#catalog.items.get(grantItem.definition_id);
      if (definition.category === 'weapon') {
        const weapon = definition.weapon;
        const ammo = this.#catalog.items.get(weapon?.ammo_definition_id);
        if (!weapon || ammo?.category !== 'ammunition'
          || !Number.isSafeInteger(weapon.capacity) || weapon.capacity < 1
          || !Number.isSafeInteger(weapon.initial_ammo) || weapon.initial_ammo < 0
          || weapon.initial_ammo > weapon.capacity) {
          throw new Error('starter weapon magazine definition is invalid');
        }
        this.#db.prepare(`INSERT INTO local_weapon_magazines
          (weapon_instance_id, ammo_definition_id, capacity, loaded_rounds, revision)
          VALUES (?, ?, ?, ?, 1)`).run(instanceId, weapon.ammo_definition_id, weapon.capacity, weapon.initial_ammo);
      }
      const existingSlot = slotMap.get(grantItem.slot_id);
      const shouldReplaceLegacy = replaceLegacySlots
        && existingSlot
        && grantItem.definition_id.startsWith('helios.')
        && LEGACY_STARTER_DEFINITION_IDS.has(existingSlot.definition_id);
      if (!existingSlot || shouldReplaceLegacy) {
        slotMap.set(grantItem.slot_id, {
          slot_id: grantItem.slot_id,
          instance_id: instanceId,
          definition_id: grantItem.definition_id,
        });
      }
      committedItems.push({
        slot_id: grantItem.slot_id,
        instance_id: instanceId,
        definition_id: grantItem.definition_id,
        quantity: grantItem.quantity,
        raid_instance_id: originInstanceId,
        provenance,
      });
    }
    const nextSlots = [...slotMap.values()]
      .map(({ slot_id, instance_id }) => ({ slot_id, instance_id }))
      .sort((a, b) => a.slot_id.localeCompare(b.slot_id));
    const slotsChanged = canonical(nextSlots) !== canonical(
      [...originalSlots].sort((a, b) => a.slot_id.localeCompare(b.slot_id)),
    );
    const nextRevision = profile
      ? profile.revision + (slotsChanged ? 1 : 0)
      : 1;
    this.#db.prepare(`INSERT INTO local_profiles(account_id, revision, slots_json)
      VALUES (?, ?, ?)
      ON CONFLICT(account_id) DO UPDATE SET revision = excluded.revision, slots_json = excluded.slots_json`)
      .run(accountId, nextRevision, JSON.stringify(nextSlots));
    return committedItems;
  }

  #readProfile(accountId) {
    const profile = this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
      .get(accountId);
    const stash = this.#db.prepare(`SELECT instance_id, definition_id, quantity, raid_instance_id, provenance_json
      FROM local_inventory WHERE account_id = ? AND location_kind = 'account' ORDER BY instance_id`).all(accountId).map((item) => ({
      instance_id: item.instance_id,
      definition_id: item.definition_id,
      quantity: item.quantity,
      raid_instance_id: item.raid_instance_id,
      provenance: JSON.parse(item.provenance_json),
    }));
    const slots = profile ? JSON.parse(profile.slots_json) : [];
    const loadoutItems = slots.map((slot) => {
      const item = this.#db.prepare(`SELECT instance_id, definition_id, quantity, raid_instance_id,
        location_kind, custody_raid_instance_id, provenance_json
        FROM local_inventory WHERE account_id = ? AND instance_id = ?`).get(accountId, slot.instance_id);
      return item ? {
        ...slot,
        definition_id: item.definition_id,
        quantity: item.quantity,
        raid_instance_id: item.raid_instance_id,
        location: item.location_kind === 'raid'
          ? { kind: 'raid', raid_instance_id: item.custody_raid_instance_id }
          : { kind: item.location_kind },
        provenance: JSON.parse(item.provenance_json),
      } : null;
    }).filter(Boolean);
    return {
      account_id: accountId,
      revision: profile?.revision ?? 0,
      catalog_id: this.#catalog?.catalogId ?? null,
      catalog_version: this.#catalog?.catalogVersion ?? null,
      stash_capacity_slots: this.#effectiveStashCapacity(accountId),
      stash,
      slots,
      loadout_items: loadoutItems,
      supported_slots: this.#catalog?.equipmentSlots ?? [],
    };
  }

  recoverOrphanedLocalRaidCustody(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    return this.#transaction(() => {
      const admissions = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE account_id = ? AND state = 'ADMITTED'
        ORDER BY created_at ASC, raid_instance_id ASC`).all(accountId);
      const recoveredRaidIds = [];
      const recoveredItemIds = [];
      const skippedRaidIds = [];
      const now = new Date().toISOString();

      for (const admission of admissions) {
        const raidInstanceId = admission.raid_instance_id;
        const participantId = admission.participant_id;
        const hasActivity = Boolean(
          this.#db.prepare(`SELECT 1 FROM local_extractions WHERE raid_instance_id = ? AND participant_id = ? LIMIT 1`)
            .get(raidInstanceId, participantId)
          || this.#db.prepare(`SELECT 1 FROM local_losses WHERE raid_instance_id = ? AND participant_id = ? LIMIT 1`)
            .get(raidInstanceId, participantId)
          || this.#db.prepare(`SELECT 1 FROM local_npc_deaths WHERE raid_instance_id = ? LIMIT 1`)
            .get(raidInstanceId)
          || this.#db.prepare(`SELECT 1 FROM local_corpse_claims WHERE raid_instance_id = ? LIMIT 1`)
            .get(raidInstanceId)
          || this.#db.prepare(`SELECT 1 FROM local_world_loot_claims WHERE raid_instance_id = ? LIMIT 1`)
            .get(raidInstanceId)
          || this.#db.prepare(`SELECT 1 FROM local_loot_operations WHERE raid_instance_id = ? LIMIT 1`)
            .get(raidInstanceId)
          || this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE raid_instance_id = ? LIMIT 1`)
            .get(raidInstanceId),
        );
        if (hasActivity) {
          skippedRaidIds.push(raidInstanceId);
          continue;
        }
        const loadoutItems = JSON.parse(admission.loadout_items_json);
        const loadoutIds = new Set(loadoutItems.map((item) => item.instance_id));
        const carriedRows = this.#db.prepare(`SELECT instance_id, definition_id FROM local_inventory
          WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?
          ORDER BY instance_id`).all(accountId, raidInstanceId);
        if (carriedRows.some((row) => !loadoutIds.has(row.instance_id))) {
          skippedRaidIds.push(raidInstanceId);
          continue;
        }

        this.#db.prepare(`UPDATE local_inventory
          SET location_kind = 'account', custody_raid_instance_id = NULL
          WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?`)
          .run(accountId, raidInstanceId);
        this.#db.prepare(`UPDATE local_admissions SET state = 'LOST'
          WHERE raid_instance_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
          .run(raidInstanceId, participantId);

        const recoveredSet = new Set(carriedRows.map((row) => row.instance_id));
        const profile = this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
          .get(accountId);
        const existingSlots = profile ? JSON.parse(profile.slots_json) : [];
        const usedSlotIds = new Set(existingSlots.map((slot) => slot.slot_id));
        const usedInstanceIds = new Set(existingSlots.map((slot) => slot.instance_id));
        const mergedSlots = [...existingSlots];
        for (const item of loadoutItems) {
          if (!recoveredSet.has(item.instance_id) || !item.slot_id) continue;
          if (usedSlotIds.has(item.slot_id) || usedInstanceIds.has(item.instance_id)) continue;
          const supportedSlot = this.#catalog?.equipmentSlots.find((entry) => entry.slot_id === item.slot_id);
          if (this.#catalog && (!supportedSlot
            || !supportedSlot.allowed_definition_ids.includes(item.definition_id))) {
            continue;
          }
          mergedSlots.push({ slot_id: item.slot_id, instance_id: item.instance_id });
          usedSlotIds.add(item.slot_id);
          usedInstanceIds.add(item.instance_id);
        }
        mergedSlots.sort((a, b) => a.slot_id.localeCompare(b.slot_id));
        const nextRevision = (profile?.revision ?? 0) + 1;
        this.#db.prepare(`INSERT INTO local_profiles(account_id, revision, slots_json)
          VALUES (?, ?, ?)
          ON CONFLICT(account_id) DO UPDATE SET revision = excluded.revision, slots_json = excluded.slots_json`)
          .run(accountId, nextRevision, JSON.stringify(mergedSlots));
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('ORPHANED_RAID_CUSTODY_RECOVERED', ?, ?, ?)`)
          .run(accountId, raidInstanceId, now);

        recoveredRaidIds.push(raidInstanceId);
        for (const row of carriedRows) recoveredItemIds.push(row.instance_id);
      }

      return {
        ok: true,
        recovered: recoveredRaidIds.length > 0,
        recovered_raid_instance_ids: recoveredRaidIds,
        recovered_item_ids: recoveredItemIds,
        skipped_raid_instance_ids: skippedRaidIds,
      };
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  ensureEmergencyResupply(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    if (!this.#catalog) return { ok: true, issued: false, reason: 'NO_CATALOG', items: [] };
    const grantItems = this.#resolveValidatedStarterItems();
    if (!grantItems) return { ok: false, code: 'STARTER_GRANT_INVALID' };
    return this.#transaction(() => {
      if (this.#hasPendingAmmoOrShotOperations()) {
        return { ok: true, issued: false, reason: 'PENDING_OPERATIONS', items: [] };
      }
      if (this.#hasActiveRaidCustody(accountId)) {
        return { ok: true, issued: false, reason: 'ACTIVE_RAID_CUSTODY', items: [] };
      }
      if (this.#hasWeaponInAccountOrSlots(accountId)) {
        return { ok: true, issued: false, reason: 'WEAPON_PRESENT', items: [] };
      }
      const occupiedSlots = this.#db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
        WHERE account_id = ? AND location_kind = 'account'`).get(accountId).count;
      const capacity = this.#effectiveStashCapacity(accountId) ?? this.#catalog.stashCapacitySlots;
      const availableSlots = capacity - occupiedSlots;
      if (availableSlots <= 0) {
        return { ok: true, issued: false, reason: 'STASH_FULL', items: [] };
      }
      let itemsToGrant = grantItems;
      if (grantItems.length > availableSlots) {
        const prioritized = [...grantItems].sort((a, b) => {
          const catA = this.#catalog.items.get(a.definition_id)?.category;
          const catB = this.#catalog.items.get(b.definition_id)?.category;
          const rank = (cat) => (cat === 'weapon' ? 0 : cat === 'ammunition' ? 1 : 2);
          return rank(catA) - rank(catB);
        });
        itemsToGrant = prioritized.slice(0, availableSlots);
      }
      const createdAt = new Date().toISOString();
      const originInstanceId = randomUUID().replaceAll('-', '').toLowerCase();
      const committedItems = this.#commitStarterKitItems(accountId, itemsToGrant, {
        originInstanceId,
        createdAt,
        replaceLegacySlots: true,
      });
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('EMERGENCY_RESUPPLY_COMMITTED', ?, ?, ?)`).run(accountId, originInstanceId, createdAt);
      return {
        ok: true,
        issued: true,
        origin_instance_id: originInstanceId,
        items: committedItems,
      };
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  getProfile(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    if (this.#catalog && !this.#db.isTransaction) {
      const initialized = Boolean(
        this.#db.prepare('SELECT 1 FROM local_starter_grants WHERE account_id = ? LIMIT 1').get(accountId)
        || this.#db.prepare(`SELECT 1 FROM local_inventory WHERE account_id = ? AND location_kind = 'lost' LIMIT 1`).get(accountId),
      );
      if (initialized && !this.#hasActiveRaidCustody(accountId) && !this.#hasWeaponInAccountOrSlots(accountId)) {
        this.ensureEmergencyResupply(accountId);
      }
    }
    return this.#readProfile(accountId);
  }

  runBetaRead(callback) {
    this.#assertOpen();
    if (typeof callback !== 'function') throw new TypeError('beta read callback is required');
    return callback(this.#db);
  }

  runBetaTransaction(callback) {
    this.#assertOpen();
    if (typeof callback !== 'function') throw new TypeError('beta transaction callback is required');
    if (this.#db.isTransaction) return callback(this.#db);
    this.#db.exec('BEGIN IMMEDIATE');
    try {
      this.#assertOpen();
      const result = callback(this.#db);
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      try { this.#db.exec('ROLLBACK'); } catch {}
      throw error;
    }
  }

  saveLoadout(accountId, expectedRevision, slots) {
    requireId(accountId, 'account id');
    if (!Number.isSafeInteger(expectedRevision) || expectedRevision < 0) {
      throw new TypeError('expected_revision is invalid');
    }
    const normalized = normalizeSlots(slots);
    return this.#transaction(() => {
      const profile = this.#db.prepare('SELECT revision FROM local_profiles WHERE account_id = ?')
        .get(accountId);
      const currentRevision = profile?.revision ?? 0;
      if (currentRevision !== expectedRevision) {
        return { ok: false, code: 'STALE_PROFILE_REVISION', current_revision: currentRevision };
      }
      if (currentRevision >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'PROFILE_REVISION_EXHAUSTED', current_revision: currentRevision };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_admissions
        WHERE account_id = ? AND state = 'ADMITTED' LIMIT 1`).get(accountId)) {
        return { ok: false, code: 'PARTICIPANT_IN_RAID' };
      }
      for (const slot of normalized) {
        const item = this.#db.prepare(`SELECT account_id, definition_id, location_kind
          FROM local_inventory WHERE instance_id = ?`)
          .get(slot.instance_id);
        if (!item || item.account_id !== accountId || item.location_kind !== 'account') {
          return { ok: false, code: 'ITEM_NOT_OWNED', instance_id: slot.instance_id };
        }
        const supportedSlot = this.#catalog?.equipmentSlots.find((entry) => entry.slot_id === slot.slot_id);
        if (this.#catalog && (!supportedSlot
          || !supportedSlot.allowed_definition_ids.includes(item.definition_id))) {
          return { ok: false, code: 'UNSUPPORTED_LOADOUT_ITEM', instance_id: slot.instance_id };
        }
      }
      const nextRevision = currentRevision + 1;
      this.#db.prepare(`INSERT INTO local_profiles(account_id, revision, slots_json)
        VALUES (?, ?, ?)
        ON CONFLICT(account_id) DO UPDATE SET revision = excluded.revision, slots_json = excluded.slots_json`)
        .run(accountId, nextRevision, JSON.stringify(normalized));
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('LOADOUT_SAVED', ?, ?, ?)`).run(accountId, String(nextRevision), new Date().toISOString());
      return { ok: true, ...this.#readProfile(accountId) };
    });
  }

  recordAdmission(binding) {
    this.#assertOpen();
    const required = ['raid_id', 'raid_instance_id', 'participant_id', 'idempotency_key',
      'account_id', 'character_id', 'admission_id', 'map_id', 'map_package'];
    const catalogKeys = [...required, 'catalog_id', 'catalog_version'];
    const hasCatalog = isRecord(binding) && Object.keys(binding).length === catalogKeys.length
      && catalogKeys.every((key) => Object.hasOwn(binding, key));
    if (!isRecord(binding) || (!hasCatalog && Object.keys(binding).length !== required.length)
      || Object.keys(binding).some((key) => !catalogKeys.includes(key))
      || required.filter((key) => key !== 'map_package').some((key) => !validId(binding[key]))
      || !validItemInstanceId(binding.raid_instance_id)
      || typeof binding.map_package !== 'string' || !MAP_PACKAGE.test(binding.map_package)
      || (hasCatalog && (!validId(binding.catalog_id)
        || !/^\d+\.\d+\.\d+$/.test(binding.catalog_version)))
      || (this.#catalog && (!hasCatalog
        || binding.catalog_id !== this.#catalog.catalogId
        || binding.catalog_version !== this.#catalog.catalogVersion))) {
      throw new TypeError('trusted admission binding is invalid');
    }
    return this.#transaction(() => {
      const byKey = this.#db.prepare('SELECT * FROM local_admissions WHERE idempotency_key = ?')
        .get(binding.idempotency_key);
      if (byKey) {
        const same = byKey.raid_id === binding.raid_id && byKey.account_id === binding.account_id
          && byKey.character_id === binding.character_id
          && byKey.catalog_id === (binding.catalog_id ?? null)
          && byKey.catalog_version === (binding.catalog_version ?? null);
        if (!same) return { ok: false, code: 'ADMISSION_IDEMPOTENCY_CONFLICT' };
        if (byKey.state === 'ADMITTED' && this.#needsMagazineAuthority(JSON.parse(byKey.loadout_items_json))) {
          return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
        }
        return {
          ok: true,
          replayed: true,
          ...this.#publicAdmission(byKey),
        };
      }
      const existing = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE raid_instance_id = ? AND participant_id = ?`).get(binding.raid_instance_id, binding.participant_id);
      if (existing) {
        return { ok: false, code: 'ADMISSION_CONFLICT' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_admissions
        WHERE account_id = ? AND state = 'ADMITTED' LIMIT 1`).get(binding.account_id)) {
        return { ok: false, code: 'PARTICIPANT_ALREADY_IN_RAID' };
      }
      const profile = this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
        .get(binding.account_id);
      const slots = profile ? JSON.parse(profile.slots_json) : [];
      const loadoutItems = [];
      for (const slot of slots) {
        const item = this.#db.prepare(`SELECT instance_id, account_id, definition_id, quantity,
          raid_instance_id, provenance_json, location_kind
          FROM local_inventory WHERE instance_id = ?`).get(slot.instance_id);
        if (!item || item.account_id !== binding.account_id || item.location_kind !== 'account') {
          return { ok: false, code: 'LOADOUT_ITEM_UNAVAILABLE', instance_id: slot.instance_id };
        }
        const supportedSlot = this.#catalog?.equipmentSlots.find((entry) => entry.slot_id === slot.slot_id);
        if (this.#catalog && (!supportedSlot
          || !supportedSlot.allowed_definition_ids.includes(item.definition_id))) {
          return { ok: false, code: 'UNSUPPORTED_LOADOUT_ITEM', instance_id: slot.instance_id };
        }
        loadoutItems.push({
          slot_id: slot.slot_id,
          instance_id: item.instance_id,
          definition_id: item.definition_id,
          quantity: item.quantity,
          raid_instance_id: item.raid_instance_id,
          provenance: JSON.parse(item.provenance_json),
        });
      }
      if (this.#needsMagazineAuthority(loadoutItems, { allowStarterInit: true })) {
        return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
      }
      if (loadoutItems.length && (profile?.revision ?? 0) >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'PROFILE_REVISION_EXHAUSTED' };
      }
      for (const item of loadoutItems) {
        const definition = this.#catalog?.items.get(item.definition_id);
        if (definition?.category === 'weapon' && this.#isValidWeaponDefinition(definition)
          && item.provenance?.source === 'StarterGrant'
          && !this.#db.prepare('SELECT 1 FROM local_weapon_magazines WHERE weapon_instance_id = ?')
            .get(item.instance_id)) {
          this.#db.prepare(`INSERT INTO local_weapon_magazines
            (weapon_instance_id, ammo_definition_id, capacity, loaded_rounds, revision)
            VALUES (?, ?, ?, ?, 1)`).run(
            item.instance_id, definition.weapon.ammo_definition_id,
            definition.weapon.capacity, definition.weapon.initial_ammo,
          );
        }
      }
      const createdAt = new Date().toISOString();
      this.#db.prepare(`INSERT INTO local_admissions(
        raid_instance_id, participant_id, raid_id, idempotency_key, account_id, character_id,
        admission_id, map_id, map_package, catalog_id, catalog_version,
        loadout_items_json, state, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'ADMITTED', ?)`).run(
        binding.raid_instance_id, binding.participant_id, binding.raid_id, binding.idempotency_key,
        binding.account_id, binding.character_id, binding.admission_id, binding.map_id,
        binding.map_package, binding.catalog_id ?? null, binding.catalog_version ?? null,
        JSON.stringify(loadoutItems), createdAt,
      );
      for (const item of loadoutItems) {
        this.#db.prepare(`UPDATE local_inventory SET location_kind = 'raid', custody_raid_instance_id = ?
          WHERE instance_id = ? AND account_id = ? AND location_kind = 'account'`)
          .run(binding.raid_instance_id, item.instance_id, binding.account_id);
      }
      if (loadoutItems.length) {
        this.#db.prepare('UPDATE local_profiles SET revision = revision + 1 WHERE account_id = ?')
          .run(binding.account_id);
      }
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('RAID_ADMITTED', ?, ?, ?)`).run(binding.account_id, binding.raid_instance_id, createdAt);
      const saved = this.#db.prepare('SELECT * FROM local_admissions WHERE idempotency_key = ?')
        .get(binding.idempotency_key);
      return { ok: true, replayed: false, ...this.#publicAdmission(saved) };
    });
  }

  #publicAdmission(row) {
    const loadoutItems = JSON.parse(row.loadout_items_json);
    return {
      raid_id: row.raid_id,
      raid_instance_id: row.raid_instance_id,
      participant_id: row.participant_id,
      idempotency_key: row.idempotency_key,
      account_id: row.account_id,
      character_id: row.character_id,
      admission_id: row.admission_id,
      map_id: row.map_id,
      map_package: row.map_package,
      catalog_id: row.catalog_id ?? null,
      catalog_version: row.catalog_version ?? null,
      state: row.state,
      loadout_items: loadoutItems,
      weapon_state_verified: !this.#needsMagazineAuthority(loadoutItems),
      magazines: this.#weaponMagazinesForItems(loadoutItems),
    };
  }

  getAdmissionByIdempotency(accountId, idempotencyKey) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    requireId(idempotencyKey, 'idempotency key');
    const row = this.#db.prepare('SELECT * FROM local_admissions WHERE idempotency_key = ?')
      .get(idempotencyKey);
    if (!row) return null;
    if (row.account_id !== accountId) return { ok: false, code: 'ADMISSION_IDEMPOTENCY_CONFLICT' };
    if (row.state === 'ADMITTED' && this.#needsMagazineAuthority(JSON.parse(row.loadout_items_json))) {
      return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
    }
    return { ok: true, ...this.#publicAdmission(row) };
  }

  getActiveAdmission({ principal, raidId = null }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || (raidId !== null && !validId(raidId))) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const row = this.#db.prepare(`SELECT * FROM local_admissions
      WHERE account_id = ? AND character_id = ? AND state = 'ADMITTED'
      ORDER BY created_at DESC LIMIT 1`).get(principal.accountId, principal.characterId);
    if (!row) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
    if (raidId !== null && row.raid_id !== raidId) {
      return { ok: false, code: 'ACTIVE_ADMISSION_EXISTS' };
    }
    if (this.#needsMagazineAuthority(JSON.parse(row.loadout_items_json))) {
      return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
    }
    return { ok: true, ...this.#publicAdmission(row) };
  }

  getCurrentRaidInventory({ principal, raidId }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const admission = this.#db.prepare(`SELECT * FROM local_admissions
      WHERE raid_id = ? AND account_id = ? AND character_id = ? AND state = 'ADMITTED'`)
      .get(raidId, principal.accountId, principal.characterId);
    if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
    const rows = this.#db.prepare(`SELECT instance_id, definition_id, quantity,
      raid_instance_id, provenance_json FROM local_inventory
      WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?
      ORDER BY instance_id`).all(principal.accountId, admission.raid_instance_id);
    if (this.#needsMagazineAuthority(JSON.parse(admission.loadout_items_json))
      || this.#needsMagazineAuthority(rows)) {
      return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
    }
    const items = rows.map((row) => {
      const provenance = JSON.parse(row.provenance_json);
      return {
        schemaVersion: 1,
        instanceId: row.instance_id,
        definitionId: row.definition_id,
        quantity: row.quantity,
        provenance: {
          raidInstanceId: provenance.raidInstanceId ?? row.raid_instance_id,
          source: provenance.source ?? 'Unknown',
          transferHistory: provenance.transferHistory ?? [],
        },
      };
    });
    return {
      ok: true,
      raid_id: admission.raid_id,
      raid_instance_id: admission.raid_instance_id,
      participant_id: admission.participant_id,
      admission_id: admission.admission_id,
      catalog_id: admission.catalog_id ?? null,
      catalog_version: admission.catalog_version ?? null,
      items,
    };
  }

  #ammoAdmission(principal, raidId, raidInstanceId, participantId, activeOnly = true) {
    if (!this.#session || !isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validItemInstanceId(raidInstanceId) || !validId(participantId)) return null;
    return this.#db.prepare(`SELECT * FROM local_admissions
      WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
        AND account_id = ? AND character_id = ? ${activeOnly ? "AND state = 'ADMITTED'" : ''}`)
      .get(raidId, raidInstanceId, participantId, principal.accountId, principal.characterId) ?? null;
  }

  #ammoSnapshot(admission) {
    const items = this.#db.prepare(`SELECT instance_id, definition_id, quantity, raid_instance_id, provenance_json
      FROM local_inventory WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?
      ORDER BY instance_id`).all(admission.account_id, admission.raid_instance_id).map((row) => ({
      instance_id: row.instance_id, definition_id: row.definition_id, quantity: row.quantity,
      raid_instance_id: row.raid_instance_id, provenance: JSON.parse(row.provenance_json),
    }));
    const magazines = [];
    for (const item of items) {
      const definition = this.#catalog?.items.get(item.definition_id);
      if (!definition || (!NON_WEAPON_ITEM_CATEGORIES.has(definition.category) && definition.category !== 'weapon')) return null;
      if (definition.category === 'weapon' || definition.weapon != null) {
        const mag = this.#db.prepare(`SELECT weapon_instance_id, ammo_definition_id, capacity, loaded_rounds, revision
          FROM local_weapon_magazines WHERE weapon_instance_id = ?`).get(item.instance_id);
        if (!mag || !definition.weapon || mag.ammo_definition_id !== definition.weapon.ammo_definition_id
          || mag.capacity !== definition.weapon.capacity) return null;
        magazines.push({ ...mag });
      }
    }
    const pending = this.#db.prepare(`SELECT operation_id, effect_id FROM local_ammo_operations
      WHERE raid_instance_id = ? AND participant_id = ? AND effect_status = 'PENDING'
        AND NOT EXISTS (SELECT 1 FROM local_shot_effect_completions c
          WHERE c.operation_id = local_ammo_operations.operation_id)
      ORDER BY operation_id`).all(admission.raid_instance_id, admission.participant_id);
    const pendingLoot = this.#db.prepare(`SELECT operation_id FROM local_loot_operations
      WHERE raid_instance_id = ? AND participant_id = ? AND (status = 'Pending' OR mutation_applied = 0)
      ORDER BY operation_id`).all(admission.raid_instance_id, admission.participant_id);
    const pendingProjections = this.#db.prepare(`SELECT operation_id FROM local_ammo_operations
      WHERE raid_instance_id = ? AND participant_id = ? AND projection_status = 'PENDING'
      ORDER BY operation_id`).all(admission.raid_instance_id, admission.participant_id);
    return {
      raid_id: admission.raid_id, raid_instance_id: admission.raid_instance_id,
      participant_id: admission.participant_id, account_id: admission.account_id,
      character_id: admission.character_id, lease_epoch: this.#session.epoch,
      custody_revision: this.#db.prepare('SELECT revision FROM local_custody_clock WHERE singleton = 1').get().revision,
      items, magazines, pending_effects: pending.map((row) => ({ ...row })),
      pending_loot_operations: pendingLoot.map((row) => row.operation_id),
      pending_ammo_projections: pendingProjections.map((row) => row.operation_id),
    };
  }

  getFencedAmmoSnapshot({ principal, raidId, raidInstanceId, participantId }) {
    return this.#transaction(() => {
      const admission = this.#ammoAdmission(principal, raidId, raidInstanceId, participantId);
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      const snapshot = this.#ammoSnapshot(admission);
      return snapshot ? { ok: true, snapshot, snapshot_digest: digest(snapshot) }
        : { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  getAmmoOperations({ principal, raidId, raidInstanceId, participantId, operationId = null }) {
    if (operationId !== null && !validItemInstanceId(operationId)) throw new TypeError('invalid ammo operation id');
    return this.#transaction(() => {
      const admission = this.#ammoAdmission(principal, raidId, raidInstanceId, participantId, false);
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      const rows = this.#db.prepare(`SELECT operation_id, request_json, receipt_json, projection_status,
        acknowledged_epoch, acknowledged_revision, acknowledged_digest, acknowledgement_json,
        (SELECT completion_json FROM local_shot_effect_completions c
          WHERE c.operation_id = local_ammo_operations.operation_id) AS completion_json FROM local_ammo_operations
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ? AND account_id = ?
        ORDER BY created_at, operation_id`).all(raidId, raidInstanceId, participantId, principal.accountId);
      const operations = rows.filter((row) => operationId === null || row.operation_id === operationId)
        .map((row) => ({
          request: JSON.parse(row.request_json), receipt: JSON.parse(row.receipt_json),
          projection_status: row.projection_status, acknowledged_epoch: row.acknowledged_epoch,
          acknowledged_revision: row.acknowledged_revision, acknowledged_digest: row.acknowledged_digest,
          acknowledgement: row.acknowledgement_json ? JSON.parse(row.acknowledgement_json) : null,
          effect_completion: row.completion_json ? JSON.parse(row.completion_json) : null,
        }));
      if (operationId !== null) return operations.length
        ? { ok: true, state: operations[0].receipt.status, ...operations[0] }
        : { ok: true, state: 'UNKNOWN' };
      return { ok: true, operations };
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  getPendingShotEffects({ principal, after = null }) {
    if (after !== null && !validItemInstanceId(after)) throw new TypeError('invalid pending-effect cursor');
    return this.#transaction(() => {
      if (!this.#session || !isRecord(principal) || principal.kind !== 'local_listen_server'
        || !validId(principal.accountId) || !validId(principal.characterId)) {
        return { ok: false, code: 'LOCAL_LEASE_FENCED' };
      }
      const rows = this.#db.prepare(`SELECT o.raid_id, o.raid_instance_id, o.participant_id,
        o.operation_id, o.effect_id, o.payload_digest, o.projection_status
        FROM local_ammo_operations o
        JOIN local_admissions a ON a.raid_id = o.raid_id AND a.raid_instance_id = o.raid_instance_id
          AND a.participant_id = o.participant_id AND a.account_id = o.account_id
        WHERE o.account_id = ? AND a.character_id = ? AND o.effect_status = 'PENDING'
          AND o.operation_id > ? AND NOT EXISTS
            (SELECT 1 FROM local_shot_effect_completions c WHERE c.operation_id = o.operation_id)
        ORDER BY o.operation_id LIMIT ?`).all(
        principal.accountId, principal.characterId, after ?? '', PENDING_EFFECT_PAGE_SIZE + 1,
      );
      const hasMore = rows.length > PENDING_EFFECT_PAGE_SIZE;
      const effects = rows.slice(0, PENDING_EFFECT_PAGE_SIZE).map((row) => ({ ...row }));
      return {
        ok: true, lease_epoch: this.#session.epoch, effects,
        next_cursor: hasMore ? effects.at(-1).operation_id : null,
      };
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  #verifyLocalCombatProjection(proof, operation, request) {
    const projection = proof.local_projection;
    const keys = ['schema_version', 'lease_epoch', 'projection_id', 'recovery_digest'];
    if (!isRecord(projection) || Object.keys(projection).length !== keys.length
      || keys.some((key) => !own(projection, key)) || projection.schema_version !== 1
      || projection.lease_epoch !== request.lease_epoch || !validId(projection.projection_id)
      || !/^[0-9a-f]{64}$/.test(projection.recovery_digest ?? '') || proof.commit_id !== request.effect_id) return false;
    const tables = this.#db.prepare(`SELECT name FROM sqlite_master WHERE type = 'table'
      AND name IN ('local_combat_effects', 'local_combat_targets', 'local_combat_deaths',
        'local_combat_projection_receipts')`).all();
    if (tables.length !== 4) return false;
    const row = this.#db.prepare(`SELECT binding_json, evidence_json, result_json,
      (SELECT death_json FROM local_combat_deaths d WHERE d.operation_id = e.operation_id) AS death_json
      FROM local_combat_effects e WHERE e.operation_id = ? AND e.effect_id = ?`)
      .get(request.operation_id, request.effect_id);
    const saved = this.#db.prepare(`SELECT receipt_json FROM local_combat_projection_receipts
      WHERE operation_id = ? AND lease_epoch = ? AND projection_id = ? AND recovery_digest = ?`)
      .get(request.operation_id, request.lease_epoch, projection.projection_id, projection.recovery_digest);
    if (!row || !saved) return false;
    const binding = JSON.parse(row.binding_json);
    const evidence = JSON.parse(row.evidence_json);
    const result = JSON.parse(row.result_json);
    const death = row.death_json ? JSON.parse(row.death_json) : null;
    const receipt = JSON.parse(saved.receipt_json);
    const receiptKeys = ['schema_version', 'status', 'operation_id', 'effect_id', 'raid_instance_id',
      'shot_digest', 'recovery_digest', 'lease_epoch', 'projection_id', 'projection_digest', 'high_water_revision'];
    if (!isRecord(receipt) || Object.keys(receipt).length !== receiptKeys.length
      || receiptKeys.some((key) => !own(receipt, key))
      || canonical(binding) !== canonical(proof.binding) || receipt.schema_version !== 1
      || receipt.status !== 'COMMITTED' || receipt.operation_id !== request.operation_id
      || receipt.effect_id !== request.effect_id || receipt.raid_instance_id !== request.raid_instance_id
      || receipt.lease_epoch !== request.lease_epoch || receipt.projection_id !== projection.projection_id
      || receipt.recovery_digest !== projection.recovery_digest || !validId(receipt.projection_id)
      || !/^[0-9a-f]{64}$/.test(receipt.projection_digest ?? '')
      || !Number.isSafeInteger(receipt.high_water_revision) || receipt.high_water_revision < 1) return false;
    let target = null;
    if (result.target_id !== null) {
      const current = this.#db.prepare(`SELECT * FROM local_combat_targets
        WHERE raid_instance_id = ? AND target_id = ?`).get(request.raid_instance_id, result.target_id);
      if (!current) return false;
      target = { raid_instance_id: request.raid_instance_id, target_id: result.target_id,
        entity_kind: current.entity_kind, baseline: JSON.parse(current.baseline_json),
        health: current.health, revision: current.revision };
    }
    const shotDigest = digest({ binding, evidence, result, death });
    const recovery = { binding, operation: JSON.parse(operation.request_json), evidence, result, death, target };
    return shotDigest === proof.commit_digest && receipt.shot_digest === shotDigest
      && digest(recovery) === projection.recovery_digest;
  }

  async completeShotEffect({ principal, raidId, request }) {
    request = normalizeShotCompletionRequest(request);
    const inspect = () => {
      const admission = this.#ammoAdmission(principal, raidId, request.raid_instance_id, request.participant_id, false);
      if (!admission) return { error: 'ADMISSION_NOT_FOUND' };
      if (request.lease_epoch !== this.#session.epoch) return { error: 'LOCAL_LEASE_FENCED' };
      const operation = this.#db.prepare(`SELECT * FROM local_ammo_operations
        WHERE operation_id = ? AND raid_id = ? AND raid_instance_id = ?
          AND participant_id = ? AND account_id = ?`).get(
        request.operation_id, raidId, request.raid_instance_id, request.participant_id, principal.accountId,
      );
      if (!operation || operation.status !== 'COMMITTED' || operation.effect_status !== 'PENDING'
        || operation.effect_id !== request.effect_id || operation.payload_digest !== request.payload_digest) {
        return { error: 'IDEMPOTENCY_KEY_CONFLICT' };
      }
      const existing = this.#db.prepare('SELECT completion_json FROM local_shot_effect_completions WHERE operation_id = ?')
        .get(request.operation_id);
      if (existing) return { completion: JSON.parse(existing.completion_json) };
      if (admission.state !== 'ADMITTED') return { error: 'ADMISSION_ALREADY_FINALIZED' };
      const operationRequest = JSON.parse(operation.request_json);
      return { binding: {
        raid_id: raidId, raid_instance_id: request.raid_instance_id, participant_id: request.participant_id,
        account_id: principal.accountId, character_id: principal.characterId,
        operation_id: request.operation_id, effect_id: request.effect_id,
        weapon_instance_id: operation.weapon_instance_id, payload_digest: operation.payload_digest,
        effect_payload_digest: digest(operationRequest.effect.payload),
        operation_lease_epoch: operationRequest.lease_epoch,
      }, operationRequest };
    };
    const read = () => this.#transaction(inspect, { allowPendingShot: true, allowPendingProjection: true });
    const initial = read();
    if (initial.error) return { ok: false, code: initial.error };
    if (initial.completion) return { ...initial.completion, replayed: true };
    if (!this.#combatReceiver) return { ok: false, code: 'COMBAT_RECEIVER_UNAVAILABLE' };
    let proof = await this.#combatReceiver.verifyCommittedEffect({
      binding: structuredClone(initial.binding), operation: structuredClone(initial.operationRequest),
      recovery_lease_epoch: request.lease_epoch,
    });
    const proofKeys = ['schema_version', 'status', 'binding', 'commit_id', 'commit_digest',
      ...(proof?.schema_version === 2 ? ['local_projection'] : [])];
    if (!isRecord(proof) || Object.keys(proof).length !== proofKeys.length
      || proofKeys.some((key) => !own(proof, key)) || ![1, 2].includes(proof.schema_version)
      || proof.status !== 'COMMITTED' || !isRecord(proof.binding)
      || canonical(proof.binding) !== canonical(initial.binding) || !validId(proof.commit_id)
      || !/^[0-9a-f]{64}$/.test(proof.commit_digest ?? '')) {
      return { ok: false, code: 'COMBAT_RECEIPT_UNVERIFIED' };
    }
    proof = structuredClone(proof);
    return this.#transaction(() => {
      const current = inspect();
      if (current.error) return { ok: false, code: current.error };
      if (current.completion) return { ...current.completion, replayed: true };
      if (canonical(current.binding) !== canonical(initial.binding)) {
        return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
      }
      if (proof.schema_version === 2) {
        const operation = this.#db.prepare('SELECT * FROM local_ammo_operations WHERE operation_id = ?')
          .get(request.operation_id);
        if (!operation || !this.#verifyLocalCombatProjection(proof, operation, request)) {
          return { ok: false, code: 'COMBAT_RECEIPT_UNVERIFIED' };
        }
      }
      if (this.#db.prepare('SELECT 1 FROM local_shot_effect_completions WHERE commit_id = ?').get(proof.commit_id)) {
        return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
      }
      const completion = {
        ok: true, status: 'COMPLETED', operation_id: request.operation_id, effect_id: request.effect_id,
        payload_digest: request.payload_digest, commit_id: proof.commit_id, commit_digest: proof.commit_digest,
        lease_epoch: request.lease_epoch, replayed: false,
      };
      this.#db.prepare(`INSERT INTO local_shot_effect_completions
        (operation_id, effect_id, commit_id, proof_json, completion_json) VALUES (?, ?, ?, ?, ?)`)
        .run(request.operation_id, request.effect_id, proof.commit_id, JSON.stringify(proof), JSON.stringify(completion));
      return completion;
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  submitAmmoOperation({ principal, raidId, request: input }) {
    const request = normalizeAmmoOperation(input);
    const fingerprint = digest({ raid_id: raidId, account_id: principal?.accountId,
      character_id: principal?.characterId, request });
    return this.#transaction(() => {
      const admission = this.#ammoAdmission(principal, raidId, request.raid_instance_id, request.participant_id, false);
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      const previous = this.#db.prepare('SELECT * FROM local_ammo_operations WHERE operation_id = ?').get(request.operation_id);
      if (previous) {
        if (previous.payload_digest !== fingerprint) return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
        return { ...JSON.parse(previous.receipt_json), replayed: true };
      }
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      if (request.lease_epoch !== this.#session.epoch) return { ok: false, code: 'LOCAL_LEASE_FENCED' };
      if (this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE effect_status = 'PENDING'
        AND NOT EXISTS (SELECT 1 FROM local_shot_effect_completions c
          WHERE c.operation_id = local_ammo_operations.operation_id) LIMIT 1`).get()) {
        return { ok: false, code: 'PENDING_SHOT_EFFECT' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE projection_status = 'PENDING' LIMIT 1`).get()) {
        return { ok: false, code: 'AMMO_PROJECTION_PENDING' };
      }
      const before = this.#ammoSnapshot(admission);
      if (!before) return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
      if (before.pending_loot_operations.length) return { ok: false, code: 'LOOT_OPERATION_PENDING' };
      const weapon = before.items.find((item) => item.instance_id === request.weapon_instance_id);
      const magazine = before.magazines.find((entry) => entry.weapon_instance_id === request.weapon_instance_id);
      let reason = null;
      if (!weapon || !magazine) reason = 'WEAPON_NOT_IN_CUSTODY';
      else if (request.expected_custody_revision !== before.custody_revision) reason = 'STALE_CUSTODY_REVISION';
      else if (request.expected_magazine_revision !== magazine.revision) reason = 'STALE_MAGAZINE_REVISION';
      else if (request.kind === 'FIRE' && magazine.loaded_rounds < 1) reason = 'MAGAZINE_EMPTY';
      else if (request.kind === 'RELOAD' && magazine.loaded_rounds + request.rounds > magazine.capacity) reason = 'MAGAZINE_CAPACITY_EXCEEDED';
      if (!reason && request.kind === 'RELOAD') {
        for (const debit of request.debits) {
          const item = before.items.find((entry) => entry.instance_id === debit.instance_id);
          if (!item || item.definition_id !== debit.definition_id || item.definition_id !== magazine.ammo_definition_id
            || item.quantity !== debit.expected_quantity || debit.quantity > item.quantity) {
            reason = 'AMMUNITION_PREIMAGE_MISMATCH';
            break;
          }
        }
      }
      if (!reason && request.kind === 'FIRE'
        && this.#db.prepare('SELECT 1 FROM local_ammo_operations WHERE effect_id = ?').get(request.effect.effect_id)) {
        reason = 'EFFECT_ID_CONFLICT';
      }
      if (before.custody_revision >= Number.MAX_SAFE_INTEGER
        || (!reason && magazine.revision >= Number.MAX_SAFE_INTEGER)) {
        return { ok: false, code: 'CUSTODY_REVISION_EXHAUSTED' };
      }
      if (!reason) {
        if (request.kind === 'RELOAD') {
          for (const debit of request.debits) {
            if (debit.quantity === debit.expected_quantity) {
              this.#db.prepare(`UPDATE local_inventory SET location_kind = 'lost', custody_raid_instance_id = NULL
                WHERE instance_id = ?`).run(debit.instance_id);
            } else {
              this.#db.prepare('UPDATE local_inventory SET quantity = quantity - ? WHERE instance_id = ?')
                .run(debit.quantity, debit.instance_id);
            }
          }
        }
        this.#db.prepare(`UPDATE local_weapon_magazines
          SET loaded_rounds = loaded_rounds + ?, revision = revision + 1 WHERE weapon_instance_id = ?`)
          .run(request.kind === 'RELOAD' ? request.rounds : -1, request.weapon_instance_id);
      }
      this.#db.prepare('UPDATE local_custody_clock SET revision = revision + 1 WHERE singleton = 1').run();
      const after = this.#ammoSnapshot(admission);
      if (!reason && request.kind === 'FIRE') {
        after.pending_effects.push({ operation_id: request.operation_id, effect_id: request.effect.effect_id });
      }
      after.pending_ammo_projections.push(request.operation_id);
      const receipt = {
        ok: true, status: reason ? 'NOT_COMMITTED' : 'COMMITTED', reason,
        operation_id: request.operation_id, payload_digest: fingerprint, replayed: false,
        lease_epoch: request.lease_epoch, raid_instance_id: request.raid_instance_id,
        participant_id: request.participant_id, weapon_instance_id: request.weapon_instance_id,
        kind: request.kind, committed_rounds: reason ? 0 : request.rounds,
        effect_status: !reason && request.kind === 'FIRE' ? 'PENDING' : 'NONE',
        snapshot: after, snapshot_digest: digest(after),
      };
      this.#db.prepare(`INSERT INTO local_ammo_operations(
        operation_id, payload_digest, raid_id, raid_instance_id, participant_id, account_id,
        weapon_instance_id, status, effect_status, effect_id, request_json, receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
        request.operation_id, fingerprint, raidId, request.raid_instance_id, request.participant_id,
        principal.accountId, request.weapon_instance_id, receipt.status, receipt.effect_status,
        receipt.effect_status === 'PENDING' ? request.effect.effect_id : null,
        JSON.stringify(request), JSON.stringify(receipt), new Date().toISOString(),
      );
      return receipt;
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  acknowledgeAmmoProjection({ principal, raidId, request }) {
    const keys = ['schema_version', 'operation_id', 'raid_instance_id', 'participant_id',
      'lease_epoch', 'payload_digest', 'expected_custody_revision', 'snapshot_digest'];
    if (!isRecord(request) || Object.keys(request).length !== keys.length
      || keys.some((key) => !own(request, key)) || request.schema_version !== 1
      || !validItemInstanceId(request.operation_id) || !validItemInstanceId(request.raid_instance_id)
      || !validId(request.participant_id) || !Number.isSafeInteger(request.lease_epoch) || request.lease_epoch < 1
      || !Number.isSafeInteger(request.expected_custody_revision) || request.expected_custody_revision < 0
      || !/^[0-9a-f]{64}$/.test(request.payload_digest ?? '')
      || !/^[0-9a-f]{64}$/.test(request.snapshot_digest ?? '')) {
      throw new TypeError('ammo projection acknowledgement is invalid');
    }
    return this.#transaction(() => {
      const admission = this.#ammoAdmission(principal, raidId, request.raid_instance_id, request.participant_id);
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      const operation = this.#db.prepare(`SELECT * FROM local_ammo_operations
        WHERE operation_id = ? AND raid_id = ? AND raid_instance_id = ?
          AND participant_id = ? AND account_id = ?`).get(
        request.operation_id, raidId, request.raid_instance_id, request.participant_id, principal.accountId,
      );
      if (!operation || operation.payload_digest !== request.payload_digest) {
        return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
      }
      if (operation.projection_status === 'ACKNOWLEDGED') {
        const prior = JSON.parse(operation.acknowledgement_json);
        if (operation.acknowledged_epoch !== request.lease_epoch
          || operation.acknowledged_revision !== request.expected_custody_revision + 1
          || operation.acknowledged_digest !== request.snapshot_digest) {
          return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
        }
        return { ...prior, replayed: true };
      }
      if (request.lease_epoch !== this.#session.epoch) return { ok: false, code: 'LOCAL_LEASE_FENCED' };
      const before = this.#ammoSnapshot(admission);
      if (!before) return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
      if (request.expected_custody_revision !== before.custody_revision || request.snapshot_digest !== digest(before)) {
        return { ok: false, code: 'STALE_CUSTODY_REVISION' };
      }
      if (before.custody_revision >= Number.MAX_SAFE_INTEGER) return { ok: false, code: 'CUSTODY_REVISION_EXHAUSTED' };
      this.#db.prepare('UPDATE local_custody_clock SET revision = revision + 1 WHERE singleton = 1').run();
      this.#db.prepare(`UPDATE local_ammo_operations SET projection_status = 'ACKNOWLEDGED',
        acknowledged_epoch = ?, acknowledged_revision = ?, acknowledged_digest = ?
        WHERE operation_id = ? AND projection_status = 'PENDING'`).run(
        request.lease_epoch, before.custody_revision + 1, request.snapshot_digest, request.operation_id,
      );
      const snapshot = this.#ammoSnapshot(admission);
      const acknowledgement = {
        ok: true, status: 'ACKNOWLEDGED', operation_id: request.operation_id,
        payload_digest: request.payload_digest, replayed: false,
        lease_epoch: request.lease_epoch, custody_revision: snapshot.custody_revision,
        snapshot, snapshot_digest: digest(snapshot), effect_status: operation.effect_status,
      };
      this.#db.prepare('UPDATE local_ammo_operations SET acknowledgement_json = ? WHERE operation_id = ?')
        .run(JSON.stringify(acknowledgement), request.operation_id);
      return acknowledgement;
    }, { allowPendingShot: true, allowPendingProjection: true });
  }

  prepareLootOperation({ principal, raidId, participantId, sourceKind, custodyId, request }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validId(participantId)
      || !['NpcEquipment', 'WorldLoot'].includes(sourceKind)
      || !validItemInstanceId(custodyId)
      || !isRecord(request)
      || Object.keys(request).length !== 7
      || !['schema_version', 'operation_id', 'participant_id', 'expected_revision',
        'source_container_id', 'destination_container_id', 'item'].every((key) => own(request, key))
      || request.schema_version !== 1 || !validItemInstanceId(request.operation_id)
      || request.participant_id !== participantId
      || !Number.isSafeInteger(request.expected_revision) || request.expected_revision < 1
      || !validItemInstanceId(request.source_container_id)
      || !validItemInstanceId(request.destination_container_id)) {
      return { ok: false, code: 'INVALID_LOOT_OPERATION' };
    }
    let items;
    try {
      items = normalizeNpcEquipmentItems(
        [request.item],
        request.item?.provenance?.raidInstanceId,
        request.operation_id,
        [sourceKind],
      );
    } catch {
      return { ok: false, code: 'INVALID_LOOT_OPERATION' };
    }
    const item = items[0];
    if (!this.#catalog) return { ok: false, code: 'GAMEPLAY_CATALOG_UNAVAILABLE' };
    const definition = this.#catalog.items.get(item.definitionId);
    if (!definition || item.quantity > definition.max_stack_quantity
      || (sourceKind === 'NpcEquipment' && !this.#catalog.encounterEquipmentDefinitions.has(item.definitionId))) {
      return { ok: false, code: sourceKind === 'NpcEquipment'
        ? 'NPC_EQUIPMENT_NOT_APPROVED' : 'ITEM_DEFINITION_NOT_APPROVED' };
    }
    const exactRequest = {
      schema_version: 1,
      operation_id: request.operation_id,
      participant_id: participantId,
      expected_revision: request.expected_revision,
      source_container_id: request.source_container_id,
      destination_container_id: request.destination_container_id,
      item,
    };

    return this.#transaction(() => {
      const admission = this.#db.prepare(`SELECT raid_instance_id, account_id, character_id
        FROM local_admissions
        WHERE raid_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
        .get(raidId, participantId);
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (!validId(admission.account_id) || !validId(admission.character_id)
        || item.provenance.raidInstanceId !== admission.raid_instance_id) {
        return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      }

      const operationRecord = {
        raid_id: raidId,
        raid_instance_id: admission.raid_instance_id,
        participant_id: participantId,
        account_id: admission.account_id,
        character_id: admission.character_id,
        source_kind: sourceKind,
        custody_id: custodyId,
        request: exactRequest,
      };
      const payloadDigest = lootOperationDigest(operationRecord);
      const existing = this.#db.prepare('SELECT * FROM local_loot_operations WHERE operation_id = ?')
        .get(exactRequest.operation_id);
      if (existing) {
        if (existing.payload_digest !== payloadDigest
          || existing.raid_id !== raidId
          || existing.raid_instance_id !== admission.raid_instance_id
          || existing.participant_id !== participantId
          || existing.account_id !== admission.account_id
          || existing.character_id !== admission.character_id
          || existing.source_kind !== sourceKind
          || existing.custody_id !== custodyId) {
          return { ok: false, code: 'LOOT_OPERATION_CONFLICT' };
        }
        return {
          ok: true,
          replayed: true,
          raid_id: raidId,
          raid_instance_id: admission.raid_instance_id,
          participant_id: participantId,
          operation: this.#publicLootOperation(existing),
        };
      }

      let custody;
      let currentItems;
      let actualContainerId;
      if (sourceKind === 'NpcEquipment') {
        custody = this.#db.prepare(`SELECT * FROM local_corpse_custody
          WHERE loot_custody_id = ? AND raid_id = ? AND raid_instance_id = ?`)
          .get(custodyId, raidId, admission.raid_instance_id);
        if (!custody) return { ok: false, code: 'CORPSE_CUSTODY_NOT_FOUND' };
        currentItems = JSON.parse(custody.items_json);
        actualContainerId = custody.corpse_container_id;
      } else {
        custody = this.#db.prepare(`SELECT * FROM local_world_loot_custody
          WHERE loot_custody_id = ? AND raid_id = ? AND raid_instance_id = ?`)
          .get(custodyId, raidId, admission.raid_instance_id);
        if (!custody) return { ok: false, code: 'WORLD_LOOT_CUSTODY_NOT_FOUND' };
        currentItems = JSON.parse(custody.items_json);
        actualContainerId = custody.container_id;
      }
      if (custody.snapshot_revision !== exactRequest.expected_revision) {
        return {
          ok: false,
          code: sourceKind === 'WorldLoot' ? 'STALE_WORLD_LOOT_REVISION' : 'STALE_CORPSE_REVISION',
          current_revision: custody.snapshot_revision,
        };
      }
      if (custody.state !== 'AVAILABLE' || custody.claim_available !== 1
        || actualContainerId !== exactRequest.source_container_id) {
        return { ok: false, code: sourceKind === 'WorldLoot'
          ? 'WORLD_LOOT_CLAIM_UNAVAILABLE' : 'CORPSE_CLAIM_UNAVAILABLE' };
      }
      const sourceItem = currentItems.find((candidate) => candidate.instanceId === item.instanceId);
      if (!sourceItem) return { ok: false, code: 'CORPSE_ITEM_UNAVAILABLE' };
      const expectedItem = {
        ...sourceItem,
        provenance: {
          ...sourceItem.provenance,
          transferHistory: [...sourceItem.provenance.transferHistory, exactRequest.operation_id],
        },
      };
      if (canonical(expectedItem) !== canonical(item)) {
        return { ok: false, code: 'CORPSE_ITEM_MISMATCH' };
      }

      const now = new Date().toISOString();
      this.#db.prepare(`INSERT INTO local_loot_operations(
        operation_id, payload_digest, raid_id, raid_instance_id, participant_id,
        account_id, character_id, source_kind, custody_id, request_json, status,
        mutation_applied, receipt_json, created_at, updated_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'Pending', 0, NULL, ?, ?)`).run(
        exactRequest.operation_id,
        payloadDigest,
        raidId,
        admission.raid_instance_id,
        participantId,
        admission.account_id,
        admission.character_id,
        sourceKind,
        custodyId,
        JSON.stringify(exactRequest),
        now,
        now,
      );
      const saved = this.#db.prepare('SELECT * FROM local_loot_operations WHERE operation_id = ?')
        .get(exactRequest.operation_id);
      return {
        ok: true,
        replayed: false,
        raid_id: raidId,
        raid_instance_id: admission.raid_instance_id,
        participant_id: participantId,
        operation: this.#publicLootOperation(saved),
      };
    });
  }

  getLootOperationsForParticipant({ principal, raidId, participantId }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validId(participantId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const admission = this.#db.prepare(`SELECT raid_instance_id, account_id, character_id
      FROM local_admissions
      WHERE raid_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
      .get(raidId, participantId);
    if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
    const rows = this.#db.prepare(`SELECT * FROM local_loot_operations
      WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
        AND account_id = ? AND character_id = ?
      ORDER BY created_at, operation_id`)
      .all(raidId, admission.raid_instance_id, participantId, admission.account_id, admission.character_id);
    return {
      ok: true,
      raid_id: raidId,
      raid_instance_id: admission.raid_instance_id,
      participant_id: participantId,
      operations: rows.map((row) => this.#publicLootOperation(row)),
    };
  }

  #publicLootOperation(row) {
    return {
      source_kind: row.source_kind,
      custody_id: row.custody_id,
      status: row.status,
      request: JSON.parse(row.request_json),
      receipt: row.receipt_json === null ? null : JSON.parse(row.receipt_json),
      mutation_applied: row.mutation_applied === 1,
    };
  }

  #commitLootOperation(record, receipt, createdAt) {
    const operationId = record.request.operation_id;
    const payloadDigest = lootOperationDigest(record);
    const existing = this.#db.prepare('SELECT * FROM local_loot_operations WHERE operation_id = ?')
      .get(operationId);
    if (existing) {
      if (existing.payload_digest !== payloadDigest
        || existing.raid_id !== record.raid_id
        || existing.raid_instance_id !== record.raid_instance_id
        || existing.participant_id !== record.participant_id
        || existing.account_id !== record.account_id
        || existing.character_id !== record.character_id
        || existing.source_kind !== record.source_kind
        || existing.custody_id !== record.custody_id) {
        throw new Error('loot operation journal binding changed during claim commit');
      }
      if (existing.status === 'Committed'
        && canonical(JSON.parse(existing.receipt_json)) !== canonical(receipt)) {
        throw new Error('loot operation journal receipt differs from committed claim');
      }
      this.#db.prepare(`UPDATE local_loot_operations
        SET status = 'Committed', receipt_json = ?, updated_at = ?
        WHERE operation_id = ?`).run(JSON.stringify(receipt), createdAt, operationId);
      return;
    }
    this.#db.prepare(`INSERT INTO local_loot_operations(
      operation_id, payload_digest, raid_id, raid_instance_id, participant_id,
      account_id, character_id, source_kind, custody_id, request_json, status,
      mutation_applied, receipt_json, created_at, updated_at
    ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'Committed', 0, ?, ?, ?)`).run(
      operationId,
      payloadDigest,
      record.raid_id,
      record.raid_instance_id,
      record.participant_id,
      record.account_id,
      record.character_id,
      record.source_kind,
      record.custody_id,
      JSON.stringify(record.request),
      JSON.stringify(receipt),
      createdAt,
      createdAt,
    );
  }

  markLootOperationReconciled({ principal, raidId, participantId, operationId }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validId(participantId) || !validItemInstanceId(operationId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    return this.#transaction(() => {
      const operation = this.#db.prepare(`SELECT * FROM local_loot_operations
        WHERE operation_id = ? AND raid_id = ? AND participant_id = ?`)
        .get(operationId, raidId, participantId);
      if (!operation) return { ok: false, code: 'LOOT_OPERATION_NOT_FOUND' };
      if (operation.status !== 'Committed') return { ok: false, code: 'LOOT_OPERATION_PENDING' };
      const admission = this.#db.prepare(`SELECT 1 FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
          AND account_id = ? AND character_id = ? AND state = 'ADMITTED'`)
        .get(raidId, operation.raid_instance_id, participantId, operation.account_id, operation.character_id);
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (operation.mutation_applied !== 1) {
        this.#db.prepare(`UPDATE local_loot_operations SET mutation_applied = 1, updated_at = ?
          WHERE operation_id = ? AND status = 'Committed'`).run(new Date().toISOString(), operationId);
      }
      const updated = this.#db.prepare('SELECT * FROM local_loot_operations WHERE operation_id = ?')
        .get(operationId);
      return {
        ok: true,
        raid_id: raidId,
        raid_instance_id: operation.raid_instance_id,
        participant_id: participantId,
        operation: this.#publicLootOperation(updated),
      };
    });
  }

  getLootOperation({ principal, raidId, operationId }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validItemInstanceId(operationId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const operation = this.#db.prepare(`SELECT * FROM local_loot_operations
      WHERE operation_id = ? AND raid_id = ? AND account_id = ? AND character_id = ?`)
      .get(operationId, raidId, principal.accountId, principal.characterId);
    if (!operation) return { ok: true, status: 'Unknown', operation_id: operationId, raid_id: raidId };
    if (operation.status === 'Pending') return { ok: false, code: 'LOOT_OPERATION_PENDING' };
    const admission = this.#db.prepare(`SELECT state FROM local_admissions
      WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
        AND account_id = ? AND character_id = ?`).get(
      raidId, operation.raid_instance_id, operation.participant_id, principal.accountId, principal.characterId,
    );
    if (!admission) return { ok: false, code: 'LOOT_OPERATION_NOT_FOUND' };
    return {
      ok: true,
      status: 'Committed',
      operation_id: operationId,
      raid_id: raidId,
      raid_instance_id: operation.raid_instance_id,
      participant_id: operation.participant_id,
      source_kind: operation.source_kind,
      custody_id: operation.custody_id,
      receipt: JSON.parse(operation.receipt_json),
    };
  }

  getLootOperationForParticipant({ principal, raidId, participantId, operationId }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)
      || !validId(raidId) || !validId(participantId) || !validItemInstanceId(operationId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const admission = this.#db.prepare(`SELECT raid_instance_id, account_id, character_id
      FROM local_admissions
      WHERE raid_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
      .get(raidId, participantId);
    if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
    if (!validId(admission.account_id) || !validId(admission.character_id)) {
      return { ok: false, code: 'LOOT_OPERATION_NOT_FOUND' };
    }
    const operation = this.#db.prepare(`SELECT * FROM local_loot_operations
      WHERE operation_id = ? AND raid_id = ? AND raid_instance_id = ?
        AND participant_id = ? AND account_id = ? AND character_id = ?`)
      .get(operationId, raidId, admission.raid_instance_id, participantId,
        admission.account_id, admission.character_id);
    if (!operation) return { ok: true, status: 'Unknown', operation_id: operationId, raid_id: raidId };
    if (operation.status === 'Pending') return { ok: false, code: 'LOOT_OPERATION_PENDING' };
    return {
      ok: true,
      status: 'Committed',
      operation_id: operationId,
      raid_id: raidId,
      raid_instance_id: operation.raid_instance_id,
      participant_id: operation.participant_id,
      source_kind: operation.source_kind,
      custody_id: operation.custody_id,
      receipt: JSON.parse(operation.receipt_json),
    };
  }

  ensureStarterGrant(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    if (!this.#catalog) return { ok: false, code: 'GAMEPLAY_CATALOG_UNAVAILABLE' };
    const grant = this.#catalog.starterGrant;
    const grantItems = this.#resolveValidatedStarterItems();
    if (!grantItems) {
      return { ok: false, code: 'STARTER_GRANT_INVALID' };
    }
    const grantsHeliosWeapon = grantItems.some((item) => item.definition_id.startsWith('helios.weapon.'));
    const payload = {
      grant_id: grant.grant_id,
      items: grantItems,
    };
    const payloadDigest = digest(payload);
    const result = this.#transaction(() => {
      const prior = this.#db.prepare(`SELECT payload_digest, receipt_json
        FROM local_starter_grants WHERE account_id = ? AND grant_id = ?`)
        .get(accountId, grant.grant_id);
      if (prior) {
        if (prior.payload_digest !== payloadDigest) {
          const priorReceipt = JSON.parse(prior.receipt_json);
          const priorHadHeliosWeapon = Array.isArray(priorReceipt.items)
            && priorReceipt.items.some((item) => item.definition_id?.startsWith('helios.weapon.'));
          if (grantsHeliosWeapon && !priorHadHeliosWeapon) {
            if (this.#hasPendingAmmoOrShotOperations()) {
              return { ok: false, code: 'PENDING_SHOT_EFFECT' };
            }
            if (this.#hasActiveRaidCustody(accountId)) {
              return { ...priorReceipt, replayed: true };
            }
            const hasHeliosInStash = Boolean(this.#db.prepare(`SELECT 1 FROM local_inventory
              WHERE account_id = ? AND location_kind = 'account' AND definition_id LIKE 'helios.weapon.%' LIMIT 1`)
              .get(accountId));
            const createdAt = new Date().toISOString();
            const originInstanceId = randomUUID().replaceAll('-', '').toLowerCase();
            let committedItems = priorReceipt.items ?? [];
            if (!hasHeliosInStash) {
              const occupiedSlots = this.#db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
                WHERE account_id = ? AND location_kind = 'account'`).get(accountId).count;
              const capacity = this.#effectiveStashCapacity(accountId) ?? this.#catalog.stashCapacitySlots;
              const availableSlots = capacity - occupiedSlots;
              const itemsToGrant = availableSlots >= grantItems.length
                ? grantItems
                : grantItems.filter((item) => {
                  const cat = this.#catalog.items.get(item.definition_id)?.category;
                  return cat === 'weapon' || cat === 'ammunition';
                }).slice(0, Math.max(0, availableSlots));
              if (itemsToGrant.length > 0) {
                committedItems = this.#commitStarterKitItems(accountId, itemsToGrant, {
                  originInstanceId,
                  createdAt,
                  replaceLegacySlots: true,
                });
              }
            }
            const receipt = {
              ok: true,
              grant_id: grant.grant_id,
              catalog_version: this.#catalog.catalogVersion,
              origin_instance_id: originInstanceId,
              items: committedItems,
            };
            this.#db.prepare(`UPDATE local_starter_grants
              SET catalog_version = ?, payload_digest = ?, origin_instance_id = ?, receipt_json = ?
              WHERE account_id = ? AND grant_id = ?`).run(
              this.#catalog.catalogVersion, payloadDigest, originInstanceId, JSON.stringify(receipt),
              accountId, grant.grant_id,
            );
            this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
              VALUES ('STARTER_GRANT_MIGRATED_HELIOS', ?, ?, ?)`).run(accountId, grant.grant_id, createdAt);
            return { ...receipt, replayed: false, migrated: true };
          }
          return { ok: false, code: 'STARTER_GRANT_CONFLICT' };
        }
        return { ...JSON.parse(prior.receipt_json), replayed: true };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE effect_status = 'PENDING'
        AND NOT EXISTS (SELECT 1 FROM local_shot_effect_completions c
          WHERE c.operation_id = local_ammo_operations.operation_id) LIMIT 1`).get()) {
        return { ok: false, code: 'PENDING_SHOT_EFFECT' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_ammo_operations WHERE projection_status = 'PENDING' LIMIT 1`).get()) {
        return { ok: false, code: 'AMMO_PROJECTION_PENDING' };
      }
      const occupiedSlots = this.#db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
        WHERE account_id = ? AND location_kind = 'account'`).get(accountId).count;
      const capacity = this.#effectiveStashCapacity(accountId) ?? this.#catalog.stashCapacitySlots;
      if (occupiedSlots + grantItems.length > capacity) {
        return { ok: false, code: 'STASH_CAPACITY_EXCEEDED' };
      }

      const createdAt = new Date().toISOString();
      const originInstanceId = randomUUID().replaceAll('-', '').toLowerCase();
      const committedItems = this.#commitStarterKitItems(accountId, grantItems, {
        originInstanceId,
        createdAt,
        replaceLegacySlots: grantsHeliosWeapon,
      });
      const receipt = {
        ok: true,
        grant_id: grant.grant_id,
        catalog_version: this.#catalog.catalogVersion,
        origin_instance_id: originInstanceId,
        items: committedItems,
      };
      this.#db.prepare(`INSERT INTO local_starter_grants(
        account_id, grant_id, catalog_version, payload_digest, origin_instance_id, receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?)`).run(
        accountId, grant.grant_id, this.#catalog.catalogVersion, payloadDigest,
        originInstanceId, JSON.stringify(receipt), createdAt,
      );
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('STARTER_GRANT_COMMITTED', ?, ?, ?)`).run(accountId, grant.grant_id, createdAt);
      return { ...receipt, replayed: false };
    }, { allowPendingShot: true, allowPendingProjection: true });

    if (result.ok === true && result.replayed === true
      && !this.#hasPendingAmmoOrShotOperations()
      && !this.#hasActiveRaidCustody(accountId)) {
      if (!this.#hasWeaponInAccountOrSlots(accountId)) {
        const resupply = this.ensureEmergencyResupply(accountId);
        if (resupply.ok === true && resupply.issued) {
          return { ...result, emergency_resupply: resupply };
        }
      } else if (grantsHeliosWeapon) {
        const hasHeliosWeapon = Boolean(this.#db.prepare(`SELECT 1 FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account' AND definition_id LIKE 'helios.weapon.%' LIMIT 1`)
          .get(accountId));
        const hasLegacyOnly = Boolean(this.#db.prepare(`SELECT 1 FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account'
            AND definition_id = 'shipboard.weapon.pressure_rivet_carbine' LIMIT 1`).get(accountId));
        const migrationId = 'helios.starter.migration.v1';
        const alreadyMigrated = Boolean(this.#db.prepare(
          'SELECT 1 FROM local_starter_grants WHERE account_id = ? AND grant_id = ? LIMIT 1',
        ).get(accountId, migrationId));
        if (!hasHeliosWeapon && hasLegacyOnly && !alreadyMigrated) {
          const migrated = this.#transaction(() => {
            const occupiedSlots = this.#db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
              WHERE account_id = ? AND location_kind = 'account'`).get(accountId).count;
            const capacity = this.#effectiveStashCapacity(accountId) ?? this.#catalog.stashCapacitySlots;
            const availableSlots = capacity - occupiedSlots;
            if (availableSlots <= 0) return null;
            const itemsToGrant = availableSlots >= grantItems.length
              ? grantItems
              : grantItems.filter((item) => {
                const cat = this.#catalog.items.get(item.definition_id)?.category;
                return cat === 'weapon' || cat === 'ammunition';
              }).slice(0, availableSlots);
            if (itemsToGrant.length === 0) return null;
            const createdAt = new Date().toISOString();
            const originInstanceId = randomUUID().replaceAll('-', '').toLowerCase();
            const committedItems = this.#commitStarterKitItems(accountId, itemsToGrant, {
              originInstanceId,
              createdAt,
              replaceLegacySlots: true,
            });
            const migrationReceipt = {
              ok: true,
              grant_id: migrationId,
              catalog_version: this.#catalog.catalogVersion,
              origin_instance_id: originInstanceId,
              items: committedItems,
            };
            this.#db.prepare(`INSERT INTO local_starter_grants(
              account_id, grant_id, catalog_version, payload_digest, origin_instance_id, receipt_json, created_at
            ) VALUES (?, ?, ?, ?, ?, ?, ?)`).run(
              accountId, migrationId, this.#catalog.catalogVersion, payloadDigest,
              originInstanceId, JSON.stringify(migrationReceipt), createdAt,
            );
            this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
              VALUES ('STARTER_GRANT_MIGRATED_HELIOS', ?, ?, ?)`).run(accountId, migrationId, createdAt);
            return migrationReceipt;
          }, { allowPendingShot: true, allowPendingProjection: true });
          if (migrated) return { ...result, helios_migration: migrated };
        }
      }
    }
    return result;
  }

  recordNpcDeath({ raidId, principal, event }) {
    this.#assertOpen();
    requireId(raidId, 'raid id');
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const eventKeys = [
      'schema_version', 'event_id', 'raid_instance_id', 'victim',
      'instigator_player_id', 'weapon', 'damage', 'final_damage_source', 'equipment_items',
    ];
    if (!isRecord(event) || Object.keys(event).length !== eventKeys.length
      || Object.keys(event).some((key) => !eventKeys.includes(key))
      || event.schema_version !== 1 || !validItemInstanceId(event.event_id)
      || !validItemInstanceId(event.raid_instance_id)
      || !isRecord(event.victim) || Object.keys(event.victim).length !== 2
      || !validItemInstanceId(event.victim.entity_id)
      || !['Combatant', 'Civilian'].includes(event.victim.role)
      || !validId(event.instigator_player_id)
      || !isRecord(event.weapon) || Object.keys(event.weapon).length !== 2
      || !validItemInstanceId(event.weapon.instance_id) || !validId(event.weapon.definition_id)
      || typeof event.damage !== 'number' || !Number.isFinite(event.damage) || event.damage <= 0
      || typeof event.final_damage_source !== 'string'
      || !event.final_damage_source.trim() || event.final_damage_source.length > 256) {
      return { ok: false, code: 'INVALID_DEATH_EVENT' };
    }
    let equipmentItems;
    try {
      equipmentItems = normalizeNpcEquipmentItems(event.equipment_items, event.raid_instance_id);
    } catch {
      return { ok: false, code: 'INVALID_DEATH_EVENT' };
    }
    if ((event.victim.role === 'Combatant' && equipmentItems.length === 0)
      || (event.victim.role === 'Civilian' && equipmentItems.length !== 0)) {
      return { ok: false, code: 'INVALID_DEATH_EVENT' };
    }
    if (event.victim.role === 'Combatant'
      && (!this.#catalog
        || equipmentItems.some((item) => {
          const definition = this.#catalog.items.get(item.definitionId);
          return !definition || item.quantity > definition.max_stack_quantity
            || !this.#catalog.encounterEquipmentDefinitions.has(item.definitionId);
        }))) {
      return { ok: false, code: 'NPC_EQUIPMENT_NOT_APPROVED' };
    }
    const payload = {
      raid_id: raidId,
      account_id: principal.accountId,
      character_id: principal.characterId,
      event: { ...structuredClone(event), equipment_items: equipmentItems },
    };
    const payloadDigest = digest(payload);
    return this.#transaction(() => {
      const prior = this.#db.prepare('SELECT payload_digest, receipt_json FROM local_npc_deaths WHERE event_id = ?')
        .get(event.event_id);
      if (prior) {
        if (prior.payload_digest !== payloadDigest) return { ok: false, code: 'DEATH_EVENT_CONFLICT' };
        const receipt = JSON.parse(prior.receipt_json);
        if (event.victim.role === 'Civilian') {
          return {
            ok: receipt.ok,
            event_id: receipt.event_id,
            replayed: true,
            consequence_id: receipt.consequence_id,
          };
        }
        return { ...receipt, replayed: true };
      }
      const admission = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
          AND account_id = ? AND character_id = ?`)
        .get(raidId, event.raid_instance_id, event.instigator_player_id,
          principal.accountId, principal.characterId);
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      const existingVictim = this.#db.prepare(`SELECT event_id FROM local_npc_deaths
        WHERE raid_instance_id = ? AND victim_entity_id = ?`)
        .get(event.raid_instance_id, event.victim.entity_id);
      if (existingVictim) {
        return existingVictim.event_id === event.event_id
          ? { ok: false, code: 'DEATH_EVENT_CONFLICT' }
          : { ok: false, code: 'NPC_ALREADY_DEAD' };
      }

      const createdAt = new Date().toISOString();
      let receipt;
      if (event.victim.role === 'Civilian') {
        const consequenceId = `local_security_${randomUUID()}`;
        receipt = {
          ok: true,
          event_id: event.event_id,
          replayed: false,
          consequence_id: consequenceId,
        };
        this.#db.prepare(`INSERT INTO local_npc_deaths(
          event_id, payload_digest, event_json, raid_id, raid_instance_id, participant_id,
          account_id, character_id, victim_entity_id, victim_role, receipt_json, created_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'Civilian', ?, ?)`).run(
          event.event_id, payloadDigest, JSON.stringify(event), raidId, event.raid_instance_id,
          admission.participant_id, principal.accountId, principal.characterId,
          event.victim.entity_id, JSON.stringify(receipt), createdAt,
        );
        this.#db.prepare(`INSERT INTO local_security_incidents(
          consequence_id, event_id, raid_id, raid_instance_id, participant_id,
          account_id, victim_entity_id, incident_type, created_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, 'CIVILIAN_DEATH', ?)`).run(
          consequenceId, event.event_id, raidId, event.raid_instance_id,
          admission.participant_id, principal.accountId, event.victim.entity_id, createdAt,
        );
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('CIVILIAN_DEATH_RECORDED', ?, ?, ?)`)
          .run(principal.accountId, consequenceId, createdAt);
        this.#db.prepare(`INSERT INTO local_security_probation(
          account_id, status, source_event_id, source_raid_id, source_raid_instance_id,
          participant_id, started_at, cleared_in_raid_instance_id, cleared_at, revision
        ) VALUES (?, 'ACTIVE', ?, ?, ?, ?, ?, NULL, NULL, 1)
        ON CONFLICT(account_id) DO UPDATE SET
          status = 'ACTIVE',
          source_event_id = excluded.source_event_id,
          source_raid_id = excluded.source_raid_id,
          source_raid_instance_id = excluded.source_raid_instance_id,
          participant_id = excluded.participant_id,
          started_at = excluded.started_at,
          cleared_in_raid_instance_id = NULL,
          cleared_at = NULL,
          revision = local_security_probation.revision + 1`)
          .run(principal.accountId, event.event_id, raidId, event.raid_instance_id,
            admission.participant_id, createdAt);
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('CIVILIAN_PROBATION_ACTIVATED', ?, ?, ?)`)
          .run(principal.accountId, event.event_id, createdAt);
      } else {
        const corpseContainerId = randomUUID().replaceAll('-', '').toLowerCase();
        const lootCustodyId = randomUUID().replaceAll('-', '').toLowerCase();
        receipt = {
          ok: true,
          event_id: event.event_id,
          replayed: false,
          corpse_container_id: corpseContainerId,
          loot_custody_id: lootCustodyId,
          items: equipmentItems,
          claim_available: equipmentItems.length > 0,
          snapshot_revision: 1,
        };
        this.#db.prepare(`INSERT INTO local_npc_deaths(
          event_id, payload_digest, event_json, raid_id, raid_instance_id, participant_id,
          account_id, character_id, victim_entity_id, victim_role, receipt_json, created_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 'Combatant', ?, ?)`).run(
          event.event_id, payloadDigest, JSON.stringify(event), raidId, event.raid_instance_id,
          admission.participant_id, principal.accountId, principal.characterId,
          event.victim.entity_id, JSON.stringify(receipt), createdAt,
        );
        this.#db.prepare(`INSERT INTO local_corpse_custody(
          corpse_container_id, loot_custody_id, event_id, raid_id, raid_instance_id,
          participant_id, account_id, victim_entity_id, items_json, claim_available,
          snapshot_revision, state, created_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 1, ?, ?)`).run(
          corpseContainerId, lootCustodyId, event.event_id, raidId,
          event.raid_instance_id, admission.participant_id, principal.accountId,
          event.victim.entity_id, JSON.stringify(equipmentItems), equipmentItems.length > 0 ? 1 : 0,
          equipmentItems.length > 0 ? 'AVAILABLE' : 'EMPTY', createdAt,
        );
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES (?, ?, ?, ?)`)
          .run(equipmentItems.length > 0 ? 'NPC_CORPSE_CUSTODY_COMMITTED' : 'NPC_CORPSE_CUSTODY_OPENED_EMPTY',
            principal.accountId, lootCustodyId, createdAt);
      }
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('NPC_DEATH_RECORDED', ?, ?, ?)`).run(
        principal.accountId, event.event_id, createdAt,
      );
      return receipt;
    });
  }

  getCorpseCustody({ raidId, custodyId, principal }) {
    this.#assertOpen();
    requireId(raidId, 'raid id');
    if (!validItemInstanceId(custodyId)) throw new TypeError('loot custody id is invalid');
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    const row = this.#db.prepare(`SELECT * FROM local_corpse_custody
      WHERE loot_custody_id = ? AND raid_id = ? AND account_id = ?`).get(
      custodyId, raidId, principal.accountId,
    );
    if (!row) return { ok: false, code: 'CORPSE_CUSTODY_NOT_FOUND' };
    const admission = this.#db.prepare(`SELECT state FROM local_admissions
      WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
        AND account_id = ? AND character_id = ?`).get(
      raidId, row.raid_instance_id, row.participant_id, principal.accountId, principal.characterId,
    );
    if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
    return {
      ok: true,
      event_id: row.event_id,
      corpse_container_id: row.corpse_container_id,
      loot_custody_id: row.loot_custody_id,
      raid_instance_id: row.raid_instance_id,
      participant_id: row.participant_id,
      snapshot_revision: row.snapshot_revision,
      items: JSON.parse(row.items_json),
      claim_available: row.claim_available === 1,
      state: row.state,
    };
  }

  openWorldLootSource({ raidId, lootId, principal, idempotencyKey }) {
    this.#assertOpen();
    if (!this.#catalog || !validId(raidId) || !validId(lootId)
      || !validId(idempotencyKey) || !isRecord(principal)
      || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'INVALID_WORLD_LOOT_REQUEST' };
    }
    const source = this.#catalog.lootSources.get(lootId);
    if (!source) return { ok: false, code: 'WORLD_LOOT_SOURCE_NOT_FOUND' };
    const sourceItems = source.items.map((item) => ({
      schemaVersion: 1,
      instanceId: randomUUID().replaceAll('-', '').toLowerCase(),
      definitionId: item.definition_id,
      quantity: item.quantity,
      provenance: {
        raidInstanceId: '',
        source: 'WorldLoot',
        transferHistory: [],
      },
    }));
    const payload = {
      loot_id: source.loot_id,
      map_id: source.map_id,
      catalog_version: this.#catalog.catalogVersion,
      items: source.items,
    };
    const payloadDigest = digest(payload);
    return this.#transaction(() => {
      const admission = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE raid_id = ? AND account_id = ? AND character_id = ? AND state = 'ADMITTED'`)
        .get(raidId, principal.accountId, principal.characterId);
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (admission.map_id !== source.map_id) return { ok: false, code: 'WORLD_LOOT_MAP_MISMATCH' };

      const byKey = this.#db.prepare(`SELECT * FROM local_world_loot_custody
        WHERE open_idempotency_key = ?`).get(idempotencyKey);
      if (byKey) {
        if (byKey.raid_instance_id !== admission.raid_instance_id
          || byKey.loot_id !== source.loot_id || byKey.payload_digest !== payloadDigest) {
          return { ok: false, code: 'WORLD_LOOT_IDEMPOTENCY_CONFLICT' };
        }
        return this.#worldLootProjection(byKey, admission, true);
      }
      const bySource = this.#db.prepare(`SELECT * FROM local_world_loot_custody
        WHERE raid_instance_id = ? AND loot_id = ?`).get(admission.raid_instance_id, source.loot_id);
      if (bySource) {
        if (bySource.payload_digest !== payloadDigest) {
          return { ok: false, code: 'WORLD_LOOT_CONTENT_CONFLICT' };
        }
        return this.#worldLootProjection(bySource, admission, true);
      }

      const custodyId = randomUUID().replaceAll('-', '').toLowerCase();
      const containerId = randomUUID().replaceAll('-', '').toLowerCase();
      const items = sourceItems.map((item) => ({
        ...item,
        provenance: {
          ...item.provenance,
          raidInstanceId: admission.raid_instance_id,
        },
      }));
      try {
        normalizeNpcEquipmentItems(items, admission.raid_instance_id, null, ['WorldLoot']);
      } catch {
        return { ok: false, code: 'WORLD_LOOT_CONTENT_INVALID' };
      }
      for (const item of items) {
        const definition = this.#catalog.items.get(item.definitionId);
        if (!definition || item.quantity > definition.max_stack_quantity) {
          return { ok: false, code: 'WORLD_LOOT_CONTENT_INVALID' };
        }
      }
      const createdAt = new Date().toISOString();
      this.#db.prepare(`INSERT INTO local_world_loot_custody(
        loot_custody_id, container_id, loot_id, map_id, raid_id, raid_instance_id,
        open_idempotency_key, payload_digest, items_json, snapshot_revision,
        claim_available, state, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, 1, 1, 'AVAILABLE', ?)`).run(
        custodyId, containerId, source.loot_id, source.map_id, raidId,
        admission.raid_instance_id, idempotencyKey, payloadDigest,
        JSON.stringify(items), createdAt,
      );
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('WORLD_LOOT_CUSTODY_COMMITTED', ?, ?, ?)`)
        .run(principal.accountId, custodyId, createdAt);
      const saved = this.#db.prepare(`SELECT * FROM local_world_loot_custody
        WHERE loot_custody_id = ?`).get(custodyId);
      return this.#worldLootProjection(saved, admission, false);
    });
  }

  getWorldLootCustody({ raidId, custodyId, principal }) {
    this.#assertOpen();
    if (!this.#catalog || !validId(raidId) || !validItemInstanceId(custodyId)
      || !isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'INVALID_WORLD_LOOT_REQUEST' };
    }
    const row = this.#db.prepare(`SELECT * FROM local_world_loot_custody
      WHERE loot_custody_id = ? AND raid_id = ?`).get(custodyId, raidId);
    if (!row) return { ok: false, code: 'WORLD_LOOT_CUSTODY_NOT_FOUND' };
    const admission = this.#db.prepare(`SELECT * FROM local_admissions
      WHERE raid_id = ? AND raid_instance_id = ? AND account_id = ? AND character_id = ?`)
      .get(raidId, row.raid_instance_id, principal.accountId, principal.characterId);
    if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
    if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
    return this.#worldLootProjection(row, admission, false);
  }

  #worldLootProjection(row, admission, replayed) {
    return {
      ok: true,
      replayed,
      loot_id: row.loot_id,
      map_id: row.map_id,
      container_id: row.container_id,
      custody_id: row.loot_custody_id,
      loot_custody_id: row.loot_custody_id,
      raid_id: row.raid_id,
      raid_instance_id: row.raid_instance_id,
      participant_id: admission.participant_id,
      snapshot_revision: row.snapshot_revision,
      items: JSON.parse(row.items_json),
      claim_available: row.claim_available === 1,
      state: row.state,
    };
  }

  claimNpcCorpseItem({
    raidId, custodyId, principal, operationId, participantId, expectedRevision,
    sourceContainerId, destinationContainerId, item,
  }) {
    this.#assertOpen();
    if (!isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    if (!validId(raidId) || !validItemInstanceId(custodyId) || !validItemInstanceId(operationId)
      || !validId(participantId) || !Number.isSafeInteger(expectedRevision) || expectedRevision < 1
      || !validItemInstanceId(sourceContainerId) || !validItemInstanceId(destinationContainerId)) {
      return { ok: false, code: 'INVALID_LOOT_CLAIM' };
    }
    let claimedItems;
    try {
      claimedItems = normalizeNpcEquipmentItems([item], item?.provenance?.raidInstanceId, operationId);
    } catch {
      return { ok: false, code: 'INVALID_LOOT_CLAIM' };
    }
    const claimedItem = claimedItems[0];
    if (!this.#catalog) return { ok: false, code: 'GAMEPLAY_CATALOG_UNAVAILABLE' };
    const claimedDefinition = this.#catalog.items.get(claimedItem.definitionId);
    if (!claimedDefinition || claimedItem.quantity > claimedDefinition.max_stack_quantity
      || !this.#catalog.encounterEquipmentDefinitions.has(claimedItem.definitionId)) {
      return { ok: false, code: 'NPC_EQUIPMENT_NOT_APPROVED' };
    }
    const request = {
      raid_id: raidId,
      custody_id: custodyId,
      account_id: principal.accountId,
      character_id: principal.characterId,
      operation_id: operationId,
      participant_id: participantId,
      expected_revision: expectedRevision,
      source_container_id: sourceContainerId,
      destination_container_id: destinationContainerId,
      item: claimedItem,
    };
    const operationRecord = {
      raid_id: raidId,
      raid_instance_id: claimedItem.provenance.raidInstanceId,
      participant_id: participantId,
      account_id: principal.accountId,
      character_id: principal.characterId,
      source_kind: 'NpcEquipment',
      custody_id: custodyId,
      request: {
        schema_version: 1,
        operation_id: operationId,
        participant_id: participantId,
        expected_revision: expectedRevision,
        source_container_id: sourceContainerId,
        destination_container_id: destinationContainerId,
        item: claimedItem,
      },
    };
    const operationDigest = lootOperationDigest(operationRecord);
    const payloadDigest = digest(request);
    return this.#transaction(() => {
      const preparedOperation = this.#db.prepare(`SELECT payload_digest, raid_id,
        raid_instance_id, participant_id, account_id, character_id, source_kind, custody_id
        FROM local_loot_operations WHERE operation_id = ?`).get(operationId);
      if (!preparedOperation) return { ok: false, code: 'LOOT_OPERATION_NOT_REGISTERED' };
      if (preparedOperation && (preparedOperation.payload_digest !== operationDigest
        || preparedOperation.raid_id !== raidId
        || preparedOperation.raid_instance_id !== operationRecord.raid_instance_id
        || preparedOperation.participant_id !== participantId
        || preparedOperation.account_id !== principal.accountId
        || preparedOperation.character_id !== principal.characterId
        || preparedOperation.source_kind !== operationRecord.source_kind
        || preparedOperation.custody_id !== custodyId)) {
        return { ok: false, code: 'LOOT_OPERATION_CONFLICT' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_world_loot_claims WHERE operation_id = ?`)
        .get(operationId)) {
        return { ok: false, code: 'LOOT_CLAIM_IDEMPOTENCY_CONFLICT' };
      }
      const prior = this.#db.prepare(`SELECT payload_digest, loot_custody_id, receipt_json
        FROM local_corpse_claims WHERE operation_id = ?`).get(operationId);
      if (prior) {
        if (prior.payload_digest !== payloadDigest || prior.loot_custody_id !== custodyId) {
          return { ok: false, code: 'LOOT_CLAIM_IDEMPOTENCY_CONFLICT' };
        }
        return { ...JSON.parse(prior.receipt_json), replayed: true };
      }

      const custody = this.#db.prepare(`SELECT * FROM local_corpse_custody
        WHERE loot_custody_id = ? AND raid_id = ? AND account_id = ?`).get(
        custodyId, raidId, principal.accountId,
      );
      if (!custody) return { ok: false, code: 'CORPSE_CUSTODY_NOT_FOUND' };
      if (custody.participant_id !== participantId
        || custody.raid_instance_id !== claimedItem.provenance.raidInstanceId) {
        return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      }
      const admission = this.#db.prepare(`SELECT state FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
          AND account_id = ? AND character_id = ?`).get(
        raidId, custody.raid_instance_id, participantId, principal.accountId, principal.characterId,
      );
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      if (expectedRevision !== custody.snapshot_revision) {
        return {
          ok: false,
          code: 'STALE_CORPSE_REVISION',
          current_revision: custody.snapshot_revision,
        };
      }
      if (custody.state !== 'AVAILABLE' || custody.claim_available !== 1) {
        return { ok: false, code: 'CORPSE_CLAIM_UNAVAILABLE' };
      }

      const items = JSON.parse(custody.items_json);
      const sourceItem = items.find((entry) => entry.instanceId === claimedItem.instanceId);
      if (!sourceItem) return { ok: false, code: 'CORPSE_ITEM_UNAVAILABLE' };
      const expectedItem = {
        ...sourceItem,
        provenance: {
          ...sourceItem.provenance,
          transferHistory: [...sourceItem.provenance.transferHistory, operationId],
        },
      };
      if (canonical(expectedItem) !== canonical(claimedItem)) {
        return { ok: false, code: 'CORPSE_ITEM_MISMATCH' };
      }
      if (this.#db.prepare('SELECT 1 FROM local_inventory WHERE instance_id = ?')
        .get(claimedItem.instanceId)) {
        return { ok: false, code: 'ITEM_ALREADY_RETAINED' };
      }
      if (custody.snapshot_revision >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'CORPSE_REVISION_EXHAUSTED' };
      }

      const createdAt = new Date().toISOString();
      const remainingItems = items.filter((entry) => entry.instanceId !== claimedItem.instanceId);
      const nextRevision = custody.snapshot_revision + 1;
      const receipt = {
        ok: true,
        status: 'Committed',
        replayed: false,
        operation_id: operationId,
        custody_id: custodyId,
        source_container_id: sourceContainerId,
        destination_container_id: destinationContainerId,
        item: claimedItem,
        committed_custody_revision: nextRevision,
      };
      this.#db.prepare(`INSERT INTO local_inventory(
        instance_id, account_id, definition_id, quantity, raid_instance_id,
        location_kind, custody_raid_instance_id, provenance_json, acquired_at
      ) VALUES (?, ?, ?, ?, ?, 'raid', ?, ?, ?)`).run(
        claimedItem.instanceId, principal.accountId, claimedItem.definitionId,
        claimedItem.quantity, custody.raid_instance_id, custody.raid_instance_id,
        JSON.stringify(claimedItem.provenance), createdAt,
      );
      this.#db.prepare(`UPDATE local_corpse_custody
        SET items_json = ?, snapshot_revision = ?, claim_available = ?, state = ?
        WHERE loot_custody_id = ? AND snapshot_revision = ?`).run(
        JSON.stringify(remainingItems), nextRevision, remainingItems.length > 0 ? 1 : 0,
        remainingItems.length > 0 ? 'AVAILABLE' : 'CLAIMED', custodyId, custody.snapshot_revision,
      );
      this.#db.prepare(`INSERT INTO local_corpse_claims(
        operation_id, payload_digest, corpse_container_id, loot_custody_id, raid_id,
        raid_instance_id, participant_id, account_id, instance_id, receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
        operationId, payloadDigest, custody.corpse_container_id, custodyId, raidId,
        custody.raid_instance_id, participantId, principal.accountId, claimedItem.instanceId,
        JSON.stringify(receipt), createdAt,
      );
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('NPC_LOOT_CLAIM_COMMITTED', ?, ?, ?)`)
        .run(principal.accountId, operationId, createdAt);
      this.#commitLootOperation(operationRecord, receipt, createdAt);
      return receipt;
    });
  }

  claimWorldLootItem({
    raidId, custodyId, principal, operationId, participantId, expectedRevision,
    sourceContainerId, destinationContainerId, item,
  }) {
    this.#assertOpen();
    if (!this.#catalog || !isRecord(principal) || principal.kind !== 'local_listen_server'
      || !validId(principal.accountId) || !validId(principal.characterId)) {
      return { ok: false, code: 'IDENTITY_MISMATCH' };
    }
    if (!validId(raidId) || !validItemInstanceId(custodyId) || !validItemInstanceId(operationId)
      || !validId(participantId) || !Number.isSafeInteger(expectedRevision) || expectedRevision < 1
      || !validItemInstanceId(sourceContainerId) || !validItemInstanceId(destinationContainerId)) {
      return { ok: false, code: 'INVALID_LOOT_CLAIM' };
    }
    let claimedItems;
    try {
      claimedItems = normalizeNpcEquipmentItems(
        [item], item?.provenance?.raidInstanceId, operationId, ['WorldLoot'],
      );
    } catch {
      return { ok: false, code: 'INVALID_LOOT_CLAIM' };
    }
    const claimedItem = claimedItems[0];
    const definition = this.#catalog.items.get(claimedItem.definitionId);
    if (!definition || claimedItem.quantity > definition.max_stack_quantity) {
      return { ok: false, code: 'ITEM_DEFINITION_NOT_APPROVED' };
    }
    const request = {
      raid_id: raidId,
      custody_id: custodyId,
      account_id: principal.accountId,
      character_id: principal.characterId,
      operation_id: operationId,
      participant_id: participantId,
      expected_revision: expectedRevision,
      source_container_id: sourceContainerId,
      destination_container_id: destinationContainerId,
      item: claimedItem,
    };
    const operationRecord = {
      raid_id: raidId,
      raid_instance_id: claimedItem.provenance.raidInstanceId,
      participant_id: participantId,
      account_id: principal.accountId,
      character_id: principal.characterId,
      source_kind: 'WorldLoot',
      custody_id: custodyId,
      request: {
        schema_version: 1,
        operation_id: operationId,
        participant_id: participantId,
        expected_revision: expectedRevision,
        source_container_id: sourceContainerId,
        destination_container_id: destinationContainerId,
        item: claimedItem,
      },
    };
    const operationDigest = lootOperationDigest(operationRecord);
    const payloadDigest = digest(request);
    return this.#transaction(() => {
      const preparedOperation = this.#db.prepare(`SELECT payload_digest, raid_id,
        raid_instance_id, participant_id, account_id, character_id, source_kind, custody_id
        FROM local_loot_operations WHERE operation_id = ?`).get(operationId);
      if (!preparedOperation) return { ok: false, code: 'LOOT_OPERATION_NOT_REGISTERED' };
      if (preparedOperation && (preparedOperation.payload_digest !== operationDigest
        || preparedOperation.raid_id !== raidId
        || preparedOperation.raid_instance_id !== operationRecord.raid_instance_id
        || preparedOperation.participant_id !== participantId
        || preparedOperation.account_id !== principal.accountId
        || preparedOperation.character_id !== principal.characterId
        || preparedOperation.source_kind !== operationRecord.source_kind
        || preparedOperation.custody_id !== custodyId)) {
        return { ok: false, code: 'LOOT_OPERATION_CONFLICT' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_corpse_claims WHERE operation_id = ?`)
        .get(operationId)) {
        return { ok: false, code: 'LOOT_CLAIM_IDEMPOTENCY_CONFLICT' };
      }
      const prior = this.#db.prepare(`SELECT payload_digest, loot_custody_id, receipt_json
        FROM local_world_loot_claims WHERE operation_id = ?`).get(operationId);
      if (prior) {
        if (prior.payload_digest !== payloadDigest || prior.loot_custody_id !== custodyId) {
          return { ok: false, code: 'LOOT_CLAIM_IDEMPOTENCY_CONFLICT' };
        }
        return { ...JSON.parse(prior.receipt_json), replayed: true };
      }

      const custody = this.#db.prepare(`SELECT * FROM local_world_loot_custody
        WHERE loot_custody_id = ? AND raid_id = ?`).get(custodyId, raidId);
      if (!custody) return { ok: false, code: 'WORLD_LOOT_CUSTODY_NOT_FOUND' };
      if (custody.container_id !== sourceContainerId
        || custody.raid_instance_id !== claimedItem.provenance.raidInstanceId) {
        return { ok: false, code: 'CORPSE_ITEM_MISMATCH' };
      }
      const admission = this.#db.prepare(`SELECT state FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
          AND account_id = ? AND character_id = ?`).get(
        raidId, custody.raid_instance_id, participantId, principal.accountId, principal.characterId,
      );
      if (!admission) return { ok: false, code: 'PARTICIPANT_NOT_ADMITTED' };
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      if (expectedRevision !== custody.snapshot_revision) {
        return {
          ok: false,
          code: 'STALE_WORLD_LOOT_REVISION',
          current_revision: custody.snapshot_revision,
        };
      }
      if (custody.state !== 'AVAILABLE' || custody.claim_available !== 1) {
        return { ok: false, code: 'WORLD_LOOT_CLAIM_UNAVAILABLE' };
      }

      const items = JSON.parse(custody.items_json);
      const sourceItem = items.find((entry) => entry.instanceId === claimedItem.instanceId);
      if (!sourceItem) return { ok: false, code: 'CORPSE_ITEM_UNAVAILABLE' };
      const expectedItem = {
        ...sourceItem,
        provenance: {
          ...sourceItem.provenance,
          transferHistory: [...sourceItem.provenance.transferHistory, operationId],
        },
      };
      if (canonical(expectedItem) !== canonical(claimedItem)) {
        return { ok: false, code: 'CORPSE_ITEM_MISMATCH' };
      }
      if (this.#db.prepare('SELECT 1 FROM local_inventory WHERE instance_id = ?')
        .get(claimedItem.instanceId)) {
        return { ok: false, code: 'ITEM_ALREADY_RETAINED' };
      }
      if (custody.snapshot_revision >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'CORPSE_REVISION_EXHAUSTED' };
      }

      const createdAt = new Date().toISOString();
      const remainingItems = items.filter((entry) => entry.instanceId !== claimedItem.instanceId);
      const nextRevision = custody.snapshot_revision + 1;
      const receipt = {
        ok: true,
        status: 'Committed',
        replayed: false,
        operation_id: operationId,
        custody_id: custodyId,
        source_container_id: sourceContainerId,
        destination_container_id: destinationContainerId,
        item: claimedItem,
        committed_custody_revision: nextRevision,
      };
      this.#db.prepare(`INSERT INTO local_inventory(
        instance_id, account_id, definition_id, quantity, raid_instance_id,
        location_kind, custody_raid_instance_id, provenance_json, acquired_at
      ) VALUES (?, ?, ?, ?, ?, 'raid', ?, ?, ?)`).run(
        claimedItem.instanceId, principal.accountId, claimedItem.definitionId,
        claimedItem.quantity, custody.raid_instance_id, custody.raid_instance_id,
        JSON.stringify(claimedItem.provenance), createdAt,
      );
      this.#db.prepare(`UPDATE local_world_loot_custody
        SET items_json = ?, snapshot_revision = ?, claim_available = ?, state = ?
        WHERE loot_custody_id = ? AND snapshot_revision = ?`).run(
        JSON.stringify(remainingItems), nextRevision, remainingItems.length > 0 ? 1 : 0,
        remainingItems.length > 0 ? 'AVAILABLE' : 'CLAIMED', custodyId, custody.snapshot_revision,
      );
      this.#db.prepare(`INSERT INTO local_world_loot_claims(
        operation_id, payload_digest, loot_custody_id, raid_id, raid_instance_id,
        participant_id, account_id, instance_id, receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
        operationId, payloadDigest, custodyId, raidId, custody.raid_instance_id,
        participantId, principal.accountId, claimedItem.instanceId, JSON.stringify(receipt), createdAt,
      );
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('WORLD_LOOT_CLAIM_COMMITTED', ?, ?, ?)`)
        .run(principal.accountId, operationId, createdAt);
      this.#commitLootOperation(operationRecord, receipt, createdAt);
      return receipt;
    });
  }

  getSecurityIncidents(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    return this.#db.prepare(`SELECT consequence_id, event_id, raid_id, raid_instance_id,
      participant_id, victim_entity_id, incident_type, created_at
      FROM local_security_incidents WHERE account_id = ? ORDER BY created_at, consequence_id`)
      .all(accountId);
  }

  getSecurityProbation(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    const row = this.#db.prepare(`SELECT p.status, p.source_event_id, p.source_raid_id,
      p.source_raid_instance_id, p.started_at, p.cleared_in_raid_instance_id, p.cleared_at,
      i.consequence_id FROM local_security_probation p
      LEFT JOIN local_security_incidents i ON i.event_id = p.source_event_id AND i.account_id = p.account_id
      WHERE p.account_id = ?`).get(accountId);
    if (!row) {
      return {
        status: 'CLEARED',
        active: false,
        consequence_id: null,
        effect: 'NONE',
        reason: null,
        source_event_id: null,
        source_raid_id: null,
        source_raid_instance_id: null,
        started_at: null,
        recovery_condition: this.#securityPolicy.recovery,
        recovery_requirement: this.#securityPolicy.recovery_raid_requirement,
        cleared_in_raid_instance_id: null,
        cleared_at: null,
      };
    }
    const active = row.status === 'ACTIVE';
    return {
      ...row,
      active,
      effect: active ? this.#securityPolicy.effect : 'NONE',
      reason: active ? this.#securityPolicy.trigger : null,
      recovery_condition: this.#securityPolicy.recovery,
      recovery_requirement: this.#securityPolicy.recovery_raid_requirement,
    };
  }

  acceptMissionWithSecurityGate(accountId, accept) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    if (typeof accept !== 'function') throw new TypeError('synchronous acceptance is required');
    return this.#transaction(() => {
      if (this.#db.prepare(`SELECT 1 FROM local_security_probation
        WHERE account_id = ? AND status = 'ACTIVE'`).get(accountId)) {
        return { ok: false, code: 'SECURITY_PROBATION_ACTIVE' };
      }
      const result = accept();
      if (result && typeof result.then === 'function') {
        throw new TypeError('mission acceptance must be synchronous');
      }
      return result;
    });
  }

  bindMissionEligibilityResolver(resolver) {
    this.#assertOpen();
    if (typeof resolver !== 'function' || this.#missionEligibilityResolver) {
      throw new TypeError('exactly one local mission eligibility resolver may be bound');
    }
    this.#missionEligibilityResolver = resolver;
    return () => {
      if (this.#missionEligibilityResolver === resolver) this.#missionEligibilityResolver = null;
    };
  }

  withMissionProgressLock(callback) {
    if (typeof callback !== 'function') throw new TypeError('synchronous mission callback is required');
    return this.#transaction(() => {
      const result = callback();
      if (result && typeof result.then === 'function') throw new TypeError('mission callback must be synchronous');
      return result;
    });
  }

  isMissionProgressLocked() {
    this.#assertOpen();
    return this.#db.isTransaction;
  }

  getPendingMissionEvents(accountId) {
    this.#assertOpen();
    requireId(accountId, 'account id');
    return this.#db.prepare(`SELECT o.server_sequence, o.event_id, o.account_id, o.character_id,
      o.raid_id, o.raid_instance_id, o.participant_id, o.admission_id, o.map_id, o.event_type,
      COALESCE(e.state, 'UNKNOWN') AS eligibility_state, e.goal_id, e.goal_version,
      e.acceptance_id, e.objective_id, e.event_type AS eligibility_event_type
      FROM local_mission_outbox o LEFT JOIN local_mission_event_eligibility e ON e.event_id = o.event_id
      WHERE o.account_id = ? AND o.status = 'PENDING' ORDER BY o.server_sequence`)
      .all(accountId);
  }

  acknowledgeMissionEvent(eventId) {
    this.#assertOpen();
    requireId(eventId, 'mission event id');
    const acknowledge = () => {
      const now = new Date().toISOString();
      const result = this.#db.prepare(`UPDATE local_mission_outbox
        SET status = 'PROCESSED', processed_at = ?
        WHERE event_id = ? AND status = 'PENDING'`).run(now, eventId);
      return Number(result.changes) === 1;
    };
    return this.#db.isTransaction ? acknowledge() : this.#transaction(acknowledge);
  }

  getExtractionStatus({ raidId, principal, result, snapshot }) {
    this.#assertOpen();
    const request = normalizeExtraction({ raidId, principal, result, snapshot });
    const prior = this.#db.prepare(`SELECT * FROM local_extractions
      WHERE idempotency_key = ? AND account_id = ? AND character_id = ?`)
      .get(request.idempotency_key, request.account_id, request.character_id);
    if (!prior) return { ok: true, state: 'UNKNOWN' };
    if (prior.payload_digest !== digest(request)) {
      return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
    }
    return { ok: true, state: 'COMMITTED', receipt: JSON.parse(prior.receipt_json) };
  }

  settleExtraction({ raidId, principal, result, snapshot }) {
    const request = normalizeExtraction({ raidId, principal, result, snapshot });
    const payloadDigest = digest(request);
    const receipt = this.#transaction(() => {
      if (this.#db.prepare('SELECT 1 FROM local_losses WHERE idempotency_key = ?')
        .get(request.idempotency_key)) {
        return { ok: false, code: 'TERMINAL_OUTCOME_CONFLICT' };
      }
      const prior = this.#db.prepare('SELECT * FROM local_extractions WHERE idempotency_key = ?')
        .get(request.idempotency_key);
      if (prior) {
        if (prior.payload_digest !== payloadDigest) {
          return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
        }
        return { ...JSON.parse(prior.receipt_json), replayed: true };
      }
      const priorParticipant = this.#db.prepare(`SELECT settlement_id FROM local_extractions
        WHERE raid_instance_id = ? AND participant_id = ?`)
        .get(request.raid_instance_id, request.participant_id);
      if (priorParticipant) return { ok: false, code: 'DUPLICATE_EXTRACTION' };
      if (this.#db.prepare(`SELECT 1 FROM local_losses
        WHERE raid_instance_id = ? AND participant_id = ?`)
        .get(request.raid_instance_id, request.participant_id)) {
        return { ok: false, code: 'TERMINAL_OUTCOME_CONFLICT' };
      }
      const admission = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ? AND account_id = ? AND character_id = ?`)
        .get(request.raid_id, request.raid_instance_id, request.participant_id,
          request.account_id, request.character_id);
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      if (this.#catalog) {
        if (request.items.some((item) => {
          const definition = this.#catalog.items.get(item.definition_id);
          return !definition || item.quantity > definition.max_stack_quantity;
        })) {
          return { ok: false, code: 'ITEM_DEFINITION_NOT_APPROVED' };
        }
        const accountSlots = this.#db.prepare(`SELECT COUNT(*) AS count FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account'`).get(request.account_id).count;
        if (accountSlots + request.items.length > this.#catalog.stashCapacitySlots) {
          return { ok: false, code: 'STASH_CAPACITY_EXCEEDED' };
        }
      }

      const currentRaidItems = this.#db.prepare(`SELECT instance_id, account_id, definition_id, quantity,
        provenance_json FROM local_inventory
        WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?`)
        .all(request.account_id, request.raid_instance_id);
      if (this.#needsMagazineAuthority(currentRaidItems)) {
        return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_loot_operations
        WHERE raid_instance_id = ? AND participant_id = ? AND (status = 'Pending' OR mutation_applied = 0) LIMIT 1`)
        .get(request.raid_instance_id, request.participant_id)) {
        return { ok: false, code: 'LOOT_OPERATION_PENDING' };
      }
      const currentItems = new Map(currentRaidItems.map((item) => [item.instance_id, item]));
      const weaponCarried = currentRaidItems.some((item) =>
        this.#catalog?.items.get(item.definition_id)?.category === 'weapon');
      const retainedIds = new Set(request.items.map((item) => item.instance_id));
      const consumedAmmo = [];
      for (const item of request.items) {
        const existingItem = this.#db.prepare(`SELECT instance_id, account_id, definition_id, quantity,
          location_kind, custody_raid_instance_id, provenance_json
          FROM local_inventory WHERE instance_id = ?`).get(item.instance_id);
        if (!existingItem) {
          if (this.#catalog) {
            return { ok: false, code: 'ITEM_CUSTODY_NOT_FOUND', instance_id: item.instance_id };
          }
          if (item.provenance.raidInstanceId !== request.raid_instance_id) {
            return { ok: false, code: 'ITEM_PROVENANCE_INVALID', instance_id: item.instance_id };
          }
          continue;
        }
        if (existingItem.account_id !== request.account_id
          || existingItem.location_kind !== 'raid'
          || existingItem.custody_raid_instance_id !== request.raid_instance_id) {
          return { ok: false, code: 'ITEM_ALREADY_RETAINED', instance_id: item.instance_id };
        }
        const storedProvenance = JSON.parse(existingItem.provenance_json);
        const normalizedStored = { ...storedProvenance, transferHistory: storedProvenance.transferHistory ?? [] };
        const normalizedSnapshot = { ...item.provenance, transferHistory: item.provenance.transferHistory ?? [] };
        if (existingItem.definition_id !== item.definition_id
          || canonical(normalizedStored) !== canonical(normalizedSnapshot)
          || item.quantity > existingItem.quantity
          || (item.quantity < existingItem.quantity
            && (weaponCarried || this.#catalog?.items.get(item.definition_id)?.category !== 'ammunition'))) {
          return { ok: false, code: 'ITEM_SNAPSHOT_MISMATCH', instance_id: item.instance_id };
        }
        if (item.quantity < existingItem.quantity) {
          consumedAmmo.push({
            instance_id: item.instance_id,
            definition_id: item.definition_id,
            previous_quantity: existingItem.quantity,
            retained_quantity: item.quantity,
            consumed_quantity: existingItem.quantity - item.quantity,
          });
        }
      }
      const currentProfile = currentRaidItems.length || request.items.length
        ? this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
          .get(request.account_id)
        : null;
      const currentProfileRevision = currentProfile?.revision ?? 0;
      const profileChanges = currentRaidItems.length > 0 || request.items.length > 0;
      if (profileChanges && currentProfileRevision >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'PROFILE_REVISION_EXHAUSTED', current_revision: currentProfileRevision };
      }
      let eligibility = null;
      if (this.#missionEligibilityResolver) {
        try {
          eligibility = this.#missionEligibilityResolver({
            account_id: request.account_id,
            character_id: request.character_id,
            map_id: admission.map_id,
          });
        } catch {
          return { ok: false, code: 'MISSION_PROGRESS_UNAVAILABLE' };
        }
        if (!isRecord(eligibility) || !['ELIGIBLE', 'INELIGIBLE', 'UNMAPPED'].includes(eligibility.state)
          || (eligibility.state === 'ELIGIBLE'
            && (!validId(eligibility.goal_id) || !Number.isSafeInteger(eligibility.goal_version)
              || eligibility.goal_version < 1 || !validId(eligibility.acceptance_id)
              || !validId(eligibility.objective_id) || !validId(eligibility.event_type)))) {
          return { ok: false, code: 'MISSION_PROGRESS_UNAVAILABLE' };
        }
      }
      const settlementId = `local_${randomUUID()}`;
      const retainedItemIds = request.items.map((item) => item.instance_id);
      const lostItemIds = currentRaidItems
        .filter((item) => !retainedIds.has(item.instance_id))
        .map((item) => item.instance_id);
      const receipt = {
        ok: true,
        settlement_id: settlementId,
        replayed: false,
        retained_item_ids: retainedItemIds,
        lost_item_ids: lostItemIds,
      };
      const createdAt = new Date().toISOString();
      this.#db.prepare(`INSERT INTO local_extractions(
        settlement_id, idempotency_key, payload_digest, raid_id, raid_instance_id,
        participant_id, account_id, character_id, receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
        settlementId, request.idempotency_key, payloadDigest, request.raid_id,
        request.raid_instance_id, request.participant_id, request.account_id,
        request.character_id, JSON.stringify(receipt), createdAt,
      );
      this.#db.prepare(`UPDATE local_inventory SET location_kind = 'lost', custody_raid_instance_id = NULL
        WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?`)
        .run(request.account_id, request.raid_instance_id);
      for (const item of request.items) {
        if (currentItems.has(item.instance_id)) {
          this.#db.prepare(`UPDATE local_inventory SET location_kind = 'account', custody_raid_instance_id = NULL,
            quantity = ?
            WHERE instance_id = ? AND account_id = ? AND location_kind = 'lost'`)
            .run(item.quantity, item.instance_id, request.account_id);
        } else {
          this.#db.prepare(`INSERT INTO local_inventory(
            instance_id, account_id, definition_id, quantity, raid_instance_id,
            location_kind, custody_raid_instance_id, provenance_json, acquired_at
          ) VALUES (?, ?, ?, ?, ?, 'account', NULL, ?, ?)`).run(
            item.instance_id, request.account_id, item.definition_id, item.quantity,
            request.raid_instance_id, JSON.stringify(item.provenance), createdAt,
          );
        }
        this.#db.prepare(`INSERT INTO local_extraction_items(
          settlement_id, instance_id, definition_id, quantity
        ) VALUES (?, ?, ?, ?)`).run(settlementId, item.instance_id, item.definition_id, item.quantity);
      }
      this.#db.prepare(`UPDATE local_admissions SET state = 'EXTRACTED'
        WHERE raid_instance_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
        .run(request.raid_instance_id, request.participant_id);
      this.#db.prepare(`INSERT INTO local_mission_outbox(
        event_id, account_id, character_id, raid_id, raid_instance_id, participant_id,
        admission_id, map_id, event_type, status, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, 'shipboard.raid.extracted', 'PENDING', ?)`).run(
        settlementId, request.account_id, request.character_id, request.raid_id,
        request.raid_instance_id, request.participant_id, admission.admission_id,
        admission.map_id, createdAt,
      );
      if (eligibility) {
        this.#db.prepare(`INSERT INTO local_mission_event_eligibility(
          event_id, state, goal_id, goal_version, acceptance_id, objective_id, event_type
        ) VALUES (?, ?, ?, ?, ?, ?, ?)`).run(
          settlementId, eligibility.state, eligibility.goal_id ?? null,
          eligibility.goal_version ?? null, eligibility.acceptance_id ?? null,
          eligibility.objective_id ?? null, eligibility.event_type ?? null,
        );
      }
      if (profileChanges) {
        const nextRevision = currentProfileRevision + 1;
        const available = new Set(this.#db.prepare(`SELECT instance_id FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account'`).all(request.account_id)
          .map(({ instance_id }) => instance_id));
        const nextSlots = (currentProfile?.slots_json ? JSON.parse(currentProfile.slots_json) : [])
          .filter((slot) => available.has(slot.instance_id));
        this.#db.prepare(`INSERT INTO local_profiles(account_id, revision, slots_json)
          VALUES (?, ?, ?)
          ON CONFLICT(account_id) DO UPDATE SET revision = excluded.revision, slots_json = excluded.slots_json`)
          .run(request.account_id, nextRevision, JSON.stringify(nextSlots));
      }
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('EXTRACTION_COMMITTED', ?, ?, ?)`).run(
        request.account_id, settlementId, createdAt,
      );
      for (const consumed of consumedAmmo) {
        this.#db.prepare(`INSERT INTO local_extraction_ammo_consumption(
          settlement_id, instance_id, definition_id, previous_quantity, retained_quantity, consumed_quantity
        ) VALUES (?, ?, ?, ?, ?, ?)`).run(
          settlementId, consumed.instance_id, consumed.definition_id, consumed.previous_quantity,
          consumed.retained_quantity, consumed.consumed_quantity,
        );
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('EXTRACTION_AMMO_CONSUMED', ?, ?, ?)`)
          .run(request.account_id, settlementId, createdAt);
      }
      const probation = this.#db.prepare(`SELECT source_raid_instance_id, started_at
        FROM local_security_probation WHERE account_id = ? AND status = 'ACTIVE'`)
        .get(request.account_id);
      if (probation && probation.source_raid_instance_id !== request.raid_instance_id
        && admission.created_at >= probation.started_at) {
        this.#db.prepare(`UPDATE local_security_probation
          SET status = 'CLEARED', cleared_in_raid_instance_id = ?, cleared_at = ?,
            revision = revision + 1
          WHERE account_id = ? AND status = 'ACTIVE'`).run(
          request.raid_instance_id, createdAt, request.account_id,
        );
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('CIVILIAN_PROBATION_CLEARED', ?, ?, ?)`)
          .run(request.account_id, settlementId, createdAt);
      }
      if (lostItemIds.length) {
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('RAID_ITEMS_LOST', ?, ?, ?)`).run(
          request.account_id, request.raid_instance_id, createdAt,
        );
      }
      return receipt;
    });
    if (receipt.ok !== true) return receipt;
    return {
      ...receipt,
      retained_inventory: this.#readProfile(request.account_id),
    };
  }

  recordRaidLoss({ raidId, principal, result }) {
    const request = normalizeRaidLoss({ raidId, principal, result });
    const payloadDigest = digest(request);
    return this.#transaction(() => {
      const prior = this.#db.prepare('SELECT payload_digest, receipt_json FROM local_losses WHERE idempotency_key = ?')
        .get(request.idempotency_key);
      if (prior) {
        if (prior.payload_digest !== payloadDigest) {
          return { ok: false, code: 'IDEMPOTENCY_KEY_CONFLICT' };
        }
        return { ...JSON.parse(prior.receipt_json), replayed: true };
      }
      if (this.#db.prepare('SELECT 1 FROM local_extractions WHERE idempotency_key = ?')
        .get(request.idempotency_key)) {
        return { ok: false, code: 'TERMINAL_OUTCOME_CONFLICT' };
      }
      const priorLossParticipant = this.#db.prepare(`SELECT 1 FROM local_losses
        WHERE raid_instance_id = ? AND participant_id = ?`)
        .get(request.raid_instance_id, request.participant_id);
      const priorExtractionParticipant = this.#db.prepare(`SELECT 1 FROM local_extractions
        WHERE raid_instance_id = ? AND participant_id = ?`)
        .get(request.raid_instance_id, request.participant_id);
      if (priorLossParticipant || priorExtractionParticipant) {
        return { ok: false, code: 'TERMINAL_OUTCOME_CONFLICT' };
      }

      const admission = this.#db.prepare(`SELECT * FROM local_admissions
        WHERE raid_id = ? AND raid_instance_id = ? AND participant_id = ?
          AND account_id = ? AND character_id = ?`).get(
        request.raid_id, request.raid_instance_id, request.participant_id,
        request.account_id, request.character_id,
      );
      if (!admission) return { ok: false, code: 'ADMISSION_NOT_FOUND' };
      if (admission.state !== 'ADMITTED') return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      const carriedItems = this.#db.prepare(`SELECT instance_id, definition_id FROM local_inventory
        WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?
        ORDER BY instance_id`).all(request.account_id, request.raid_instance_id);
      if (this.#needsMagazineAuthority(carriedItems)) {
        return { ok: false, code: 'WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE' };
      }
      if (this.#db.prepare(`SELECT 1 FROM local_loot_operations
        WHERE raid_instance_id = ? AND participant_id = ? AND (status = 'Pending' OR mutation_applied = 0) LIMIT 1`)
        .get(request.raid_instance_id, request.participant_id)) {
        return { ok: false, code: 'LOOT_OPERATION_PENDING' };
      }
      const lostItemIds = carriedItems.map(({ instance_id }) => instance_id);
      const currentProfile = this.#db.prepare('SELECT revision, slots_json FROM local_profiles WHERE account_id = ?')
        .get(request.account_id);
      const currentRevision = currentProfile?.revision ?? 0;
      if (carriedItems.length && currentRevision >= Number.MAX_SAFE_INTEGER) {
        return { ok: false, code: 'PROFILE_REVISION_EXHAUSTED', current_revision: currentRevision };
      }

      const createdAt = new Date().toISOString();
      const finalized = this.#db.prepare(`UPDATE local_admissions SET state = 'LOST'
        WHERE raid_instance_id = ? AND participant_id = ? AND state = 'ADMITTED'`)
        .run(request.raid_instance_id, request.participant_id);
      if (Number(finalized.changes) !== 1) return { ok: false, code: 'ADMISSION_ALREADY_FINALIZED' };
      this.#db.prepare(`UPDATE local_inventory SET location_kind = 'lost', custody_raid_instance_id = NULL
        WHERE account_id = ? AND location_kind = 'raid' AND custody_raid_instance_id = ?`)
        .run(request.account_id, request.raid_instance_id);

      if (carriedItems.length) {
        const available = new Set(this.#db.prepare(`SELECT instance_id FROM local_inventory
          WHERE account_id = ? AND location_kind = 'account'`).all(request.account_id)
          .map(({ instance_id }) => instance_id));
        const nextSlots = (currentProfile?.slots_json ? JSON.parse(currentProfile.slots_json) : [])
          .filter((slot) => available.has(slot.instance_id));
        this.#db.prepare(`INSERT INTO local_profiles(account_id, revision, slots_json)
          VALUES (?, ?, ?)
          ON CONFLICT(account_id) DO UPDATE SET revision = excluded.revision, slots_json = excluded.slots_json`)
          .run(request.account_id, currentRevision + 1, JSON.stringify(nextSlots));
      }

      const lossId = `local_loss_${randomUUID()}`;
      const receipt = {
        ok: true,
        state: 'COMMITTED',
        outcome: request.outcome,
        loss_id: lossId,
        replayed: false,
        account_id: request.account_id,
        raid_instance_id: request.raid_instance_id,
        participant_id: request.participant_id,
        lost_item_ids: lostItemIds,
        retained_item_ids: [],
        retained_inventory: this.#readProfile(request.account_id),
      };
      this.#db.prepare(`INSERT INTO local_losses(
        loss_id, idempotency_key, payload_digest, raid_id, raid_instance_id,
        participant_id, account_id, character_id, outcome, lost_item_ids_json,
        receipt_json, created_at
      ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`).run(
        lossId, request.idempotency_key, payloadDigest, request.raid_id,
        request.raid_instance_id, request.participant_id, request.account_id,
        request.character_id, request.outcome, JSON.stringify(lostItemIds),
        JSON.stringify(receipt), createdAt,
      );
      this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
        VALUES ('RAID_LOSS_COMMITTED', ?, ?, ?)`)
        .run(request.account_id, lossId, createdAt);
      if (lostItemIds.length) {
        this.#db.prepare(`INSERT INTO local_audit(event, account_id, reference_id, created_at)
          VALUES ('RAID_ITEMS_LOST', ?, ?, ?)`)
          .run(request.account_id, request.raid_instance_id, createdAt);
      }
      return receipt;
    });
  }

  close() {
    if (this.#closed) return;
    this.#db.close();
    this.#closed = true;
  }
}

export function createLocalPlayerStore(filename, options) {
  return new LocalPlayerStore(filename, options);
}

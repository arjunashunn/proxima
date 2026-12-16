import { createHash } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';

const ID = /^[a-z0-9][a-z0-9._-]{0,127}$/;
const RAID_ID = /^(?!0{32}$)[0-9a-f]{32}$/;
const VERSION = /^[0-9]+\.[0-9]+\.[0-9]+$/;
const MAX_TIME = 24 * 60 * 60 * 1000;

function assert(condition, message) {
  if (!condition) throw new Error(message);
}

function keys(object, names) {
  return object && typeof object === 'object' && !Array.isArray(object) &&
    Object.keys(object).length === names.length && names.every((name) => Object.hasOwn(object, name));
}

function integer(value, min, max) {
  return Number.isSafeInteger(value) && value >= min && value <= max;
}

function text(value, max) {
  return typeof value === 'string' && value.length > 0 && value.length <= max && value.trim() === value;
}

function identifier(value) {
  return typeof value === 'string' && ID.test(value);
}

function version(value) {
  return typeof value === 'string' && VERSION.test(value);
}

const REQUIRED_EVENT_KEYS = Object.freeze([
  'event_id', 'map_id', 'title', 'notice', 'start_min_ms', 'start_max_ms', 'warning_ms', 'duration_ms',
]);
const OPTIONAL_EVENT_KEYS = new Set(['category', 'trigger', 'gameplay_effects', 'reward_modifier']);

function eventKeys(object) {
  if (!object || typeof object !== 'object' || Array.isArray(object)) return false;
  if (!REQUIRED_EVENT_KEYS.every((name) => Object.hasOwn(object, name))) return false;
  return Object.keys(object).every((name) => REQUIRED_EVENT_KEYS.includes(name) || OPTIONAL_EVENT_KEYS.has(name));
}

// Produces a normalized immutable content revision; unknown fields cannot sneak in effects.
export function parseEventCatalog(document, gameplayCatalog) {
  assert(keys(document, ['schema_version', 'event_catalog_id', 'event_catalog_version',
    'gameplay_catalog_id', 'gameplay_catalog_version', 'events']) && document.schema_version === 1,
  'Invalid event catalog envelope');
  assert(identifier(document.event_catalog_id) && version(document.event_catalog_version) &&
    identifier(document.gameplay_catalog_id) && version(document.gameplay_catalog_version),
  'Invalid event catalog identity');
  assert(gameplayCatalog && document.gameplay_catalog_id === gameplayCatalog.catalog_id &&
    document.gameplay_catalog_version === gameplayCatalog.catalog_version &&
    Array.isArray(gameplayCatalog.extractions), 'Gameplay catalog mismatch');
  const maps = new Set(gameplayCatalog.extractions.map((entry) => entry.map_id));
  assert(Array.isArray(document.events) && document.events.length > 0 && document.events.length <= 128,
    'Invalid event list');
  const ids = new Set();
  const events = document.events.map((entry) => {
    assert(eventKeys(entry) && identifier(entry.event_id) && identifier(entry.map_id) &&
      maps.has(entry.map_id) && !ids.has(entry.event_id) && text(entry.title, 100) &&
      text(entry.notice, 240), 'Invalid event definition');
    assert(integer(entry.start_min_ms, 1, MAX_TIME) &&
      integer(entry.start_max_ms, entry.start_min_ms, MAX_TIME) &&
      integer(entry.warning_ms, 1, entry.start_min_ms - 1) &&
      integer(entry.duration_ms, 1, MAX_TIME) &&
      entry.start_max_ms + entry.duration_ms <= MAX_TIME, 'Invalid event timing');
    ids.add(entry.event_id);
    return Object.freeze({ event_id: entry.event_id, map_id: entry.map_id, title: entry.title,
      notice: entry.notice, start_min_ms: entry.start_min_ms, start_max_ms: entry.start_max_ms,
      warning_ms: entry.warning_ms, duration_ms: entry.duration_ms });
  }).sort((a, b) => a.event_id < b.event_id ? -1 : a.event_id > b.event_id ? 1 : 0);
  const normalized = { schema_version: 1, event_catalog_id: document.event_catalog_id,
    event_catalog_version: document.event_catalog_version, gameplay_catalog_id: document.gameplay_catalog_id,
    gameplay_catalog_version: document.gameplay_catalog_version, events: Object.freeze(events) };
  return Object.freeze(normalized);
}

function hash(value) {
  return createHash('sha256').update(value, 'utf8').digest('hex');
}

function project(catalog, raidId, mapId, elapsed, revision) {
  const events = catalog.events.filter((event) => event.map_id === mapId).map((event) => {
    // Independent streams prevent adding another event from changing an existing event's start.
    const seed = hash(JSON.stringify([catalog.event_catalog_id, catalog.event_catalog_version, raidId, event.event_id]));
    const offset = Number(BigInt(`0x${seed.slice(0, 13)}`) %
      BigInt(event.start_max_ms - event.start_min_ms + 1));
    const start = event.start_min_ms + offset;
    const warning = start - event.warning_ms;
    const end = start + event.duration_ms;
    const phase = elapsed < warning ? 'upcoming' : elapsed < start ? 'warning' :
      elapsed < end ? 'active' : 'complete';
    return { event_id: event.event_id, title: event.title, notice: event.notice,
      warning_ms: warning, start_ms: start, end_ms: end, phase };
  });
  return { raid_id: raidId, map_id: mapId, event_catalog_id: catalog.event_catalog_id,
    event_catalog_version: catalog.event_catalog_version, elapsed_ms: elapsed, revision, events };
}

/**
 * Trusted server-only library, not an admission or authentication boundary.
 * The host must supply elapsed time from a durable authoritative raid clock.
 */
export class RaidEventScheduler {
  constructor(databasePath, document, gameplayCatalog) {
    assert(typeof databasePath === 'string' && databasePath.length > 0, 'Database path required');
    this.catalog = parseEventCatalog(document, gameplayCatalog);
    this.catalogHash = hash(JSON.stringify(this.catalog));
    this.db = new DatabaseSync(databasePath);
    try {
      this.db.exec(`CREATE TABLE IF NOT EXISTS raid_event_schedules (
        raid_id TEXT PRIMARY KEY, map_id TEXT NOT NULL, catalog_hash TEXT NOT NULL,
        elapsed_ms INTEGER NOT NULL CHECK(elapsed_ms >= 0),
        revision INTEGER NOT NULL CHECK(revision >= 0)
      ) STRICT;
      CREATE TABLE IF NOT EXISTS raid_event_transitions (
        raid_id TEXT NOT NULL, event_id TEXT NOT NULL,
        phase TEXT NOT NULL CHECK(phase IN ('warning', 'active', 'complete')),
        at_ms INTEGER NOT NULL CHECK(at_ms > 0),
        PRIMARY KEY (raid_id, event_id, phase)
      ) STRICT;
      CREATE TABLE IF NOT EXISTS raid_event_delivery (
        transition_id TEXT PRIMARY KEY, raid_id TEXT NOT NULL, event_id TEXT NOT NULL,
        phase TEXT NOT NULL, at_ms INTEGER NOT NULL, binding_json TEXT NOT NULL,
        status TEXT NOT NULL CHECK(status IN ('PENDING', 'ACKNOWLEDGED', 'HISTORICAL')),
        receipt_json TEXT, commit_id TEXT UNIQUE,
        UNIQUE (raid_id, event_id, phase),
        CHECK ((status = 'ACKNOWLEDGED' AND receipt_json IS NOT NULL AND commit_id IS NOT NULL)
          OR (status IN ('PENDING', 'HISTORICAL') AND receipt_json IS NULL AND commit_id IS NULL))
      ) STRICT;
      CREATE TABLE IF NOT EXISTS raid_event_delivery_upgrades (
        raid_id TEXT PRIMARY KEY
      ) STRICT`);
    } catch (error) {
      this.db.close();
      throw error;
    }
  }

  close() { this.db.close(); }

  readRow(raidId) {
    assert(typeof raidId === 'string' && RAID_ID.test(raidId), 'Invalid raid ID');
    const row = this.db.prepare('SELECT * FROM raid_event_schedules WHERE raid_id = ?').get(raidId);
    assert(row, 'Unknown raid schedule');
    assert(row.catalog_hash === this.catalogHash &&
      this.catalog.events.some((event) => event.map_id === row.map_id) &&
      integer(row.elapsed_ms, 0, MAX_TIME) && integer(row.revision, 0, Number.MAX_SAFE_INTEGER),
    'Schedule content mismatch or corrupt state');
    return row;
  }

  snapshot(raidId) {
    const row = this.readRow(raidId);
    return project(this.catalog, raidId, row.map_id, row.elapsed_ms, row.revision);
  }

  history(raidId) {
    this.readRow(raidId);
    return this.db.prepare(`SELECT event_id, phase, at_ms FROM raid_event_transitions
      WHERE raid_id = ? ORDER BY at_ms, event_id, phase`).all(raidId)
      .map((row) => ({ event_id: row.event_id, phase: row.phase, at_ms: row.at_ms }));
  }

  #binding(raidId, row, eventId, phase, atMs) {
    const data = { schema_version: 1, raid_id: raidId, map_id: row.map_id,
      catalog_hash: row.catalog_hash, event_id: eventId, phase, at_ms: atMs };
    return { ...data, transition_id: hash(JSON.stringify(data)) };
  }

  #insertDelivery(raidId, row, eventId, phase, atMs, status) {
    const binding = this.#binding(raidId, row, eventId, phase, atMs);
    this.db.prepare(`INSERT INTO raid_event_delivery
      (transition_id, raid_id, event_id, phase, at_ms, binding_json, status)
      VALUES (?, ?, ?, ?, ?, ?, ?)`).run(binding.transition_id, raidId, eventId, phase,
      atMs, JSON.stringify(binding), status);
  }

  // Pre-outbox transitions were informational and must never be delivered as new effects.
  #markLegacyTransitions(raidId, row) {
    if (!this.db.prepare('SELECT 1 FROM raid_event_delivery_upgrades WHERE raid_id = ?').get(raidId)) {
      const historical = this.db.prepare(`SELECT event_id, phase, at_ms
        FROM raid_event_transitions WHERE raid_id = ?`).all(raidId);
      for (const transition of historical) {
        this.#insertDelivery(raidId, row, transition.event_id, transition.phase, transition.at_ms, 'HISTORICAL');
      }
      this.db.prepare('INSERT INTO raid_event_delivery_upgrades (raid_id) VALUES (?)').run(raidId);
    }
    this.#assertDeliveryCoverage(raidId);
  }

  #assertDeliveryCoverage(raidId) {
    assert(this.db.prepare('SELECT 1 FROM raid_event_delivery_upgrades WHERE raid_id = ?').get(raidId),
      'Event delivery requires schedule recovery');
    const mismatch = this.db.prepare(`SELECT 1 FROM raid_event_transitions t
      LEFT JOIN raid_event_delivery d ON d.raid_id = t.raid_id AND d.event_id = t.event_id AND d.phase = t.phase
      WHERE t.raid_id = ? AND (d.transition_id IS NULL OR d.at_ms != t.at_ms)
      UNION ALL SELECT 1 FROM raid_event_delivery d LEFT JOIN raid_event_transitions t
      ON t.raid_id = d.raid_id AND t.event_id = d.event_id AND t.phase = d.phase
      WHERE d.raid_id = ? AND t.raid_id IS NULL LIMIT 1`).get(raidId, raidId);
    assert(!mismatch, 'Event delivery journal mismatch');
  }

  deliveryStatus(raidId) {
    this.readRow(raidId);
    this.#assertDeliveryCoverage(raidId);
    return this.db.prepare(`SELECT transition_id, event_id, phase, at_ms, status
      FROM raid_event_delivery WHERE raid_id = ? ORDER BY at_ms, event_id, phase`).all(raidId)
      .map((row) => ({ ...row }));
  }

  deliveryReceipt(raidId, transitionId) {
    const row = this.readRow(raidId);
    this.#assertDeliveryCoverage(raidId);
    assert(typeof transitionId === 'string' && /^[0-9a-f]{64}$/.test(transitionId),
      'Invalid event transition ID');
    const delivery = this.db.prepare(`SELECT * FROM raid_event_delivery
      WHERE raid_id = ? AND transition_id = ?`).get(raidId, transitionId);
    assert(delivery, 'Unknown event transition');
    const binding = this.#binding(raidId, row, delivery.event_id, delivery.phase, delivery.at_ms);
    assert(binding.transition_id === transitionId && delivery.binding_json === JSON.stringify(binding),
      'Invalid event delivery binding');
    if (delivery.status !== 'ACKNOWLEDGED') return null;
    const proof = JSON.parse(delivery.receipt_json);
    const baseKeys = ['schema_version', 'status', 'transition_id', 'binding_digest', 'commit_id', 'commit_digest'];
    const validVersion = (proof.schema_version === 1 && keys(proof, baseKeys)) ||
      (proof.schema_version === 2 && keys(proof, [...baseKeys, 'purpose']) &&
        proof.purpose === 'TRANSITION_DELIVERY_ONLY');
    assert(validVersion && proof.status === 'COMMITTED' && proof.transition_id === transitionId &&
      proof.binding_digest === hash(delivery.binding_json) && proof.commit_id === delivery.commit_id &&
      identifier(proof.commit_id) && typeof proof.commit_digest === 'string' &&
      /^[0-9a-f]{64}$/.test(proof.commit_digest), 'Invalid stored event receipt');
    return proof;
  }

  /**
   * The adapter is a trusted host dependency, never a client-supplied receipt.
   * execute must be durably idempotent; verifyCommitted must independently authenticate
   * the receiver's committed receipt and return its exact binding.
   */
  async deliverNext(raidId, adapter) {
    assert(adapter && typeof adapter.execute === 'function' &&
      typeof adapter.verifyCommitted === 'function', 'Event receiver unavailable');
    const row = this.readRow(raidId);
    this.#assertDeliveryCoverage(raidId);
    const pending = this.db.prepare(`SELECT * FROM raid_event_delivery
      WHERE raid_id = ? AND status = 'PENDING' ORDER BY at_ms, event_id, phase LIMIT 1`).get(raidId);
    if (!pending) return null;
    const binding = this.#binding(raidId, row, pending.event_id, pending.phase, pending.at_ms);
    assert(pending.transition_id === binding.transition_id &&
      pending.binding_json === JSON.stringify(binding), 'Invalid event delivery binding');
    const request = structuredClone(binding);
    const response = await adapter.execute(request);
    const proof = await adapter.verifyCommitted(structuredClone(binding), response);
    const proofKeys = ['schema_version', 'status', 'transition_id', 'binding_digest', 'commit_id', 'commit_digest', 'purpose'];
    assert(keys(proof, proofKeys) && proof.schema_version === 2 &&
      proof.purpose === 'TRANSITION_DELIVERY_ONLY' && proof.status === 'COMMITTED' &&
      proof.transition_id === binding.transition_id && proof.binding_digest === hash(JSON.stringify(binding)) &&
      identifier(proof.commit_id) && typeof proof.commit_digest === 'string' &&
      /^[0-9a-f]{64}$/.test(proof.commit_digest), 'Event receiver receipt unverified');
    const receipt = JSON.stringify(Object.fromEntries(proofKeys.map((key) => [key, proof[key]])));
    this.db.exec('BEGIN IMMEDIATE');
    try {
      const currentRaid = this.readRow(raidId);
      this.#assertDeliveryCoverage(raidId);
      const current = this.db.prepare('SELECT * FROM raid_event_delivery WHERE transition_id = ?')
        .get(binding.transition_id);
      assert(current && current.binding_json === JSON.stringify(binding), 'Event delivery changed');
      if (current.status === 'ACKNOWLEDGED') {
        assert(current.receipt_json === receipt, 'Conflicting event receiver receipt');
      } else {
        assert(current.status === 'PENDING', 'Event delivery is not pending');
        assert(currentRaid.revision === row.revision && currentRaid.elapsed_ms === row.elapsed_ms,
          'Event clock advanced during delivery');
        this.db.prepare(`UPDATE raid_event_delivery SET status = 'ACKNOWLEDGED',
          receipt_json = ?, commit_id = ? WHERE transition_id = ?`).run(receipt, proof.commit_id, binding.transition_id);
      }
      this.db.exec('COMMIT');
      return JSON.parse(receipt);
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }

  // Call only after admission and all recovery/composition gates have succeeded.
  create(raidId, mapId) {
    assert(typeof raidId === 'string' && RAID_ID.test(raidId) &&
      typeof mapId === 'string' && this.catalog.events.some((event) => event.map_id === mapId),
    'Invalid raid or unsupported event map');
    this.db.exec('BEGIN IMMEDIATE');
    try {
      this.db.prepare(`INSERT INTO raid_event_schedules (raid_id, map_id, catalog_hash, elapsed_ms, revision)
        VALUES (?, ?, ?, 0, 0) ON CONFLICT(raid_id) DO NOTHING`).run(raidId, mapId, this.catalogHash);
      const row = this.readRow(raidId);
      assert(row.map_id === mapId, 'Raid already belongs to a different map');
      this.#markLegacyTransitions(raidId, row);
      const result = project(this.catalog, raidId, row.map_id, row.elapsed_ms, row.revision);
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }

  // A stale writer or a clock regression fails closed; equal-time retry is idempotent.
  advance(raidId, elapsedMs, expectedRevision) {
    assert(integer(elapsedMs, 0, MAX_TIME) && integer(expectedRevision, 0, Number.MAX_SAFE_INTEGER - 1),
      'Invalid clock or revision');
    this.db.exec('BEGIN IMMEDIATE');
    try {
      const row = this.readRow(raidId);
      assert(row.revision === expectedRevision, 'Schedule revision conflict');
      assert(elapsedMs >= row.elapsed_ms, 'Raid clock regressed');
      this.#markLegacyTransitions(raidId, row);
      if (elapsedMs !== row.elapsed_ms) {
        const schedule = project(this.catalog, raidId, row.map_id, elapsedMs, row.revision);
        const insert = this.db.prepare(`INSERT INTO raid_event_transitions
          (raid_id, event_id, phase, at_ms) VALUES (?, ?, ?, ?)`);
        for (const event of schedule.events) {
          for (const [phase, at] of [['warning', event.warning_ms], ['active', event.start_ms],
            ['complete', event.end_ms]]) {
            if (at > row.elapsed_ms && at <= elapsedMs) {
              insert.run(raidId, event.event_id, phase, at);
              this.#insertDelivery(raidId, row, event.event_id, phase, at, 'PENDING');
            }
          }
        }
        this.db.prepare('UPDATE raid_event_schedules SET elapsed_ms = ?, revision = ? WHERE raid_id = ?')
          .run(elapsedMs, row.revision + 1, raidId);
      }
      const result = project(this.catalog, raidId, row.map_id, elapsedMs,
        row.revision + (elapsedMs === row.elapsed_ms ? 0 : 1));
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }
}

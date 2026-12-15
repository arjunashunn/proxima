import { DatabaseSync } from 'node:sqlite';
import {
  applyStandingFact,
  createStandingState,
  deriveStandingSnapshot,
  evaluateStandingAccess,
} from '../standing.js';

// Local development only: the verifier is the trust boundary, not the database.
export class SqliteStandingAuthority {
  #db;
  #verifyEvidence;

  constructor({ filename, verifyEvidence }) {
    if (typeof filename !== 'string' || filename.trim().length === 0) {
      throw new TypeError('filename is required');
    }
    if (typeof verifyEvidence !== 'function') {
      throw new TypeError('verifyEvidence is required');
    }
    this.#verifyEvidence = verifyEvidence;
    this.#db = new DatabaseSync(filename);
    try {
      this.#db.exec('PRAGMA busy_timeout = 10000');
      this.#transaction(() => {
        this.#db.exec(`
          CREATE TABLE IF NOT EXISTS faction_standing_meta (
            key TEXT PRIMARY KEY, value TEXT NOT NULL
          );
          CREATE TABLE IF NOT EXISTS faction_standing_states (
            subject_id TEXT NOT NULL,
            target_id TEXT NOT NULL,
            initial_state TEXT NOT NULL,
            current_state TEXT NOT NULL,
            PRIMARY KEY (subject_id, target_id)
          );
          INSERT OR IGNORE INTO faction_standing_meta (key, value)
          VALUES ('schema_version', '1');
        `);
        const version = this.#db.prepare(
          "SELECT value FROM faction_standing_meta WHERE key = 'schema_version'",
        ).get();
        if (version.value !== '1') throw new Error('Unsupported SQLite standing schema version');
      });
    } catch (error) {
      this.#db.close();
      throw error;
    }
  }

  #transaction(operation) {
    this.#db.exec('BEGIN IMMEDIATE');
    try {
      const result = operation();
      this.#db.exec('COMMIT');
      return result;
    } catch (error) {
      this.#db.exec('ROLLBACK');
      throw error;
    }
  }

  #state(subjectId, targetId) {
    const row = this.#db.prepare(
      'SELECT current_state FROM faction_standing_states WHERE subject_id = ? AND target_id = ?',
    ).get(subjectId, targetId);
    if (!row) throw new Error('Standing state not initialized');
    return JSON.parse(row.current_state);
  }

  // Initialization is an administrative operation, not a player-facing API.
  initialize(options) {
    const state = createStandingState(options);
    const encoded = JSON.stringify(state);
    return this.#transaction(() => {
      const row = this.#db.prepare(
        'SELECT initial_state, current_state FROM faction_standing_states WHERE subject_id = ? AND target_id = ?',
      ).get(state.subjectId, state.targetId);
      if (row) {
        if (row.initial_state !== encoded) throw new Error('Standing initialization conflicts with existing state');
        return JSON.parse(row.current_state);
      }
      this.#db.prepare(`
        INSERT INTO faction_standing_states (subject_id, target_id, initial_state, current_state)
        VALUES (?, ?, ?, ?)
      `).run(state.subjectId, state.targetId, encoded, encoded);
      return state;
    });
  }

  apply(evidence) {
    // The verifier must resolve every authoritative input, including settlement.
    // It must authenticate evidence itself; a boolean approval is insufficient.
    const verified = this.#verifyEvidence(evidence);
    if (!verified || typeof verified !== 'object' || typeof verified.then === 'function') {
      throw new TypeError('verifyEvidence must synchronously return verified standing inputs');
    }
    const { fact, rule, target, settlement } = structuredClone(verified);
    if (!fact || !rule || !target || !settlement) {
      throw new TypeError('verified inputs must include fact, rule, target, and settlement');
    }
    return this.#transaction(() => {
      const state = this.#state(fact.subjectId, fact.targetId);
      const result = applyStandingFact(state, fact, rule, { target, settlement });
      this.#db.prepare(`
        UPDATE faction_standing_states SET current_state = ?
        WHERE subject_id = ? AND target_id = ?
      `).run(JSON.stringify(result.state), state.subjectId, state.targetId);
      return result.receipt;
    });
  }

  read(subjectId, targetId) {
    return this.#state(subjectId, targetId);
  }

  snapshot(subjectId, target) {
    return deriveStandingSnapshot(this.#state(subjectId, target.targetId), target);
  }

  evaluateAccess(subjectId, requirement, target) {
    return evaluateStandingAccess(this.#state(subjectId, target.targetId), requirement, target);
  }

  close() {
    this.#db.close();
  }
}

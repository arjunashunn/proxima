import { createHash } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';
import { isAbsolute, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { createLocalPlayerStore } from './local-player-store.js';

function credentialHash(credential) {
  if (typeof credential !== 'string' || credential.length < 32) {
    throw new TypeError('a fresh high-entropy local server credential is required');
  }
  return createHash('sha256').update(credential).digest('hex');
}

export function issueLocalSessionLease({ filename, credential }) {
  if (typeof filename !== 'string' || !isAbsolute(filename)) throw new TypeError('absolute database path is required');
  const hash = credentialHash(credential);
  const initialized = createLocalPlayerStore(filename);
  initialized.close();
  const db = new DatabaseSync(filename);
  try {
    db.exec('PRAGMA busy_timeout = 1000; PRAGMA synchronous = FULL; BEGIN IMMEDIATE');
    const previous = db.prepare('SELECT epoch FROM local_session_lease WHERE singleton = 1').get();
    if (db.prepare('SELECT 1 FROM local_session_credential_history WHERE credential_hash = ?').get(hash)) {
      throw new Error('lease credential must be fresh');
    }
    const epoch = (previous?.epoch ?? 0) + 1;
    if (!Number.isSafeInteger(epoch)) throw new RangeError('local lease epoch exhausted');
    db.prepare(`INSERT INTO local_session_lease(singleton, epoch, credential_hash, active)
      VALUES (1, ?, ?, 1)
      ON CONFLICT(singleton) DO UPDATE SET epoch = excluded.epoch,
        credential_hash = excluded.credential_hash, active = 1`).run(epoch, hash);
    db.prepare('INSERT INTO local_session_credential_history(credential_hash, epoch) VALUES (?, ?)').run(hash, epoch);
    db.exec('COMMIT');
    return epoch;
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch {}
    throw error;
  } finally {
    db.close();
  }
}

export function revokeLocalSessionLease({ filename, credential, epoch }) {
  if (typeof filename !== 'string' || !isAbsolute(filename)
    || !Number.isSafeInteger(epoch) || epoch < 1) throw new TypeError('invalid local lease identity');
  const hash = credentialHash(credential);
  const db = new DatabaseSync(filename);
  try {
    db.exec('PRAGMA busy_timeout = 1000; PRAGMA synchronous = FULL; BEGIN IMMEDIATE');
    const result = db.prepare(`UPDATE local_session_lease SET active = 0
      WHERE singleton = 1 AND epoch = ? AND credential_hash = ? AND active = 1`).run(epoch, hash);
    db.exec('COMMIT');
    return Number(result.changes) === 1;
  } catch (error) {
    try { db.exec('ROLLBACK'); } catch {}
    throw error;
  } finally {
    db.close();
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try {
    if (process.env.PROXIMA_LOCAL_LEASE_ISSUER !== '1') throw new Error('launcher issuer mode is required');
    const filename = process.env.PROXIMA_LOCAL_DATABASE_PATH;
    const credential = process.env.PROXIMA_LOCAL_SERVER_TOKEN;
    if (process.argv.length !== 3) throw new Error('expected issue or revoke');
    if (process.argv[2] === 'issue') {
      console.log(issueLocalSessionLease({ filename, credential }));
    } else if (process.argv[2] === 'revoke') {
      const epoch = Number(process.env.PROXIMA_LOCAL_LEASE_EPOCH);
      if (!revokeLocalSessionLease({ filename, credential, epoch })) throw new Error('lease was not active');
    } else {
      throw new Error('expected issue or revoke');
    }
  } catch (error) {
    console.error(`local lease issuer failed: ${error.message}`);
    process.exitCode = 1;
  }
}

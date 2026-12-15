import test from 'node:test';
import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { DatabaseSync } from 'node:sqlite';
import { fileURLToPath } from 'node:url';
import { LOCAL_INVENTORY_SCHEMA } from '../../inventory/src/sqlite-store.js';
import { LOCAL_ECONOMY_SCHEMA } from '../../economy/src/local-development/sqliteStore.js';
import { LOCAL_MARKETPLACE_SCHEMA } from '../src/local-development/sqliteStore.js';
import { createLocalAtomicSaleStore } from '../src/local-development/atomicSaleStore.js';

const META = `CREATE TABLE local_service_versions (
  service TEXT PRIMARY KEY,
  version INTEGER NOT NULL CHECK(version > 0)
) STRICT`;

test('version-1 shared sale store upgrades marketplace cursor schema without data loss', async (t) => {
  const filename = fileURLToPath(new URL(`./shared-v1-${process.pid}-${randomUUID()}.sqlite`, import.meta.url));
  let shared;
  t.after(() => {
    try { shared?.close(); } catch {}
    for (const suffix of ['', '-wal', '-shm']) {
      try { rmSync(`${filename}${suffix}`, { force: true }); } catch {}
    }
  });

  const legacy = new DatabaseSync(filename);
  legacy.exec(
    'PRAGMA journal_mode = DELETE; PRAGMA synchronous = FULL; PRAGMA foreign_keys = ON; ' +
    'PRAGMA trusted_schema = OFF; PRAGMA application_id = 1396788293; PRAGMA user_version = 1',
  );
  legacy.exec(META);
  for (const [name, schema] of [
    ['inventory', LOCAL_INVENTORY_SCHEMA],
    ['economy', LOCAL_ECONOMY_SCHEMA],
    ['marketplace', LOCAL_MARKETPLACE_SCHEMA],
  ]) {
    for (const statement of schema.statements) {
      if (name === 'marketplace'
        && statement.startsWith('CREATE TABLE marketplace_expiry_sweep_cursors')) continue;
      legacy.exec(statement);
    }
    legacy.prepare('INSERT INTO local_service_versions VALUES (?, ?)').run(
      name, name === 'marketplace' ? 1 : schema.version,
    );
  }
  legacy.close();

  shared = createLocalAtomicSaleStore(filename);
  assert.deepEqual(shared.stores.marketplace.readExpirySweepPage('expiry-scheduler', 2), {
    cursor_listing_id: null,
    listings: [],
  });
  shared.close();
  shared = null;

  const upgraded = new DatabaseSync(filename);
  assert.equal(upgraded.prepare('PRAGMA user_version').get().user_version, 1);
  assert.equal(upgraded.prepare(
    "SELECT version FROM local_service_versions WHERE service = 'marketplace'",
  ).get().version, 2);
  assert.equal(upgraded.prepare(
    "SELECT COUNT(*) AS count FROM sqlite_schema WHERE name = 'marketplace_expiry_sweep_cursors'",
  ).get().count, 1);
  upgraded.close();
});

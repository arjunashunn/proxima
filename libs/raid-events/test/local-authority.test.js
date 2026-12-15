import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { rmSync } from 'node:fs';
import { resolve } from 'node:path';
import { DatabaseSync } from 'node:sqlite';
import { issueEventLocalLease, revokeEventLocalLease, LocalRaidEventAuthority } from '../src/local-authority.js';

const raid = '1234567890abcdef1234567890abcdef';
const binding = { raid_id: raid, map_id: 'ship_maintenance_bay',
  admission_id: 'admission-1', catalog_hash: 'a'.repeat(64) };
const path = () => resolve(`event-local-authority-test-${randomUUID()}.sqlite`);
const hash = (value) => createHash('sha256').update(value).digest('hex');
function cleanup(file) {
  for (const suffix of ['', '-wal', '-shm', '-journal']) rmSync(file + suffix, { force: true });
}
function fixtureGates(now) {
  return { monotonicNow: () => now.value, admission: () => true, raidActive: () => true,
    raidCanPause: () => true, raidStopped: () => true, recovery: () => true,
    worldBinding: () => true, effect: () => true };
}
function command(overrides = {}) {
  return { command_id: '11111111111111111111111111111111', raid_id: raid,
    target_id: 'proposed.service-door', event_id: 'shipboard.event.maintenance_pressure_check',
    locked: true, expected_world_revision: 0, not_before_ms: 10, expires_ms: 100, ...overrides };
}

// This independent test-only store represents an external durable projection authority.
function fixtureProjection(file) {
  const db = new DatabaseSync(file);
  db.exec(`CREATE TABLE IF NOT EXISTS projected_target
    (target_id TEXT PRIMARY KEY, locked INTEGER NOT NULL, revision INTEGER NOT NULL) STRICT;
    CREATE TABLE IF NOT EXISTS proof (command_id TEXT PRIMARY KEY, receipt TEXT NOT NULL) STRICT`);
  return {
    apply(command, clock) {
      const request = command.request;
      const proof = { raid_id: request.raid_id, map_id: clock.map_id, admission_id: clock.admission_id,
        catalog_hash: clock.catalog_hash, command_id: request.command_id, target_id: request.target_id,
        world_revision: command.world_revision, locked: request.locked,
        request_digest: hash(JSON.stringify(request)), accepted_elapsed_ms: command.accepted_elapsed_ms,
        applied_elapsed_ms: command.accepted_elapsed_ms,
        accepted_lease_epoch: command.accepted_lease_epoch,
        projection_lease_epoch: command.accepted_lease_epoch,
        receipt_id: `projection-${request.command_id}`,
        projection_digest: hash(JSON.stringify([request.target_id, request.locked, command.world_revision])) };
      db.exec('BEGIN IMMEDIATE');
      try {
        const existing = db.prepare('SELECT receipt FROM proof WHERE command_id = ?').get(request.command_id);
        if (existing) {
          assert.equal(existing.receipt, JSON.stringify(proof));
        } else {
          db.prepare('INSERT INTO projected_target VALUES (?, 0, 0) ON CONFLICT DO NOTHING').run(request.target_id);
          const target = db.prepare('SELECT * FROM projected_target WHERE target_id = ?').get(request.target_id);
          assert.equal(target.revision, request.expected_world_revision);
          db.prepare('UPDATE projected_target SET locked = ?, revision = ? WHERE target_id = ?')
            .run(request.locked ? 1 : 0, command.world_revision, request.target_id);
          db.prepare('INSERT INTO proof VALUES (?, ?)').run(request.command_id, JSON.stringify(proof));
        }
        db.exec('COMMIT');
      } catch (error) {
        db.exec('ROLLBACK');
        throw error;
      }
    },
    verify(command) {
      const row = db.prepare('SELECT receipt FROM proof WHERE command_id = ?').get(command.request.command_id);
      if (!row) return null;
      const proof = JSON.parse(row.receipt);
      const target = db.prepare('SELECT * FROM projected_target WHERE target_id = ?').get(proof.target_id);
      return target && target.revision === proof.world_revision && Boolean(target.locked) === proof.locked ? proof : null;
    },
    state(targetId) { return db.prepare('SELECT locked, revision FROM projected_target WHERE target_id = ?').get(targetId); },
    close() { db.close(); }
  };
}

test('clock requires authenticated admission, fences old leases and recovers only the durable checkpoint', () => {
  const file = path(), now = { value: 0n };
  let first, second, missing;
  try {
    const lease = issueEventLocalLease(file);
    missing = new LocalRaidEventAuthority(file, lease, { monotonicNow: () => now.value });
    assert.throws(() => missing.createRaid(binding), /authority unavailable/);
    first = new LocalRaidEventAuthority(file, lease, fixtureGates(now));
    assert.equal(first.createRaid(binding).status, 'PAUSED');
    assert.throws(() => first.createRaid({ ...binding, map_id: 'other' }), /binding conflict/);
    assert.equal(first.startClock(raid, 0).revision, 1);
    now.value = 23000000n;
    assert.deepEqual(first.checkpointClock(raid, 1), { ...binding, elapsed_ms: 23, revision: 2, status: 'RUNNING' });
    now.value = 38000000n;
    const nextLease = issueEventLocalLease(file);
    assert.throws(() => first.clock(raid), /lease fenced/);
    assert.throws(() => first.checkpointClock(raid, 2), /lease fenced/);
    second = new LocalRaidEventAuthority(file, nextLease, fixtureGates(now));
    const checkpoint = second.clock(raid);
    assert.equal(checkpoint.status, 'RECOVERY_REQUIRED');
    assert.equal(checkpoint.elapsed_ms, 23);
    assert.throws(() => second.startClock(raid, checkpoint.revision), /start conflict/);
    const recovered = second.recoverClock(raid, checkpoint.revision);
    assert.equal(recovered.elapsed_ms, 23);
    const started = second.startClock(raid, recovered.revision);
    now.value = 43000000n;
    const paused = second.checkpointClock(raid, started.revision, true);
    assert.equal(paused.elapsed_ms, 28);
    assert.equal(second.stopClock(raid, paused.revision).status, 'STOPPED');
    assert.throws(() => second.startClock(raid, paused.revision + 1), /start conflict/);
    assert.equal(revokeEventLocalLease(file, lease), false);
    assert.equal(revokeEventLocalLease(file, nextLease), true);
    assert.throws(() => second.clock(raid), /lease fenced/);
    assert.equal(issueEventLocalLease(file).epoch, nextLease.epoch + 1);
  } finally {
    first?.close(); second?.close(); missing?.close(); cleanup(file);
  }
});

test('effect authority, windows, receiver proofs and restart recovery fail closed', () => {
  const file = path(), projectionFile = path(), now = { value: 0n };
  let projection = fixtureProjection(projectionFile);
  let first, second;
  try {
    const lease = issueEventLocalLease(file);
    const gates = fixtureGates(now);
    first = new LocalRaidEventAuthority(file, lease, gates);
    first.createRaid(binding);
    first.registerTarget(raid, 'proposed.service-door');
    first.startClock(raid, 0);
    assert.throws(() => first.submitEffect(command()), /outside authorized window/);
    now.value = 10000000n;
    const request = command();
    assert.throws(() => first.submitEffect({ ...request, reward: 'item' }), /Invalid event effect/);
    gates.effect = () => false;
    assert.throws(() => first.submitEffect(request), /authority unavailable/);
    gates.effect = () => true;
    const pending = first.submitEffect(request);
    assert.equal(pending.status, 'PENDING');
    assert.equal(pending.accepted_elapsed_ms, 10);
    assert.equal(pending.receipt, null);
    assert.deepEqual(first.submitEffect(request), pending);
    assert.throws(() => first.submitEffect({ ...request, locked: false }), /command ID conflict/);
    assert.throws(() => first.submitEffect(command({
      command_id: '22222222222222222222222222222222', expected_world_revision: 1
    })), /projection unresolved/);
    assert.throws(() => first.checkpointClock(raid, first.clock(raid).revision), /projection unresolved/);
    const paused = first.checkpointClock(raid, first.clock(raid).revision, true);
    assert.throws(() => first.startClock(raid, paused.revision), /projection unresolved/);
    assert.throws(() => first.confirmProjection(raid, request.command_id), /verifier unavailable/);
    gates.projection = () => ({ status: 'fake' });
    assert.throws(() => first.confirmProjection(raid, request.command_id), /receipt unverified/);
    projection.apply(pending, first.clock(raid));
    projection.apply(pending, first.clock(raid));
    assert.deepEqual({ ...projection.state(request.target_id) }, { locked: 1, revision: 1 });
    projection.close();
    projection = fixtureProjection(projectionFile);
    gates.projection = (c) => ({ ...projection.verify(c), applied_elapsed_ms: 100 });
    assert.throws(() => first.confirmProjection(raid, request.command_id), /receipt unverified/);
    const nextLease = issueEventLocalLease(file);
    const recoveryChecks = [];
    const recoveredGates = { ...fixtureGates(now), projection: projection.verify,
      recovery: (snapshot) => { recoveryChecks.push(snapshot); return true; } };
    second = new LocalRaidEventAuthority(file, nextLease, recoveredGates);
    let clock = second.clock(raid);
    assert.throws(() => second.recoverClock(raid, clock.revision), /projection unresolved/);
    const committed = second.confirmProjection(raid, request.command_id);
    assert.equal(committed.status, 'PROJECTED');
    assert.equal(committed.receipt.kind, 'WORLD_PROJECTION_CONFIRMED');
    assert.deepEqual(second.confirmProjection(raid, request.command_id), committed);
    assert.deepEqual(second.submitEffect(request), committed);
    clock = second.recoverClock(raid, clock.revision);
    assert.equal(recoveryChecks[0].targets[0].locked, true);
    assert.equal(recoveryChecks[0].targets[0].revision, 1);
    assert.throws(() => second.stopClock(raid, clock.revision), /overlay still active/);
    assert.equal(second.worldState(raid, request.target_id).locked, true);
    second.startClock(raid, clock.revision);
    const release = command({ command_id: '22222222222222222222222222222222',
      expected_world_revision: 1, locked: false });
    const releasePending = second.submitEffect(release);
    projection.apply(releasePending, second.clock(raid));
    assert.equal(second.confirmProjection(raid, release.command_id).status, 'PROJECTED');
    const pausedAgain = second.checkpointClock(raid, second.clock(raid).revision, true);
    assert.equal(second.stopClock(raid, pausedAgain.revision).status, 'STOPPED');
    second.close();
    second = new LocalRaidEventAuthority(file, nextLease, recoveredGates);
    assert.deepEqual(second.command(raid, request.command_id), committed);
    assert.equal(clock.elapsed_ms, 10);
  } finally {
    first?.close(); second?.close(); projection.close();
    cleanup(file); cleanup(projectionFile);
  }
});

test('default clock uses server monotonic time rather than caller timestamps', async () => {
  const file = path();
  let authority;
  try {
    const gates = fixtureGates({ value: 0n });
    delete gates.monotonicNow;
    authority = new LocalRaidEventAuthority(file, issueEventLocalLease(file), gates);
    authority.createRaid(binding);
    authority.startClock(raid, 0);
    await new Promise((resolveDelay) => setTimeout(resolveDelay, 15));
    assert.ok(authority.checkpointClock(raid, 1).elapsed_ms >= 1);
  } finally { authority?.close(); cleanup(file); }
});

test('clock checkpoint, desired state and command commit or roll back together', () => {
  const file = path(), now = { value: 0n };
  let authority, setup;
  try {
    authority = new LocalRaidEventAuthority(file, issueEventLocalLease(file), fixtureGates(now));
    authority.createRaid(binding);
    authority.registerTarget(raid, 'proposed.service-door');
    authority.startClock(raid, 0);
    setup = new DatabaseSync(file);
    setup.exec(`CREATE TRIGGER reject_command BEFORE INSERT ON event_local_world_command
      BEGIN SELECT RAISE(ABORT, 'command storage failed'); END`);
    now.value = 10000000n;
    assert.throws(() => authority.submitEffect(command()), /command storage failed/);
    assert.equal(authority.clock(raid).elapsed_ms, 0);
    assert.equal(authority.worldState(raid, 'proposed.service-door').revision, 0);
    assert.throws(() => authority.command(raid, command().command_id), /Unknown event command/);
    setup.exec('DROP TRIGGER reject_command');
    const accepted = authority.submitEffect(command());
    assert.equal(accepted.accepted_elapsed_ms, 10);
    assert.equal(authority.clock(raid).elapsed_ms, 10);
    assert.equal(authority.worldState(raid, 'proposed.service-door').revision, 1);
  } finally { setup?.close(); authority?.close(); cleanup(file); }
});

test('target and effect gates, expiration, and monotonic regressions cannot mutate state', () => {
  const file = path(), now = { value: 0n }, gates = fixtureGates(now);
  let authority;
  try {
    authority = new LocalRaidEventAuthority(file, issueEventLocalLease(file), gates);
    authority.createRaid(binding);
    gates.worldBinding = () => false;
    assert.throws(() => authority.registerTarget(raid, 'proposed.service-door'), /authority unavailable/);
    assert.throws(() => authority.worldState(raid, 'proposed.service-door'), /Unknown/);
    gates.worldBinding = () => true;
    authority.registerTarget(raid, 'proposed.service-door');
    authority.startClock(raid, 0);
    now.value = 100000000n;
    assert.throws(() => authority.submitEffect(command()), /outside authorized window/);
    assert.equal(authority.worldState(raid, 'proposed.service-door').revision, 0);
    authority.checkpointClock(raid, 1);
    now.value = 50000000n;
    assert.throws(() => authority.checkpointClock(raid, 2), /regressed/);
    assert.equal(authority.clock(raid).elapsed_ms, 100);
  } finally { authority?.close(); cleanup(file); }
});

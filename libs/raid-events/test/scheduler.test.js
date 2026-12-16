import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, rmSync } from 'node:fs';
import { randomUUID } from 'node:crypto';
import { RaidEventScheduler, parseEventCatalog } from '../src/index.js';

const events = JSON.parse(readFileSync(new URL('../../../content/game/shipboard-events.json', import.meta.url)));
const gameplay = JSON.parse(readFileSync(new URL('../../../content/game/shipboard-catalog.json', import.meta.url)));
const raid = '1234567890abcdef1234567890abcdef';
const map = 'ship_maintenance_bay';
const singleMapEvents = {
  ...events,
  events: [events.events.find((entry) => entry.map_id === map)],
};

function database() {
  const path = `raid-events-test-${randomUUID()}.sqlite`;
  return { path, cleanup() {
    for (const suffix of ['', '-wal', '-shm', '-journal']) rmSync(path + suffix, { force: true });
  } };
}

test('authored content is catalog-bound, strictly validated and has no reward or effect fields', () => {
  assert.equal(parseEventCatalog(events, gameplay).events.length, events.events.length);
  assert.ok(parseEventCatalog(events, gameplay).events.length >= 3);
  for (const mutation of [
    (c) => { c.gameplay_catalog_version = '99.0.0'; },
    (c) => { c.events[0].map_id = 'missing'; },
    (c) => { c.events[1].event_id = c.events[0].event_id; },
    (c) => { c.events[0].warning_ms = c.events[0].start_min_ms + 1; },
    (c) => { c.events[0].warning_ms = c.events[0].start_min_ms; },
    (c) => { c.events[0].duration_ms = 1.5; },
    (c) => { c.events[0].rewards = []; },
    (c) => { c.events[0].event_id = 123; }
  ]) {
    const copy = structuredClone(events);
    mutation(copy);
    assert.throws(() => parseEventCatalog(copy, gameplay));
  }
});

test('deterministic boundaries, retry, skipped phases and persisted restart', () => {
  const file = database();
  let scheduler;
  try {
    scheduler = new RaidEventScheduler(file.path, singleMapEvents, gameplay);
    const initial = scheduler.create(raid, map);
    assert.deepEqual(scheduler.create(raid, map), initial);
    const e = initial.events[0];
    assert.equal(e.phase, 'upcoming');
    assert.equal(scheduler.advance(raid, e.warning_ms - 1, 0).events[0].phase, 'upcoming');
    assert.equal(scheduler.advance(raid, e.warning_ms, 1).events[0].phase, 'warning');
    assert.equal(scheduler.advance(raid, e.start_ms, 2).events[0].phase, 'active');
    const current = scheduler.snapshot(raid);
    assert.deepEqual(scheduler.advance(raid, e.start_ms, 3), current);
    scheduler.close();
    scheduler = new RaidEventScheduler(file.path, structuredClone(singleMapEvents), gameplay);
    assert.deepEqual(scheduler.snapshot(raid), current);
    const finished = scheduler.advance(raid, e.end_ms, 3);
    assert.equal(finished.events[0].phase, 'complete');
    assert.equal(finished.revision, 4);
    const history = [
      { event_id: e.event_id, phase: 'warning', at_ms: e.warning_ms },
      { event_id: e.event_id, phase: 'active', at_ms: e.start_ms },
      { event_id: e.event_id, phase: 'complete', at_ms: e.end_ms }
    ];
    assert.deepEqual(scheduler.history(raid), history);
    scheduler.close();
    scheduler = new RaidEventScheduler(file.path, singleMapEvents, gameplay);
    assert.deepEqual(scheduler.snapshot(raid), finished);
    assert.deepEqual(scheduler.history(raid), history);
  } finally {
    scheduler?.close();
    file.cleanup();
  }
});

test('a clock jump records every crossed transition once in chronological order', () => {
  const scheduler = new RaidEventScheduler(':memory:', singleMapEvents, gameplay);
  try {
    const e = scheduler.create(raid, map).events[0];
    scheduler.advance(raid, e.end_ms + 1, 0);
    assert.deepEqual(scheduler.history(raid).map((entry) => entry.phase), ['warning', 'active', 'complete']);
    scheduler.advance(raid, e.end_ms + 1, 1);
    assert.equal(scheduler.history(raid).length, 3);
  } finally {
    scheduler.close();
  }
});

test('fences stale writers, clock regressions, map reuse and revised catalog', () => {
  const file = database();
  let a, b, changed;
  try {
    a = new RaidEventScheduler(file.path, events, gameplay);
    b = new RaidEventScheduler(file.path, events, gameplay);
    a.create(raid, map);
    assert.throws(() => a.create(raid, 'ship_transit_concourse'), /different map/);
    assert.throws(() => a.create('0'.repeat(32), map), /Invalid raid/);
    a.advance(raid, 100, 0);
    assert.throws(() => b.advance(raid, 200, 0), /revision conflict/);
    assert.throws(() => b.advance(raid, 99, 1), /regressed/);
    assert.equal(b.snapshot(raid).elapsed_ms, 100);
    const revision = structuredClone(events);
    revision.events[0].title = 'Changed';
    changed = new RaidEventScheduler(file.path, revision, gameplay);
    assert.throws(() => changed.snapshot(raid), /content mismatch/);
    assert.throws(() => changed.create(raid, map), /content mismatch/);
    assert.equal(a.snapshot(raid).revision, 1);
  } finally {
    a?.close();
    b?.close();
    changed?.close();
    file.cleanup();
  }
});

test('same raid and catalog reproduce schedule, and event streams are independent', () => {
  const copy = structuredClone(events);
  copy.events.push({ ...copy.events[0], event_id: 'shipboard.event.another_check' });
  const first = new RaidEventScheduler(':memory:', events, gameplay);
  const second = new RaidEventScheduler(':memory:', copy, gameplay);
  try {
    const original = first.create(raid, map).events[0];
    const same = second.create(raid, map).events.find((event) => event.event_id === original.event_id);
    assert.deepEqual(same, original);
    assert.throws(() => first.snapshot('abcdef'), /Invalid raid/);
    assert.throws(() => first.advance(raid, Number.NaN, 0), /Invalid clock/);
  } finally {
    first.close();
    second.close();
  }
});

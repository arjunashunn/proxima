import { randomUUID } from 'node:crypto';
import {
  closeSync,
  existsSync,
  fsyncSync,
  mkdirSync,
  openSync,
  readdirSync,
  readFileSync,
  renameSync,
  statSync,
  unlinkSync,
  writeFileSync
} from 'node:fs';
import { dirname, resolve } from 'node:path';
import { EVENT_SCHEMAS } from './registry.js';
import { createTelemetryLimits, TelemetryValidationError, validateEvent } from './validator.js';

const FORMAT_VERSION = 1;
const DEFAULT_RETRYABLE = true;

function positiveSafeInteger(value, name) {
  if (!Number.isSafeInteger(value) || value <= 0) throw new TypeError(`${name} must be a positive safe integer`);
}

function nowValue(now) {
  const value = now();
  if (!Number.isSafeInteger(value) || value < 0) throw new TypeError('now must return a non-negative safe integer');
  return value;
}

function deadline(currentTime, delay) {
  if (currentTime > Number.MAX_SAFE_INTEGER - delay) throw new RangeError('telemetry schedule exceeds the safe timestamp range');
  return currentTime + delay;
}

function canonicalJson(value) {
  if (Array.isArray(value)) return `[${value.map(canonicalJson).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort().map((key) => `${JSON.stringify(key)}:${canonicalJson(value[key])}`).join(',')}}`;
  }
  return JSON.stringify(value);
}

function snapshotFiles(filePath) {
  const directory = dirname(filePath);
  const prefix = `${filePath.split(/[\\/]/).at(-1)}.snapshot.`;
  return readdirSync(directory)
    .filter((name) => name.startsWith(prefix) && name.endsWith('.json'))
    .map((name) => {
      const match = /\.snapshot\.(\d+)\.[0-9a-f-]+\.json$/i.exec(name);
      return match ? { path: resolve(directory, name), generation: Number(match[1]) } : null;
    })
    .filter(Boolean)
    .sort((left, right) => right.generation - left.generation);
}

function readStore(filePath, { limits, registry, maxEvents, maxStoreBytes }) {
  const snapshots = snapshotFiles(filePath);
  if (snapshots.length === 0) return { entries: [], generation: 0 };
  if (!Number.isSafeInteger(snapshots[0].generation) || snapshots[0].generation <= 0) {
    throw new Error('telemetry store snapshot generation is invalid');
  }
  if (snapshots.length > 1 && snapshots[0].generation === snapshots[1].generation) {
    throw new Error('telemetry store has ambiguous snapshots; operator review is required');
  }
  const selected = snapshots[0];
  if (statSync(selected.path).size > maxStoreBytes) {
    throw new Error('telemetry store exceeds its configured size bound; refusing to load it');
  }
  let state;
  try {
    state = JSON.parse(readFileSync(selected.path, 'utf8'));
  } catch {
    throw new Error('telemetry store is unreadable; refusing to overwrite it');
  }
  if (state?.formatVersion !== FORMAT_VERSION || state.generation !== selected.generation || !Array.isArray(state.entries)) {
    throw new Error('telemetry store format is unsupported; refusing to overwrite it');
  }
  if (state.entries.length > maxEvents) {
    throw new Error('telemetry store exceeds its configured event bound; refusing to load it');
  }
  const ids = new Set();
  const entries = state.entries.map((entry) => {
    if (!entry || !['pending', 'leased', 'delivered', 'quarantined'].includes(entry.status)
      || !Number.isSafeInteger(entry.acceptedAt) || entry.acceptedAt < 0
      || !Number.isSafeInteger(entry.attempts) || entry.attempts < 0
      || !Number.isSafeInteger(entry.nextAttemptAt) || entry.nextAttemptAt < 0
      || !Number.isSafeInteger(entry.leaseUntil) || entry.leaseUntil < 0
      || (entry.status === 'delivered' && (!Number.isSafeInteger(entry.deliveredAt) || entry.deliveredAt < 0))
      || (entry.status !== 'delivered' && Object.hasOwn(entry, 'deliveredAt'))
      || Object.keys(entry).some((key) => !['event', 'serialized', 'status', 'attempts', 'acceptedAt', 'nextAttemptAt', 'leaseUntil', 'deliveredAt'].includes(key))) {
      throw new Error('telemetry store contains an invalid entry; refusing to overwrite it');
    }
    validateEvent(entry.event, { limits, registry });
    const serialized = canonicalJson(entry.event);
    if (entry.serialized !== serialized) throw new Error('telemetry store event digest is inconsistent');
    if (ids.has(entry.event.event_id)) throw new Error('telemetry store contains duplicate event IDs');
    ids.add(entry.event.event_id);
    return { ...entry, serialized };
  });
  return { entries, generation: selected.generation };
}

function acquireLock(filePath) {
  const lockPath = `${filePath}.lock`;
  let fd;
  try {
    fd = openSync(lockPath, 'wx', 0o600);
    writeFileSync(fd, JSON.stringify({ pid: process.pid }));
    fsyncSync(fd);
    return { fd, lockPath };
  } catch (error) {
    if (fd !== undefined) {
      try { closeSync(fd); } catch { /* Preserve the original lock error. */ }
      try { unlinkSync(lockPath); } catch { /* Preserve the original lock error. */ }
    }
    if (error.code !== 'EEXIST') throw error;
    let lock;
    try {
      lock = JSON.parse(readFileSync(lockPath, 'utf8'));
    } catch {
      throw new Error('telemetry store lock is unreadable; operator review is required');
    }
    if (!Number.isSafeInteger(lock?.pid) || lock.pid <= 0) {
      throw new Error('telemetry store lock is invalid; operator review is required');
    }
    try {
      process.kill(lock.pid, 0);
    } catch (probeError) {
      if (probeError.code !== 'ESRCH') throw new Error('telemetry store lock owner cannot be verified');
      unlinkSync(lockPath);
      return acquireLock(filePath);
    }
    throw new Error('telemetry store is already open by another process');
  }
}

function pruneOldFiles(filePath, generation) {
  const snapshots = snapshotFiles(filePath);
  if (generation === 0 && snapshots.length > 0) {
    throw new Error('telemetry store changed while opening; refusing to overwrite it');
  }
  if (generation > 0 && snapshots[0]?.generation !== generation) {
    throw new Error('telemetry store generation changed unexpectedly; refusing to overwrite it');
  }
  for (const snapshot of snapshots.slice(1)) unlinkSync(snapshot.path);
  const directory = dirname(filePath);
  const prefix = `${filePath.split(/[\\/]/).at(-1)}.`;
  for (const name of readdirSync(directory)) {
    if (name.startsWith(prefix) && name.endsWith('.tmp')) {
      unlinkSync(resolve(directory, name));
    }
  }
}

function removeStoredFiles(filePath) {
  const directory = dirname(filePath);
  const prefix = `${filePath.split(/[\\/]/).at(-1)}.`;
  let removed = 0;
  for (const name of readdirSync(directory)) {
    if (name.startsWith(`${prefix}snapshot.`) || (name.startsWith(prefix) && name.endsWith('.tmp'))) {
      unlinkSync(resolve(directory, name));
      removed += 1;
    }
  }
  return removed;
}

/**
 * Deletes all telemetry snapshots and abandoned writes for an explicit consent revocation.
 * The caller must stop/close any active outbox before invoking this function.
 */
export function purgeDurableTelemetryStore(filePath) {
  if (typeof filePath !== 'string' || !filePath.trim()) throw new TypeError('filePath is required');
  const resolvedPath = resolve(filePath);
  const directory = dirname(resolvedPath);
  if (!existsSync(directory)) return 0;
  const lock = acquireLock(resolvedPath);
  try {
    return removeStoredFiles(resolvedPath);
  } finally {
    try { closeSync(lock.fd); } finally { unlinkSync(lock.lockPath); }
  }
}

function durableWrite(filePath, entries, maxStoreBytes, priorGeneration) {
  pruneOldFiles(filePath, priorGeneration);
  const generation = priorGeneration + 1;
  if (!Number.isSafeInteger(generation)) throw new RangeError('telemetry store generation is exhausted');
  const serialized = JSON.stringify({ formatVersion: FORMAT_VERSION, generation, entries });
  const bytes = Buffer.byteLength(serialized, 'utf8');
  if (bytes > maxStoreBytes) {
    throw new TelemetryValidationError('store_capacity', 'durable telemetry store capacity is exhausted');
  }
  const suffix = randomUUID();
  const tempPath = `${filePath}.${process.pid}.${suffix}.tmp`;
  const destinationPath = `${filePath}.snapshot.${generation}.${suffix}.json`;
  let fd;
  try {
    fd = openSync(tempPath, 'wx', 0o600);
    writeFileSync(fd, serialized, 'utf8');
    fsyncSync(fd);
    closeSync(fd);
    fd = undefined;
    renameSync(tempPath, destinationPath);
    try {
      const directoryFd = openSync(dirname(filePath), 'r');
      try { fsyncSync(directoryFd); } finally { closeSync(directoryFd); }
    } catch {
      // Directory fsync is unavailable on some supported filesystems.
    }
    for (const snapshot of snapshotFiles(filePath)) {
      if (snapshot.path !== destinationPath) {
        try { unlinkSync(snapshot.path); } catch { /* The newest snapshot remains durable. */ }
      }
    }
  } catch (error) {
    if (fd !== undefined) closeSync(fd);
    try { unlinkSync(tempPath); } catch { /* The rename may already have consumed it. */ }
    throw error;
  }
  return generation;
}

function copyEntry(entry) {
  return {
    event: JSON.parse(entry.serialized),
    status: entry.status,
    attempts: entry.attempts,
    acceptedAt: entry.acceptedAt,
    nextAttemptAt: entry.nextAttemptAt,
    leaseUntil: entry.leaseUntil
  };
}

/**
 * Creates a single-process, local-only durable outbox.
 * Both collection and player consent must be explicitly true before disk is opened.
 */
export function createDurableTelemetryOutbox({
  enabled,
  playerConsent,
  filePath,
  retentionMs,
  maxStoreBytes,
  maxEvents,
  maxAttempts,
  baseRetryDelayMs,
  maxRetryDelayMs,
  leaseDurationMs,
  limits,
  registry = EVENT_SCHEMAS,
  now = Date.now
} = {}) {
  if (typeof enabled !== 'boolean') throw new TypeError('enabled must be explicitly configured');
  if (typeof playerConsent !== 'boolean') throw new TypeError('playerConsent must be explicitly configured');
  if (!enabled || !playerConsent) {
    return Object.freeze({
      enabled: false,
      enqueueBatch() { throw new TelemetryValidationError('collection_disabled', 'telemetry collection is disabled or consent is absent'); },
      claimDue() { return []; },
      acknowledge() { return 0; },
      retry() { return 0; },
      readQuarantine() { return []; },
      close() {}
    });
  }

  if (typeof filePath !== 'string' || !filePath.trim()) throw new TypeError('filePath is required when collection is enabled');
  const resolvedPath = resolve(filePath);
  positiveSafeInteger(retentionMs, 'retentionMs');
  positiveSafeInteger(maxStoreBytes, 'maxStoreBytes');
  positiveSafeInteger(maxEvents, 'maxEvents');
  positiveSafeInteger(maxAttempts, 'maxAttempts');
  positiveSafeInteger(baseRetryDelayMs, 'baseRetryDelayMs');
  positiveSafeInteger(maxRetryDelayMs, 'maxRetryDelayMs');
  positiveSafeInteger(leaseDurationMs, 'leaseDurationMs');
  if (maxRetryDelayMs < baseRetryDelayMs) throw new TypeError('maxRetryDelayMs must be at least baseRetryDelayMs');
  const configuredLimits = createTelemetryLimits(limits);
  if (typeof now !== 'function') throw new TypeError('now must be a function');
  mkdirSync(dirname(resolvedPath), { recursive: true, mode: 0o700 });
  const lock = acquireLock(resolvedPath);
  let closed = false;
  let entries;
  let generation;
  let collectionEnabled = true;

  try {
    ({ entries, generation } = readStore(resolvedPath, { limits: configuredLimits, registry, maxEvents, maxStoreBytes }));
    const time = nowValue(now);
    entries = entries.filter((entry) => time - entry.acceptedAt < retentionMs);
    generation = durableWrite(resolvedPath, entries, maxStoreBytes, generation);
  } catch (error) {
    closeSync(lock.fd);
    try { unlinkSync(lock.lockPath); } catch { /* Preserve original startup error. */ }
    throw error;
  }

  function assertOpen() {
    if (closed) throw new Error('telemetry outbox is closed');
  }

  function commit(nextEntries) {
    assertOpen();
    generation = durableWrite(resolvedPath, nextEntries, maxStoreBytes, generation);
    entries = nextEntries;
  }

  function prune(currentTime) {
    const keep = entries.filter((entry) => currentTime - entry.acceptedAt < retentionMs);
    if (keep.length !== entries.length) commit(keep);
  }

  function enqueueBatch(batch) {
    assertOpen();
    if (!collectionEnabled) {
      throw new TelemetryValidationError('collection_disabled', 'telemetry collection is disabled or consent is absent');
    }
    if (!Array.isArray(batch)) throw new TypeError('batch must be an array');
    if (batch.length > configuredLimits.maxBatchEvents) {
      throw new TelemetryValidationError('batch_too_large', 'batch exceeds the configured event count limit');
    }
    const currentTime = nowValue(now);
    prune(currentTime);
    let batchBytes = 2;
    const pending = new Map();
    const known = new Map(entries.map((entry) => [entry.event.event_id, entry.serialized]));
    const additions = [];
    let duplicates = 0;
    for (let index = 0; index < batch.length; index += 1) {
      const event = batch[index];
      const result = validateEvent(event, { limits: configuredLimits, registry });
      batchBytes += result.bytes + (index > 0 ? 1 : 0);
      if (batchBytes > configuredLimits.maxBatchBytes) {
        throw new TelemetryValidationError('batch_too_large', 'batch exceeds the configured byte limit');
      }
      const serialized = canonicalJson(event);
      const prior = pending.get(event.event_id) ?? known.get(event.event_id);
      if (prior !== undefined) {
        if (prior !== serialized) {
          throw new TelemetryValidationError('event_id_conflict', 'event_id was reused with different event content');
        }
        duplicates += 1;
        continue;
      }
      pending.set(event.event_id, serialized);
      additions.push({
        event: JSON.parse(serialized),
        serialized,
        status: 'pending',
        attempts: 0,
        acceptedAt: currentTime,
        nextAttemptAt: currentTime,
        leaseUntil: 0
      });
    }
    if (entries.length + additions.length > maxEvents) {
      throw new TelemetryValidationError('store_capacity', 'durable telemetry event capacity is exhausted');
    }
    const nextEntries = [...entries, ...additions];
    generation = durableWrite(resolvedPath, nextEntries, maxStoreBytes, generation);
    entries = nextEntries;
    return Object.freeze({ accepted: additions.length, duplicates, totalStored: entries.length });
  }

  function claimDue({ limit = maxEvents } = {}) {
    assertOpen();
    if (!collectionEnabled) return [];
    positiveSafeInteger(limit, 'limit');
    const currentTime = nowValue(now);
    prune(currentTime);
    const selected = entries.filter((entry) => entry.status === 'pending'
      ? entry.nextAttemptAt <= currentTime
      : entry.status === 'leased' && entry.leaseUntil <= currentTime).slice(0, limit);
    if (selected.length === 0) return [];
    const selectedIds = new Set(selected.map((entry) => entry.event.event_id));
    const nextEntries = entries.map((entry) => selectedIds.has(entry.event.event_id)
      ? { ...entry, status: 'leased', leaseUntil: deadline(currentTime, leaseDurationMs) }
      : entry);
    commit(nextEntries);
    return selected.map((entry) => JSON.parse(entry.serialized));
  }

  function acknowledge(eventIds) {
    assertOpen();
    if (!collectionEnabled) return 0;
    if (!Array.isArray(eventIds) || eventIds.some((id) => typeof id !== 'string')) {
      throw new TypeError('eventIds must be an array of strings');
    }
    const ids = new Set(eventIds);
    if (ids.size !== eventIds.length) throw new TypeError('eventIds must be unique');
    const found = entries.filter((entry) => ids.has(entry.event.event_id));
    if (found.length !== ids.size || found.some((entry) => entry.status !== 'leased')) {
      throw new TelemetryValidationError('invalid_acknowledgement', 'only currently leased events can be acknowledged');
    }
    const currentTime = nowValue(now);
    const nextEntries = entries.map((entry) => ids.has(entry.event.event_id)
      ? { ...entry, status: 'delivered', leaseUntil: 0, deliveredAt: currentTime }
      : entry);
    commit(nextEntries);
    return ids.size;
  }

  function retry(eventIds, { retryable = DEFAULT_RETRYABLE } = {}) {
    assertOpen();
    if (!collectionEnabled) return 0;
    if (typeof retryable !== 'boolean') throw new TypeError('retryable must be a boolean');
    if (!Array.isArray(eventIds) || eventIds.some((id) => typeof id !== 'string')) {
      throw new TypeError('eventIds must be an array of strings');
    }
    const ids = new Set(eventIds);
    if (ids.size !== eventIds.length) throw new TypeError('eventIds must be unique');
    const found = entries.filter((entry) => ids.has(entry.event.event_id));
    if (found.length !== ids.size || found.some((entry) => entry.status !== 'leased')) {
      throw new TelemetryValidationError('invalid_retry', 'only currently leased events can be retried');
    }
    const currentTime = nowValue(now);
    const nextEntries = entries.map((entry) => {
      if (!ids.has(entry.event.event_id)) return entry;
      if (!retryable || entry.attempts + 1 >= maxAttempts) {
        return { ...entry, status: 'quarantined', attempts: entry.attempts + 1, leaseUntil: 0 };
      }
      const attempts = entry.attempts + 1;
      const delay = Math.min(maxRetryDelayMs, baseRetryDelayMs * (2 ** Math.min(attempts - 1, 30)));
      return { ...entry, status: 'pending', attempts, nextAttemptAt: deadline(currentTime, delay), leaseUntil: 0 };
    });
    commit(nextEntries);
    return ids.size;
  }

  function close() {
    if (closed) return;
    closed = true;
    try { closeSync(lock.fd); } finally { unlinkSync(lock.lockPath); }
  }

  function disableAndErase() {
    assertOpen();
    collectionEnabled = false;
    entries = [];
    generation = durableWrite(resolvedPath, [], maxStoreBytes, generation);
    removeStoredFiles(resolvedPath);
    return true;
  }

  return Object.freeze({
    get enabled() {
      return collectionEnabled;
    },
    enqueueBatch,
    claimDue,
    acknowledge,
    retry,
    disableAndErase,
    readQuarantine() {
      assertOpen();
      if (!collectionEnabled) return [];
      return entries.filter((entry) => entry.status === 'quarantined').map(copyEntry);
    },
    get size() {
      assertOpen();
      return entries.length;
    },
    close
  });
}

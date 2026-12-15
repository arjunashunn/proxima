import { createHash } from 'node:crypto';

const GUID = /^(?=.*[1-9a-f])[0-9a-f]{32}$/;
const HASH = /^[0-9a-f]{64}$/;
const ID = /^[A-Za-z0-9._:-]{1,128}$/;
const LOOPBACK = new Set(['127.0.0.1', '::1', '::ffff:127.0.0.1']);
const positive = (v) => Number.isSafeInteger(v) && v > 0;
const exact = (v, keys) => v !== null && typeof v === 'object' && !Array.isArray(v)
  && Object.keys(v).length === keys.length && keys.every((key) => Object.hasOwn(v, key));
const canonical = (v) => Array.isArray(v) ? `[${v.map(canonical).join(',')}]`
  : v !== null && typeof v === 'object'
    ? `{${Object.keys(v).sort().map((key) => `${JSON.stringify(key)}:${canonical(v[key])}`).join(',')}}`
    : JSON.stringify(v);

export function encounterSnapshotDigest(snapshot) {
  const state = { ...snapshot };
  delete state.lease_epoch;
  return createHash('sha256').update(canonical(state)).digest('hex');
}

function respond(response, status, body) {
  const json = JSON.stringify(body);
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    'Content-Length': Buffer.byteLength(json),
  });
  response.end(json);
}

// Mount only on a trusted local server. No endpoint initializes or repairs encounters.
export function createLocalEncounterSnapshotHandler({ registry, leaseEpoch, highWaterSource } = {}) {
  if (typeof registry?.isOwnerSession !== 'function' || typeof registry?.getSnapshot !== 'function'
    || !positive(leaseEpoch) || typeof highWaterSource?.getRaidHighWater !== 'function') {
    throw new TypeError('registry, current lease and independent high-water source are required');
  }
  return async (request, response) => {
    try {
      if (!LOOPBACK.has(request.socket?.remoteAddress)) {
        respond(response, 403, { ok: false, code: 'LOCAL_TRANSPORT_REQUIRED' });
        return;
      }
      const match = typeof request.url === 'string'
        ? /^\/v1\/encounters\/([0-9a-f]{32})\/snapshot$/.exec(request.url) : null;
      if (request.method !== 'GET' || !match || !GUID.test(match[1])
        || request.headers['transfer-encoding'] !== undefined
        || (request.headers['content-length'] !== undefined && request.headers['content-length'] !== '0')) {
        respond(response, 404, { ok: false, code: 'NOT_FOUND' });
        return;
      }
      const credential = typeof request.headers.authorization === 'string'
        ? /^Bearer ([^\s]+)$/.exec(request.headers.authorization)?.[1] : null;
      if (!credential || !registry.isOwnerSession({ epoch: leaseEpoch, credential })) {
        respond(response, 401, { ok: false, code: 'UNAUTHENTICATED' });
        return;
      }
      const raid = match[1];
      const anchor = structuredClone(await highWaterSource.getRaidHighWater({
        raid_instance_id: raid, lease_epoch: leaseEpoch,
      }));
      if (!exact(anchor, ['schema_version', 'raid_instance_id', 'catalog_digest', 'manifest_id',
        'revision', 'snapshot_digest', 'lease_epoch']) || anchor.schema_version !== 1 || anchor.raid_instance_id !== raid
        || typeof anchor.catalog_digest !== 'string' || !HASH.test(anchor.catalog_digest)
        || typeof anchor.manifest_id !== 'string' || !ID.test(anchor.manifest_id)
        || !positive(anchor.revision) || typeof anchor.snapshot_digest !== 'string' || !HASH.test(anchor.snapshot_digest)
        || anchor.lease_epoch !== leaseEpoch) {
        respond(response, 503, { ok: false, code: 'HIGH_WATER_UNAVAILABLE' });
        return;
      }
      const result = registry.getSnapshot({ raidInstanceId: raid, minimumRevision: anchor.revision });
      if (!result.ok || result.snapshot.lease_epoch !== leaseEpoch
        || result.snapshot.revision !== anchor.revision
        || result.snapshot.catalog_digest !== anchor.catalog_digest
        || result.snapshot.manifest_id !== anchor.manifest_id
        || encounterSnapshotDigest(result.snapshot) !== anchor.snapshot_digest) {
        respond(response, 409, { ok: false, code: 'ENCOUNTER_SNAPSHOT_UNAVAILABLE' });
        return;
      }
      if (Buffer.byteLength(JSON.stringify(result)) > 4 * 1024 * 1024) {
        respond(response, 503, { ok: false, code: 'ENCOUNTER_SNAPSHOT_TOO_LARGE' });
        return;
      }
      respond(response, 200, result);
    } catch {
      respond(response, 503, { ok: false, code: 'ENCOUNTER_AUTHORITY_UNAVAILABLE' });
    }
  };
}

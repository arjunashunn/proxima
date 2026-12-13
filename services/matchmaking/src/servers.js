import { fail } from './errors.js';
import { nonEmptyString } from './context.js';

const HEALTH = new Set(['HEALTHY', 'DEGRADED', 'UNHEALTHY']);
const PROCESS = new Set(['STARTING', 'REGISTERING', 'READY', 'ALLOCATED', 'DRAINING', 'STOPPED', 'UNHEALTHY']);
const DEAD = new Set(['UNHEALTHY', 'STOPPED']);

// States: REGISTERING -> READY -> ALLOCATED -> RESETTING -> READY; any -> DRAINING | UNHEALTHY | STOPPED.
// RESETTING (matchmaking-side) means the allocation ended and the server has not yet reported a safe reset.
export const createServerState = () => ({ servers: new Map(), epochs: new Map() });

export function createServerRegistry(ctx, state = createServerState()) {
  const { servers, epochs } = state;
  let onAllocationLost = () => {};

  const view = (s) => structuredClone(s);
  const get = (id) => servers.get(id) ?? fail('SERVER_UNKNOWN', 'unknown server');

  function verifyServer(serverId, credential) {
    try {
      return ctx.serverAuth.verify({ serverId, credential }) === true;
    } catch {
      return false;
    }
  }

  function markDead(s, state, reason) {
    const allocationId = s.allocationId;
    s.state = state;
    s.reason = reason;
    s.allocationId = null;
    ctx.emit(state === 'STOPPED' ? 'server_stopped' : 'server_unhealthy', { serverId: s.serverId }, { reason });
    if (allocationId) onAllocationLost(allocationId, reason);
  }

  function startDrain(s, reason) {
    if (DEAD.has(s.state)) fail('SERVER_NOT_ACTIVE', `server is ${s.state}`);
    if (s.state !== 'DRAINING') {
      s.state = 'DRAINING';
      s.reason = reason;
      s.drainDeadlineAt = ctx.deadline(ctx.config.drainDeadlineMs);
      ctx.emit('server_draining', { serverId: s.serverId }, { reason });
    }
  }

  function expireServer(s) {
    if (DEAD.has(s.state)) return false;
    const now = ctx.clock.now();
    const to = ctx.config.heartbeatTimeoutMs;
    if (to !== null && now - s.lastHeartbeatAt > to) {
      ctx.noteReconciliation();
      markDead(s, 'UNHEALTHY', 'HEARTBEAT_TIMEOUT');
      return true;
    }
    if (s.state === 'DRAINING' && s.allocationId && s.drainDeadlineAt !== null && now >= s.drainDeadlineAt) {
      ctx.noteReconciliation();
      markDead(s, 'UNHEALTHY', 'DRAIN_DEADLINE_EXCEEDED');
      return true;
    }
    return false;
  }

  function authenticate({ serverId, credential, leaseVersion }) {
    if (!verifyServer(serverId, credential)) ctx.failServerAuthentication('UNAUTHORIZED', 'server credential rejected');
    const s = servers.get(serverId) ?? ctx.failServerAuthentication('SERVER_UNKNOWN', 'unknown server');
    if (s.leaseVersion !== leaseVersion) ctx.failServerAuthentication('LEASE_FENCED', 'stale lease version');
    const expired = expireServer(s);
    if (DEAD.has(s.state)) ctx.failServerAuthentication('SERVER_NOT_ACTIVE', `server is ${s.state}; re-register required`, expired);
    return s;
  }

  return {
    bindAllocationLossHandler(fn) {
      onAllocationLost = fn;
    },

    register({ schemaVersion, serverId, credential, buildId, endpoint, capabilities }) {
      ctx.assertSchema(schemaVersion);
      nonEmptyString(serverId, 'serverId');
      nonEmptyString(buildId, 'buildId');
      nonEmptyString(endpoint, 'endpoint');
      if (!verifyServer(serverId, credential)) fail('UNAUTHORIZED', 'server credential rejected');
      const raid = (capabilities?.raidConfigVersions ?? []).filter((v) => ctx.config.supportedRaidConfigVersions.includes(v));
      const policy = (capabilities?.policyVersions ?? []).filter((v) => ctx.config.supportedPolicyVersions.includes(v));
      if (raid.length === 0 || policy.length === 0) fail('VERSION_INCOMPATIBLE', 'no supported raid/policy versions');

      const prior = servers.get(serverId);
      const previousEpoch = epochs.get(serverId) ?? 0;
      if (!Number.isSafeInteger(previousEpoch) || previousEpoch < 0 || previousEpoch >= Number.MAX_SAFE_INTEGER) {
        fail('LEASE_EXHAUSTED', 'server lease sequence exhausted or invalid');
      }
      const leaseVersion = previousEpoch + 1;
      epochs.set(serverId, leaseVersion);
      const stranded = prior?.allocationId ?? null;
      const s = {
        serverId, buildId, endpoint, leaseVersion,
        capabilities: { raidConfigVersions: raid, policyVersions: policy },
        state: 'REGISTERING', health: 'HEALTHY', reason: null,
        allocationId: null, lastSequence: 0, lastHeartbeatAt: ctx.clock.now(),
        registeredSequence: ctx.nextSeq(), drainDeadlineAt: null
      };
      servers.set(serverId, s);
      ctx.emit('server_registered', { serverId }, { leaseVersion });
      if (stranded) onAllocationLost(stranded, 'LEASE_FENCED'); // the old process is fenced out
      return view(s);
    },

    heartbeat({ schemaVersion, serverId, credential, leaseVersion, sequence, processState, healthState, allocationId = null }) {
      ctx.assertSchema(schemaVersion);
      const s = authenticate({ serverId, credential, leaseVersion });
      if (!Number.isInteger(sequence) || sequence <= s.lastSequence) fail('STALE_HEARTBEAT', 'non-monotonic heartbeat sequence');
      if (!PROCESS.has(processState) || !HEALTH.has(healthState)) fail('VALIDATION_FAILED', 'unknown process or health state');
      s.lastSequence = sequence;
      s.lastHeartbeatAt = ctx.clock.now();
      s.health = healthState;
      if (healthState === 'UNHEALTHY' || processState === 'UNHEALTHY') {
        markDead(s, 'UNHEALTHY', 'HEALTH_REPORTED');
      } else if (processState === 'STOPPED') {
        markDead(s, 'STOPPED', 'SERVER_REPORTED_STOPPED');
      } else if (processState === 'DRAINING') {
        startDrain(s, 'SERVER_REPORTED_DRAINING');
      } else if (s.state === 'READY' && (processState !== 'READY' || allocationId !== null)) {
        s.state = 'REGISTERING';
      } else if (
        processState === 'READY' && healthState === 'HEALTHY' && allocationId === null &&
        s.allocationId === null && ['REGISTERING', 'RESETTING'].includes(s.state)
      ) {
        s.state = 'READY';
        ctx.emit('server_ready', { serverId });
      }
      return view(s);
    },

    drain({ serverId, reason = 'OPERATOR_REQUESTED' }) {
      const s = get(serverId);
      startDrain(s, reason);
      return view(s);
    },

    stop({ serverId }) {
      const s = get(serverId);
      if (s.allocationId) fail('SERVER_HAS_ALLOCATION', 'drain must finish before stop');
      if (s.state !== 'STOPPED') markDead(s, 'STOPPED', 'OPERATOR_STOP');
      return view(s);
    },

    getServer: (id) => view(get(id)),

    sweep() {
      const lost = [];
      for (const s of servers.values()) {
        if (expireServer(s)) lost.push(s.serverId);
      }
      return lost;
    },

    internal: {
      raw: get,
      authenticate,
      reconcile: (serverId) => expireServer(get(serverId)),
      pickAllocatable(raidConfigVersion, policyVersion) {
        return [...servers.values()]
          .filter((s) => {
            expireServer(s);
            return (
            s.state === 'READY' && s.health === 'HEALTHY' && s.allocationId === null &&
            s.capabilities.raidConfigVersions.includes(raidConfigVersion) &&
            s.capabilities.policyVersions.includes(policyVersion));
          })
          .sort((a, b) => a.registeredSequence - b.registeredSequence)[0] ?? null;
      },
      reserve(s, allocationId) {
        s.state = 'ALLOCATED';
        s.allocationId = allocationId;
      },
      releaseAllocation(serverId, allocationId) {
        const s = servers.get(serverId);
        if (!s || s.allocationId !== allocationId) return;
        s.allocationId = null;
        if (s.state === 'ALLOCATED') s.state = 'RESETTING';
      }
    }
  };
}

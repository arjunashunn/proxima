import { createContext } from './context.js';
import { createQueueService } from './queue.js';
import { createServerRegistry } from './servers.js';
import { createAllocationService } from './allocations.js';
import { systemClock, uuidIds, noopEvents } from './adapters/index.js';

export { MatchmakingError } from './errors.js';
export { SCHEMA_VERSION } from './config.js';
export * from './adapters/index.js';
export { MockGameServer } from './harness/mockGameServer.js';

/**
 * Ports (all injected except clock/ids/events, which default to local adapters):
 *   clock {now()}, ids {next(prefix)}, events {emit(event)},
 *   signer {sign(string)->string, verify(string, sig)->boolean},
 *   identity {validateParticipant({accountId, characterId, sessionId}) -> {ok, reason?, identityRevision?}},
 *   serverAuth {verify({serverId, credential}) -> boolean}
 */
export function createMatchmaking({ config, clock = systemClock, ids = uuidIds, events = noopEvents, signer, identity, serverAuth }) {
  const ctx = createContext({ config, clock, ids, events, signer, identity, serverAuth });
  const queue = createQueueService(ctx);
  const servers = createServerRegistry(ctx);
  const allocations = createAllocationService(ctx, queue, servers);

  return {
    queue,
    servers,
    allocations,

    // Time-driven reconciliation; callers (or a scheduler adapter) invoke this.
    tick() {
      return {
        expiredTickets: queue.expireDue(),
        unhealthyServers: servers.sweep(),
        expiredAllocations: allocations.expireDue()
      };
    },

    // Allocates the oldest queued ticket that can be placed; stops when no server is available.
    matchNext({ schemaVersion, matchmakingPolicyVersion }) {
      for (const queueTicketId of queue.queuedTicketIds()) {
        try {
          return allocations.allocate({ schemaVersion, queueTicketId, matchmakingPolicyVersion, idempotencyKey: `auto:${queueTicketId}` });
        } catch (e) {
          if (e.code === 'SERVER_UNAVAILABLE') return null;
          if (!e.code) throw e;
        }
      }
      return null;
    }
  };
}

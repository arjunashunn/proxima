import { createContext } from './context.js';
import { createQueueService, createQueueState } from './queue.js';
import { createServerRegistry, createServerState } from './servers.js';
import { createAllocationService, createAllocationState } from './allocations.js';
import { systemClock, uuidIds, noopEvents } from './adapters/index.js';
import { createInMemoryTransactionStore } from './adapters/inMemoryTransactionStore.js';
import { fail } from './errors.js';

export { MatchmakingError } from './errors.js';
export { SCHEMA_VERSION } from './config.js';
export * from './adapters/index.js';
export { createInMemoryTransactionStore } from './adapters/inMemoryTransactionStore.js';
export { createSqliteMatchmakingStore, LOCAL_MATCHMAKING_SCHEMA } from './adapters/sqliteMatchmakingStore.js';
export { createSqlitePartyAuthority } from './adapters/sqlitePartyAuthority.js';
export { MockGameServer } from './harness/mockGameServer.js';
export { createMatchmakingHttpServer } from './httpBoundary.js';

/**
 * Ports (all injected except clock/ids/events, which default to local adapters):
 *   clock {now()}, ids {next(prefix)}, events {emit(event)},
 *   signer {sign(string)->string, verify(string, sig)->boolean},
 *   identity {validateParticipant({accountId, characterId, sessionId}) -> {ok, reason?, identityRevision?}},
 *   serverAuth {verify({serverId, credential}) -> boolean}
 */
function services(ctx, state) {
  const queue = createQueueService(ctx, state?.queue);
  const servers = createServerRegistry(ctx, state?.servers);
  const allocations = createAllocationService(ctx, queue, servers, state?.allocations);
  return { ctx, queue, servers, allocations };
}

function createFacade(invoke) {
  let running = false;
  const guarded = (fn) => (...args) => {
    if (running) fail('REENTRANT_OPERATION', 'matchmaking operations cannot be reentered');
    running = true;
    try {
      return fn(...args);
    } finally {
      running = false;
    }
  };
  const methods = {
    queue: ['createTicket', 'getTicket', 'cancelTicket', 'withdrawReadiness', 'updateReadiness', 'expireDue', 'queuedTicketIds'],
    servers: ['register', 'heartbeat', 'drain', 'stop', 'getServer', 'sweep'],
    allocations: ['allocate', 'acceptAllocation', 'issueAdmissionGrant', 'validateAdmission', 'confirmAdmission', 'releaseAllocation', 'releaseAllocationForServer', 'expireAllocation', 'getAllocation', 'checkSettlementAssignment', 'expireDue']
  };
  const publicMethods = (serviceName) => Object.fromEntries(
    methods[serviceName].map((name) => [name, guarded((...args) => invoke.run((s) => s[serviceName][name](...args)))])
  );

  const facade = {
    queue: publicMethods('queue'),
    servers: publicMethods('servers'),
    allocations: publicMethods('allocations'),

    // Time-driven reconciliation; callers (or a scheduler adapter) invoke this.
    tick: guarded(() => invoke.run(({ queue, servers, allocations }) => {
      return {
        expiredTickets: queue.expireDue(),
        unhealthyServers: servers.sweep(),
        expiredAllocations: allocations.expireDue()
      };
    })),

    // Allocates the oldest queued ticket that can be placed; stops when no server is available.
    matchNext: guarded(({ schemaVersion, matchmakingPolicyVersion }) => invoke.run(({ ctx, queue, allocations }) => {
      ctx.assertSchema(schemaVersion);
      ctx.assertPolicy(matchmakingPolicyVersion);
      for (const queueTicketId of queue.queuedTicketIds()) {
        try {
          return allocations.allocate({ schemaVersion, queueTicketId, matchmakingPolicyVersion, idempotencyKey: `auto:${queueTicketId}` });
        } catch (e) {
          if (!ctx.isDomainError(e)) throw e;
          if (e.code === 'SERVER_UNAVAILABLE') return null;
          if (!['IDENTITY_INVALID', 'TICKET_NOT_QUEUED'].includes(e.code)) throw e;
        }
      }
      return null;
    }))
  };
  if (invoke.store) {
    facade.pendingEvents = guarded(() => invoke.store.pendingEvents());
    facade.publishEvents = guarded((publisher, options) => invoke.store.publish(publisher, options));
  }
  return facade;
}

function normalize({ config, clock = systemClock, ids = uuidIds, events = noopEvents, signer, identity, serverAuth }) {
  return { config, clock, ids, events, signer, identity, serverAuth };
}

export function createMatchmaking(options) {
  const ports = normalize(options);
  const current = services(createContext(ports));
  return createFacade({ ...ports, run: (fn) => fn(current) });
}

export function createTransactionalMatchmaking(options) {
  if (options?.events !== undefined) fail('CONFIG_INVALID', 'transactional events require explicit publishEvents');
  const ports = normalize(options);
  const validated = createContext(ports);
  const config = structuredClone(validated.config);
  for (const key of ['supportedSchemaVersions', 'supportedRaidConfigVersions', 'supportedPolicyVersions']) Object.freeze(config[key]);
  ports.config = Object.freeze(config);
  const store = options.store ?? createInMemoryTransactionStore({
    sequence: 0, queue: createQueueState(), servers: createServerState(), allocations: createAllocationState()
  });
  if (options.store) {
    for (const method of ['assertConfig', 'transact', 'pendingEvents', 'publish']) {
      if (typeof store?.[method] !== 'function') fail('CONFIG_INVALID', `store.${method} is required`);
    }
    store.assertConfig(ports.config);
  }
  const run = (fn) => {
    let denial;
    const result = store.transact(({ state, emit }) => {
      const ctx = createContext({ ...ports, transactionState: state, stageEvent: emit });
      try {
        return fn(services(ctx, state));
      } catch (error) {
        if (!ctx.isCommittedDenial(error)) throw error;
        denial = error;
        return undefined;
      }
    });
    if (denial) throw denial;
    return result;
  };
  return createFacade({ ...ports, run, store });
}

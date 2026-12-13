import { createMatchmaking, ManualClock, SequentialIds, RecordingEvents, createHmacSigner, MockGameServer, SCHEMA_VERSION } from '../src/index.js';
import { randomBytes } from 'node:crypto';

// Arbitrary test values only; real limits are product/operations decisions.
export const TEST_CONFIG = {
  supportedSchemaVersions: [1],
  supportedRaidConfigVersions: ['rc1'],
  supportedPolicyVersions: ['p1'],
  minPartySize: 1,
  maxPartySize: 3,
  queueTicketTtlMs: 1000,
  reservationTtlMs: 100,
  admissionTtlMs: 200,
  activeLeaseTtlMs: null,
  grantTtlMs: 150,
  heartbeatTimeoutMs: 50,
  drainDeadlineMs: 300
};

export function setup(overrides = {}, ports = {}, factory = createMatchmaking) {
  const clock = new ManualClock(1000);
  const events = new RecordingEvents();
  const revoked = new Set();
  const identity = {
    revisions: new Map(),
    validateParticipant({ accountId, sessionId }) {
      if (revoked.has(accountId) || sessionId !== `s-${accountId}`) return { ok: false, reason: 'SESSION_REVOKED' };
      return { ok: true, identityRevision: identity.revisions.get(accountId) ?? 1 };
    }
  };
  const serverAuth = { verify: ({ credential }) => credential === 'good-cred' };
  const mm = factory({
    config: { ...TEST_CONFIG, ...overrides },
    clock, events, ids: new SequentialIds(),
    signer: createHmacSigner(randomBytes(32)), identity, serverAuth, ...ports
  });
  const server = (serverId = 'srv1', extra = {}) =>
    new MockGameServer({ matchmaking: mm, serverId, credential: 'good-cred', raidConfigVersions: ['rc1'], policyVersions: ['p1'], ...extra });
  const readyServer = (id) => {
    const s = server(id);
    s.start();
    s.reportReady();
    return s;
  };
  const member = (n) => ({ accountId: `a${n}`, characterId: `c${n}`, sessionId: `s-a${n}`, readiness: 'READY' });
  const ticketReq = (n = 1, extra = {}) => ({
    schemaVersion: SCHEMA_VERSION, requesterAccountId: `a${n}`, requesterCharacterId: `c${n}`,
    roster: [member(n)], raidConfigVersion: 'rc1', idempotencyKey: `k${n}`, ...extra
  });
  const alloc = (queueTicketId, extra = {}) =>
    mm.allocations.allocate({ schemaVersion: SCHEMA_VERSION, queueTicketId, matchmakingPolicyVersion: 'p1', idempotencyKey: 'ak', ...extra });
  return { mm, clock, events, identity, revoked, server, readyServer, member, ticketReq, alloc };
}

import { fail } from './errors.js';
import { nonEmptyString } from './context.js';
import { SCHEMA_VERSION } from './config.js';

const TERMINAL = new Set(['EXPIRED', 'RELEASED', 'FAILED']);
const b64 = (obj) => Buffer.from(JSON.stringify(obj)).toString('base64url');

export const createAllocationState = () => ({
  allocations: new Map(), byKey: new Map(), grants: new Map(), confirmations: new Map()
});

export function createAllocationService(ctx, queue, servers, state = createAllocationState()) {
  const { allocations, byKey, grants, confirmations } = state;

  const view = (a) => structuredClone(a);
  const get = (id) => {
    const a = allocations.get(id) ?? fail('ALLOCATION_NOT_FOUND', 'unknown allocation');
    expire(a);
    if (live(a)) servers.internal.reconcile(a.serverAssignment.serverId);
    return a;
  };

  function finalize(a, state, reason) {
    a.state = state;
    a.terminalReason = reason;
    a.expiresAt = null;
    a.updatedSequence = ctx.nextSeq();
    for (const g of grants.values()) if (g.allocationId === a.allocationId) g.revoked = true;
    servers.internal.releaseAllocation(a.serverAssignment.serverId, a.allocationId);
    queue.internal.releaseMatched(a.queueTicketId, a.allocationId);
    ctx.emit(`allocation_${state.toLowerCase()}`, { allocationId: a.allocationId, queueTicketId: a.queueTicketId }, { reason });
    if (reason === 'RECONCILIATION_REQUIRED') {
      ctx.emit('allocation_reconciliation', { allocationId: a.allocationId });
    }
  }

  const live = (a) => !TERMINAL.has(a.state);

  function expire(a) {
    if (live(a) && a.expiresAt !== null && ctx.clock.now() >= a.expiresAt) {
      ctx.noteReconciliation();
      finalize(a, 'EXPIRED', 'ALLOCATION_EXPIRED');
      return true;
    }
    return false;
  }

  const service = {
    allocate({ schemaVersion, queueTicketId, matchmakingPolicyVersion, idempotencyKey }) {
      ctx.assertSchema(schemaVersion);
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      ctx.assertPolicy(matchmakingPolicyVersion);
      const t = queue.internal.raw(queueTicketId);
      const key = JSON.stringify([queueTicketId, idempotencyKey]);
      const prior = byKey.get(key);
      if (prior) {
        if (prior.policy !== matchmakingPolicyVersion) fail('IDEMPOTENCY_CONFLICT', 'key reused with different policy version');
        return view(get(prior.id));
      }
      if (t.state !== 'QUEUED') ctx.failAfterReconciliation('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
      ctx.assertRaidConfig(t.raidConfigVersion);

      for (const m of t.participantRoster) {
        const id = ctx.validateParticipant({
          accountId: m.accountId,
          characterId: m.characterId,
          sessionId: queue.internal.sessionFor(queueTicketId, m.accountId),
          partyId: t.partyId
        });
        if (!id?.ok) {
          ctx.emit('identity_or_party_revalidation_failed', { queueTicketId }, { reason: id?.reason });
          queue.internal.fail(t, 'IDENTITY_INVALID');
          ctx.failCommitted('IDENTITY_INVALID', 'identity revalidation failed', { reason: id?.reason });
        }
        if ((id.identityRevision ?? null) !== m.identityRevision) {
          queue.internal.fail(t, 'IDENTITY_INVALID');
          ctx.failCommitted('IDENTITY_INVALID', 'identity revision changed since queueing');
        }
      }

      const server = servers.internal.pickAllocatable(t.raidConfigVersion, matchmakingPolicyVersion);
      if (!server) {
        ctx.emit('server_assignment_failed', { queueTicketId });
        ctx.failAfterReconciliation('SERVER_UNAVAILABLE', 'no healthy compatible server');
      }

      const allocationId = ctx.ids.next('al');
      nonEmptyString(allocationId, 'allocationId');
      if (allocations.has(allocationId)) fail('ID_COLLISION', 'allocation ID already exists');
      const seq = ctx.nextSeq();
      const a = {
        allocationId,
        queueTicketId,
        raidConfigVersion: t.raidConfigVersion,
        matchmakingPolicyVersion,
        participantRoster: t.participantRoster.map((m) => ({ ...m, admission: 'PENDING' })),
        serverAssignment: { serverId: server.serverId, leaseVersion: server.leaseVersion },
        state: 'RESERVED',
        reservedSequence: seq,
        updatedSequence: seq,
        expiresAt: ctx.deadline(ctx.config.reservationTtlMs),
        terminalReason: null,
        schemaVersion: SCHEMA_VERSION
      };
      allocations.set(allocationId, a);
      byKey.set(key, { id: allocationId, policy: matchmakingPolicyVersion });
      servers.internal.reserve(server, allocationId);
      queue.internal.markMatched(t, allocationId);
      ctx.emit('allocation_reserved', { allocationId, queueTicketId, serverId: server.serverId });
      return view(a);
    },

    // The assigned server validated the lease and its raid world is ready.
    acceptAllocation({ allocationId, serverId, leaseVersion, credential }) {
      servers.internal.authenticate({ serverId, leaseVersion, credential });
      const a = get(allocationId);
      const sa = a.serverAssignment;
      if (sa.serverId !== serverId || sa.leaseVersion !== leaseVersion) fail('SERVER_MISMATCH', 'not the assigned server or lease');
      if (a.state === 'ADMISSION_PENDING') return view(a);
      if (a.state !== 'RESERVED') ctx.failAfterReconciliation('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      a.state = 'ADMISSION_PENDING';
      a.expiresAt = ctx.deadline(ctx.config.admissionTtlMs);
      a.updatedSequence = ctx.nextSeq();
      ctx.emit('allocation_admission_pending', { allocationId });
      return view(a);
    },

    issueAdmissionGrant({ allocationId, accountId, sessionId }) {
      const a = get(allocationId);
      if (a.state !== 'ADMISSION_PENDING') ctx.failAfterReconciliation('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      const p = a.participantRoster.find((m) => m.accountId === accountId);
      if (!p) fail('NOT_AUTHORIZED', 'not on the allocation roster');
      if (p.admission !== 'PENDING') fail('ADMISSION_ALREADY_DECIDED', `participant already ${p.admission}`);
      if ([...grants.values()].some((g) => g.allocationId === allocationId && g.accountId === accountId && g.used)) {
        fail('ADMISSION_ALREADY_VALIDATED', 'participant grant already consumed');
      }
      if (sessionId !== queue.internal.sessionFor(a.queueTicketId, accountId)) fail('SESSION_MISMATCH', 'not the queued session');
      const id = ctx.validateParticipant({ accountId, characterId: p.characterId, sessionId, partyId: queue.internal.raw(a.queueTicketId).partyId });
      if (!id?.ok || (id.identityRevision ?? null) !== p.identityRevision) fail('IDENTITY_INVALID', 'identity validation failed', { reason: id?.reason });
      const grantId = ctx.ids.next('gr');
      nonEmptyString(grantId, 'grantId');
      if (grants.has(grantId)) fail('ID_COLLISION', 'grant ID already exists');
      const ttl = ctx.config.grantTtlMs;
      const candidates = [ctx.deadline(ttl), a.expiresAt].filter((v) => v !== null);
      const expiresAt = candidates.length ? Math.min(...candidates) : null;
      const payload = {
        schemaVersion: SCHEMA_VERSION, grantId, allocationId, queueTicketId: a.queueTicketId,
        serverId: a.serverAssignment.serverId, accountId, characterId: p.characterId, sessionId,
        raidConfigVersion: a.raidConfigVersion, matchmakingPolicyVersion: a.matchmakingPolicyVersion, expiresAt
      };
      const body = b64(payload);
      const signature = ctx.signer.sign(body);
      if (typeof signature !== 'string' || !signature) fail('SIGNER_INVALID', 'signer returned an invalid signature');
      const endpoint = servers.internal.raw(a.serverAssignment.serverId).endpoint;
      const stored = { allocationId, accountId, payload: structuredClone(payload), used: false, revoked: false };
      for (const g of grants.values()) if (g.allocationId === allocationId && g.accountId === accountId) g.revoked = true;
      grants.set(grantId, stored);
      return {
        token: `${body}.${signature}`,
        endpoint,
        expiresAt
      };
    },

    // Called by the assigned raid server. Always fails closed with a stable reason; never throws on bad input.
    validateAdmission({ token, serverId, leaseVersion, credential, allocationId, sessionId } = {}) {
      const reject = (reason, extra = {}) => {
        ctx.emit(reason === 'GRANT_REPLAYED' ? 'admission_replayed' : 'admission_rejected', { serverId, ...extra }, { reason });
        return { ok: false, reason };
      };
      if (typeof token !== 'string') return reject('GRANT_MALFORMED');
      const parts = token.split('.');
      if (parts.length !== 2) return reject('GRANT_MALFORMED');
      try {
        if (ctx.signer.verify(parts[0], parts[1]) !== true) return reject('GRANT_SIGNATURE_INVALID');
      } catch {
        return reject('GRANT_SIGNATURE_INVALID');
      }
      let p;
      try {
        p = JSON.parse(Buffer.from(parts[0], 'base64url').toString());
      } catch {
        return reject('GRANT_MALFORMED');
      }
      if (!p || typeof p !== 'object') return reject('GRANT_MALFORMED');
      const c = { allocationId: p.allocationId };
      if (!ctx.config.supportedSchemaVersions.includes(p.schemaVersion)) return reject('UNSUPPORTED_VERSION', c);
      if (p.serverId !== serverId) return reject('SERVER_MISMATCH', c);
      try {
        servers.internal.authenticate({ serverId, credential, leaseVersion });
      } catch (e) {
        if (ctx.isServerAuthenticationError(e)) return reject(e.code, c);
        throw e;
      }
      const g = grants.get(p.grantId);
      const a = allocations.has(p.allocationId) ? get(p.allocationId) : null;
      if (!g || !a || g.allocationId !== a.allocationId || g.accountId !== p.accountId) return reject('GRANT_UNKNOWN', c);
      if (allocationId !== a.allocationId) return reject('ALLOCATION_MISMATCH', c);
      if (a.serverAssignment.serverId !== serverId || a.serverAssignment.leaseVersion !== leaseVersion) return reject('SERVER_MISMATCH', c);
      if (g.revoked || !live(a)) return reject('GRANT_REVOKED', c);
      if (g.used) return reject('GRANT_REPLAYED', c);
      if (a.state !== 'ADMISSION_PENDING') return reject('ALLOCATION_STATE_INVALID', c);
      if (p.expiresAt !== null && ctx.clock.now() >= p.expiresAt) return reject('GRANT_EXPIRED', c);
      if (p.raidConfigVersion !== a.raidConfigVersion || p.matchmakingPolicyVersion !== a.matchmakingPolicyVersion) {
        return reject('CONFIGURATION_MISMATCH', c);
      }
      const participant = a.participantRoster.find((m) => m.accountId === p.accountId && m.characterId === p.characterId);
      if (!participant || participant.admission !== 'PENDING') return reject('ADMISSION_ALREADY_DECIDED', c);
      if (sessionId !== p.sessionId) return reject('SESSION_MISMATCH', c);
      const id = ctx.validateParticipant({
        accountId: p.accountId, characterId: p.characterId, sessionId, partyId: queue.internal.raw(a.queueTicketId).partyId
      });
      if (!id?.ok || (id.identityRevision ?? null) !== participant.identityRevision) return reject('IDENTITY_INVALID', c);
      g.used = true;
      return { ok: true, allocationId: a.allocationId, accountId: p.accountId, characterId: p.characterId };
    },

    confirmAdmission({ allocationId, accountId, serverId, leaseVersion, credential, result, reason, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      if (result !== 'ACCEPTED' && result !== 'REJECTED') fail('VALIDATION_FAILED', 'result must be ACCEPTED or REJECTED');
      servers.internal.authenticate({ serverId, leaseVersion, credential });
      const a = get(allocationId);
      if (a.serverAssignment.serverId !== serverId || a.serverAssignment.leaseVersion !== leaseVersion) fail('SERVER_MISMATCH', 'not the assigned server');
      const ck = JSON.stringify([allocationId, accountId, idempotencyKey]);
      const prior = confirmations.get(ck);
      if (prior) {
        if (prior.result !== result) fail('IDEMPOTENCY_CONFLICT', 'key reused with different result');
        return view(a);
      }
      const p = a.participantRoster.find((m) => m.accountId === accountId);
      if (!p) fail('NOT_AUTHORIZED', 'not on the allocation roster');
      if (a.state !== 'ADMISSION_PENDING') ctx.failAfterReconciliation('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      if (p.admission !== 'PENDING') {
        if (p.admission === result) return view(a);
        fail('ADMISSION_ALREADY_DECIDED', `participant already ${p.admission}`);
      }
      if (result === 'ACCEPTED') {
        const consumed = [...grants.values()].find((g) => g.allocationId === allocationId && g.accountId === accountId && g.used && !g.revoked);
        if (!consumed) fail('ADMISSION_NOT_VALIDATED', 'no validated admission grant for participant');
        if (consumed.payload.expiresAt !== null && ctx.clock.now() >= consumed.payload.expiresAt) {
          fail('GRANT_EXPIRED', 'validated grant expired before confirmation');
        }
        const id = ctx.validateParticipant({
          accountId, characterId: p.characterId, sessionId: consumed.payload.sessionId,
          partyId: queue.internal.raw(a.queueTicketId).partyId
        });
        if (!id.ok || (id.identityRevision ?? null) !== p.identityRevision) {
          fail('IDENTITY_INVALID', 'identity changed before confirmation', { reason: id.reason });
        }
        p.admission = 'ACCEPTED';
      } else {
        p.admission = 'REJECTED';
      }
      confirmations.set(ck, { result });
      a.updatedSequence = ctx.nextSeq();
      if (result === 'REJECTED') {
        ctx.emit('admission_rejected', { allocationId }, { reason: reason ?? 'ADMISSION_REJECTED' });
        finalize(a, 'FAILED', 'ADMISSION_REJECTED');
      } else {
        ctx.emit('admission_confirmed', { allocationId });
        if (a.participantRoster.every((m) => m.admission === 'ACCEPTED')) {
          a.state = 'ACTIVE';
          a.expiresAt = ctx.deadline(ctx.config.activeLeaseTtlMs);
          ctx.emit('allocation_active', { allocationId });
        }
      }
      return view(a);
    },

    releaseAllocation({ allocationId, reason, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      const a = get(allocationId);
      if (live(a)) finalize(a, 'RELEASED', reason ?? 'RELEASED');
      return view(a);
    },

    // Authenticated server disconnect/release boundary. It never accepts a
    // caller-supplied lease as authority: the credential and current lease
    // are checked by the server registry before the assignment is released.
    releaseAllocationForServer({ allocationId, serverId, leaseVersion, credential, reason, idempotencyKey }) {
      nonEmptyString(allocationId, 'allocationId');
      nonEmptyString(serverId, 'serverId');
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      servers.internal.authenticate({ serverId, credential, leaseVersion });
      const a = get(allocationId);
      const sa = a.serverAssignment;
      if (sa.serverId !== serverId || sa.leaseVersion !== leaseVersion) {
        fail('SERVER_MISMATCH', 'not the assigned server or lease');
      }
      if (!live(a)) return view(a);
      const reconciliation = a.state === 'ACTIVE' ? 'RECONCILIATION_REQUIRED' : 'SERVER_UNAVAILABLE';
      finalize(a, 'RELEASED', reconciliation);
      return view(a);
    },

    expireAllocation({ allocationId, reason, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      const a = get(allocationId);
      if (live(a)) finalize(a, 'EXPIRED', reason ?? 'ALLOCATION_EXPIRED');
      return view(a);
    },

    getAllocation: (id) => view(get(id)),

    // Trusted in-process lookup only; this does not authenticate the supplied lease.
    checkSettlementAssignment(input) {
      if (!input || typeof input !== 'object' || Array.isArray(input)) return false;
      const { allocationId, serverId, leaseVersion, accountId, characterId } = input;
      if (typeof allocationId !== 'string' || typeof serverId !== 'string'
        || typeof accountId !== 'string' || typeof characterId !== 'string'
        || !Number.isSafeInteger(leaseVersion) || leaseVersion < 1
        || !allocations.has(allocationId)) return false;
      const a = get(allocationId);
      if (a.state !== 'ACTIVE' || a.serverAssignment.serverId !== serverId
        || a.serverAssignment.leaseVersion !== leaseVersion) return false;
      const server = servers.internal.raw(serverId);
      return server.leaseVersion === leaseVersion && server.allocationId === allocationId
        && (server.state === 'ALLOCATED' || server.state === 'DRAINING')
        && a.participantRoster.some((p) => p.accountId === accountId
          && p.characterId === characterId && p.admission === 'ACCEPTED');
    },

    expireDue() {
      const out = [];
      for (const a of allocations.values()) {
        if (expire(a)) out.push(a.allocationId);
      }
      return out;
    }
  };

  // Matchmaking may release placement but never fabricates a raid outcome.
  queue.internal.bindAllocationReconciler((allocationId) => get(allocationId));
  servers.bindAllocationLossHandler((allocationId, reason) => {
    const a = allocations.get(allocationId);
    if (!a || !live(a)) return;
    ctx.emit('server_assignment_changed', { allocationId, serverId: a.serverAssignment.serverId }, { reason });
    finalize(a, 'RELEASED', a.state === 'ACTIVE' ? 'RECONCILIATION_REQUIRED' : 'SERVER_UNAVAILABLE');
  });

  return service;
}

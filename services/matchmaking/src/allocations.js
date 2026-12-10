import { fail } from './errors.js';
import { nonEmptyString } from './context.js';
import { SCHEMA_VERSION } from './config.js';

const TERMINAL = new Set(['EXPIRED', 'RELEASED', 'FAILED']);
const b64 = (obj) => Buffer.from(JSON.stringify(obj)).toString('base64url');

export function createAllocationService(ctx, queue, servers) {
  const allocations = new Map();
  const byKey = new Map();
  const grants = new Map(); // grantId -> { allocationId, accountId, used, revoked }
  const confirmations = new Map();

  const view = (a) => structuredClone(a);
  const get = (id) => allocations.get(id) ?? fail('ALLOCATION_NOT_FOUND', 'unknown allocation');

  function finalize(a, state, reason) {
    a.state = state;
    a.terminalReason = reason;
    a.expiresAt = null;
    a.updatedSequence = ctx.nextSeq();
    for (const g of grants.values()) if (g.allocationId === a.allocationId) g.revoked = true;
    servers.internal.releaseAllocation(a.serverAssignment.serverId, a.allocationId);
    ctx.emit(`allocation_${state.toLowerCase()}`, { allocationId: a.allocationId, queueTicketId: a.queueTicketId }, { reason });
    if (reason === 'RECONCILIATION_REQUIRED') {
      ctx.emit('allocation_reconciliation', { allocationId: a.allocationId });
    }
  }

  const live = (a) => !TERMINAL.has(a.state);

  const service = {
    allocate({ schemaVersion, queueTicketId, matchmakingPolicyVersion, idempotencyKey }) {
      ctx.assertSchema(schemaVersion);
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      ctx.assertPolicy(matchmakingPolicyVersion);
      const t = queue.internal.raw(queueTicketId);
      const key = `${queueTicketId}:${idempotencyKey}`;
      const prior = byKey.get(key);
      if (prior) {
        if (prior.policy !== matchmakingPolicyVersion) fail('IDEMPOTENCY_CONFLICT', 'key reused with different policy version');
        return view(allocations.get(prior.id));
      }
      if (t.state !== 'QUEUED') fail('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
      ctx.assertRaidConfig(t.raidConfigVersion);

      for (const m of t.participantRoster) {
        const id = ctx.identity.validateParticipant({
          accountId: m.accountId,
          characterId: m.characterId,
          sessionId: queue.internal.sessionFor(queueTicketId, m.accountId)
        });
        if (!id?.ok) {
          ctx.emit('identity_or_party_revalidation_failed', { queueTicketId }, { reason: id?.reason });
          queue.internal.fail(t, 'IDENTITY_INVALID');
          fail('IDENTITY_INVALID', 'identity revalidation failed', { reason: id?.reason });
        }
        if (id.identityRevision !== m.identityRevision) {
          queue.internal.fail(t, 'IDENTITY_INVALID');
          fail('IDENTITY_INVALID', 'identity revision changed since queueing');
        }
      }

      const server = servers.internal.pickAllocatable(t.raidConfigVersion, matchmakingPolicyVersion);
      if (!server) {
        ctx.emit('server_assignment_failed', { queueTicketId });
        fail('SERVER_UNAVAILABLE', 'no healthy compatible server');
      }

      const allocationId = ctx.ids.next('al');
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
    acceptAllocation({ allocationId, serverId, leaseVersion }) {
      const a = get(allocationId);
      const sa = a.serverAssignment;
      if (sa.serverId !== serverId || sa.leaseVersion !== leaseVersion) fail('SERVER_MISMATCH', 'not the assigned server or lease');
      if (a.state === 'ADMISSION_PENDING') return view(a);
      if (a.state !== 'RESERVED') fail('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      a.state = 'ADMISSION_PENDING';
      a.expiresAt = ctx.deadline(ctx.config.admissionTtlMs);
      a.updatedSequence = ctx.nextSeq();
      ctx.emit('allocation_admission_pending', { allocationId });
      return view(a);
    },

    issueAdmissionGrant({ allocationId, accountId, sessionId }) {
      const a = get(allocationId);
      if (a.state !== 'ADMISSION_PENDING') fail('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      const p = a.participantRoster.find((m) => m.accountId === accountId);
      if (!p) fail('NOT_AUTHORIZED', 'not on the allocation roster');
      const id = ctx.identity.validateParticipant({ accountId, characterId: p.characterId, sessionId });
      if (!id?.ok) fail('IDENTITY_INVALID', 'identity validation failed', { reason: id?.reason });
      for (const g of grants.values()) if (g.allocationId === allocationId && g.accountId === accountId) g.revoked = true;
      const grantId = ctx.ids.next('gr');
      const ttl = ctx.config.grantTtlMs;
      const candidates = [ctx.deadline(ttl), a.expiresAt].filter((v) => v !== null);
      const expiresAt = candidates.length ? Math.min(...candidates) : null;
      const payload = {
        schemaVersion: SCHEMA_VERSION, grantId, allocationId, queueTicketId: a.queueTicketId,
        serverId: a.serverAssignment.serverId, accountId, characterId: p.characterId, sessionId,
        raidConfigVersion: a.raidConfigVersion, matchmakingPolicyVersion: a.matchmakingPolicyVersion, expiresAt
      };
      grants.set(grantId, { allocationId, accountId, used: false, revoked: false });
      const body = b64(payload);
      return {
        token: `${body}.${ctx.signer.sign(body)}`,
        endpoint: servers.internal.raw(a.serverAssignment.serverId).endpoint,
        expiresAt
      };
    },

    // Called by the assigned raid server. Always fails closed with a stable reason; never throws on bad input.
    validateAdmission({ token, serverId, sessionId }) {
      const reject = (reason, extra = {}) => {
        ctx.emit(reason === 'GRANT_REPLAYED' ? 'admission_replayed' : 'admission_rejected', { serverId, ...extra }, { reason });
        return { ok: false, reason };
      };
      if (typeof token !== 'string') return reject('GRANT_MALFORMED');
      const parts = token.split('.');
      if (parts.length !== 2) return reject('GRANT_MALFORMED');
      if (!ctx.signer.verify(parts[0], parts[1])) return reject('GRANT_SIGNATURE_INVALID');
      let p;
      try {
        p = JSON.parse(Buffer.from(parts[0], 'base64url').toString());
      } catch {
        return reject('GRANT_MALFORMED');
      }
      if (!p || typeof p !== 'object') return reject('GRANT_MALFORMED');
      const c = { allocationId: p.allocationId };
      if (!ctx.config.supportedSchemaVersions.includes(p.schemaVersion)) return reject('UNSUPPORTED_VERSION', c);
      const g = grants.get(p.grantId);
      const a = allocations.get(p.allocationId);
      if (!g || !a || g.allocationId !== a.allocationId || g.accountId !== p.accountId) return reject('GRANT_UNKNOWN', c);
      if (p.serverId !== serverId || a.serverAssignment.serverId !== serverId) return reject('SERVER_MISMATCH', c);
      if (g.revoked || !live(a)) return reject('GRANT_REVOKED', c);
      if (a.state !== 'ADMISSION_PENDING' && a.state !== 'RESERVED') return reject('ALLOCATION_STATE_INVALID', c);
      if (p.expiresAt !== null && ctx.clock.now() >= p.expiresAt) return reject('GRANT_EXPIRED', c);
      if (p.raidConfigVersion !== a.raidConfigVersion || p.matchmakingPolicyVersion !== a.matchmakingPolicyVersion) {
        return reject('CONFIGURATION_MISMATCH', c);
      }
      if (g.used) return reject('GRANT_REPLAYED', c);
      if (sessionId !== p.sessionId) return reject('SESSION_MISMATCH', c);
      const id = ctx.identity.validateParticipant({ accountId: p.accountId, characterId: p.characterId, sessionId });
      if (!id?.ok) return reject('IDENTITY_INVALID', c);
      g.used = true;
      return { ok: true, allocationId: a.allocationId, accountId: p.accountId, characterId: p.characterId };
    },

    confirmAdmission({ allocationId, accountId, serverId, result, reason, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      if (result !== 'ACCEPTED' && result !== 'REJECTED') fail('VALIDATION_FAILED', 'result must be ACCEPTED or REJECTED');
      const a = get(allocationId);
      if (a.serverAssignment.serverId !== serverId) fail('SERVER_MISMATCH', 'not the assigned server');
      const ck = `${allocationId}:${accountId}:${idempotencyKey}`;
      const prior = confirmations.get(ck);
      if (prior) {
        if (prior.result !== result) fail('IDEMPOTENCY_CONFLICT', 'key reused with different result');
        return view(a);
      }
      const p = a.participantRoster.find((m) => m.accountId === accountId);
      if (!p) fail('NOT_AUTHORIZED', 'not on the allocation roster');
      if (a.state !== 'ADMISSION_PENDING') fail('ALLOCATION_STATE_INVALID', `allocation is ${a.state}`);
      if (p.admission !== 'PENDING') {
        if (p.admission === result) return view(a);
        fail('ADMISSION_ALREADY_DECIDED', `participant already ${p.admission}`);
      }
      if (result === 'ACCEPTED') {
        const consumed = [...grants.values()].some((g) => g.allocationId === allocationId && g.accountId === accountId && g.used && !g.revoked);
        if (!consumed) fail('ADMISSION_NOT_VALIDATED', 'no validated admission grant for participant');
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

    expireAllocation({ allocationId, reason, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      const a = get(allocationId);
      if (live(a)) finalize(a, 'EXPIRED', reason ?? 'ALLOCATION_EXPIRED');
      return view(a);
    },

    getAllocation: (id) => view(get(id)),

    expireDue() {
      const now = ctx.clock.now();
      const out = [];
      for (const a of allocations.values()) {
        if (live(a) && a.expiresAt !== null && now >= a.expiresAt) {
          finalize(a, 'EXPIRED', 'ALLOCATION_EXPIRED');
          out.push(a.allocationId);
        }
      }
      return out;
    }
  };

  // Matchmaking may release placement but never fabricates a raid outcome.
  servers.bindAllocationLossHandler((allocationId, reason) => {
    const a = allocations.get(allocationId);
    if (!a || !live(a)) return;
    ctx.emit('server_assignment_changed', { allocationId, serverId: a.serverAssignment.serverId }, { reason });
    finalize(a, 'RELEASED', a.state === 'ACTIVE' ? 'RECONCILIATION_REQUIRED' : 'SERVER_UNAVAILABLE');
  });

  return service;
}

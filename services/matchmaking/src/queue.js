import { fail } from './errors.js';
import { nonEmptyString } from './context.js';

const READINESS = new Set(['READY', 'NOT_READY', 'INELIGIBLE']);
const REASONS = new Set([
  'IDENTITY_INVALID', 'SESSION_EXPIRED', 'PARTY_INELIGIBLE', 'CHARACTER_INELIGIBLE',
  'CONFIGURATION_MISMATCH', 'LEADER_OR_POLICY_REQUIRED', 'WITHDRAWN'
]);

const fingerprint = (req) =>
  JSON.stringify({
    a: req.requesterAccountId,
    c: req.requesterCharacterId,
    p: req.partyId ?? null,
    l: req.partyLeaderAccountId ?? null,
    r: req.raidConfigVersion,
    s: req.schemaVersion,
    roster: [...req.roster]
      .map((m) => [m.accountId, m.characterId, m.sessionId, m.readiness])
      .sort((x, y) => (x[0] < y[0] ? -1 : 1))
  });

export const createQueueState = () => ({
  tickets: new Map(), privateData: new Map(), byKey: new Map(), activeByAccount: new Map()
});

export function createQueueService(ctx, state = createQueueState()) {
  const { tickets, privateData, byKey, activeByAccount } = state;
  let reconcileAllocation = () => {};

  const view = (t) => structuredClone(t);

  function privateFor(queueTicketId) {
    const privateTicket = privateData.get(queueTicketId);
    if (!privateTicket) fail('TICKET_NOT_FOUND', 'unknown queue ticket');
    if (!(privateTicket.sessions instanceof Map) || !(privateTicket.revisions instanceof Map)) {
      throw new Error('corrupt matchmaking queue private state');
    }
    if (privateTicket.cancellationKeys !== undefined && !(privateTicket.cancellationKeys instanceof Map)) {
      throw new Error('corrupt matchmaking queue private state');
    }
    if (privateTicket.withdrawalKeys !== undefined && !(privateTicket.withdrawalKeys instanceof Map)) {
      throw new Error('corrupt matchmaking queue private state');
    }
    if (!(privateTicket.cancellationKeys instanceof Map)) privateTicket.cancellationKeys = new Map();
    if (!(privateTicket.withdrawalKeys instanceof Map)) privateTicket.withdrawalKeys = new Map();
    return privateTicket;
  }

  function terminate(t, state, reason) {
    t.state = state;
    t.terminalReason = reason;
    t.updatedSequence = ctx.nextSeq();
    for (const m of t.participantRoster) {
      if (activeByAccount.get(m.accountId) === t.queueTicketId) activeByAccount.delete(m.accountId);
    }
    ctx.emit(`queue_ticket_${state.toLowerCase()}`, { queueTicketId: t.queueTicketId }, { reason });
  }

  function expire(t) {
    if (t.state === 'QUEUED' && t.expiresAt !== null && ctx.clock.now() >= t.expiresAt) {
      ctx.noteReconciliation();
      terminate(t, 'EXPIRED', 'QUEUE_TIMEOUT');
      return true;
    }
    return false;
  }

  const get = (id) => {
    const t = tickets.get(id) ?? fail('TICKET_NOT_FOUND', 'unknown queue ticket');
    expire(t);
    return t;
  };

  return {
    createTicket(req) {
      ctx.assertSchema(req?.schemaVersion);
      nonEmptyString(req.idempotencyKey, 'idempotencyKey');
      nonEmptyString(req.requesterAccountId, 'requesterAccountId');
      ctx.assertRaidConfig(req.raidConfigVersion);
      if (!Array.isArray(req.roster)) fail('VALIDATION_FAILED', 'roster must be an array');
      for (const m of req.roster) {
        nonEmptyString(m?.accountId, 'accountId');
        nonEmptyString(m.characterId, 'characterId');
        nonEmptyString(m.sessionId, 'sessionId');
      }

      const fp = fingerprint(req);
      const key = JSON.stringify([req.requesterAccountId, req.idempotencyKey]);
      const prior = byKey.get(key);
      if (prior) {
        if (prior.fp !== fp) fail('IDEMPOTENCY_CONFLICT', 'idempotency key reused with different request');
        return view(get(prior.ticketId));
      }

      const { minPartySize, maxPartySize } = ctx.config;
      if (req.roster.length < minPartySize || req.roster.length > maxPartySize) {
        fail('PARTY_INELIGIBLE', 'roster size outside configured bounds');
      }
      const accounts = new Set();
      const characters = new Set();
      for (const m of req.roster) {
        nonEmptyString(m?.accountId, 'accountId');
        nonEmptyString(m.characterId, 'characterId');
        nonEmptyString(m.sessionId, 'sessionId');
        if (accounts.has(m.accountId) || characters.has(m.characterId)) fail('VALIDATION_FAILED', 'duplicate roster identity');
        accounts.add(m.accountId);
        characters.add(m.characterId);
      }
      const requester = req.roster.find((m) => m.accountId === req.requesterAccountId);
      if (!requester || requester.characterId !== req.requesterCharacterId) {
        fail('VALIDATION_FAILED', 'requester must be a roster member');
      }
      if (req.roster.length > 1 && !req.partyId) fail('VALIDATION_FAILED', 'partyId required for multi-member roster');
      if (req.partyId && req.partyLeaderAccountId !== req.requesterAccountId) {
        fail('PARTY_INELIGIBLE', 'only the party leader may create the queue request');
      }

      const roster = [];
      for (const t of tickets.values()) expire(t);
      for (const m of req.roster) {
        const activeId = activeByAccount.get(m.accountId);
        const active = activeId && tickets.get(activeId);
        if (active?.state === 'MATCHED') reconcileAllocation(active.allocationId);
      }
      for (const m of req.roster) {
        if (m.readiness !== 'READY') fail('PARTY_INELIGIBLE', 'every member must be READY');
        if (activeByAccount.has(m.accountId)) fail('ALREADY_QUEUED', 'member already has an active ticket');
        const id = ctx.validateParticipant({
          accountId: m.accountId, characterId: m.characterId, sessionId: m.sessionId, partyId: req.partyId ?? null
        });
        if (!id?.ok) fail('IDENTITY_INVALID', 'identity validation failed', { reason: id?.reason });
        roster.push({ accountId: m.accountId, characterId: m.characterId, readiness: 'READY', identityRevision: id.identityRevision ?? null });
      }

      const queueTicketId = ctx.ids.next('qt');
      nonEmptyString(queueTicketId, 'queueTicketId');
      if (tickets.has(queueTicketId)) fail('ID_COLLISION', 'queue ticket ID already exists');
      const seq = ctx.nextSeq();
      const ticket = {
        queueTicketId,
        partyId: req.partyId ?? null,
        requesterAccountId: req.requesterAccountId,
        participantRoster: roster,
        raidConfigVersion: req.raidConfigVersion,
        state: 'QUEUED',
        allocationId: null,
        createdSequence: seq,
        updatedSequence: seq,
        expiresAt: ctx.deadline(ctx.config.queueTicketTtlMs),
        terminalReason: null,
        schemaVersion: req.schemaVersion
      };
      tickets.set(queueTicketId, ticket);
      privateData.set(queueTicketId, {
        sessions: new Map(req.roster.map((m) => [m.accountId, m.sessionId])),
        revisions: new Map(),
        cancellationKeys: new Map(),
        withdrawalKeys: new Map()
      });
      byKey.set(key, { fp, ticketId: queueTicketId });
      for (const m of roster) activeByAccount.set(m.accountId, queueTicketId);
      ctx.emit('queue_ticket_created', { queueTicketId, partyId: ticket.partyId });
      return view(ticket);
    },

    getTicket: (id) => view(get(id)),

    cancelTicket({ queueTicketId, requesterAccountId, idempotencyKey }) {
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      const t = get(queueTicketId);
      if (t.requesterAccountId !== requesterAccountId) fail('NOT_AUTHORIZED', 'only the ticket creator may cancel');
      if (t.state === 'CANCELLED') return view(t);
      if (t.state !== 'QUEUED') ctx.failAfterReconciliation('TICKET_NOT_CANCELLABLE', `ticket is ${t.state}`);
      const privateTicket = privateFor(queueTicketId);
      const key = JSON.stringify([queueTicketId, idempotencyKey]);
      const prior = privateTicket.cancellationKeys.get(key);
      if (prior) {
        if (prior.requesterAccountId !== requesterAccountId) fail('IDEMPOTENCY_CONFLICT', 'idempotency key reused with different cancellation request');
        return view(t);
      }
      privateTicket.cancellationKeys.set(key, { requesterAccountId });
      terminate(t, 'CANCELLED', 'USER_CANCELLED');
      return view(t);
    },

    // A roster member may withdraw its own queued readiness. The queued session
    // and canonical identity are rechecked before the ticket is cancelled.
    withdrawReadiness({ schemaVersion, queueTicketId, accountId, sessionId, idempotencyKey }) {
      ctx.assertSchema(schemaVersion);
      nonEmptyString(idempotencyKey, 'idempotencyKey');
      nonEmptyString(accountId, 'accountId');
      nonEmptyString(sessionId, 'sessionId');
      const t = get(queueTicketId);
      const member = t.participantRoster.find((m) => m.accountId === accountId);
      if (!member) fail('NOT_AUTHORIZED', 'not a ticket participant');
      const privateTicket = privateFor(queueTicketId);
      if (privateTicket.sessions.get(accountId) !== sessionId) fail('NOT_AUTHORIZED', 'not the queued session');
      const key = JSON.stringify([queueTicketId, accountId, idempotencyKey]);
      const prior = privateTicket.withdrawalKeys.get(key);
      if (prior) {
        if (prior.sessionId !== sessionId) fail('IDEMPOTENCY_CONFLICT', 'idempotency key reused with a different session');
        return view(t);
      }
      if (t.state !== 'QUEUED') ctx.failAfterReconciliation('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
      const id = ctx.validateParticipant({
        accountId,
        characterId: member.characterId,
        sessionId,
        partyId: t.partyId
      });
      if (!id?.ok || (id.identityRevision ?? null) !== member.identityRevision) {
        fail('IDENTITY_INVALID', 'identity validation failed', { reason: id?.reason });
      }
      privateTicket.withdrawalKeys.set(key, { sessionId });
      member.readiness = 'NOT_READY';
      ctx.emit('readiness_changed', { queueTicketId, accountId }, { state: 'NOT_READY', reasons: ['WITHDRAWN'] });
      ctx.emit('readiness_invalidated', { queueTicketId }, { reasons: ['WITHDRAWN'] });
      terminate(t, 'CANCELLED', 'PARTY_WITHDRAWAL');
      return view(t);
    },

    // A non-READY member invalidates the ticket deterministically; no silent replacement.
    updateReadiness({ schemaVersion, queueTicketId, accountId, state, reasons = [], revision }) {
      ctx.assertSchema(schemaVersion);
      if (!READINESS.has(state)) fail('VALIDATION_FAILED', 'unknown readiness state');
      for (const r of reasons) if (!REASONS.has(r)) fail('VALIDATION_FAILED', `unknown reason code ${r}`);
      const t = get(queueTicketId);
      if (!t.participantRoster.some((m) => m.accountId === accountId)) fail('NOT_AUTHORIZED', 'not a ticket participant');
      if (t.state !== 'QUEUED') ctx.failAfterReconciliation('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
      const revisions = privateFor(queueTicketId).revisions;
      if (!Number.isInteger(revision) || revision <= (revisions.get(accountId) ?? 0)) fail('STALE_REVISION', 'stale readiness revision');
      revisions.set(accountId, revision);
      if (state === 'READY') return view(t);
      t.participantRoster.find((m) => m.accountId === accountId).readiness = state;
      ctx.emit('readiness_invalidated', { queueTicketId }, { reasons });
      terminate(t, 'FAILED', 'PARTY_INELIGIBLE');
      return view(t);
    },

    expireDue() {
      const expired = [];
      for (const t of tickets.values()) {
        if (expire(t)) expired.push(t.queueTicketId);
      }
      return expired;
    },

    queuedTicketIds: () =>
      [...tickets.values()].filter((t) => { expire(t); return t.state === 'QUEUED'; }).sort((a, b) => a.createdSequence - b.createdSequence).map((t) => t.queueTicketId),

    // Internal surface for the allocation service.
    internal: {
      raw: get,
      sessionFor: (ticketId, accountId) => privateFor(ticketId).sessions.get(accountId),
      markMatched(t, allocationId) {
        if (t.state !== 'QUEUED') fail('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
        t.state = 'MATCHED';
        t.allocationId = allocationId;
        t.updatedSequence = ctx.nextSeq();
        ctx.emit('queue_ticket_matched', { queueTicketId: t.queueTicketId, allocationId });
      },
      bindAllocationReconciler(fn) { reconcileAllocation = fn; },
      releaseMatched(ticketId, allocationId) {
        const t = tickets.get(ticketId);
        if (!t || t.state !== 'MATCHED' || t.allocationId !== allocationId) return;
        for (const m of t.participantRoster) {
          if (activeByAccount.get(m.accountId) === ticketId) activeByAccount.delete(m.accountId);
        }
      },
      fail: (t, reason) => terminate(t, 'FAILED', reason)
    }
  };
}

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

export function createQueueService(ctx) {
  const tickets = new Map();
  const privateData = new Map(); // ticketId -> { sessions, revisions }
  const byKey = new Map();
  const activeByAccount = new Map();

  const view = (t) => structuredClone(t);

  function terminate(t, state, reason) {
    t.state = state;
    t.terminalReason = reason;
    t.updatedSequence = ctx.nextSeq();
    for (const m of t.participantRoster) activeByAccount.delete(m.accountId);
    ctx.emit(`queue_ticket_${state.toLowerCase()}`, { queueTicketId: t.queueTicketId }, { reason });
  }

  const get = (id) => tickets.get(id) ?? fail('TICKET_NOT_FOUND', 'unknown queue ticket');

  return {
    createTicket(req) {
      ctx.assertSchema(req?.schemaVersion);
      nonEmptyString(req.idempotencyKey, 'idempotencyKey');
      nonEmptyString(req.requesterAccountId, 'requesterAccountId');
      ctx.assertRaidConfig(req.raidConfigVersion);
      if (!Array.isArray(req.roster)) fail('VALIDATION_FAILED', 'roster must be an array');

      const fp = fingerprint(req);
      const key = `${req.requesterAccountId}:${req.idempotencyKey}`;
      const prior = byKey.get(key);
      if (prior) {
        if (prior.fp !== fp) fail('IDEMPOTENCY_CONFLICT', 'idempotency key reused with different request');
        return view(tickets.get(prior.ticketId));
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
      for (const m of req.roster) {
        if (m.readiness !== 'READY') fail('PARTY_INELIGIBLE', 'every member must be READY');
        if (activeByAccount.has(m.accountId)) fail('ALREADY_QUEUED', 'member already has an active ticket');
        const id = ctx.identity.validateParticipant({ accountId: m.accountId, characterId: m.characterId, sessionId: m.sessionId });
        if (!id?.ok) fail('IDENTITY_INVALID', 'identity validation failed', { reason: id?.reason });
        roster.push({ accountId: m.accountId, characterId: m.characterId, readiness: 'READY', identityRevision: id.identityRevision ?? null });
      }

      const queueTicketId = ctx.ids.next('qt');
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
        revisions: new Map()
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
      if (t.state !== 'QUEUED') fail('TICKET_NOT_CANCELLABLE', `ticket is ${t.state}`);
      terminate(t, 'CANCELLED', 'USER_CANCELLED');
      return view(t);
    },

    // A non-READY member invalidates the ticket deterministically; no silent replacement.
    updateReadiness({ schemaVersion, queueTicketId, accountId, state, reasons = [], revision }) {
      ctx.assertSchema(schemaVersion);
      if (!READINESS.has(state)) fail('VALIDATION_FAILED', 'unknown readiness state');
      for (const r of reasons) if (!REASONS.has(r)) fail('VALIDATION_FAILED', `unknown reason code ${r}`);
      const t = get(queueTicketId);
      if (!t.participantRoster.some((m) => m.accountId === accountId)) fail('NOT_AUTHORIZED', 'not a ticket participant');
      if (t.state !== 'QUEUED') fail('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
      const revisions = privateData.get(queueTicketId).revisions;
      if (!Number.isInteger(revision) || revision <= (revisions.get(accountId) ?? 0)) fail('STALE_REVISION', 'stale readiness revision');
      revisions.set(accountId, revision);
      if (state === 'READY') return view(t);
      t.participantRoster.find((m) => m.accountId === accountId).readiness = state;
      ctx.emit('readiness_invalidated', { queueTicketId }, { reasons });
      terminate(t, 'FAILED', 'PARTY_INELIGIBLE');
      return view(t);
    },

    expireDue() {
      const now = ctx.clock.now();
      const expired = [];
      for (const t of tickets.values()) {
        if (t.state === 'QUEUED' && t.expiresAt !== null && now >= t.expiresAt) {
          terminate(t, 'EXPIRED', 'QUEUE_TIMEOUT');
          expired.push(t.queueTicketId);
        }
      }
      return expired;
    },

    queuedTicketIds: () =>
      [...tickets.values()].filter((t) => t.state === 'QUEUED').sort((a, b) => a.createdSequence - b.createdSequence).map((t) => t.queueTicketId),

    // Internal surface for the allocation service.
    internal: {
      raw: get,
      sessionFor: (ticketId, accountId) => privateData.get(ticketId)?.sessions.get(accountId),
      markMatched(t, allocationId) {
        if (t.state !== 'QUEUED') fail('TICKET_NOT_QUEUED', `ticket is ${t.state}`);
        t.state = 'MATCHED';
        t.allocationId = allocationId;
        t.updatedSequence = ctx.nextSeq();
        for (const m of t.participantRoster) activeByAccount.delete(m.accountId);
        ctx.emit('queue_ticket_matched', { queueTicketId: t.queueTicketId, allocationId });
      },
      fail: (t, reason) => terminate(t, 'FAILED', reason)
    }
  };
}

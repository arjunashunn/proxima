import { createServer as createHttpServer } from 'node:http';
import { createServer as createHttpsServer } from 'node:https';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;

class BoundaryError extends Error {
  constructor(status, code, message) {
    super(message);
    this.status = status;
    this.code = code;
  }
}

function bearer(request) {
  const value = request.headers.authorization;
  const match = typeof value === 'string' ? /^Bearer ([^\s]+)$/.exec(value) : null;
  return match?.[1] ?? null;
}

function send(response, status, body) {
  const payload = JSON.stringify(body);
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(payload),
    'Cache-Control': 'no-store',
  });
  response.end(payload);
}

async function readJson(request) {
  if (!/^application\/json(?:\s*;|$)/i.test(request.headers['content-type'] ?? '')) {
    throw new BoundaryError(415, 'UNSUPPORTED_MEDIA_TYPE', 'Content-Type must be application/json.');
  }
  const parts = [];
  let size = 0;
  for await (const part of request) {
    size += part.length;
    if (size > 1024 * 1024) throw new BoundaryError(413, 'REQUEST_TOO_LARGE', 'Request body exceeds 1 MiB.');
    parts.push(part);
  }
  try {
    return JSON.parse(Buffer.concat(parts).toString('utf8'));
  } catch {
    throw new BoundaryError(400, 'INVALID_JSON', 'Request body is not valid JSON.');
  }
}

function exactKeys(value, keys) {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
    && Object.keys(value).length === keys.length
    && Object.keys(value).every((key) => keys.includes(key));
}

function statusFor(code) {
  if (['UNAUTHENTICATED', 'UNAUTHORIZED', 'NOT_AUTHORIZED'].includes(code)) return 401;
  if (['LIFECYCLE_UNAUTHENTICATED'].includes(code)) return 401;
  if (code === 'FORBIDDEN') return 403;
  if (['LIFECYCLE_FORBIDDEN'].includes(code)) return 403;
  if (['SERVER_MISMATCH', 'LEASE_FENCED', 'SERVER_NOT_ACTIVE', 'SESSION_MISMATCH',
    'IDENTITY_INVALID', 'IDENTITY_UNAVAILABLE', 'PARTY_INELIGIBLE', 'ALLOCATION_STATE_INVALID',
    'TICKET_NOT_QUEUED', 'TICKET_NOT_CANCELLABLE', 'ADMISSION_ALREADY_DECIDED',
    'ADMISSION_ALREADY_VALIDATED', 'ADMISSION_NOT_VALIDATED', 'STALE_REVISION', 'ALLOCATION_NOT_ACTIVE',
    'PARTY_MEMBER_EXISTS', 'PARTY_MEMBER_NOT_FOUND', 'IDEMPOTENCY_CONFLICT',
    'INVITATION_STATE_INVALID'].includes(code)) return 409;
  if (['UNSUPPORTED_VERSION', 'VALIDATION_FAILED', 'INVALID_REQUEST', 'CONFIGURATION_MISMATCH'].includes(code)) return 400;
  if (['TICKET_NOT_FOUND', 'ALLOCATION_NOT_FOUND', 'SERVER_UNKNOWN', 'PARTY_NOT_FOUND', 'INVITATION_NOT_FOUND', 'BINDING_NOT_FOUND', 'CREDENTIAL_NOT_FOUND'].includes(code)) return 404;
  if (['SERVER_UNAVAILABLE', 'AUTHENTICATION_UNAVAILABLE', 'IDENTITY_UNAVAILABLE', 'CREDENTIAL_AUTHORITY_UNAVAILABLE', 'LIFECYCLE_AUTHENTICATION_UNAVAILABLE', 'LIFECYCLE_AUTHORIZATION_UNAVAILABLE'].includes(code)) return 503;
  return 500;
}

function authenticate(request, authenticator) {
  const credential = bearer(request);
  if (!credential) throw new BoundaryError(401, 'UNAUTHENTICATED', 'A bearer credential is required.');
  let principal;
  try {
    principal = authenticator.authenticate(credential);
  } catch {
    throw new BoundaryError(503, 'AUTHENTICATION_UNAVAILABLE', 'Authentication could not be determined.');
  }
  if (!principal || principal.trusted !== true || typeof principal.id !== 'string') {
    throw new BoundaryError(401, 'UNAUTHENTICATED', 'The bearer credential was not accepted.');
  }
  return { credential, principal };
}

function requirePlayer(principal) {
  if (principal.kind !== 'game_player'
    || !ID.test(principal.accountId ?? '')
    || !ID.test(principal.characterId ?? '')
    || !ID.test(principal.sessionId ?? '')) {
    throw new BoundaryError(403, 'FORBIDDEN', 'A game player principal is required.');
  }
}

function requireSolo(principal) {
  requirePlayer(principal);
  if (principal.partyId !== null) {
    throw new BoundaryError(403, 'FORBIDDEN', 'A solo player principal is required.');
  }
}

function resolveParty(partyAuthority, { partyId, principal }) {
  if (typeof partyAuthority?.resolveParty !== 'function') {
    throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'No trusted party authority is configured.');
  }
  let resolved;
  try {
    resolved = partyAuthority.resolveParty({ partyId, principal });
  } catch {
    throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'The trusted party authority could not be determined.');
  }
  if (resolved !== null && typeof resolved === 'object'
    && (typeof resolved.then === 'function' || typeof resolved.catch === 'function')) {
    throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'The party authority must be synchronous.');
  }
  if (resolved?.ok === false) {
    throw new BoundaryError(409, resolved.code ?? 'PARTY_UNAVAILABLE', 'The party is unavailable or ineligible.');
  }
  if (resolved?.partyId !== partyId
    || resolved.leaderAccountId !== principal.accountId
    || !Array.isArray(resolved.roster)
    || resolved.roster.length === 0
    || resolved.roster.length > 128) {
    throw new BoundaryError(502, 'INVALID_PARTY_AUTHORITY_RESPONSE', 'The party authority returned an invalid roster.');
  }
  const accounts = new Set();
  const characters = new Set();
  for (const member of resolved.roster) {
    if (!member || !ID.test(member.accountId ?? '') || !ID.test(member.characterId ?? '')
      || !ID.test(member.sessionId ?? '') || member.readiness !== 'READY') {
      throw new BoundaryError(502, 'INVALID_PARTY_AUTHORITY_RESPONSE', 'The party authority returned an invalid roster.');
    }
    if (accounts.has(member.accountId) || characters.has(member.characterId)) {
      throw new BoundaryError(502, 'INVALID_PARTY_AUTHORITY_RESPONSE', 'The party authority returned duplicate roster identities.');
    }
    accounts.add(member.accountId);
    characters.add(member.characterId);
  }
  if (!accounts.has(principal.accountId)
    || !resolved.roster.some((member) => member.accountId === principal.accountId
      && member.characterId === principal.characterId && member.sessionId === principal.sessionId)) {
    throw new BoundaryError(403, 'FORBIDDEN', 'The authenticated player is not a current ready party member.');
  }
  return resolved;
}

function requireServer(principal) {
  const serverId = principal.serverId ?? principal.id;
  const leaseVersion = principal.leaseVersion ?? principal.serverLeaseVersion;
  if (principal.kind !== 'dedicated_server'
    || !ID.test(serverId ?? '')
    || !Number.isSafeInteger(leaseVersion)
    || leaseVersion < 1) {
    throw new BoundaryError(403, 'FORBIDDEN', 'A dedicated server principal is required.');
  }
  return { serverId, leaseVersion };
}

export function createMatchmakingHttpServer({
  matchmaking,
  authenticator,
  partyAuthority = null,
  transport = 'http',
  tls = null,
}) {
  if (!matchmaking?.queue || !matchmaking?.allocations) throw new TypeError('a matchmaking facade is required');
  if (typeof authenticator?.authenticate !== 'function') throw new TypeError('an authenticator is required');
  if (!['http', 'https'].includes(transport)) throw new TypeError('transport must be http or https');
  if (transport === 'https' && (!tls || !Buffer.isBuffer(tls.key) || !Buffer.isBuffer(tls.cert))) {
    throw new TypeError('HTTPS transport requires TLS key and certificate material');
  }

  const handler = async (request, response) => {
    try {
      const url = new URL(request.url, 'http://matchmaking.local');
      const partyTicketMatch = /^\/v1\/matchmaking\/parties\/([A-Za-z0-9_.:-]{1,128})\/tickets$/.exec(url.pathname);
      if (request.method === 'POST' && partyTicketMatch) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'raidConfigVersion', 'idempotencyKey'])
          || !Number.isSafeInteger(body.schemaVersion)
          || typeof body.raidConfigVersion !== 'string'
          || typeof body.idempotencyKey !== 'string'
          || !ID.test(body.raidConfigVersion)
          || !ID.test(body.idempotencyKey)) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid party queue request is required.');
        }
        const party = resolveParty(partyAuthority, { partyId: partyTicketMatch[1], principal });
        if (principal.partyId !== party.partyId) {
          throw new BoundaryError(403, 'FORBIDDEN', 'The authenticated party context does not match the requested party.');
        }
        const ticket = matchmaking.queue.createTicket({
          schemaVersion: body.schemaVersion,
          requesterAccountId: principal.accountId,
          requesterCharacterId: principal.characterId,
          partyId: party.partyId,
          partyLeaderAccountId: party.leaderAccountId,
          raidConfigVersion: body.raidConfigVersion,
          idempotencyKey: body.idempotencyKey,
          roster: party.roster,
        });
        send(response, 200, { ok: true, ticket });
        return;
      }

      const partyCreateMatch = /^\/v1\/matchmaking\/parties$/.exec(url.pathname);
      if (request.method === 'POST' && partyCreateMatch) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        if (!partyAuthority || typeof partyAuthority.createParty !== 'function') {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'No trusted party authority is configured.');
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'idempotencyKey']) || body.schemaVersion !== 1
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid party creation request is required.');
        }
        let result;
        try {
          result = partyAuthority.createParty({ principal, idempotencyKey: body.idempotencyKey });
        } catch {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'The party authority could not be determined.');
        }
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, party: result });
        return;
      }

      const partyInvitationCreate = /^\/v1\/matchmaking\/parties\/([A-Za-z0-9_.:-]{1,128})\/invitations$/.exec(url.pathname);
      if (request.method === 'POST' && partyInvitationCreate) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        if (!partyAuthority || typeof partyAuthority.inviteMember !== 'function') {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'No trusted party authority is configured.');
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'targetSessionId', 'idempotencyKey'])
          || body.schemaVersion !== 1 || !ID.test(body.targetSessionId ?? '')
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid invitation request is required.');
        }
        let result;
        try {
          result = partyAuthority.inviteMember({
            partyId: partyInvitationCreate[1],
            principal,
            targetSessionId: body.targetSessionId,
            idempotencyKey: body.idempotencyKey,
          });
        } catch {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'The party authority could not be determined.');
        }
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, invitation: result });
        return;
      }

      const partyInvitationRespond = /^\/v1\/matchmaking\/invitations\/([A-Za-z0-9_.:-]{1,128})\/(accept|decline)$/.exec(url.pathname);
      if (request.method === 'POST' && partyInvitationRespond) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        if (!partyAuthority || typeof partyAuthority.respondToInvitation !== 'function') {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'No trusted party authority is configured.');
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'idempotencyKey']) || body.schemaVersion !== 1
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid invitation response is required.');
        }
        let result;
        try {
          result = partyAuthority.respondToInvitation({
            invitationId: partyInvitationRespond[1],
            principal,
            response: partyInvitationRespond[2] === 'accept' ? 'ACCEPT' : 'DECLINE',
            idempotencyKey: body.idempotencyKey,
          });
        } catch {
          throw new BoundaryError(503, 'PARTY_AUTHORITY_UNAVAILABLE', 'The party authority could not be determined.');
        }
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, invitation: result });
        return;
      }

      const partyReadinessMatch = /^\/v1\/matchmaking\/parties\/([A-Za-z0-9_.:-]{1,128})\/readiness$/.exec(url.pathname);
      if (request.method === 'POST' && partyReadinessMatch) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'state', 'revision', 'idempotencyKey'])
          || body.schemaVersion !== 1 || !['READY','NOT_READY','INELIGIBLE'].includes(body.state)
          || !Number.isSafeInteger(body.revision) || body.revision < 1
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid readiness update is required.');
        }
        const result = partyAuthority?.updateReadiness?.({
          partyId: partyReadinessMatch[1], principal, state: body.state,
          revision: body.revision, idempotencyKey: body.idempotencyKey,
        });
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, readiness: result });
        return;
      }

      const partyLeaderMatch = /^\/v1\/matchmaking\/parties\/([A-Za-z0-9_.:-]{1,128})\/leader$/.exec(url.pathname);
      if (request.method === 'POST' && partyLeaderMatch) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'targetAccountId', 'targetCharacterId', 'idempotencyKey'])
          || body.schemaVersion !== 1 || !ID.test(body.targetAccountId ?? '')
          || !ID.test(body.targetCharacterId ?? '') || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid leader transfer is required.');
        }
        const result = partyAuthority?.changeLeader?.({
          partyId: partyLeaderMatch[1], principal,
          targetAccountId: body.targetAccountId,
          targetCharacterId: body.targetCharacterId,
          idempotencyKey: body.idempotencyKey,
        });
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, leader: result });
        return;
      }

      const partyLeaveMatch = /^\/v1\/matchmaking\/parties\/([A-Za-z0-9_.:-]{1,128})\/leave$/.exec(url.pathname);
      if (request.method === 'POST' && partyLeaveMatch) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'idempotencyKey']) || body.schemaVersion !== 1
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid party leave request is required.');
        }
        const result = partyAuthority?.leaveParty?.({
          partyId: partyLeaveMatch[1], principal, idempotencyKey: body.idempotencyKey,
        });
        if (!result?.ok) throw new BoundaryError(statusFor(result?.code), result?.code ?? 'PARTY_UNAVAILABLE',
          result?.message ?? 'The party authority rejected the request.');
        send(response, 200, { ok: true, leave: result });
        return;
      }

      if (request.method === 'POST' && url.pathname === '/v1/matchmaking/tickets') {
        const { principal } = authenticate(request, authenticator);
        requireSolo(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'raidConfigVersion', 'idempotencyKey'])
          || !Number.isSafeInteger(body.schemaVersion)
          || typeof body.raidConfigVersion !== 'string'
          || typeof body.idempotencyKey !== 'string'
          || !ID.test(body.raidConfigVersion)
          || !ID.test(body.idempotencyKey)) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid solo queue request is required.');
        }
        const ticket = matchmaking.queue.createTicket({
          schemaVersion: body.schemaVersion,
          requesterAccountId: principal.accountId,
          requesterCharacterId: principal.characterId,
          partyId: null,
          partyLeaderAccountId: null,
          raidConfigVersion: body.raidConfigVersion,
          idempotencyKey: body.idempotencyKey,
          roster: [{
            accountId: principal.accountId,
            characterId: principal.characterId,
            sessionId: principal.sessionId,
            readiness: 'READY',
          }],
        });
        send(response, 200, { ok: true, ticket });
        return;
      }

      const ticketAction = /^\/v1\/matchmaking\/tickets\/([A-Za-z0-9_.:-]{1,128})\/(cancel|withdraw)$/.exec(url.pathname);
      if (request.method === 'POST' && ticketAction) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'idempotencyKey'])
          || body.schemaVersion !== 1 || typeof body.idempotencyKey !== 'string'
          || !ID.test(body.idempotencyKey)) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid ticket action request is required.');
        }
        const ticket = ticketAction[2] === 'cancel'
          ? matchmaking.queue.cancelTicket({
            queueTicketId: ticketAction[1],
            requesterAccountId: principal.accountId,
            idempotencyKey: body.idempotencyKey,
          })
          : matchmaking.queue.withdrawReadiness({
            schemaVersion: body.schemaVersion,
            queueTicketId: ticketAction[1],
            accountId: principal.accountId,
            sessionId: principal.sessionId,
            idempotencyKey: body.idempotencyKey,
          });
        send(response, 200, { ok: true, ticket });
        return;
      }

      const ticketGet = /^\/v1\/matchmaking\/tickets\/([A-Za-z0-9_.:-]{1,128})$/.exec(url.pathname);
      if (request.method === 'GET' && ticketGet) {
        const { principal } = authenticate(request, authenticator);
        requirePlayer(principal);
        const ticket = matchmaking.queue.getTicket(ticketGet[1]);
        if (!ticket.participantRoster.some((member) => member.accountId === principal.accountId
          && member.characterId === principal.characterId)) {
          throw new BoundaryError(403, 'FORBIDDEN', 'This ticket is not assigned to the principal.');
        }
        send(response, 200, { ok: true, ticket });
        return;
      }

      const allocationAccept = /^\/v1\/matchmaking\/allocations\/([A-Za-z0-9_.:-]{1,128})\/accept$/.exec(url.pathname);
      if (request.method === 'POST' && allocationAccept) {
        const { credential, principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion']) || body.schemaVersion !== 1) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid allocation acceptance request is required.');
        }
        const allocation = matchmaking.allocations.acceptAllocation({
          allocationId: allocationAccept[1],
          serverId: server.serverId,
          leaseVersion: server.leaseVersion,
          credential,
        });
        send(response, 200, { ok: true, allocation });
        return;
      }

      const grantMatch = /^\/v1\/matchmaking\/allocations\/([A-Za-z0-9_.:-]{1,128})\/grants$/.exec(url.pathname);
      if (request.method === 'POST' && grantMatch) {
        const { principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['accountId', 'sessionId']) || !ID.test(body.accountId ?? '') || !ID.test(body.sessionId ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid grant request is required.');
        }
        const allocation = matchmaking.allocations.getAllocation(grantMatch[1]);
        if (allocation.serverAssignment.serverId !== server.serverId
          || allocation.serverAssignment.leaseVersion !== server.leaseVersion) {
          throw new BoundaryError(409, 'SERVER_MISMATCH', 'The principal is not the current allocation lease.');
        }
        const grant = matchmaking.allocations.issueAdmissionGrant({
          allocationId: grantMatch[1],
          accountId: body.accountId,
          sessionId: body.sessionId,
        });
        send(response, 200, { ok: true, grant });
        return;
      }

      const validateMatch = /^\/v1\/matchmaking\/allocations\/([A-Za-z0-9_.:-]{1,128})\/admissions\/validate$/.exec(url.pathname);
      if (request.method === 'POST' && validateMatch) {
        const { credential, principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['token', 'sessionId']) || typeof body.token !== 'string' || !ID.test(body.sessionId ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid admission validation request is required.');
        }
        const result = matchmaking.allocations.validateAdmission({
          token: body.token,
          serverId: server.serverId,
          leaseVersion: server.leaseVersion,
          credential,
          allocationId: validateMatch[1],
          sessionId: body.sessionId,
        });
        send(response, 200, { ok: true, ...result });
        return;
      }

      const confirmMatch = /^\/v1\/matchmaking\/allocations\/([A-Za-z0-9_.:-]{1,128})\/admissions\/confirm$/.exec(url.pathname);
      if (request.method === 'POST' && confirmMatch) {
        const { credential, principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const body = await readJson(request);
        if (!exactKeys(body, ['accountId', 'result', 'reason', 'idempotencyKey'])
          || !ID.test(body.accountId ?? '') || !['ACCEPTED', 'REJECTED'].includes(body.result)
          || typeof body.reason !== 'string' || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid admission confirmation request is required.');
        }
        const allocation = matchmaking.allocations.confirmAdmission({
          allocationId: confirmMatch[1],
          accountId: body.accountId,
          serverId: server.serverId,
          leaseVersion: server.leaseVersion,
          credential,
          result: body.result,
          reason: body.reason,
          idempotencyKey: body.idempotencyKey,
        });
        send(response, 200, { ok: true, allocation });
        return;
      }

      const heartbeatMatch = /^\/v1\/matchmaking\/servers\/([A-Za-z0-9_.:-]{1,128})\/leases\/([1-9][0-9]*)\/heartbeat$/.exec(url.pathname);
      if (request.method === 'POST' && heartbeatMatch) {
        const { credential, principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const leaseVersion = Number(heartbeatMatch[2]);
        if (!Number.isSafeInteger(leaseVersion) || server.serverId !== heartbeatMatch[1]
          || server.leaseVersion !== leaseVersion) {
          throw new BoundaryError(403, 'FORBIDDEN', 'The authenticated server and lease do not match the route.');
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['schemaVersion', 'sequence', 'processState', 'healthState', 'allocationId'])
          || body.schemaVersion !== 1
          || !Number.isInteger(body.sequence) || body.sequence < 1
          || !['STARTING', 'REGISTERING', 'READY', 'ALLOCATED', 'DRAINING', 'STOPPED', 'UNHEALTHY'].includes(body.processState)
          || !['HEALTHY', 'DEGRADED', 'UNHEALTHY'].includes(body.healthState)
          || (body.allocationId !== null && (typeof body.allocationId !== 'string' || !ID.test(body.allocationId)))) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid server heartbeat request is required.');
        }
        const heartbeatServer = matchmaking.servers.heartbeat({
          schemaVersion: body.schemaVersion,
          serverId: server.serverId,
          credential,
          leaseVersion,
          sequence: body.sequence,
          processState: body.processState,
          healthState: body.healthState,
          allocationId: body.allocationId,
        });
        send(response, 200, { ok: true, server: heartbeatServer });
        return;
      }

      const disconnectMatch = /^\/v1\/matchmaking\/servers\/([A-Za-z0-9_.:-]{1,128})\/leases\/([1-9][0-9]*)\/disconnect$/.exec(url.pathname);
      if (request.method === 'POST' && disconnectMatch) {
        const { credential, principal } = authenticate(request, authenticator);
        const server = requireServer(principal);
        const leaseVersion = Number(disconnectMatch[2]);
        if (!Number.isSafeInteger(leaseVersion) || server.serverId !== disconnectMatch[1]
          || server.leaseVersion !== leaseVersion) {
          throw new BoundaryError(403, 'FORBIDDEN', 'The authenticated server and lease do not match the route.');
        }
        const body = await readJson(request);
        if (!exactKeys(body, ['allocationId', 'reason', 'idempotencyKey'])
          || !ID.test(body.allocationId ?? '')
          || typeof body.reason !== 'string' || body.reason.length === 0 || body.reason.length > 128
          || !ID.test(body.idempotencyKey ?? '')) {
          throw new BoundaryError(400, 'INVALID_REQUEST', 'A valid authenticated disconnect request is required.');
        }
        const allocation = matchmaking.allocations.releaseAllocationForServer({
          allocationId: body.allocationId,
          serverId: server.serverId,
          leaseVersion,
          credential,
          reason: body.reason,
          idempotencyKey: body.idempotencyKey,
        });
        send(response, 200, { ok: true, allocation });
        return;
      }

      throw new BoundaryError(404, 'NOT_FOUND', 'Unknown matchmaking route.');
    } catch (error) {
      if (error?.code && typeof error.status === 'number') {
        send(response, error.status, { ok: false, code: error.code, message: error.message });
      } else if (error?.code) {
        send(response, statusFor(error.code), { ok: false, code: error.code, message: error.message });
      } else {
        send(response, 500, { ok: false, code: 'INTERNAL_ERROR', message: 'The matchmaking operation could not be completed.' });
      }
    }
  };

  return transport === 'https'
    ? createHttpsServer(tls, handler)
    : createHttpServer(handler);
}

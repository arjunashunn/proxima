import { createServer as createHttpServer } from 'node:http';
import { createServer as createHttpsServer } from 'node:https';

const MAX_BODY_BYTES = 8192;
const LOOPBACK = new Set(['127.0.0.1', '::1', '::ffff:127.0.0.1']);
const STATUS = {
  INVALID_ARGUMENT: 400,
  UNAUTHENTICATED: 401,
  FORBIDDEN: 403,
  NOT_FOUND_OR_HIDDEN: 404,
  CONFLICT: 409,
  INVALID_STATE: 409,
  OWNER_MUST_TRANSFER_OR_DISBAND: 409,
  SOCIAL_STORE_UNAVAILABLE: 503,
};

const ROUTES = new Map([
  ['POST /v1/friends/requests', ['createFriendRequest', true]],
  ['POST /v1/friends/requests/respond', ['respondToFriendRequest', true]],
  ['POST /v1/friends/requests/withdraw', ['withdrawFriendRequest', true]],
  ['POST /v1/friends/remove', ['removeFriend', true]],
  ['POST /v1/friends/block', ['blockAccount', true]],
  ['POST /v1/friends/unblock', ['unblockAccount', true]],
  ['POST /v1/friends/requests/list', ['listFriendRequests', true]],
  ['GET /v1/friends', ['listFriends', false]],
  ['POST /v1/guilds', ['createGuild', true]],
  ['POST /v1/guilds/invitations', ['inviteGuildMember', true]],
  ['POST /v1/guilds/invitations/respond', ['respondToGuildInvitation', true]],
  ['POST /v1/guilds/invitations/cancel', ['cancelGuildInvitation', true]],
  ['POST /v1/guilds/leave', ['leaveGuild', true]],
  ['POST /v1/guilds/members/remove', ['removeGuildMember', true]],
  ['POST /v1/guilds/members/list', ['listGuildMembers', true]],
  ['POST /v1/guilds/transfers', ['proposeGuildTransfer', true]],
  ['POST /v1/guilds/transfers/respond', ['respondToGuildTransfer', true]],
  ['POST /v1/guilds/transfers/cancel', ['cancelGuildTransfer', true]],
  ['POST /v1/guilds/disband', ['disbandGuild', true]],
  ['GET /v1/guilds', ['listGuilds', false]],
  ['GET /v1/guilds/invitations', ['listGuildInvitations', false]],
  ['GET /v1/guilds/transfers', ['listGuildTransfers', false]],
]);

class RequestError extends Error {
  constructor(status, code) {
    super(code);
    this.status = status;
    this.code = code;
  }
}

function respond(response, status, payload) {
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
    ...(status === 401 ? { 'WWW-Authenticate': 'Bearer' } : {}),
  });
  response.end(JSON.stringify(payload));
}

async function jsonBody(request) {
  if (!/^application\/json(?:\s*;\s*charset=utf-8)?$/i.test(request.headers['content-type'] ?? '')) {
    throw new RequestError(415, 'CONTENT_TYPE_REQUIRED');
  }
  const content = await new Promise((resolve, reject) => {
    let chunks = [];
    let bytes = 0;
    let tooLarge = false;
    request.on('data', (chunk) => {
      if (tooLarge) return;
      bytes += chunk.length;
      if (bytes > MAX_BODY_BYTES) {
        tooLarge = true;
        chunks = [];
        reject(new RequestError(413, 'BODY_TOO_LARGE'));
        return;
      }
      chunks.push(chunk);
    });
    request.once('end', () => {
      if (!tooLarge) resolve(Buffer.concat(chunks));
    });
    request.once('error', reject);
    request.once('aborted', () => reject(new RequestError(400, 'REQUEST_ABORTED')));
  });
  let text;
  try {
    text = new TextDecoder('utf-8', { fatal: true }).decode(content);
    return JSON.parse(text);
  } catch (error) {
    if (!(error instanceof SyntaxError) && !(error instanceof TypeError)) throw error;
    throw new RequestError(400, 'INVALID_JSON');
  }
}

export function createSocialHttpServer({ social, mode, tls, onError }) {
  if (!social || [...ROUTES.values()].some(([method]) => typeof social[method] !== 'function')) {
    throw new TypeError('a complete social service is required');
  }
  if (!['local-development', 'tls'].includes(mode)) throw new TypeError('an explicit transport mode is required');
  if (mode === 'tls' && (!Buffer.isBuffer(tls?.key) || !Buffer.isBuffer(tls?.cert))) {
    throw new TypeError('TLS mode requires key and certificate buffers');
  }
  if (typeof onError !== 'function') throw new TypeError('a private error reporter is required');

  const handler = async (request, response) => {
    try {
      if (mode === 'local-development' && !LOOPBACK.has(request.socket.remoteAddress)) {
        throw new RequestError(403, 'LOOPBACK_REQUIRED');
      }
      const route = ROUTES.get(`${request.method} ${request.url}`);
      if (!route) throw new RequestError(404, 'NOT_FOUND');
      const match = /^Bearer ([^\s]+)$/.exec(request.headers.authorization ?? '');
      if (!match) throw new RequestError(401, 'UNAUTHENTICATED');
      const [method, hasBody] = route;
      if (!hasBody && (request.headers['transfer-encoding']
        || (request.headers['content-length'] && request.headers['content-length'] !== '0'))) {
        throw new RequestError(400, 'UNEXPECTED_BODY');
      }
      const result = await social[method](match[1], ...(hasBody ? [await jsonBody(request)] : []));
      if (!result || typeof result.ok !== 'boolean'
        || (!result.ok && typeof result.error?.code !== 'string')) {
        throw new TypeError('social service returned an invalid response');
      }
      if (!result.ok && result.error.code === 'BLOCKED') {
        respond(response, 404, { ok: false, error: { code: 'NOT_FOUND_OR_HIDDEN' } });
        return;
      }
      if (!result.ok && !Object.hasOwn(STATUS, result.error.code)) {
        throw new Error(`unexpected social error code: ${result.error.code}`);
      }
      respond(response, result.ok ? 200 : STATUS[result.error.code], result);
    } catch (error) {
      if (error instanceof RequestError) {
        request.resume();
        if (!response.destroyed) {
          response.shouldKeepAlive = false;
          response.setHeader('Connection', 'close');
          respond(response, error.status, { ok: false, error: { code: error.code } });
        }
        return;
      }
      onError(error);
      if (!response.headersSent && !response.destroyed) {
        respond(response, 500, { ok: false, error: { code: 'INTERNAL_ERROR' } });
      } else {
        response.destroy();
      }
    }
  };
  return mode === 'tls' ? createHttpsServer(tls, handler) : createHttpServer(handler);
}

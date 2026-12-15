import { createServer as createHttpServer } from 'node:http';
import { createServer as createHttpsServer } from 'node:https';

const LOOPBACK = new Set(['127.0.0.1', '::1', '::ffff:127.0.0.1']);
const unavailable = { ok: false, error: { code: 'NOT_FOUND_OR_HIDDEN' } };
const invalid = { ok: false, error: { code: 'INVALID_ARGUMENT' } };

function respond(response, status, body) {
  response.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    'X-Content-Type-Options': 'nosniff',
    ...(status === 401 ? { 'WWW-Authenticate': 'Bearer' } : {})
  });
  response.end(JSON.stringify(body));
}

function readBody(request) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let length = 0;
    let done = false;
    request.on('data', (chunk) => {
      if (done) return;
      length += chunk.length;
      if (length > 4096) {
        done = true;
        reject(new Error('body too large'));
      } else chunks.push(chunk);
    });
    request.on('end', () => {
      if (done) return;
      try {
        resolve(JSON.parse(new TextDecoder('utf-8', { fatal: true }).decode(Buffer.concat(chunks))));
      } catch {
        reject(new Error('invalid JSON'));
      }
    });
    request.on('error', reject);
    request.on('aborted', reject);
  });
}

/**
 * Control-plane status check only. No media grant, provider, or listener is created.
 * The caller owns rate limiting, deployment, TLS configuration and all authority ports.
 */
export function createVoiceHttpServer({ authorization, mode, tls } = {}) {
  if (typeof authorization?.check !== 'function') throw new TypeError('Voice authorization is required');
  if (mode !== 'local-development' && mode !== 'tls') throw new TypeError('Explicit transport mode is required');
  if (mode === 'tls' && (!Buffer.isBuffer(tls?.key) || !Buffer.isBuffer(tls?.cert))) {
    throw new TypeError('TLS mode requires certificate and key buffers');
  }
  const handler = async (request, response) => {
    try {
      if (mode === 'local-development' && !LOOPBACK.has(request.socket.remoteAddress)) {
        request.resume();
        respond(response, 403, unavailable);
        return;
      }
      if (request.method !== 'POST' || request.url !== '/v1/voice/raid/check') {
        request.resume();
        respond(response, 404, unavailable);
        return;
      }
      const match = /^Bearer ([!-~]{1,512})$/.exec(request.headers.authorization ?? '');
      if (!match) {
        request.resume();
        respond(response, 401, { ok: false, error: { code: 'UNAUTHENTICATED' } });
        return;
      }
      if (!/^application\/json(?:\s*;\s*charset=utf-8)?$/i.test(request.headers['content-type'] ?? '')) {
        request.resume();
        respond(response, 415, invalid);
        return;
      }
      const body = await readBody(request);
      if (!body || typeof body !== 'object' || Array.isArray(body) ||
          Object.keys(body).length !== 2 || typeof body.allocationId !== 'string' ||
          !Object.hasOwn(body, 'allocationId') || body.channelConsent !== true) {
        respond(response, 400, invalid);
        return;
      }
      let result;
      try {
        result = authorization.check({ credential: match[1], allocationId: body.allocationId });
      } catch {
        respond(response, 503, unavailable);
        return;
      }
      if (result?.ok !== true || result.transport !== 'UNAVAILABLE') {
        respond(response, 404, unavailable);
        return;
      }
      respond(response, 200, { ok: true, transport: 'UNAVAILABLE' });
    } catch {
      request.resume();
      if (!response.headersSent && !response.destroyed) {
        response.shouldKeepAlive = false;
        response.setHeader('Connection', 'close');
        respond(response, 400, invalid);
      } else response.destroy();
    }
  };
  const server = mode === 'tls'
    ? createHttpsServer({ key: tls.key, cert: tls.cert, minVersion: 'TLSv1.2' }, handler)
    : createHttpServer(handler);
  server.requestTimeout = 10000;
  server.headersTimeout = 10000;
  return server;
}

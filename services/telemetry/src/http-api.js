import { timingSafeEqual } from 'node:crypto';
import { createServer } from 'node:http';

const LOOPBACK_HOSTS = new Set(['127.0.0.1', '::1', 'localhost']);

function safeEqual(left, right) {
  if (typeof left !== 'string' || typeof right !== 'string') return false;
  const a = Buffer.from(left, 'utf8');
  const b = Buffer.from(right, 'utf8');
  return a.length === b.length && timingSafeEqual(a, b);
}

function sendJson(response, status, body) {
  response.writeHead(status, {
    'content-type': 'application/json; charset=utf-8',
    'cache-control': 'no-store',
    'x-content-type-options': 'nosniff'
  });
  response.end(JSON.stringify(body));
}

export function createTelemetryHttpServer({ outbox, bearerToken, host = '127.0.0.1', maxRequestBytes } = {}) {
  if (typeof outbox?.enqueueBatch !== 'function' || outbox.enabled !== true) {
    throw new TypeError('an explicitly enabled, consented durable outbox is required');
  }
  if (typeof bearerToken !== 'string' || Buffer.byteLength(bearerToken) < 32) {
    throw new TypeError('bearerToken must be at least 32 bytes');
  }
  if (!LOOPBACK_HOSTS.has(host)) throw new TypeError('telemetry receiver must bind to loopback only');
  if (!Number.isSafeInteger(maxRequestBytes) || maxRequestBytes <= 0) {
    throw new TypeError('maxRequestBytes must be explicitly configured as a positive safe integer');
  }

  return createServer(async (request, response) => {
    if (request.method !== 'POST' || request.url !== '/v1/events') {
      sendJson(response, 404, { error: 'not_found' });
      return;
    }

    const authorization = request.headers.authorization;
    const supplied = typeof authorization === 'string' && authorization.startsWith('Bearer ')
      ? authorization.slice(7)
      : '';
    if (!safeEqual(supplied, bearerToken)) {
      sendJson(response, 401, { error: 'unauthorized' });
      return;
    }
    if (request.headers['content-type']?.split(';', 1)[0].trim().toLowerCase() !== 'application/json') {
      sendJson(response, 415, { error: 'unsupported_media_type' });
      return;
    }
    const contentLength = request.headers['content-length'];
    if (contentLength !== undefined && (!/^\d+$/.test(contentLength) || Number(contentLength) > maxRequestBytes)) {
      sendJson(response, 413, { error: 'request_too_large' });
      request.resume();
      return;
    }

    const chunks = [];
    let bytes = 0;
    try {
      for await (const chunk of request) {
        bytes += chunk.length;
        if (bytes > maxRequestBytes) {
          sendJson(response, 413, { error: 'request_too_large' });
          request.destroy();
          return;
        }
        chunks.push(chunk);
      }
      const batch = JSON.parse(Buffer.concat(chunks).toString('utf8'));
      const receipt = outbox.enqueueBatch(batch);
      sendJson(response, 202, receipt);
    } catch (error) {
      if (response.headersSent || response.destroyed) return;
      if (error instanceof SyntaxError) {
        sendJson(response, 400, { error: 'invalid_json' });
        return;
      }
      const status = error?.code === 'store_capacity' ? 503 : 400;
      sendJson(response, status, { error: error?.code ?? 'invalid_event' });
    }
  });
}

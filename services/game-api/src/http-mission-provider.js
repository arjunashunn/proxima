function isLoopback(hostname) {
  return ['localhost', '127.0.0.1', '[::1]'].includes(hostname);
}

export function createHttpMissionProvider({
  baseUrl,
  token,
  timeoutMs,
  allowInsecureLoopback = false,
  fetchImpl = globalThis.fetch,
}) {
  if (typeof baseUrl !== 'string' || !baseUrl.trim()) throw new TypeError('mission provider baseUrl is required');
  if (typeof token !== 'string' || token.length < 32) throw new TypeError('mission provider bearer token is required');
  if (!Number.isSafeInteger(timeoutMs) || timeoutMs < 1 || timeoutMs > 120000) {
    throw new TypeError('mission provider timeoutMs must be explicitly configured');
  }
  if (typeof fetchImpl !== 'function') throw new TypeError('fetchImpl is required');

  const parsed = new URL(baseUrl);
  if (parsed.username || parsed.password || parsed.search || parsed.hash) {
    throw new TypeError('mission provider URL must not contain credentials, query, or fragment');
  }
  if (parsed.protocol !== 'https:' && !(allowInsecureLoopback && parsed.protocol === 'http:' && isLoopback(parsed.hostname))) {
    throw new TypeError('mission provider must use HTTPS except for explicitly allowed loopback development');
  }
  const endpoint = new URL('/v1/provider-views', parsed);

  return Object.freeze({
    async getProviderViews({ accountId }) {
      if (typeof accountId !== 'string' || !accountId.trim()) throw new TypeError('accountId is required');
      const requestUrl = new URL(endpoint);
      requestUrl.searchParams.set('account_id', accountId);
      let response;
      try {
        response = await fetchImpl(requestUrl, {
          method: 'GET',
          headers: {
            Accept: 'application/json',
            Authorization: `Bearer ${token}`,
          },
          signal: AbortSignal.timeout(timeoutMs),
        });
      } catch {
        const error = new Error('mission provider request failed');
        error.code = 'MISSION_PROVIDER_UNAVAILABLE';
        throw error;
      }
      if (!response.ok) {
        const error = new Error('mission provider returned a non-success status');
        error.code = response.status >= 500 ? 'MISSION_PROVIDER_UNAVAILABLE' : 'MISSION_PROVIDER_REJECTED';
        throw error;
      }
      try {
        return await response.json();
      } catch {
        const error = new Error('mission provider returned invalid JSON');
        error.code = 'INVALID_PROVIDER_RESPONSE';
        throw error;
      }
    },
  });
}

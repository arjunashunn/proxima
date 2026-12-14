import test from 'node:test';
import assert from 'node:assert/strict';
import { createHttpMissionProvider } from '../src/http-mission-provider.js';

const TOKEN = 'provider-service-token-that-is-random-and-long-enough';

test('configured mission HTTP provider requests only the authenticated account and returns provider views', async () => {
  let observed;
  const provider = createHttpMissionProvider({
    baseUrl: 'https://missions.example.invalid/api',
    token: TOKEN,
    timeoutMs: 2000,
    fetchImpl: async (url, options) => {
      observed = { url: String(url), options };
      return Response.json({
        provider_id: 'configured-provider',
        missions: [{
          mission_id: 'mission-1',
          provider_id: 'configured-provider',
          title: 'Survey sector',
          status: 'available',
          objectives: [],
        }],
      });
    },
  });
  const result = await provider.getProviderViews({ accountId: 'account-7' });
  assert.equal(observed.url, 'https://missions.example.invalid/v1/provider-views?account_id=account-7');
  assert.equal(observed.options.headers.Authorization, `Bearer ${TOKEN}`);
  assert.equal(result.missions[0].mission_id, 'mission-1');
});

test('mission provider requires explicit secure transport, credentials, and timeout', () => {
  assert.throws(() => createHttpMissionProvider({
    baseUrl: 'http://missions.example.invalid',
    token: TOKEN,
    timeoutMs: 2000,
  }), /HTTPS/);
  assert.throws(() => createHttpMissionProvider({
    baseUrl: 'https://missions.example.invalid',
    token: TOKEN,
  }), /timeoutMs/);
});


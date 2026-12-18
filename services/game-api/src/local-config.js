import { readFileSync } from 'node:fs';
import { randomUUID, timingSafeEqual } from 'node:crypto';
import { createLocalMissionProvider, createShipboardMissionCatalog } from './local-missions.js';
import { loadShipboardCatalog } from './shipboard-catalog.js';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const MAP_PACKAGE = /^\/Game\/(?:[A-Za-z0-9_]+\/)*[A-Za-z0-9_]+$/;

function validText(value) {
  return typeof value === 'string' && value.trim().length > 0;
}

export function loadLocalRaidConfigs(filename) {
  if (!validText(filename)) throw new TypeError('PROXIMA_LOCAL_RAID_CONFIG_PATH is required');
  let document;
  try {
    document = JSON.parse(readFileSync(filename, 'utf8'));
  } catch {
    throw new Error('local raid configuration could not be read as JSON');
  }
  if (!document || Object.keys(document).length !== 2
    || Object.keys(document).some((key) => !['schema_version', 'raids'].includes(key))
    || document.schema_version !== 1 || !Array.isArray(document.raids)
    || document.raids.length === 0) {
    throw new TypeError('local raid configuration must contain schema_version 1 and at least one raid');
  }
  const seen = new Set();
  const raids = new Map();
  for (const raid of document.raids) {
    if (!raid || typeof raid !== 'object' || Array.isArray(raid)
      || !ID.test(raid.raid_id ?? '') || !ID.test(raid.map_id ?? '')
      || !MAP_PACKAGE.test(raid.map_package ?? '') || seen.has(raid.raid_id)) {
      throw new TypeError('local raid configuration contains an invalid or duplicate map binding');
    }
    seen.add(raid.raid_id);
    raids.set(raid.raid_id, Object.freeze({
      raid_id: raid.raid_id,
      map_id: raid.map_id,
      map_package: raid.map_package,
      ...(typeof raid.display_name === 'string' && raid.display_name.trim() ? { display_name: raid.display_name.trim() } : {}),
      ...(typeof raid.tier === 'string' && raid.tier.trim() ? { tier: raid.tier.trim() } : {}),
      ...(Number.isSafeInteger(raid.recommended_level) ? { recommended_level: raid.recommended_level } : {}),
      ...(typeof raid.size_km === 'number' && Number.isFinite(raid.size_km) ? { size_km: raid.size_km } : {}),
      ...(Number.isSafeInteger(raid.stories) ? { stories: raid.stories } : {}),
      ...(Number.isSafeInteger(raid.boss_count) ? { boss_count: raid.boss_count } : {}),
    }));
  }
  return raids;
}

export function createLocalRaidAdmissionProvider(raidConfigs, {
  ids = null,
  catalogId = null,
  catalogVersion = null,
} = {}) {
  if (!(raidConfigs instanceof Map) || raidConfigs.size === 0) {
    throw new TypeError('an explicit approved local raid map catalog is required');
  }
  const nextId = ids?.next ?? ((kind) => kind === 'raid_instance'
    ? randomUUID().replaceAll('-', '').toLowerCase()
    : `${kind}_${randomUUID()}`);
  if (typeof nextId !== 'function') throw new TypeError('ids.next is required');
  if ((catalogId === null) !== (catalogVersion === null)
    || (catalogId !== null && (!ID.test(catalogId) || !/^\d+\.\d+\.\d+$/.test(catalogVersion)))) {
    throw new TypeError('catalog identity must include a valid id and version');
  }
  return Object.freeze({
    admit({ raidId, principal, idempotencyKey }) {
      const config = raidConfigs.get(raidId);
      if (!config) return { ok: false, code: 'RAID_NOT_CONFIGURED' };
      if (principal?.kind !== 'local_listen_server' || !ID.test(principal.accountId ?? '')
        || !ID.test(principal.characterId ?? '') || !ID.test(idempotencyKey ?? '')) {
        return { ok: false, code: 'LOCAL_SERVER_IDENTITY_INVALID' };
      }
      return {
        raid_id: config.raid_id,
        raid_instance_id: nextId('raid_instance'),
        participant_id: nextId('participant'),
        idempotency_key: idempotencyKey,
        account_id: principal.accountId,
        character_id: principal.characterId,
        admission_id: nextId('admission'),
        map_id: config.map_id,
        map_package: config.map_package,
        ...(catalogId === null ? {} : { catalog_id: catalogId, catalog_version: catalogVersion }),
      };
    },
  });
}

function requireSecret(env, name) {
  const value = env[name];
  if (typeof value !== 'string' || value.length < 32) {
    throw new TypeError(`${name} must be a high-entropy secret of at least 32 characters`);
  }
  return value;
}

export async function startLocalListenServerFromEnvironment({
  env = process.env,
  missionProvider = null,
  ids = null,
} = {}) {
  if (env.PROXIMA_SERVICE_MODE !== 'local-listen-server') {
    throw new TypeError('PROXIMA_SERVICE_MODE must explicitly equal local-listen-server');
  }
  if (!env.PROXIMA_LOCAL_DATABASE_PATH?.trim()) {
    throw new TypeError('PROXIMA_LOCAL_DATABASE_PATH is required');
  }
  if (!env.PROXIMA_LOCAL_ACCOUNT_ID?.trim() || !ID.test(env.PROXIMA_LOCAL_ACCOUNT_ID)) {
    throw new TypeError('PROXIMA_LOCAL_ACCOUNT_ID is required and must be a valid ID');
  }
  if (!env.PROXIMA_LOCAL_CHARACTER_ID?.trim() || !ID.test(env.PROXIMA_LOCAL_CHARACTER_ID)) {
    throw new TypeError('PROXIMA_LOCAL_CHARACTER_ID is required and must be a valid ID');
  }
  if (env.PROXIMA_LOCAL_HOST !== '127.0.0.1') {
    throw new TypeError('PROXIMA_LOCAL_HOST must be explicitly set to 127.0.0.1');
  }
  const port = Number(env.PROXIMA_LOCAL_PORT);
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    throw new TypeError('PROXIMA_LOCAL_PORT must be explicitly configured');
  }
  const playerToken = requireSecret(env, 'PROXIMA_LOCAL_PLAYER_TOKEN');
  const serverToken = requireSecret(env, 'PROXIMA_LOCAL_SERVER_TOKEN');
  const leaseEpoch = Number(env.PROXIMA_LOCAL_LEASE_EPOCH);
  if (!Number.isSafeInteger(leaseEpoch) || leaseEpoch < 1
    || String(leaseEpoch) !== env.PROXIMA_LOCAL_LEASE_EPOCH) {
    throw new TypeError('PROXIMA_LOCAL_LEASE_EPOCH must identify a launcher-issued local lease');
  }
  const left = Buffer.from(playerToken);
  const right = Buffer.from(serverToken);
  if (left.length === right.length && timingSafeEqual(left, right)) {
    throw new TypeError('player and server tokens must be distinct');
  }

  const [
    { createLocalBearerAuthenticator, createGameApiServer, listenLocalGameApi },
    { createLocalPlayerStore },
    { createHttpMissionProvider },
  ] = await Promise.all([
    import('./http-api.js'), import('./local-player-store.js'), import('./http-mission-provider.js'),
  ]);
  const gameplayCatalog = loadShipboardCatalog(
    env.PROXIMA_GAMEPLAY_CATALOG_PATH || undefined,
    {
      raidsConfigPath: env.PROXIMA_LOCAL_RAID_CONFIG_PATH || undefined,
    },
  );
  const store = createLocalPlayerStore(env.PROXIMA_LOCAL_DATABASE_PATH, {
    catalog: gameplayCatalog, session: { epoch: leaseEpoch, credential: serverToken },
    securityPolicyPath: env.PROXIMA_SECURITY_PROBATION_POLICY_PATH || undefined,
  });
  if (Boolean(env.PROXIMA_MISSION_PROVIDER_URL) !== Boolean(env.PROXIMA_MISSION_PROVIDER_TOKEN)) {
    store.close();
    throw new TypeError('PROXIMA_MISSION_PROVIDER_URL and PROXIMA_MISSION_PROVIDER_TOKEN must be configured together');
  }
  let server;
  let localMissions = null;
  try {
    const recoveredCustody = store.recoverOrphanedLocalRaidCustody(env.PROXIMA_LOCAL_ACCOUNT_ID);
    if (recoveredCustody.recovered) {
      console.info(
        `[${new Date().toISOString()}] Recovered orphaned unactivated raid custody: raids=${recoveredCustody.recovered_raid_instance_ids.join(',')} items=${recoveredCustody.recovered_item_ids.length}`,
      );
    }
    const starterGrant = store.ensureStarterGrant(env.PROXIMA_LOCAL_ACCOUNT_ID);
    if (starterGrant.ok !== true) {
      throw new Error(`local starter grant could not be committed: ${starterGrant.code}`);
    }
    const admissionProvider = createLocalRaidAdmissionProvider(gameplayCatalog.raidConfigs, {
      ids,
      catalogId: gameplayCatalog.catalogId,
      catalogVersion: gameplayCatalog.catalogVersion,
    });
    const authenticator = createLocalBearerAuthenticator({
      playerToken,
      serverToken,
      accountId: env.PROXIMA_LOCAL_ACCOUNT_ID,
      characterId: env.PROXIMA_LOCAL_CHARACTER_ID,
    });
    const configuredMissionProvider = env.PROXIMA_MISSION_PROVIDER_URL
      ? createHttpMissionProvider({
        baseUrl: env.PROXIMA_MISSION_PROVIDER_URL,
        token: env.PROXIMA_MISSION_PROVIDER_TOKEN,
        timeoutMs: Number(env.PROXIMA_MISSION_PROVIDER_TIMEOUT_MS),
        allowInsecureLoopback: true,
      })
      : null;
    localMissions = !missionProvider && !configuredMissionProvider
      ? createLocalMissionProvider({
        playerStore: store,
        progressionDatabasePath: `${env.PROXIMA_LOCAL_DATABASE_PATH}.missions.sqlite`,
        localAuthenticator: authenticator,
        playerToken,
        serverToken,
        catalog: createShipboardMissionCatalog(gameplayCatalog),
      })
      : null;
    const onHttpError = env.PROXIMA_LOG_HTTP_ERRORS === '1'
      ? ({ status, method, path, code, message, correlationId }) => {
        console.info(
          `[${new Date().toISOString()}] HTTP ${status} ${method} ${path} code=${code} correlation_id=${correlationId}${message ? ` message=${JSON.stringify(message)}` : ''}`,
        );
      }
      : null;
    server = createGameApiServer({
      mode: 'local-listen-server',
      authenticator,
      store,
      gameplayCatalog,
      missionProvider: missionProvider ?? configuredMissionProvider ?? localMissions,
      admissionProvider,
      onHttpError,
    });
    const address = await listenLocalGameApi(server, {
      host: env.PROXIMA_LOCAL_HOST,
      port,
    });
    return {
      server,
      store,
      address,
      close() {
        return new Promise((resolve, reject) => {
          server.closeAllConnections?.();
          server.close((error) => {
            localMissions?.close();
            store.close();
            if (error) reject(error);
            else resolve();
          });
        });
      },
    };
  } catch (error) {
    if (server?.listening) await new Promise((resolve) => server.close(resolve));
    localMissions?.close();
    store.close();
    throw error;
  }
}

import { startLocalListenServerFromEnvironment } from './local-config.js';

const service = await startLocalListenServerFromEnvironment();
const { address } = service;
const baseUrl = `http://${address.address}:${address.port}`;
console.info(
  `[${new Date().toISOString()}] Proxima local service listening on ${baseUrl} (port=${address.port}, epoch=${process.env.PROXIMA_LOCAL_LEASE_EPOCH ?? 'none'}, db=${process.env.PROXIMA_LOCAL_DATABASE_PATH ?? 'unknown'})`,
);

let closing = false;
const close = async () => {
  if (closing) return;
  closing = true;
  await service.close();
  process.exitCode = 0;
};

process.once('SIGINT', close);
process.once('SIGTERM', close);

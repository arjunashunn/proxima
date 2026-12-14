import { startLocalListenServerFromEnvironment } from './local-config.js';

const service = await startLocalListenServerFromEnvironment();
const { address } = service;
console.info(`Proxima local service listening on ${address.address}:${address.port}`);

let closing = false;
const close = async () => {
  if (closing) return;
  closing = true;
  await service.close();
  process.exitCode = 0;
};

process.once('SIGINT', close);
process.once('SIGTERM', close);

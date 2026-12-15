import { parentPort, workerData } from 'node:worker_threads';
import { LocalDevelopmentSqliteSessions } from '../src/local-development/sqliteSessions.js';

let store;
try {
  store = new LocalDevelopmentSqliteSessions({
    filename: workerData.filename, clock: { now: () => 1000 }, busyTimeoutMs: 5000
  });
  parentPort.postMessage({ ready: true });
  const gate = new Int32Array(workerData.gate);
  Atomics.wait(gate, 0, 0, 10000);
  if (Atomics.load(gate, 0) !== 1) throw Error('Race gate timeout');
  const result = workerData.action === 'login'
    ? store.createLocalSession(workerData.credentials, { ttlMs: 1000 })
    : store.disableLocalAccount(workerData.credentials.username);
  parentPort.postMessage({ result });
} catch (error) {
  parentPort.postMessage({ error: error.message });
} finally {
  store?.close();
}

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
  let result;
  if (workerData.action === 'consume') result = store.consumeGrant({ claims: workerData.claims, now: 1000 });
  else if (workerData.action === 'register') result = store.registerGrant(workerData.claims);
  else if (workerData.action === 'revoke') result = store.revokeSession(workerData.claims.sessionId);
  else if (workerData.action === 'update') result = store.setSession(workerData.session, { expectedVersion: 1 });
  else throw Error('Unknown fixture action');
  store.close();
  store = null;
  parentPort.postMessage({ result });
} catch (error) {
  parentPort.postMessage({ error: error.message });
} finally {
  store?.close();
}

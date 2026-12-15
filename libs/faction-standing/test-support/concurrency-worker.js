import { parentPort, workerData } from 'node:worker_threads';
import { SqliteStandingAuthority } from '../src/local-development/sqlite-authority.js';
import { verified } from './fixtures.js';

const authority = new SqliteStandingAuthority({
  filename: workerData.filename,
  verifyEvidence: eventId => verified(eventId, { rule: { delta: workerData.delta ?? 1 } }),
});
parentPort.postMessage({ type: 'ready' });
Atomics.wait(new Int32Array(workerData.gate), 0, 0);
try {
  const receipt = authority.apply(workerData.eventId);
  parentPort.postMessage({ type: 'result', receipt });
} catch (error) {
  parentPort.postMessage({ type: 'failure', name: error.name });
} finally {
  authority.close();
}

import { parentPort, workerData } from 'node:worker_threads';
import { createProgressionService } from '../index.js';
import { createLocalSqliteStore } from '../local-development/sqliteStore.js';
import { acceptedGoalRequest, authenticator, catalog, makePolicy } from './fixtures.js';

const barrier = new Int32Array(workerData.barrier);
Atomics.add(barrier, 0, 1);
Atomics.notify(barrier, 0);
while (Atomics.load(barrier, 0) < 2) Atomics.wait(barrier, 0, 1, 2000);

const store = createLocalSqliteStore(workerData.filename);
try {
  const service = createProgressionService({
    store,
    authenticator,
    policy: makePolicy(),
    catalog,
  });
  parentPort.postMessage(service.acceptGoal('trusted-fixture', acceptedGoalRequest()));
} finally {
  store.close();
}

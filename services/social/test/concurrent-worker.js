import { parentPort, workerData } from 'node:worker_threads';
import { LocalSocialStore, createSocialService } from '../src/index.js';

if (workerData) {
const store = new LocalSocialStore({ filename: workerData.filename, busyTimeoutMs: 5000 });
const social = createSocialService({
  store,
  identity: {
    authenticate: async () => ({ ok: true, principal: { accountId: workerData.accountId } }),
    validateAccountId: async (accountId) => /^[a-z0-9-]{1,64}$/.test(accountId),
  },
  authorization: { authorize: async () => true },
  clock: { now: () => 1_800_000_100_000 },
});

try {
  let result;
  if (workerData.method) {
    result = await social[workerData.method](workerData.accountId, workerData.input);
  } else if (workerData.action === 'send') {
    result = await social.createFriendRequest(workerData.accountId, {
      recipientAccountId: workerData.recipientAccountId,
      idempotencyKey: workerData.idempotencyKey,
    });
  } else {
    result = await social.respondToFriendRequest(workerData.accountId, {
      requestId: workerData.requestId,
      response: 'ACCEPT',
      idempotencyKey: workerData.idempotencyKey,
    });
  }
  parentPort.postMessage(result);
} finally {
  store.close();
}
}

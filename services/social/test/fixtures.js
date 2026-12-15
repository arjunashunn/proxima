import { mkdir, mkdtemp, rm } from 'node:fs/promises';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Worker } from 'node:worker_threads';
import { LocalSocialStore, createSocialService } from '../src/index.js';

const testDirectory = fileURLToPath(new URL('.', import.meta.url));

export async function makeFixture(t) {
  await mkdir(testDirectory, { recursive: true });
  const directory = await mkdtemp(join(testDirectory, '.social-fixture-'));
  const stores = new Set();
  t.after(async () => {
    for (const store of stores) store.close();
    await rm(directory, { recursive: true, force: true });
  });
  return {
    directory,
    filename: join(directory, 'social.sqlite'),
    service: (filename, { deny = false, offset = 0 } = {}) => {
      let currentTime = 1_800_000_000_000 + offset;
      const store = new LocalSocialStore({ filename, busyTimeoutMs: 5000 });
      stores.add(store);
      const close = store.close.bind(store);
      store.close = () => {
        close();
        stores.delete(store);
      };
      const social = createSocialService({
        store,
        identity: {
          authenticate: async (context) => {
            if (typeof context !== 'string' || context.length === 0) return { ok: false };
            return { ok: true, principal: { accountId: context } };
          },
          validateAccountId: async (accountId) =>
            typeof accountId === 'string' && /^[a-z0-9-]{1,64}$/.test(accountId),
        },
        authorization: {
          authorize: async () => !deny,
        },
        clock: { now: () => currentTime++ },
      });
      return { store, social };
    },
  };
}

export function runWorker(workerData) {
  return new Promise((resolve, reject) => {
    const worker = new Worker(new URL('./concurrent-worker.js', import.meta.url), { workerData });
    let result;
    worker.once('message', (message) => { result = message; });
    worker.once('error', reject);
    worker.once('exit', (code) => {
      if (code !== 0) reject(new Error(`Worker exited with code ${code}`));
      else if (result === undefined) reject(new Error('Worker exited without a result'));
      else resolve(result);
    });
  });
}

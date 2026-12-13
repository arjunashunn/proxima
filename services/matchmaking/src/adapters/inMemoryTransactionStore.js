import { randomUUID } from 'node:crypto';
import { deserialize, serialize } from 'node:v8';

const clone = (value) => deserialize(serialize(value));

function assertSynchronous(value) {
  if (value !== null && (typeof value === 'object' || typeof value === 'function') && typeof value.then === 'function') {
    Promise.resolve(value).catch(() => {});
    throw new TypeError('transaction and publisher callbacks must be synchronous');
  }
}

/**
 * A local in-memory transaction and outbox primitive; it does not provide
 * durable delivery.
 */
export function createInMemoryTransactionStore(initialState) {
  if (initialState === null || typeof initialState !== 'object') throw new TypeError('initial state must be an object');
  let state = clone(initialState);
  let pending = [];
  let nextSequence = 1;
  const instanceId = randomUUID();
  let busy = false;

  function exclusive(fn) {
    if (busy) throw new Error('transaction store is already in use');
    busy = true;
    try {
      return fn();
    } finally {
      busy = false;
    }
  }

  return {
    read: () => clone(state),
    pendingEvents: () => clone(pending),

    transact(callback) {
      if (typeof callback !== 'function') throw new TypeError('transaction callback must be a function');
      return exclusive(() => {
        const draft = clone(state);
        const staged = [];
        let active = true;
        const emit = (event) => {
          if (!active) throw new Error('transaction is no longer active');
          staged.push(clone(event));
        };
        try {
          const result = callback({ state: draft, emit });
          assertSynchronous(result);
          active = false;
          const committedState = clone(draft);
          const committedResult = clone(result);
          let sequence = nextSequence;
          const events = staged.map((event) => {
            if (!Number.isSafeInteger(sequence)) throw new RangeError('event sequence exhausted');
            const eventSequence = sequence++;
            return { eventId: `${instanceId}:${eventSequence}`, sequence: eventSequence, event };
          });
          const committedPending = pending.concat(events);
          state = committedState;
          pending = committedPending;
          nextSequence = sequence;
          return committedResult;
        } finally {
          active = false;
        }
      });
    },

    publish(publisher, { limit = Infinity } = {}) {
      if (typeof publisher !== 'function') throw new TypeError('publisher must be a function');
      if (limit !== Infinity && (!Number.isSafeInteger(limit) || limit < 0)) throw new TypeError('limit must be a non-negative integer');
      return exclusive(() => {
        let count = 0;
        while (pending.length && count < limit) {
          const result = publisher(clone(pending[0]));
          assertSynchronous(result);
          pending.shift();
          count++;
        }
        return count;
      });
    }
  };
}

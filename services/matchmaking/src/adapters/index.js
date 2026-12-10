import { randomUUID, createHmac, timingSafeEqual } from 'node:crypto';

export const systemClock = { now: () => Date.now() };

export class ManualClock {
  #t;
  constructor(start = 0) {
    this.#t = start;
  }
  now() {
    return this.#t;
  }
  advance(ms) {
    this.#t += ms;
  }
}

export const uuidIds = { next: (prefix) => `${prefix}_${randomUUID()}` };

export class SequentialIds {
  #n = 0;
  next(prefix) {
    return `${prefix}_${++this.#n}`;
  }
}

export const noopEvents = { emit() {} };

export class RecordingEvents {
  events = [];
  emit(event) {
    this.events.push(event);
  }
  types() {
    return this.events.map((e) => e.type);
  }
}

// The key is always injected by the caller; this package never holds secrets.
export function createHmacSigner(key) {
  const mac = (data) => createHmac('sha256', key).update(data).digest();
  return {
    sign: (data) => mac(data).toString('base64url'),
    verify(data, signature) {
      const expected = mac(data);
      let given;
      try {
        given = Buffer.from(String(signature), 'base64url');
      } catch {
        return false;
      }
      return given.length === expected.length && timingSafeEqual(given, expected);
    }
  };
}

const ALLOWED_SIGNALS = new Set([
  'invalid_request',
  'schema_rejected',
  'duplicate_event',
  'event_id_conflict',
  'rate_limited',
  'delivery_failed'
]);

export class AntiAbuseSignalAggregator {
  #counts = new Map();
  #total = 0;

  record(signal, count = 1) {
    if (!ALLOWED_SIGNALS.has(signal)) throw new TypeError('signal is not an allowed coarse category');
    if (!Number.isSafeInteger(count) || count <= 0) throw new TypeError('count must be a positive safe integer');
    const next = this.#total + count;
    if (!Number.isSafeInteger(next)) throw new RangeError('aggregate count exceeds the safe integer range');
    this.#total = next;
    this.#counts.set(signal, (this.#counts.get(signal) ?? 0) + count);
    return this.snapshot();
  }

  snapshot() {
    return Object.freeze({ total: this.#total, counts: Object.freeze(Object.fromEntries(this.#counts)) });
  }

  reset() {
    this.#counts.clear();
    this.#total = 0;
  }
}

import { randomUUID } from 'node:crypto';

const REASON_CLASSES = new Set([
  'access_violation',
  'assertion',
  'engine_fatal',
  'out_of_memory',
  'unknown'
]);

function validDateTime(value) {
  const match = /^(\d{4})-(\d{2})-(\d{2})T\d{2}:\d{2}:\d{2}(?:\.\d{1,3})?(?:Z|[+-]\d{2}:\d{2})$/.exec(value);
  if (!match || !Number.isFinite(Date.parse(value))) return false;
  const year = Number(match[1]);
  const month = Number(match[2]);
  const day = Number(match[3]);
  const leapYear = year % 4 === 0 && (year % 100 !== 0 || year % 400 === 0);
  const daysPerMonth = [31, leapYear ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
  return month >= 1 && month <= 12 && day >= 1 && day <= daysPerMonth[month - 1];
}

/**
 * Creates a minimal crash event for a client to submit after restart.
 * The API intentionally accepts no message, stack, dump, identity, or arbitrary context.
 */
export function createCrashReportEvent(options = {}) {
  if (!options || typeof options !== 'object' || Array.isArray(options)
    || Object.keys(options).some((key) => !['reasonClass', 'eventTime', 'eventId'].includes(key))) {
    throw new TypeError('crash report accepts only coarse category, timestamp, and UUID');
  }
  const { reasonClass, eventTime = new Date().toISOString(), eventId = randomUUID() } = options;
  if (!REASON_CLASSES.has(reasonClass)) {
    throw new TypeError('reasonClass must be a registered coarse crash category');
  }
  if (typeof eventTime !== 'string' || !validDateTime(eventTime)) {
    throw new TypeError('eventTime must be a valid ISO date-time');
  }
  if (typeof eventId !== 'string'
    || !/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i.test(eventId)) {
    throw new TypeError('eventId must be a UUID');
  }
  return Object.freeze({
    event_id: eventId,
    event_name: 'crash.report_received',
    envelope_version: 1,
    event_version: 1,
    event_time: eventTime,
    emitted_by: 'unreal_client',
    correlation_ids: [],
    privacy_class: 'diagnostic',
    payload: Object.freeze({
      error_class: 'client_crash',
      reason_class: reasonClass
    })
  });
}

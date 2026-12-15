import { ENVELOPE_FIELDS, EVENT_SCHEMAS } from './registry.js';

const TOKEN = /^[a-zA-Z][a-zA-Z0-9._:-]*$/;
const EVENT_NAME = /^[a-z][a-z0-9]*(?:\.[a-z][a-z0-9_]*)+$/;
const OPAQUE_ID = /^[a-zA-Z0-9][a-zA-Z0-9._:-]*$/;
const EMAIL = /\b[A-Z0-9._%+-]+@[A-Z0-9.-]+\.[A-Z]{2,}\b/i;
const IPV4 = /\b(?:25[0-5]|2[0-4]\d|1?\d?\d)(?:\.(?:25[0-5]|2[0-4]\d|1?\d?\d)){3}\b/;
const BEARER = /\bBearer\s+\S+/i;
const JWT = /\beyJ[A-Za-z0-9_-]*\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\b/;
const SECRET_ASSIGNMENT = /\b(?:api[_-]?key|access[_-]?token|refresh[_-]?token|password|passwd|secret|credential|private[_-]?key)\s*[:=]\s*\S+/i;
const PEM_PRIVATE_KEY = /-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----/i;
const PHONE = /(?:\+\d{1,3}[ .-]?)?(?:\(?\d{3}\)?[ .-]?)\d{3}[ .-]?\d{4}/;
const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[1-8][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i;
const SENSITIVE_KEY = /(?:^|[_-])(?:account|character|user|player|username|display[_-]?name|email|phone|ip|address|location|latitude|longitude|coordinate|device|fingerprint|token|password|passwd|secret|credential|authorization|auth|private[_-]?key|cookie|session[_-]?(?:token|credential)|chat|message|voice|evidence|raw[_-]?(?:body|request|response))(?=$|[_-])/i;

export class TelemetryValidationError extends Error {
  constructor(code, message) {
    super(message);
    this.name = 'TelemetryValidationError';
    this.code = code;
  }
}

function fail(code, message) {
  throw new TelemetryValidationError(code, message);
}

function positiveInteger(value, name) {
  if (!Number.isSafeInteger(value) || value <= 0) {
    throw new TypeError(`${name} must be a positive safe integer`);
  }
}

export function createTelemetryLimits({
  maxEventBytes,
  maxPayloadBytes,
  maxStringLength,
  maxDepth,
  maxProperties,
  maxArrayLength,
  maxBatchEvents,
  maxBatchBytes,
  maxDedupeEntries
} = {}) {
  const limits = {
    maxEventBytes, maxPayloadBytes, maxStringLength, maxDepth,
    maxProperties, maxArrayLength, maxBatchEvents, maxBatchBytes,
    maxDedupeEntries
  };
  for (const [name, value] of Object.entries(limits)) positiveInteger(value, name);
  return Object.freeze(limits);
}

function checkString(value, path, limits, format) {
  if (value.length > limits.maxStringLength) fail('string_too_long', `${path} exceeds the string limit`);
  if (EMAIL.test(value) || IPV4.test(value) || BEARER.test(value) || JWT.test(value) || SECRET_ASSIGNMENT.test(value) || PEM_PRIVATE_KEY.test(value) || (!UUID.test(value) && PHONE.test(value))) {
    fail('sensitive_value', `${path} contains a prohibited personal or secret-like value`);
  }
  if (format === 'date-time') {
    const date = /^(\d{4})-(\d{2})-(\d{2})T\d{2}:\d{2}:\d{2}(?:\.\d{1,3})?(?:Z|[+-]\d{2}:\d{2})$/.exec(value);
    const year = date && Number(date[1]);
    const month = date && Number(date[2]);
    const day = date && Number(date[3]);
    const leap = year % 4 === 0 && (year % 100 !== 0 || year % 400 === 0);
    const daysInMonth = [31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
    if (!date || !Number.isFinite(Date.parse(value)) || month < 1 || month > 12 || day < 1 || day > daysInMonth[month - 1]) {
      fail('invalid_field', `${path} must be an ISO date-time`);
    }
  }
  if (format === 'event-name' && !EVENT_NAME.test(value)) fail('invalid_field', `${path} is not a valid event name`);
  if (format === 'token' && (!TOKEN.test(value) || value.length > 128)) fail('invalid_field', `${path} must be a bounded token`);
  if (format === 'opaque-id' && (!OPAQUE_ID.test(value) || value.length > 128)) fail('invalid_field', `${path} must be a bounded opaque identifier`);
}

function scanValue(value, path, limits, depth = 0, stats = { properties: 0 }, ancestors = new Set()) {
  if (depth > limits.maxDepth) fail('nesting_too_deep', `${path} exceeds the nesting limit`);
  if (value === null || typeof value === 'boolean') return;
  if (typeof value === 'string') {
    checkString(value, path, limits);
    return;
  }
  if (typeof value === 'number') {
    if (!Number.isFinite(value)) fail('invalid_value', `${path} must be finite`);
    return;
  }
  if (Array.isArray(value)) {
    if (Object.getPrototypeOf(value) !== Array.prototype) fail('invalid_value', `${path} must be a plain array`);
    if (value.length > limits.maxArrayLength) fail('array_too_large', `${path} exceeds the array limit`);
    if (ancestors.has(value)) fail('invalid_value', `${path} contains a cycle`);
    ancestors.add(value);
    if (Reflect.ownKeys(value).length !== value.length + 1) fail('invalid_value', `${path} contains extra or missing properties`);
    for (let index = 0; index < value.length; index += 1) {
      stats.properties += 1;
      if (stats.properties > limits.maxProperties) fail('too_many_properties', 'Event exceeds the property limit');
      const descriptor = Object.getOwnPropertyDescriptor(value, index);
      if (!descriptor || !Object.hasOwn(descriptor, 'value') || !descriptor.enumerable) {
        fail('invalid_value', `${path}[${index}] must be an enumerable data property`);
      }
      scanValue(descriptor.value, `${path}[${index}]`, limits, depth + 1, stats, ancestors);
    }
    ancestors.delete(value);
    return;
  }
  if (value && typeof value === 'object') {
    const prototype = Object.getPrototypeOf(value);
    if (prototype !== Object.prototype && prototype !== null) fail('invalid_value', `${path} must be a plain object`);
    if (ancestors.has(value)) fail('invalid_value', `${path} contains a cycle`);
    ancestors.add(value);
    for (const key of Reflect.ownKeys(value)) {
      if (typeof key !== 'string') fail('invalid_value', `${path} contains a symbol key`);
      const descriptor = Object.getOwnPropertyDescriptor(value, key);
      if (!descriptor || !Object.hasOwn(descriptor, 'value') || !descriptor.enumerable) fail('invalid_value', `${path}.${key} must be an enumerable data property`);
      stats.properties += 1;
      if (stats.properties > limits.maxProperties) fail('too_many_properties', 'Event exceeds the property limit');
      if (SENSITIVE_KEY.test(key)) fail('sensitive_field', `${path}.${key} is prohibited`);
      checkString(key, `${path} field name`, limits);
      scanValue(descriptor.value, `${path}.${key}`, limits, depth + 1, stats, ancestors);
    }
    ancestors.delete(value);
    return;
  }
  fail('invalid_value', `${path} must contain only JSON-safe values`);
}

function assertExactFields(object, fields, path) {
  for (const key of Object.keys(object)) {
    if (!Object.hasOwn(fields, key)) fail('unknown_field', `${path}.${key} is not registered`);
  }
  for (const [key, definition] of Object.entries(fields)) {
    if (definition.required && !Object.hasOwn(object, key)) fail('missing_field', `${path}.${key} is required`);
  }
}

function validateTypedField(value, definition, path, limits) {
  if (definition.type === 'string') {
    if (typeof value !== 'string') fail('invalid_field', `${path} must be a string`);
    checkString(value, path, limits, definition.format);
  } else if (definition.type === 'integer') {
    if (!Number.isSafeInteger(value)) fail('invalid_field', `${path} must be a safe integer`);
    if (definition.const !== undefined && value !== definition.const) fail('unsupported_version', `${path} is unsupported`);
    if (definition.minimum !== undefined && value < definition.minimum) fail('invalid_field', `${path} must be at least ${definition.minimum}`);
  } else if (definition.type === 'array') {
    if (!Array.isArray(value) || value.length > limits.maxArrayLength) fail('invalid_field', `${path} must be a bounded array`);
    value.forEach((item, index) => validateTypedField(item, definition.items, `${path}[${index}]`, limits));
  }
}

function validatePayload(payload, schema, limits) {
  if (!payload || Array.isArray(payload) || typeof payload !== 'object') fail('invalid_payload', 'payload must be an object');
  assertExactFields(payload, schema.payloadFields, 'payload');
  for (const [key, value] of Object.entries(payload)) validateTypedField(value, schema.payloadFields[key], `payload.${key}`, limits);
  const bytes = Buffer.byteLength(JSON.stringify(payload), 'utf8');
  if (bytes > limits.maxPayloadBytes) fail('payload_too_large', 'payload exceeds the configured byte limit');
}

export function validateEvent(event, { limits, registry = EVENT_SCHEMAS } = {}) {
  if (!limits) throw new TypeError('limits are required');
  const configuredLimits = createTelemetryLimits(limits);
  if (!event || Array.isArray(event) || typeof event !== 'object') fail('invalid_event', 'event must be an object');
  scanValue(event, 'event', configuredLimits);
  assertExactFields(event, ENVELOPE_FIELDS, 'event');
  for (const [key, definition] of Object.entries(ENVELOPE_FIELDS)) {
    if (Object.hasOwn(event, key)) validateTypedField(event[key], definition, `event.${key}`, configuredLimits);
  }

  const schema = registry[event.event_name];
  if (!schema) fail('unknown_event', `event ${event.event_name} is not registered`);
  if (event.envelope_version !== schema.envelopeVersion || event.event_version !== schema.eventVersion) {
    fail('unsupported_version', `unsupported schema version for ${event.event_name}`);
  }
  validatePayload(event.payload, schema, configuredLimits);

  const bytes = Buffer.byteLength(JSON.stringify(event), 'utf8');
  if (bytes > configuredLimits.maxEventBytes) fail('event_too_large', 'event exceeds the configured byte limit');
  return Object.freeze({ valid: true, eventName: event.event_name, eventVersion: event.event_version, bytes });
}




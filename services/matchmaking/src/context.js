import { fail, domainError, isDomainError } from './errors.js';
import { validateConfig, SCHEMA_VERSION } from './config.js';

const PORTS = {
  clock: ['now'],
  signer: ['sign', 'verify'],
  ids: ['next'],
  events: ['emit'],
  identity: ['validateParticipant'],
  serverAuth: ['verify']
};

export function createContext({ config, transactionState, stageEvent, ...ports }) {
  const cfg = validateConfig(config);
  for (const [name, methods] of Object.entries(PORTS)) {
    for (const m of methods) {
      if (typeof ports[name]?.[m] !== 'function') fail('CONFIG_INVALID', `port ${name}.${m} is required`);
    }
  }
  let sequence = 0;
  let reconciled = false;
  const committedDenials = new WeakSet();
  const serverAuthenticationErrors = new WeakSet();
  return {
    config: cfg,
    ...ports,
    validateParticipant(request) {
      try {
        const result = ports.identity.validateParticipant(request);
        return result?.ok === true ? result : { ok: false, reason: result?.reason ?? 'IDENTITY_INVALID' };
      } catch {
        return { ok: false, reason: 'IDENTITY_UNAVAILABLE' };
      }
    },
    nextSeq() {
      const current = transactionState ? transactionState.sequence : sequence;
      if (!Number.isSafeInteger(current) || current < 0 || current >= Number.MAX_SAFE_INTEGER) {
        fail('SEQUENCE_EXHAUSTED', 'matchmaking sequence exhausted or invalid');
      }
      if (transactionState) return ++transactionState.sequence;
      return ++sequence;
    },
    failCommitted(code, message, details) {
      const error = domainError(code, message, details);
      committedDenials.add(error);
      throw error;
    },
    isCommittedDenial: (error) => committedDenials.has(error),
    failServerAuthentication(code, message, commit = false) {
      const error = domainError(code, message);
      serverAuthenticationErrors.add(error);
      if (commit) committedDenials.add(error);
      throw error;
    },
    isServerAuthenticationError: (error) => serverAuthenticationErrors.has(error),
    isDomainError,
    noteReconciliation() { reconciled = true; },
    failAfterReconciliation(code, message, details) {
      if (reconciled) this.failCommitted(code, message, details);
      fail(code, message, details);
    },
    emit(type, correlation, extra = {}) {
      const event = { type, schemaVersion: SCHEMA_VERSION, sequence: transactionState ? transactionState.sequence : sequence, at: ports.clock.now(), correlation, ...extra };
      if (stageEvent) stageEvent(event);
      else ports.events.emit(event);
    },
    assertSchema(v) {
      if (!cfg.supportedSchemaVersions.includes(v)) fail('UNSUPPORTED_VERSION', `schemaVersion ${v} not supported`);
    },
    assertRaidConfig(v) {
      if (!cfg.supportedRaidConfigVersions.includes(v)) fail('CONFIGURATION_MISMATCH', `raidConfigVersion ${v} not supported`);
    },
    assertPolicy(v) {
      if (!cfg.supportedPolicyVersions.includes(v)) fail('CONFIGURATION_MISMATCH', `matchmakingPolicyVersion ${v} not supported`);
    },
    deadline(ttl) {
      return ttl === null ? null : ports.clock.now() + ttl;
    }
  };
}

export const nonEmptyString = (v, name) => {
  if (typeof v !== 'string' || v.length === 0) fail('VALIDATION_FAILED', `${name} must be a non-empty string`);
};

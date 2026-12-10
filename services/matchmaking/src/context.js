import { fail } from './errors.js';
import { validateConfig, SCHEMA_VERSION } from './config.js';

const PORTS = {
  clock: ['now'],
  signer: ['sign', 'verify'],
  ids: ['next'],
  events: ['emit'],
  identity: ['validateParticipant'],
  serverAuth: ['verify']
};

export function createContext({ config, ...ports }) {
  const cfg = validateConfig(config);
  for (const [name, methods] of Object.entries(PORTS)) {
    for (const m of methods) {
      if (typeof ports[name]?.[m] !== 'function') fail('CONFIG_INVALID', `port ${name}.${m} is required`);
    }
  }
  let sequence = 0;
  return {
    config: cfg,
    ...ports,
    nextSeq: () => ++sequence,
    emit(type, correlation, extra = {}) {
      ports.events.emit({ type, schemaVersion: SCHEMA_VERSION, sequence, at: ports.clock.now(), correlation, ...extra });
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

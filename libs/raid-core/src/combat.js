import { SCHEMA_VERSION, assertSchemaVersion, assertId, assertFinite, assertNonNegative, deepFreeze, canonical } from './common.js';

export function createCombatState({ combatants, schemaVersion = SCHEMA_VERSION }) {
  assertSchemaVersion(schemaVersion, 'combat state');
  if (!Array.isArray(combatants)) throw new TypeError('combatants must be an array');
  const indexed = Object.create(null);
  for (const entry of combatants) {
    assertId(entry.participantId, 'participantId');
    assertFinite(entry.health, 'health');
    if (entry.health <= 0) throw new RangeError('initial health must be positive');
    if (indexed[entry.participantId]) throw new Error(`Duplicate combatant: ${entry.participantId}`);
    indexed[entry.participantId] = deepFreeze({ participantId: entry.participantId, health: entry.health, status: 'Active' });
  }
  return deepFreeze({ schemaVersion, combatants: indexed, transactions: {} });
}

export function applyDamageTransaction(state, request, config) {
  assertSchemaVersion(state?.schemaVersion, 'combat state');
  assertSchemaVersion(request?.schemaVersion ?? SCHEMA_VERSION, 'damage transaction');
  assertId(request?.transactionId, 'transactionId');
  if (!config || !('maxAcceptedDamage' in config)) throw new TypeError('combat requires injected maxAcceptedDamage');
  const maxAcceptedDamage = assertNonNegative(config.maxAcceptedDamage, 'maxAcceptedDamage');
  const digest = canonical({ request, maxAcceptedDamage });
  const prior = Object.hasOwn(state.transactions, request.transactionId) ? state.transactions[request.transactionId] : null;
  if (prior) {
    if (prior.digest !== digest) return { state, result: deepFreeze({ accepted: false, reason: 'TransactionPayloadMismatch', transactionId: request.transactionId }) };
    return { state, result: prior.result };
  }
  const attacker = Object.hasOwn(state.combatants, request.attackerId) ? state.combatants[request.attackerId] : undefined;
  const target = Object.hasOwn(state.combatants, request.targetId) ? state.combatants[request.targetId] : undefined;
  let reason = null;
  if (request.serverAuthorized !== true) reason = 'Unauthorized';
  else if (!attacker) reason = 'AttackerUnavailable';
  else if (!target) reason = 'TargetUnavailable';
  else if (attacker.status !== 'Active') reason = 'AttackerEliminated';
  else if (target.status !== 'Active') reason = 'TargetEliminated';
  else if (typeof request.damage !== 'number' || !Number.isFinite(request.damage) || request.damage <= 0 || request.damage > maxAcceptedDamage) reason = 'InvalidDamage';
  let combatants = state.combatants;
  let result;
  if (!reason) {
    const resultingHealth = Math.max(0, target.health - request.damage);
    const eliminated = resultingHealth === 0;
    combatants = { ...combatants, [request.targetId]: deepFreeze({ ...target, health: resultingHealth, status: eliminated ? 'Eliminated' : 'Active' }) };
    result = deepFreeze({ accepted: true, transactionId: request.transactionId, actionId: request.actionId ?? null, attackerId: request.attackerId, targetId: request.targetId, damage: request.damage, priorHealth: target.health, resultingHealth, eliminated, sequence: request.sequence ?? null, schemaVersion: SCHEMA_VERSION });
  } else {
    result = deepFreeze({ accepted: false, transactionId: request.transactionId, reason, eliminated: false });
  }
  const transactions = { ...state.transactions, [request.transactionId]: { digest, result } };
  return { state: deepFreeze({ ...state, combatants, transactions }), result };
}



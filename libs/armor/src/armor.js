import { createHash } from 'node:crypto';

export const ARMOR_SCHEMA_VERSION = 1;

function failSchema(version, domain) {
  if (version !== ARMOR_SCHEMA_VERSION) {
    const error = new Error(`Unsupported ${domain} armor schema version: ${String(version)}`);
    error.name = 'UnsupportedArmorSchemaVersionError';
    error.domain = domain;
    error.version = version;
    throw error;
  }
}

function assertId(value, label) {
  if (typeof value !== 'string' || value.trim().length === 0) throw new TypeError(`${label} must be a non-empty string`);
  return value;
}

function assertFinite(value, label) {
  if (typeof value !== 'number' || !Number.isFinite(value)) throw new TypeError(`${label} must be a finite number`);
  return value;
}

function assertNonNegative(value, label) {
  assertFinite(value, label);
  if (value < 0) throw new RangeError(`${label} must be non-negative`);
  return value;
}

function deepFreeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    Object.freeze(value);
    for (const child of Object.values(value)) deepFreeze(child);
  }
  return value;
}

function clone(value) {
  return structuredClone(value);
}

function canonical(value) {
  if (value === null || typeof value !== 'object') return JSON.stringify(value);
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  return `{${Object.keys(value).sort().map(key => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
}

function requireFunction(config, property, domain) {
  if (!config || typeof config[property] !== 'function') throw new TypeError(`${domain} requires injected ${property} policy`);
}

function requireObject(config, property, domain) {
  if (!config || !config[property] || typeof config[property] !== 'object' || Array.isArray(config[property])) {
    throw new TypeError(`${domain} requires injected ${property}`);
  }
  return config[property];
}

function runOperation(state, operationId, digest, execute) {
  const prior = Object.hasOwn(state.operations, operationId) ? state.operations[operationId] : null;
  if (prior) {
    if (prior.digest !== digest) {
      return { state, result: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', operationId }) };
    }
    return { state, result: prior.result };
  }
  const result = execute();
  const nextState = result.state
    ? { ...result.state, operations: { ...result.state.operations, [operationId]: { digest, result: result.result } }, revision: result.changed ? result.state.revision : state.revision }
    : { ...state, operations: { ...state.operations, [operationId]: { digest, result: result.result } }, revision: state.revision };
  return {
    state: deepFreeze(nextState),
    result: result.result,
  };
}

function validateContext(context, raidInstanceId, participantId) {
  if (!context || context.serverAuthorized !== true) return 'Unauthorized';
  if (context.raidInstanceId !== raidInstanceId) return 'RaidMismatch';
  if (participantId !== undefined && context.participantId !== participantId) return 'ParticipantMismatch';
  return null;
}

export function createArmorItem({
  instanceId,
  definitionId,
  definitionVersion,
  location,
  usable = true,
  durability = null,
  schemaVersion = ARMOR_SCHEMA_VERSION,
}) {
  failSchema(schemaVersion, 'armor item');
  assertId(instanceId, 'instanceId');
  assertId(definitionId, 'definitionId');
  assertId(definitionVersion, 'definitionVersion');
  if (!location || typeof location !== 'object') throw new TypeError('location is required');
  if (location.kind === 'Container') assertId(location.containerId, 'location.containerId');
  else if (location.kind === 'Slot') assertId(location.slotId, 'location.slotId');
  else throw new RangeError('location.kind must be Container or Slot');
  if (typeof usable !== 'boolean') throw new TypeError('usable must be a boolean');
  let normalizedDurability = null;
  if (durability !== null) {
    if (!durability || typeof durability !== 'object') throw new TypeError('durability must be null or an object');
    assertId(durability.durabilitySchemaVersion, 'durability.durabilitySchemaVersion');
    const maximum = assertNonNegative(durability.maximum, 'durability.maximum');
    const remaining = assertNonNegative(durability.remaining, 'durability.remaining');
    const revision = durability.revision ?? 0;
    if (!Number.isSafeInteger(maximum) || !Number.isSafeInteger(remaining)) {
      throw new RangeError('durability values must be safe integers');
    }
    if (!Number.isSafeInteger(revision) || revision < 0) throw new RangeError('durability.revision must be a non-negative safe integer');
    if (maximum <= 0) throw new RangeError('durability.maximum must be positive');
    if (remaining > maximum) throw new RangeError('durability.remaining must not exceed maximum');
    normalizedDurability = deepFreeze({ durabilitySchemaVersion: durability.durabilitySchemaVersion, maximum, remaining, revision });
  }
  return deepFreeze({ schemaVersion, instanceId, definitionId, definitionVersion, location: clone(location), usable: usable && (normalizedDurability?.remaining !== 0), durability: normalizedDurability });
}

export function createArmorState({
  raidInstanceId,
  participantId,
  items = [],
  schemaVersion = ARMOR_SCHEMA_VERSION,
}) {
  failSchema(schemaVersion, 'armor state');
  assertId(raidInstanceId, 'raidInstanceId');
  assertId(participantId, 'participantId');
  if (!Array.isArray(items)) throw new TypeError('items must be an array');
  const indexed = Object.create(null);
  for (const item of items) {
    const normalized = createArmorItem(item);
    if (indexed[normalized.instanceId]) throw new Error(`Duplicate armor item: ${normalized.instanceId}`);
    indexed[normalized.instanceId] = normalized;
  }
  return deepFreeze({
    schemaVersion: ARMOR_SCHEMA_VERSION,
    raidInstanceId,
    participantId,
    items: indexed,
    revision: 0,
    lastServerSequence: -1,
    terminalStatus: null,
    operations: {},
    resolutions: {},
    wearOperations: {},
    wearEffects: {},
    effectReceipts: {},
  });
}

function verifyInventoryReceipt(receipt, key) {
  if (!receipt || receipt.accepted !== true || receipt.idempotencyKey !== key) {
    throw new Error('Armor location mutation requires a matching accepted Inventory receipt');
  }
}

export function equipArmorItem(state, request, context, config) {
  failSchema(state?.schemaVersion, 'armor state');
  failSchema(request?.schemaVersion ?? ARMOR_SCHEMA_VERSION, 'equipment request');
  assertId(request?.operationId, 'operationId');
  assertId(request?.itemInstanceId, 'itemInstanceId');
  assertId(request?.sourceContainerId, 'sourceContainerId');
  assertId(request?.destinationSlotId, 'destinationSlotId');
  if (!Number.isSafeInteger(request?.serverSequence) || request.serverSequence < 0) throw new RangeError('serverSequence must be a non-negative safe integer');
  const slots = requireObject(config, 'slotDefinitions', 'equip armor');
  const definitions = requireObject(config, 'itemDefinitions', 'equip armor');
  requireFunction(config, 'authorize', 'equip armor');
  requireFunction(config, 'canFit', 'equip armor');
  requireFunction(config, 'verifyInventoryReceipt', 'equip armor');
  const digest = canonical(request);
  return runOperation(state, request.operationId, digest, () => {
    let reason = validateContext(context, state.raidInstanceId, state.participantId);
    if (!reason && request.serverSequence <= state.lastServerSequence) reason = 'StaleSequence';
    if (!reason && context.raidStatus !== 'Active') reason = 'RaidInactive';
    if (!reason && context.participantStatus !== 'InRaid') reason = 'ParticipantUnavailable';
    if (!reason && !Object.hasOwn(slots, request.destinationSlotId)) reason = 'SlotUnsupported';
    const item = Object.hasOwn(state.items, request.itemInstanceId) ? state.items[request.itemInstanceId] : null;
    if (!reason && !item) reason = 'ItemUnavailable';
    if (!reason && item.location.kind !== 'Container') reason = 'ItemNotStored';
    if (!reason && item.location.containerId !== request.sourceContainerId) reason = 'ContainerMismatch';
    if (!reason && !item.usable) reason = 'ItemUnusable';
    if (!reason && item.durability && item.durability.remaining === 0) reason = 'ItemUnusable';
    const definition = item ? definitions[item.definitionId] : null;
    if (!reason && (!definition || definition.definitionVersion !== item.definitionVersion)) reason = 'DefinitionUnavailable';
    if (!reason && (!definition || !Array.isArray(definition.compatibleSlots) || !definition.compatibleSlots.includes(request.destinationSlotId))) reason = 'SlotIncompatible';
    if (!reason && !config.authorize({ request, item, sourceContainerId: request.sourceContainerId, destinationSlotId: request.destinationSlotId })) reason = 'Unauthorized';
    if (!reason) {
      try { config.verifyInventoryReceipt({ receipt: request.inventoryReceipt, operationId: request.operationId, item, sourceContainerId: request.sourceContainerId, destinationSlotId: request.destinationSlotId }); }
      catch (_) { reason = 'InventoryReceiptRejected'; }
    }
    if (!reason && !config.canFit({ slotId: request.destinationSlotId, item, items: state.items })) reason = 'SlotOccupied';
    if (reason) return { changed: false, result: deepFreeze({ accepted: false, reason, operationId: request.operationId, revision: state.revision }) };
    const equipped = createArmorItem({ ...item, location: { kind: 'Slot', slotId: request.destinationSlotId } });
    const nextItems = { ...state.items, [item.instanceId]: equipped };
    const nextState = deepFreeze({ ...state, items: nextItems, revision: state.revision + 1, lastServerSequence: request.serverSequence });
    return {
      changed: true,
      result: deepFreeze({ accepted: true, reason: null, operationId: request.operationId, itemInstanceId: item.instanceId, slotId: request.destinationSlotId, revision: nextState.revision }),
      state: nextState,
    };
  });
}

export function unequipArmorItem(state, request, context, config) {
  failSchema(state?.schemaVersion, 'armor state');
  failSchema(request?.schemaVersion ?? ARMOR_SCHEMA_VERSION, 'unequipment request');
  assertId(request?.operationId, 'operationId');
  assertId(request?.itemInstanceId, 'itemInstanceId');
  assertId(request?.sourceSlotId, 'sourceSlotId');
  assertId(request?.destinationContainerId, 'destinationContainerId');
  if (!Number.isSafeInteger(request?.serverSequence) || request.serverSequence < 0) throw new RangeError('serverSequence must be a non-negative safe integer');
  requireFunction(config, 'authorize', 'unequip armor');
  requireFunction(config, 'canFit', 'unequip armor');
  requireFunction(config, 'verifyInventoryReceipt', 'unequip armor');
  return runOperation(state, request.operationId, canonical(request), () => {
    let reason = validateContext(context, state.raidInstanceId, state.participantId);
    if (!reason && request.serverSequence <= state.lastServerSequence) reason = 'StaleSequence';
    if (!reason && context.raidStatus !== 'Active') reason = 'RaidInactive';
    if (!reason && context.participantStatus !== 'InRaid') reason = 'ParticipantUnavailable';
    const item = Object.hasOwn(state.items, request.itemInstanceId) ? state.items[request.itemInstanceId] : null;
    if (!reason && !item) reason = 'ItemUnavailable';
    if (!reason && item.location.kind !== 'Slot') reason = 'ItemNotEquipped';
    if (!reason && item.location.slotId !== request.sourceSlotId) reason = 'SlotMismatch';
    if (!reason && !config.authorize({ request, item, sourceSlotId: request.sourceSlotId, destinationContainerId: request.destinationContainerId })) reason = 'Unauthorized';
    if (!reason) {
      try { config.verifyInventoryReceipt({ receipt: request.inventoryReceipt, operationId: request.operationId, item, sourceSlotId: request.sourceSlotId, destinationContainerId: request.destinationContainerId }); }
      catch (_) { reason = 'InventoryReceiptRejected'; }
    }
    if (!reason && !config.canFit({ containerId: request.destinationContainerId, item, items: state.items })) reason = 'ContainerUnavailable';
    if (reason) return { changed: false, result: deepFreeze({ accepted: false, reason, operationId: request.operationId, revision: state.revision }) };
    const stored = createArmorItem({ ...item, location: { kind: 'Container', containerId: request.destinationContainerId } });
    const nextItems = { ...state.items, [item.instanceId]: stored };
    const nextState = deepFreeze({ ...state, items: nextItems, revision: state.revision + 1, lastServerSequence: request.serverSequence });
    return { changed: true, state: nextState, result: deepFreeze({ accepted: true, reason: null, operationId: request.operationId, itemInstanceId: item.instanceId, containerId: request.destinationContainerId, revision: nextState.revision }) };
  });
}

export function swapArmorItems(state, request, context, config) {
  failSchema(state?.schemaVersion, 'armor state');
  failSchema(request?.schemaVersion ?? ARMOR_SCHEMA_VERSION, 'equipment swap request');
  assertId(request?.operationId, 'operationId');
  assertId(request?.firstItemInstanceId, 'firstItemInstanceId');
  assertId(request?.secondItemInstanceId, 'secondItemInstanceId');
  assertId(request?.firstSlotId, 'firstSlotId');
  assertId(request?.secondSlotId, 'secondSlotId');
  if (request.firstItemInstanceId === request.secondItemInstanceId) throw new RangeError('swap items must be distinct');
  if (!Number.isSafeInteger(request?.serverSequence) || request.serverSequence < 0) throw new RangeError('serverSequence must be a non-negative safe integer');
  const slots = requireObject(config, 'slotDefinitions', 'swap armor');
  const definitions = requireObject(config, 'itemDefinitions', 'swap armor');
  requireFunction(config, 'authorize', 'swap armor');
  requireFunction(config, 'canFit', 'swap armor');
  requireFunction(config, 'verifyInventoryReceipt', 'swap armor');
  return runOperation(state, request.operationId, canonical(request), () => {
    let reason = validateContext(context, state.raidInstanceId, state.participantId);
    if (!reason && request.serverSequence <= state.lastServerSequence) reason = 'StaleSequence';
    if (!reason && context.raidStatus !== 'Active') reason = 'RaidInactive';
    if (!reason && context.participantStatus !== 'InRaid') reason = 'ParticipantUnavailable';
    const first = Object.hasOwn(state.items, request.firstItemInstanceId) ? state.items[request.firstItemInstanceId] : null;
    const second = Object.hasOwn(state.items, request.secondItemInstanceId) ? state.items[request.secondItemInstanceId] : null;
    if (!reason && (!first || !second)) reason = 'ItemUnavailable';
    if (!reason && (first.location.kind !== 'Slot' || second.location.kind !== 'Slot')) reason = 'ItemNotEquipped';
    if (!reason && (first.location.slotId !== request.firstSlotId || second.location.slotId !== request.secondSlotId)) reason = 'SlotMismatch';
    if (!reason && (!Object.hasOwn(slots, request.firstSlotId) || !Object.hasOwn(slots, request.secondSlotId))) reason = 'SlotUnsupported';
    const firstDefinition = first ? definitions[first.definitionId] : null;
    const secondDefinition = second ? definitions[second.definitionId] : null;
    if (!reason && (!firstDefinition || firstDefinition.definitionVersion !== first.definitionVersion || !Array.isArray(firstDefinition.compatibleSlots) || !firstDefinition.compatibleSlots.includes(request.secondSlotId))) reason = 'SlotIncompatible';
    if (!reason && (!secondDefinition || secondDefinition.definitionVersion !== second.definitionVersion || !Array.isArray(secondDefinition.compatibleSlots) || !secondDefinition.compatibleSlots.includes(request.firstSlotId))) reason = 'SlotIncompatible';
    if (!reason && (!first.usable || !second.usable || first.durability?.remaining === 0 || second.durability?.remaining === 0)) reason = 'ItemUnusable';
    if (!reason && !config.authorize({ request, items: [first, second], firstSlotId: request.firstSlotId, secondSlotId: request.secondSlotId })) reason = 'Unauthorized';
    if (!reason) {
      try { config.verifyInventoryReceipt({ receipt: request.inventoryReceipt, operationId: request.operationId, items: [first, second], firstSlotId: request.firstSlotId, secondSlotId: request.secondSlotId }); }
      catch (_) { reason = 'InventoryReceiptRejected'; }
    }
    let swappedFitItems = state.items;
    if (!reason) {
      swappedFitItems = {
        ...state.items,
        [first.instanceId]: createArmorItem({ ...first, location: { kind: 'Slot', slotId: request.secondSlotId } }),
        [second.instanceId]: createArmorItem({ ...second, location: { kind: 'Slot', slotId: request.firstSlotId } }),
      };
      if (!config.canFit({ slotId: request.firstSlotId, item: second, items: swappedFitItems }) || !config.canFit({ slotId: request.secondSlotId, item: first, items: swappedFitItems })) reason = 'SwapIncompatible';
    }
    if (reason) return { changed: false, result: deepFreeze({ accepted: false, reason, operationId: request.operationId, revision: state.revision }) };
    const nextFirst = createArmorItem({ ...first, location: { kind: 'Slot', slotId: request.secondSlotId } });
    const nextSecond = createArmorItem({ ...second, location: { kind: 'Slot', slotId: request.firstSlotId } });
    const nextItems = { ...state.items, [first.instanceId]: nextFirst, [second.instanceId]: nextSecond };
    const nextState = deepFreeze({ ...state, items: nextItems, revision: state.revision + 1, lastServerSequence: request.serverSequence });
    return { changed: true, state: nextState, result: deepFreeze({ accepted: true, reason: null, operationId: request.operationId, firstItemInstanceId: first.instanceId, secondItemInstanceId: second.instanceId, revision: nextState.revision }) };
  });
}

export function resolveArmorProtection(state, request, context, config) {
  failSchema(state?.schemaVersion, 'armor state');
  failSchema(request?.schemaVersion ?? ARMOR_SCHEMA_VERSION, 'armor protection request');
  assertId(request?.operationId, 'operationId');
  assertId(request?.combatTransactionId, 'combatTransactionId');
  assertId(request?.targetParticipantId, 'targetParticipantId');
  if (request.targetParticipantId !== state.participantId) throw new RangeError('targetParticipantId must match armor state');
  if (!Number.isSafeInteger(request?.serverSequence) || request.serverSequence < 0) throw new RangeError('serverSequence must be a non-negative safe integer');
  const mappings = requireObject(config, 'hitRegionMappings', 'armor protection');
  const definitions = requireObject(config, 'itemDefinitions', 'armor protection');
  if (!config?.protectionPolicy || typeof config.protectionPolicy !== 'object') throw new TypeError('armor protection requires injected protectionPolicy');
  assertId(config.protectionPolicy.policyVersion, 'protectionPolicy.policyVersion');
  requireFunction(config, 'verifyCombatEffect', 'armor protection');
  const prior = Object.hasOwn(state.resolutions, request.combatTransactionId) ? state.resolutions[request.combatTransactionId] : null;
  const digest = canonical({
    request,
    protectionPolicyVersion: config.protectionPolicy.policyVersion,
    wearPolicyVersion: config.wearPolicy?.policyVersion ?? null,
  });
  if (prior) {
    if (prior.digest !== digest) return { state, proposal: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', combatTransactionId: request.combatTransactionId, schemaVersion: ARMOR_SCHEMA_VERSION }) };
    return { state, proposal: prior.proposal };
  }
  let proposal;
  let verifiedEffect = null;
  let reason = validateContext(context, state.raidInstanceId, state.participantId);
  if (!reason && request.serverSequence <= state.lastServerSequence) reason = 'StaleSequence';
  if (!reason && context.raidStatus !== 'Active') reason = 'RaidInactive';
  if (!reason && context.participantStatus !== 'InRaid') reason = 'ParticipantUnavailable';
  if (!reason) {
    try {
      verifiedEffect = structuredClone(config.verifyCombatEffect({
        evidence: request.combatEvidence,
        combatTransactionId: request.combatTransactionId,
        raidInstanceId: state.raidInstanceId,
        targetParticipantId: state.participantId,
        context,
      }));
    } catch {
      reason = 'CombatEvidenceRejected';
    }
    const verifiedEffectKeys = ['canonicalHitRegion', 'combatTransactionId', 'effectId', 'raidInstanceId', 'targetParticipantId'];
    if (!reason && (!verifiedEffect || Object.keys(verifiedEffect).length !== verifiedEffectKeys.length
      || verifiedEffectKeys.some(key => !Object.hasOwn(verifiedEffect, key))
      || verifiedEffect.combatTransactionId !== request.combatTransactionId
      || verifiedEffect.raidInstanceId !== state.raidInstanceId
      || verifiedEffect.targetParticipantId !== state.participantId
      || typeof verifiedEffect.effectId !== 'string' || !verifiedEffect.effectId.trim()
      || typeof verifiedEffect.canonicalHitRegion !== 'string' || !verifiedEffect.canonicalHitRegion.trim())) {
      reason = 'CombatEvidenceRejected';
    }
  }
  if (!reason) {
    const alreadyResolved = Object.values(state.resolutions)
      .some(resolution => resolution.proposal.effectId === verifiedEffect.effectId);
    if (alreadyResolved) reason = 'CombatEffectAlreadyResolved';
  }
  if (!reason && !Array.isArray(mappings[verifiedEffect.canonicalHitRegion])) reason = 'UnknownHitRegion';
  const coveredSlotIds = reason ? [] : mappings[verifiedEffect.canonicalHitRegion];
  const coverage = reason ? [] : Object.values(state.items).filter(item =>
    item.location.kind === 'Slot'
    && coveredSlotIds.includes(item.location.slotId)
    && item.usable
    && item.durability?.remaining !== 0
  );
  if (!reason) {
    for (const item of coverage) {
      const definition = definitions[item.definitionId];
      if (!definition || definition.definitionVersion !== item.definitionVersion) {
        reason = 'DefinitionUnavailable';
        break;
      }
    }
  }
  if (!reason && config.protectionPolicy.mode === 'NoMitigation') {
    proposal = deepFreeze({
      accepted: true,
      reason: null,
      combatTransactionId: request.combatTransactionId,
      effectId: verifiedEffect.effectId,
      canonicalHitRegion: verifiedEffect.canonicalHitRegion,
      mitigationCategory: 'NoMitigation',
      boundedMitigationValue: 0,
      armorInstanceRefs: coverage.map(item => item.instanceId),
      wearProposals: [],
      resultReasonCodes: coverage.length ? ['NoMitigationPolicyWithCoverage'] : ['NoMitigationPolicy'],
      policyVersion: config.protectionPolicy.policyVersion,
      schemaVersion: ARMOR_SCHEMA_VERSION,
    });
  } else if (!reason && config.protectionPolicy.mode === 'ApprovedMitigation') {
    requireFunction(config.protectionPolicy, 'resolveMitigation', 'approved mitigation');
    const max = assertNonNegative(config.protectionPolicy.maxMitigationValue, 'maxMitigationValue');
    const resolved = config.protectionPolicy.resolveMitigation({ state, request, coverage, hitRegion: verifiedEffect.canonicalHitRegion });
    if (!resolved || typeof resolved !== 'object') reason = 'InvalidMitigationProposal';
    if (!reason && (!Number.isSafeInteger(max)
      || !Number.isSafeInteger(resolved.boundedMitigationValue)
      || resolved.boundedMitigationValue < 0
      || resolved.boundedMitigationValue > max)) reason = 'InvalidMitigationBounds';
    if (!reason && typeof resolved.mitigationCategory !== 'string') reason = 'InvalidMitigationProposal';
    if (!reason) {
      let wearProposals = [];
      let wearPolicyVersion = null;
      if (config.wearPolicy) {
        if (config.wearPolicy.mode !== 'ApprovedDurability') reason = 'UnsupportedWearPolicy';
        if (!reason) {
          try { wearPolicyVersion = assertId(config.wearPolicy.policyVersion, 'wearPolicy.policyVersion'); }
          catch { reason = 'UnsupportedWearPolicy'; }
        }
        requireFunction(config.wearPolicy, 'resolveWear', 'approved durability');
        requireFunction(config.wearPolicy, 'verifyWearProposal', 'approved durability');
        if (!reason) wearProposals = config.wearPolicy.resolveWear({ state, request, coverage, hitRegion: verifiedEffect.canonicalHitRegion });
        if (!Array.isArray(wearProposals)) reason = 'InvalidWearProposal';
        if (!reason) {
          const normalized = [];
          const seen = new Set();
          for (const wear of wearProposals) {
            const item = Object.hasOwn(state.items, wear?.armorInstanceId) ? state.items[wear.armorInstanceId] : null;
            if (!item || !item.durability || !coverage.some(covered => covered.instanceId === item.instanceId)
              || seen.has(item.instanceId)) { reason = 'InvalidWearProposal'; break; }
            seen.add(item.instanceId);
            if (item.durability.revision === Number.MAX_SAFE_INTEGER) { reason = 'DurabilityRevisionExhausted'; break; }
            const maximum = assertNonNegative(wear.maximum, 'wear.maximum');
            const remaining = assertNonNegative(wear.remaining, 'wear.remaining');
            if (maximum !== item.durability.maximum || remaining > maximum || remaining >= item.durability.remaining) { reason = 'InvalidWearProposal'; break; }
            if (!config.wearPolicy.verifyWearProposal({ state, request, item, wear })) { reason = 'InvalidWearProposal'; break; }
            normalized.push(deepFreeze({
              armorInstanceId: item.instanceId,
              durabilitySchemaVersion: item.durability.durabilitySchemaVersion,
              maximum,
              remaining,
              preDurabilityRevision: item.durability.revision,
              postDurabilityRevision: item.durability.revision + 1,
            }));
          }
          wearProposals = normalized;
        }
      }
      if (!reason) proposal = deepFreeze({
        accepted: true,
        reason: null,
        combatTransactionId: request.combatTransactionId,
        effectId: verifiedEffect.effectId,
        canonicalHitRegion: verifiedEffect.canonicalHitRegion,
        mitigationCategory: resolved.mitigationCategory,
        boundedMitigationValue: resolved.boundedMitigationValue,
        armorInstanceRefs: coverage.map(item => item.instanceId),
        wearProposals,
        wearPolicyVersion,
        resultReasonCodes: [],
        policyVersion: config.protectionPolicy.policyVersion,
        schemaVersion: ARMOR_SCHEMA_VERSION,
      });
    }
  } else if (!reason) {
    reason = 'UnsupportedProtectionPolicy';
  }
  if (!proposal) {
    proposal = deepFreeze({
      accepted: false,
      reason,
      combatTransactionId: request.combatTransactionId,
      effectId: verifiedEffect?.effectId ?? null,
      canonicalHitRegion: verifiedEffect?.canonicalHitRegion ?? null,
      mitigationCategory: null,
      boundedMitigationValue: 0,
      armorInstanceRefs: [],
      wearProposals: [],
      resultReasonCodes: [reason],
      policyVersion: config.protectionPolicy.policyVersion,
      schemaVersion: ARMOR_SCHEMA_VERSION,
    });
  }
  if (!proposal.accepted) return { state, proposal };
  const resolution = deepFreeze({ digest, proposal });
  return {
    state: deepFreeze({
      ...state,
      resolutions: { ...state.resolutions, [request.combatTransactionId]: resolution },
      lastServerSequence: proposal.accepted ? Math.max(state.lastServerSequence, request.serverSequence) : state.lastServerSequence,
    }),
    proposal,
  };
}

export function commitArmorWear(state, request, context, config) {
  failSchema(state?.schemaVersion, 'armor state');
  failSchema(request?.schemaVersion ?? ARMOR_SCHEMA_VERSION, 'armor wear request');
  assertId(request?.operationId, 'operationId');
  assertId(request?.combatTransactionId, 'combatTransactionId');
  if (!Number.isSafeInteger(request?.serverSequence) || request.serverSequence < 0) throw new RangeError('serverSequence must be a non-negative safe integer');
  const prior = Object.hasOwn(state.wearOperations, request.operationId) ? state.wearOperations[request.operationId] : null;
  const digest = canonical(request);
  const resolution = Object.hasOwn(state.resolutions, request.combatTransactionId)
    ? state.resolutions[request.combatTransactionId]
    : null;
  const effectId = resolution?.proposal.effectId ?? null;
  const effectDigest = canonical({
    effectId,
    serverSequence: request.serverSequence,
  });
  if (prior) {
    if (prior.digest !== digest) return { state, receipt: deepFreeze({ accepted: false, reason: 'IdempotencyPayloadMismatch', operationId: request.operationId }) };
    return { state, receipt: prior.receipt };
  }
  const committedEffect = effectId && Object.hasOwn(state.wearEffects, effectId)
    ? state.wearEffects[effectId]
    : null;
  if (committedEffect) {
    const receipt = committedEffect.digest === effectDigest
      ? committedEffect.receipt
      : deepFreeze({ accepted: false, reason: 'CombatEffectAlreadyCommitted', operationId: request.operationId, combatTransactionId: request.combatTransactionId });
    return { state, receipt };
  }
  let reason = validateContext(context, state.raidInstanceId, state.participantId);
  if (!reason && request.serverSequence <= state.lastServerSequence) reason = 'StaleSequence';
  if (!reason && context.raidStatus !== 'Active') reason = 'RaidInactive';
  if (!reason && context.participantStatus !== 'InRaid') reason = 'ParticipantUnavailable';
  if (!reason && (!resolution || !resolution.proposal.accepted)) reason = 'ProtectionUnavailable';
  if (!reason && resolution.proposal.wearProposals.length === 0) reason = 'NoWearProposal';
  if (!reason && (!config?.wearPolicy || config.wearPolicy.mode !== 'ApprovedDurability'
    || config.wearPolicy.policyVersion !== resolution.proposal.wearPolicyVersion)) reason = 'UnsupportedWearPolicy';
  let nextItems = state.items;
  if (!reason) {
    nextItems = { ...state.items };
    for (const wear of resolution.proposal.wearProposals) {
      const item = Object.hasOwn(nextItems, wear.armorInstanceId) ? nextItems[wear.armorInstanceId] : null;
      if (!item?.durability || wear.durabilitySchemaVersion !== item.durability.durabilitySchemaVersion
        || wear.maximum !== item.durability.maximum || wear.remaining > item.durability.remaining
        || wear.preDurabilityRevision !== item.durability.revision
        || wear.postDurabilityRevision !== item.durability.revision + 1) {
        reason = 'InvalidWearProposal';
        break;
      }
      nextItems[item.instanceId] = createArmorItem({ ...item, usable: wear.remaining > 0, durability: {
        durabilitySchemaVersion: wear.durabilitySchemaVersion,
        maximum: wear.maximum,
        remaining: wear.remaining,
        revision: wear.postDurabilityRevision,
      } });
    }
  }
  const receipt = deepFreeze({
    accepted: !reason,
    reason,
    operationId: request.operationId,
    combatTransactionId: request.combatTransactionId,
    revision: state.revision + (reason ? 0 : 1),
  });
  const nextState = deepFreeze({
    ...state,
    items: reason ? state.items : nextItems,
    revision: receipt.revision,
    lastServerSequence: reason ? state.lastServerSequence : request.serverSequence,
    wearOperations: { ...state.wearOperations, [request.operationId]: { digest, receipt } },
    wearEffects: reason ? state.wearEffects : {
      ...state.wearEffects,
      [effectId]: { digest: effectDigest, receipt },
    },
  });
  return { state: nextState, receipt };
}

export function applyArmorCombatEffect(state, request, context, config) {
  const resolved = resolveArmorProtection(state, request, context, config);
  if (!resolved.proposal.accepted) return { state, proposal: resolved.proposal, receipt: null };
  const proposal = resolved.proposal;
  const priorReceipt = Object.hasOwn(state.effectReceipts, proposal.effectId)
    ? state.effectReceipts[proposal.effectId]
    : null;
  if (priorReceipt) return { state, proposal, receipt: priorReceipt };

  const nextItems = { ...resolved.state.items };
  for (const wear of proposal.wearProposals) {
    const item = Object.hasOwn(nextItems, wear.armorInstanceId) ? nextItems[wear.armorInstanceId] : null;
    if (!item?.durability || wear.durabilitySchemaVersion !== item.durability.durabilitySchemaVersion
      || wear.maximum !== item.durability.maximum || wear.remaining >= item.durability.remaining
      || wear.preDurabilityRevision !== item.durability.revision
      || wear.postDurabilityRevision !== item.durability.revision + 1) {
      return {
        state,
        proposal: deepFreeze({ ...proposal, accepted: false, reason: 'InvalidWearProposal', resultReasonCodes: ['InvalidWearProposal'] }),
        receipt: null,
      };
    }
    nextItems[item.instanceId] = createArmorItem({ ...item, usable: wear.remaining > 0, durability: {
      durabilitySchemaVersion: wear.durabilitySchemaVersion,
      maximum: wear.maximum,
      remaining: wear.remaining,
      revision: wear.postDurabilityRevision,
    } });
  }

  const hasWear = proposal.wearProposals.length > 0;
  const nextRevision = state.revision + (hasWear ? 1 : 0);
  if (!Number.isSafeInteger(nextRevision)) {
    return {
      state,
      proposal: deepFreeze({ ...proposal, accepted: false, reason: 'ArmorRevisionExhausted', resultReasonCodes: ['ArmorRevisionExhausted'] }),
      receipt: null,
    };
  }
  const nextState = deepFreeze({
    ...resolved.state,
    items: hasWear ? nextItems : resolved.state.items,
    revision: nextRevision,
  });
  const receipt = deepFreeze({
    accepted: true,
    effectId: proposal.effectId,
    combatTransactionId: proposal.combatTransactionId,
    policyVersion: proposal.policyVersion,
    wearPolicyVersion: proposal.wearPolicyVersion ?? null,
    armorPreimageRevision: state.revision,
    armorPostimageRevision: nextState.revision,
    armorPreimageDigest: createHash('sha256').update(canonical(state.items)).digest('hex'),
    armorPostimageDigest: createHash('sha256').update(canonical(nextState.items)).digest('hex'),
    boundedMitigationValue: proposal.boundedMitigationValue,
    mitigationCategory: proposal.mitigationCategory,
    wearProposals: proposal.wearProposals,
    schemaVersion: ARMOR_SCHEMA_VERSION,
  });
  const effectReceipts = { ...nextState.effectReceipts, [proposal.effectId]: receipt };
  if (!hasWear) return { state: deepFreeze({ ...nextState, effectReceipts }), proposal, receipt };

  const wearOperationId = `${proposal.effectId}:armor-wear`;
  const wearReceipt = deepFreeze({
    accepted: true,
    reason: null,
    operationId: wearOperationId,
    combatTransactionId: proposal.combatTransactionId,
    revision: nextState.revision,
  });
  const effectDigest = canonical({
    effectId: proposal.effectId,
    serverSequence: request.serverSequence,
  });
  return {
    state: deepFreeze({
      ...nextState,
      effectReceipts,
      wearOperations: {
        ...nextState.wearOperations,
        [wearOperationId]: { digest: canonical({ operationId: wearOperationId, combatTransactionId: proposal.combatTransactionId, serverSequence: request.serverSequence }), receipt: wearReceipt },
      },
      wearEffects: {
        ...nextState.wearEffects,
        [proposal.effectId]: { digest: effectDigest, receipt: wearReceipt },
      },
    }),
    proposal,
    receipt,
  };
}

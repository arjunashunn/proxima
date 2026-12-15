import { createHash } from 'node:crypto';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const nonempty = (value) => typeof value === 'string' && value.trim().length > 0;
const validId = (value) => typeof value === 'string' && ID.test(value);
const clone = (value) => structuredClone(value);
const canonical = (value) => {
  if (Array.isArray(value)) return `[${value.map(canonical).join(',')}]`;
  if (value && typeof value === 'object') {
    return `{${Object.keys(value).sort()
      .map((key) => `${JSON.stringify(key)}:${canonical(value[key])}`).join(',')}}`;
  }
  if (typeof value === 'number' && !Number.isFinite(value)) throw new TypeError('non-finite reward value');
  return JSON.stringify(value);
};
const sha256 = (value) => createHash('sha256').update(value, 'utf8').digest('hex');
const same = (left, right) => canonical(left) === canonical(right);

function trustedPrincipal(value) {
  return object(value) && value.trusted === true
    && validId(value.id) && validId(value.kind)
    && nonempty(value.subjectId) && nonempty(value.scopeId)
    && Array.isArray(value.permissions) && value.permissions.every(validId);
}

function trustedServicePrincipal(value, expectedId) {
  return object(value) && value.trusted === true
    && value.id === expectedId && validId(value.kind)
    && Array.isArray(value.permissions) && value.permissions.every(validId);
}

function normalizedIntent(intent, principal) {
  if (!object(intent) || intent.subjectId !== principal.subjectId
    || intent.scopeId !== principal.scopeId || !nonempty(intent.entitlementId)
    || !nonempty(intent.goalId) || !nonempty(intent.completionId)
    || !nonempty(intent.reference) || !nonempty(intent.idempotencyKey)
    || intent.status !== 'Pending' || intent.receiptRef !== null) return null;
  return {
    entitlementId: intent.entitlementId,
    subjectId: intent.subjectId,
    scopeId: intent.scopeId,
    goalId: intent.goalId,
    completionId: intent.completionId,
    reference: intent.reference,
    idempotencyKey: intent.idempotencyKey,
    status: intent.status,
    receiptRef: intent.receiptRef,
  };
}

function grantPlan(intent, definition, accountId, rewardCatalog) {
  const definitionDigest = sha256(canonical({
    catalogId: rewardCatalog.catalogId,
    catalogVersion: rewardCatalog.catalogVersion,
    definition,
  }));
  const prefix = sha256(`${intent.entitlementId}|${definitionDigest}`);
  const receiptRef = `quest-reward-${prefix.slice(0, 40)}`;
  let grant;

  if (definition.kind === 'currency') {
    const sourceReference = `quest-entitlement-${sha256(intent.entitlementId)}`;
    const idempotencyKey = `quest-economy-${prefix.slice(0, 40)}`;
    grant = {
      kind: 'currency',
      sourceReference,
      idempotencyKey,
      request: {
        schema_version: '1',
        idempotency_key: idempotencyKey,
        account_id: accountId,
        currency_id: definition.currency_id,
        policy_id: definition.policy_id,
        policy_revision: definition.policy_revision,
        amount_minor: definition.amount_minor,
        source_reference: sourceReference,
      },
    };
  } else {
    const instanceId = sha256(`quest-reward-item|${prefix}`).slice(0, 32);
    const idempotencyKey = `quest-inventory-${prefix.slice(0, 40)}`;
    const sourceReference = {
      issuer: 'proxima.quest-progression',
      entitlement_id: intent.entitlementId,
      subject_id: intent.subjectId,
      scope_id: intent.scopeId,
      goal_id: intent.goalId,
      completion_id: intent.completionId,
      reference: intent.reference,
      intent_idempotency_key: intent.idempotencyKey,
      reward_catalog_id: rewardCatalog.catalogId,
      reward_catalog_version: rewardCatalog.catalogVersion,
      reward_definition_revision: definition.revision,
    };
    grant = {
      kind: 'inventory_item',
      sourceReference: `quest-inventory-source-${sha256(intent.entitlementId)}`,
      idempotencyKey,
      request: {
        schema_version: '1',
        idempotency_key: idempotencyKey,
        account_id: accountId,
        item: {
          instance_id: instanceId,
          definition_id: definition.definition_id,
          quantity: definition.quantity,
        },
        source_reference: sourceReference,
      },
    };
  }

  const plan = {
    intent,
    definition: clone(definition),
    catalogId: rewardCatalog.catalogId,
    catalogVersion: rewardCatalog.catalogVersion,
    accountId,
    grant,
    receiptRef,
  };
  plan.payloadDigest = sha256(canonical(plan));
  return plan;
}

export function createQuestRewardFulfillmentService({
  store,
  authenticator,
  policy,
  progression,
  progressionCredentialFor,
  economy,
  economyCredentialFor,
  inventory,
  inventoryCredentialFor,
  verifyInventoryReceipt,
  resolveAccount,
  rewardCatalog,
  economyAuthorityId,
  inventoryAuthorityId,
} = {}) {
  if (typeof store?.transaction !== 'function' || typeof store?.read !== 'function') {
    throw new TypeError('quest reward fulfillment requires a durable transactional ledger');
  }
  if (typeof authenticator?.authenticate !== 'function' || typeof policy?.authorize !== 'function') {
    throw new TypeError('quest reward fulfillment requires authentication and authorization');
  }
  if (typeof progression?.getPendingEntitlementIntents !== 'function'
    || typeof progression?.applyEntitlementReceipt !== 'function'
    || typeof progressionCredentialFor !== 'function') {
    throw new TypeError('quest reward fulfillment requires the trusted progression intent and receipt ports');
  }
  if (typeof economy?.apply !== 'function' || typeof economy?.ledger !== 'function'
    || typeof economy?.getBalance !== 'function' || typeof economy?.verifyAuditChain !== 'function'
    || typeof economyCredentialFor !== 'function' || !validId(economyAuthorityId)) {
    throw new TypeError('quest reward fulfillment requires a verifiable Economy authority');
  }
  if (typeof inventory?.admitItem !== 'function' || typeof inventory?.getAccountInventory !== 'function'
    || typeof inventoryCredentialFor !== 'function' || typeof verifyInventoryReceipt !== 'function'
    || !validId(inventoryAuthorityId)) {
    throw new TypeError('quest reward fulfillment requires a verifiable Inventory authority');
  }
  if (typeof resolveAccount !== 'function' || !object(rewardCatalog) || !object(rewardCatalog.rewards)) {
    throw new TypeError('quest reward fulfillment requires account mapping and an approved reward catalog');
  }

  function authorized(principal, action) {
    try {
      return policy.authorize({ action, principal: clone(principal) }) === true;
    } catch {
      return false;
    }
  }

  function readProgressionCredential(principal) {
    try {
      return progressionCredentialFor(clone(principal));
    } catch {
      return null;
    }
  }

  function verifyEconomyGrant(plan, result) {
    const request = plan.grant.request;
    const expectedPayloadDigest = sha256(canonical({
      ...request,
      direction: 'CREDIT',
      authority_id: economyAuthorityId,
    }));
    if (result?.ok !== true || result.status !== 'COMMITTED'
      || !validId(result.operation_id)
      || result.account_id !== request.account_id || result.currency_id !== request.currency_id
      || result.policy_id !== request.policy_id || result.policy_revision !== request.policy_revision
      || result.amount_minor !== request.amount_minor
      || result.payload_digest !== expectedPayloadDigest
      || result.operation_id !== `eco_${sha256(`${request.idempotency_key}|${expectedPayloadDigest}`).slice(0, 40)}`) {
      return null;
    }
    let entries;
    try {
      if (economy.verifyAuditChain() !== true) return null;
      entries = economy.ledger(request.account_id, request.currency_id);
      if (!Array.isArray(entries)) return null;
    } catch {
      return null;
    }
    const matches = entries.filter((entry) => entry.operation_id === result.operation_id);
    if (matches.length !== 1) return null;
    const [entry] = matches;
    if (entry.account_id !== request.account_id || entry.currency_id !== request.currency_id
      || entry.direction !== 'CREDIT' || entry.amount_minor !== request.amount_minor
      || entry.policy_id !== request.policy_id || entry.policy_revision !== request.policy_revision
      || entry.source_reference !== request.source_reference || entry.authority_id !== economyAuthorityId
      || entry.balance_after_minor !== result.balance_minor
      || !Number.isSafeInteger(entry.balance_after_minor)) return null;
    return {
      kind: 'currency',
      operationId: result.operation_id,
      grant: {
        accountId: entry.account_id,
        currencyId: entry.currency_id,
        amountMinor: entry.amount_minor,
        policyId: entry.policy_id,
        policyRevision: entry.policy_revision,
        sourceReference: entry.source_reference,
        balanceAfterMinor: entry.balance_after_minor,
        authorityId: entry.authority_id,
      },
    };
  }

  async function verifyInventoryGrant(plan, result, credential) {
    const request = plan.grant.request;
    const expectedItem = request.item;
    if (result?.accepted !== true || result.status !== 'ACCEPTED'
      || !validId(result.operation_id) || result.operation_type !== 'ADMIT_ITEM'
      || !same(result.item && {
        instance_id: result.item.instance_id,
        definition_id: result.item.definition_id,
        quantity: result.item.quantity,
        owner_account_id: result.item.owner_account_id,
        location: result.item.location,
      }, {
        ...expectedItem,
        owner_account_id: request.account_id,
        location: { kind: 'account' },
      })) return null;
    let independentlyVerified;
    let inventoryItems;
    try {
      independentlyVerified = await verifyInventoryReceipt({
        accountId: request.account_id,
        authorityId: inventoryAuthorityId,
        receipt: clone(result),
        request: clone(request),
      });
      inventoryItems = await inventory.getAccountInventory(credential, request.account_id);
    } catch {
      return null;
    }
    if (independentlyVerified !== true || !Array.isArray(inventoryItems)) return null;
    const matches = inventoryItems.filter((item) => item.instance_id === expectedItem.instance_id);
    if (matches.length !== 1) return null;
    const [item] = matches;
    if (item.definition_id !== expectedItem.definition_id || item.quantity !== expectedItem.quantity
      || item.owner_account_id !== request.account_id || item.location?.kind !== 'account') return null;
    return {
      kind: 'inventory_item',
      operationId: result.operation_id,
      grant: {
        accountId: item.owner_account_id,
        instanceId: item.instance_id,
        definitionId: item.definition_id,
        quantity: item.quantity,
        revision: item.revision,
        ownershipRevision: item.ownership_revision,
        location: clone(item.location),
        authorityId: inventoryAuthorityId,
      },
    };
  }

  function isEconomyOperationAuthorized({ principal, operation }) {
    if (!trustedServicePrincipal(principal, economyAuthorityId)
      || principal.kind !== 'quest_reward_service' || operation?.direction !== 'CREDIT'
      || !nonempty(operation.source_reference)) return false;
    try {
      const entry = store.read().getBySourceReference(operation.source_reference);
      if (!entry || entry.status !== 'PENDING' || entry.grantStatus !== 'PENDING'
        || entry.grant.kind !== 'currency') return false;
      const expected = entry.grant.request;
      const actual = { ...operation };
      delete actual.direction;
      return same(actual, expected);
    } catch {
      return false;
    }
  }

  function verifyInventoryAdmission({ account_id, principal_id, item, source_reference, idempotency_key }) {
    if (principal_id !== inventoryAuthorityId || !object(source_reference)
      || !nonempty(source_reference.entitlement_id)) {
      return { verified: false, account_id, item: clone(item) };
    }
    try {
      const entry = store.read().getByEntitlement(source_reference.entitlement_id);
      if (!entry || entry.status !== 'PENDING' || entry.grantStatus !== 'PENDING'
        || entry.grant.kind !== 'inventory_item') {
        return { verified: false, account_id, item: clone(item) };
      }
      const request = entry.grant.request;
      const expected = {
        account_id: request.account_id,
        item: request.item,
        source_reference: request.source_reference,
        idempotency_key: request.idempotency_key,
      };
      return same({
        account_id,
        item,
        source_reference,
        idempotency_key,
      }, expected)
        ? { verified: true, account_id, item: clone(item) }
        : { verified: false, account_id, item: clone(item) };
    } catch {
      return { verified: false, account_id, item: clone(item) };
    }
  }

  function verifyReceipt(receipt) {
    if (!object(receipt) || !nonempty(receipt.receiptRef)) return false;
    try {
      const entry = store.read().getByReceiptRef(receipt.receiptRef);
      return entry?.status === 'DELIVERED' && same(entry.receipt, receipt);
    } catch {
      return false;
    }
  }

  function getReceipt(receiptRef) {
    if (!nonempty(receiptRef)) return null;
    try {
      const entry = store.read().getByReceiptRef(receiptRef);
      return entry?.status === 'DELIVERED' ? clone(entry.receipt) : null;
    } catch {
      return null;
    }
  }

  async function deliverIntent(intent, principal, progressionCredential) {
    const normalized = normalizedIntent(intent, principal);
    if (!normalized) return { ok: false, code: 'INVALID_PROGRESSION_INTENT' };
    const definition = rewardCatalog.rewards[normalized.reference];
    if (!definition || !definition.goal_ids.includes(normalized.goalId)) {
      return { ok: false, code: 'UNSUPPORTED_REWARD_REFERENCE', entitlementId: normalized.entitlementId };
    }
    let accountId;
    try {
      accountId = resolveAccount({
        subjectId: normalized.subjectId,
        scopeId: normalized.scopeId,
        principal: clone(principal),
      });
    } catch {
      return { ok: false, code: 'ACCOUNT_MAPPING_UNAVAILABLE', entitlementId: normalized.entitlementId };
    }
    if (!validId(accountId)) return { ok: false, code: 'ACCOUNT_MAPPING_UNAVAILABLE', entitlementId: normalized.entitlementId };
    const plan = grantPlan(normalized, definition, accountId, rewardCatalog);

    let entry;
    try {
      entry = store.transaction((tx) => tx.prepare(plan));
    } catch {
      return { ok: false, code: 'REWARD_LEDGER_UNAVAILABLE', entitlementId: normalized.entitlementId };
    }

    if (entry.status !== 'DELIVERED' && entry.grantStatus === 'PENDING') {
      let credential;
      let result;
      let verified;
      try {
        if (entry.grant.kind === 'currency') {
          credential = economyCredentialFor(clone(principal));
          result = economy.apply(credential, clone(entry.grant.request));
          verified = verifyEconomyGrant(entry, result);
        } else {
          credential = inventoryCredentialFor(clone(principal));
          result = await inventory.admitItem(credential, clone(entry.grant.request));
          verified = await verifyInventoryGrant(entry, result, credential);
        }
      } catch {
        return { ok: false, code: 'REWARD_AUTHORITY_UNAVAILABLE', entitlementId: normalized.entitlementId };
      }
      if (!verified) {
        return {
          ok: false,
          code: result?.code === 'IDEMPOTENCY_KEY_CONFLICT' || result?.code === 'IDEMPOTENCY_PAYLOAD_MISMATCH'
            ? 'REWARD_AUTHORITY_IDEMPOTENCY_CONFLICT'
            : 'REWARD_AUTHORITY_RECEIPT_UNVERIFIED',
          entitlementId: normalized.entitlementId,
        };
      }
      try {
        entry = store.transaction((tx) => tx.markGrantVerified(normalized.entitlementId, verified));
      } catch {
        return { ok: false, code: 'REWARD_LEDGER_UNAVAILABLE', entitlementId: normalized.entitlementId };
      }
    }

    if (entry.status !== 'DELIVERED') {
      const receipt = {
        accepted: true,
        entitlementId: normalized.entitlementId,
        receiptRef: entry.receiptRef,
        subjectId: normalized.subjectId,
        scopeId: normalized.scopeId,
        goalId: normalized.goalId,
        completionId: normalized.completionId,
        reference: normalized.reference,
        idempotencyKey: normalized.idempotencyKey,
        rewardCatalogId: rewardCatalog.catalogId,
        rewardCatalogVersion: rewardCatalog.catalogVersion,
        rewardDefinitionRevision: definition.revision,
        payloadDigest: entry.payloadDigest,
        authorityReceipt: entry.authorityReceipt,
      };
      try {
        entry = store.transaction((tx) => tx.complete(normalized.entitlementId, receipt));
      } catch {
        return { ok: false, code: 'REWARD_LEDGER_UNAVAILABLE', entitlementId: normalized.entitlementId };
      }
    }
    if (!verifyReceipt(entry.receipt)) {
      return { ok: false, code: 'REWARD_RECEIPT_UNVERIFIED', entitlementId: normalized.entitlementId };
    }
    const applied = progression.applyEntitlementReceipt(progressionCredential, {
      goalId: normalized.goalId,
      entitlementReceipt: clone(entry.receipt),
      idempotencyKey: `quest-receipt-${sha256(normalized.entitlementId).slice(0, 40)}`,
    });
    if (applied?.ok !== true || applied.receipt?.accepted !== true) {
      return {
        ok: false,
        code: applied?.code ?? 'PROGRESSION_RECONCILIATION_REQUIRED',
        entitlementId: normalized.entitlementId,
        receiptRef: entry.receipt.receiptRef,
      };
    }
    return {
      ok: true,
      entitlementId: normalized.entitlementId,
      receipt: clone(entry.receipt),
      progressionReceipt: clone(applied.receipt),
      replayed: applied.replayed === true,
    };
  }

  async function fulfillPending(credential) {
    let principal;
    try {
      principal = authenticator.authenticate(credential);
    } catch {
      return { ok: false, code: 'AUTHENTICATION_UNAVAILABLE' };
    }
    if (!trustedPrincipal(principal)) return { ok: false, code: 'UNAUTHENTICATED' };
    if (principal.kind !== 'quest_reward_service'
      || !authorized(principal, 'FulfillQuestEntitlements')) {
      return { ok: false, code: 'FORBIDDEN' };
    }
    const progressionCredential = readProgressionCredential(principal);
    if (progressionCredential === null || progressionCredential === undefined) {
      return { ok: false, code: 'PROGRESSION_AUTHENTICATION_UNAVAILABLE' };
    }
    let outbox;
    try {
      outbox = progression.getPendingEntitlementIntents(progressionCredential);
    } catch {
      return { ok: false, code: 'PROGRESSION_UNAVAILABLE' };
    }
    if (outbox?.ok !== true || !Array.isArray(outbox.intents)) {
      return { ok: false, code: outbox?.code ?? 'PROGRESSION_UNAVAILABLE' };
    }
    const results = [];
    for (const intent of outbox.intents) {
      const result = await deliverIntent(intent, principal, progressionCredential);
      results.push(result);
    }
    return {
      ok: results.every((result) => result.ok),
      code: results.every((result) => result.ok) ? null : 'REWARD_FULFILLMENT_INCOMPLETE',
      results,
    };
  }

  return Object.freeze({
    fulfillPending,
    verifyReceipt,
    getReceipt,
    authorizeEconomyOperation: isEconomyOperationAuthorized,
    verifyInventoryAdmission,
  });
}

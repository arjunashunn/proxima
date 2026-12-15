import { createQuestCatalog } from '../../../libs/quest-progression/src/index.js';

const ID = /^[A-Za-z0-9_.:-]{1,128}$/;
const object = (value) => value !== null && typeof value === 'object' && !Array.isArray(value);
const exactKeys = (value, fields) => object(value)
  && Reflect.ownKeys(value).length === fields.length
  && fields.every((field) => Object.hasOwn(value, field)
    && Object.hasOwn(Object.getOwnPropertyDescriptor(value, field) ?? {}, 'value'))
  && Reflect.ownKeys(value).every((key) => typeof key === 'string' && fields.includes(key));
const validId = (value) => typeof value === 'string' && ID.test(value);
const deepFreeze = (value) => {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    Object.freeze(value);
    for (const child of Object.values(value)) deepFreeze(child);
  }
  return value;
};
const clone = (value) => structuredClone(value);

function assertUnique(values, label, selector) {
  const found = new Set();
  for (const value of values) {
    const id = selector(value);
    if (found.has(id)) throw new TypeError(`duplicate ${label}: ${id}`);
    found.add(id);
  }
  return found;
}

export function createQuestRewardCatalog(document, { supportedInventoryDefinitionIds = [] } = {}) {
  const fields = ['schema_version', 'catalog_id', 'catalog_version', 'currencies', 'policies', 'rewards'];
  if (!exactKeys(document, fields) || document.schema_version !== 1
    || !validId(document.catalog_id) || !validId(document.catalog_version)
    || !Array.isArray(document.currencies) || !Array.isArray(document.policies)
    || !Array.isArray(document.rewards)) {
    throw new TypeError('invalid quest reward catalog');
  }
  if (!Array.isArray(supportedInventoryDefinitionIds)
    || !supportedInventoryDefinitionIds.every(validId)) {
    throw new TypeError('validated inventory definition IDs are required');
  }
  const supportedItems = new Set(supportedInventoryDefinitionIds);
  const currencyIds = assertUnique(document.currencies, 'currency', (currency) => currency?.currency_id);
  const currencies = document.currencies.map((currency) => {
    if (!exactKeys(currency, ['currency_id', 'max_balance_minor'])
      || !validId(currency.currency_id)
      || !Number.isSafeInteger(currency.max_balance_minor) || currency.max_balance_minor < 1) {
      throw new TypeError('invalid provisional reward currency');
    }
    return { ...currency };
  });
  if (currencyIds.size !== currencies.length) throw new TypeError('invalid currency catalog');

  const policyIds = assertUnique(document.policies, 'policy revision',
    (policy) => `${policy?.policy_id}|${policy?.revision}`);
  const policies = document.policies.map((policy) => {
    if (!exactKeys(policy, [
      'policy_id', 'revision', 'direction', 'currency_id', 'max_amount_minor',
      'permission', 'allowed_principal_kinds',
    ]) || !validId(policy.policy_id) || !validId(policy.revision)
      || policy.direction !== 'CREDIT' || !currencyIds.has(policy.currency_id)
      || !Number.isSafeInteger(policy.max_amount_minor) || policy.max_amount_minor < 1
      || !validId(policy.permission)
      || !Array.isArray(policy.allowed_principal_kinds)
      || policy.allowed_principal_kinds.length !== 1
      || policy.allowed_principal_kinds[0] !== 'quest_reward_service') {
      throw new TypeError('invalid quest reward credit policy');
    }
    return { ...policy, allowed_principal_kinds: [...policy.allowed_principal_kinds] };
  });
  if (policyIds.size !== policies.length) throw new TypeError('invalid policy catalog');
  const policyMap = new Map(policies.map((policy) => [`${policy.policy_id}|${policy.revision}`, policy]));

  if (document.rewards.length === 0) throw new TypeError('quest reward catalog must define at least one reward');
  const references = assertUnique(document.rewards, 'reward reference', (reward) => reward?.reference);
  const rewards = document.rewards.map((reward) => {
    if (!object(reward) || !validId(reward.reference) || !validId(reward.revision)
      || !Array.isArray(reward.goal_ids) || reward.goal_ids.length === 0
      || !reward.goal_ids.every(validId) || new Set(reward.goal_ids).size !== reward.goal_ids.length) {
      throw new TypeError('invalid quest reward definition');
    }
    if (reward.kind === 'currency' && exactKeys(reward, [
      'reference', 'revision', 'goal_ids', 'kind', 'currency_id',
      'policy_id', 'policy_revision', 'amount_minor',
    ])) {
      const policy = policyMap.get(`${reward.policy_id}|${reward.policy_revision}`);
      if (!validId(reward.currency_id) || !policy
        || policy.direction !== 'CREDIT' || policy.currency_id !== reward.currency_id
        || !Number.isSafeInteger(reward.amount_minor) || reward.amount_minor < 1
        || reward.amount_minor > policy.max_amount_minor) {
        throw new TypeError(`invalid credit reward: ${reward.reference}`);
      }
      return { ...reward, goal_ids: [...reward.goal_ids] };
    }
    if (reward.kind === 'inventory_item' && exactKeys(reward, [
      'reference', 'revision', 'goal_ids', 'kind', 'definition_id', 'quantity',
    ])) {
      if (!validId(reward.definition_id) || !supportedItems.has(reward.definition_id)
        || !Number.isSafeInteger(reward.quantity) || reward.quantity < 1) {
        throw new TypeError(`invalid inventory reward: ${reward.reference}`);
      }
      return { ...reward, goal_ids: [...reward.goal_ids] };
    }
    throw new TypeError(`unsupported or invalid reward type: ${reward.reference}`);
  });
  if (references.size !== rewards.length) throw new TypeError('invalid reward catalog');
  return deepFreeze({
    schemaVersion: document.schema_version,
    catalogId: document.catalog_id,
    catalogVersion: document.catalog_version,
    currencies,
    policies,
    rewards: Object.fromEntries(rewards.map((reward) => [reward.reference, reward])),
  });
}

export function bindQuestRewardReferences(questCatalog, rewardCatalog) {
  if (!object(questCatalog) || !object(questCatalog.projects) || !object(questCatalog.goals)
    || !object(rewardCatalog) || !object(rewardCatalog.rewards)) {
    throw new TypeError('validated quest and reward catalogs are required');
  }
  const knownGoals = new Set(Object.keys(questCatalog.goals));
  const byGoal = new Map();
  for (const reward of Object.values(rewardCatalog.rewards)) {
    for (const goalId of reward.goal_ids) {
      if (!knownGoals.has(goalId)) throw new TypeError(`reward references unknown goal: ${goalId}`);
      const references = byGoal.get(goalId) ?? [];
      references.push(reward.reference);
      byGoal.set(goalId, references);
    }
  }
  const goals = Object.values(questCatalog.goals).map((goal) => ({
    ...clone(goal),
    entitlementRefs: [...new Set([...(goal.entitlementRefs ?? []), ...(byGoal.get(goal.goalId) ?? [])])],
  }));
  return createQuestCatalog({
    schemaVersion: questCatalog.schemaVersion,
    projects: Object.values(questCatalog.projects).map(clone),
    goals,
  });
}

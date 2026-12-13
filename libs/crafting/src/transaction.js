import { validateRecipe } from './recipe.js';
import { CraftingValidationError, fail, freeze, id, integer, limitsValid, object, schema } from './validation.js';

const requestFields = ['schemaVersion', 'playerId', 'recipeId', 'recipeRevision', 'inventoryVersion', 'destinationId', 'idempotencyKey'];

function normalizeRequest(request, limits) {
  object(request, 'request', requestFields);
  schema(request.schemaVersion, 'request');
  for (const field of ['playerId', 'recipeId', 'recipeRevision', 'destinationId', 'idempotencyKey']) id(request[field], field, limits);
  integer(request.inventoryVersion, 'inventoryVersion', 0);
  return freeze(Object.fromEntries(requestFields.map(field => [field, request[field]])));
}

function replay(request, prior, limits) {
  object(prior, 'operation record', ['request', 'status', 'receipt']);
  const original = normalizeRequest(prior.request, limits);
  if (original.idempotencyKey !== request.idempotencyKey) fail('operation lookup returned a different key');
  if (JSON.stringify(original) !== JSON.stringify(request)) return freeze({ status: 'Conflict', reason: 'IdempotencyPayloadMismatch' });
  if (prior.status === 'Pending') {
    if (prior.receipt !== null) fail('pending operation cannot have a receipt');
    return freeze({ status: 'Pending', reason: 'OutcomeUncertain' });
  }
  if (!['Committed', 'Rejected'].includes(prior.status)) fail('unsupported operation status');
  const receipt = prior.receipt;
  object(receipt, 'receipt', ['outcome', 'reason', 'operationId', 'recipeId', 'recipeRevision', 'idempotencyKey', 'resultingInventoryVersion']);
  if (receipt.outcome !== prior.status || receipt.recipeId !== request.recipeId ||
      receipt.recipeRevision !== request.recipeRevision || receipt.idempotencyKey !== request.idempotencyKey) fail('receipt does not match operation');
  id(receipt.operationId, 'operationId', limits);
  if (prior.status === 'Committed') {
    if (receipt.reason !== null) fail('committed receipt cannot have a rejection reason');
    integer(receipt.resultingInventoryVersion, 'resultingInventoryVersion', 0);
  } else {
    id(receipt.reason, 'reason', limits);
    if (receipt.resultingInventoryVersion !== null) fail('rejected receipt cannot have an inventory version');
  }
  return freeze({ status: 'Replay', receipt: { ...receipt } });
}

function rejected(reason) {
  return freeze({ status: 'Rejected', reason });
}

/**
 * Produces a conversion proposal only. The caller must enforce the transaction
 * and persistence requirements described in the package README.
 */
export function prepareCraft({ request: rawRequest, prior, recipe: rawRecipe, authority, inventory, policies, limits }) {
  limitsValid(limits);
  const request = normalizeRequest(rawRequest, limits);
  if (prior === undefined) fail('prior operation lookup result is required');
  object(authority, 'authority', ['authenticatedPlayerId', 'inventoryOwnerId', 'domain', 'recipeKnown']);
  id(authority.authenticatedPlayerId, 'authenticatedPlayerId', limits);
  id(authority.inventoryOwnerId, 'inventoryOwnerId', limits);
  if (typeof authority.recipeKnown !== 'boolean') fail('recipeKnown must be boolean');
  if (authority.authenticatedPlayerId !== request.playerId || authority.inventoryOwnerId !== request.playerId) return rejected('Unauthorized');
  // Replay lookup precedes changing context and content checks, but never authentication.
  if (prior !== null) return replay(request, prior, limits);
  if (authority.domain !== 'preparation') return rejected('ContextUnavailable');
  if (!authority.recipeKnown) return rejected('RecipeUnavailable');
  let recipe;
  try {
    recipe = validateRecipe(rawRecipe, limits);
  } catch (error) {
    if (error instanceof CraftingValidationError) return rejected('RecipeUnavailable');
    throw error;
  }
  if (recipe.recipeId !== request.recipeId || recipe.state !== 'active') return rejected('RecipeUnavailable');
  if (recipe.revision !== request.recipeRevision) return rejected('RecipeRevisionChanged');
  object(inventory, 'inventory', ['version', 'availableInputs']);
  integer(inventory.version, 'inventory.version', 0);
  if (inventory.version !== request.inventoryVersion) return rejected('InventoryChanged');
  if (!Array.isArray(inventory.availableInputs) || inventory.availableInputs.length > limits.maxRecipeEntries) fail('availableInputs must be a bounded array');
  const available = new Map();
  for (const entry of inventory.availableInputs) {
    object(entry, 'available input', ['itemId', 'quantity']);
    id(entry.itemId, 'available input itemId', limits);
    integer(entry.quantity, 'available input quantity', 1);
    if (available.has(entry.itemId)) fail('duplicate available input');
    available.set(entry.itemId, entry.quantity);
  }
  object(policies, 'policies', ['isSupportedItem', 'areRulesSatisfied', 'canAcceptConversion']);
  for (const key of ['isSupportedItem', 'areRulesSatisfied', 'canAcceptConversion']) {
    if (typeof policies[key] !== 'function') fail(`${key} policy must be a function`);
  }
  for (const entry of [...recipe.inputs, ...recipe.outputs]) {
    if (policies.isSupportedItem(entry.itemId) !== true) return rejected('RecipeUnavailable');
  }
  if (policies.areRulesSatisfied(recipe.ruleRefs, request) !== true) return rejected('EligibilityUnavailable');
  for (const entry of recipe.inputs) {
    if ((available.get(entry.itemId) ?? 0) < entry.quantity) return rejected('InputsUnavailable');
  }
  const plan = freeze({
    request, recipeSchemaVersion: recipe.schemaVersion,
    debits: recipe.inputs.map(entry => ({ ...entry })),
    credits: recipe.outputs.map(entry => ({ ...entry })),
  });
  if (policies.canAcceptConversion(plan) !== true) return rejected('DestinationUnavailable');
  return freeze({ status: 'Ready', plan });
}

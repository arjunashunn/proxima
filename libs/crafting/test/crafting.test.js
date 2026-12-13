import test from 'node:test';
import assert from 'node:assert/strict';
import { CraftingValidationError, prepareCraft, validateRecipe } from '../src/index.js';

// Test-only values, not authored content or balance recommendations.
const limits = { maxIdLength: 128, maxRecipeEntries: 8 };
const recipe = {
  schemaVersion: 1, recipeId: 'recipe', revision: 'v1', state: 'active', ruleRefs: ['rule-v1'],
  inputs: [{ itemId: 'input', quantity: 3 }], outputs: [{ itemId: 'output', quantity: 2 }],
};
const request = {
  schemaVersion: 1, playerId: 'player', recipeId: 'recipe', recipeRevision: 'v1',
  inventoryVersion: 5, destinationId: 'stash', idempotencyKey: 'key',
};
const authority = { authenticatedPlayerId: 'player', inventoryOwnerId: 'player', domain: 'preparation', recipeKnown: true };
const inventory = { version: 5, availableInputs: [{ itemId: 'input', quantity: 3 }] };
const policies = { isSupportedItem: () => true, areRulesSatisfied: () => true, canAcceptConversion: () => true };
const args = () => ({ request: { ...request }, prior: null, recipe: structuredClone(recipe), authority: { ...authority }, inventory: structuredClone(inventory), policies: { ...policies }, limits });

test('validates versioned deterministic recipes without mutating caller data', () => {
  const source = structuredClone(recipe);
  const valid = validateRecipe(source, limits);
  assert.deepEqual(valid, recipe);
  assert.ok(Object.isFrozen(valid.inputs[0]));
  source.inputs[0].quantity = 9;
  assert.equal(valid.inputs[0].quantity, 3);
  for (const invalid of [
    { ...recipe, schemaVersion: 2 },
    { ...recipe, outputs: [] },
    { ...recipe, inputs: [{ itemId: 'input', quantity: 0 }] },
    { ...recipe, inputs: [{ itemId: 'input', quantity: 1.5 }] },
    { ...recipe, inputs: [{ itemId: 'input', quantity: Number.MAX_SAFE_INTEGER + 1 }] },
    { ...recipe, inputs: [...recipe.inputs, ...recipe.inputs] },
    { ...recipe, inputs: Array(1) },
    { ...recipe, ruleRefs: ['same', 'same'] },
    { ...recipe, fee: 1 },
  ]) assert.throws(() => validateRecipe(invalid, limits), CraftingValidationError);
});

test('successful evaluation returns immutable exact debits and credits, not a commit', () => {
  const data = args();
  const result = prepareCraft(data);
  assert.equal(result.status, 'Ready');
  assert.deepEqual(result.plan.debits, recipe.inputs);
  assert.deepEqual(result.plan.credits, recipe.outputs);
  assert.ok(Object.isFrozen(result.plan.credits[0]));
  assert.deepEqual(data.inventory, inventory);
  assert.equal('receipt' in result, false);
});

test('same item on both sides stays distinct and capacity receives full conversion', () => {
  const data = args();
  data.recipe.outputs = [{ itemId: 'input', quantity: 2 }];
  data.policies.canAcceptConversion = plan => {
    assert.deepEqual(plan.debits, [{ itemId: 'input', quantity: 3 }]);
    assert.deepEqual(plan.credits, [{ itemId: 'input', quantity: 2 }]);
    return true;
  };
  assert.equal(prepareCraft(data).status, 'Ready');
});

test('rejects unauthorized, raid, unknown, retired, malformed and stale recipes', () => {
  for (const [mutate, reason] of [
    [d => { d.authority.inventoryOwnerId = 'other'; }, 'Unauthorized'],
    [d => { d.authority.authenticatedPlayerId = 'other'; }, 'Unauthorized'],
    [d => { d.authority.domain = 'raid'; }, 'ContextUnavailable'],
    [d => { d.authority.recipeKnown = false; }, 'RecipeUnavailable'],
    [d => { d.recipe.state = 'retired'; }, 'RecipeUnavailable'],
    [d => { d.recipe.fee = 1; }, 'RecipeUnavailable'],
    [d => { d.recipe.revision = 'v2'; }, 'RecipeRevisionChanged'],
    [d => { d.recipe.recipeId = 'other'; }, 'RecipeUnavailable'],
  ]) {
    const data = args(); mutate(data);
    assert.deepEqual(prepareCraft(data), { status: 'Rejected', reason });
  }
});

test('rejects unsupported items, unmet rules, stale or unavailable inputs and destination', () => {
  for (const [mutate, reason] of [
    [d => { d.policies.isSupportedItem = item => item !== 'output'; }, 'RecipeUnavailable'],
    [d => { d.policies.areRulesSatisfied = () => false; }, 'EligibilityUnavailable'],
    [d => { d.inventory.version++; }, 'InventoryChanged'],
    [d => { d.inventory.availableInputs[0].quantity--; }, 'InputsUnavailable'],
    [d => { d.inventory.availableInputs = []; }, 'InputsUnavailable'],
    [d => { d.policies.canAcceptConversion = () => false; }, 'DestinationUnavailable'],
    [d => { d.policies.canAcceptConversion = () => 'yes'; }, 'DestinationUnavailable'],
  ]) {
    const data = args(); mutate(data);
    assert.deepEqual(prepareCraft(data), { status: 'Rejected', reason });
  }
});

test('malformed client requests, snapshots and configuration fail closed', () => {
  for (const mutate of [
    d => { d.request.output = 'forged'; },
    d => { d.request.idempotencyKey = ' '; },
    d => { d.request.inventoryVersion = -1; },
    d => { d.request.schemaVersion = 2; },
    d => { delete d.prior; },
    d => { d.inventory.availableInputs.push({ ...d.inventory.availableInputs[0] }); },
    d => { d.inventory.availableInputs[0].quantity = -1; },
    d => { d.limits = { ...limits, maxRecipeEntries: 0 }; },
  ]) {
    const data = args(); mutate(data);
    assert.throws(() => prepareCraft(data), CraftingValidationError);
  }
});

function stored(outcome) {
  return {
    request: { ...request }, status: outcome,
    receipt: outcome === 'Pending' ? null : {
      outcome, operationId: 'operation', recipeId: 'recipe', recipeRevision: 'v1', idempotencyKey: 'key',
      reason: outcome === 'Rejected' ? 'InputsUnavailable' : null,
      resultingInventoryVersion: outcome === 'Committed' ? 6 : null,
    },
  };
}

test('same-key same-payload replays durable outcome before current state or content validation', () => {
  for (const status of ['Committed', 'Rejected']) {
    const data = args();
    data.prior = stored(status);
    data.recipe = null;
    data.inventory = null;
    data.authority.domain = 'raid';
    data.authority.recipeKnown = false;
    const result = prepareCraft(data);
    assert.deepEqual(result, { status: 'Replay', receipt: data.prior.receipt });
    assert.notEqual(result.receipt, data.prior.receipt);
  }
});

test('retries cannot bypass authentication and changed payload conflicts', () => {
  for (const [field, value] of [
    ['playerId', 'other'], ['recipeId', 'other'], ['recipeRevision', 'v2'],
    ['inventoryVersion', 6], ['destinationId', 'other'],
  ]) {
    const data = args();
    data.prior = stored('Committed');
    data.request[field] = value;
    if (field === 'playerId') {
      data.authority.authenticatedPlayerId = value;
      data.authority.inventoryOwnerId = value;
    }
    assert.deepEqual(prepareCraft(data), { status: 'Conflict', reason: 'IdempotencyPayloadMismatch' });
  }
  const data = args();
  data.prior = stored('Committed');
  data.authority.authenticatedPlayerId = 'other';
  assert.equal(prepareCraft(data).reason, 'Unauthorized');
});

test('uncertain operations remain pending and invalid stored receipts fail closed', () => {
  const data = args();
  data.prior = stored('Pending');
  assert.deepEqual(prepareCraft(data), { status: 'Pending', reason: 'OutcomeUncertain' });
  data.prior = stored('Committed');
  data.prior.receipt.idempotencyKey = 'other';
  assert.throws(() => prepareCraft(data), CraftingValidationError);
  data.prior = stored('Pending');
  data.prior.receipt = {};
  assert.throws(() => prepareCraft(data), CraftingValidationError);
});

test('policy failures propagate rather than becoming false rejections or commits', () => {
  const data = args();
  data.policies.canAcceptConversion = () => { throw new Error('inventory unavailable'); };
  assert.throws(() => prepareCraft(data), /inventory unavailable/);
});

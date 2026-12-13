import { CraftingValidationError, fail, freeze, id, integer, limitsValid, object, schema } from './validation.js';

export { CraftingValidationError };

function entries(value, label, limits) {
  if (!Array.isArray(value) || value.length === 0 || value.length > limits.maxRecipeEntries) fail(`${label} must be a non-empty bounded array`);
  const seen = new Set();
  return Array.from(value, entry => {
    object(entry, label, ['itemId', 'quantity']);
    id(entry.itemId, `${label}.itemId`, limits);
    integer(entry.quantity, `${label}.quantity`, 1);
    if (seen.has(entry.itemId)) fail(`${label} has duplicate item IDs`);
    seen.add(entry.itemId);
    return { itemId: entry.itemId, quantity: entry.quantity };
  });
}

export function validateRecipe(recipe, limits) {
  limitsValid(limits);
  object(recipe, 'recipe', ['schemaVersion', 'recipeId', 'revision', 'state', 'ruleRefs', 'inputs', 'outputs']);
  schema(recipe.schemaVersion, 'recipe');
  id(recipe.recipeId, 'recipeId', limits);
  id(recipe.revision, 'revision', limits);
  if (!['draft', 'active', 'retired'].includes(recipe.state)) fail('unsupported recipe state');
  if (!Array.isArray(recipe.ruleRefs) || recipe.ruleRefs.length > limits.maxRecipeEntries) fail('ruleRefs must be a bounded array');
  const rules = new Set();
  for (const ref of recipe.ruleRefs) {
    id(ref, 'ruleRef', limits);
    if (rules.has(ref)) fail('duplicate ruleRef');
    rules.add(ref);
  }
  return freeze({
    schemaVersion: recipe.schemaVersion, recipeId: recipe.recipeId, revision: recipe.revision,
    state: recipe.state, ruleRefs: [...recipe.ruleRefs],
    inputs: entries(recipe.inputs, 'inputs', limits), outputs: entries(recipe.outputs, 'outputs', limits),
  });
}

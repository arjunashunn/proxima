export const SCHEMA_VERSION = 1;

export class CraftingValidationError extends Error {
  constructor(message) {
    super(message);
    this.name = 'CraftingValidationError';
  }
}

export function fail(message) {
  throw new CraftingValidationError(message);
}

export function object(value, label, keys) {
  if (!value || typeof value !== 'object' || Array.isArray(value) ||
      ![Object.prototype, null].includes(Object.getPrototypeOf(value))) fail(`${label} must be a plain object`);
  const actual = Reflect.ownKeys(value);
  if (actual.some(key => typeof key !== 'string' || !keys.includes(key))) fail(`${label} has unsupported fields`);
  if (keys.some(key => !Object.hasOwn(value, key))) fail(`${label} is missing required fields`);
}

export function id(value, label, limits) {
  if (typeof value !== 'string' || value.length === 0 || value.length > limits.maxIdLength || value.trim() !== value) {
    fail(`${label} must be a bounded, non-empty identifier without surrounding whitespace`);
  }
}

export function integer(value, label, minimum) {
  if (!Number.isSafeInteger(value) || value < minimum) fail(`${label} must be a safe integer >= ${minimum}`);
}

export function limitsValid(limits) {
  object(limits, 'limits', ['maxIdLength', 'maxRecipeEntries']);
  integer(limits.maxIdLength, 'maxIdLength', 1);
  integer(limits.maxRecipeEntries, 'maxRecipeEntries', 1);
}

export function freeze(value) {
  if (value && typeof value === 'object' && !Object.isFrozen(value)) {
    for (const child of Object.values(value)) freeze(child);
    Object.freeze(value);
  }
  return value;
}

export function schema(value, label) {
  if (value !== SCHEMA_VERSION) fail(`${label} has unsupported schema version`);
}

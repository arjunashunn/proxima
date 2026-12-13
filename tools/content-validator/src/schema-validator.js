// Small JSON-schema-style validator. Supported keywords: type, enum, const, pattern,
// minLength, minimum, maximum, minItems, maxItems, items, properties, required,
// additionalProperties, $ref, extends (envelope merge). `x-ref` is collected, not enforced here.

function typeOf(v) {
  if (v === null) return 'null';
  if (Array.isArray(v)) return 'array';
  return typeof v;
}

function matchesType(v, t) {
  if (t === 'integer') return Number.isInteger(v);
  if (t === 'number') return typeof v === 'number' && Number.isFinite(v);
  return typeOf(v) === t;
}

export class SchemaSet {
  constructor(schemas) {
    this.schemas = schemas; // { 'common.json': {...}, ... }
  }

  resolve(ref, currentFile) {
    const [file, pointer = ''] = ref.split('#');
    const name = file || currentFile;
    let node = this.schemas[name];
    if (!node) throw new Error(`Unresolvable $ref: ${ref}`);
    for (const part of pointer.split('/').filter(Boolean)) {
      node = node?.[part];
      if (node === undefined) throw new Error(`Unresolvable $ref: ${ref}`);
    }
    return { node, file: name };
  }

  // Returns { errors: [{path, rule, message}], refs: [{path, family, id}] }
  validate(value, schema, file = 'common.json') {
    const errors = [];
    const refs = [];
    this.#walk(value, schema, file, '$', errors, refs);
    return { errors, refs };
  }

  #walk(value, schema, file, path, errors, refs) {
    if (schema.$ref) {
      const r = this.resolve(schema.$ref, file);
      this.#walk(value, r.node, r.file, path, errors, refs);
    }
    if (schema.extends) {
      const base = this.resolve(schema.extends, file).node;
      schema = {
        ...schema,
        required: [...(base.required ?? []), ...(schema.required ?? [])],
        properties: { ...(base.properties ?? {}), ...(schema.properties ?? {}) },
        type: schema.type ?? base.type ?? 'object',
      };
    }
    const err = (rule, message) => errors.push({ path, rule, message });

    if (schema.type && !matchesType(value, schema.type)) {
      err('type', `expected ${schema.type}, got ${typeOf(value)}`);
      return;
    }
    if (schema.const !== undefined && value !== schema.const) {
      err('const', `must equal ${JSON.stringify(schema.const)}`);
    }
    if (schema.enum && !schema.enum.includes(value)) {
      err('enum', `must be one of ${schema.enum.join(', ')}`);
    }
    if (typeof value === 'string') {
      if (schema.pattern && !new RegExp(schema.pattern).test(value)) err('pattern', `does not match ${schema.pattern}`);
      if (schema.minLength !== undefined && value.length < schema.minLength) err('minLength', `shorter than ${schema.minLength}`);
      if (schema['x-ref']) refs.push({ path, family: schema['x-ref'], id: value });
    }
    if (typeof value === 'number') {
      if (schema.minimum !== undefined && value < schema.minimum) err('minimum', `below ${schema.minimum}`);
      if (schema.maximum !== undefined && value > schema.maximum) err('maximum', `above ${schema.maximum}`);
    }
    if (Array.isArray(value)) {
      if (schema.minItems !== undefined && value.length < schema.minItems) err('minItems', `fewer than ${schema.minItems} items`);
      if (schema.maxItems !== undefined && value.length > schema.maxItems) err('maxItems', `more than ${schema.maxItems} items`);
      if (schema.items) value.forEach((v, i) => this.#walk(v, schema.items, file, `${path}[${i}]`, errors, refs));
    }
    if (typeOf(value) === 'object') {
      for (const key of schema.required ?? []) {
        if (!Object.hasOwn(value, key)) errors.push({ path: `${path}.${key}`, rule: 'required', message: 'missing required field' });
      }
      const props = schema.properties ?? {};
      for (const [key, v] of Object.entries(value)) {
        if (Object.hasOwn(props, key)) this.#walk(v, props[key], file, `${path}.${key}`, errors, refs);
        else if (schema.additionalProperties === false) errors.push({ path: `${path}.${key}`, rule: 'additionalProperties', message: 'unknown field' });
      }
    }
  }
}

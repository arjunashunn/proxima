import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join, relative, dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { SchemaSet } from './schema-validator.js';

const SCHEMA_DIR = join(dirname(fileURLToPath(import.meta.url)), '..', 'schemas');
export const TEST_NAMESPACE = 'testfixture';

export function loadSchemas(dir = SCHEMA_DIR) {
  const schemas = {};
  for (const f of readdirSync(dir)) {
    if (f.endsWith('.json')) schemas[f] = JSON.parse(readFileSync(join(dir, f), 'utf8'));
  }
  return new SchemaSet(schemas);
}

// Stable IDs are opaque: parse only to read family/namespace, never to derive meaning from the key.
export function parseStableId(id) {
  const m = /^proxima\.([a-z]+)\.([a-z0-9_]+)\.([a-z0-9_]+)$/.exec(String(id));
  return m ? { family: m[1], namespace: m[2], key: m[3] } : null;
}

function schemaMajor(version) {
  const m = /^(\d+)\.\d+$/.exec(String(version));
  return m ? Number(m[1]) : null;
}

const finding = (severity, rule, file, id, path, message) => ({ severity, rule, file, stable_id: id ?? null, path, message });

// records: [{ file, record }] -> { errors, warnings }
export function validateRecords(entries, schemaSet = loadSchemas()) {
  const findings = [];
  const valid = []; // entries that passed structural validation
  const byId = new Map();

  for (const { file, record } of entries) {
    const id = record?.stable_id;
    const add = (rule, path, message, severity = 'error') => findings.push(finding(severity, rule, file, id, path, message));

    if (record === null || typeof record !== 'object' || Array.isArray(record)) {
      add('type', '$', 'record must be an object');
      continue;
    }
    const schemaFile = `${record.family}.json`;
    if (typeof record.family !== 'string' || record.family === 'common' || !(schemaFile in schemaSet.schemas)) {
      add('family.unknown', '$.family', `unknown family ${JSON.stringify(record.family)}`);
      continue;
    }
    const schema = schemaSet.schemas[schemaFile];
    // Fail closed: unknown or missing schema versions are never validated best-effort.
    if (schemaMajor(record.schema_version) !== schema.supported_schema_major) {
      add('schema_version.unsupported', '$.schema_version',
        `schema_version ${JSON.stringify(record.schema_version)} not supported (supported major: ${schema.supported_schema_major})`);
      continue;
    }

    const { errors, refs } = schemaSet.validate(record, schema, schemaFile);
    errors.forEach((e) => add(`schema.${e.rule}`, e.path, e.message));

    const parsed = parseStableId(id);
    if (parsed) {
      if (parsed.family !== record.family) add('id.family_mismatch', '$.stable_id', `ID family ${parsed.family} != record family ${record.family}`);
      const testOnly = record.provenance?.test_only === true;
      if (testOnly !== (parsed.namespace === TEST_NAMESPACE)) {
        add('id.test_namespace', '$.stable_id', `test-only records must (and only they may) use namespace "${TEST_NAMESPACE}"`);
      }
    }

    if (record.superseded_by !== undefined) {
      refs.push({ path: '$.superseded_by', family: record.family, id: record.superseded_by });
      if (record.superseded_by === id) add('supersession.self', '$.superseded_by', 'record cannot supersede itself');
    }
    if (record.lifecycle_state === 'retired' || record.lifecycle_state === 'deprecated') {
      // supersession is optional; retired IDs are tracked so they cannot be reused
    }
    if (record.family === 'weapon' && record.no_attachment_support === true && record.attachment_slots?.length) {
      add('weapon.attachment_conflict', '$.no_attachment_support', 'no_attachment_support conflicts with attachment_slots');
    }

    if (typeof id === 'string') {
      if (!byId.has(id)) byId.set(id, []);
      byId.get(id).push({ file, record });
    }
    if (errors.length === 0) valid.push({ file, record, refs });
  }

  for (const [id, list] of byId) {
    if (list.length > 1) {
      for (const { file } of list) {
        findings.push(finding('error', 'id.duplicate', file, id, '$.stable_id',
          `duplicate stable_id also defined in: ${list.map((l) => l.file).filter((f) => f !== file).join(', ') || file}`));
      }
    }
  }

  const unique = (id) => (byId.get(id)?.length === 1 ? byId.get(id)[0].record : null);
  for (const { file, record, refs } of valid) {
    const add = (sev, rule, path, message) => findings.push(finding(sev, rule, file, record.stable_id, path, message));
    for (const ref of refs) {
      const parsed = parseStableId(ref.id);
      if (parsed && parsed.family !== ref.family) {
        add('error', 'ref.family_mismatch', ref.path, `${ref.id} is ${parsed.family}, expected ${ref.family}`);
        continue;
      }
      if (byId.get(ref.id)?.length > 1) continue; // already reported as duplicate
      const target = unique(ref.id);
      if (!target) {
        add('error', 'ref.unresolved', ref.path, `${ref.id} does not resolve to any definition`);
        continue;
      }
      if (target.family !== ref.family) {
        add('error', 'ref.family_mismatch', ref.path, `${ref.id} is defined as ${target.family}, expected ${ref.family}`);
        continue;
      }
      if (target.lifecycle_state === 'retired' || target.lifecycle_state === 'rejected') {
        add('error', 'ref.dead_target', ref.path, `${ref.id} is ${target.lifecycle_state}`);
      } else if (target.lifecycle_state === 'deprecated' && ref.path !== '$.superseded_by') {
        add('warning', 'ref.deprecated_target', ref.path, `${ref.id} is deprecated`);
      } else if (record.lifecycle_state === 'approved' && ['proposed', 'review'].includes(target.lifecycle_state)) {
        add('error', 'ref.unapproved_target', ref.path, `approved record references ${target.lifecycle_state} ${ref.id}`);
      }
      if (target.provenance?.test_only && !record.provenance?.test_only) {
        add('error', 'ref.test_only_leak', ref.path, `non-test record references test-only ${ref.id}`);
      }
    }
    if (record.family === 'attachment') {
      for (const w of record.compatible_weapon_refs ?? []) {
        const weapon = unique(w);
        if (weapon && weapon.no_attachment_support !== true &&
            (weapon.attachment_slots === undefined || Array.isArray(weapon.attachment_slots)) &&
            !(weapon.attachment_slots ?? []).includes(record.slot)) {
          add('error', 'attachment.slot_unsupported', '$.slot', `weapon ${w} does not declare slot ${record.slot}`);
        } else if (weapon && weapon.no_attachment_support === true) {
          add('error', 'attachment.slot_unsupported', '$.compatible_weapon_refs', `weapon ${w} declares no attachment support`);
        }
      }
    }
  }

  const order = { error: 0, warning: 1 };
  findings.sort((a, b) => order[a.severity] - order[b.severity] || a.file.localeCompare(b.file));
  return {
    errors: findings.filter((f) => f.severity === 'error'),
    warnings: findings.filter((f) => f.severity === 'warning'),
  };
}

function* walkJson(dir) {
  for (const name of readdirSync(dir).sort()) {
    const p = join(dir, name);
    if (statSync(p).isDirectory()) yield* walkJson(p);
    else if (name.endsWith('.json')) yield p;
  }
}

// A file holds one record object or an array of records.
export function loadDirectory(dir) {
  const root = resolve(dir);
  const entries = [];
  const loadErrors = [];
  for (const p of walkJson(root)) {
    const file = relative(root, p).replaceAll('\\', '/');
    let data;
    try {
      data = JSON.parse(readFileSync(p, 'utf8'));
    } catch (e) {
      loadErrors.push(finding('error', 'file.parse', file, null, '$', `invalid JSON: ${e.message}`));
      continue;
    }
    for (const record of Array.isArray(data) ? data : [data]) entries.push({ file, record });
  }
  return { entries, loadErrors };
}

export function validateDirectory(dir, schemaSet = loadSchemas()) {
  const { entries, loadErrors } = loadDirectory(dir);
  const result = validateRecords(entries, schemaSet);
  const errors = [...loadErrors, ...result.errors];
  if (entries.length === 0 && loadErrors.length === 0) {
    errors.push(finding('error', 'dir.empty', '.', null, '$', 'no content definitions found'));
  }
  return { errors, warnings: result.warnings, recordCount: entries.length };
}

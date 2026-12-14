# Content Validator

Engine-independent, zero-dependency (Node.js ESM) validator for content definitions described in `docs/pipeline/CONTENT_DEFINITIONS_FOUNDATION.md`.

```
node bin/validate.js <directory> [--json] [--strict]
node bin/validate-shipboard-catalog.js <catalog.json>
node --test
```

Exit codes: `0` clean, `1` errors (or warnings with `--strict`), `2` usage error.
Only `--json` and `--strict` are accepted options; unknown or duplicate options are usage errors.
Use `--` before a directory whose name begins with `-`.
Each `.json` file holds one record or an array of records; directories are walked recursively.

## Rules
- **Stable IDs** `proxima.<family>.<namespace>.<key>` (lowercase `[a-z0-9_]`). Syntax is *provisional* (the foundation doc leaves it TBD). Family must match the record's `family`; IDs are never reused (duplicates are errors).
- **Schema versioning** `schema_version` is `major.minor`; each family schema declares `supported_schema_major`. Unknown/missing versions fail closed (`schema_version.unsupported`) and the record is not validated further. Nothing is defaulted.
- **Schemas** (`schemas/`) use a small JSON-schema subset (see `src/schema-validator.js`); `x-ref` marks fields that reference another family.
- **Referential integrity** unresolved refs, wrong-family refs, refs to retired/rejected targets (error), deprecated targets (warning), approved records referencing proposed/review targets, attachment slot vs. weapon slots.
- **Test-only** records set `provenance.test_only: true` and use namespace `testfixture`; they may not be referenced by non-test records.

Schemas contain structure only: no balance numbers, damage, drop rates, or counts. Fixtures live in `content/_fixtures/` and are test-only.

`validate-shipboard-catalog.js` additionally validates the versioned shipboard
catalog against layouts and checks the catalog-local icon manifest's item
references, proposed keys/packages, source hashes, PNG dimensions/RGBA
encoding, and transparent alpha coverage. It does not import, cook, or approve
assets for runtime use. It also checks the separately versioned local security
probation and player-health policies, including their exact versioned catalog
bindings; this does not prove service enforcement or runtime behavior.

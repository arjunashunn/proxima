# Settlement service

Engine-independent raid-result settlement (ports and adapters). Zero dependencies; Node ESM; `node --test`.
Design basis: `docs/backend/PERSISTENCE_FOUNDATION.md` §3–4 and `BACKEND_ARCHITECTURE.md` §4.4. Not production-ready.

- **Ports:** store (transactional), clock, id generator, authenticator. Only an in-memory adapter exists;
  PostgreSQL/Redis/cloud are unapproved candidates and intentionally not used.
- **Only the settlement service writes inventory.** Dedicated servers submit immutable result proposals.
- **Idempotency:** same key + same payload returns the original receipt; same key + different payload, or a second
  key for the same raid instance and account, is rejected (`CONFLICTING_RESULT` / `DUPLICATE_RESULT`) and
  conflicting evidence is quarantined.
- **Fail closed:** unknown `schema_version` (supported: `1`), unauthenticated, untrusted, wrong-permission, or
  identity-mismatched submitters are rejected before any write other than an audit entry.
- **Reconciliation:** `reconcile()` returns a deterministic, sorted report with a digest, flagging unresolved
  states, missing/mismatched grants and items not backed by a committed settlement.
- **Audit:** append-only, hash-chained entries; credentials are never logged.

Credentials/principals are supplied by an Identity adapter (a static test authenticator is included); no secrets are stored here.

# Proxima Faction Standing

Engine-independent, deterministic standing rules as an ES module with no
third-party runtime dependencies. The package implements a narrow domain kernel based on
`docs/design/FACTION_STANDING_FOUNDATION.md`; it does not approve any faction,
content, standing scale, subject scope, or gameplay tuning.

## Run focused tests

Requires Node.js 26 or newer. From this directory:

```powershell
node --test
```

## Implemented domain behavior

- Validates stable target references, approval status, target lifecycle,
  content version, rule version, source type, eligible outcomes, settlement
  requirements, and player-readable rule/access reasons.
- Pins each state to its approved target identity and scope references; changing
  either requires an external, reviewed state migration.
- Requires source facts to be finalized, versioned, and explicitly tied to a
  producer namespace, immutable source event ID, subject, target, outcome,
  evidence reference, and occurrence time.
- Applies versioned effects within the subject/target bounds supplied by the
  caller, records immutable ledger entries, increments a committed revision,
  and records rejected or pending receipts without changing standing.
- Deduplicates by producer namespace, source event ID, subject, target, and
  effect. Exact retries return their prior receipt; reusing the key with a
  different fact or rule payload raises `IdempotencyConflictError`.
- Keeps raid-dependent effects pending until an explicit terminal settlement
  is confirmed or rejected. A pending receipt does not change standing.
- Derives committed snapshots and evaluates an inclusive min/max standing
  predicate. This is not a complete authorization decision: the action owner
  must check all other conditions and revalidate at its own commit boundary.

## Authority and production boundary

`SqliteStandingAuthority` (import from `src/local-development/sqlite-authority.js`)
is a **local-development** authority around the kernel; the kernel entry point
does not import SQLite.
Supply a database filename and a mandatory synchronous `verifyEvidence` function.
The verifier receives an evidence handle and must authenticate the producer and
resolve trusted `{ fact, rule, target, settlement }` inputs, including terminal
raid settlement, from their real owning sources. It must throw or return no
result for untrusted evidence. It must not merely echo player-supplied values.
There is deliberately no built-in verifier, fake authentication, source adapter,
or approved game content. `initialize` is a trusted administrative operation;
do not expose it or `apply` directly to a client. Only trusted server code may
choose initialization values and access requirements.

The authority stores each complete state (including receipts and ledger entries)
in SQLite. An immediate write transaction atomically serializes initialization,
idempotency checks, revisions, receipts and ledger updates across connections
and processes. Reopening the same database preserves all of them. `read`,
`snapshot`, and `evaluateAccess` expose committed local state; the access
predicate is not a complete authorization decision. Call `close` when finished.
The verifier runs before the transaction: the integration must ensure its
resolved facts and rule versions are immutable and settlement decisions final.
Database files and backups must be protected against untrusted modification.

This local store is not a production persistence approval or a distributed
service, transactional outbox, or cross-system transaction. Multi-target effects
are deliberately not implemented atomically; do not enable them until
cross-target transaction or reconciliation semantics are approved.

Rules and access requirements are passed in by their caller and validated per
operation. No production rule catalog, faction roster, source adapter,
network endpoint, identity binding, admin correction workflow, storage schema,
retention/privacy policy, telemetry, load benchmark, or recovery integration
is included. Access to retired targets is unavailable; target retirement
migrations and player-facing replacement routes remain external decisions.

## Unresolved design and release gates

The foundation marks subject scope, approved identities, source and raid-result
contracts, outcome eligibility, initial standing, bounds, bands, access
requirements, repair routes, performance budgets, privacy/retention, rule
rollout, persistence/recovery, and cross-system authorization as unresolved.
This package supplies no answers or fabricated production defaults for them.
It has focused domain and local SQLite tests only; game integration, multiplayer, performance,
static-analysis, security/exploit, load, telemetry, accessibility, content,
and regression gates remain outstanding. It is not a beta-completion claim.

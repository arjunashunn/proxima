# Proxima Faction Standing

Engine-independent, deterministic standing rules as an ES module with no
runtime dependencies. The package implements a narrow domain kernel based on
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

These are deterministic in-process domain functions, **not** an authoritative
service, authentication system, or durable ledger. Callers must only supply
facts already authenticated and validated by their owning source; this package
cannot establish producer identity, prove evidence references, or verify raid
settlement. A client must never invoke this kernel as authority or submit its
own standing fact. Do not serialize these returned state objects as a
production persistence strategy.

The immutable return value models one subject/target transition in one process.
It does not provide durable idempotency, crash recovery, concurrent-write
serialization, per-subject/target sequencing across workers, transaction
atomicity between deduplication and ledger/snapshot writes, or outbox/replay
reconciliation. Those require a Persistence-approved store and transaction or
recoverable state-machine contract. Multi-target effects are deliberately not
implemented atomically; do not enable them until cross-target transaction or
reconciliation semantics are approved.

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
It has focused domain unit tests only; integration, multiplayer, performance,
static-analysis, security/exploit, load, telemetry, accessibility, content,
and regression gates remain outstanding. It is not a beta-completion claim.

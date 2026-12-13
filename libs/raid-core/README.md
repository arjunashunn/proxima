# Proxima Raid Core

Engine-independent, deterministic raid domain logic for Proxima, implemented as an ES module with no runtime dependencies. The package models the initial contracts in the raid, inventory, loot, combat, and weapon foundation documents; it does not depend on Unreal Engine.

## Run tests

Requires Node.js 26 or newer. From this directory:

```powershell
node --test
```

## Modules

- `raid.js`: extraction attempt transitions, raid lifecycle transitions, and immutable version-1 raid-result construction with idempotent replay checks.
- `inventory.js`: versioned item/container records and immutable whole-item transfers with authorization/capacity policies and provenance history.
- `loot.js`: exclusive, expiring reservations and inventory-confirmed claims.
- `combat.js`: server-authorized damage transactions, replay de-duplication, and terminal elimination (no downed state).
- `weapons.js`: discrete fire requests, cadence and ammunition checks, reload reservations/commit/cancel, and terminal disable.

## Contract notes

State transitions return new frozen values; callers retain the returned state. These functions are domain primitives, not an authentication, networking, persistence, or concurrency layer. An authoritative server adapter must supply validated server context and serialize writes.

Schema version `1` is the only supported version. Any other version fails closed. Balance-sensitive durations, cadence, item fit, inventory capacity, and initial health/ammunition are supplied by the caller; this package defines no production tuning. Weapon reload reservation/commit receipts model the Inventory boundary and do not mutate a canonical account reserve. Loot is consumed only after a matching successful inventory receipt. Raid results are immutable and same-key/different-payload retries are rejected.

The provisional bridge in `services/settlement` translates `buildRaidResult` output and a
caller-supplied trusted identity binding and loot snapshot into a settlement proposal.
Raid-core's result is not itself a settlement payload or evidence of authorization; see
the settlement README for supported outcomes, snapshot binding, and limitations.

Numeric values in `test/` are explicitly test-only fixtures, not balance recommendations. The package contains original Proxima domain logic and no third-party runtime dependency.

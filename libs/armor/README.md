# Proxima Armor

Engine-independent authoritative armor equipment, protection, and durability primitives for Proxima. This package implements the `ARMOR_FOUNDATION.md` boundaries without selecting a weapon, armor catalog, damage formula, hitbox, durability rate, or production tuning.

## Run

Requires Node.js 26 or newer.

```powershell
cd libs/armor
node --test
node ./bench/armor.bench.js
```

## Ownership

- **Armor** owns equipment-slot compatibility state, protection proposals, durability state, and idempotent equipment/wear receipts.
- **Inventory** owns canonical item location and transfer receipts. Armor location mutations require a matching accepted Inventory receipt supplied by the caller.
- **Combat** owns hit acceptance, health, elimination, mitigation ordering, and final damage. Armor never mutates health or elimination.
- **Raid** owns active/terminal ordering and settlement.

## API

- `createArmorState`, `createArmorItem`
- `equipArmorItem`, `unequipArmorItem`, `swapArmorItems`
- `resolveArmorProtection`, `commitArmorWear`, `applyArmorCombatEffect`

The caller must inject server-owned item definitions, slot definitions, hit-region mappings, authorization/capacity functions, Inventory receipt verification, trusted Combat effect verification, and any approved protection/wear policies. `resolveArmorProtection` does not trust request-supplied hit flags or hit regions; its `verifyCombatEffect` adapter must independently validate a versioned Combat effect and return its exact transaction/effect, raid, target, and canonical hit-region identities. Do not adapt Combat evidence v1 into armor evidence: v1 `damage` is already the health debit, not raw damage. A v2 evidence/custody encoding has not been adopted; any future adapter needs independently authenticated hit-region and raw-damage evidence, exact ammo/effect and target/custody binding, plus approved policy/catalog identities. A digest alone is not authentication. Missing rules reject or quarantine the operation; the package provides no default armor behavior.

Schema version `1` is the only supported armor schema. State and proposals are deeply frozen. Replayed idempotency keys return the original result; changed payloads are rejected. Durability has a monotonic per-item revision; one exact Combat effect cannot resolve or wear the same armor twice in the in-memory domain state.

`applyArmorCombatEffect` is an unconnected pure candidate transition, not proof of trust, durability, or a completed Combat integration. It returns an immutable armor postimage and a receipt with pre/post revision and SHA-256 digests, mitigation, policy versions, and wear. Only wire it after the Combat owner has v2 evidence and same-database armor custody verification; persist its postimage/receipt in the *same* durable transaction as health and death, or do not claim the effect committed. No remote validation or await may occur under that transaction. The separate proposal and `commitArmorWear` functions are domain primitives and are not an atomic Combat commit.

## Approved mode boundaries

The no-mitigation first-guard policy is represented explicitly as:

```js
{ mode: 'NoMitigation', policyVersion: '<server-approved-version>' }
```

It produces a bounded zero-mitigation proposal and no wear. An approved mitigation implementation must be injected, including `resolveMitigation` and `maxMitigationValue`. Approved durability requires `wearPolicy.mode === 'ApprovedDurability'`, `resolveWear`, and `verifyWearProposal`.

## Integration gaps

- There is no cross-repository Inventory implementation binding in this package. An authoritative adapter must verify real Inventory receipts instead of the test injection.
- There is no durable local armor store or server transport in this package yet; the domain's frozen state and postimage receipt are not persistence.
- The current Combat ledger is v1 and has no canonical hit-region or raw-hit damage evidence; its accepted damage is already the health debit. Historical v1 records and digests must remain unchanged.
- The current state is participant-owned. Guard/civilian armor requires target-kind-aware, independently verified encounter custody rather than assuming a participant/account owner.
- Native accepted-shot/hitscan data is volatile, while native health, death, and healing use in-memory floating-point mutations with no atomic veto/commit boundary. None is trusted durable service evidence or a safe-integer damage source.
- Hit-region and slot mappings are caller-supplied; no engine or catalog mapping is approved here.
- Mitigation must use deterministic safe-integer units and an explicitly approved float↔integer conversion/rounding policy; armor balance and catalog values remain intentionally absent.
- Combat does not yet call `applyArmorCombatEffect` or atomically serialize damage/healing order and its armor postimage with health and death; a separate `resolveArmorProtection` then `commitArmorWear` call is not a durable Combat integration.
- Local-player-store projection-proof and recovery reconstruction do not yet bind armor postimages or their high-water revisions.
- Raid snapshot freeze, extraction/loss settlement, reconnect reconstruction, persistence, networking, multiplayer, and exploit review remain required integration work.
- No claim of beta readiness is made.

Numeric values in tests and benchmarks are test-only fixtures and are not gameplay balance recommendations.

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
- `resolveArmorProtection`, `commitArmorWear`

The caller must inject server-owned item definitions, slot definitions, hit-region mappings, authorization/capacity functions, Inventory receipt verification, and any approved protection/wear policies. Missing rules reject or quarantine the operation; the package provides no default armor behavior.

Schema version `1` is the only supported armor schema. State and proposals are deeply frozen. Replayed idempotency keys return the original result; changed payloads are rejected.

## Approved mode boundaries

The no-mitigation first-guard policy is represented explicitly as:

```js
{ mode: 'NoMitigation', policyVersion: '<server-approved-version>' }
```

It produces a bounded zero-mitigation proposal and no wear. An approved mitigation implementation must be injected, including `resolveMitigation` and `maxMitigationValue`. Approved durability requires `wearPolicy.mode === 'ApprovedDurability'`, `resolveWear`, and `verifyWearProposal`.

## Integration gaps

- There is no cross-repository Inventory implementation binding in this package. An authoritative adapter must verify real Inventory receipts instead of the test injection.
- Hit-region and slot mappings are caller-supplied; no engine or catalog mapping is approved here.
- Numeric mitigation, armor values, penetration, rounding, wear, and destruction thresholds are intentionally absent.
- Combat does not currently call `resolveArmorProtection` or `commitArmorWear`; that integration is not implemented here.
- Raid snapshot freeze, extraction/loss settlement, reconnect reconstruction, persistence, networking, multiplayer, and exploit review remain required integration work.
- No claim of beta readiness is made.

Numeric values in tests and benchmarks are test-only fixtures and are not gameplay balance recommendations.

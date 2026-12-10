# Weapon Attachments Foundation

**Status:** Proposed first-raid boundary; documentation only, not implemented or approved  
**Scope:** Attachment definitions, compatibility, versioned weapon configurations, derived stats, and loadout validation  
**Basis:** [Swarm master prompt](../../.github/SWARM_MASTER_PROMPT.md), [Systems Design Bible](../../.github/prompt_library/002_SYSTEMS_DESIGN_BIBLE.md), [Swarm baseline](../architecture/SWARM_BASELINE.md), and [Weapons foundation](WEAPONS_FOUNDATION.md)

## 1. Purpose and player experience

Attachments are optional, understandable configuration choices that change a weapon's handling or another explicitly approved characteristic. A player should be able to compare a valid configuration with the unmodified weapon, understand its tradeoffs before committing, and take a viable loadout without assembling a particular build. Attachment availability must not be a prerequisite for using a weapon or completing the one-guard first raid.

This subsystem defines which attachments can be configured on which weapon definitions, how a complete configuration is versioned and validated, and how its derived stats are supplied to Weapons. It does not own weapon actions, item ownership, or durable state.

**First-raid scope:** support a valid empty attachment configuration and establish the validation and effective-configuration contract. A small optional attachment choice may be included only if product, Weapons, and Content/Balance approve content and demonstrate that both attached and unattached configurations remain viable. If no such choice is approved, the first raid ships without attachment content; the contract does not require a catalog.

### Player experience goals

- Explain an attachment's effect and tradeoff in player-facing terms before loadout confirmation.
- Preserve a useful default: no attachment is a complete, valid configuration wherever the weapon definition allows it.
- Make configuration failures actionable, rather than silently removing, substituting, or reinterpreting attachments.
- Keep choices legible and bounded; no hidden stacking rules or mandatory combinations.

### User stories

1. As a player, I can see whether an attachment is compatible with my selected weapon and why a choice is invalid.
2. As a player, I can use a valid weapon configuration without any attachments.
3. As a player, I can compare the approved effects and costs of an optional attachment before confirming my loadout.
4. As a player, I receive the server-confirmed configuration or a clear rejection if my submitted loadout is stale or invalid.

## 2. Ownership and boundaries

| Owner | Owns | Does not own |
|---|---|---|
| Weapon Attachments (#10) | Attachment definition contract; slot and compatibility rules; configuration composition and version identity; deterministic derived-stat calculation; validation of attachment sets against weapon definitions; configuration explanation metadata. | Weapon state transitions, firing, reload, recoil implementation, shot cadence, hit results, or damage. |
| Weapons (#09) | Weapon definitions' base-stat meanings and action behavior; consuming a validated effective configuration; rejecting use if the required configuration is absent or invalid. | Attachment catalogs, slot compatibility, or attachment stat calculation. |
| Content Definitions and Balance (#44) | Versioned authored definitions, approved ranges, balance review, identifiers, and content validation pipeline. | Runtime authorization of a player's loadout. |
| Inventory (#11) | Item identity, possession, equipment ownership, and inventory/container operations. | Attachment compatibility, stat calculation, or configuration persistence. |
| Persistence (#27) | Durable storage and migration of approved player/account state. | Attachment runtime rules or inventory ownership semantics. |
| Networking (#30) | Transport, replication, relevancy, and request delivery contracts. | Configuration validity or gameplay authority. |

Attachment validation may consume authoritative weapon and item references supplied by their owners. It cannot grant possession, transfer an item, save a loadout, or change a weapon's firing behavior. Weapons and Inventory consumers must not independently recreate compatibility or stat-modifier rules.

## 3. Configuration lifecycle

Configuration editing is proposed as a pre-raid operation only. Mid-raid installation, removal, or reconfiguration is not required for the first raid.

```mermaid
stateDiagram-v2
    [*] --> Draft
    Draft --> Validated: server validates complete set
    Draft --> Rejected: invalid definition, slot, or compatibility
    Rejected --> Draft: player changes selection
    Validated --> Confirmed: loadout accepted for a content version
    Confirmed --> Stale: referenced content version unavailable
    Stale --> Draft: refresh and revalidate
    Confirmed --> [*]: configuration consumed by raid setup
```

Validation operates on a complete configuration, not a series of client-trusted stat edits. A valid configuration is immutable for its content version. Editing creates a new draft and requires full revalidation. Confirmation binds the configuration to the weapon definition and attachment-definition versions used to compute it. At raid setup, the server rechecks the confirmed configuration against its active, supported content version. It must reject an unsupported or stale configuration explicitly; silent fallback is forbidden.

**Empty set:** an empty attachment set is valid when the weapon definition permits no attachments. If that definition requires a slot or component, this exception must be explicit in its authored schema; no such requirement is assumed for the first raid.

## 4. Data and derived-stat contract

These are logical records, not approved serialized schemas, Unreal classes, or APIs.

| Record | Owner | Minimum conceptual fields |
|---|---|---|
| Attachment definition | Content/Balance authors; Attachment system interprets | Stable definition ID and version; compatible weapon/slot constraints; permitted modifier declarations; player-facing description of effect and tradeoff. Values and catalog are **TBD**. |
| Weapon compatibility definition | Weapons defines base weapon identity and stat semantics; Attachment system owns compatibility evaluation | Weapon definition ID/version; permitted attachment slot identifiers and constraints; base-stat identifiers and units needed for composition. Exact schema is **TBD**. |
| Draft configuration | Attachment system | Weapon definition/version; selected attachment definition IDs/versions by slot; draft revision. |
| Validated configuration | Attachment system | Configuration revision/identity; weapon definition/version; selected attachment IDs/versions and slots; rules/content version; derived-stat result; validation status. |
| Effective configuration | Attachment system produces; Weapons consumes | Immutable validated configuration reference/version and the effective stats required by Weapons. No client-supplied result is authoritative. |

### Deterministic derivation

For a given weapon definition, attachment set, and rules/content version, derivation must produce the same result on every authoritative server. The Attachment system owns a documented, deterministic composition order and validation of permitted modifiers. It must define how modifiers interact, how conflicts are handled, and how final values are bounded before any modifier content is approved. No stacking order, formula, numeric value, modifier family, or balance range is approved here; these are **TBD** with Weapons and Content/Balance.

Only stats with an agreed meaning, unit, legal range, and consumer may be modified. Weapons owns the meaning and use of weapon action stats; Attachment owns applying approved modifiers to those stats. Combat and Ballistics must review any proposed modifier that changes their outcomes, and this document grants no authority to alter hit adjudication, damage, or ballistic simulation.

Every effective result is tied to exact definition and rule versions. It is not recalculated from client-provided totals during play. Unknown versions, duplicate slot assignments, prohibited combinations, invalid ranges, or ambiguous modifiers make the entire configuration invalid; no partial application or implicit default is allowed.

## 5. Equip and loadout validation

Attachment validation answers whether a proposed attachment set is a legal configuration for a particular weapon definition. It does not establish that the player owns those items or is allowed to equip that weapon.

At loadout confirmation and raid admission, the responsible authority composes the following checks:

1. Inventory confirms the player has the referenced weapon and attachment instances and that they are eligible for the requested loadout. Inventory owns possession and equipment ownership.
2. Attachment validates the complete set against the weapon definition: known versions, allowed slot identifiers, compatible attachment definitions, slot cardinality, duplicate restrictions, mutually exclusive constraints, and modifier bounds.
3. Weapons confirms the weapon definition is usable and consumes the resulting effective-configuration reference. Weapons retains authority over weapon runtime state and actions.
4. Raid setup accepts only the confirmed, supported configuration version for the raid's content version. Raid lifecycle owns admission and terminal transitions.

The precise loadout transaction and cross-owner API are **TBD**. Until an atomic or otherwise safe confirmation contract is agreed, consumers must not assume a configuration was equipped just because a client previewed it. A failure at any validation step rejects the complete loadout change without partial installation or item loss.

## 6. Network model

The server validates and confirms configurations. A client may construct a local preview from published definitions for responsiveness, but preview compatibility, computed stats, ownership, and confirmation are advisory only. The client submits attachment selections and version references—not derived stats or claims of ownership. The server verifies all references and obtains authoritative ownership decisions from Inventory.

Configuration confirmation returns an authoritative configuration identity/version or an actionable rejection. Stale, duplicate, malformed, unauthorized, or unsupported requests cannot mutate the accepted loadout. Configuration replication is limited to data required by the owner and approved consumers; private inventory details are not broadcast. Which effective fields are visible to other players is **TBD** with Weapons, UX, and Networking. A client display or replicated cosmetic does not authorize an attachment effect.

## 7. Persistence and raid lifecycle

This specification defines no attachment persistence format, storage transaction, migration, or account-level ownership rule. Inventory owns item possession and inventory persistence boundaries; Persistence owns durable schema and migration. A saved loadout, if later introduced, is a reference to a versioned configuration selection, not an independent source of ownership or derived stats, and requires review by those owners.

For the first raid, the server needs only the validated effective configuration associated with the active weapon/loadout for the lifetime and scope agreed by Weapons and Raid. Raid result settlement and retention of weapons or attachments after extraction, elimination, disconnect, or server failure are outside this subsystem and remain with Inventory, Persistence, and Raid. No attachment item is created, consumed, granted, or durably changed by validation.

## 8. First-raid exclusions and later decisions

The following are explicitly deferred unless a later milestone approves them:

- A broad attachment catalog, named product-like designs, rarity tiers, collection goals, or numerical balance values.
- In-raid attachment editing, field installation, repair, durability, breakage, or attachment-specific loot behavior.
- Crafting, unlocks, progression gates, vendors, market pricing, trading, insurance, and monetization.
- Player-authored builds, saved presets, sharing, recommendations, or build scoring.
- Complex dependency trees, multi-part assemblies, hidden bonuses, randomized rolls, and set bonuses.
- Attachment-specific animation, audio, art assets, UI implementation, or accessibility behavior beyond the contract for clear descriptions.
- Client-authoritative stat calculation, dynamic live mutation during a raid, or cross-raid balance hot-swapping without content-version review.

None of these features is required to make the one-guard raid playable. Adding any later requires an explicit milestone and review of affected ownership boundaries.

## 9. Balance and performance

Attachment catalog, slot count, modifier types, values, ranges, acquisition, and availability are all **TBD**. No balance value or game-specific attachment design is implied.

Balance review must compare each optional attachment configuration with the valid unattached baseline in the actual first-raid encounter and avoidance route. The choice should support different preferences or circumstances rather than dominate them. An attachment must not be required to defeat or avoid the guard, survive a mandatory encounter, or extract. A configuration that is strictly superior across the approved use cases should be revised or excluded.

Before implementation acceptance, Performance and QA must define workload and budgets. Measure configuration validation and derivation time, memory per effective configuration, cache/version behavior, and loadout-confirmation latency at the approved configuration count and concurrent-player load. Report reproducible measurements with build, content version, workload, hardware, and percentile/peak data. Numeric budgets are **TBD**; no catalog scale or performance claim is approved here.

## 10. Edge cases and abuse cases

- **Unknown or stale definition version:** reject and request refresh/reselection; do not silently substitute current data.
- **Attachment incompatible with weapon or slot:** reject the complete configuration and identify the conflicting selection.
- **Duplicate, missing, or multiply occupied slots:** reject unless the versioned weapon definition explicitly permits the arrangement.
- **Invalid or out-of-range modifier / conflicting modifiers:** reject configuration; do not clamp silently, choose arbitrary order, or apply a subset.
- **Client submits forged derived stats or compatibility result:** ignore the claim and recompute from authoritative definitions.
- **Client references an attachment it does not own:** Inventory's authoritative check rejects confirmation; Attachment validation does not grant possession.
- **Definitions update between preview and raid admission:** revalidate against the supported raid content version; stale state cannot enter as an unverified configuration.
- **Partial request, retry, or duplicate confirmation:** configuration confirmation is idempotent or rejected as stale; it cannot duplicate items or apply modifiers twice.
- **Empty configuration:** permit it where definition rules allow; absence of an attachment is not an error or disadvantage imposed by this contract.
- **Unavailable validation dependency:** fail closed with no loadout mutation or inferred effective stats.

## 11. Verification and approval gates

No implementation or tests have been run. Future acceptance requires:

1. Deterministic tests proving identical inputs and versions produce identical effective stats, and that empty configurations validate where permitted.
2. Compatibility tests covering allowed and disallowed weapon/slot combinations, duplicates, unknown versions, constraints, and invalid modifier ranges.
3. Loadout integration tests proving ownership is checked by Inventory, invalid configurations cannot be confirmed, and rejected updates do not partially mutate equipment or consume items.
4. Multiplayer tests proving client-provided stats and ownership claims are ignored, stale configurations are rejected, and confirmation/retry cannot apply an attachment twice.
5. First-raid playtests comparing approved optional configurations with the unattached baseline against the guard and an avoidance route; demonstrate a meaningful choice without a mandatory build.
6. Review by Weapons, Inventory, Content/Balance, Raid, Networking, QA, Performance, and Product for their respective boundaries and acceptance evidence.

Implementation remains blocked by the architecture and build gates in the Swarm baseline. This proposal defines an ownership contract only; it is not implementation authorization or approval of attachment content.

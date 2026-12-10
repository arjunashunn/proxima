# Content Definitions and Balance Foundation

**Status:** Proposed; documentation only; not implementation-approved
**Owner:** Content Definitions and Balance (#44)
**Scope:** Stable identity, schemas, validation, provenance, tuning, localization, build compatibility, and safe rollout for the first-raid item, weapon, loot, guard, map, and optional quest slice
**Repository basis:** `.github/SWARM_MASTER_PROMPT.md`, `.github/prompt_library/013_CONTENT_GEN_SYSTEMS.md`, `.github/prompt_library/009_ASSET_GEN_PIPELINE.md`, `docs/architecture/SWARM_BASELINE.md`, and the item/inventory, weapon, loot/reward, quest/progression, raid, AI/guard, and first-raid-level foundations under `docs/design/` and `docs/ai/`

This document defines a proposed production contract. It does not approve a catalog, numeric balance, loot table, map layout, guard tuning, rarity model, content count, asset set, schema storage technology, or implementation mechanism. All exact names, values, formats, budgets, counts, and deadlines remain **TBD** until review and approval. No machine-readable seed content or code is created here.

## 1. Purpose and boundaries

The content system shall give consuming runtime owners one authoritative, versioned definition for items and their instances, weapon configurations and ammunition constraints, loot placement and reward intent, guard archetypes and tuning, raid-map content references, and quest/progression definitions.

This owner does not become runtime authority:

- Inventory owns item possession and transfers.
- Weapons, Combat, and Ballistics own server action and hit behavior.
- Loot and Rewards owns placement state, claims, and raid settlement.
- AI owns guard decisions and server perception.
- Level/Environment owns world geometry and navigation production.
- Raid owns extraction and terminal raid results.
- Persistence owns durable account state and migrations.
- LiveOps owns delivery infrastructure and rollback operations.
- Quests owns objective semantics and completion; Content/Balance owns the quest record and validation contract.
- Localization owns approved translation workflows; UI/UX controls presentation.

The proposal is additive and first-slice minimal. A record is rejected when identity, reference, schema, behavior, tuning, or localization is unresolved rather than silently receiving a default.

## 2. Stability and proposed stable-ID model

### 2.1 Identity invariants

Every authored content object has a stable immutable identity independent of display name, file path, map position, translation, tuning revision, or rarity presentation. Renaming, moving, balancing, or localizing an object must not change that identity.

Object identity and object version are distinct:

- **Stable ID:** identity of the authored object across its lifetime.
- **Content revision:** approved version of a definition's fields and provenance.
- **Schema version:** accepted envelope and field contract.
- **Effective configuration:** immutable resolved combination of definitions used for a runtime operation.
- **Build/package version:** external delivery identity for a client, server, or content bundle.

Replay, inventory, raid, and settlement references shall use stable IDs plus the applicable revision/schema/effective configuration rather than display names or source-file paths.

### 2.2 Proposed ID format

Adopt a typed, opaque or typed-readable stable ID. Candidate format:

```text
proxima.<family>.<namespace>.<key>
```

Where:

- `family` is a fixed proposed category: item, weapon, ammo, attachment, loot, quest, project, guard, map, extraction, or an approved later category.
- `namespace` is an owned authoring namespace, such as a reserve for original first-slice content. Exact namespace rules are **TBD**.
- `key` is a permanently stable, case-normalized opaque token or controlled slug. The exact key character set and assigned length are **TBD**.

The exact syntax and whether stable IDs are human-readable slugs or generated opaque values must be approved by Art/Asset, Backend, LiveOps, and Persistence owners. Use `TBD` for all reserved/name allocations until approval; do not create or imply real first-slice catalog IDs in this document.

An identity registry shall record:

- stable ID;
- family and owner;
- lifecycle state: proposed, review, approved, deprecated, or retired;
- creation/replacement reason;
- superseding and/or merge ID where an approved migration exists;
- canonical source and provenance references;
- approved schema/revision range;
- localization and asset dependencies.

Never reuse a retired stable ID or reinterpret an existing ID with incompatible semantics.

### 2.3 Instance identity

Definitions and runtime instances remain distinct:

- An item definition ID identifies a kind of item.
- A stack or item instance ID identifies a runtime possession and, when instancing is required, properties or durability.
- A weapon instance combines an item/weapon definition reference with Inventory-owned possession and server-owned loaded ammunition state.
- A loot instance identifies one raid-local placement or reward candidate and retains placement provenance.
- A guard actor ID identifies a raid-world actor, separate from its guard archetype ID.
- A map instance ID identifies a raid instance, separate from a stable map definition ID.

Whether every item has an instance identity and whether stacking is supported are **TBD** and must follow the Inventory/Content decision gate.

## 3. Common definition envelope

Every proposed content record uses the same logical envelope. Field representations and wire/storage formats are **TBD**.

| Field | Requirement |
|---|---|
| `stable_id` | Immutable typed ID governed by the family registry. |
| `revision` | Monotonic, immutable definition revision. |
| `schema_version` | Version of the owning record type and envelope. |
| `lifecycle_state` | Proposed, review, approved, deprecated, retired, or rejected. |
| `owner` | Accountable subsystem and approving role. |
| `canonical_source` | Authoring document/file/record reference for provenance, not runtime path authority. |
| `effective_from` / `effective_until` | Optional controlled availability window. Exact policy **TBD**. |
| `localization_key_set` | Approved keys for required player-facing text. |
| `asset_ref_set` | Validated asset identities for supported platforms/builds. |
| `cross_refs` | Typed references to other approved definitions. |
| `provenance` | Change, origin, reviewer, source revision and publication metadata. |
| `compatibility` | Supported build, platform, server and LiveOps ranges. |
| `tuning_revision` | Separate revision for numeric or policy tuning when ownership permits. |
| `rollout` | Channel, exposure, prerequisites and rollback metadata. |
| `checksum` | Optional bundle integrity value; algorithm **TBD**. |

The runtime shall not infer omitted fields. Required fields remain required within a supported schema version; adding optional fields requires compatibility review; changing required field semantics requires a new schema or explicit migration.

## 4. Proposed family schemas

The structures below are proposal-only field vocabularies, not machine-readable seed content, templates for automatic authoring, or approved serialization.

### 4.1 Item definition

Minimum proposed fields:

- stable item ID and revision;
- item category and controlled subtype;
- stackability policy or reference to the approved stack rule;
- instance-property policy;
- capacity/weight/volume class or representation if Inventory approval selects one;
- durability/wear policy if supported;
- compatible containers/equipment slots;
- permitted acquisition, drop, destroy, and settlement actions;
- asset and presentation references;
- localization key set;
- rarity/value class references without numeric economy values;
- provenance, compatibility, and lifecycle fields.

Known unresolved decisions: canonical instance identity, stack identity, quantity bounds, capacity units, weight/volume, durability, and rarity/value definitions.

The item schema may reference a weapon, armor, medical, ammo, attachment, crafting, or quest reward definition, but no family may embed an incompatible owner-specific body. Runtime semantics stay in the owning subsystem.

### 4.2 Weapon definition

Minimum proposed fields:

- stable weapon ID and revision;
- item relationship and inventory/equipment requirements;
- allowed firing modes and default presentation mode;
- loaded capacity and compatible ammunition references;
- reload, cadence, handling, and readiness parameters;
- attachment slot IDs and compatibility rules or explicit “no attachment support”;
- effective-configuration key and tuning revision;
- guard/player usability applicability;
- asset, animation, audio, UI, and localization references;
- provenance and compatibility fields.

All numeric ranges and actual weapon choices are **TBD**. The schema references Combat/Ballistics values; it must not become a second damage or hit authority.

### 4.3 Attachment and effective configuration

The Weapon Attachments owner proposes compatibility records that reference a stable attachment item ID, allowed weapon categories or IDs, slots, and stat modifier definitions. An effective configuration record is immutable and contains:

- source weapon instance or weapon definition;
- selected attachment instance IDs;
- resolved attachment definition revisions;
- effective tuning revision;
- compatibility result;
- server sequence/configuration version.

Exact slots, modifiers, and pre/raid configuration policy are **TBD**. Missing or unsupported configuration fails closed.

### 4.4 Loot placement and loot reward intent

Separate the immutable source placement from the mutable raid-local loot instance:

**Loot placement definition**

- stable placement/source ID;
- map stable ID and navigation/map-area reference;
- approved placement source class;
- discoverability and interaction policy reference;
- candidate item definition references;
- quantity/rarity policy reference rather than a numeric table;
- source instance identity and parent provenance;
- party/discovery/claim policy reference.

**Raid-local loot instance**

- unique loot instance ID;
- raid instance ID;
- stable placement/definition and content revisions;
- server seed and generation provenance;
- source entity/container ID;
- item definition/reference and supported properties;
- reservation, claim, source consumption and terminal disposition state;
- timestamps and idempotency/settlement references.

No fixed loot table, probability, quantity distribution, rarity value, enemy drop weight, or bulk spawn count is approved here. Numeric distributions remain outside this document until Inventory, Loot, Level, Economy, and Balance agree.

### 4.5 Guard archetype

Minimum proposed fields:

- stable guard archetype ID and revision;
- movement/navigation profile reference;
- patrol/home point reference by stable map placement rather than position constants;
- behavior-state scope and permitted transitions;
- sight/perception parameter references;
- target eligibility policy;
- combat action/weapon references;
- presentation and audio/localization references;
- fail-safe and recovery policy;
- server cost and performance budget reference.

The guard definition shall not contain client authority, hidden target data, or runtime blackboard history. AI owns transitions and decisions; Combat owns damage; Content/Balance owns validated archetype parameters and ranges.

The first-slice guard count is proposed as one archetype, not a multi-unit roster. Exact archetype identity, behavior, patrol, perception, weapon, and tuning are **TBD**.

### 4.6 Map/raid-space definition

Minimum proposed fields:

- stable map ID and revision;
- setting/canon and world-bible references;
- map scale, traversal and verticality policy references;
- nav profile and server navigation representation references;
- spawn, patrol, objective, loot-placement and extraction endpoint references;
- route/sightline metadata at a validated design level;
- guard archetype references;
- environment hazard and condition references;
- supported player/party count and server build references;
- asset and localization references;
- provenance and compatibility fields.

The first-raid level may name the proposed transfer apron, inspection nook, service loop, work bays, parcels, and extraction concepts, but it must not embed unapproved numeric positions or quantities. Map IDs reference geometry and nav data by stable asset/artifact identity; runtime world layout may not be inferred from display names.

### 4.7 Quest/project definition

Minimum proposed fields:

- stable project/goal IDs and revisions;
- parent project reference;
- prerequisite and availability graph;
- objective predicates and permitted evidence types;
- personal/shared contribution policy;
- persistence condition;
- reward entitlement references;
- alternatives and bounded completion set;
- narrative/world references;
- localization, accessibility and UI keys;
- provenance and compatibility fields.

Quest behavior remains owned by Quests and Progression. Content/Balance rejects cycles, unreachable outcomes, missing evidence types, incompatible rewards, unbounded objectives, and missing localization. Count, thresholds, durations, reward amounts and reward rarity remain **TBD**.

## 5. Schema and versioning policy

### 5.1 Schema families

Proposed independent schema families:

| Family | Proposed owner |
|---|---|
| Common identity/envelope | Content Definitions and Balance |
| Item/container instance | Inventory with Content schema review |
| Weapon/effective configuration | Weapons/Attachments with Content review |
| Loot/placement/reward intent | Loot and Rewards with Content review |
| Guard archetype/AI tuning | AI/Content |
| Map/raid placement | Level/Environment with Content review |
| Quest/project/goal | Quests with Content review |
| Runtime bundle/manifest | LiveOps and CI/Release |

Each family shall own a public revision and compatibility range. Cross-owner change requires an interface proposal and integration review.

### 5.2 Compatibility rules

- Patch revision: tuning/provenance/localization-only changes that do not alter supported semantics or schema shape.
- Minor schema: backward-compatible optional fields or bounded additions.
- Major schema: breaking required fields, semantics, references, or authority changes.
- Retired or superseded stable ID: never reused; migrated only through approved explicit mapping.

Exact semantic-version formatting is **TBD**. Every record may support multiple revisions in a bundle only under an explicit compatibility policy.

### 5.3 Resolution model

For a runtime operation, resolve and pin:

1. stable object ID;
2. approved content revision;
3. content/schema versions;
4. tuning revision;
5. effective weapon/attachment configuration, if applicable;
6. map/navigation/guard definitions;
7. loot/reward or quest entitlement revisions;
8. build/package and server compatibility.

The resolved set should be immutable for the raid or operation. If a required definition is changed during a live raid or settlement, use an approved migration or isolate it as a new raid/build compatibility domain. Runtime state shall never merge incompatible revisions silently.

## 6. Validation pipeline

All authored content is proposal-gated and must pass automated structural and semantic validation before review or release:

### 6.1 Structural validation

- stable ID uniqueness within the correct namespace/family;
- valid stable-ID syntax and lifecycle state;
- required common envelope fields;
- supported schema and revision;
- valid enum/category values;
- type, range and cardinality validity;
- no unresolved required reference;
- no unsupported or duplicate instance fields;
- checksum/package integrity where applicable.

### 6.2 Referential validation

- item IDs resolve to approved item definitions;
- weapon IDs resolve to item/weapon definitions and ammo compatibility;
- attachment slots and items resolve to approved compatibility records;
- loot candidates resolve to approved item or terminal-reward definitions;
- guard archetypes resolve to approved map navigation, combat, and tuning references;
- map placements resolve to stable map and nav features;
- quests resolve to existing evidence types, persistence rules and reward entitlements;
- localization keys and asset IDs resolve to approved source or fallback policy.

### 6.3 Semantic validation

- no cyclic prerequisite graph;
- no unreachable required quest outcome;
- no unbounded objective or missing bounded completion condition;
- no mixed authorities or instance mutations outside owner boundaries;
- no duplicate stable identity or conflicting supersession;
- no positive-only first-raider value or no-viable fallback contrary to product review;
- no mandatory combat route or guard that obstructs all objectives/exits;
- no loot placement outside validated map/nav regions;
- no unsupported guard patrol/home route or traversal profile;
- no extraction endpoint with missing raid eligibility or occupancy reference;
- no client-authoritative field or numeric runtime default that bypasses server validation;
- no numeric tuning outside subsequently approved ranges.

### 6.4 Cross-domain validation

Before acceptance, named owners review:

- Inventory: capacity, stacking, instance and settlement behavior;
- Weapons/Combat/Ballistics: mode, ammo, hit and damage boundaries;
- Attachments: compatibility and effective configuration;
- Loot/Inventory/Raid: placement, claim and terminal disposition;
- AI/Navigation/Level: guard patrol, line of sight, nav recovery and map reachability;
- Quests/Progression/Persistence: evidence, completion and durable entitlement;
- LiveOps/Build/QA: compatibility, packaging, rollback and replay evidence.

### 6.5 Validation outcomes

A validation run reports approved, warnings-requiring-review, or rejected. Rejection reasons shall identify stable ID, record revision, rule ID, owner and remediation. A rejected record may not enter a runtime bundle or be marked approved. Warning exceptions require named owner approval and an expiry/review rule.

## 7. Provenance and audit

Every lifecycle transition and published bundle shall retain:

- stable object and revision identity;
- source/authoring reference;
- author and reviewer identities or approved service identities;
- change reason and related review/decision reference;
- timestamps and source revision;
- source review and tuning-owner approval;
- dependencies and supersession links;
- validation result and rule set revision;
- package/build/server compatibility;
- publication channel and rollout state;
- rollback target and rollback reason.

Runtime provenance shall include raid/loot/quest/guard/map operation keys where applicable:

- raid instance;
- server seed and content revision set;
- placement/source or objective/evidence source;
- loot instance, inventory transfer and settlement IDs;
- guard archetype/actor/configuration revision;
- player/participant and authorization scope;
- idempotency key and state revision;
- map/navigation package identity.

Sensitive participant or design details shall be minimized and retained only for approved security, reconciliation and operations purposes.

## 8. Tuning ownership

| Domain | Accountable owner | Content/Balance duties |
|---|---|---|
| Item capacity/weight/stacking | Inventory and Balance jointly | define schema, supported ranges, no implicit defaults |
| Item drop-on-death and extraction retention | Raid, Persistence and Balance | express policy references and never create an override |
| Weapon choices, modes, cadence, reload, handling | Weapons and Balance jointly | validate definitions and meaningful tradeoffs |
| Damage/ammo/ballistics | Combat and Ballistics | own formula/trajectory results; use content reference only |
| Attachments | Weapon Attachments and Balance | own compatibility/modifier rules and effective configuration |
| Loot probabilities and quantity distributions | Loot/Rewards and Balance | approve server-owned distributions and replay rules |
| Loot risk/value/carry pressure | Balance, Economy, Level | approve tradeoff evidence; no economy implementation here |
| Guard perception, behavior timing, patrol, combat | AI and Balance jointly | define allowed ranges and fairness evidence |
| Guard map placement and nav recovery | Level/Environment, AI and Balance | validate reachability and route viability |
| Map size, sightlines, hazards and spawn density | Level/Environment and Balance | own spatial tuning and server cost review |
| Quest thresholds, reward, rarity and progression | Quests and Balance | own objective semantics and entitlement tuning |
| Economy and market | Economy and Pricing | own currency/price models; Content only references approved values |
| Rarity and progression formulas | Balance | publish approved formula references and test cases |

No numeric value may be silently changed in a consuming subsystem. Numeric tuning should be revisioned independently from schema where approved, and the effective tuning revision shall be pinned for each operation or raid.

## 9. Localization and accessibility

All player-facing stable content text shall use localization keys, never hard-coded display strings. The proposal requires:

- a key per translatable label/description/status/reward/guardian cue;
- source-language text only in authored approved source, not in runtime ID or schema fallback;
- status and consequences accessible without color alone;
- map, objective, loot, guard warning and extraction terms consistently sourced;
- gender/plural/grammar context or placeholders according to localization capacity;
- pseudolocalization and fallback checks in the build pipeline;
- missing, stale, placeholder, and incompatible translations reported before release;
- accessibility review of text, icon, audio and nonvisual warning substitutions.

Exact key syntax, fallback language, retention, and translation tooling are **TBD**. Runtime IDs and numeric values must remain independent of localized text.

## 10. Build compatibility

### 10.1 Bundle manifest

The proposed runtime package/bundle manifest describes, not implements:

- bundle and content revision;
- supported client/server build range;
- platform and feature requirements;
- included stable-ID families and schema revisions;
- dependency closure;
- map/nav/asset revisions;
- localization and audio variants;
- tuning and effective-configuration revisions;
- provenance and signature/integrity metadata;
- rollout state and rollback target.

Wire/storage format and cryptographic/signing policy are **TBD**. The engine, project, dedicated server and LiveOps owners must approve the final mechanism.

### 10.2 Compatibility gates

Before loading content:

- verify build and platform support;
- verify schema and tuning compatibility;
- verify required assets and nav/guard dependencies;
- verify that each stable ID is unique and resolved;
- verify server/client pinning is identical for a raid;
- reject unsupported or unknown content rather than infer a fallback;
- quarantine missing or malformed settlement/loot/quest references;
- record and report compatibility mismatches through QA/Telemetry.

Additive content may be present only if all consumers support its family and schema. A major schema or authority change requires coordinated build/LiveOps rollout, not partial compatibility in the client.

## 11. Safe content rollout

### 11.1 Promotion stages

The proposed promotion sequence is:

1. **Draft:** authored and structurally validated; not usable in runtime builds.
2. **Review:** semantic/cross-owner validation complete; no exposure.
3. **Canary build:** dedicated test build or private environment with full provenance and audit.
4. **Staged production:** limited cohort/channel and server/client capability.
5. **General availability:** only after target-owner approval and evidence gates.
6. **Deprecated:** stable ID remains resolvable for migration and old settlement.
7. **Retired:** no new use; legacy replay/migration remains governed by Persistence/LiveOps.

The exact channel names, exposure population, duration and promotion authority are **TBD**.

### 11.2 Rollout invariants

- server and client content pins must be compatible for the first raid;
- a package change shall be atomic from the server's runtime perspective;
- never introduce loot, reward, quest, guard, or weapon content that the server cannot validate;
- never create or duplicate a runtime instance through rollout or retry;
- staged tuning changes shall not alter in-flight raid semantics without an explicit raid pin;
- old revisions remain readable for settlement, replay and migrations;
- rollback restores a known compatible package set, not only one file or table;
- no rollback silently revokes already committed account items or rewards;
- all exposure and rejection events are privacy-reviewed and auditable.

### 11.3 Kill switch and fallback

LiveOps may disable a newly introduced content family or stable object without changing account identity or deleting old revisions. A disabled object shall be unavailable for new placement, acceptance or spawn; existing raid operations shall follow a pre-approved compatibility policy and use no silent substitute.

Where a guard or map record is invalid, server fail closed and exclude the raid build/content package. Do not replace a guard with a fabricated default or hide missing map nav. Weapon/ammo/configuration mismatch shall reject the action. Loot/quest unsupported references shall quarantine rather than grant.

## 12. First-raid rollout scope

The only first-raid content requirements are:

- approved item and inventory vocabulary;
- a small, approved weapon configuration set;
- loot discovery/placement/reward records with server provenance;
- one server-authoritative guard archetype;
- one graybox raid-map definition with stable nav/spawn/objective/extraction references;
- any approved first-raid quest evidence and entitlement records.

The actual item count, weapon count, stack limit, ammo count, loot entries, guard tuning, map count, quest count and project count are **TBD** and not production targets. Bulk count and authoring targets may not begin until:

1. stable-ID format and ownership registry are approved;
2. item/instance and stack policy is approved;
3. weapon/attachment/effective-configuration schema is approved;
4. loot and terminal-reward provenance/settlement schema is approved;
5. guard/map/nav validation and cost budgets are approved;
6. quest evidence/entitlement and persistence rules are approved;
7. schema/build/localization/LiveOps compatibility is executable and tested;
8. production capacity and QA evidence capacity are approved.

No sample catalog, seeded list, numeric probability, rarity table, name list, machine-readable definition, or implementation code is authorized by this foundation.

## 13. Acceptance and blocking gates

The Content/Balance foundation is accepted for implementation preparation only after:

- stable identity format and lifecycle rules are reviewed;
- the common envelope and family schema boundaries are approved;
- canonical item/instance, weapon/effective configuration, loot, guard, map and quest owners sign compatibility contracts;
- validation rules and rejection/quarantine behavior are agreed;
- provenance and idempotency keys are integrated with Loot, Inventory, Raid, Persistence and Quest flows;
- localization keys and fallback policy are approved;
- build/package compatibility and staged rollout are executable;
- tuning ownership and independent revisioning are approved;
- numeric ranges, catalog counts and production budgets remain explicitly TBD.

Until then, this document is the proposed content contract. It grants no permission to implement seed data, bulk generation, live configuration, migration, catalog, economy, or runtime behavior.

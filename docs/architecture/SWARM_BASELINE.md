# Proxima Swarm Baseline

Status: Initial planning baseline; architecture decisions and dependencies are
provisional until reviewed against product requirements and Unreal 5.8.

## Executive baseline

The repository currently contains a single Unreal runtime module (`proxima`),
game and editor targets, and a project descriptor associated with Unreal 5.8.
There are no gameplay classes, plugins, maps, assets, configuration directory,
backend services, automated tests, or CI workflows in the repository. The
`UnrealEngine` submodule is pinned to commit `f45729c0b6f097038e72b52d366a62baeca3275b`;
engine binaries are not included. The README documents the source-engine build
prerequisite.

Consequently, all game systems below are planned ownership domains, not
implemented modules. The first production milestone is to agree on architecture
and executable acceptance criteria. No gameplay implementation is authorized
by this baseline alone.

## Top-level execution gates

```mermaid
flowchart TD
  G0[Repository and toolchain baseline] --> G1[Architecture and five dependency matrices]
  G1 --> G2[Subsystem contracts and test/build strategy]
  G2 --> G3[Playable authoritative raid foundation]
  G3 --> G4[Persistence, progression, economy, and social integration]
  G4 --> G5[Content production and scalable live operations]
  G5 --> G6[Beta acceptance and release qualification]
```

Each gate must produce reviewable artifacts and a runnable build or test target
appropriate to that stage. Work may proceed in parallel only where the matrices
show no unmet prerequisite. A specialist may not change another specialist's
owned subsystem; cross-boundary changes require an interface proposal and
integration review.

## System Ownership Matrix

The 50 ownership slots below are the proposed non-overlapping specialist
boundaries. They describe future ownership and do not imply that 50 agents have
already been started. Each owner is accountable for its subsystem's API,
implementation, tests, documentation, profiling evidence, and integration
readiness. Cross-cutting quality gates review all owners but do not take code
ownership.

| # | Owner / subsystem | Owns | Primary dependencies |
|---:|---|---|---|
| 01 | Engine Foundation | Core runtime module layout, shared framework bootstrapping | Repository baseline |
| 02 | Build and Toolchain | Game/editor/server targets, supported build matrix | Engine Foundation |
| 03 | Plugin and Module Architecture | Plugin boundaries, module dependencies, loading rules | Engine Foundation, Build and Toolchain |
| 04 | Gameplay Framework | Game modes, game states, player states, feature lifecycle | Engine Foundation, Plugin Architecture |
| 05 | Player Movement | Character movement, traversal, movement prediction | Gameplay Framework, Networking |
| 06 | Player Interaction | Interaction contracts and world-use actions | Gameplay Framework, Player Movement |
| 07 | Combat Framework | Damage, hit resolution, combat event contracts | Gameplay Framework, Networking |
| 08 | Ballistics | Projectile/trace simulation and ballistic tuning | Combat Framework, Networking |
| 09 | Weapons | Weapon state, firing modes, reload and weapon API | Combat Framework, Ballistics |
| 10 | Weapon Attachments | Attachment compatibility and stat modification | Weapons, Content Definitions |
| 11 | Inventory | Item ownership, container rules, transfer API | Content Definitions, Persistence |
| 12 | Equipment and Armor | Equipment slots, armor mitigation and wear | Inventory, Combat Framework |
| 13 | Medical | Treatment, injury and recovery state | Inventory, Combat Framework |
| 14 | Loot and Rewards | Loot generation, pickup and reward grants | Content Definitions, Inventory |
| 15 | Raid and Extraction Lifecycle | Raid phases, spawn/extraction rules, raid result | Gameplay Framework, Networking |
| 16 | AI Navigation and Perception | AI movement, sensing, navigation constraints | Gameplay Framework, Performance |
| 17 | AI Combat Behavior | Individual NPC combat decisions and behavior | AI Navigation, Combat Framework |
| 18 | Squad and Faction AI | Group tactics, command and NPC coordination | AI Combat Behavior, Faction Data |
| 19 | Dynamic World Events | Event scheduling, world-state transitions | Raid Lifecycle, Backend APIs |
| 20 | Quests and Progression | Objectives, rewards, progression state | Content Definitions, Persistence |
| 21 | Faction Standing | Reputation rules and faction progression | Quests, Persistence |
| 22 | Crafting | Recipe execution, inputs, outputs and validation | Inventory, Content Definitions |
| 23 | Hideout | Hideout state, upgrades and player-facing facilities | Crafting, Persistence |
| 24 | Economy and Pricing | Currency rules, sinks/sources, balancing models | Inventory, Analytics |
| 25 | Marketplace | Listings, purchase settlement and market API | Economy, Persistence, Security |
| 26 | Identity and Accounts | Authentication integration and account lifecycle | Backend Architecture, Security |
| 27 | Persistence and Data | Durable player/world state and schema evolution | Backend Architecture, Identity |
| 28 | Matchmaking | Queue policies, party eligibility and match formation | Identity, Raid Lifecycle |
| 29 | Dedicated Server Operations | Server allocation, lifecycle and health contracts | Build and Toolchain, Matchmaking |
| 30 | Replication and Interest Management | Replication strategy, relevancy, bandwidth contracts | Gameplay Framework, Dedicated Servers |
| 31 | Voice | Voice session lifecycle, permissions and transport integration | Identity, Networking |
| 32 | Friends and Guilds | Social graph, parties and guild state | Identity, Persistence |
| 33 | Backend APIs and Administration | Service API conventions, admin operations | Identity, Persistence, Security |
| 34 | Telemetry and Analytics | Event schema, product metrics and dashboards | Backend APIs, Gameplay Contracts |
| 35 | Security and Moderation | Threat model, abuse controls, moderation workflows | Backend APIs, Marketplace, Social |
| 36 | LiveOps and Content Delivery | Versioned live configuration and content rollout | Backend APIs, Content Definitions |
| 37 | World and Narrative | Canonical setting, timeline, factions and narrative constraints | Product requirements |
| 38 | Level and Environment Design | Map layouts, traversal and environmental gameplay specs | World Bible, Raid Lifecycle |
| 39 | Art Direction and Asset Standards | Visual language, asset taxonomy and review criteria | World Bible, Level Design |
| 40 | Characters and Animation | Character assets, rigging and animation contracts | Art Standards, Player Movement |
| 41 | Weapons and Props Art | Weapon/prop asset specifications and production handoff | Art Standards, Weapons |
| 42 | Audio Systems | Audio events, middleware and runtime audio contracts | Art/Content Pipeline, Gameplay Events |
| 43 | UI and UX | UX flows, presentation standards and UI contracts | Gameplay APIs, Accessibility |
| 44 | Content Definitions and Balance | Machine-readable items, recipes, quests and tuning | System APIs, World Bible |
| 45 | QA and Automation | Test strategy, automation harness and evidence collection | Build and Toolchain, subsystem contracts |
| 46 | Performance and Scalability | Budgets, profiling methodology and scalability gates | Runtime architecture, Networking |
| 47 | Exploit and Abuse Testing | Adversarial test plans and exploit findings | Security, Gameplay contracts |
| 48 | Accessibility and Localization | Accessibility requirements, localization framework and validation | UI/UX, Audio, Content Pipeline |
| 49 | CI and Release Engineering | CI, artifact provenance, packaging and release gates | Build and Toolchain, QA |
| 50 | Integration and Beta Qualification | Cross-system integration, beta evidence and release verdict | All subsystem owners |

### Ownership rules

1. One subsystem has one accountable owner. Dependencies do not transfer
   ownership.
2. Shared types and contracts are owned by the subsystem that defines the
   authoritative data; consumers propose changes through that owner.
3. Cross-cutting reviewers (QA, security, performance, integration) can block
   acceptance but do not silently modify subsystem-owned behavior.
4. The 50 slots are a target roster, not permission to create 50 overlapping
   branches or to begin coding before Gate G1 is approved.

## Feature Dependency Matrix

| Feature family | Requires first | Must provide before dependent work |
|---|---|---|
| Core play loop | Engine/build baseline; gameplay and network contracts | Runnable client/server loop; lifecycle and player identity |
| Movement and interaction | Gameplay framework; replication contract | Stable movement and interaction APIs |
| Combat, ballistics, weapons | Damage contract; movement/network model; weapon content schema | Server-authoritative hit/damage outcomes |
| Inventory, armor, medical, loot | Item schema; persistence boundary; raid lifecycle | Validated item state transitions and raid rewards |
| AI and dynamic events | Navigation/perception budget; combat; replication/interest rules | Server-owned behavior and bounded runtime cost |
| Quests and factions | Content schema; identity; persistence; reward contract | Idempotent progression and reward application |
| Crafting and hideout | Inventory; recipes; persistence; progression | Validated crafting and upgrade transactions |
| Economy and marketplace | Account identity; inventory; transaction/persistence contract; security | Atomic, auditable currency and item settlement |
| Matchmaking and dedicated raids | Account/party contract; server build and health contract | Recoverable match allocation and raid lifecycle |
| Friends, guilds, voice | Identity; social permissions; network/service contracts | Permission-checked social/voice sessions |
| Telemetry, moderation, LiveOps | Event and identity schemas; privacy/security review | Observable and administrable live systems |
| Art/audio/UI/content scale | Approved bibles; naming, import and data schemas; validation pipeline | Accepted production-ready assets and data |
| Beta integration | All above; test automation and budgets | Evidence-backed acceptance for every beta criterion |

## Content Dependency Matrix

| Content package | Must be defined before production | Consuming systems / acceptance |
|---|---|---|
| World canon, timeline, factions | World Bible and narrative review | Levels, factions, quests, dialogue, art/audio |
| Item/weapon/armor catalog | Stable item IDs, schema and ownership | Inventory, combat, loot, crafting, market |
| Attachments and tuning | Weapon/attachment compatibility and balance inputs | Weapons, content validation, marketplace |
| Maps and raid spaces | Map scale, traversal, spawn/extraction rules | AI navigation, raid lifecycle, performance |
| AI archetypes and events | Behavior contracts, server cost budgets | Raid simulation, quests, telemetry |
| Quests and progression | Objective/reward schema, account persistence | UI, faction progression, analytics |
| Recipes and economy data | Currency/recipe schema and balance model | Crafting, hideout, marketplace |
| Characters, animation, audio | Naming/import rules and event contracts | Player presentation, AI, accessibility/localization |
| UI and localized content | UX flow, localization keys, accessibility requirements | All player-facing systems |
| Live content/configuration | Versioning, validation, rollback strategy | Backend/liveops, clients, dedicated servers |

No numerical content target (including the prompt library's item, weapon, map,
or quest counts) is production-approved until schemas, uniqueness rules,
localization strategy, storage/performance budgets, and validation are agreed.

## Build Dependency Matrix

| Build layer | Prerequisite | Planned output |
|---|---|---|
| Source engine | Pinned Unreal Engine submodule and required Windows C++ toolchain | Locally buildable Unreal 5.8 engine |
| Project targets | Engine build; stable runtime/editor module rules | Game, editor, and eventually dedicated-server targets |
| Runtime architecture | Module/plugin map and dependency rules | Compilable, testable feature modules |
| Automated tests | Test framework and deterministic test seams | Unit, integration, multiplayer and regression evidence |
| Content pipeline | Naming/schema/import/QC rules | Validated assets and machine-readable game data |
| Packaging | Versioning, configuration, secrets and deployment contracts | Reproducible client/server artifacts |
| CI and release | Build agents with licensed/toolchain prerequisites | Gated builds, test reports and provenance |

The current checkout does not contain project configuration, plugins, maps,
assets, tests, or CI workflows. Their absence is a baseline fact, not a license
to introduce them before the architecture and build gates are agreed.

## Infrastructure Dependency Matrix

| Capability | Depends on | Required contract before implementation |
|---|---|---|
| Player identity/auth | Identity provider and account policy | Token/session semantics, secret handling, account lifecycle |
| Persistent game state | Data ownership and schema strategy | Authority, consistency, migration, backup/restore |
| Matchmaking/server allocation | Party/match rules and server artifact | Allocation API, health/readiness, shutdown/recovery |
| Economy/marketplace | Inventory and account persistence | Idempotency, atomic settlement, audit/reconciliation |
| Voice/social | Identity and moderation policy | Membership/permission checks, retention/privacy boundaries |
| Telemetry/operations | Event taxonomy and privacy policy | Schema/versioning, sampling, retention, alert ownership |
| Content delivery/LiveOps | Versioned content model and build pipeline | Compatibility, staged rollout, rollback and cache behavior |
| Security/moderation | Threat model and service boundaries | Authorization, abuse reporting, response and audit procedures |

The backend prompt names PostgreSQL, Redis and Kubernetes as design topics. This
baseline treats them as candidate technologies only; cost, scale, operational
ownership, regional strategy and deployment approval remain unvalidated.

## Initial parallel work queues

**Queue A — architecture contracts (documentation only):** engine/module map;
authoritative networking and server boundaries; gameplay data ownership;
backend and persistence boundaries; content and asset validation contracts.

**Queue B — production specification (documentation only, may overlap Queue A
only where it consumes published interfaces):** world canon; gameplay/system
specifications; art/audio bibles; AI and content schema proposals.

**Queue C — implementation readiness (blocked until A is reviewed):** target
module skeleton, automation strategy, initial executable raid milestone.

**Queue D — implementation (blocked until G1 approval and applicable contracts):**
feature code, production assets, service deployment, and large-scale content
authoring.

## Swarm status

Waves 1-5 completed 35 documentation-only deliverables, and wave 6 added
engine-independent Node code (zero-dependency, `node --test`, 80 passing tests):
`libs/raid-core`, `tools/content-validator`, `services/settlement`,
`services/matchmaking`, `services/telemetry`, plus
`.github/workflows/engine-independent-ci.yml`. UE-dependent C++ remains blocked
on engine clone and toolchain verification. The first four waves covered: Unreal architecture, world foundation, raid gameplay, QA gates,
networking, backend architecture, AI, art, audio, player movement, interaction,
combat, weapons, inventory, loot, the first-raid level brief, ballistics,
attachments, armor, medical, quest/progression, faction standing, crafting,
and hideout. These documents are proposals for review; none constitutes
approved architecture, implementation, test evidence, or beta acceptance. No
code or infrastructure deployment has started.

Product direction confirmed: prioritize player enjoyment and engaging,
replayable gameplay loops. Escape from Tarkov, Prey, and STALKER are high-level
references only; do not copy their distinctive characters, settings, assets,
story, or other protected expression. The first playable raid is to include one
hostile guard archetype, subject to the architecture and build gates below.

For documentation-path consistency, use `/docs/backend` for backend service
architecture and service contracts, and `/docs/server` for Unreal
dedicated-server build, operations, and runtime documentation. This separates
the backend prompt's `/docs/backend` deliverable from the Unreal architecture
prompt's `/docs/server` deliverable without dropping either.

## Blockers and decisions for Gate G1

- **Build blocker:** the `UnrealEngine` submodule is uninitialized (the recorded
  submodule status is prefixed with `-`). The pinned engine build script,
  UnrealBuildTool, editor binary, and engine README are absent from the working
  tree. Visual Studio's `vswhere.exe` was not found at its standard path, and
  `cl.exe` is not discoverable on `PATH`. No project build has been attempted.
  An initialization attempt could not authenticate to GitHub in this
  environment; no credential was provided or exposed. Implementation remains
  blocked until local repository access and the UE 5.8 toolchain are available
  and a clean project build passes.
- No gameplay code, test framework, project config, content assets, or CI exists.
- Product scope is exceptionally broad; milestone sequencing and beta
  acceptance need to be decomposed into reviewable, runnable increments.
- Dedicated-server authority, persistence ownership, backend technology,
  deployment regions, target hardware, and numeric performance/bandwidth budgets
  need explicit contracts.
- Exact first-slice functional scope beyond the approved one-guard decision
  still needs product and subsystem-owner review.
- The beta target's large content counts need schema, production capacity, and
  acceptance rules before bulk generation starts.
- No cloud resources, paid services, external accounts, or production
  deployments are authorized by this planning baseline.

## Definition of architecture-ready

Gate G1 is ready for implementation only when:

1. All five matrices above are reviewed and the critical-path dependencies are
   assigned owners.
2. Module/plugin boundaries, data authority, client/server responsibilities,
   backend interfaces, and content schemas have no unresolved ownership
   conflicts.
3. Build, test, profiling, telemetry and security acceptance are measurable for
   the first runnable milestone.
4. Toolchain and test environments are available, or their blockers and
   mitigation owners are explicitly accepted.
5. The first milestone produces an executable client/server gameplay slice
   with tests; it does not claim beta readiness.

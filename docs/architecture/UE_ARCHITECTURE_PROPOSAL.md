# Unreal Engine Architecture Proposal

**Status:** Proposal for review; no architecture decisions in this document authorize implementation.  
**Engine target:** Unreal Engine 5.8, as named by the project descriptor.  
**Scope:** Project module and plugin boundaries, authority and ownership, dependency direction, and a staged path from the existing scaffold.

## 1. Verified repository facts

The following describes the checked-in repository, not a future design:

- `proxima.uproject` associates the project with Unreal 5.8 and declares one `Runtime` module, `proxima`, loaded in the `Default` phase.
- `Source/proxima.Target.cs` defines a game target and `Source/proximaEditor.Target.cs` defines an editor target. Both include only `proxima` as an extra module.
- `Source/proxima/proxima.Build.cs` currently declares dependencies on `Core`, `CoreUObject`, `Engine`, and `InputCore`.
- `Source/proxima/proxima.cpp` registers `proxima` as the primary game module.
- The source tree has no other project C++ files. The baseline reports no project plugins, maps, assets, configuration directory, backend services, automated tests, or CI workflows.
- The baseline identifies the five dependency matrices and architecture review as prerequisites to implementation. The current scaffold does not constitute approval of future systems or beta scope.

These are repository observations only; availability of the UE 5.8 toolchain and a reproducible build has not been verified here.

## 2. Proposed boundary model

Keep the initial design **project-module first**. Modules provide compile-time ownership and dependency boundaries; plugins should be added only when independently loadable, reusable, or separately owned functionality justifies their packaging and lifecycle. Do not create a module or plugin merely to mirror each item in the baseline's ownership roster.

### Candidate module layout

Names below are conceptual proposals, not existing modules. Preserve `proxima` as the current primary runtime module until an approved graph and naming decision justify a change.

| Candidate boundary | Intended responsibility | Availability |
|---|---|---|
| `proxima` (existing) | Minimal project entry point and composition root; route toward game-specific startup and framework wiring without becoming a home for unrelated systems. | Exists as a minimal runtime module; no gameplay implementation is verified. |
| `ProximaGameplay` | Game-specific runtime rules and contracts: raid lifecycle, player/game state composition, and gameplay feature integration. Split only when ownership and dependency graphs support it. | Proposed; no gameplay classes exist. |
| `ProximaReplication` | Shared replication policy and network-facing contracts where a distinct owner/API is warranted. Gameplay state remains owned by its gameplay subsystem; this boundary must not become a second source of truth. | Proposed; no networking implementation exists. |
| `ProximaServices` | Runtime adapters for explicitly approved external service contracts. Keep transport/integration concerns behind interfaces; do not make persistence or account policy implicit in a generic utility module. | Proposed; no backend or service integration exists. |
| `ProximaEditor` | Project-specific editor tooling, validation, and authoring support. Editor-only dependencies and code stay outside runtime modules. | Proposed; no editor module exists. |
| `ProximaServer` (conditional) | Dedicated-server composition, server startup/health hooks, and server-only integrations, only if these cannot remain cleanly in shared runtime modules. | Future candidate; no server target or server module exists. |

This is a deliberately small candidate set. Gameplay domains such as inventory, combat, AI, and progression should first receive named owners and contracts in the approved ownership/dependency matrices. They may initially live behind APIs in `ProximaGameplay`; extract modules only for meaningful ownership, build, test, or loading isolation.

### Module and target relationship

```mermaid
flowchart TD
  GameTarget[Game target] --> Entry[proxima runtime entry]
  EditorTarget[Editor target] --> Entry
  EditorTarget --> Editor[ProximaEditor candidate]
  ServerTarget[Future dedicated-server target] --> Entry
  ServerTarget --> Gameplay[ProximaGameplay candidate]
  ServerTarget --> Replication[ProximaReplication candidate]
  GameTarget --> Gameplay
  GameTarget --> Replication
  Gameplay --> Engine[Approved engine modules]
  Replication --> Engine
  Services[ProximaServices candidate] --> Contracts[Approved runtime contracts]
  Gameplay --> Contracts
  Editor --> Gameplay
  Editor --> Engine
```

The diagram expresses a proposed dependency shape, not existing target composition. `ProximaEditor` may depend on runtime public APIs for editor tooling, but runtime code must never depend on editor code. The optional service adapter should depend on approved contracts; gameplay should not depend directly on a vendor transport or backend implementation. The future server target must include runtime/server-safe modules and exclude editor-only modules.

## 3. Plugin boundaries

No project plugin currently exists. Start with project modules and content under the project unless a reviewed requirement demonstrates a plugin boundary.

Consider a **Game Feature Plugin** only for a gameplay/content package that needs independent activation, explicit dependencies, or a separately managed content lifecycle. A candidate feature plugin may own its feature-specific assets and adapter code, but shared gameplay contracts remain in their accountable runtime owner. Do not use feature plugins as a substitute for defining ownership, and do not assume UE Game Features, Gameplay Ability System, World Partition, or any other framework is already selected or configured.

If editor tooling later needs independent distribution or a separately controlled lifecycle, evaluate an editor-only plugin then. Keep its module type and loading rules editor-scoped. Avoid introducing a plugin for the dedicated-server target itself: server capability is primarily a target/build composition concern, with optional server-only runtime modules where there is a concrete boundary.

## 4. Ownership and data authority

Assign one accountable subsystem owner to every state domain in the approved System Ownership Matrix. Consumers use that owner's API; they do not mutate its state through shared writable structures. The following authority rules are proposed for review:

| State / operation | Proposed authority | Client and service boundary |
|---|---|---|
| Raid simulation and transient world state | The server instance running the raid is authoritative. | Clients submit intent; the server validates and resolves outcomes. Replicated client state is a view, not authority. |
| Player input and local presentation | The local client owns input capture, UI state, and explicitly bounded prediction. | Client prediction is reconciled to server results; it cannot grant items, damage, extraction, or rewards. |
| Replicated gameplay state | The owning gameplay subsystem defines the state and transitions; the server controls authoritative writes. | Replication distributes approved views. Replication policy does not take ownership of gameplay meaning. |
| Account, progression, economy, and durable inventory | **Unresolved:** choose and document a durable system of record and transaction boundaries before implementation. | UE clients must not be trusted as durable authority. If a backend is selected, the server/service contract, idempotency, and reconciliation policy must be approved first. |
| Raid result and reward handoff | Server validates the raid result; durable reward application follows the approved persistence transaction contract. | Define retry, duplicate submission, and partial-failure behavior before wiring a service. |
| Content definitions and tuning | **Unresolved:** assign an owner and canonical source/versioning policy per data category. | Runtime consumers receive validated, version-compatible content; client-presented data does not override server rules. |

This policy does not select a backend, persistence technology, authentication model, or deployment topology. Those remain architecture decisions rather than assumed systems.

## 5. Dependency and ownership rules

Proposed constraints for the module/plugin dependency graph:

1. Keep project dependencies acyclic and point from composition/feature consumers toward stable contracts and engine-facing foundations—not back from foundations into concrete features.
2. The project entry module composes modules; it should not absorb their state ownership or bypass their APIs.
3. Runtime modules may not depend on editor modules, editor-only engine modules, or editor plugins.
4. Shared runtime contracts must have one accountable owner. Avoid a general-purpose `Common` module as a dumping ground; extract shared types only when their semantics and owner are explicit.
5. Backend/service adapters depend on approved interfaces and own integration mechanics. Gameplay systems own gameplay rules and request service operations through those contracts.
6. Replication transports state and messages; it does not become an alternate gameplay authority or persistence layer.
7. Plugins may depend on approved project runtime contracts; core project modules should not depend on optional feature plugins unless activation/lifecycle policy explicitly requires it.
8. A future dedicated-server build reuses server-safe runtime/gameplay modules and omits editor-only modules and client-only presentation dependencies. Server-specific code must not leak into shared client-facing contracts without a need.
9. Record each cross-owner API change and its dependency impact in the relevant approved matrices before implementation.

## 6. Staged path from the current scaffold

| Stage | Outcome | Gate |
|---|---|---|
| 0 — Scaffold baseline | Retain the single `proxima` runtime module and existing game/editor targets; establish a reproducible UE 5.8 build prerequisite. | Verify toolchain/build separately. No gameplay architecture is inferred from the scaffold. |
| 1 — Architecture approval | Review module/plugin boundaries, authority rules, initial subsystem owners, and the five baseline matrices: System Ownership, Feature Dependency, Content Dependency, Build Dependency, and Infrastructure Dependency. Resolve blocking interfaces and first-milestone acceptance criteria. | **No code before the approved graphs.** This proposal alone does not pass the gate. |
| 2 — Minimal runnable foundation | After approval, implement only the agreed module/target skeleton and first authoritative playable slice. Keep boundaries consolidated unless the approved graph requires a split. | Build/test evidence and ownership review for the first milestone. |
| 3 — Explicit server and service contracts | Add a dedicated-server target and server/service adapters only after authority, allocation, persistence, health, and failure contracts are approved. | Validate client/server behavior and service failure/retry cases against agreed acceptance criteria. |
| 4 — Selective modularization | Extract modules or Game Feature Plugins when a demonstrated ownership, loading, build, testing, or content-lifecycle need justifies them. | Update and re-approve affected dependency matrices before dependent implementation. |

These stages describe a path, not completed milestones. No beta scope, content volume, dedicated-server capability, persistence system, or production readiness is claimed.

## 7. Unresolved decisions for review

- Which gameplay domains require separate C++ modules in the first playable milestone, versus remaining within the initial game module?
- Is `proxima` retained as the long-term root module name, and what naming convention should new module/plugin descriptors use?
- What first milestone and measurable client/server acceptance criteria unblock implementation after graph approval?
- Which state categories are durably owned by an external service versus the UE server, and what are the transaction, idempotency, reconciliation, and offline/failure rules?
- What server deployment/allocation model, target platforms, and server health/shutdown contracts are required?
- Which features, if any, need Game Feature Plugin activation or independently versioned content?
- What content categories require runtime-loaded definitions, and who owns schema validation, compatibility, and version rollout?
- Which replication/relevancy and performance budgets are required before selecting concrete implementation patterns?

Until these decisions are resolved to the level required by the first milestone, treat this document as a review proposal and preserve the baseline's no-code-before-approved-graphs gate.

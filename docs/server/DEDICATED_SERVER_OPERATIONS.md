# Dedicated Server Operations

**Status:** Server target declared; build and runtime unverified; operational contracts remain proposals  
**Engine target:** Unreal Engine 5.8, as named by the project descriptor  
**Scope:** Dedicated-server build/runtime lifecycle, allocation, health, observability, development, testing, and recovery contracts  
**Related proposals:** [Swarm Baseline](../architecture/SWARM_BASELINE.md), [UE Architecture Proposal](../architecture/UE_ARCHITECTURE_PROPOSAL.md), [Network Foundation](../networking/NETWORK_FOUNDATION.md), [Backend Architecture](../backend/BACKEND_ARCHITECTURE.md)

This document defines candidate contracts and operational behavior, not a deployment design. It does not select a hosting provider, cloud, region, orchestration platform, or server scale. Numeric budgets and thresholds are **TBD**.

## 1. Repository facts

The following are observations about the repository and its planning documents:

- The project descriptor associates the project with Unreal Engine 5.8 and declares the `proxima` runtime module. `Source/proximaServer.Target.cs` now declares a `proximaServer` server target using the same build settings, include order and runtime module as the game/editor targets. This declaration alone does not establish that its dependencies are server-safe.
- The baseline predates the server target and concurrent gameplay work. Do not treat it, this target, or the network proposal as evidence of a complete playable raid, authenticated admission, or a deployable server. No project map is currently available for the commands below.
- The pinned Unreal Engine submodule is reported uninitialized; engine binaries and a verified UE 5.8 project build are not available in the repository baseline.
- The networking and backend documents are proposals, not implemented services or accepted production contracts. They describe a dedicated authoritative raid server as a candidate model and leave allocation, readiness/health, shutdown, failure recovery, persistence, infrastructure, and numeric operating targets unresolved.
- The baseline requires architecture and dependency review before implementation. This document does not remove that gate or authorize code or infrastructure changes.

## 2. Operational goals and boundaries

### Proposal

1. A dedicated server owns one isolated raid simulation and is the authority for raid state and outcomes. Clients request actions; they do not choose or certify results.
2. Matchmaking/allocation assigns an authorized participant roster and raid configuration to an eligible server. A healthy process without a valid assignment is not joinable by arbitrary clients.
3. Server process health, raid readiness, allocation state, and raid outcome are distinct concepts. A process heartbeat alone must never mean a raid is ready or a result is settled.
4. The server reports immutable terminal results through the approved settlement contract. Retry and reconciliation must not create duplicate durable grants.
5. Shut down and failure behavior must be explicit, auditable, and safe for in-flight raids. Unknown outcomes are not treated as successful extraction or settlement.

The server operations owner coordinates artifact identity, process lifecycle, admission and capacity signals, health contracts, shutdown requests, and failure reporting. Matchmaking owns queue formation; the raid/gameplay owner owns simulation transitions; Persistence/Inventory owns durable settlement. Operations must not bypass these authorities.

## 3. Proposed build and runtime lifecycle

| Phase | Proposed behavior and gate |
|---|---|
| **Build inputs** | Pin the engine revision, project revision, target platform/configuration, build settings, and approved runtime modules. Include only server-safe runtime/gameplay modules; exclude editor-only dependencies and unnecessary client presentation. Keep secrets and environment-specific credentials out of build artifacts. Exact target/platform choices remain unresolved. |
| **Build and package** | Build a dedicated-server target from the approved UE project configuration. Produce a versioned artifact with project/build identifier, engine revision, target/configuration, and content/configuration compatibility identifiers. Package deterministically where the toolchain permits, retain build/test evidence, and reject artifacts missing required metadata. The target is declared, but its build and packaging are unverified and no packaging pipeline is established. |
| **Process start** | Start with explicit configuration and a unique process/server identity. Validate required configuration and compatible artifact/content versions before accepting an allocation. Initialize server-only subsystems, networking, and operational telemetry. Do not log secrets. |
| **Registration** | Register the process with the allocation/operations boundary and report its build identity, supported capabilities, lifecycle state, and capacity summary. Registration is not readiness. Registration protocol and lease/authentication details require approval. |
| **Ready/idle** | After startup checks pass, report `READY` for allocation only when the process can accept a new valid allocation. An allocated process or raid becomes unavailable for new work as soon as it starts consuming a reservation. |
| **Allocation and raid setup** | Validate the allocation lease, roster, configuration/version, expiry, and server assignment. Create a raid instance, load its approved map/content, and initialize authoritative state. Report allocation acceptance and raid readiness separately. Reject stale, duplicate, malformed, incompatible, or unauthorized allocations idempotently. |
| **Active raid** | Admit only roster members authorized by the allocation. Report process health and raid phase independently. The server owns gameplay transitions and emits versioned lifecycle events. |
| **Finalization** | On terminal raid state, produce one immutable result per participant/raid under stable idempotency keys and submit it to the settlement boundary. Distinguish `RESULT_PENDING` from `RESULT_SETTLED`; notify allocation/operations when the raid is terminal. Do not announce durable success until the settlement owner confirms it. |
| **Release/reset** | After terminal results and required cleanup are recorded, release the allocation and return to `READY` only if the process has safely reset all raid-scoped state and passed readiness checks. Otherwise transition to `DRAINING` or `UNHEALTHY` and stop accepting work. Process reuse policy is an unresolved decision. |
| **Termination** | Follow the shutdown contract below; emit a final lifecycle record when possible, close listeners, release the lease/assignment, and exit. Forced termination or process loss is handled as a failure, not a graceful completion. |

### Artifact identity contract

The following fields are a proposed minimum for build registration and diagnostics:

```text
ServerArtifact
  project_id
  project_revision
  engine_revision
  target_platform
  build_configuration
  artifact_id
  content_compatibility_id
  server_protocol_version
  built_at
```

`artifact_id` must be immutable and traceable to build evidence. Matchmaking must not assign incompatible server/client protocol or raid configuration versions. Exact compatibility policy and rollout/rollback procedure are **TBD**.

## 4. Readiness and health contracts

### Distinct signals

| Signal | Proposed meaning | Consumers |
|---|---|---|
| **Process liveness** | The process/event loop is responsive enough to answer a lightweight local or control-plane probe. It does not assert gameplay correctness. | Supervisor/operations |
| **Process health** | Required runtime subsystems are functioning and the process is not in a fatal, overloaded, or draining state. A degraded process may remain alive but must not receive new allocations. | Operations/allocation |
| **Allocation readiness** | Startup validation passed, versions/configuration are compatible, required server subsystems are initialized, admission can be enforced, and the process can accept one eligible allocation under its declared capacity policy. | Matchmaking/allocation |
| **Raid readiness** | A specific allocation has been validated and its raid world/state is initialized; the server can safely admit the assigned roster. | Matchmaking and participants |
| **Raid terminal/settlement status** | The raid simulation has a terminal outcome, and separately whether the result has been durably accepted/settled. | Raid owner, settlement, operations |

### Proposed state vocabulary

```text
Process: STARTING -> REGISTERING -> READY -> ALLOCATED -> DRAINING -> STOPPED
                           |          |            |
                           +----------+-----------> UNHEALTHY

Raid:    NOT_CREATED -> INITIALIZING -> READY -> ACTIVE
                                            -> FINALIZING -> TERMINAL
                                            -> ABORTED

Result:  NOT_SUBMITTED -> PENDING -> SETTLED
                                \-> REJECTED / RECONCILING
```

The state names are logical contract values, not existing enums. Owners must define legal transitions, versioning, and terminal behavior before implementation. `READY` and `HEALTHY` must never be treated as equivalent, and `TERMINAL` must not imply `SETTLED`.

### Readiness response proposal

Each probe/heartbeat response should include:

```text
server_id
process_instance_id
artifact_id
process_state
health_state
allocation_state
active_raid_id?             # opaque and only when authorized
capacity_summary
observed_at
sequence_or_lease_version
reason_code?                # bounded, non-secret diagnostic
```

- Probe responses are authenticated on the approved control boundary. They must not expose credentials, private participant data, or sensitive configuration.
- Heartbeats carry a monotonically increasing sequence or lease version so stale reports can be detected. Timeouts, lease duration, heartbeat interval, and probe thresholds are **TBD**.
- A failed readiness check must provide a stable reason class, for example `CONFIG_INVALID`, `VERSION_INCOMPATIBLE`, `SUBSYSTEM_UNAVAILABLE`, `CAPACITY_EXHAUSTED`, or `DRAINING`. Do not put secret values or unbounded exception text in reason codes.
- Health failure stops new allocation. Whether an active raid can continue, enter controlled abort, or requires immediate termination depends on failure class and approved gameplay/recovery policy.
- Health endpoints are operational signals, not authorization or anti-cheat mechanisms.

## 5. Matchmaking and allocation interface

The backend proposal defines logical `AllocateMatch` and `ReleaseAllocation` operations; the network proposal requires allocation-based admission. This section makes their server-facing contract explicit without choosing a wire protocol.

### Proposed operations

```text
AllocateMatch(AllocationRequest) -> Allocation
AcceptAllocation(allocation_id, lease_version, server_id) -> AllocationReceipt
RejectAllocation(allocation_id, reason_code, idempotency_key) -> AllocationReceipt
ReportRaidReady(allocation_id, raid_instance_id, readiness) -> ReadinessReceipt
ReportRaidTerminal(allocation_id, raid_instance_id, result_status,
                   idempotency_key) -> TerminalReceipt
ReleaseAllocation(allocation_id, reason_code, idempotency_key) -> ReleaseReceipt
```

`AllocationRequest` and resulting `Allocation` should minimally carry:

```text
allocation_id
idempotency_key
server_assignment
participant_roster[]        # canonical opaque participant references
raid_configuration_id
protocol/content compatibility identifiers
lease_version
expires_at
state: RESERVED | ACCEPTED | READY | ACTIVE | TERMINAL | RELEASED | EXPIRED
```

### Required semantics

- **Assignment:** Allocation is issued to a specific server identity/lease. Server verifies that it is the intended recipient. A client cannot submit or choose allocation contents.
- **Admission:** Before spawning/possessing a participant, the server verifies that the participant is in the assigned roster, the allocation is current and compatible, and the raid is in an admit-allowed state. Client-supplied identity or raid ID alone is insufficient.
- **Idempotency:** Repeated accept/reject/ready/terminal/release calls with the same operation key return the original logical outcome or a reconcilable current state; they must not create a second raid or settlement.
- **Expiry and stale messages:** An expired/released lease cannot start or rejoin a raid. Delayed reports are correlated to allocation and process instance and cannot overwrite a newer lease.
- **Capacity:** Server reports capacity in an owner-defined form, but matchmaking decides assignment policy. Exact capacity units, reservation behavior, and numeric limits are **TBD**.
- **Isolation:** Each allocation owns a distinct raid state boundary. Cross-raid actor, participant, result, or credential references are rejected.
- **Failure:** If allocation acceptance or acknowledgement times out, the caller queries/reconciles the existing allocation before retrying. It must not blindly create another allocation.
- **Privacy/security:** Use opaque IDs and the approved authenticated service identity. Do not replicate service credentials or expose private allocation metadata to clients.

Transport, authentication method, lease duration, protocol schema, retry/backoff, reservation timeout, and party/roster rules remain open decisions owned jointly by Matchmaking, Dedicated Server Operations, Identity, and Security.

## 6. Shutdown and failure contracts

### Graceful shutdown proposal

Shutdown is a state transition, not an immediate process kill:

1. Accept an authenticated, authorized shutdown request with a stable action/idempotency key and reason code.
2. Move the process to `DRAINING`; stop advertising allocation readiness and reject new allocations/admissions.
3. For an idle process, release its registration/lease and exit cleanly.
4. For an active raid, follow the approved policy: finish within an allowed drain window, or transition to a server-owned terminal/abort outcome. Never fabricate extraction, grant rewards from client claims, or silently discard known results.
5. Submit any terminal result with its original idempotency key. Report `PENDING`, `SETTLED`, `REJECTED`, or `RECONCILING` accurately.
6. Release the allocation only when terminal ownership and settlement/reconciliation handoff are recorded. If the drain deadline expires, report the failure/uncertain state and exit according to the forced-stop policy.
7. Emit shutdown start, completion/failure, reason class, and correlation IDs; flush bounded operational logs/telemetry where possible without blocking indefinitely.

Grace window, active-raid drain policy, result wait policy, and force-stop deadline are **TBD**. Operations, Raid/Extraction, Persistence/Inventory, and Product must agree before implementation.

### Failure classification and response

| Failure class | Proposed immediate behavior | Outcome authority |
|---|---|---|
| Invalid configuration, missing required subsystem, incompatible build/content | Fail startup/readiness closed; do not accept allocations. Emit sanitized diagnostics. | Operations/build owner |
| Allocation invalid, expired, duplicate, or unauthorized | Reject without spawning or mutating raid state; report stable reason and reconcile duplicates. | Matchmaking/Operations |
| Admission identity mismatch | Reject participant; do not expose roster details or trust the client identity. | Identity and raid server |
| Transient control-service or telemetry outage | Do not convert missing confirmation into success. Apply bounded retry/reconciliation; whether an active raid continues depends on the approved dependency policy. | Service owner per contract |
| Health degradation during an active raid | Stop new work; record degraded state; follow the approved continue/abort policy for that failure class. | Operations + Raid/Extraction |
| Settlement timeout/unknown response | Keep result pending, retry idempotently, reconcile by stable key; do not report durable success. | Inventory/Persistence |
| Settlement rejection or schema mismatch | Quarantine/reconcile; do not apply partial or fabricated grants. Preserve diagnostic reference. | Inventory/Persistence |
| Process crash/host loss | Treat active outcomes as uncertain. Invalidate/expire the server lease, prevent stale process reports from winning, and invoke approved recovery policy. | Operations + Matchmaking + Raid/Extraction |
| Network partition between process and allocation service | Do not accept new allocations without a valid lease. Active-raid continuation, lease grace, and fencing behavior require an explicit decision. | Operations + Matchmaking |
| Forced termination during finalization | Reconcile by stable raid/result key; duplicate delivery must return the original logical result. | Raid + Inventory/Persistence |

Do not assume exactly-once message delivery, durable in-memory state, automatic raid resumption, or automatic player compensation.

## 7. Logs, events, and metrics

### Structured logs and lifecycle events

Proposal: emit structured, versioned events with UTC event time, severity, event name/version, `server_id`, `process_instance_id`, `artifact_id`, allocation/raid correlation IDs where applicable, sequence/lease version, and a bounded reason/error class. Include participant/account identifiers only where specifically approved and access-controlled.

Minimum event families:

- Process start, configuration validation, registration, readiness changes, heartbeat/lease loss.
- Allocation received/accepted/rejected/expired/released and admission allowed/denied.
- Raid initialization, readiness, activation, phase transition, terminalization, and abort.
- Shutdown requested, draining, completion, timeout, and forced termination signal.
- Result submission, retry, receipt, rejection, reconciliation, and settlement completion.
- Dependency health transitions, invalid/stale messages, protocol mismatch, and recovery action.

Never log passwords, tokens, private keys, full authorization headers, secrets, or unrestricted player payloads. Sanitize exception text; use stable error classes and a separately protected diagnostic reference for details. Retention, privacy classes, access, sampling, and audit requirements are **TBD**.

### Metrics

Use low-cardinality labels (build/artifact, target, lifecycle state, reason class); do not use account, participant, raid, or allocation IDs as metric labels. Keep detailed correlation in access-controlled logs/traces.

| Metric family | Examples | Budget/threshold |
|---|---|---|
| Process lifecycle | Startup duration, readiness transition count, uptime, graceful/forced stops | **TBD** |
| Allocation | Requests, accept/reject/expiry counts, allocation setup duration, active allocations, capacity reported | **TBD** |
| Raid lifecycle | Initialization duration, active raid count, terminal/abort outcomes, raid duration | **TBD** |
| Health | Probe/heartbeat success, missed/stale sequence, degraded duration, dependency state | **TBD** |
| Settlement | Pending age/count, retry/rejection/reconciliation count, settled duration | **TBD** |
| Shutdown/recovery | Drain duration, drain timeout, crash/lease expiry, recovery actions and outcomes | **TBD** |
| Runtime resources | Process CPU/memory, game/network frame timing, actor count, network bytes/packets | **TBD; do not infer capacity** |
| Correctness/security | Admission failures by reason, duplicate/stale operation count, schema mismatch | **TBD** |

Operations and Telemetry owners define dashboards, alert routing, cardinality limits, sampling, retention, alert thresholds, and on-call ownership. Numeric performance, reliability, availability, and recovery budgets remain **TBD** until measured and approved.

## 8. Local development and test plan

The target declaration is present, but the engine submodule and toolchain are not currently available for verification. The commands below are Windows development instructions to try after those prerequisites are met; none has been validated here.

### Minimal local build and launch

1. Initialize the pinned Unreal Engine source submodule with authorized access, complete the engine setup, and build the UE 5.8 source engine and required Win64 C++ toolchain as described in the repository README and engine instructions. A source build supporting server targets is required. Record the engine revision and toolchain. Verify existing targets and audit the `proxima` module and plugins for server compatibility; this target does not prove they are server-safe.
2. From the project root, build the development server target:

   ```powershell
   & '.\UnrealEngine\Engine\Build\BatchFiles\Build.bat' proximaServer Win64 Development "-Project=$PWD\proxima.uproject" -WaitMutex
   ```

3. Before running a standalone packaged server, create an approved test map, ensure its dependencies are available, and cook and stage server content. Replace `/Game/Maps/YourTestMap` below with its actual long package name. This project currently supplies no such map. `RunUAT.bat` and the target-platform build prerequisites must come from the same source engine:

   ```powershell
   & '.\UnrealEngine\Engine\Build\BatchFiles\RunUAT.bat' BuildCookRun "-project=$PWD\proxima.uproject" -noP4 -server -noclient -serverplatform=Win64 -serverconfig=Development -build -cook -stage -pak -archive "-archivedirectory=$PWD\Saved\LocalServer" "-map=/Game/Maps/YourTestMap"
   ```

4. Locate the staged `proximaServer.exe` in the archive and run it with that same cooked map. Replace the executable path and map placeholder:

   ```powershell
   & '.\Saved\LocalServer\path\to\proximaServer.exe' /Game/Maps/YourTestMap -log -port=7777 -MULTIHOME=127.0.0.1
   ```

   Use an isolated local test machine/network, block external inbound traffic with the host firewall, and verify the actual listening interfaces before connecting a local test client. Loopback binding is a requested development setting, not a verified security boundary. Do not expose this process publicly or connect production accounts/services; authentication, allocation-based admission, and operational readiness are not established. Do not put credentials in command lines or logs. Stop the process after the test.

### Further validation plan

1. **Unblock reproducible build:** Complete the prerequisites above, build existing and server targets, and record exact engine revision and build environment.
2. **Approve architecture gates:** Review ownership/dependency matrices, target/module boundaries, server authority, allocation schema, health/readiness semantics, shutdown policy, and failure outcomes. Do not treat this proposal as implementation authorization.
3. **Validate the server target:** Compile/package locally alongside the client/editor configurations. Verify server-only modules and dependencies, configuration separation, artifact metadata, and repeatable startup. No infrastructure setup is implied.
4. **Single-machine smoke scenario:** Run a local dedicated process and one or more local clients in a development-only environment. Exercise startup/readiness, a synthetic or approved test allocation, roster admission/rejection, raid initialization, terminal result, settlement stub, release, and clean shutdown. Never connect local tests to production accounts or services.
5. **Contract tests:** Cover valid/invalid/expired/duplicate allocations; roster mismatch; build/content mismatch; stale lease sequence; readiness transitions; idempotent terminal/release requests; settlement pending/retry/rejection; and shutdown with idle, active, and finalizing raids.
6. **Failure injection:** Use local test doubles or controlled test seams to simulate unavailable identity/allocation/settlement endpoints, lost acknowledgements, process termination at each lifecycle phase, heartbeat gaps, malformed payloads, and incompatible schemas. Verify no fabricated success or duplicate grant.
7. **Networked integration tests:** Test authoritative admission/gameplay/result ownership, disconnect/reconnect behavior, server-side terminal ordering, and client/server version mismatch using the network owner's approved scenarios.
8. **Operational evidence:** Capture sanitized logs/events, readiness/health transitions, lifecycle metrics, artifact/build identity, test results, and reproducible commands. Record environment, workload, limitations, and distributions for any performance run. All budgets and pass/fail thresholds are **TBD** until approved.
9. **Release gate:** QA and operations review build provenance, contract tests, failure-injection evidence, recovery behavior, and privacy/security review before any release or deployment design is considered.

Local test doubles must preserve interface semantics and must not silently replace authoritative behavior. A passing local smoke test is not a hosting, production-readiness, availability, or scale claim.

## 9. Recovery decision list

The following decisions need named owners and explicit outcomes before production operations design. They are intentionally unresolved:

| Decision | Required owner(s) | Needed contract/evidence |
|---|---|---|
| Dedicated-server platform/configuration matrix, packaging and artifact signing/provenance | Build and Toolchain, CI/Release, Dedicated Server Operations | Verified reproducible `proximaServer` build, target dependencies, artifact metadata and compatibility policy |
| Process registration, authentication, heartbeat/lease and fencing semantics | Dedicated Server Operations, Matchmaking, Identity, Security | Sequence/lease expiry behavior; stale-process rejection; credential lifecycle |
| Capacity declaration and reservation/reuse policy | Dedicated Server Operations, Matchmaking, Performance | Capacity units, reservation lifecycle, safe reset criteria; budgets **TBD** |
| Allocation request/acknowledgement timeout and reconciliation | Matchmaking, Dedicated Server Operations | Idempotency keys, query-before-retry, expiry and duplicate handling |
| Active raid behavior when allocation/control service is unavailable | Raid/Extraction, Matchmaking, Dedicated Server Operations | Continue, pause, abort, or drain policy by failure class; no implicit success |
| Server crash/host loss outcome and player/item treatment | Raid/Extraction, Inventory, Persistence, Product | Terminal outcome, durable state assumptions, compensation policy, auditability |
| In-flight result durability, retry limits, and reconciliation ownership | Raid/Extraction, Inventory, Persistence, Dedicated Server Operations | Stable result identity, pending/rejected/reconciling states, duplicate-proof settlement |
| Graceful drain window and forced-stop behavior | Dedicated Server Operations, Raid/Extraction, Persistence | Active-raid completion/abort choice, result flush policy, stop deadline **TBD** |
| Raid resumption on a replacement process versus terminal abort | Raid/Extraction, Persistence, Matchmaking, Product | Required checkpoint state, recovery consistency, fencing, test evidence; resumption is not assumed |
| Process reuse/isolation between raid allocations | Dedicated Server Operations, Security, Performance | State reset proof, secret/data cleanup, memory/resource leak tests |
| Build/content/protocol compatibility and rollback | Build and Toolchain, Networking, Content, Operations | Compatibility matrix, rejection reason, safe rollback procedure |
| Readiness/health thresholds, alerting, and escalation | Dedicated Server Operations, QA, Telemetry | Probe semantics, numeric thresholds, dashboards and responder ownership; values **TBD** |
| Logs/metrics privacy, retention, access, and audit requirements | Telemetry, Security, Operations | Approved schema, classifications, retention and access controls |
| Numeric runtime, network, reliability, and recovery budgets | Performance, QA, Dedicated Server Operations, Product | Named workload/hardware and repeatable measurements; all budgets currently **TBD** |

No hosting provider, cloud topology, deployment platform, region, scale target, or numeric service-level commitment is selected by this document.

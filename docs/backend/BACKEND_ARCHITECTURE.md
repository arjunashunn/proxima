# Proxima Backend Architecture Proposal

**Status:** Design proposal — not implemented or production-deployable  
**Scope:** Service boundaries and first-raid interfaces  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [006_BACKEND_ARCH.md](../../.github/prompt_library/006_BACKEND_ARCH.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), and [RAID_FOUNDATION_SPEC.md](../design/RAID_FOUNDATION_SPEC.md)

This document defines proposed backend ownership for the first authoritative raid slice. It does not approve infrastructure, regions, vendors, cloud resources, hardware, pricing, or deployment patterns. PostgreSQL, Redis, Kubernetes, and all network transports are candidates to be selected and evidenced later.

## 1. Proposed service boundaries

| Service boundary | Accountable owner | Responsibilities | Must not own |
|---|---|---|---|
| **Identity and Account** | Identity and Accounts owner | Account lifecycle, canonical account/character IDs, session and token policy, party/social identity references, authorization decisions | Raid state, loot mutation, server allocation |
| **Persistence** | Persistence and Data owner | Durable account/world records, migrations, transaction/consistency policy, replay/reconciliation state, restore and audit policy | Gameplay outcomes or extraction validation |
| **Inventory and Settlement** | Inventory owner, with Persistence owner for durable storage | Item ownership, container state, transfer validation, raid-result settlement, currency/economy transaction policy | Match formation or dedicated-server lifecycle |
| **Matchmaking and Allocation** | Matchmaking owner, with Dedicated Server Operations owner | Party eligibility, queue/match formation, allocation requests, placement readiness, allocation lease | Player health, loot, extraction result |
| **Dedicated Server Operations** | Dedicated Server Operations owner | Server artifact registration, capacity/health, allocation lifecycle, shutdown and recovery coordination | Account data or final economic grants |
| **Telemetry** | Telemetry and Analytics owner | Event contracts, sequence validation, privacy/sampling, retention, operational metric definitions | Authoritative gameplay state or settlement decisions |
| **Operations and Administration** | Backend APIs and Administration owner | Administrative authorization, controlled raid/server actions, live operations workflow, audit and support tooling | Silent mutation of gameplay or persistence authority |

The Raid/Extraction owner remains authoritative for the raid lifecycle but is a gameplay service boundary, not an account or inventory service. The dedicated game server consumes backend interfaces; it does not become a durable persistence authority.

## 2. First-raid data authority

| Record or state | Authoritative writer | Proposed read models |
|---|---|---|
| Account and canonical character IDs | Identity and Account | All backend services |
| Session and party authorization | Identity and Account | Matchmaking, allocation, dedicated server |
| Match and allocation lease | Matchmaking / Allocation | Dedicated server, Operations |
| Raid instance, phase, participant state, extraction attempt | Dedicated raid server | Raid result and telemetry |
| Loot/container state during a raid | Dedicated raid server plus Inventory owner contract | Raid result snapshot |
| Final raid outcome and settlement reference | Inventory and Settlement | Result consumers and Operations |
| Immutable settlement/audit record | Persistence | Reconciliation and support tooling |
| Server health and lifecycle | Dedicated Server Operations | Allocation and Operations |
| Product/operational events | Telemetry | Analytics and Operations |

The final raid result is an immutable proposal from the raid server and becomes durable state only through the settlement contract. A dedicated server must not directly write arbitrary account or inventory records.

## 3. Candidate infrastructure

PostgreSQL, Redis, object or blob storage, queues, and Kubernetes are options requiring architecture review. No one is approved above another and no resource region, tier, replica count, retention period, or cost is assumed.

| Concern | Proposed candidate role | Decision owner | Not approved |
|---|---|---|---|
| Relational authoritative state | PostgreSQL candidate | Persistence and Data, with Security | Managed/unmanaged deployment, schema, HA/DR |
| Ephemeral session, queue, or allocation hints | Redis candidate | Matchmaking and Operations | Whether Redis is authoritative or merely cached |
| Durable result inbox/outbox or event transport | Queue candidate; technology TBD | Persistence and Telemetry | Broker choice, ordering, delivery, partitioning |
| Workload packaging and scaling | Kubernetes candidate | Platform/Operations | Cluster topology, cloud provider, autoscaling policy |
| Observability | Candidate stack TBD | Telemetry and Operations | Vendor, retention, cardinality, cost |

Scale targets are **TBD**: concurrent accounts, matches, raid instances, participants, extraction operations, result writes, event volume, availability objective, recovery objective, and latency objectives all require owner approval and hardware/network evidence.

## 4. First-raid interfaces

Interfaces below are logical contracts, not wire or language specifications. Request/response names and protocol selection require API and protocol owner review. All calls require a schema version and authorization context.

### 4.1 Identity and Account

```text
ResolveIdentity(session_id, account_id?) -> IdentityPrincipal

IdentityPrincipal
  account_id
  character_id?
  party_id?
  permissions[]
  session_state
  schema_version
```

- `ResolveIdentity` is the token/session validation boundary.
- Account and character IDs must be canonical and opaque to clients.
- Membership and party authorization must be revalidated for allocation and raid entry.
- First-slice party semantics are blocking decisions; if unsupported, a single-character participant model must be documented.

**Owner:** Identity and Accounts.  
**Failure boundary:** Invalid, expired, mismatched, or revoked sessions fail closed. Identity outages must not be converted into server-authorized anonymous sessions.

### 4.2 Matchmaking and Allocation

```text
CreateQueueTicket(CreateQueueRequest) -> QueueTicket

CancelQueueTicket(queue_ticket_id, idempotency_key) -> CancelResult

AllocateMatch(AllocationRequest) -> Allocation

ReleaseAllocation(allocation_id, reason, idempotency_key) -> ReleaseResult
```

```text
CreateQueueRequest
  account_id
  character_id?
  party_id?
  raid_config_version
  requested_at
  idempotency_key

QueueTicket
  queue_ticket_id
  state: QUEUED | MATCHED | EXPIRED | CANCELLED | FAILED
  allocation_id?
  server_endpoint?
  schema_version

Allocation
  allocation_id
  raid_config_version
  participant roster
  server_assignment
  expires_at
  state: RESERVED | ACTIVE | EXPIRED | RELEASED
```

- Allocation IDs and queue-ticket IDs are globally unique.
- Allocation is not evidence of successful settlement.
- Repeated allocation requests use stable idempotency keys.
- Server assignment must be capability and health checked according to policies owned by Operations.

**Owner:** Matchmaking for formation and party policy; Dedicated Server Operations for capacity and server assignment.  
**Failure boundary:** Queue or allocation timeouts produce deterministic cancellation or failure states. A server that dies after reservation must release or invalidate the lease rather than silently reuse it.

### 4.3 Raid lifecycle

The authoritative dedicated raid server owns the lifecycle defined in the Raid Foundation Specification.

```text
RaidEnter(allocation_id, participant_identity, idempotency_key) -> RaidMembership

ExtractionStart(raid_instance_id, participant_id, extraction_id,
               request_sequence, idempotency_key) -> ExtractionAttempt

ExtractionCancel(raid_instance_id, participant_id, extraction_attempt_id,
                reason, idempotency_key) -> ExtractionAttempt

FinalizeRaid(raid_instance_id, participant_id,
             raid_result, idempotency_key) -> RaidResultReceipt
```

```text
RaidResult
  raid_instance_id
  participant_id
  account_id
  character_id?
  outcome: EXTRACTED | KILLED | DISCONNECTED | ABORTED | SERVER_STOPPED
  loot_commit_reference?
  result_version
  server_finalized_at
  idempotency_key
```

- `ExtractionStart` is validated only by the raid server using participant state, zone occupancy, endpoint policy, and terminal-state checks.
- `FinalizeRaid` creates an immutable result once. Repeated result delivery returns the original result or an equivalent receipt.
- Elimination and extraction completion ordering uses server sequence or monotonic state, not client clock state.

**Owner:** Raid and Extraction, consuming Combat, Inventory, Matchmaking, Networking, and Telemetry contracts.  
**Failure boundary:** Uncertain extraction or settlement state is reconciled; no fabricated success or duplicate grant is allowed.

### 4.4 Inventory and Raid Settlement

```text
ValidateRaidInventory(raid_instance_id, participant_id,
                      loot_snapshot, idempotency_key) -> InventoryValidation

SettleRaidResult(RaidResult, idempotency_key) -> SettlementReceipt

ReconcileSettlement(settlement_id) -> SettlementState
```

```text
SettlementState
  settlement_id
  state: PENDING | COMMITTED | REJECTED | RECONCILING | REVERSED
  raid_result_reference
  resulting_records[]
  retry_count
  last_error_class
  schema_version
```

- Loot mutation must be validated against item ownership and an approved item schema.
- Settlement must be atomic or produce a durable, reversible reconciliation state.
- Repeated `SettleRaidResult` calls with the same idempotency key return the original logical outcome.
- Unknown or unsupported schema versions are quarantined or rejected, never partially applied.
- Currency, economy, and insurance behavior is out of first-scope unless explicitly added to the raid contract.

**Owner:** Inventory and Settlement for transaction rules; Persistence for durable storage.  
**Failure boundary:** Persistence failure leaves settlement `PENDING`/`RECONCILING`, never a success notification. Reversal policy is required before implementation.

### 4.5 Dedicated Server Operations

```text
RegisterServer(server_artifact, build_id, capabilities) -> ServerRegistration

Heartbeat(server_id, lease_id, health, capacity) -> HeartbeatReceipt

RequestServerStop(server_id, allocation_id, reason,
                  idempotency_key) -> StopRequest

ReportServerTerminal(server_id, allocation_id, reason,
                     recovery_reference, idempotency_key) -> ReportReceipt
```

- Heartbeats are liveness signals and must not mutate accounts or raid outcomes.
- Server stop requests must cause the raid server to enter `Stopping`, reject new extraction starts, and produce deterministic in-flight results.
- The first-slice restart/recovery owner is TBD.

**Owner:** Dedicated Server Operations.  
**Failure boundary:** Expired server leases are released by the allocation owner. Raid shutdown and persisted reconciliation remain separate and are triggered with auditable reason codes.

### 4.6 Telemetry

```text
EmitServerEvent(event_envelope) -> EventReceipt

EventEnvelope
  event_name
  event_version
  event_time
  sequence_id
  correlation_ids[]
  account_id?        # only if approved
  raid_instance_id?
  participant_id?
  payload
  privacy_class
```

Required first-slice event families: allocation, queue timeout, raid lifecycle, extraction, combat terminal result, settlement, server heartbeat/stop, reconnect/disconnect, invalid request, and reconciliation.

**Owner:** Telemetry and Analytics.  
**Failure boundary:** Telemetry delivery failure must not block or fabricate gameplay authority. Privacy classification and sampling are not a reason to remove server/settlement safety signals.

### 4.7 Operations and Administration

```text
LookupRaid(raid_instance_id) -> RaidDiagnosticView

LookupSettlement(settlement_id) -> SettlementState

RequestControlledShutdown(allocation_id, reason, idempotency_key) -> StopResult

ReportAbuse(case_reference, evidence_reference, idempotency_key) -> AbuseReceipt
```

- All administrative actions require role/permission evidence and immutable audit records.
- Administrative tools may request stop/reconcile actions but must not overwrite raid or settlement authority without a documented recovery workflow.
- Moderation outcomes, player bans, and appeal workflows require Security and Moderation policy review.

**Owner:** Backend APIs and Administration.  
**Failure boundary:** Denied or failed admin actions must be recorded and have no gameplay side effects.

## 5. Failure and idempotency boundaries

| Operation | Idempotency key | On timeout or retry | Terminal owner |
|---|---|---|---|
| Queue create/cancel | Caller or ticket key | Lookup existing logical operation; never create duplicate tickets | Matchmaking |
| Allocation create/release | Allocation key | Reconcile reservation and lease state | Matchmaking/Operations |
| Raid entry | Allocation/participant key | Read existing membership; stale endpoint cannot join | Raid server |
| Extraction start/cancel | Attempt key | Preserve one active attempt or authoritative cancellation | Raid server |
| Raid finalization | Raid result key | Return original final result/receipt | Raid server; Settlement |
| Inventory settlement | Settlement key | Durable pending/reconciling state; retry safely | Inventory/Persistence |
| Server stop/report | Allocation/server key | Preserve original reason and lifecycle transition | Operations/Raid server |
| Telemetry emission | Event ID/sequence | Retry according to policy or quarantine; no gameplay retry side effects | Telemetry |
| Administration | Action key | Return original action/audit receipt or explicit denied state | Operations |

No exactly-once transport assumption is made. The design requires stable keys and reconcilable state, with durable-at-least-once delivery as a candidate semantics, subject to owner approval.

## 6. Consistency and persistence proposal

The proposed failure boundaries are:

- **Identity:** token/session decisions are atomic enough for authorization at the call boundary; revocation propagation delay is a blocking policy decision.
- **Allocation:** allocation and server assignment must be a recoverable transaction or durable state machine. Redis or another cache may accelerate reads but cannot independently own the allocation lease until that decision is approved.
- **Raid lifecycle:** the raid server is authoritative in process and must emit a durable finalization request before declaring terminal success.
- **Settlement:** account inventory mutations and the settlement record should be committed together, or a reversible reconciliation record must exist before external success is reported.
- **Telemetry:** analytics delivery is not authoritative; event loss and ordering tolerances require policy.
- **Recovery:** restore, replay, and crash consistency are owned by Persistence and Operations; recovery limits are TBD.

Database schema, migration tooling, backup/restore, encryption, retention, sharding, HA, and replication are not decided. Redis is not assumed to be durable or transactional.

## 7. Security boundary

- Every backend call has authenticated principal and authorization context.
- The raid server validates extraction and loot outcomes; clients are untrusted.
- Session, party, raid allocation, and participant identities must be cross-checked.
- Administrative and moderation actions require least privilege, audit, and explicit owner approval.
- Item snapshot and result payload integrity must be protected against replay and schema mismatch.
- Secret handling, key rotation, transport security, and data classification require Security owner policy.
- Telemetry must not leak unauthorized account, party, location, or moderation data.

The baseline authorizes no external accounts or services.

## 8. Operations and observability

Minimum proposed operational views:

- Queue depth and age
- Allocation success, timeout, cancellation, and lease expiration
- Raid creation, active count, abort/stop, extraction, and terminal outcomes
- Settlement PENDING/COMMITTED/REJECTED/RECONCILING counts and age
- Settlement retry and reconciliation failures
- Server registration, heartbeat, health, capacity, and shutdown
- Invalid authorization/request attempts
- Telemetry delivery/lag/quarantine
- Recovered server/raid result events

Service levels, alert thresholds, dashboards, retention, on-call ownership, and regional strategy are **TBD**. Alert ownership belongs to Operations and Telemetry; no numeric threshold or availability objective is invented.

## 9. Scale and recovery decisions

The following targets cannot be produced from repository evidence and are intentionally recorded as TBD:

- Target concurrent users and matches
- Target raid duration and participant count
- Queue and allocation latency
- Extraction request throughput
- Raid and settlement result volume
- Persistent account/inventory write volume
- Telemetry event volume and cardinality
- Server CPU, memory, bandwidth, tick, and player limits
- Availability target
- Recovery point objective
- Recovery time objective
- Retry windows and backoff
- Reconnect grace period
- Regional placement and failover
- Resource and cost limits
- Retention and backup cadence

Decision owners must publish numeric targets and evidence before production architecture approval.

## 10. Decision ownership

| Decision | Accountable owner | Required before |
|---|---|---|
| Canonical account/character/session model | Identity and Accounts | Raid entry and settlement |
| Party eligibility and session reuse | Identity and Matchmaking | Queue and allocation |
| Allocation/lease semantics | Matchmaking and Dedicated Server Operations | Server assignment |
| Durable data technology and schema | Persistence and Data | First persistence implementation |
| Redis/cache authority and invalidation | Persistence, Matchmaking, Operations | Any queue/session/cache deployment |
| Kubernetes/runtime topology | Platform/Operations owner, to be assigned | Any workload deployment |
| Atomic settlement semantics | Inventory and Persistence | Raid result settlement |
| Inventory and loot loss policy | Inventory, Loot/Rewards, Product owner | First raid rewards |
| Downed/revival/disconnect policy | Gameplay/Combat and Raid/Extraction | Terminal-state contract |
| Server stop/restart/recovery policy | Dedicated Server Operations and Raid/Extraction | Abnormal raid handling |
| Telemetry taxonomy, privacy, retention | Telemetry/Analytics and Security | Event implementation |
| Administration/moderation policy | Backend Administration and Security/Moderation | Admin tooling |
| Numeric scale, hardware, latency and availability | Performance and Operations | Implementation acceptance |
| Deployment region/provider/DR | Operations and Architecture approval | Infrastructure design |

## 11. Acceptance for the first raid slice

This backend proposal is ready for implementation only when:

1. The identity, participant, and allocation contracts have named owners and approved schemas.
2. The raid server, inventory, and persistence boundaries prohibit direct cross-authority writes.
3. Raid result and inventory settlement idempotency keys and reconciliation states are approved.
4. Disconnect, server stop, retry, and crash behavior are deterministic and tested.
5. Telemetry captures lifecycle and settlement failures without changing gameplay authority.
6. Security and abuse tests cover replay, identity mismatch, invalid extraction, and duplicate settlement.
7. Scale, latency, availability, and recovery targets are set and supported by evidence.
8. PostgreSQL, Redis, Kubernetes, transport, and other infrastructure choices are explicitly selected and reviewed as proposals rather than assumed.

This is a design proposal only. It authorizes no infrastructure and no production deployment.

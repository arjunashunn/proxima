# Persistence Foundation

**Status:** Design proposal — not implementation-approved or production-deployable  
**Scope:** Durable player and world state, raid-result settlement, reconciliation, schema evolution, and recovery for the first raid slice  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [006_BACKEND_ARCH.md](../../.github/prompt_library/006_BACKEND_ARCH.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [BACKEND_ARCHITECTURE.md](BACKEND_ARCHITECTURE.md), [INVENTORY_FOUNDATION.md](../design/INVENTORY_FOUNDATION.md), and [RAID_FOUNDATION_SPEC.md](../design/RAID_FOUNDATION_SPEC.md)

This document is a persistence and data contract, not a deployment design. PostgreSQL and Redis are unapproved candidate technologies. Object/blob storage, queues, caches, relational stores, and other infrastructure require separate architecture and evidence-based approval. No cloud region, tier, vendor, availability target, capacity, or production deployment is claimed.

## 1. Canonical data ownership

One subsystem owns each durable or authoritative state class. Consumers may cache or project that state but may not mutate it outside the owner.

| State class | Canonical writer/owner | Canonical invariants | Permitted read models |
|---|---|---|---|
| Account, character, session and authorization identity | Identity and Accounts | Stable account/character IDs; session and authorization decisions are time-bounded and auditable | All persistence consumers, subject to privacy and authorization |
| Raid allocation and server lease | Matchmaking and Dedicated Server Operations | One recoverable allocation or lease lifecycle; terminal reason is auditable | Allocation lookup, raid entry, Operations |
| Live raid instance, participant and extraction state | Raid and Extraction via the authoritative dedicated server | Server sequence and lifecycle state are authoritative; client state is untrusted | Raid diagnostics and telemetry |
| Raid-local containers and loot snapshot | Raid server, under Inventory rules | A raid-local item has one container state; snapshot is server-produced and immutable after freeze | Settlement validation and raid audit |
| Account inventory and container state | Inventory and Settlement | Item, container, quantity and state transitions satisfy Inventory rules | Player inventory reads and reconciliation |
| Raid result | Raid and Extraction produces it; Persistence durably records its settlement proposal | One immutable proposal per raid participant/key; payload and schema are frozen | Result lookup, audit and reconciliation |
| Settlement and reversal/reconciliation state | Persistence, driven by Inventory settlement policy | Mutation and settlement record are atomic or have a reversible durable state | Support tooling and authorized administration |
| Item and live configuration definitions | Content Definitions and Balance; LiveOps controls delivery | Stable IDs and approved schema versions; incompatible definitions fail closed | Inventory validation, clients and servers |
| Operational audit and telemetry events | Persistence owns only safety/reconciliation records; Telemetry owns product events | Audit access is authorized and append correlation is preserved | Operations and authorized support |

The canonical account/character identity model, loss policy, item instance policy, and exact state of account inventory are blocking decisions. Persistence must not infer or create those policies.

### Ownership boundaries

- The dedicated raid server may durably enqueue or emit a final raid proposal, but it may not write account, character, or arbitrary inventory records.
- Inventory may validate and request mutations. It may not bypass Persistence's transaction and reconciliation rules.
- Persistence owns storage, migration, replay/reconciliation records, backup/restore evidence, and durable uniqueness. It does not decide extracted loot, inventory loss, or raid success.
- Identity owns account and character identifiers. Persistence stores references and integrity constraints only; it does not become a second identity provider.
- Telemetry is never authoritative evidence of settlement. It may be used to detect, correlate, and diagnose persistence failures.
- Administrative tooling may request controlled reconciliation or stop actions, but may not overwrite canonical state outside an audited recovery workflow.

## 2. Canonical persistence records

The following conceptual records are sufficient for architecture and acceptance; field names and physical schemas remain TBD.

```text
PersistenceEnvelope
  record_id
  schema_domain
  schema_version
  operation_id
  server_sequence
  created_at_authoritative
  authorization_context
  integrity_digest?

RaidSettlement
  settlement_id
  raid_instance_id
  participant_id
  account_id
  character_id?
  outcome
  loot_commit_reference
  result_schema_version
  finalization_sequence
  idempotency_key
  state
  state_reason
  created_at
  updated_at
  audit_reference

IdempotencyRecord
  operation_type
  idempotency_key
  canonical_request_digest
  logical_record_ref
  accepted_state
  original_receipt
  schema_version
  expires_at?

ReconciliationRecord
  reconciliation_id
  settlement_id
  recovery_action_key
  prior_state
  resulting_state
  reason_code
  evidence_reference
  performed_by_or_service
  performed_at
```

Physical key and column choices, uniqueness constraints, encryption, data types, and partitioning are implementation decisions, not this foundation. Account and settlement keys must prevent duplicate logical application.

## 3. Raid-result settlement and reconciliation

### 3.1 Settlement state machine

```text
PROPOSED -> PENDING -> COMMITTED
             |            |
             +-> REJECTED +-> RECONCILING -> COMMITTED
                                      |-> REJECTED
                                      |-> REVERSED
```

`PROPOSED` is server-only or unreconciled ingress state and is not a successful player outcome. `PENDING` means receipt is durable but the inventory/account mutation is not confirmed. `COMMITTED` is the terminal success state after authoritative mutation and settlement-record commit. `REJECTED` means validation or approved policy found no valid mutation. `RECONCILING` means the system cannot determine or complete the intended state safely and requires deterministic recovery. `REVERSED` means an approved, audited recovery reversed a previously committed mutation.

No state transition may bypass authorization, payload validation, or an audit reason code. `REVERSED` is not silently implied by retry or timeout.

### 3.2 Settlement sequence

1. The raid server completes the extraction or terminal raid transition and freezes a participant loot snapshot/reference.
2. The raid server emits an immutable raid result containing raid, participant/account, outcome, loot reference, result schema, server sequence, and stable settlement idempotency key.
3. Persistence durably records receipt and assigns or retains `PENDING`/reconciliation state before success is reported.
4. Inventory validates identity, item definitions, quantities, ownership, capacity/stack policy, and supported result/schema versions.
5. For a valid result, Persistence commits the account inventory mutation and `COMMITTED` settlement record together, or commits an equivalently reversible reconciliation artifact before reporting success.
6. Invalid or unsupported input becomes `REJECTED` or `RECONCILING` under explicit policy. Unknown or mismatched schemas are quarantined; they are never partially applied.
7. The settlement receipt is returned only after the durable logical outcome is known. The raid server and client receive no fabricated success.
8. Retried delivery returns the original receipt or current reconciliable state. It never replays the mutation or invents a new receipt.

### 3.3 Terminal and recovery outcomes

The approved Killed, Disconnected, Abandoned, and ServerStopped loss policy remains blocking product policy. Persistence implements only validated policy decisions received from Inventory, Loot/Rewards, and Raid/Extraction.

Recovered server state may re-propose a result. Reconciliation must bind the same raid instance, participant, server result sequence, and idempotency key to the original payload. A conflicting server proposal is quarantined rather than merged or overwritten.

Server crash after result finalization but before durable receipt requires the server or approved recovery process to re-propose the result. Server crash after commit but before client notification remains a committed and idempotently retryable result. Persistence commit must precede external success notification.

No item can move from `LOST` or `REJECTED` to `EXTRACTED` through retry. A reversal requires an approved reversal workflow and must preserve the original audit chain.

## 4. Idempotency and replay

The design assumes at-least-once delivery, not exactly-once transport. Durable idempotency records are required for mutations that can change canonical state.

| Operation | Stable key | Canonical retry behavior |
|---|---|---|
| Raid finalization | Raid result key plus raid/participant identity | Return original result or receipt; never create a second raid outcome |
| Inventory transfer/pickup/drop | Participant plus request sequence plus transfer key | Return original transfer receipt and state version |
| Inventory swap | Swap key | Return original atomic result or explicit reconciliation state |
| Loot snapshot freeze | Raid result key plus participant key | Return or recover the same snapshot reference |
| Raid settlement | Settlement key | Return original outcome or current PENDING/RECONCILING/COMMITTED/REJECTED state |
| Reconciliation action | Settlement key plus recovery action key | Perform at most once; repeat returns original recovery receipt |
| Administrative recovery | Authorized action key | Return original audit/action receipt or explicit denied state |

For a repeated key, the canonical request digest must match the original supported payload. Same-key/different-payload requests are rejected or quarantined. A changed payload requires a new key and, where terminal state is involved, separate approved recovery.

Idempotency records and canonical mutations must share a durable uniqueness boundary. Retention and expiry for idempotency records are **TBD**; before expiry, replay safety must remain guaranteed for all in-flight and settleable raid results.

## 5. Schema, version, and migration strategy

### 5.1 Envelope and compatibility

Every persisted record and backend payload carries a domain identifier, payload schema version, record operation identity, and server sequence or equivalent ordering field. Schema-major incompatibility fails closed. Unknown minor or optional fields require an explicitly approved compatibility rule.

Supported versions are published and registry-backed. A service must reject unsupported versions before applying writes or starting partial settlement. Quarantine data must retain the original bytes or digest, reason, and correlation ID according to approved data-classification policy.

### 5.2 Migration policy

The migration strategy is:

- Append-only, reviewed, ordered migrations with immutable identifiers.
- Expand-contract evolution: add compatible structures first, migrate and validate data, dual-run only if required and approved, then remove obsolete structures.
- No migration may silently transform unsupported raid, inventory, or settlement state.
- Data migrations are transactional or resumable, with progress and audit evidence.
- Application versions and supported persistence schema ranges are recorded together.
- Rollback is a tested forward migration or data restore strategy, not an assumption that database rollback undoes external effects.
- Migration on live data is blocked until a compatibility window, maintenance/traffic policy, backup point, and verification plan are approved.
- Every migration has a preflight check, reversible or compensating action when feasible, row/write bounds, and post-migration validation.

Physical technology, migration tooling, migration registry, and index/partition strategy are not selected. A PostgreSQL candidate would require a selected migration tool and evidence; Redis does not satisfy durable schema or settlement authority. No candidate is approved as a production choice.

### 5.3 Data lifecycle

Account and character records use the canonical identity lifecycle approved by Identity. Raid-local records may be recoverable but are not the canonical inventory. Settlement records, audit evidence, and reversal records follow a retention policy that must preserve replay and support needs.

Retention, deletion, legal/privacy holds, cold storage, aggregation, and cross-region copying are **TBD** and require Security, Privacy, Operations, and Product approval. Defining technical retention is not permission to retain player data beyond policy.

## 6. Consistency decisions

These are consistency boundaries, not a claim that every store or transport provides them.

| Boundary | Required decision |
|---|---|
| Account inventory mutation | Strong atomicity with the settlement or reversal record. Partial committed state is prohibited. |
| Raid-local transfer | Single-server authoritative serialization. Concurrent mutations use server state sequence, at most one accepted receipt, and conflict/retry results. |
| Raid result to settlement | Durable at least once with a durable result inbox or equivalent. No exactly-once network assumption. |
| Allocation/lease | Recoverable durable state or documented lease fencing. Cache candidates may accelerate reads but cannot independently grant authority. |
| Canonical identity | Authorization reads must use identity owner rules; stale cache use requires bounded, approved propagation semantics. |
| Telemetry | Best-effort or loss-budgeted delivery is acceptable only for non-authoritative observations. It must not create state or replace audit. |
| Reconciliation | Serialized by settlement key. Recovery actions are audited and idempotent; conflicting evidence is quarantined. |

Linearizable reads are required for authorization-sensitive and settlement-sensitive operations. Weaker projection reads are permitted for UI, analytics, and diagnostics if stale/error states are visible. Numerical SLA targets for read, write, and reconciliation latency are **TBD**.

Redis may be considered for ephemeral hints or cache acceleration only. It is not assumed to be transactional or durable and may not independently hold settlement, inventory, or replay authority.

## 7. Backup, restore, and disaster recovery

Before production approval, the responsible owner must document and test:

- Backup scope and ownership for each canonical data class.
- Backup cadence, encryption, access controls, and verified restoration procedure.
- Recovery point objective and recovery time objective; both are **TBD**.
- Replica consistency, regional strategy, and failover or split-brain policy.
- Restore isolation for account/inventory and settlement data.
- Correlation and sequence replay after restore.
- Frozen raid result and idempotency rehydration.
- Quarantine handling for records with unsupported schemas.
- Data retention and purge behavior during restore and long-running recovery.
- Operator authorization and two-person or audited approval for destructive recovery.

Backups restore data only. They do not prove settlement correctness. Restore validation must compare canonical inventory, settlement state, idempotency records, and reconciliation evidence, then reject or reconcile any inconsistent state. If the recovery point cannot satisfy replay guarantees, persistence remains uncertain and success notifications stay blocked.

Object/blob storage may be considered only for approved immutable evidence or payload snapshots. It is not automatically backup or a canonical database.

## 8. Availability and failure behavior

Availability objective, recovery objective, scale limits, latency budgets, retry windows, and alert thresholds are **TBD**. No numeric SLAs are inferred.

When persistence is unavailable:

- Raids remain gameplay-authoritative in process only as allowed by the raid server.
- Extraction or terminal proposals must be durably preserved or explicitly marked unreconciled; no fabricated success notification is allowed.
- Inventory mutations are not reported as committed.
- Existing canonical data is not partially mutated.
- Retries use stable keys and bounded, approved backoff.
- Operations receive a correlated failure signal according to the operations policy.

When a store is degraded:

- Cache loss must not cause a cache to become authority or trigger duplicate writes.
- Queue loss must not be counted as state loss without explicit durable receipt/recovery policy.
- Replay cannot bypass server, identity, inventory, or schema validation.
- Telemetry loss must not change raid or settlement state.

## 9. Required failure tests

The first raid persistence foundation is incomplete until evidence covers, at minimum:

### Unit and state-machine tests

- Every RAID settlement transition and invalid transition.
- Same-key same-payload returns original receipt.
- Same-key different-payload is rejected or quarantined.
- Canonical inventory mutation plus settlement commit behavior.
- Rejected/unsupported schema produces no account mutation.
- Reversal is idempotent and preserves original audit state.
- Request sequence and stale-result handling.

### Integration and crash tests

- Raid crash after extraction hold completion and before persistence.
- Persistence receipt commit before client notification.
- Persistence failure after raid finalization.
- Inventory validation failure after result finalization.
- Duplicate result delivery across timeout/reconnect/restart.
- Inventory mutation conflict with concurrent account operation.
- Reconciliation after crash in `PENDING` or `RECONCILING`.
- Server stop/abandon with deterministic terminal settlement.
- Killed/elimination racing with extraction commit.

### Storage and recovery tests

- Backup and restore of canonical settlement and idempotency data.
- Restore at the agreed recovery point with replay and sequence verification.
- Replica/leader loss and split-brain simulation, where infrastructure is approved.
- Migration rollback or forward-fix after partial migration.
- Unsupported or malformed schema record is quarantined, not partially applied.
- Restore purge/retention verification for privacy and replay requirements.

### Security and abuse tests

- Forged raid/account/character, loot, quantity, container, or settlement payload.
- Replay of terminal or inventory operations.
- Mismatched identity or stale authorization.
- Conflicting payload under an existing key.
- Administrative mutation without approved authorization or audit.
- Poisoned or duplicated item/schema IDs.
- Duplicate inventory grant through repeated settlement or reconciliation.
- Telemetry spoofing or omission that attempts to conceal persistence failure.

### Scale and operational tests

Scale values are TBD. Evidence must nevertheless measure and report:

- Concurrent raid results and settlement write volume.
- PENDING/RECONCILING count and age under failure injection.
- Retry/reconciliation throughput and duplicate prevention.
- Migration duration and application compatibility.
- Backup duration, restore duration, and recovery evidence.
- Store failover, cache loss, queue loss, and replay behavior when technology is approved.

## 10. Decision register

The following remain blocking:

| Decision | Accountable owner | Required before |
|---|---|---|
| Canonical account/character/session schema | Identity and Accounts | First persisted raid identity |
| Account inventory schema and item instance policy | Inventory and Persistence | First inventory write |
| Killed, disconnected, abandoned and server-stop loss policy | Inventory, Loot/Rewards, Raid/Extraction, Product | Final raid settlement behavior |
| Durable technology and store topology | Persistence and Architecture approval | Store implementation |
| Redis authority and invalidation, if used | Persistence, Matchmaking, Operations | Any cache/session/queue design |
| Migration tooling and compatibility window | Persistence and Build/Operations | First schema migration |
| Atomic settlement implementation | Inventory and Persistence | Raid result commit |
| Reversal and reconciliation authority | Persistence and Operations | Operational recovery workflow |
| Backup/restore, RPO, RTO and regional failover | Operations, Persistence, Security | Production architecture review |
| Retention, privacy, purge and audit requirements | Security, Privacy, Operations, Telemetry | Data implementation |
| Scale, latency, availability and cost targets | Performance and Operations | Evidence-based acceptance |

## 11. Acceptance summary

The persistence foundation is ready for implementation only when:

1. Canonical writers and account/inventory/raid/settlement records have approved schemas.
2. Raid settlement is atomic or explicitly reversible and never partially grants inventory.
3. Stable idempotency keys and same-key/different-payload behavior are enforced.
4. Supported schema versions and migration compatibility are tested.
5. Backup, restore, replay, reconciliation, and data-loss boundaries are evidenced.
6. Cache, queue, relational store, and deployment candidates are separately selected and reviewed.
7. Numeric scale, SLA, retention, RPO/RTO, and cost targets are replaced from TBD with approved evidence.
8. Failure, crash, replay, migration, restore, and abuse tests produce repeatable pass/fail evidence.

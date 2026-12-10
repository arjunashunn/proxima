# Matchmaking Foundation

**Status:** Design proposal - not implemented or production-deployable  
**Scope:** First-raid party formation, readiness, queue, allocation, and admission  
**Subsystem owner:** #28 Matchmaking

**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [006_BACKEND_ARCH.md](../../.github/prompt_library/006_BACKEND_ARCH.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [BACKEND_ARCHITECTURE.md](BACKEND_ARCHITECTURE.md), and [RAID_FOUNDATION_SPEC.md](../design/RAID_FOUNDATION_SPEC.md).

`docs/backend/IDENTITY_ACCOUNTS_FOUNDATION.md` is not present. This document therefore records the required identity dependency as **pending** rather than replacing or defining it. It may only be implemented after the Identity and Accounts owner publishes the canonical account, character, session, and party authorization contracts.

This specification defines matchmaking state and transitions for the original first raid. It does not choose a cloud provider, hosting technology, region, queue broker, cache, database, or deployment topology. It does not invent player capacity, raid population, latency, availability, retry, or reconnect targets. Dedicated-server creation, process lifecycle, capacity, health, heartbeats, and shutdown remain owned by Dedicated Server Operations.

## 1. Ownership and authority

| State or decision | Authoritative owner | Consumers |
|---|---|---|
| Party membership and leader role | Matchmaking, with Identity and Accounts | Queue admission, allocation roster |
| Party readiness | Matchmaking | Queue creation and allocation eligibility |
| Queue eligibility and ticket state | Matchmaking | Allocation formation, client status |
| Match formation and allocation reservation | Matchmaking | Raid server and Operations |
| Server assignment and server health | Dedicated Server Operations | Matchmaking allocation |
| Allocation lease and server admission | Matchmaking; lease accepted by raid server | Client handoff and Raid Lifecycle |
| Raid phase and participant terminal state | Raid and Extraction server | Settlement and telemetry |
| Final raid result and reward settlement | Raid and Extraction, Inventory, and Persistence | Account state and clients |

Matchmaking must not mutate account state, loot, raid outcomes, or the dedicated-server process. The Identity and Accounts service supplies authorization evidence; it does not become a queue or allocation authority.

## 2. Logical entities

### 2.1 Party

```text
Party
  party_id
  schema_version
  state: FORMING | QUEUED | MATCHED | DISBANDED
  leader_account_id
  members[]
  raid_config_version
  idempotency_key
  updated_sequence
```

```text
PartyMember
  account_id
  character_id
  membership: ACTIVE | LEFT | REMOVED
  readiness: NOT_READY | READY | INELIGIBLE
  joined_sequence
```

- A party has one current leader and one or more active members.
- A canonical account and character pair is the admitted roster identity.
- Party membership must be revalidated against Identity and Accounts before queue and allocation use.
- Only Matchmaking may assign a member's queue-related readiness.
- A removed or disconnected member is not silently replaced after allocation.
- Party identity is opaque to clients and must not be inferred from character identifiers.
- Split and merge behavior is product policy: the first slice may only queue at party or single-player scope as explicitly selected below.

### 2.2 Readiness snapshot

```text
ReadinessSnapshot
  party_id?
  participant_id
  account_id
  character_id
  state: NOT_READY | READY | INELIGIBLE
  raid_config_version
  reasons[]
  identity_revision
  party_revision
  observed_at_sequence
  schema_version
```

Readiness is a snapshot, not an implicit invitation to enter the server. Reasons are stable codes, not free-form strings. Minimum reason classes are identity-invalid, session-expired, party-ineligible, character-ineligible, configuration-mismatch, and leader-or-policy-required.

Readiness validity ends on session revocation, party membership revision, character revision, raid configuration revision, or allocation terminal transition. A stale snapshot cannot create a ticket or admit a participant.

## 3. Party and readiness state contracts

```mermaid
stateDiagram-v2
    [*] --> FORMING
    FORMING --> QUEUED: all required members ready
    QUEUED --> MATCHED: allocation reserved
    QUEUED --> FORMING: queue eligibility lost
    MATCHED --> [*]: allocation becomes terminal
    FORMING --> DISBANDED: party dissolved
    QUEUED --> DISBANDED: party dissolved
```

Per-member readiness may transition:

```mermaid
stateDiagram-v2
    [*] --> NOT_READY
    NOT_READY --> READY: member satisfies current policy
    READY --> NOT_READY: member withdraws or snapshot expires
    READY --> INELIGIBLE: identity, party, or configuration fails
    NOT_READY --> INELIGIBLE: validation fails
    INELIGIBLE --> NOT_READY: eligibility can be reestablished
```

The first slice requires:

- A party or a solo participant may queue.
- Every member admitted to the roster must be `READY` for the queue ticket to remain eligible.
- The party leader may create or cancel the party's queue request.
- A ready member may withdraw readiness or leave the party.
- If membership or readiness becomes invalid while queued, Matchmaking invalidates or updates the ticket deterministically and notifies the affected members.
- Late joins are rejected after a party enters `MATCHED`; they cannot be silently appended to an existing allocation.
- The minimum and maximum party size are product configuration values, not assumptions in this contract.

## 4. Queue contracts

```text
CreateQueueRequest
  requester_account_id
  requester_character_id
  party_id?
  participant_roster[]
  raid_config_version
  requested_at_sequence
  idempotency_key
```

```text
QueueTicket
  queue_ticket_id
  party_id?
  participant_roster[]
  raid_config_version
  state: QUEUED | MATCHED | EXPIRED | CANCELLED | FAILED
  allocation_id?
  created_sequence
  updated_sequence
  terminal_reason?
  schema_version
```

Logical operations:

```text
CreateQueueTicket(CreateQueueRequest) -> QueueTicket
CancelQueueTicket(queue_ticket_id, idempotency_key) -> QueueTicket
GetQueueTicket(queue_ticket_id) -> QueueTicket
UpdateReadiness(ReadinessSnapshot, idempotency_key) -> ReadinessSnapshot
```

Queue ticket transitions:

```mermaid
stateDiagram-v2
    [*] --> QUEUED
    QUEUED --> MATCHED: allocation reservation succeeds
    QUEUED --> CANCELLED: authorized cancellation or ticket withdrawal
    QUEUED --> EXPIRED: approved queue eligibility or product timeout ends
    QUEUED --> FAILED: deterministic validation or formation failure
    MATCHED --> [*]
    CANCELLED --> [*]
    EXPIRED --> [*]
    FAILED --> [*]
```

The queue entry is the logical ticket, not a claim on a server. Repeated `CreateQueueTicket` calls with the same idempotency key return the existing logical ticket. Reusing a stale key with changed request fields is a conflict and must not mutate or replace the original ticket. Queue cancellation wins over an in-flight allocation only through one authoritative state transition; a cancelled ticket cannot later become `MATCHED`.

The queue may support deterministic ordering and fairness policy, but no numeric wait target is specified here. Product policy must decide:

- Whether queue priority is allowed.
- Whether older tickets receive bounded priority or reordering protections.
- Whether party tickets or solo tickets receive equivalent, age-based, or policy-based treatment.
- Whether backfill or reassignment is permitted before or after matching.
- How identity-revision, configuration, and server-capability mismatches affect eligibility.
- Whether a failed ticket may be recreated automatically or only by a new user action.

## 5. Match formation and allocation

```text
AllocationRequest
  queue_ticket_id
  participant_roster[]
  raid_config_version
  matchmaking_policy_version
  idempotency_key
```

```text
Allocation
  allocation_id
  raid_config_version
  matchmaking_policy_version
  participant_roster[]
  server_assignment
  state: RESERVED | ADMISSION_PENDING | ACTIVE | EXPIRED | FAILED | RELEASED
  reserved_sequence
  expires_sequence_or_policy
  terminal_reason?
  schema_version
```

Allocation operations:

```text
AllocateMatch(AllocationRequest) -> Allocation
ConfirmAllocationAdmission(allocation_id, participant_id,
                           admission_result, idempotency_key) -> Allocation
ReleaseAllocation(allocation_id, reason, idempotency_key) -> Allocation
ExpireAllocation(allocation_id, reason, idempotency_key) -> Allocation
GetAllocation(allocation_id) -> Allocation
```

The allocation state machine is:

```mermaid
stateDiagram-v2
    [*] --> RESERVED
    RESERVED --> ADMISSION_PENDING: server assignment is ready
    ADMISSION_PENDING --> ACTIVE: admission confirmation completes
    RESERVED --> EXPIRED: reservation policy ends
    ADMISSION_PENDING --> EXPIRED: admission policy ends
    RESERVED --> RELEASED: cancellation or server unavailability
    ADMISSION_PENDING --> RELEASED: cancellation or server unavailability
    RESERVED --> FAILED: invariant or formation failure
    ADMISSION_PENDING --> FAILED: admission cannot be authorized
    ACTIVE --> RELEASED: authoritative raid/server lifecycle releases it
    ACTIVE --> EXPIRED: lease policy ends
    EXPIRED --> [*]
    RELEASED --> [*]
    FAILED --> [*]
```

The allocation is a reservation and admission lease. It is not a successful raid or settlement. The Matchmaking and Dedicated Server Operations boundaries must use a coherent, durable lease state; a cache may accelerate reads but cannot independently grant server admission.

Allocation invariants:

- No allocation may contain duplicate account, character, or party membership identities.
- Every participant must have a current ready snapshot and accepted party membership.
- The roster and raid configuration must match the server artifact/capability contract supplied by Operations.
- One queue ticket resolves to one allocation while in `MATCHED`.
- Repeated allocation requests return the original allocation for a stable key.
- Lease expiry or cancellation invalidates any unresolved admission handoff.
- `ACTIVE` requires an authoritative admission confirmation, not merely server assignment.
- Server reassignment after release or failure requires a new allocation or a documented reallocation workflow.

## 6. Server authorization and admission handoff

Matchmaking owns formation and placement authorization. Dedicated Server Operations owns server assignment and operational liveness. The raid server owns admission evaluation and raid-local participant state.

The handoff payload is:

```text
AdmissionHandoff
  allocation_id
  queue_ticket_id
  raid_instance_id?
  raid_config_version
  matchmaking_policy_version
  participant_roster[]
  server_assignment
  admission_authorization
  expires_at_or_policy
  handoff_sequence
  schema_version
```

Each roster entry includes the canonical account and character IDs, party membership, readiness revision, and an authorization context for the server. It must not depend on a client-supplied party or identity value.

The handoff sequence is:

1. Dedicated Server Operations supplies a healthy, compatible server assignment.
2. Matchmaking validates the complete roster and creates or returns a `RESERVED` allocation.
3. Matchmaking issues a single, revocable admission handoff and moves the allocation to `ADMISSION_PENDING`.
4. The participant or client presents the handoff to the assigned server.
5. The raid server revalidates the allocation, participant identity, configuration, policy, and handoff state.
6. The raid server returns an admission decision: accepted or deterministic rejection reason.
7. Matchmaking records `ACTIVE` only after accepted admission evidence is confirmed.

The assigned raid server must fail closed for:

- Unknown, expired, duplicate, mismatched, or replayed allocation handoffs.
- Participant identity or session mismatch.
- Party membership mismatch or removed member.
- Unsupported raid configuration or policy version.
- Allocation state other than `RESERVED` or `ADMISSION_PENDING`.
- A handoff presented to a server other than the assigned server.
- Missing server authorization evidence.

The client must not become the owner or signer of allocation or server authorization state. Server endpoint or connection information may be disclosed only to authenticated, matched participants. The admission authorization must expire or become unusable after terminal allocation transition. Transport, signing, and token representation require Security and Identity approval.

## 7. Cancellation, failure, retry, and reconciliation

| Operation | Idempotency key | Retry/timeout behavior | Terminal owner |
|---|---|---|---|
| Queue create | Caller-provided key plus party revision | Return existing ticket or conflict; never create a duplicate logical ticket | Matchmaking |
| Queue cancel | Ticket key | Reconcile original cancellation and suppress later matching | Matchmaking |
| Readiness update | Participant plus party revision | Latest accepted revision wins; stale revisions cannot override current eligibility | Matchmaking |
| Match allocation | Queue-ticket or allocation key | Return existing reservation or reconcile release/expiry | Matchmaking |
| Admission confirmation | Allocation plus participant key | Return original accepted/rejected result; stale server evidence is quarantined | Matchmaking and raid server |
| Allocation release/expiry | Allocation key plus reason | Preserve original terminal reason and lease state | Matchmaking |
| Server unavailable | Allocation key plus server evidence | Invalidate allocation through the Operations-owned server failure workflow | Matchmaking and Operations |

No exactly-once transport assumption is allowed. Stable keys, monotonic revisions, and reconciliable state are required. Retries must have no add/cancel/allocate side effect beyond lookup or reconciliation of the original logical operation.

Cancellation precedence is:

1. A valid user or party cancellation is recorded without mutating an earlier raid result.
2. An allocation or admission cancellation invalidates pending handoffs.
3. An accepted, already-active raid participant state belongs to the Raid Lifecycle server until that server reports terminal raid or participant state.
4. Server stop and crash recovery are handed to the Raid Lifecycle and Dedicated Server Operations owners; Matchmaking may release placement but may not fabricate raid outcomes.

Failure classes:

- `VALIDATION_FAILED`: request or state invariant fails; no allocation is created.
- `IDENTITY_INVALID`: identity or session evidence is stale or revoked.
- `PARTY_INELIGIBLE`: party membership or readiness is not valid.
- `CONFIGURATION_MISMATCH`: raid or policy versions do not align.
- `SERVER_UNAVAILABLE`: Operations cannot supply or confirm a usable server assignment.
- `ADMISSION_REJECTED`: assigned server refuses the handoff for a server-authoritative reason.
- `ALLOCATION_EXPIRED`: reservation or admission lease ends.
- `RECONCILIATION_REQUIRED`: state evidence is uncertain or conflicting.

`RECONCILIATION_REQUIRED` is visible in both state and telemetry. It must not be interpreted as success, cancellation, or a terminal raid result.

Backoff, retry counts, expiry windows, disconnect grace, and queue wait limits require product and operations approval. Numeric values must not be documented as approved here.

## 8. Fairness and product decisions

Matchmaking fairness is a policy versioned contract, not an implementation detail hidden in queue code.

Required policy decisions before implementation:

| Decision | Initial first-raid proposal | Blocking owner |
|---|---|---|
| Solo and party support | Both solo and party tickets are representable; default and eligibility behavior require product approval | Matchmaking and Product |
| Party-ready rule | The entire admitted party must remain ready while queued | Matchmaking and Identity |
| Party leave or readiness change | Invalidates or reconcilers queue eligibility deterministically; no silent replacement | Matchmaking |
| Late join | Rejected after `MATCHED` | Matchmaking and Raid Lifecycle |
| Queue priority | No unreviewed priority; all priority rules must be policy-versioned | Product and Matchmaking |
| Starvation protection | Required; mechanism and thresholds TBD | Product and Matchmaking |
| Requeue | User action or approved policy action only; not automatically inferred | Product |
| Party split or merge | Not supported implicitly; requires explicit, approved state transition | Matchmaking and Identity |
| Readiness timeout | Product-defined; not invented by this document | Product |
| Cancellation UX | Cancellation must return authoritative terminal ticket state | UI/UX and Matchmaking |
| Aborted raid requeue | No automatic raid replacement or loot grant | Raid Lifecycle and Product |

Fairness telemetry must distinguish legitimate policy ordering from operational failures. Queue policy changes require a new policy version and must not reinterpret existing tickets or allocations.

## 9. Telemetry and observability

Matchmaking owns the event contract for queue and allocation state transitions. Dedicated Server Operations owns assignment and server health events. Raid and Extraction owns raid admission and participant lifecycle events. The final event taxonomy and privacy policy remain with Telemetry and Security.

Required first-slice event families:

- `party_created`, `party_member_changed`, `party_disbanded`
- `readiness_changed`, `readiness_invalidated`
- `queue_ticket_created`, `queue_ticket_cancelled`, `queue_ticket_expired`, `queue_ticket_failed`
- `queue_ticket_matched`, `queue_wait_state`
- `allocation_reserved`, `allocation_admission_pending`, `allocation_active`
- `allocation_expired`, `allocation_released`, `allocation_failed`
- `admission_rejected`, `admission_confirmed`, `admission_replayed`
- `server_assignment_failed`, `server_assignment_changed`
- `queue_reconciliation`, `allocation_reconciliation`
- `identity_or_party_revalidation_failed`

Every event must carry a schema version and a correlation key. Correlation IDs include queue ticket, allocation, party, server assignment, raid instance, or reconciliation reference when applicable. Account and party identifiers are privacy-classified and must not appear in unrestricted logs or dashboards.

Minimum diagnostic views:

- Queue ticket state count and current age distribution by policy version
- Readiness invalidation count and reason
- Party and solo queue entry count
- Allocation reservation, admission, expiry, cancellation, failure, and release outcomes
- Admission rejection reason and replay count
- Server assignment failure and reassignment count
- Ticket/allocation reconciliation backlog and terminal age
- Queue cancellation before and after matching
- Policy-version mismatch count

Operational alert thresholds, retention, sampling, dashboards, and on-call ownership are TBD.

## 10. Test contracts

### Unit tests

- Party membership and leader transition invariants
- Readiness reason precedence and stale snapshot rejection
- Queue ticket state transitions and idempotent create/cancel
- Allocation state transitions and terminal-state immutability
- Roster uniqueness and readiness validation
- Policy version mismatch handling
- Stable key conflicts with changed request content

### Integration tests

- Identity and party revalidation failure before queue or allocation
- Party queue create, readiness loss, cancellation, and requeue
- Queue to allocation to admission to active raid handoff
- Allocation release after server unavailability
- Allocation expiry and retry reconciliation
- Raid server admission mismatch, replay, and stale handoff rejection
- Cancellation race with allocation admission
- Server stop and release without fabricated raid success

### Multiplayer tests

- Multiple party members present one allocation and one admission handoff
- One member loses readiness or leaves while another remains ready
- Concurrent cancellation and allocation requests
- Duplicate admission from two party members or repeated client retries
- Stale endpoint cannot admit a participant after lease release
- Late-join rejection
- Packet loss and retry of admission confirmation

### Fairness tests

- Policy ordering is deterministic and replayable
- Wait-state or starvation protections operate under approved policy
- Priority or age changes never mutate terminal allocations retroactively
- Policy version changes apply to new matches or an explicitly defined migration boundary
- Solo and party eligibility produce only approved matching outcomes

### Security and abuse tests

- Forged party, account, character, or server identity
- Expired or revoked session
- Replayed allocation or admission handoff
- Handoff submitted to the wrong server
- Mixed or duplicate roster identities
- Unauthorized cancellation or readiness mutation
- Direct client claim of `MATCHED` or `ACTIVE`
- Telemetry payload containing prohibited identity data

### Failure and recovery tests

- Queue service timeout after ticket creation
- Allocation service timeout after server reservation
- Admission confirmation timeout or conflicting server result
- Allocation expiry during admission
- Server crash after reservation and before admission
- Matchmaking state unavailable while the raid server is active
- Duplicate result and conflicting cancellation delivery
- Reconciliation resumes to the original terminal state

## 11. Acceptance criteria

The Matchmaking subsystem is ready for integration when:

1. Party, readiness, queue ticket, and allocation state machines are reviewable and have a single writer.
2. Identity and party documents provide canonical and revocable membership evidence, or the dependency is explicitly marked pending and gates integration.
3. The original first raid supports either a configured solo or party queue contract without silent membership expansion.
4. A valid allocation is accepted only through an authorized, replay-resistant admission handoff.
5. Cancellation, expiry, failure, and server unavailability produce deterministic terminal states.
6. Retries preserve one logical queue ticket and allocation.
7. Queue and allocation state cannot grant raid participation or settlement.
8. Dedicated-server creation and lifecycle remain outside this document and subsystem.
9. Fairness and readiness policy is externally reviewed and versioned.
10. Required unit, integration, multiplayer, fairness, security, telemetry, and recovery tests are executable and evidenced.

This foundation is complete as an interface proposal only after upstream Identity and Accounts, Raid Lifecycle, Dedicated Server Operations, Security, Product, and Telemetry contracts are reviewed.

# Telemetry and Analytics Foundation

**Status:** Design proposal — not implemented or acceptance-evaluated  
**Scope:** Cross-service event contracts and operational/product observability for the first raid slice and later beta stages  
**Owning subsystem:** Telemetry and Analytics (Subsystem 34)

This document defines planning contracts only. It does not approve a telemetry vendor, pipeline, retention period, numeric threshold, service objective, storage technology, or runtime implementation. The repository is currently without gameplay code, test infrastructure, telemetry delivery, dashboards, or evidence of any emitted event.

## 1. Purpose and boundaries

Telemetry records reviewable facts about system behavior for diagnosis and approved product analysis. It is observational: event loss, delay, duplication, sampling, or quarantine must never change authoritative gameplay, identity, allocation, raid, inventory, or settlement outcomes.

The Telemetry and Analytics owner owns:

- Canonical event taxonomy and stable names.
- Envelope and payload schema versions.
- Event and payload compatibility rules.
- Correlation, sequence, privacy classification, and sampling policy.
- Metrics and analytics definitions, cataloging, and dashboard contracts.
- Delivery diagnostics, quarantine rules, and retention/access requirements.

The Telemetry and Analytics owner does **not** own:

- Authoritative raid, combat, result, or loot state.
- Account or character identity policy.
- Allocation, settlement, persistence, or server authority.
- Product decisions represented by gameplay outcomes.
- Security response, moderation action, or administrative mutation.

Other subsystem owners remain accountable for the meaning and correctness of events emitted from their authority. Telemetry only defines how facts are represented and transported.

## 2. Event schema

Events use a versioned envelope. Every producer must retain a stable event identifier and sequence semantics sufficient to detect duplicate or out-of-order delivery.

```text
EventEnvelope
  event_id
  event_name
  envelope_version
  event_version
  event_time
  emitted_by
  sequence_id?
  correlation_ids[]
  raid_instance_id?
  participant_id?
  allocation_id?
  settlement_id?
  server_id?
  privacy_class
  payload
```

Envelope and event identifiers are opaque implementation data unless an owning contract defines different semantics. Canonical account/character identifiers are not to be placed in a telemetry envelope unless Identity and Accounts and Security explicitly approve that use. If approved, they remain purpose-limited and are not duplicated in payload fields.

Each payload is a typed, named, versioned structure owned by the subsystem that defines the corresponding event. The payload must contain only fields needed for the declared purpose. Free-form strings, raw request bodies, secrets, tokens, moderation evidence, and location data are prohibited unless an independent approved contract and privacy gate authorize them.

### Envelope fields

| Field | Contract rule |
|---|---|
| `event_id` | Unique to an emitted logical event; enables duplicate recognition. |
| `event_name` | Stable taxonomy name; changes require a catalog update and compatibility review. |
| `envelope_version` | Changes only for an approved envelope schema change. |
| `event_version` | Identifies the payload contract for this event name. |
| `event_time` | Producer timestamp; it is diagnostic, not authority ordering. Use producer-approved sequence or server state for causal ordering. |
| `emitted_by` | Bounded service, module, or target identity approved by the emitting owner. |
| `sequence_id` | Optional causal or stream sequence where the producer owns ordering. |
| `correlation_ids` | Explicit approved references to allocation, raid, settlement, server, or other contracts. |
| `*_id` fields | Opaque references only; semantics come from the referenced authoritative owner. |
| `privacy_class` | Required classification used by collection, access, retention, and review controls. |
| `payload` | Schema-defined fields for this event version; no arbitrary sensitive data. |

The proposed logical emission interface is:

```text
EmitServerEvent(event_envelope) -> EventReceipt
```

The transport, delivery guarantee, and receipt semantics are not selected here.

## 3. Versioning rules

1. `event_name` is stable and is the taxonomy key.
2. `event_version` identifies an immutable payload contract. A published version is never changed in place.
3. `envelope_version` identifies the envelope contract and changes only through a reviewed backward-compatibility decision.
4. Additive fields require a compatibility review and must have safe default or absence behavior.
5. Renames, type changes, removed fields, enum contractions, and meaning changes require a new event version or new event name.
6. Consumers must tolerate unknown optional fields only when the approved schema permits them.
7. Unknown or unsupported event versions are quarantined or rejected for analytics, never partially interpreted and never replayed as a known state.
8. Schema registries or catalog entries must identify owner, purpose, fields, privacy class, producer, consumer, retention policy, and approval state.
9. Deprecation requires a supported migration window and an owner-approved consumer inventory. Dates, windows, and thresholds remain TBD.

For each event change, the producing subsystem proposes the change; Telemetry and Analytics reviews contract compatibility; QA validates representative emission and read-back; Security reviews privacy and authorization impact. Cross-boundary changes require an interface proposal and integration review.

## 4. Ownership and event lifecycle

| Event family | Accountable factual owner | Telemetry role |
|---|---|---|
| Queue and allocation | Matchmaking and Dedicated Server Operations | Define and validate the event contract |
| Raid lifecycle and extraction | Raid and Extraction Lifecycle | Define and validate the event contract |
| Combat terminal result | Combat Framework and Raid/Extraction | Represent server-authoritative outcome references |
| Loot and raid settlement | Inventory, Loot/Rewards, Persistence | Represent settlement facts and reconciliation states |
| Server health and lifecycle | Dedicated Server Operations | Represent bounded operational facts |
| Invalid authorization/request | Identity and owning subsystem as applicable | Preserve an abuse-safe error class, not request contents |
| Reconnect/disconnect | Networking, Raid/Extraction | Represent connection and lifecycle facts |
| Telemetry delivery/quarantine | Telemetry and Analytics | Own delivery diagnostics and catalog state |

The factual owner is responsible for exact enum meanings, state transitions, and whether emission occurs at the authoritative boundary. Telemetry is responsible for schema validity and diagnostic usability. It must not infer or synthesize gameplay authority when an owning service has not emitted or approved the fact.

An event is released only with:

- Named producer and payload owner.
- Named purpose and intended consumers.
- Defined privacy classification and field review.
- Event and envelope version.
- Emission point at or after the authoritative decision.
- Idempotency or duplicate-handling semantics.
- Test case for valid and invalid payloads.
- Retention and access decision or an explicit blocker.

## 5. First-raid event catalog

The event names below are proposed taxonomy names for planning. Exact names are not approved until the catalog is reviewed. Payload meanings derive only from existing raid contracts.

### 5.1 Queue, matchmaking, and allocation

- `queue.ticket_created`
- `queue.ticket_cancelled`
- `queue.ticket_expired`
- `matchmaking.matched`
- `matchmaking.allocation_created`
- `matchmaking.allocation_released`
- `matchmaking.allocation_failed`

These facts should identify allocation, queue ticket, ticket state, and owner-defined result or timeout classes only. Participant roster or account details are out-of-catalog unless independently approved.

### 5.2 Raid lifecycle

- `raid.instance_created`
- `raid.participant_entered`
- `raid.participant_left`
- `raid.phase_changed`
- `raid.terminal_result_created`
- `raid.aborted`

Authoritative raid fields are limited to raid instance, participant reference, approved lifecycle state, server reference, and result reference. The dedicated raid server owns terminal outcome meaning.

### 5.3 Extraction and combat outcome

- `raid.extraction_started`
- `raid.extraction_cancelled`
- `raid.extraction_completed`
- `raid.combat_terminal_result`
- `raid.participant_disconnected`
- `raid.participant_reconnected`

The combat terminal event is an outcome reference or bounded result class emitted by the authoritative raid/combat boundary, not a reconstruction of hit or movement data.

Reconnect/disconnect events may describe topology and lifecycle state but must not include network addresses or device fingerprints without a separate privacy/security approval.

### 5.4 Settlement and reconciliation

- `settlement.request_received`
- `settlement.state_changed`
- `settlement.pending`
- `settlement.committed`
- `settlement.rejected`
- `settlement.reconciliation_started`
- `settlement.reconciliation_completed`

The payload should contain settlement ID, raid result reference, approved state, owner-defined error class, and retry count or equivalent reconciliation metadata if already owned. Payloads must not expose item contents or transaction details beyond the approved diagnostic contract.

### 5.5 Dedicated server operations

- `server.registered`
- `server.heartbeat`
- `server.health_changed`
- `server.capacity_changed`
- `server.stop_requested`
- `server.stop_completed`
- `server.terminal_reported`

Operational health events must remain bounded to server registration, lease, lifecycle, and capacity facts. They must not carry account state or gameplay secrets.

### 5.6 Request and delivery failures

- `authorization.request_rejected`
- `request.invalid`
- `event.delivery_failed`
- `event.quarantined`
- `recovery.raid_or_result_recovered`

Use stable, coarse error classes. Do not copy rejected payloads, credentials, authorization headers, or raw user input. Delivery diagnostics should support retry and quarantine review without modifying gameplay state.

## 6. Metrics versus analytics

Metrics and analytics are related but not interchangeable.

### Metrics

Metrics are time-indexed operational or product measurements derived from approved events or system health sources. They are used for diagnosis and bounded owner review.

Examples of metric families, not targets:

- Queue or allocation counts and state transitions.
- Active raid and terminal-result counts.
- Extraction attempt/result state counts.
- Settlement state and reconciliation counts.
- Server registration, heartbeat, stop, and health state counts.
- Invalid authorization/request counts.
- Event emission, delivery failure, lag, and quarantine counts.

Operational metric definitions require:

- Source events or source system.
- Measurement method and aggregation unit.
- Dimensions and cardinality bound.
- Privacy classification.
- Dashboard and runbook owner.
- Evaluation period and threshold owner.

Numeric thresholds and alert severity are not defined here. Alert ownership belongs to Operations and Telemetry, and thresholds require approved targets.

### Analytics

Analytics is derived analysis of approved event facts to understand scoped product behavior. It must have a declared purpose and approved input fields. It must not expand an event's collection or reuse it outside the declared purpose without review.

Examples of first-raid analytics questions:

- How many approved raids reached each terminal result state.
- How allocation outcomes progressed into authorized raid entry.
- How extraction attempts ended under the approved lifecycle contract.
- How settlement states progressed or required reconciliation.

Analytics fields must be minimized and may use aggregation rather than record-level detail. Player-level tracking is not assumed or approved by this foundation. Any player/cohort analysis requires an explicit identity and privacy decision by Product, Security, and Identity; this document defines no identifier for that purpose.

### Metrics and event integrity

- Metrics must not be the only record of a safety or settlement fact.
- Metric definitions must not invent authoritative state that an owner has not emitted.
- Analytics joins must use approved correlation IDs and no undocumented identifiers.
- Sampling rules must not remove security, settlement, server-safety, or reconciliation signals.
- Aggregates should be preferred for dashboards and investigations where raw detail is unnecessary.

## 7. Privacy, minimization, retention, and access gates

An event cannot emit until all applicable gates are approved.

### Privacy and purpose gate

For each event, record:

- Business or operational purpose.
- Producer and factual owner.
- Exact fields and why each field is necessary.
- Privacy classification.
- Identity references, if any, and the approving identity/security owner.
- Consumers and permitted uses.
- Access roles and audit requirements.
- Retention period and deletion or quarantine behavior.
- Sampling policy and whether sampled-out events affect safety or authority.
- Cross-system or cross-region movement, if any.

The basis for collection, notice, consent, or legal treatment is outside this document and must be resolved through the applicable Product, Security, and policy owners before player-derived collection is enabled.

### Minimization gate

- Use enums and opaque references instead of descriptive text where possible.
- Emit coarse error classes rather than raw request or response bodies.
- Do not include secrets, tokens, session credentials, IP addresses, precise location, device fingerprints, or personal content without explicit approval.
- Do not add account or character IDs to event payloads by default.
- Do not include item payloads, chat, voice, moderation evidence, or party/social detail unless a separate approved event contract requires and protects them.
- Prefer aggregated metrics over retained raw events.
- Redact or quarantine fields that fail validation or classification.

### Retention and access gate

Retention, deletion, backup, export, and access policies are TBD and require Telemetry and Analytics, Security, and Persistence decisions. The following controls are mandatory before implementation:

- Named retention owner and approved retention period.
- Named access groups and least-privilege rules.
- Access audit or equivalent evidence.
- Isolation of test, diagnostic, and production data.
- Quarantine storage rules.
- Deletion and reversal procedure.
- Region and movement policy if cross-region data flow is introduced.

No retention period or service-level objective is asserted in this document.

### Sampling and loss gate

Sampling may reduce diagnostic or analytics volume only after the Telemetry owner and each factual owner approve the policy. Safety, settlement, and audit-critical events cannot be removed to satisfy volume goals. Event loss, lag, retries, duplicate delivery, and quarantine must be measurable and visible through diagnostic metrics.

## 8. Scale decisions and owners

The following scale values and policies require explicit owner decisions; they are intentionally not estimated here:

| Decision | Accountable owner(s) | Required before |
|---|---|---|
| Telemetry event volume and peak burst profile | Telemetry and Analytics, Performance, Operations | Pipeline design and load targets |
| Key/cardinality limits for metrics and dimensions | Telemetry and Analytics, performance owner | Dashboard and metric implementation |
| Delivery guarantee and retry semantics | Telemetry and Analytics, Persistence/Platform owner | Emission implementation |
| Ordering and lag policy | Telemetry and Analytics, factual subsystem owners | Analytics and diagnostic joins |
| Retention and deletion periods | Telemetry and Analytics, Security, Persistence | Any retained event implementation |
| Access groups and audit | Telemetry and Analytics, Security, Backend Administration | Operational dashboard and support access |
| Privacy classification and approved identifiers | Security and Identity/Accounts, with Product | Player-derived event enablement |
| Regional placement and data movement | Operations and Architecture approval | Infrastructure design |
| Alert definition and threshold approval | Operations and Telemetry | Operational alert enablement |
| Telemetry storage and infrastructure | Operations/Platform owner, Telemetry | Deployment approval |

No numeric scale, player count, hardware profile, concurrency, availability, latency, cost, or event budget is approved by this document.

## 9. Test and observability evidence

Telemetry evidence belongs in the acceptance package for Q1 and later stages. It must tie to the exact source revision, build, environment, and test run.

The minimum evidence set for the first raid slice is:

1. Approved scope and event catalog version.
2. Schema validation for each emitted event and every payload field.
3. Producer unit tests for valid, boundary, unknown-version, and invalid payload cases.
4. Integration tests across real producer-to-telemetry boundaries where available.
5. Multiplayer evidence confirming the server/authority behavior and expected event references for join, lifecycle change, invalid request, disconnect/leave, and any reconnect case in scope.
6. Representative run showing that allocation, raid lifecycle, extraction, terminal result, settlement, server lifecycle, and failure events arrive or are explicitly quarantined.
7. Correlation proof linking events to approved test run and opaque raid/settlement references without exposing secrets or sensitive data.
8. Read-back/query evidence with exact commands, time range, and returned record or aggregate counts.
9. Delivery-failure test showing no gameplay authority or success is fabricated.
10. Privacy and access review against the field and purpose catalog.
11. Delivery, lag, duplicate, quarantine, and schema diagnostics for the tested profile.
12. Profiling or tracing evidence only when the approved first-raid acceptance scope requires it.

No telemetry document or catalog entry alone constitutes runtime evidence.

### Evidence package requirements

For each test or run, retain:

- Source revision and subsystem versions.
- Build and environment identity.
- Hardware, topology, client count, and configuration applicable to the run.
- Exact command or harness entry point.
- Catalog and schema versions.
- Machine-readable validation reports and exit codes.
- Representative logs, event samples, aggregate results, or references to the approved evidence store.
- Privacy/redaction confirmation.
- Known gaps and reason.
- QA and Integration owner review status.

The stage verdict rules in `docs/qa/INITIAL_ACCEPTANCE_PLAN.md` apply: PASS requires complete evidence and approved thresholds; FAIL, BLOCKED, and NOT RUN must not be reclassified.

## 10. Dashboards and operational views

Before beta, candidate operational views must be specified and reviewed, but no dashboard or vendor implementation is assumed:

- Queue, allocation, lease, timeout, cancellation, and failure states.
- Raid creation, active state, terminal result, abort, and extraction states.
- Settlement PENDING/COMMITTED/REJECTED/RECONCILING state and reconciliation age.
- Server registration, heartbeat, health, capacity, stop, and terminal states.
- Invalid authorization/request attempt classes.
- Event emission, delivery failure, lag, duplicate, quarantine, and unknown-schema counts.
- Recovered raid/result/settlement records.

The Telemetry and Analytics owner produces the definitions. Operations owns run-state interpretation and response ownership. Factual subsystem owners resolve semantic and state defects. Security resolves privacy or abuse concerns.

## 11. Acceptance gates

Before event implementation:

1. Catalog and schema changes are approved by the relevant factual owner.
2. Privacy and minimization review is complete for all fields.
3. Sampling and retention decisions are explicit or the event is blocked.
4. Access and quarantine roles are named.
5. Producer and read-back test seams exist.
6. Scale and cardinality decisions are set or recorded as blockers.

Before a first-raid feature is complete:

1. Required unit, integration, multiplayer, performance, static, security, exploit, load, and regression evidence is present under the feature protocol.
2. Required telemetry events are defined and emitted in representative runs.
3. Metrics or analytics used for the feature have approved definitions and owners.
4. No sensitive or secret content is exposed in event data or evidence logs.
5. Telemetry delivery failure does not alter gameplay authority.
6. QA and Integration owners review the evidence package.

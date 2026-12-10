# Security and Moderation Foundation

**Status:** Planning contract only; no implementation, security audit, exploit
review, or acceptance verdict is claimed.  
**Scope:** Defensive controls for the first raid and the future social and
marketplace systems described by the swarm baseline.  
**Related contracts:** [Swarm Baseline](../architecture/SWARM_BASELINE.md),
[Network Foundation](../networking/NETWORK_FOUNDATION.md),
[Backend Architecture](BACKEND_ARCHITECTURE.md),
[Initial Acceptance Plan](../qa/INITIAL_ACCEPTANCE_PLAN.md), and
[Feature Protocol](../../.github/prompt_library/011_FEATURE_PROTOCOLS.md).

## 1. Purpose and security principles

This document defines trust boundaries, abuse reporting, authorization, audit,
privacy, exploit review, incident ownership, and evidence requirements. It is
a contract for later implementation and review, not an approved control
implementation.

Security decisions must follow these principles:

1. The dedicated game server and backend services, not player clients or admins,
   own authoritative state.
2. Every client, service, and administrative request is untrusted until
   authenticated and authorized for the exact resource and operation.
3. Default to deny, least privilege, bounded inputs, and fail-safe behavior.
4. Separate gameplay authority, durable settlement, telemetry, and moderation.
   One component must not silently perform another component's authority.
5. Preserve idempotency and reconcile uncertain outcomes; never grant duplicate
   loot, currency, progression, or account status.
6. Collect and retain the minimum evidence needed for safety, accountability,
   dispute resolution, and approved operations.
7. Numeric severity, response-time, retention, rate-limit, and availability
   targets are **TBD** until named owners approve them and test evidence exists.
8. A feature remains in progress until unit, integration, multiplayer,
   performance, static-analysis, security, documentation, telemetry, metrics,
   profiling, exploit-review, load, and regression evidence is complete, or QA
   records why a category does not apply.

This is not a claim that the repository is secure or that a security audit has
passed.

## 2. Trust boundaries

```mermaid
flowchart LR
  C[Untrusted client] -->|authenticated intent| DS[Dedicated raid server]
  DS -->|server-originated commands| ID[Identity]
  DS -->|raid result / inventory proposal| INV[Inventory and Settlement]
  ID --> ALG[Matchmaking and Allocation]
  INV --> PER[Persistence]
  DS --> TEL[Security/Operational Telemetry]
  ADM[Role-controlled administration] --> API[Backend APIs]
  API --> MOD[Moderation workflow]
  MOD --> AUD[Immutable audit]
  MOD --> SO[Service owner action]
  API --> PER
```

No arrow authorizes the destination to accept mutable client data as authority.
The destination applies its own authentication, authorization, schema, and
state checks.

| Boundary | Trusted assertions | Never trust or infer | Required control |
|---|---|---|---|
| Client to dedicated server | An authenticated session and allocation may establish principal context | Movement, damage, loot, extraction, raid outcome, or account identifiers supplied by the client | Server derives identity from the session; validates membership and action state; validates bounded payload and sequence; fails closed |
| Dedicated server to backend | A service-authenticated server may submit its raid result and operational report | Cached client inventory or an unsigned/ambiguous result | Server identity and raid allocation, result schema, server sequence, idempotency key, and result replay checks |
| Identity to queue and allocation | Canonical account, character, party, permission, and session state | A party or account identity attached only by a client | Revalidate session and membership at allocation and raid entry; revoke or reject mismatch |
| Inventory and settlement | Authorized item operations and atomic or reconciled outcome | A client inventory snapshot or duplicate retry as proof of grant | Validate item schema/ownership, apply idempotency, commit atomically or preserve reconciled pending state |
| Operations to gameplay/persistence | Named role and approved action for the exact resource | General admin presence as authority to mutate state | Two-stage/high-risk workflows where required, explicit reason/action key, immutable audit, and no silent direct writes |
| Moderation to account/content/services | A documented case, reviewed evidence, and an approved action | Reporter claims or automated signals as automatic guilt | Role and policy checks, proportional action, appeal and reversal support |
| Telemetry to operators | Schema-valid, privacy-classified operational evidence | Sensitive raw payloads or telemetry as authoritative gameplay state | Sampling/retention/access controls, correlation identifiers, and separate source of truth |

The exact protocol, identity provider, secret store, transport, database,
queue, and deployment technology are not selected. No vendor assumption may be
introduced to claim a control is implemented.

## 3. Data and action authority matrix

| Domain | Authoritative owner | Security-sensitive decisions | Other components may |
|---|---|---|---|
| Account, character, session | Identity and Accounts | Authenticate, revoke, and grant/deny role and resource permissions | Consume a verified principal; never create canonical IDs or infer privileges |
| Raid instance and participant state | Dedicated raid server / Raid owner | Admit, move, interact, extract, eliminate, abandon, or finalize | Request authorization; present replicated state; submit server-originated results |
| Raid result | Raid server, with settlement validation | Create immutable first-party outcome and server finalization sequence | Retain it for correlation and reconciliation; not rewrite it |
| Inventory and currency | Inventory/Persistence owners | Validate ownership and atomically commit or reconcile mutations | Request an approved transaction; display a read view |
| Social graph, parties, guilds | Friends/Guild owners with Identity | Membership, invite, block, mute, role, and data visibility | Submit policy-valid requests; not bypass membership checks |
| Voice/chat/media | Social/voice owner | Session membership, mute, report, moderation, and transport permissions | Present events and UI; not mutate moderation state |
| Market listings and settlement | Marketplace/Economy owners | Listing validity, ownership, fees, purchase authorization, and settlement | Display listings and submit intent; not complete settlement locally |
| Abuse case | Security and Moderation | Triage, evidence scope, action, appeal outcome, and closure | Add evidence or recommendation within role; not close or reverse outside policy |
| Administrative action | Backend Administration | Request/approve/execute controlled operational action | Record audit independently; no gameplay/persistence override without workflow |

Cross-domain authority changes require interface review, an owner sign-off, and
test and documentation updates. A moderator or support role must never receive
gameplay-authority privileges merely from its moderation role.

## 4. Abuse report contract

### 4.1 Minimum report fields

An abuse report must carry:

- A service-generated case identifier and reporter-supplied or action-supplied
  reference;
- A schema and case type;
- The reported account/character or entity reference, with only identifiers
  necessary for review;
- The event or raid/social/market context under review;
- The reporter's relationship to the event, plus whether they observed or
  inferred the issue;
- A reason category and optional free-text description;
- Evidence references rather than embedded raw secrets or unnecessary personal
  data;
- Creation time, source channel, tenant/environment, and privacy classification;
- Reporter and subject consent/notice status required by the applicable policy;
- Idempotency or deduplication key and an existing-case relationship, where
  applicable;
- Processing, assignment, disposition, appeal, retention, and access history.

The free-text and evidence fields must be bounded, validated, and redacted or
quarantined as sensitive. The report contract must not embed authentication
credentials, private keys, service tokens, or unneeded player data.

### 4.2 Report lifecycle

The case state model is:

`RECEIVED -> TRIAGE -> INVESTIGATING -> ACTIONED | NO_ACTION | ESCALATED ->
CLOSED`; with `APPEAL_OPEN` and `REOPENED` transitions where approved.

Lifecycle requirements:

- Intake validates principal, schema, target existence, reason category,
  evidence scope, and deduplication key.
- One report may not be silently converted into an automatic permanent action.
  Automated safeguards may prepare or hold work only under an approved policy.
- Triage is authorized by a moderation role and preserves the original report.
- Investigators receive the minimum evidence and can add findings and citations
  without mutating subject state.
- Any account, voice, guild, raid, inventory, currency, or marketplace action
  uses the owning subsystem's authorization and idempotent workflow.
- Disposition records policy/rule reference, reviewer, reason, affected
  systems, start/end and expiry state, appeal route, and evidence references.
- Appeals preserve the original evidence and create a distinct review action;
  reversal is an audited state transition, not deletion of history.
- Closure produces a notification only according to approved privacy policy.

Numeric review, escalation, appeal, and closure targets are **TBD**. A service
level must not be inferred from an automated or reporter score.

### 4.3 Deduplication and abuse of reporting

The system must detect duplicate report events within the approved policy and
preserve separate reporter statements. It must also limit abusive submission
without exposing enforcement details or attacker scores in player-visible
interfaces. Bounded rate limits, reporter trust bands, and false-report
consequences are **TBD** and require product/legal/privacy review.

Reporting must not permit one player to:

- impersonate staff or induce an unrelated account action;
- attach unbounded files or credential-like values;
- query other players' private records;
- forge evidence attribution or timestamps;
- create reports that bypass the service owner's normal authorization.

## 5. Authorization and least privilege

### 5.1 Service roles

Role names below describe minimum policy classes, not a required schema or
vendor role system:

- Player: own account/session actions and explicitly permitted social/market
  interactions.
- Raid server: admitted raid participation, server-generated outcomes, and
  server-to-service result submission.
- Moderator: investigate and recommend approved moderation actions.
- Case reviewer: review or appeal moderation decisions within assigned scope.
- Support operator: controlled read-only lookup and approved support actions.
- Operations operator: infrastructure, server lifecycle, and recovery actions.
- Settlement reconciler: inspect and reconcile failed settlement state under
  dual/role-controlled approval where policy requires.
- Security administrator: security configuration and incident response,
  separate from routine gameplay data access.
- System auditor: append-only or controlled audit review, without content or
  operational mutation rights.

All roles require identity, scope, environment, resource, and action checks.
High-risk roles must not use long-lived shared credentials or user-level
sessions. Credential issuance, rotation, break-glass, and separation are
policy decisions with named owners.

### 5.2 Authorization rules

Before mutating an account, raid, settlement, social relationship, listing,
moderation case, or server:

1. Resolve the authenticated principal and its current authorization.
2. Verify the environment, account/entity, role, permission, and state.
3. Validate the requested operation and resource relationship.
4. Require a stable idempotency key for state-changing operations.
5. Confirm the server/service is permitted to act for the subject.
6. Execute atomically or persist a reconciliable state transition.
7. Emit a privacy-classified audit event for allow and deny decisions.
8. Restrict response details so one principal cannot learn inaccessible state.

For first raid entry and settlement, at minimum cross-check allocation,
participant identity, raid instance, server identity, and idempotency key.
A stale allocation or failed identity resolution rejects entry. A lost or
inconsistent settlement result remains pending/reconciling rather than being
reported as success.

### 5.3 Administrative control

Administrative tools must:

- separate read, recommend, and execute permissions;
- require an explicit target, reason, scope, and action key;
- enforce target-environment and resource allowlists;
- avoid direct mutation of gameplay or persistence authority;
- use approved owner workflows for raid, settlement, ban, inventory, and
  marketplace reversals;
- preserve role and action separation for high-impact operations;
- support emergency procedures that are logged and reviewed;
- expire temporary access and privileges according to TBD approved durations.

No administrative UI or support agent may silently overwrite a raid result,
duplicate a settlement, or grant a durable item/currency outcome.

## 6. Audit and evidence integrity

An audit event must record at least:

- event identifier and stable sequence or timestamp source;
- actor type and opaque principal/service identity;
- target resource type and opaque resource identifier;
- action and authorization result;
- reason code and policy/version reference;
- source environment and case/action/transaction correlation key;
- event schema version and integrity/retention classification;
- outcome and linked follow-up/reconciliation record;
- applicable privacy and access label.

No secret, bearer credential, private-key material, complete personal text, or
unneeded player location should be written to audit or analytics records.
Where an evidence artifact is required, store it through a controlled evidence
reference and apply access retention separately from the audit event.

Audit requirements:

- append-only or controlled retention for required historical decisions;
- immutable or tamper-evident linkage for moderation and settlement decisions;
- writer authentication and service identity;
- query access limited by role and purpose;
- export controls and review of bulk access;
- retention and deletion rules that preserve legal/regulatory and dispute
  evidence without retaining unnecessary personal data;
- recovery procedures that detect missing, duplicated, reordered, or altered
  audit sequences.

Audit retention, immutability mechanism, access review, and deletion deadlines
are **TBD**. The selected technology must not be claimed from this document.

## 7. Privacy and data minimization

Security and moderation data belongs to the following minimum classifications:

- **Operational:** server, raid allocation, lifecycle, and resource health;
- **Safety:** abuse reports, investigations, subject/action history;
- **Restricted:** authentication, moderation identity, evidence, and sensitive
  personal or location information;
- **Player-account:** account, character, inventory, progress, social, and
  market records;
- **Analytics:** aggregated or privacy-approved event measures.

Controls:

- collect only fields needed for the named purpose;
- use opaque canonical identifiers in logs and telemetry;
- avoid broad player/account identifiers in replicated or public state;
- separate telemetry and moderation evidence from authentication secrets;
- apply purpose, role, environment, and time-based access controls;
- redact secret-like values and unnecessary personal data at collection;
- define a data map, retention period, deletion/reversal workflow, and
  cross-border handling policy before storage;
- prevent support or moderation read access from becoming a bulk export capability;
- notify or expose evidence only according to applicable product, privacy,
  and dispute policy.

Players should receive the minimum moderation notice and appeal information
required by policy. Internal evidence can include detailed context, but it must
not be exposed to reporters or subjects unless approved.

Privacy owner, legal basis/policy, consent and notice, regional routing,
retention, subject rights, and breach notification ownership are **TBD**. No
privacy compliance claim may be made until those decisions are approved.

## 8. Defensive threat model

### 8.1 Assets and abuse goals

Protected assets include account and session integrity, raid authority,
inventory/currency, social identity and membership, market settlement,
moderation evidence, audit integrity, operational capacity, and player privacy.

Attacker goals may include unauthorized state mutation, fraud, account takeover,
harassment, evasion of moderation, service disruption, evidence destruction,
market manipulation, and sensitive-data exposure.

### 8.2 Threat scenarios

| Scenario | Primary boundary | Required defensive outcome |
|---|---|---|
| Unauthenticated or mismatched raid join | Client/server and allocation | Reject; record security event; preserve allocation and raid state |
| Client attempts to forge a loot, extraction, damage, or raid result | Dedicated-server authority | Reject or ignore without mutation; server remains source of truth |
| Replay or duplicate settlement request | Backend settlement | Original logical result/receipt; duplicate grant prohibited |
| Replay or stale extraction action | Raid lifecycle | Reject stale attempt or return the existing harmless state |
| Stolen or revoked session | Identity/raid/backend | Fail closed at authorization; revalidate reconnect and service calls |
| Inconsistent/unsupported item or result schema | Settlement/persistence | Quarantine or reject; never partially apply |
| Excess invalid or repeated requests | RPC/service edge | Bound work, deny safely, and emit security/diagnostic telemetry; thresholds TBD |
| Administrative or moderation privilege misuse | Operations/moderation | Least privilege, target scope, audit, approval/review, and reversal workflow |
| Fabricated or retaliatory report | Abuse reporting | Separate intake evidence, deduplication and review; no automatic guilt |
| Harassment, evasion, or coordinated social abuse | Social/voice/moderation | Visibility and membership checks, bounded records, review/appeal, and safe interim action |
| Listing manipulation or settlement fraud | Marketplace/economy | Ownership, listing, purchase and atomic settlement checks; reconciliation on uncertainty |
| Evidence, audit, or telemetry tampering | Audit/evidence store | Integrity and access controls, writer authentication, anomaly review, and controlled recovery |
| Backend or server outage during state change | Distributed state/recovery | Preserve pending/reconciling state and deduplicate; fail safely, never fabricate success |

The threat model is scoped to likely first-raid and future social/market abuse.
It is not a complete penetration-test report.

## 9. Exploit and abuse review

Owner: **Exploit and Abuse Testing (owner #47)**, with Security and Moderation
accountability and QA evidence coordination.

The review must use controlled, authorized test environments and defensive
assertions. This contract intentionally provides no operational exploit steps,
payloads, credential paths, or bypass methods.

Required review categories:

- client origin and actor ownership;
- replay, stale sequence, duplicate request, and idempotency behavior;
- invalid enum/object/size/count/schema cases;
- raid join, extraction, loot, damage, and terminal-result authority;
- disconnect, reconnect, and server interruption;
- identity mismatch and session revocation;
- marketplace listing and purchase/settlement integrity;
- social membership, invitation, block/mute, voice, and guild permissions;
- moderation and administrative privilege boundaries;
- audit, telemetry, evidence, and sensitive-data leakage;
- denial-of-service cost and bounded resource use;
- rollback, reversal, reconciliation, and retry behavior.

Each finding must record:

- scoped component/revision and test topology;
- affected trust boundary and data or action;
- observation and server-authoritative result;
- severity and exploitability under an approved rubric;
- evidence location and privacy-safe reproduction summary;
- owner, remediation, retest, and disposition;
- accepted-risk approver and expiry, if applicable.

Severity rubric, exploitability rubric, retest SLA, critical release block,
and accepted-risk policy are **TBD**. No known exploitable critical path may
remain open for release. High-risk findings require Security and QA disposition
under the final approved policy.

## 10. Incident ownership and runbook contract

### 10.1 Incident roles

| Role | Responsible actions |
|---|---|
| Incident commander | Establish scope, coordinate owners, approve containment, and maintain timeline |
| Security lead | Threat assessment, evidence preservation, access restrictions, and attack-path coordination |
| Identity owner | Account/session revocation, principal anomalies, and identity-recovery actions |
| Raid/Networking owner | Raid state safety, server isolation, result and reconnect handling |
| Settlement/Persistence owner | Reconciliation, reversal/hold decisions, and durable-state integrity |
| Moderation lead | Cases, subject communications, policy decisions, appeals, and coordinated actions |
| Marketplace/Economy owner | Listing and settlement containment, fraud and reconciliation |
| Social/Voice owner | Harassment, membership, and social/voice containment |
| Operations/Backend owner | Service capacity, controlled shutdown, configuration, and recovery |
| Telemetry/Privacy owners | Evidence minimization, log access, retention, notification, and metric integrity |
| QA/Integration owner | Reproducible test, retest, regression, and acceptance evidence |

Named on-call rotation, escalation chain, and response/containment/eradication
SLAs are **TBD**. They must be approved before an incident-facing system is
deployed.

### 10.2 Incident lifecycle

1. **Detect and validate:** correlate security/operational events and confirm
   scope. Do not expose unreviewed player or subject details broadly.
2. **Assign and preserve:** name incident commander and evidence owner; restrict
   access; retain only necessary audit/evidence.
3. **Contain:** isolate affected services/accounts/sessions/listings/raid
   instances or actions using the least disruptive reversible control.
4. **Protect authority:** prevent further duplicate, fabricated, or unauthorized
   grants before recovery.
5. **Assess:** identify affected systems, state transitions, identities, and
   data; do not infer certainty from one alert.
6. **Remediate:** execute owner-approved fixes, reissuance, reconciliation,
   moderation action, or reversal workflows.
7. **Verify:** run targeted security, integration, multiplayer, exploit,
   reconciliation, and regression evidence.
8. **Recover and communicate:** use approved restoration, notification, and
   monitoring plans.
9. **Review:** preserve timeline, findings, owners, missed controls, accepted
   risk, corrective actions, deadlines, and retest evidence.

Incident communications must separate internal technical facts, restricted
evidence, player-facing notices, and public statements. A report or moderator
assessment is not proof of an account violation until reviewed under policy.

## 11. Future social and marketplace expansion

### 11.1 Social systems

Future friends, guilds, voice, chat, and player content require:

- canonical authenticated principals and party/guild membership checks;
- server/service authorization for invites, role changes, blocks, mutes, and
  restricted content;
- visible-state and data minimization in group/voice membership responses;
- abuse-report sources tied to room/voice/guild/raid context;
- bounded evidence storage and role-restricted moderation actions;
- cross-system appeal/reversal where moderation affects guild or voice access;
- tests for membership changes, stale invitations, unauthorized role changes,
  duplicate reports, and block/mute privacy.

Private communication, location, and roster data must not be returned merely
because a caller knows a player or guild identifier.

### 11.2 Marketplace and economy

Future listings, bids, purchases, currency, fees, escrow, insurance, and
reversals require:

- server-authoritative listing and ownership state;
- inventory/currency authorization before and after settlement;
- atomic settlement or a reversible, reconciled pending state;
- stable listing, purchase, and settlement keys;
- duplicate purchase prevention and idempotent receipt;
- limits and fraud signals defined under approved policy;
- immutable transaction and case/audit linkage;
- privacy-minimized participant and listing telemetry;
- tests for replay, stale listing, ownership mismatch, insufficient funds,
  retry, timeout, rollback, and reconciliation.

Dynamic economics and fraud thresholds are product decisions. This document
requires evidence, ownership, and fail-safe behavior but does not select numeric
thresholds or anti-fraud vendors.

### 11.3 Voice and reporting

Voice sessions and recording/transcript evidence require explicit consent,
membership, retention, access, and deletion policy. Where real-time moderation
is implemented, it must be auditable and reversible; live transport or media
availability must not become an assumption of player misconduct.

## 12. Acceptance and test evidence

No security or moderation feature is complete until the applicable evidence in
the feature protocol is linked to the exact source revision and test
environment.

| Evidence category | Required security/moderation cases |
|---|---|
| Unit | authorization allow/deny, schema bounds, state transitions, report lifecycle, idempotency, redaction and audit field construction |
| Integration | identity/session, raid, inventory, settlement, social/market, moderation and audit boundaries using real approved interfaces |
| Multiplayer | unauthorized and mismatched join, invalid request, extraction/loot/result authority, duplicate/replayed settlement, disconnect/reconnect |
| Static analysis | approved compiler/analyzer findings, dependency/configuration findings, suppressions and owner rationale |
| Security review | trust-boundary review, threat findings, disposition, retest, and no unsupported audit claim |
| Exploit/abuse review | controlled defensive tests, privacy-safe observations, owner/remediation/retest records |
| Telemetry/metrics | security events, report lifecycle, invalid authorization, settlement discrepancy, incident/recovery and privacy classifications |
| Profiling/load/soak | bounded invalid-request and reconciliation cost; resource, retry, queue, rate-limit and recovery behavior |
| Documentation | this contract, API and role contracts, incident/runbook steps, evidence retention, privacy and known exclusions |
| Regression | all fixed findings and accepted critical journeys remain repeatable across candidate revisions |

Each evidence package must identify source revision, component/build versions,
environment/topology, test scope, exact commands or harness, timestamps,
results, logs/references, findings, owner dispositions, and waivers/expired
risks. Numeric environments and thresholds must be approved first.

The stage verdict is `PASS`, `FAIL`, `BLOCKED`, or `NOT RUN`, per the acceptance
plan. Security/moderation work is not complete while required evidence is
missing or while a blocking finding is unresolved.

## 13. Open decisions and owners

| Decision | Accountable owner | First required gate |
|---|---|---|
| Canonical identity/principal/role model | Identity and Accounts | Raid entry and backend authorization |
| Authentication, revocation, reconnect and service identity | Identity and Accounts / Security | Before authenticated implementation |
| RPC/service schema, payload limits, rate limits | Networking, Backend APIs, Security | Before network/service implementation |
| Severity rubric, treatment/disposition and accepted-risk policy | Security and Moderation / QA | Before exploit review gate |
| Abuse reason taxonomy and automated safeguard policy | Security and Moderation / Product | Before report intake |
| Case evidence, retention, access and deletion policy | Security / Privacy owner / Operations | Before storing report evidence |
| Moderation notice, appeal and reversal policy | Moderation / Product / Privacy | Before moderation actions |
| Audit integrity, retention and bulk-access controls | Backend Administration / Security | Before operational/admin tooling |
| Incident roles, on-call, response and notification targets | Operations / Security / Incident owners | Before production-facing deployment |
| Social/voice membership and privacy policy | Friends/Guilds / Voice / Moderation | Before social implementation |
| Marketplace fraud, listing and settlement policy | Marketplace / Economy / Security | Before market implementation |
| Numeric request/rate, review, incident, retention and availability targets | Named service/QA/privacy/operations owners | Before acceptance or rollout |

This document is a proposal. It does not authorize infrastructure, external
accounts, secrets, production services, or moderation actions and it does not
assert that the project has passed an audit.

# Identity and Accounts Foundation

**Status:** Design proposal — not implemented, reviewed, or production-deployable  
**Owner:** Identity and Accounts (#26)  
**Scope:** Account, character, session, authorization, raid-admission, and reconnect contracts  
**Related proposals:** [Backend Architecture](BACKEND_ARCHITECTURE.md), [Networking Foundation](../networking/NETWORK_FOUNDATION.md), [Raid Foundation Specification](../design/RAID_FOUNDATION_SPEC.md), [Swarm Baseline](../architecture/SWARM_BASELINE.md)

This document defines the identity boundary for the first raid slice and later account-backed systems. It does not select an identity vendor, authentication protocol implementation, database, cache, key-management service, cloud provider, or deployment topology. No external account or credential procedure is authorized here.

## 1. Ownership model

### 1.1 Account

An **account** is the durable human- or automation-owned principal used for authentication, consent, support, moderation, and account-level authorization.

The Identity and Accounts owner alone:

- Creates and deactivates accounts.
- Links external identity-provider subjects to Proxima accounts.
- Owns account state, login recovery state, linked identities, account-level roles, and account suspension/ban state.
- Issues or resolves session principals.
- Performs account-level authorization decisions for backend calls.
- Publishes canonical account and character identifiers to authorized consumers.

Account records must not be the general-purpose store for raid state, inventory, progression, economy, or social graphs. Those domains remain owned by their respective subsystems.

### 1.2 Character

A **character** is an in-game identity and an optional or future child of exactly one account. A character is not an authentication principal and must not be accepted as evidence that its owner is authenticated.

Identity owns canonical character IDs and character/account linkage. Gameplay or progression services own character presentation and gameplay state only if an approved contract explicitly assigns it to them. The first-slice party model is TBD:

- A single-character participant model is valid for the first implementation.
- A party may authorize characters owned by multiple accounts.
- Character/account transfer, deletion, restoration, and shared-character ownership require explicit policy and are not assumed.

Any character action must carry both the resolved account principal and the canonical character ID. Authorization must verify ownership unless the action is an explicitly supported delegated or administrative action.

### 1.3 Session

A **session** is short-lived evidence that an authentication event produced an authenticated principal. It is not the same as an account, character, party, allocation, raid, or reconnect grant.

Identity owns:

- Session creation, authentication evidence, expiry, rotation, revocation, and logout.
- Binding of an account to an approved authentication context.
- Character-selection and party context only after account and session validation.
- Session-to-allocation and session-to-raid checks.

Matchmaking, Raid/Extraction, and Dedicated Server Operations may cache or validate derived claims, but none may independently issue a player identity session.

## 2. Canonical IDs

### 2.1 Identity namespaces

Every cross-service identity must use a globally unique, opaque, type-qualified canonical ID:

| Canonical ID | Format policy | Authority | Exposes |
|---|---|---|---|
| `account_id` | Opaque globally unique 128-bit or equivalent | Identity and Accounts | Account record only; never external subject or provider identifier |
| `character_id` | Opaque globally unique 128-bit or equivalent | Identity and Accounts | Character record and account linkage through authorized APIs only |
| `session_id` | Opaque, random, non-guessable | Identity and Accounts | Session state only; never authentication secrets |
| `external_subject` | Provider-issued opaque subject | Identity provider adapter | Provider and tenant context; must not become canonical account ID |
| `party_id` | Opaque globally unique ID | Friends/Guilds or Matchmaking according to contract | Party membership through authorization |
| `allocation_id` | Opaque globally unique ID | Matchmaking/Allocation | Allocation and participant roster |
| `raid_instance_id` | Opaque globally unique ID | Raid/Extraction server lifecycle | Authorized raid membership and state |
| `participant_id` | Opaque raid-instance participant ID | Raid/Extraction server | Member within one raid; not a reusable account ID |
| `reconnect_id` | Opaque, random, non-guessable | Raid/Matchmaking contract | One reconnect grant for one allocation/session |

Specific encodings and string lengths are TBD. An implementation may choose UUID, ULID, or a service-native ID generator, but services must validate namespaces and never accept arbitrary client strings as canonical IDs. Canonical IDs must be regenerated for migrations rather than reconstructed from names, usernames, or external subjects.

### 2.2 Identity separation rules

- External provider IDs are adapter data and must not appear as account IDs in gameplay or public APIs.
- Character names are display data, not unique IDs.
- Party membership is derived authorization data, not an account or character ID alias.
- PlayerState or UE network object IDs are transient replication IDs and must never be persisted as canonical identity.
- Result, allocation, raid, and settlement IDs must remain distinct and auditable.
- Account and character IDs must be opaque to clients and should not encode tenant, region, status, or provider details.

## 3. Authentication and authorization boundary

### 3.1 Authentication

The preferred boundary is a standards-based authentication issuer with an application-level session:

1. The user authenticates through an approved provider or supported local adapter.
2. The issuer and Identity service establish or resolve the canonical account.
3. Identity issues a short-lived application session and, if required, a rotation mechanism.
4. The UE client presents the application credential to approved backend endpoints.
5. The dedicated server treats only Identity-resolved, allocation-bound evidence as account authorization.

OAuth/OIDC-style claims, opaque tokens, and an issuer-specific adapter are candidates; the exact protocol and issuer remain open choices. The client must not receive or store backend signing keys or dedicated-server shared secrets.

Required resolved principal fields:

```text
IdentityPrincipal
  account_id
  session_id
  character_id?       # present only after supported character selection
  party_id?
  permissions[]
  roles[]
  account_state
  auth_subject_hash?  # provider adapter detail; not used as public identity
  session_expires_at
  schema_version
```

Session and claim details are logical. Exact wire fields, claims, signature, encryption, and audience validation require provider and API review.

### 3.2 Authorization

Authorization is policy, not possession of an ID. Every mutating API must resolve:

- Authenticated principal.
- Account and character ownership.
- Session state and expiry.
- Required role or permission.
- Party/allocation/raid relationship.
- Requested resource and action.
- Schema and idempotency context.

Use deny-by-default permission checks. Fail closed for expired, mismatched, revoked, unknown, unsupported, or unverifiable identity evidence.

Least-privilege actor classes are:

| Actor | May authorize | May not authorize |
|---|---|---|
| UE client | Gameplay intents for its own controlled actor and approved account data reads | Durable outcomes, loot grants, role assignment, direct account mutation |
| Dedicated raid server | Admission checks, gameplay state, extraction state, and server-generated raid results | Arbitrary account/inventory writes or role changes |
| Matchmaking/Allocation | Queue and allocation state for authorized parties | Gameplay outcomes or player inventory |
| Backend service | Only operations approved for its principal and scope | Unbounded service-to-service authority |
| Administrator/support role | Documented controlled operations | Silent overwrite of gameplay or settlement authority |

Revocation propagation and cache lifetime are blocking decisions. Authentication may be short-lived, but authorization responses must state enough state (for example, account suspended) to prevent privileged actions during stale windows.

## 4. UE client and dedicated-server trust

### 4.1 UE client trust

The UE client is untrusted. It may predict presentation and movement only; it may not establish account identity, prove raid success, or mutate account, inventory, economy, or result state.

Client-originated data is treated as untrusted intent. The dedicated server must independently validate:

- Connection ownership of the pawn and player state.
- Allocation membership and admission capability.
- Account/character binding.
- Session freshness and revocation state as required by policy.
- Participant state, raid phase, position, range, state transition, and action rate.
- Extraction, loot, combat, and terminal-state authorization.

The client must never receive server signing keys, backend credentials, account database keys, moderation data, or unrelated party/account records. Authentication UI and token storage are implementation concerns; secure token handling remains a Security and client-platform requirement.

### 4.2 Dedicated-server trust

A dedicated server is a restricted backend actor, not a user. It must use a separate service identity with only the endpoints and capabilities needed for allocation, raid finalization, and approved result submission.

The dedicated server may:

- Validate and authorize admissions for its assigned allocation.
- Own transient raid state and server-generated sequence/outcome.
- Emit a versioned immutable raid result.
- Submit settlement proposals through an authenticated, idempotent service contract.
- Report health and server lifecycle events.

The dedicated server may not:

- Resolve arbitrary account credentials.
- Enumerate or mutate accounts outside its participant roster.
- Read unrelated inventory or progression.
- Write durable state directly to account or inventory storage.
- Accept a client result as final settlement evidence.
- Use player sessions to authenticate backend service calls.
- Retain or replicate bearer credentials or signing material to clients.

Server credentials and replay protection require platform-specific secret storage and key rotation, but no credential procedure is part of this foundation. Providers and storage mechanisms remain open decisions.

### 4.3 Trust boundary table

| Boundary | Trusted for | Untrusted for |
|---|---|---|
| UE client → dedicated server | Transporting bounded gameplay intent | Identity, outcome, loot, position authority, extraction completion |
| Dedicated server → Identity | Confirming allocation-bound service requests | User passwords or client-originated account claims |
| Dedicated server → Persistence | Authenticated result proposals | Direct arbitrary mutation of account/inventory state |
| Identity → backend services | Resolved principal and policy decisions | The caller's own claims to character/party ownership |
| Matchmaking → dedicated server | Server assignment and allocation roster | A server's right to grant any unallocated player entry |
| Administrative UI → backend | Approved admin intent | The right to overwrite authoritative gameplay or settlement records |

## 5. Session and admission contracts

### 5.1 Session states

A proposed session state machine is:

```text
Inactive -> Authenticating -> Active -> Refreshing
Active -> Revoked
Active -> Expired
Refreshing -> Active
Refreshing -> Expired
Refreshing -> Revoked
```

Session refresh, single/multi-device policy, maximum duration, idle timeout, concurrent session limits, and logout-all behavior are TBD. Session state must be verifiable and revocable.

### 5.2 Queue, allocation, and admission

The logical first-slice flow is:

1. Client authenticates and obtains an application session.
2. Character and party selection is checked against account/party authorization.
3. Matchmaking creates a queue ticket and later an allocation.
4. Allocation contains the canonical roster, raid configuration version, server assignment, expiry, and state.
5. Identity or a dedicated Identity resolver validates the session and participant relationship.
6. Dedicated server issues admission only after server-to-backend allocation verification.
7. The participant enters a server-owned reserved/spawning/in-raid state.

The allocation service must revalidate party and character eligibility at the allocation and admission boundaries. A stale queue ticket or session must not acquire a replacement ticket or bypass admission.

### 5.3 Admission capability

An admission capability is a separate short-lived server/audience-bound grant. It must identify or cryptographically bind:

```text
AdmissionGrant
  allocation_id
  raid_instance_id?       # may be reserved until the instance starts
  participant_id?
  account_id
  character_id?
  party_id?
  server_id / server_audience
  permissions[]           # minimum participant admission scope
  issued_at
  expires_at
  nonce / grant_id
  schema_version
```

Provider token format, signing/verification mechanism, and TTL are open decisions. The grant must be single-purpose and unsuitable as a persistent user credential. The dedicated server must verify audience, allocation, participant, server assignment, expiry, revocation state, and replay policy.

Client presentation of an admission grant alone is insufficient. The server must correlate it with the current transport connection and its resolved session principal.

### 5.4 Admission failure contract

Admission must fail closed and return a machine-readable reason class:

- `SESSION_EXPIRED`
- `SESSION_REVOKED`
- `ACCOUNT_SUSPENDED`
- `IDENTITY_MISMATCH`
- `CHARACTER_NOT_OWNED`
- `PARTY_NOT_AUTHORIZED`
- `ALLOCATION_EXPIRED`
- `ALLOCATION_RELEASED`
- `SERVER_MISMATCH`
- `GRANT_REPLAYED`
- `GRANT_INVALID`
- `PARTICIPANT_DUPLICATE`
- `RAID_NOT_ACCEPTING`
- `SCHEMA_UNSUPPORTED`

Client-safe details must omit provider identifiers, internal keys, roster internals, and secret state. Security events should retain a correlation ID and minimally sufficient server-side details.

## 6. Reconnect contract

Reconnect is a policy-controlled identity and allocation continuation, not a reason to invalidate the original raid state without review.

### 6.1 Reconnect eligibility

A reconnect attempt must pass all of:

1. Fresh authentication or a still-valid application session.
2. Same canonical account and selected character.
3. Same allocation and raid instance.
4. Existing participant state that is not terminal.
5. A reconnect grant or reissued server capability that matches the participant.
6. The reconnect attempt within the approved grace period.
7. Server capacity and duplicate-connection checks.

A stolen, copied, expired, or replayed grant must not replace the original account binding. Concurrent reconnect attempts require deterministic winner handling and must not create two participant actors or inventory views.

### 6.2 Reconnect state machine

```text
InRaid -> ConnectionLost
ConnectionLost -> Reconnecting: valid reconnect initiated within grace
Reconnecting -> InRaid: identity and state reconciled
ConnectionLost -> Abandoned: grace expires or policy rejects reconnect
InRaid -> TerminalState: elimination/extraction/server stop
Reconnecting -> TerminalState: terminal state wins
```

The reconnect grace duration is TBD and product-policy dependent. The handling of the disconnected pawn, extraction progress, input queue, loot snapshot, and party effects is unresolved. At minimum:

- A reconnecting participant gets a fresh server-authoritative snapshot.
- Client-cached health, inventory, zone progress, or raid outcome is not authoritative.
- Duplicate in-flight extraction attempts are reconciled to one server-owned attempt.
- Elimination and extraction ordering use server state and sequence.
- A terminal participant cannot reconnect into the raid.

### 6.3 Reconnect grant

The reconnect grant may be a fresh admission capability or a dedicated reconnect capability. If dedicated, it must bind:

- Allocation and raid instance.
- Account and character.
- Participant ID.
- Original session family or server-side replay identifier.
- Grant expiry/grace deadline.
- Connection/nonce or server-side replay prevention value.

The numeric grace, reconnection count, and ability to replace a live connection are blocking decisions.

## 7. Session revocation and account lifecycle

### 7.1 Required account states

```text
Provisioned | Active | Restricted | Suspended | Deleted | Restored
```

Exact state names and support for appeals/restoration are TBD. Required behaviors:

- `Active`: normal authentication and permitted gameplay.
- `Restricted`: account-specific capabilities may be denied while supporting limited reads/support.
- `Suspended`: sessions and allocations fail closed for prohibited actions.
- `Deleted`: identity references remain for audit and settlement integrity only as long as policy requires.
- `Restored`: a reviewed account-identity remapping and session restart policy is required.

Account deactivation must revoke or invalidate active sessions and prevent fresh queue/admission grants. Revocation propagation delay must be documented and tested.

### 7.2 Character lifecycle

The minimum contract distinguishes:

- Character creation and ownership.
- Character selection.
- Character suspension or removal.
- Character transfer or merge.
- Character deletion or anonymization.
- Character/account restoration.

Deletion must not silently break historical raid or settlement references. Retention and referential-integrity policy are owner decisions. A character name or ID must not be reused as a canonical identity shortcut.

## 8. Privacy and security

### 8.1 Data minimization

Store and transmit only:

- Canonical account/character identity needed for authorization.
- Session and grant state required for validation.
- Party/allocation/raid relationships needed for the active operation.
- Audit fields needed for security, moderation, dispute, or settlement.
- Provider subject identifiers only in the isolated external identity adapter and only if required.

Do not expose account IDs or provider subjects through public roster replication. Replica and telemetry payloads must classify identifiers and personal data. Account IDs should not be included in ordinary gameplay events unless an approved privacy event contract requires them.

### 8.2 Secrets and credentials

No secrets or credential procedures are included in this design. A future implementation must:

- Keep issuer verification keys, server service credentials, signing material, and database credentials outside source control and client packages.
- Use approved secure storage and workload identity where available.
- Rotate keys and credentials without preserving indefinite trust.
- Separate client, dedicated-server, backend-service, and administrator credentials.
- Audit key/credential issuance and revocation.
- Define break-glass access separately from normal operational roles.

Secret handling is owned by Security and deployment/platform owners. This document authorizes no provider or secret store.

### 8.3 Abuse and anti-forgery

Identity controls must mitigate:

- Copied, replayed, or expired sessions and admission grants.
- Character/account mismatch.
- Party member impersonation or unauthorized extraction for an eligible member.
- Duplicate participant and duplicate reconnect connections.
- Forged UE RPC claims of successful authentication or extraction.
- Stolen service credentials from a dedicated-server artifact.
- Account enumeration through inconsistent error messages.
- Excessive invalid authentication/admission attempts.
- Unauthorized administrative role or suspension changes.
- Provider subject linking to an existing account by an unverified flow.

Rate limits, lockout thresholds, replay windows, audit retention, and abuse-event handling are TBD and require Security, Backend APIs, and Moderation review.

### 8.4 Logging and telemetry

Required security evidence is:

- Authentication success/failure and reason class.
- Session creation, refresh, rotation, and revocation.
- Account, character, and provider-link state changes.
- Admission success/failure and correlation to allocation/raid.
- Reconnect success/failure and grace expiry.
- Authorization denial at backend and server boundaries.
- Administrative role, suspension, and restoration actions.
- Key/credential verification failure without secret material.

Do not log raw bearer tokens, admission capabilities, provider tokens, passwords, signing keys, or unnecessary personal data.

## 9. Migration and compatibility

No existing account system or player database is evidenced in the repository. The first implementation starts from an approved greenfield account schema, but later provider or schema migration may occur.

### 9.1 External identity migration

If later migration introduces or replaces an identity provider:

1. Preserve canonical `account_id` values.
2. Store provider/tenant plus external subject in the isolated identity adapter.
3. Add new links transactionally and mark verification state.
4. Require explicit, auditable account confirmation before merging or replacing an existing link.
5. Support dual-read or staged verification for a bounded overlap period if required.
6. Revoke old provider sessions and admission grants at cutover according to approved policy.
7. Record unmapped subjects for support review rather than creating silently merged accounts.
8. Preserve rollback and account-restore procedures.

### 9.2 Schema and service migration

Identity schema changes must:

- Add compatibility fields and versioned contracts.
- Use reviewed migrations with rollback or forward-recovery evidence.
- Avoid exposing provider-specific fields through canonical APIs.
- Preserve historical character, party, raid, and settlement references.
- Treat unknown schema versions as unsupported, not partially applied.
- Use reversible or auditable account/character deactivation rather than accidental destructive deletion.

### 9.3 Data retention and deletion

Deletion and privacy policies must balance:

- Immediate deactivation of active sessions.
- Removal or anonymization of display data and optional profile data.
- Required settlement/audit referential integrity.
- Statutory retention requirements and account restoration.
- Support/moderation evidence access.

The exact retention schedule is TBD. No current provider or storage choice is approved, and no deletion procedure is to be invented as a one-line database operation.

## 10. Testing needs

### 10.1 Unit and contract tests

- Account creation, external-link resolution, and canonical ID uniqueness.
- Character ownership and character/account mismatch.
- Session create, refresh, expiry, rotation, revocation, and logout-all.
- Role and permission precedence.
- Admission capability audience, expiry, replay, and schema validation.
- Reconnect grant binding and grace termination.
- Unknown/unsupported schema and malformed ID handling.
- Fail-closed behavior for backend outages and stale authorization.

### 10.2 Multiplayer and integration tests

- Valid client joins an allocated raid and reaches server-confirmed state.
- Wrong account, character, party, server, allocation, or raid is rejected.
- Stolen/copied admission grant cannot join or create a duplicate participant.
- Session expires or revokes during queue, allocation, or reconnect.
- One participant reconnects, duplicates are reconciled, and terminal state cannot be resumed.
- Elimination and reconnect, or extraction and reconnect, resolve by server sequence.
- Server crash/restart preserves or safely rejects in-flight identity/reconnect state.
- Repeated admission/reconnect calls produce one deterministic result.
- UE RPC cannot substitute for authentication or service authorization.

### 10.3 Security and privacy tests

- Replay of session, admission, reconnect, and settlement evidence.
- Token/provider subject mismatch.
- Cross-account character selection and duplicate party membership.
- Unrelated account/party/raid enumeration.
- Administrative role escalation or denied operation attempts.
- Telemetry/log output checked for credentials and excessive personal data.
- Account suspension or provider unlink prevents fresh admission.
- Revocation propagation delay within approved policy.

### 10.4 Evidence package

Identity acceptance evidence must include:

- Source revision and interface schemas.
- Provider-independent test fixtures and exact test commands.
- Session/admission/reconnect sequence diagrams or machine-readable traces.
- Test account/character/anonymized fixture identifiers.
- Authorization matrices and denied paths.
- Revocation, expiry, and migration test results.
- Telemetry privacy review.
- Security findings and retest evidence.
- Known gaps and unresolved numeric targets.

No acceptance claim is possible before the implementation and test environment exist.

## 11. Open provider and technology choices

The following remain explicitly undecided:

| Choice | Candidate classes, not selections | Decision owner |
|---|---|---|
| Identity provider | Standards-based managed issuer, self-managed issuer, or product-managed identity; exact vendor TBD | Identity and Accounts, Security |
| Application auth protocol | OIDC/OAuth-style, opaque session, or reviewed alternatives | Identity and Accounts, Security, Backend APIs |
| Token format | Signed self-contained claims, opaque server-looked-up tokens, or hybrid | Identity and Accounts |
| Canonical ID generator | UUID, ULID, or database-generated opaque IDs | Identity and Persistence |
| Account/character database | PostgreSQL or another reviewed durable store | Persistence and Security |
| Session store | Database, Redis candidate, or provider-managed session store | Identity, Persistence, Operations |
| Key/signing infrastructure | Provider-managed, KMS/HSM candidate, or certificate/key service | Security/Operations |
| UE token storage | Platform-specific secure storage or documented alternative | Client/Platform owner, Security |
| Service-to-service authentication | mTLS, workload identity, signed service token, or approved gateway | Backend APIs, Security, Operations |
| Admission/reconnect transport | Opaque capability, signed capability, or provider-backed access token | Identity, Matchmaking, Networking |
| Provider revocation propagation | Push, polling, short TTL, or hybrid | Identity and Security |
| Deployment/region/availability | TBD; no hosting platform or region is assumed | Operations and Architecture |

Provider choice must not leak vendor-specific IDs or tokens into canonical account APIs or gameplay state. Client, server, and backend integrations must be replaceable behind Identity and service contracts.

## 12. Blocking decisions

Before implementation approval:

1. Approve the identity provider and protocol, or explicitly defer integration with an adapter boundary.
2. Approve canonical account/character/session ID formats and ownership.
3. Approve session TTL, refresh, rotation, revocation propagation, and device/session limits.
4. Decide single-character versus supported party character semantics.
5. Approve admission capability format, TTL, audience, replay prevention, and one-time-use behavior.
6. Approve reconnect grace, disconnected pawn behavior, party consequences, and reconnect count.
7. Decide server process recovery and whether reconnect survives process replacement.
8. Approve account suspension, character removal/transfer, deletion, restoration, and retention policy.
9. Approve privacy classifications and account/character exposure in replication and telemetry.
10. Approve service-to-service and dedicated-server credential trust policy.
11. Approve provider migration and account-link confirmation policy.
12. Define service objectives for authentication/admission and outage failure behavior.

## 13. First-slice acceptance

The Identity and Accounts foundation is ready for implementation only when:

1. Canonical account, character, session, allocation, raid, participant, and reconnect IDs are specified and owned.
2. Authentication and authorization boundaries cannot allow client-originated identity or authority.
3. UE clients and dedicated servers use separate trust roles and credentials.
4. Admission verifies allocation, account, character, party, server, expiry, replay, and schema.
5. Reconnect is deterministic and cannot resume a terminal participant or duplicate a player.
6. Revocation, suspension, and session expiry fail closed within the approved propagation policy.
7. Direct account/inventory mutations by the dedicated server are prohibited.
8. Security, privacy, migration, and testing contracts have accountable owners.
9. Open provider/technology choices are recorded and are not represented as implemented decisions.

This proposal authorizes documentation and architecture review only. It does not authorize vendor onboarding, infrastructure, credential issuance, deployment, or production account data migration.

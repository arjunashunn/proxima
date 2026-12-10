# Social Foundation

**Status:** Design proposal — not implemented or production-deployable  
**Subsystem owner:** #32 Friends and Guilds  
**Scope:** Consent-aware friends, parties, guilds, privacy, moderation, and staged delivery  
**Repository basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [006_BACKEND_ARCH.md](../../.github/prompt_library/006_BACKEND_ARCH.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [BACKEND_ARCHITECTURE.md](BACKEND_ARCHITECTURE.md)

This document is a logical social-contract proposal. It does not approve a cloud provider, database technology, cache, message transport, region, deployment, retention period, scale target, or third-party service. PostgreSQL, Redis, Kubernetes, and any external social or messaging provider remain candidates only. Provider and scale choices are **TBD**. The `IDENTITY_ACCOUNTS_FOUNDATION.md` reference named by the swarm request is not present in this checkout; all identity assumptions therefore consume `BACKEND_ARCHITECTURE.md` and require review once the identity contract is published.

## 1. Scope and authority

The social subsystem owns durable and transient social relationships and the authorization rules that expose them to matchmaking, raid, voice, and moderation. It does not own:

- authentication or canonical account identity;
- gameplay membership or raid outcomes;
- raid server participant or extraction authority;
- inventory, loot, currency, or settlement;
- moderation verdict authority;
- matchmaking allocation or dedicated-server assignment;
- voice transport, quality, or codec selection.

Identity and Accounts remains authoritative for account/character identity, sessions, revocation, blocks where those are account-level, and permission principals. Persistence remains authoritative for approved durable records and recovery. Matchmaking consumes an immutable party snapshot for eligibility and allocation. It must not infer party membership by a client-supplied roster.

### Ownership summary

| State or operation | Authoritative owner |
|---|---|
| Account and session identity | Identity and Accounts |
| Friend relationship record | Friends and Guilds |
| Party state and raid roster snapshot | Friends and Guilds, with Matchmaking consuming it |
| Guild organization and membership | Friends and Guilds |
| Guild role and capability assignment | Friends and Guilds, after Identity authorization policy |
| Match allocation | Matchmaking and Dedicated Server Operations |
| Voice membership and transport | Voice, using social authorization |
| Abuse evidence and enforcement | Security and Moderation |
| Durable migration, backup, and restore | Persistence and Data |

## 2. Core principles

1. **Explicit, current consent:** Sending or accepting a social action requires the actor's account session and any separately required recipient consent.
2. **Permission-aware boundaries:** Every read or mutation checks the initiating principal, target principal, relationship state, and privacy policy.
3. **Fail closed:** Unknown, expired, revoked, blocked, or inconsistent social state denies discovery, invitations, presence, party entry, and guild-dependent operations.
4. **Separation of relationships:** Friendship, party membership, raid membership, guild membership, and voice membership are related but never interchangeable.
5. **Durable ids, opaque external values:** Account, character, relationship, party, guild, and action ids are canonical, opaque, and never accepted as authority solely because a client knows a display name.
6. **Server-side snapshots:** Allocation and raid entry use versioned, backend-validated membership snapshots rather than mutable client or party-leader arrays.
7. **User-controlled discoverability:** Social discovery is disabled or minimally visible unless the user explicitly opts in, and each channel is independently controlled.
8. **Minimal exposure:** Clients receive only fields needed for the requested experience; private presence, language, platform, location, guild information, and account details are not inferred or broadcast.
9. **No exactly-once assumption:** Retried writes use idempotency keys and reconcile a single logical state transition.
10. **No provider assumptions:** Data-retention, encryption, moderation automation, search, cache, and transport provider choices are undecided.

## 3. Participant consent and privacy

### 3.1 Consent model

| Action | Actor consent | Target/subject consent | Recheck |
|---|---|---|---|
| Send friend request | Current account session; outbound-friend policy | Recipient must accept or decline | On accept and once before presence/read access |
| Accept friend request | Both actors: sender's active request plus recipient session | Recipient is the accepting subject | Before creating or restoring accepted relationship |
| Block another account | Acting account session | Not required; unilateral safety boundary | Before every relationship read or interaction |
| Create party | Current account session | No participants are inferred | On member invite and final allocation snapshot |
| Invite to party | Inviter has party capability and can invite | Invitee must accept, unless a later approved policy creates a different opt-in | On invitation, acceptance, and allocation |
| Join guild | Applicant or inviter according to guild policy | Applicant opts in; applicant may be rejected | On join, role change, and guild-state read |
| Guild invitation | Authorized inviters | Invitee must accept or decline | On acceptance |
| Guild role change | Authorized role-granting principal | Subject should be informed; a consent model for high-impact owner transfer is required | Before and after role mutation |
| Party/raid feature sharing | Each account's privacy setting | Peer access only for approved fields | At snapshot creation and on reconnect |
| Social discovery lookup | Searcher's opt-in, if enabled | Subject's discoverability opt-in | Before every result; again after privacy-change propagation |

The following operations require no target consent if they are their own unilateral safety controls: blocking, muting in a user-controlled UI, leaving a party or guild, declining an invite, hiding presence, or disabling discovery. These operations still require a current session and audit the initiating account.

### 3.2 Privacy controls

Each account may independently control:

- search by a handle or externally supplied identifier;
- friend suggestions;
- cross-account discovery, exact scope **TBD**;
- online presence;
- presence location or game state;
- party/raid invite source: friends only, guild members only, or a user-selected allowlist;
- guild roster or membership visibility;
- whether accepted friends may inspect approved party readiness;
- whether telemetry or moderation evidence may be retained by a cross-service identifier;
- block and mute behavior.

Discovery must be opt-in rather than enabled solely by account creation. Search by canonical account ID is a support and integration operation, not public discovery. Social results must never reveal whether an account is absent, because that fact is dependent on privacy and abuse risk. A privacy change takes effect in the social read path; cache propagation delay and revocation grace periods are **TBD**.

### 3.3 Presence and visibility

Presence is derived or cached state, never a source of relationship authorization. A party or raid may receive a minimal view of each participant's in-party state, but other friends or guild members receive only fields approved by both the participant and relationship policy. Offline, invisible, in-match, and unavailable states must not be inferred from stale presence. Numeric presence latency is **TBD**.

## 4. Friend graph

### 4.1 States and lifecycle

```text
FriendRequest
  request_id
  requester_account_id
  recipient_account_id
  state: PENDING | ACCEPTED | DECLINED | WITHDRAWN | EXPIRED | BLOCKED
  created_at
  expires_at
  privacy_context
  idempotency_key
  schema_version
```

```text
FriendRelationship
  relationship_id
  account_id_a
  account_id_b
  state: ACTIVE | REMOVED | BLOCKED
  established_at
  removed_at?
  removed_by_account_id?
  schema_version
```

Lifecycle rules:

- One logical PENDING request exists per unordered account pair while allowed.
- Acceptance creates or restores exactly one canonical active relationship.
- Withdrawal, decline, removal, or block terminates only the intended relationship or request.
- A block is directional and may create or preserve hidden relationship records for safety and moderation.
- Blocking either side prevents friend access, requests, invitation, presence exposure, party search, guild discovery, and voice invite behavior until the block state is removed.
- Repeated requests/acceptances/removals use stable idempotency keys and return the original logical result.
- Request expiry and re-request cooldown are **TBD**.
- Export, erasure, appeal, and relationship-history retention are **TBD**.

Friendship provides no default raid, inventory, trading, guild, or moderation authority. Any feature must declare its own permission contract.

## 5. Party boundaries

### 5.1 States and ownership

```text
Party
  party_id
  leader_account_id
  state: FORMING | READY | MATCHED | ACTIVE | DISSOLVED
  member_count
  member_ids[]
  invite_policy
  raid_allocation_id?
  party_version
  expires_at
  schema_version
```

```text
PartyMember
  party_id
  account_id
  character_id?
  role: MEMBER | PARTY_LEADER
  member_state: INVITED | ACCEPTED | READY | QUEUED | ACTIVE | LEFT
  invited_by_account_id
  joined_at
  idempotency_key
```

A party is a short-lived coordination unit, not a guild. It may exist outside a raid for future approved uses, but it must never imply guild membership or shared item authority. Party membership is revalidated during matchmaking, allocation, raid entry, and reconnect. A stale party invitation or member record cannot authorize a raid or server endpoint.

The initial raid scope is explicitly limited:

- `PARTY` support may be omitted from the first raid if product approval still requires a one-character participant model.
- If supported, first-slice member count, ready rules, leader capabilities, and invite policy are **TBD**.
- A participant may leave or disconnect under separately approved gameplay/reconnect rules.
- Party leader may initiate only approved party actions; the leader cannot grant friends, guild roles, inventory, or raid authority.
- Only the Matchmaking and Raid/Allocation boundary may turn an accepted party snapshot into an allocation roster.

### 5.2 Party lifecycle

1. `CreateParty` requires current identity and creates one owner/principal.
2. `InvitePartyMember` requires party invitation capability, privacy/relationship policy, and recipient consent.
3. `AcceptPartyInvite` consumes the exact invite and the current session.
4. A member becomes `READY` only through an explicit or approved default readiness action.
5. `CreateQueueTicket` consumes a versioned immutable party snapshot.
6. Matchmaking validates the roster against friend/guild privacy and eligibility policy and returns a match or allocation reference.
7. `JoinRaid` revalidates allocation, participant, session, and party snapshot.
8. Leaving, disconnect, removal, or block transitions the member and may change readiness or invalidate allocation according to an approved policy.
9. Dissolution occurs on owner choice, membership loss, allocation expiration, raid terminal state, or timeout policy.

Disconnect grace, reconnect, reassignment, leader succession, kick, ready timeout, disband delay, and automatic removal are **TBD**.

### 5.3 Party permission matrix

| Capability | Owner/leader | Invited member | Accepted member |
|---|---|---:|---:|
| Invite participants | Approved policy only | No | If policy grants |
| Remove member | Yes | No | No |
| Transfer leader | Approved policy only | No | No |
| Set readiness | Own action only | Own action | Own action |
| Leave/dissolve own membership | Yes | Yes | Yes |
| Start matchmaking | Approved policy only | No | No |
| Accept or decline party invite | N/A | Own invitation only | N/A |
| View private member presence | According to privacy and party policy | Own presence only | Party-approved fields only |

Any additional role or capability must be explicit and versioned. Social group membership does not imply permission to modify a raid, server, inventory, or account.

## 6. Guild boundaries

### 6.1 States and lifecycle

```text
Guild
  guild_id
  name_metadata
  owner_account_id
  state: PROPOSED | ACTIVE | SUSPENDED | DISBANDED
  visibility: PRIVATE | INVITE_ONLY | DISCOVERABLE
  member_count
  guild_version
  created_at
  state_changed_at
  schema_version
```

```text
GuildMembership
  guild_id
  account_id
  role_id
  state: INVITED | PENDING_APPROVAL | ACTIVE | SUSPENDED | LEFT | REMOVED
  joined_at
  invited_by_account_id?
  removed_at?
  idempotency_key
```

Guild names and tags may require canonical uniqueness, moderation, localization, and reserved-word policy. These naming rules are **TBD**. The document intentionally uses no named product convention.

Lifecycle:

1. A single accountable guild owner creates a guild record.
2. Invitations or applications require explicit policy and the subject's consent.
3. An authorized acceptor changes `PENDING` or `INVITED` to `ACTIVE`.
4. Roles are assigned by versioned role records, not display-name or client claim.
5. A member may leave at any time according to retention/audit policy.
6. Kick/suspend/remove actions require actor capability and create an auditable event.
7. Owner transfer requires stronger, separately approved confirmation and succession rules.
8. Disband requires owner or approved organizational authority and a deterministic member-notification and retention policy.
9. Suspension may disable features but must preserve the moderation and recovery evidence needed to reverse or finalise enforcement.

Guild membership is distinct from friendship and party membership. It provides no loot sharing, raid entry, economy, or account administration unless separately authorized.

### 6.2 Baseline guild roles

The first implementation may use only an explicit owner/member model. Officer and moderator roles are staged features. Roles and capabilities below are proposed names only:

| Role | Create guild | Invite/approve | Remove member | Assign role | Disband/transfer |
|---|---:|---:|---:|---:|---:|
| Owner | Yes | Approved | Approved | Approved | Yes |
| Officer | No | If granted | If granted | No, unless later granted | No |
| Member | No | No, unless later granted | No | No | No |

Role-specific recruitment, treasury, content, announcement, and calendar permissions are not in the first raid scope and must be separately designed.

### 6.3 Guild privacy and discovery

Guild discoverability is disabled by default unless the guild and subject opt into it. Discoverable guild records expose only approved public metadata, never member accounts, presence, private communications, or moderation evidence.

Guild roster access distinguishes:

- public/directory metadata;
- member-only roster;
- officer-only restricted roster;
- moderation/support access under audit.

Search and recommendation providers must not receive raw account identifiers or private roster data unless approved by privacy and security policy. Provider choice is **TBD**.

## 7. Logical service contracts

All requests contain a schema version, authenticated principal, idempotency key where a stateful mutation may retry, and a privacy context. All responses contain explicit state or a stable denial reason.

```text
CreateFriendRequest(requester_session, recipient_account_id,
                    privacy_context, idempotency_key)
  -> FriendRequestResult

RespondToFriendRequest(friend_request_id, response,
                       idempotency_key)
  -> FriendRelationshipResult

RemoveFriend(friend_relationship_id, idempotency_key)
  -> RelationshipResult

SetRelationshipPrivacy(account_id, privacy_settings,
                       idempotency_key)
  -> PrivacySettingsResult
```

```text
CreateParty(party_create_request, idempotency_key)
  -> Party

InvitePartyMember(party_id, invited_account_id,
                 idempotency_key)
  -> PartyInvitation

AcceptPartyInvite(party_invite_id, idempotency_key)
  -> PartyMember

LeaveParty(party_id, account_id, reason, idempotency_key)
  -> PartyResult

CreatePartyAllocationSnapshot(party_id, raid_config_version,
                             idempotency_key)
  -> PartyAllocationSnapshot
```

```text
CreateGuild(guild_create_request, idempotency_key)
  -> Guild

InviteGuildMember(guild_id, account_id, role_id,
                  idempotency_key)
  -> GuildInvitation

RespondToGuildInvitation(guild_invitation_id, response,
                         idempotency_key)
  -> GuildMembership

ChangeGuildRole(guild_id, account_id, role_id,
               idempotency_key)
  -> GuildMembership

LeaveGuild(guild_id, account_id, idempotency_key)
  -> GuildResult

RemoveGuildMember(guild_id, account_id, reason,
                  idempotency_key)
  -> GuildResult
```

Stable denial classes include `UNAUTHENTICATED`, `ACCOUNT_REVOKED`, `FORBIDDEN`, `BLOCKED`, `NOT_FOUND_OR_HIDDEN`, `INVALID_STATE`, `INVITE_EXPIRED`, `CONSENT_REQUIRED`, `POLICY_RESTRICTED`, `SCHEMA_UNSUPPORTED`, `CONFLICT`, and `NOT_IMPLEMENTED`.

Not-found and hidden-target responses must use a privacy-safe representation. They must not reveal block status or account existence unless a separately approved support policy permits it.

## 8. Moderation and privacy

The social and moderation boundaries meet at report submission, evidence, enforcement, and appeals:

- The social service accepts report references and user-facing block/mute choices but does not create final enforcement verdicts.
- Security and Moderation owns report state, prohibited-content classification, enforcement, appeal, and retention policy.
- Enforcement of a social relationship or guild feature must reference an immutable action ID and principal authorization.
- Bans, suspensions, and content actions propagate to party invite, guild, voice, matchmaking, and discovery according to the approved enforcement contract.
- Escalations preserve the minimum evidence needed for review and avoid copying private communications into unrelated systems.
- Automated moderation is not assumed. Human review, confidence thresholds, false-positive handling, appeals, and data residency are **TBD**.

Private communications and voice are not social graph ownership. If voice or chat is introduced:

- joining, muting, blocking, guild-party voice boundaries, and transport access are authorization checks;
- recording, transcription, analytics, and content review require separate explicit opt-in and policy;
- voice/communication data retention is **TBD**;
- the communication provider and transport are **TBD**.

Administrative tooling may suspend or restore a relationship feature, guild, or participant under a least-privilege workflow. Admin tools must not silently reveal or mutate private social data. All admin reads and writes require audit.

## 9. Abuse and threat boundaries

Minimum threat coverage:

- friend-request spam and repeated request churn;
- unsolicited party/guild invites;
- acceptance or invite replay;
- ID enumeration and private-presence leakage;
- stale membership accepted after block, removal, role revocation, account revocation, or guild suspension;
- client-supplied guild/party/leader identity;
- role escalation or owner transfer replay;
- cross-character identity mixing;
- guild/member impersonation;
- discovery scraping;
- bot-assisted invite, friend, or guild growth;
- coordinated abuse and retaliation;
- cache/display of revoked or blocked relationships;
- administrative overreach or inconsistent audit;
- social event cardinality abuse;
- erasure versus safety-evidence conflict.

Rate limits, bot thresholds, cooldowns, abuse event windows, and enforcement response time are **TBD**. Any automatic action must be reversible or reviewable by the Moderation owner.

## 10. Test contracts

Tests must prove behavior, not only data shape. Minimum unit and integration cases:

| Area | Required evidence |
|---|---|
| Friend consent | Duplicate request, accept, decline, withdraw, removal, and idempotent retry converge to one state |
| Friend privacy | Blocked, removed, unknown, and invisible accounts cannot discover or read protected presence |
| Party ownership | Invite/accept/leave/remove/dissolve, leader succession, and stale invitation behavior |
| Party allocation | Matchmaking and raid entry accept only a valid, current, authorized snapshot |
| Guild lifecycle | Create, invite, accept, reject, leave, remove, suspend, role change, owner transfer, disband |
| Role authorization | Least-privilege matrix is enforced at API and read-model boundaries |
| Account/session | Revoked, expired, mismatched, and replayed sessions fail closed |
| Privacy propagation | Privacy changes and block actions take effect before relationship/party/guild exposure |
| Moderation | Reports do not fabricate enforcement; blocked/suspended state denies approved features |
| Duplicate delivery | Stable idempotency keys return original logical result and produce no duplicate relationship |
| State integrity | Unsupported schema versions are rejected or quarantined, never partially applied |
| Reconnect/disconnect | Stale or disconnected party state cannot enter or remain in allocation/raid membership |
| Tenant isolation | An account cannot inspect or mutate another account's guild or relationship by identifier guessing |

Where supported, tests should include simultaneous writes, cache expiry, reconciliation, service outage, and retry. End-to-end evidence must distinguish social authorization success from matchmaking or raid success.

## 11. Telemetry contracts

Social event names and payloads must be versioned, privacy-classified, and sampled only after a telemetry owner-approved policy.

Required event families:

- friend request create/respond/remove/block;
- privacy setting change;
- discovery lookup request/result/denial;
- party create/invite/accept/leave/remove/dissolve;
- party snapshot create/revalidate/expire;
- guild create/invite/accept/leave/remove/role-change/suspend/disband;
- invite/relationship/role authorization denial;
- moderation report and enforcement reference created;
- reconciliation, duplicate, and stale-state outcomes;
- provider/dependency failure, where external providers exist.

Event payloads must not contain private relationship graphs, communication content, raw block reasons, or location beyond an approved privacy class. Account identifiers may be present only for approved diagnostics. Social events require correlation IDs that do not enable cross-service linkage beyond the approved telemetry model.

Telemetry must never be a social authorization source and must not block party or guild state mutations. The event transport, event ID, cardinality, sampling, alerting, retention, and dashboard ownership are **TBD**.

## 12. Scale and retention

The following values are not approved and are explicitly **TBD**:

- concurrent accounts and active relationships;
- friend graph size per account;
- request throughput and invite volume;
- party count and first-raids party size;
- guild count and guild membership limit;
- party/guild read and write throughput;
- discovery query volume;
- presence update rate;
- cache strategy and invalidation latency;
- database partitioning/sharding;
- cross-region replication;
- availability, recovery point, recovery time, and consistency objectives;
- request latency and queue latency;
- audit log retention;
- friend-request and invitation retention;
- removed/left membership history retention;
- block and mute retention;
- guild archive and disband retention;
- moderation evidence retention;
- privacy-change history retention;
- telemetry event retention;
- erasure and legal hold resolution;
- provider, cloud region, and cost limits.

Numeric targets require evidence and owner approval before implementation or production deployment.

## 13. Staged delivery

### Stage 0 — Contract ready

- Identity and Account contract names principal and character semantics.
- Persistence and moderation ownership boundaries are reviewed.
- Party and raid snapshot policy is resolved.
- Privacy defaults and discovery opt-in controls are approved.
- Scale, retention, providers, and SLAs remain **TBD** until evidence exists.

### Stage 1 — First raid: minimum social

The implementation may deliver:

- account privacy and block controls;
- opt-in friend requests and accepted friend relationships;
- no public discovery beyond explicitly controlled lookup;
- one-character or an approved minimal party model;
- party invitation/acceptance/leave and allocation snapshot;
- server-side revalidation for matchmaking and raid entry.

Guild features are not required for the first raid. Voice may consume the same authorization snapshots but is owned and tested by the Voice subsystem.

### Stage 2 — Account continuity

- richer presence and privacy controls;
- reconnect and party recovery policy;
- friend-only or allowlist invite defaults;
- optional guild invitation and one-party baseline;
- guild member/officer role model;
- basic moderation reporting and block propagation;
- operational dashboards and abuse controls.

Party and guild features must not become prerequisites for completing the first raid.

### Stage 3 — Guild and community operations

- guild discovery and recruitment opt-in;
- guild applications and officer workflows;
- guild announcements and approved guild-visible features;
- larger organizational settings and role catalogs;
- guild policy and support tooling;
- audit, appeals, archive, and disband workflows.
- external discovery or marketplace integrations only after privacy/security review.

### Stage 4 — Beyond the raid

Possible later scope, each requiring a separate owner proposal:

- in-world social hubs or facilities;
- guild objectives or scheduling;
- role-based guild-owned facilities;
- social profiles and public activity;
- cross-session parties and persistent squads;
- shared communication rooms;
- social achievement or reputation surfaces;
- platform, cross-account, or external identity linking;
- social search, recommendations, or machine-assisted discovery;
- large-scale groups or community/coalition models.

These features must not copy a named product or assume a particular social platform. The scope, provider, retention, and scale remain owner decisions.

## 14. Acceptance gates

The social subsystem is ready for implementation only when:

1. Identity and Account provides canonical identity, session, and revocation semantics.
2. Friend, party, and guild state machines have approved role and consent matrices.
3. Social discovery is explicitly disabled or opt-in and every surface has a privacy class.
4. Party snapshots are approved for matchmaking and raid entry.
5. Blocks, removals, revocations, and role changes deny stale party/voice/guild authorization.
6. Moderation, audit, retention, erasure, and appeals have named owners and policies.
7. Idempotency, duplicate delivery, reconciliation, and cache invalidation behavior is tested.
8. Scale, availability, retention, provider, region, and cost targets are set with evidence.
9. Telemetry omits private relationship, communication, location, and moderation detail unless explicitly approved.
10. First-raid scope does not accidentally require guild or broad-discovery functionality.

Until those gates pass, this document defines a proposal only and authorizes no code, schema, provider, or cloud deployment.

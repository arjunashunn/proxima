# Voice Foundation

**Status:** Proposed foundation specification; not implemented or deployed  
**Scope:** Voice session lifecycle, authorization, safety controls, and first-raid scope boundary  
**Owner:** Voice (subsystem 31); integration owners are Identity and Accounts, Networking, Audio Systems, Backend APIs/Administration, Security/Moderation, Accessibility/Localization, QA/Automation, and Operations  
**Source basis:** [SWARM_MASTER_PROMPT.md](../../.github/SWARM_MASTER_PROMPT.md), [004_AUDIO_BIBLE.md](../../.github/prompt_library/004_AUDIO_BIBLE.md), [006_BACKEND_ARCH.md](../../.github/prompt_library/006_BACKEND_ARCH.md), [SWARM_BASELINE.md](../architecture/SWARM_BASELINE.md), [AUDIO_PRODUCTION_FOUNDATION.md](../audio/AUDIO_PRODUCTION_FOUNDATION.md), and [BACKEND_ARCHITECTURE.md](BACKEND_ARCHITECTURE.md)

This document defines proposed voice behavior and contracts. It does not authorize a provider, protocol, account of a third-party service, live voice deployment, recording, transcription, or synthetic voice. No live voice service exists in the current repository.

## 1. Scope decision

**Voice transport is later scope, after the first authoritative raid foundation.** The first raid milestone must reserve stable voice contracts and safety states, but it does not require live in-game voice.

For the first raid:

- The dedicated raid server remains authoritative for raid membership and its participant roster.
- Voice session/channel membership is not used as authority for raid entry, combat, extraction, or settlement.
- P0/P0-equivalent runtime presentation may include deterministic `Muted`, `Unmuted`, `PermissionDenied`, `TransportFailed`, `ChannelJoined`, and `ChannelLeft` states for a future client, but those states must not claim that a live transport was successfully established.
- One representative player and server-owner flow may use a test seam or disabled state to verify authorization, mute, reconnect, and fallback behavior.
- No recorded, streamed, transmitted, transcribed, or retained player audio is approved as part of the first raid.

Live party or raid voice becomes a later gated feature after Identity, party/social permissions, privacy/moderation policy, transport selection, Accessibility/Localization, retention, and abuse testing are approved.

## 2. Session and channel model

A voice session is a time-bound grouping of one or more channels for an identified product context. The authoritative server or matching voice control service must record session state; transport infrastructure must not independently grant membership.

```text
VoiceSession
  voice_session_id
  context: PARTY | RAID | FACILITY | DIRECT | ADMIN | TEST
  context_id
  state: CREATED | ACTIVE | CLOSING | CLOSED | FAILED
  owning_authority
  member_roster_version
  expires_at
  schema_version
  idempotency_key

VoiceChannel
  voice_channel_id
  voice_session_id
  mode: TALK | LISTEN_ONLY | DISABLED
  speaking_permission_policy
  invite_policy
  schema_version

VoiceMembership
  voice_membership_id
  voice_session_id
  voice_channel_id
  account_id
  character_id?
  role
  state: INVITED | ACTIVE | MUTED_LOCALLY | SUSPENDED | LEFT | EXPIRED
  joined_at
  ended_at?
  schema_version
```

### Membership rules

1. Canonical account and character identities come from Identity and Accounts.
2. Membership must be checked against the account session, party, raid allocation, and channel policy.
3. Raid-context membership must contain only participants authorized by the current raid allocation.
4. A raid participant leaving or reconnecting receives a revalidated membership view; stale membership cannot remain active after session, party, allocation, or account-state revocation.
5. Channel grants are revocable and deny by default.
6. A roster change is represented by a monotonically versioned session state so clients can reconcile joins, leaves, expiry, and disconnects.
7. Creating or extending a session requires an idempotency key. Retries return the original logical session or membership state.
8. Connecting to a channel is not evidence that participation in a raid or party is valid.

### Channel categories

- **Party channel:** optional and only for members of an authorized party.
- **Raid channel:** optional and limited to authorized participants in the active or closing raid context.
- **Facility/social channel:** later scope; may require its own membership and consent contract.
- **Direct channel:** later scope; subject to friends/privacy/block policy and mutual opt-in.
- **Admin/triage channel:** restricted to authorized operations or moderation personnel and excluded from ordinary telemetry.

The product should not silently place players into an always-on party, raid, or direct channel. Joining is an explicit action or an approved, disclosed default chosen during raid/party setup.

## 3. Consent and permission lifecycle

Voice participation requires separate consent for:

1. microphone or device access;
2. joining a specific channel or communication context;
3. sending live audio;
4. receiving live audio;
5. optional recording or moderation review, if later approved;
6. optional transcription, if later approved.

Device permission is a platform/client responsibility. Session membership and sending permission are server/client-control-plane responsibilities. Neither client camera/microphone state nor device permission can create a server membership.

The control-plane lifecycle is:

```text
RequestJoin -> policy check -> membership granted -> channel joined ->
send/receive consent reconciled -> channel leave/session close
```

Send access must recheck session membership and, if the channel or session policy requires it, account restrictions. Receive access must recheck local mute/block preferences and channel membership. A server response must not disclose unauthorized channel participants or hidden session details.

For first-raid documentation, device consent and live-send consent are required before any future implementation. A denied, revoked, expired, or unconfirmed consent state fails closed.

## 4. Client/server boundaries

### Voice owner

The Voice owner owns:

- session, channel, membership, and consent state machines;
- logical join/leave/join-state APIs;
- permission and policy enforcement;
- mute/block/report integration contracts;
- transport readiness and session event semantics;
- privacy, retention, moderation, and evidence interfaces;
- stale/reconnect/retry reconciliation.

### Identity and Party owners

Identity and Accounts validates the principal and session. Matchmaking/Friends/Guilds, when applicable, define party and social eligibility. The Voice owner consumes those decisions but does not redefine them.

### Dedicated raid server

The dedicated raid server owns the raid participant roster and raid lifecycle, but it is not the durable voice data authority. It may veto or revoke a voice context membership when the allocation or raid participant state is no longer valid.

### Client

The client owns:

- device discovery and platform permission requests;
- user consent and local mute/deafen/block state;
- push-to-talk or voice activity interaction;
- local input/output routing and volume controls;
- local disconnect/reconnect presentation;
- report, block, and mute affordances.

The client must treat server membership as revocable and must not grant itself a channel or send permission. Raw audio or transport state must not be included in gameplay settlement payloads.

### Audio presentation

Audio Systems owns capture/preprocess/playback presentation, 3D/channel routing, mix, and accessible indicators. It consumes Voice events but does not establish membership or moderation outcome. Semantic events must use the repository event convention, remain presentation-only, and never include raw audio or unauthorized account state.

### Candidate control-plane contracts

These are logical contracts; they do not select a wire protocol or provider:

```text
CreateVoiceSession(context, context_id, participants, consent_policy,
                   idempotency_key) -> VoiceSession

JoinVoiceChannel(session_id, channel_id, account_id,
                 consent_receipt, idempotency_key) -> VoiceMembership

LeaveVoiceChannel(membership_id, reason, idempotency_key) -> LeaveReceipt

ReconcileVoiceSession(session_id, roster_version, idempotency_key)
  -> VoiceSessionSnapshot

RevokeVoiceMembership(membership_id, reason, authority_context,
                      idempotency_key) -> RevokeReceipt
```

The transport's media-plane interface is separately owned and must only receive short-lived capability evidence for a session/channel the control plane has approved.

## 5. Mute, deafen, block, and report controls

Controls must be available in gameplay and settings surfaces without depending on a live transport:

- **Local mute:** prevent a selected participant's audio from reaching this client only. It must persist only to the extent approved by account/privacy policy.
- **Deafen:** suppress received voice at the client. It must have clear visual/state feedback and must not grant or remove network send permission.
- **Self mute:** stop this client from sending audio. It must be immediate, visually and audibly accessible when configured, and fail closed on transport reconnect.
- **Push-to-talk:** sending is enabled only while activated and a server-confirmed send permission is valid.
- **Automatic voice activity:** optional and only after explicit consent, sensitivity controls, and a visible activity indicator.
- **Block:** prevent future direct/facility voice and other user communications only through the owner of the social graph; it must be enforced for all applicable channels.
- **Report:** preserve the minimum evidence needed to investigate abuse, including a short reference window if recording is lawfully and transparently enabled.

Block must not silently alter raid authority or gameplay. Report must not imply that raw voice was recorded before an approved recording policy exists.

### Report contract

```text
ReportVoiceAbuse(reported_account_id, voice_session_id, channel_id,
                 event_time_range?, report_category,
                 evidence_reference?, idempotency_key)
  -> AbuseReportReceipt
```

Reports require authenticated identity, least-privilege moderation access, a stable reference, and an immutable audit receipt. A reporter must receive an honest acknowledgment without privileged details about moderation action.

## 6. Moderation, privacy, and retention

### Moderation policy

- Moderation decisions may suspend sending, receiving, joining, or account-wide voice privileges.
- Suspensions require reason codes, an actor/authority, scope, effective time, expiration or appeal state, and audit evidence.
- A moderation action must not mutate raid, inventory, economy, or settlement authority.
- Moderation and operations staff receive only the data needed for the case.
- Any automated moderation decision is reviewable and does not itself authorize permanent consequences.
- No server-side recording or transcription is authorized by this document.

### Privacy

- Voice payloads and media metadata are high-sensitivity data.
- Account identifiers, session identifiers, channel membership, and location-like raid context must not appear in uncontrolled logs or public payloads.
- The client/server control plane must classify voice-related telemetry and avoid raw audio in analytics.
- Region, third-party data processing, lawful basis, user notices, and deletion rights require policy and legal review before service selection or deployment.
- End-to-end encryption, transport encryption, key ownership, moderation access, and content-handling guarantees remain open decisions.

### Retention

No retention period is set in this foundation. Retention policy must define:

- control-plane membership and audit lifetime;
- operational transport logs and diagnostics lifetime;
- report/evidence lifetime;
- moderation decision lifetime;
- recorded or transcribed audio lifetime, if recording/transcription is later approved;
- deletion, legal hold, and appeal exceptions.

Raw voice should not be recorded, retained, or sampled by default. If recording is approved later, it requires explicit disclosure and consent, purpose limitation, access control, expiration, and auditable deletion.

## 7. Accessibility and localization

Voice-related UI and feedback must not depend on hearing or speaking:

- mute and deafen state use icons plus persistent text/state;
- push-to-talk and voice activity have visible activity indicators;
- channel join, leave, failure, and permission-denied states have visual and textual equivalents;
- speaking indicators expose text or status to assistive technology where the platform supports it;
- users can adjust receive volume and, later, microphone/input controls;
- no gameplay-critical cue may rely only on live voice.
- text chat or other approved non-voice communication is a fallback, not a claim of feature parity.

Localization keys must cover labels and statuses:

```text
voice.channel.joined
voice.channel.left
voice.channel.permission_denied
voice.channel.transport_failed
voice.user.muted
voice.user.unmuted
voice.report.submitted
voice.recording.consent_required
```

No raw prose or locale-specific state should be embedded in event names or middleware assets. Live voice content, if later supported, requires the locale, subtitle, transcription, fallback, and rights policies in the Audio and Accessibility/Localization foundations.

## 8. Operational behavior

Operations must provide:

- session creation, join, leave, revoke, reconnect, and close counters;
- authorization failure and stale-membership detection;
- control-plane delivery/lag/quarantine views;
- media readiness and transport failure classes without account or audio-content identifiers;
- moderation and report action counts, latency, and audit completeness;
- privacy-safe diagnostic traces using stable session/membership references;
- deterministic rollback or disable behavior for transport outage.

Numeric thresholds, availability objectives, retry windows, and platform budgets are intentionally TBD. Voice transport selection must occur only after evidence is available and no voice design may invent cost or scale targets.

## 9. Abuse tests

The first voice acceptance suite must include, at minimum:

| Test | Required result |
|---|---|
| Unauthenticated join | Membership denied; no channel capability issued |
| Expired/revoked identity | Join denied or existing send/receive capability revoked |
| Unauthorized party/raid channel | Channel and roster details not disclosed; join denied |
| Mismatched allocation or raid participant | Membership denied or revoked |
| Stale/duplicate join retry | One logical membership or idempotent existing result |
| Leave, reconnect, and session close | Send/receive stops and no stale channel capability remains |
| Self mute/deafen/block | Correct local behavior without changing server or raid authority |
| Push-to-talk/voice activity mismatch | Rejected send transition fails closed |
| Transport reconnect | Consent and membership revalidated; no automatic unauthorized send |
| Report submission | Authenticated, auditable, and privacy-minimized receipt |
| Spam/repeated join/leave | Bounded, traceable attempts; no service-side authority mutation |
| Server/transport outage | Controls and UI fail safely; raid session remains independently valid |
| Stale moderation suspension | Existing send/receive access revoked on reconciliation |
| Replay or forged capability | Rejected or bound to the correct session, membership, and expiry |

Abuse tests must also prove that voice controls cannot alter raid, extraction, inventory, economy, or settlement authority.

## 10. Operational and QA evidence

Before live voice implementation approval, evidence must include:

- a deterministic session/channel/membership state-machine test;
- replay, mismatched identity, stale allocation, and permission-revocation tests;
- mute, block, report, suspension, and reconnect integration tests;
- privacy review of logs, telemetry, reports, retention, and deletion;
- platform/device and assistive-accessibility matrix;
- locale and fallback coverage for all user-facing voice states;
- disable/rollback and transport-outage behavior;
- moderation access, audit, and appeal workflow evidence;
- transport performance and privacy measurements once a candidate is selected.

Evidence storage, numeric targets, and hardware/platform matrices remain open decisions and must not be inferred from this foundation.

## 11. Acceptance boundary

Voice is accepted as a foundation specification only when reviewers agree on:

1. live voice remains later scope and the first raid has no unauthorized live-voice claim;
2. canonical session, channel, and membership identities and schemas;
3. server/client authority and consent boundaries;
4. mute, deafen, block, report, suspension, and revoke behavior;
5. moderation, privacy, consent, and recording/transcription restrictions;
6. retention and deletion policies with named owners;
7. accessibility and localization requirements;
8. abuse and operational test evidence;
9. provider-independent transport selection criteria and no invented cost or scale targets.

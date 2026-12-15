# Voice control foundation

This is **not live voice or a production service**. It implements a synchronous,
raid-only authorization check against the existing Identity and Matchmaking
interfaces, an opt-in HTTP control endpoint, and an Unreal local-player control
subsystem. It does not create a voice channel, issue a credential, connect a
provider or transmit audio. A successful check reports
`transport: "UNAVAILABLE"`; it is not membership or permission to send/receive.
No data, raw audio, recording or transcription is persisted by these modules.

Run offline: `node --test services\voice\test\voice.test.js` from the repository root.
The tests exercise the real Identity and Matchmaking logic using local test
fixtures. Mock connection/policy adapters and the mock raid server are explicitly
not production authorities or evidence of live multiplayer.

## Directional pair authorization

`createRaidVoicePairAuthorization` binds social pair privacy as a **mandatory**
conjunct, not an optional post-join preference. It requires the same Identity,
Matchmaking, exact live `admission.isConnected`, `policy.mayJoin` and trusted
clock ports as the member check, plus:

- `connections.resolve(connectionId)` returns fresh
  `{connectionId, credential, allocationId, state:"CONNECTED"}` only from an
  independently authenticated live connection registry. Caller-supplied
  account/session/assignment claims are not accepted as identity. Credentials
  remain inside this trusted server process and are never returned or cached.
- `consent.maySend({listener,speaker})` and
  `consent.mayReceive({listener,speaker})` return literal `true` only for current
  explicit scoped consents; these bindings include connection/account/character/
  session/revision/allocation/server/lease. Consent must be invalidated on
  disconnect/reauthentication and must not be inferred from local UI state.
- `pairPrivacy.check({allocationId,accountId,peerAccountId})` must be the trusted
  social pair-policy adapter (`accountId` listener, `peerAccountId` speaker).
  `createLocalVoicePairCheck` maps this to its fresh authenticated assignment and
  bidirectional SQLite block check, with mandatory service and privacy policy.
  Missing, asynchronous, unavailable or nonliteral-success evidence denies.
- `lifecycle.subscribe(onInvalidate)` registers a trusted host notification
  callback and returns an unsubscribe function. The host must publish session,
  block/privacy, consent, moderation, connection, allocation and lease changes.
  `invalidate()` explicitly invalidates any in-progress decision; `close()`
  permanently denies checks and removes the subscription.

The only request shape is
`check({listenerConnectionId,speakerConnectionId})`. Both identities must be
currently authenticated and admitted under the same active allocation/server/
fenced lease; both member policies, the speaker's send consent, listener's
receive consent and social pair policy must pass. Both memberships and consent
are rechecked before returning; notification during evaluation denies rather
than reusing earlier evidence. Nothing is cached or issued. Success is still
only `{ok:true,transport:"UNAVAILABLE"}`, **not** a media grant or working-voice
toggle. Tests bind the real local social adapter, real identity and matchmaking
logic with local fixture authentication/admission/consent ports.

The lifecycle interface is not an implemented reliable event source. In
particular social has **no** block-change subscription, durable outbox, fencing
token or guaranteed revocation propagation. Rechecking before delivery still
has a check/use race; sequential checks and this generation counter do not make
different stores atomic or stop external provider packets already in flight.
No authenticated live connection registry, scoped consent registry or complete
lifecycle source is provided here. Media must remain disabled until a reviewed
shared fencing/propagation policy and real provider integration can enforce
block/revocation/disconnect behavior with measured guarantees.

## Trust boundary

`createRaidVoiceAuthorization({ identity, matchmaking, admission, policy, clock })`
requires every port; there are no permissive defaults. `check({credential,
allocationId})` re-verifies the credential using Identity's
`validateProviderIdentity`, then checks active canonical account/session,
expiry, character, `raid:admit`, identity revision, active accepted allocation
roster, current assignment and lease via Matchmaking's
`checkSettlementAssignment`. All failures, including absent allocations and
exceptions, give the same `VOICE_UNAVAILABLE` response, with no roster, account,
reason or context disclosure. Session IDs are lookup references, not credentials.
It returns no reusable token, and every check starts again at Identity.

The synchronous `admission.isConnected(binding)` port must independently verify
the *currently authenticated live raid connection*, including exact session,
account, character, allocation, server and fenced lease; it must never accept
the submitted fields as proof. Matchmaking's accepted roster does not expose
the original queued session or prove a player remains connected.
`policy.mayJoin(binding)` must use current authoritative voice restriction,
privacy and moderation policy and deny unknown/outage cases. Both must return
literal `true`, not a promise or truthy object. `clock.now()` is a trusted epoch
millisecond clock. All ports are trusted, synchronous, fresh and non-reentrant.
These required adapters are **not implemented** here; no production composition
exists. `checkSettlementAssignment` is a backend-only in-process lookup, not an
authenticated API.

The result is only a point-in-time control decision. Checks across systems are
not atomic and do not revoke or fence media. A future deployed channel requires
an independently authenticated transport principal, scoped short-lived provider
credentials and a tested mechanism that stops both directions promptly on
disconnect, expiry, logout, session/identity or lease change, allocation
termination, restriction or policy revocation. A caller must revalidate before
every grant/renewal, on lifecycle events and on reconnect; stale success must
not be cached as ongoing authorization. Fail closed if authorities are unreachable.

## Local controls

`createVoiceControls()` models explicit channel, device, send and receive intent;
self-mute defaults on, push-to-talk starts off, and deafen and per-account mute
are local only. `join(decision, true)` is an explicit user action; the decision
only changes presentation to `AUTHORIZED_TRANSPORT_UNAVAILABLE`. It does not
authenticate the object itself. `reconcile` clears connection consent and
push-to-talk on denial without automatically rejoining on subsequent success.
Leave and disconnect clear device/send/receive consent and push-to-talk;
participant mutes and self-mute/deafen choices remain local to the object.
`snapshot().sending` and `.receiving` are always false. There is no capture,
playback, attenuation, volume, input binding, UI, platform permission prompt,
block enforcement, reporting, or cross-device persistence.

## Control HTTP and Unreal client

`createVoiceHttpServer({authorization, mode, tls})` returns an **unstarted**
server; no listener, provider or authority adapter is configured automatically.
`mode` must be `tls` (certificate/key buffers required, TLS 1.2 minimum) or
explicit `local-development` (requests from non-loopback peers are rejected).
The only route is `POST /v1/voice/raid/check`, with `Authorization: Bearer ...`
and JSON `{"allocationId":"...", "channelConsent":true}`. Unknown fields,
missing explicit channel consent, oversized/malformed requests and missing
credentials are rejected. Identity verification happens on each request; failed
identity, missing authorization or unknown allocation yield the same 404 body.
Success is exactly `{"ok":true,"transport":"UNAVAILABLE"}` and is not a voice
membership, provider capability, or authorization for later requests. Responses
are non-cacheable. No route accepts or transmits audio. The service owner must
supply rate limiting, trusted ports, certificate provisioning, operations and
network perimeter before considering deployment.

`UProximaVoiceSubsystem` in `Source\proxima\Voice` is scoped to the owning local
player, exposes typed state/controls and `OnVoiceChanged` for UI, and sends that
check asynchronously through the social client's existing Windows WinHTTP
transport. This transport rejects redirects, disables automatic authentication
and cookies, and validates TLS; HTTPS is mandatory except explicit literal
loopback development. A trusted login owner must explicitly configure its player
bearer, origin and verified context binding. It must clear or reconfigure the
subsystem on logout, account/session change or revocation; no login handoff
currently exists. Credentials are not persisted or copied into UI results.
Generation fencing and cancellation discard stale responses on session change,
leave, world cleanup or destruction; a 401 clears the configured context.
There is no automatic check/rejoin on travel. Local device/consent setters
represent intent, not platform permission verification. `bSending` and
`bReceiving` remain false even after a successful check.

The subsystem is an integration surface, not a visible UI: the UI owner must
wire it to the correct local player, expose accessible text and controls, and
release push-to-talk on focus loss. The HTTP transport is Windows-only and the
new UE source and automation test have **not** been built or run. The offline
Node test exercises actual loopback HTTP with the real local identity and
matchmaking code, using explicitly test-only provider/admission/policy fixtures.

## Playable-beta blockers

- Select and integrate an approved encrypted voice media provider and platform
  SDK, authenticated control/media endpoints, credential issuance, expiry,
  revocation and reconnection; test actual two-client audio and outage paths.
- Implement trusted live raid connection-to-session binding, lifecycle hooks and
  secure transport; UE raid admission currently expects an already-authenticated
  identity, and the matchmaking mock is not such a connection.
- Implement current social block/privacy, party and moderation authorization.
  Social now exposes the local-development-only `createLocalVoicePrivacyDecision`
  and `createLocalVoicePairCheck` for fresh, server-authenticated pair checks.
  They require trusted assignment, service authorization and privacy policy
  adapters, and are not wired into the voice check or a media provider. Filtered
  social lists, social operation authorization and invitation eligibility are
  not voice permission evidence. Cross-service revocation/fencing is absent.
  A reviewed authoritative session/raid membership and pair-block boundary must
  enforce changes during active media. No adapter should unconditionally approve.
- Wire native UE login/session handoff, device permission, push-to-talk release on focus loss,
  microphone and playback routing, channel join/leave, mute/deafen/per-user
  controls, accessible status, settings and audio events. This repository slice
  does not invoke Unreal or claim these are implemented.
- Approve and implement privacy notices, consent, data processing, retention,
  reporting, moderation, rate limiting, operational monitoring and abuse review.
  No voice recording or transcription is authorized by this implementation.
- Validate on supported platforms, identity/provider revocation races, social
  blocks, disconnect/travel/raid end, expiry, server lease changes and real
  transport failures. No load or 100-player voice-capacity claim is made.

## Local engine/provider inspection

Local engine source contains the generic `VoiceChat` interface and an
`EOSVoiceChat` plugin, but `EOSVoiceChat.uplugin` has `EnabledByDefault:false`,
the project does not enable it, and `proxima.Build.cs` has no voice-provider
module dependency. `FEOSVoiceChatChannelCredentials` requires a
`ClientBaseUrl` and `ParticipantToken` for an authenticated room join.
No approved EOS product/deployment configuration, trusted participant-token
issuer, mapping from application identity to provider identity, authenticated
room lifecycle, or provider-side block/revocation enforcement is integrated.
The plugin's insecure test token path is not a production alternative and is
not used. Merely enabling the plugin or forwarding untrusted room tokens would
not solve these missing authorities. No provider was selected, configured,
contacted, provisioned, installed or enabled; no Unreal build/editor was run.

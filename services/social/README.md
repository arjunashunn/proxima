# Social foundation (local development)

This is a dependency-free Node.js module for a durable friend graph and
private guilds. It implements authenticated friend requests,
accept/decline/withdraw, remove, directional block/unblock, and privacy-filtered
friend/request lists. Guild operations are described below. Parties, presence,
public discovery, voice, chat, and moderation decisions are not implemented.

The SQLite adapter is **local-development only**. It uses Node's built-in
`node:sqlite`, one explicit local database file, WAL, `synchronous=FULL`,
`BEGIN IMMEDIATE` transactions, schema/application markers, a bounded busy
timeout, and persisted idempotency results. Schema version 1 databases migrate
transactionally to version 2 without discarding friend state or receipts.
It does not provide production
distributed identity, multi-region storage, encryption, backups, retention,
availability objectives, or hardware-failure guarantees. Never store real
credentials or sensitive account data in a development database.

## Integration boundary

```js
import { LocalSocialStore, createSocialService } from '@proxima/social';

const store = new LocalSocialStore({
  filename: 'C:\\proxima-local\\social.sqlite',
  busyTimeoutMs: 1000
});
const social = createSocialService({
  store,
  identity: {
    // Validate the current session and return its canonical, stable account ID.
    authenticate: async (trustedRequestContext) => ({
      ok: true,
      principal: { accountId: await resolveCanonicalAccount(trustedRequestContext) }
    }),
    // Validate account-ID namespace/canonical form; do not treat a client ID as
    // proof that the account exists or that the caller may act for it.
    validateAccountId: async (accountId) => canonicalAccountIdIsValid(accountId)
  },
  authorization: {
    // Must return literal true only for the current authorized action.
    authorize: async ({ action, actorAccountId, principal, targetAccountId, resource }) =>
      await currentPolicyAllows({ action, actorAccountId, principal, targetAccountId, resource })
  },
  clock: { now: () => trustedEpochMilliseconds() }
});

const result = await social.createFriendRequest(authenticatedContext, {
  recipientAccountId: canonicalTargetAccountId,
  idempotencyKey: clientOperationId
});
```

`authenticatedContext` is an opaque server-side transport/session context;
never accept an account ID in place of it. Authentication must resolve current
session/account state and revocation. The authorization port must fail closed
and apply policy for each action. Both ports are mandatory; a test fixture is
not an authentication implementation. Targets are canonical account IDs, not
display names. The social module never creates or links accounts.

`createSocialIdentityAdapter({ sessionIdentity, ids })` is an optional bridge
to the synchronous `createSessionIdentity.validateProviderIdentity` API. It
requires trusted, configured identity-provider verification, current-session
resolution and canonical-ID validation ports. It is not an identity
deployment and does not directly support the asynchronous OIDC facade.

Mutations require a caller-generated idempotency key (1–128 ASCII letters,
digits, `.`, `_`, `:`, or `-`). A key is scoped to the canonical acting account.
Reusing it with a different action/payload returns `CONFLICT`; successful
retries return the committed result. All status changes and their idempotency
result commit in one SQLite transaction. Friend requests have one pending
record per unordered pair. A block removes any active friendship and closes
pending requests; unblocking does not restore a friendship. Friend lists hide
both sides of blocked pairs. The friend request method returns `BLOCKED`;
the HTTP transport maps it to `NOT_FOUND_OR_HIDDEN`. No presence, profile,
account-existence, or block reason is returned by the public transport.

## Server-only voice privacy conjunct

`createLocalVoicePrivacyDecision({filename, serviceAuthorization,
privacyPolicy, busyTimeoutMs?})` opens a dedicated connection to an existing
version-2 local social SQLite file. It returns:

```js
port.mayCommunicate({
  serviceContext, // opaque trusted backend authentication context
  binding: { allocationId, serverId, leaseVersion, accountIdA, accountIdB }
}) // synchronous boolean
port.close()
```

The binding contains exactly those five fields; `leaseVersion` is a positive
integer and the canonical account IDs must differ. The trusted, synchronous
`serviceAuthorization.authorize({serviceContext, binding})` must authenticate
the calling backend and independently verify that it is permitted to query
that allocation, server, lease and account pair. The trusted, synchronous
`privacyPolicy.mayCommunicate({binding})` must verify both accounts and their
current voice privacy/consent policy. Both must return literal booleans. There
is no default authorizer or privacy provider, and neither a caller-supplied
binding nor an account ID proves identity, raid membership, or permission.

Every call evaluates those ports and then reads both directions of the block
pair in a new SQLite read transaction; it returns `true` only when all three
checks allow it. It returns only a boolean, never a relationship, block
direction, or denial reason. Exceptions (including unavailable storage or
policy) propagate for private reporting and **must be treated as denial** by
the backend. Do not expose this port or its decisions as a public block
lookup. It is not wired to HTTP or to the voice service automatically.

For a future voice receive path, `createLocalVoicePairCheck({decision,
serviceContext, assignment, onError})` wraps that port. Its synchronous
`check({allocationId, accountId, peerAccountId})` returns only
`{allowed: boolean}`; `accountId` is the listener and `peerAccountId` the
speaker. `assignment.resolve({serviceContext, allocationId})` must return a
fresh authoritative `{allocationId, serverId, leaseVersion, state: 'ACTIVE'}`
or deny. The resolver, service credential/context, both account identities and
allocation must come from trusted server-side authority, never client
assertions. The resolver must authenticate and authorize the context; the
underlying decision also checks service authorization and privacy. Missing,
malformed, asynchronous or throwing dependencies deny; `onError` must privately
report failures without secrets. The caller must accept only literal
`allowed === true` and independently validate both participants' current
sessions, raid admission, permissions and consent. The adapter does not wire
or authorize a media channel.

This decision is only **one mandatory conjunct**, not voice authorization.
Voice must separately validate current authenticated sessions, account-to-raid
participant bindings, admission, lease, voice permissions and consent. The
privacy provider and service authenticator remain unimplemented integrations;
there is no approved production privacy settings source. A fresh SQLite read
is a point-in-time result, not a lock or fence on later media: a block, policy
change, session revocation or raid change can race or follow it. Voice must
fail closed while these dependencies are unavailable and needs independently
designed revalidation and immediate stop/deny propagation; this port alone
cannot guarantee atomic revocation, sustained voice access control, or media
delivery.

## Guild API and policy

All methods take `(authenticatedContext, input)` except the three list methods.
Inputs reject unknown fields; all mutations require `idempotencyKey`.

| Method | Input (in addition to `idempotencyKey`) |
| --- | --- |
| `createGuild` | `name` (trimmed nonempty string, up to 80 characters) |
| `inviteGuildMember` | `guildId`, `accountId` |
| `respondToGuildInvitation` | `invitationId`, `response`: `ACCEPT` or `DECLINE` |
| `cancelGuildInvitation` | `invitationId` |
| `leaveGuild` | `guildId` |
| `removeGuildMember` | `guildId`, `accountId` |
| `proposeGuildTransfer` | `guildId`, `accountId` |
| `respondToGuildTransfer` | `transferId`, `response`: `ACCEPT` or `DECLINE` |
| `cancelGuildTransfer` | `transferId` |
| `disbandGuild` | `guildId` |
| `listGuilds`, `listGuildInvitations`, `listGuildTransfers` | context only |
| `listGuildMembers` | `guildId` (no idempotency key) |

Guilds are private: there is no public directory or lookup. Only current
members can read a roster, and blocked peers are filtered; members blocked
with the owner cannot view the guild or its roster. Users can always leave
their own membership even while blocked. Only the current owner can invite,
remove, offer transfer, or disband. Invites require recipient acceptance; a
transfer requires an existing member's explicit acceptance. The owner cannot
leave; transfer or disband first. A transfer atomically promotes the accepting
member, demotes the former owner, and cancels outstanding invitations. Leaving
or removal cancels offers to that member. Blocking cancels pending invitations
and transfer offers between the pair, and unblock does not revive them.
Existing shared membership is **not** forcibly dissolved by a block; visibility
is filtered locally, and other subsystems must independently enforce blocks.
No applications, role customization, owner recovery, expiration, or guild name
uniqueness/moderation are implemented. An account can belong to multiple guilds.

Successful idempotent retries return the original *receipt*, not current
membership or permission: always re-read/re-authorize before using a result for
a new operation. Session/policy checks occur on every call, including retries.
Authentication and external authorization execute before the SQLite transaction;
cross-service revocation and policy changes are not atomically fenced with local
commits. A production integration must address that race, target-account
existence and eligibility, and fresh revocation checks. For response operations,
the policy receives the invitation/transfer ID as `resource` rather than an
independently resolved target; it must not infer authorization merely from
possession of an ID. The service enforces actual recipient and owner checks
inside the transaction.

### Revocation and authorization TOCTOU

The service awaits identity and policy checks **before** starting its SQLite
read or mutation. A session can be revoked or policy changed after those
checks, including while a mutation waits for the SQLite write lock; the
operation can still commit or return data. Retrying an idempotency key performs
the same pre-transaction checks, but does not close this race. The policy port
receives `actorAccountId` and a credential-free `principal`. When backed by
`createSocialIdentityAdapter`, the principal includes `sessionId`,
`identityRevision`, `sessionExpiresAt`, `permissions`, and `roles`; other
trusted identity adapters may supply only `accountId`. A session-aware policy
must reject a missing or invalid session principal. This information permits
pre-transaction session-specific policy, but cannot prove atomic revocation
relative to a social transaction.

The ports deny explicit authentication failures and non-`true` policy
decisions, and unexpected exceptions propagate, but that is **not** a
fail-closed guarantee against concurrent revocation. Local block, membership,
and ownership checks occur inside SQLite; external identity and policy do not.
The local launcher tests demonstrate that revocation rejects a subsequent
request but can lose to an already-authorized in-flight mutation.

Production use requires a redesigned, trusted session-specific authorization
boundary that atomically orders authoritative session/policy revocations with
the relevant social read or commit (for example, a shared transactional
authority or a properly synchronized and fenced protocol). Merely rechecking
before the transaction or trusting an asynchronously propagated revision is
insufficient. Until that boundary and its concurrency tests exist, this
implementation is not deployment-ready and must not be relied on for
revocation-sensitive authorization.

## Local launcher and account eligibility

`startLocalSocial` starts an HTTP server bound **only** to `127.0.0.1`. It
requires an explicit `port` (zero allows the OS to choose one), absolute
`identityDatabase` and `socialDatabase` paths, `clock`, `onError`, and:

- `acknowledge: 'local-only-non-atomic-revocation'`;
- trusted `createSessionIdentity`, `ids.validate`, and exactly one of
  `provider.verify` or synchronous `providerFactory({sessions})` returning a
  provider. The identity factory receives `{provider, sessions, clock, ids}`;
  it must be Identity's synchronous `createSessionIdentity` implementation,
  and the provider must verify credentials, not echo client identity claims;
- a trusted `authorization.authorize` policy. It receives the validated
  session principal and must explicitly authorize the action; and
- exactly one trusted `accountEligibility` port or synchronous
  `accountEligibilityFactory({sessions})` returning that port.
  `canReceive({action, actorAccountId, targetAccountId})` must consult
  authoritative account eligibility and privacy/opt-in policy, returning a
  literal boolean for friend requests and guild invitations. A `false` result
  becomes `NOT_FOUND_OR_HIDDEN`; exceptions and non-booleans fail as internal
  errors.

The provider factory can bind verification to the launcher-owned Identity
session-store connection; it is trusted application code, not a way to load
provider or identity assertions from requests. No provider or account is
selected by default. With Identity's local-bearer implementation, the trusted
host can explicitly use:

```js
providerFactory: ({ sessions }) => ({
  verify: (bearer) => sessions.verifyLocalBearer(bearer)
})
```

Identity must first provision accounts and issue bearers via its own trusted
local workflow; social does not expose provisioning, login or session
issuance. This is local development authentication, not production identity.
For local accounts, an eligibility factory can compose
`sessions.isLocalAccountActive(targetAccountId)` with an independently
configured privacy/opt-in decision. Active-account status is necessary, not
sufficient; never return `true` based on account existence alone.

The identity database must already be an initialized Identity local SQLite
store; the launcher never creates accounts, provisions sessions, or mints
credentials. The social SQLite file can be created by the launcher.
`await startLocalSocial(config)` returns `{address: {address, port}, close}`;
call and await `close()` for shutdown. No listener is started merely by
importing the package. Credentials and provider configuration must come from a
trusted host, not request bodies, account IDs, or test fixtures. The existing
Identity package may require its own separately installed dependencies; this
social package adds no third-party dependency.

There is **no trusted account-eligibility and opt-in policy wired to social**.
The launcher refuses to start without an injected eligibility port; do not
substitute a fixture list or an allow-all callback for real accounts.
`validateAccountId` checks canonical syntax, not account existence. The
lower-level `createSocialService` API does **not** check account eligibility
itself and must not be exposed for real requests without this gate. Eligibility
and other external checks are pre-transaction and can race account or policy
changes; account eligibility is not revalidated atomically on invitation
acceptance. Production requires a current authoritative directory/privacy
policy and an atomic authorization boundary, not just this adapter.

For the Unreal client, an owning trusted host must supply the returned local
service origin, a credential issued by the configured verified identity flow,
and an independently established nonsecret account/session/origin binding.
This service supplies no credential issuance, persistent binding generation,
or secure host-to-client handoff; UI/provider wiring remains outstanding.

## HTTP transport

`createSocialHttpServer({ social, mode, tls, onError })`, exported from
`src/index.js`, creates a Node server but does not listen automatically.
`mode` must be explicitly `local-development` or `tls`. Local-development
accepts loopback peers only and **must bind only to a loopback address**; use
test data, not real credentials. TLS mode requires `tls.key` and `tls.cert`
Buffers and a securely configured deployment; deployment owns certificate
provisioning, rotation, trust, and safe network configuration. `onError` is
mandatory; it must report errors privately, never expose credentials or other
sensitive data, and must not throw. Unexpected exceptions receive a generic
`INTERNAL_ERROR`.

The transport forwards the raw token string from `Authorization: Bearer <token>`
to `identity.authenticate`. A real identity adapter must validate that
credential, current session, revocation and canonical account ID; never treat
the token as an account ID or trust test fixtures as authentication. Never log
bearer credentials. Friend and guild routes and the local launcher are available,
but game startup/lifecycle wiring, client/Unreal integration, deployment authentication,
rate limits and operational controls are not supplied. The transport maps
`BLOCKED` to 404 `NOT_FOUND_OR_HIDDEN`; this alone does not provide complete
discovery or account-existence privacy.
Neither transport configuration nor its tests establish runtime game integration.

### Routes

All routes require bearer authentication. POST routes require a JSON body and
`Content-Type: application/json`. Mutation bodies also require an
`idempotencyKey`; list bodies do not. Guild body fields are listed in the
guild API table above.

| Method and path | Body fields or operation |
| --- | --- |
| `POST /v1/friends/requests` | `recipientAccountId`, `idempotencyKey` |
| `POST /v1/friends/requests/respond` | `requestId`, `response` (`ACCEPT` or `DECLINE`), `idempotencyKey` |
| `POST /v1/friends/requests/withdraw` | `requestId`, `idempotencyKey` |
| `POST /v1/friends/remove` | `friendAccountId`, `idempotencyKey` |
| `POST /v1/friends/block` | `accountId`, `idempotencyKey` |
| `POST /v1/friends/unblock` | `accountId`, `idempotencyKey` |
| `POST /v1/friends/requests/list` | `direction` (`INCOMING` or `OUTGOING`) |
| `GET /v1/friends` | List friends |
| `POST /v1/guilds` | `createGuild` |
| `POST /v1/guilds/invitations` | `inviteGuildMember` |
| `POST /v1/guilds/invitations/respond` | `respondToGuildInvitation` |
| `POST /v1/guilds/invitations/cancel` | `cancelGuildInvitation` |
| `POST /v1/guilds/leave` | `leaveGuild` |
| `POST /v1/guilds/members/remove` | `removeGuildMember` |
| `POST /v1/guilds/members/list` | `listGuildMembers` |
| `POST /v1/guilds/transfers` | `proposeGuildTransfer` |
| `POST /v1/guilds/transfers/respond` | `respondToGuildTransfer` |
| `POST /v1/guilds/transfers/cancel` | `cancelGuildTransfer` |
| `POST /v1/guilds/disband` | `disbandGuild` |
| `GET /v1/guilds` | List own guilds |
| `GET /v1/guilds/invitations` | List own pending invitations |
| `GET /v1/guilds/transfers` | List own pending transfer offers |

## Results and limitations

Expected outcomes return `{ok:true, ...}` or `{ok:false, error:{code}}`. Unexpected
identity, policy, clock, and storage exceptions **reject** with the original
error, not an unrelated denial. A transport must catch and privately report
the exception without credentials/PII, then return the exported
`unexpectedErrorResponse()` (`INTERNAL_ERROR`) without serializing the error.
Do not pass unexpected details to clients. Read operations are authenticated
and authorized. Friend relationship state does not grant party, raid,
inventory, guild, or voice permission.

This is a durable single-file local service, not a production-ready social
backend. SQLite serializes writers sharing a supported local filesystem file;
this is not a distributed lock or cross-region consistency contract. There is
no integrated account directory, presence provider, event outbox,
moderation integration, administrative/audit workflow, rate limiting, privacy
settings, account erasure, production migration policy, retention policy, or operational
telemetry. Those require separately owned and reviewed integrations.

The module does not supply client UI or Unreal integration. The game client
must use a trusted backend transport and present results; it must not make
identity, relationship, guild, or voice authorization decisions locally.
Neither this service nor its local identity test fixtures provide production
distributed identity, multiplayer presence, or voice.

Run focused tests with `npm test` from this directory on Node.js 26 or newer.
Tests create and clean local fixture databases under `services/social/test`;
they are not production durability or load-test evidence.
On 2026-12-14, the full `npm test` run passed **33/33** Node test-runner
entries (including two helper files), covering friend and guild lifecycles,
restart/migration, concurrent connections, voice pair decisions, local Identity
bearers and account eligibility, HTTP, and demonstrated revocation races.

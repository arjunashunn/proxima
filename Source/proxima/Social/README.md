# Player social integration

`UProximaSocialSubsystem` is owned by a **specific local player**, not the
server `UProximaGameApiSubsystem`. It implements the real bearer-authenticated
friend/guild HTTP routes in `services/social/src/http-api.js`. The UI owner
integrates the callable API into the frontend; do not create an alternate
credential-bearing console command.

## Trusted identity handoff (not supplied)

The native login/session host must call `ConfigureAuthenticatedSession` on the
owning local player's subsystem with an explicitly configured origin, that
player's verified bearer credential, and a non-secret GUID binding the verified
account **and session/revision**. The binding is a recovery namespace, not
authentication, and is never sent as acting identity. Keep it stable over a
restart of the same session; change it on account/session/revision changes.
The host must never reuse it across accounts, environments, or sessions.
Call `ClearAuthenticatedSession` immediately on logout/revocation. Credential
rotation must explicitly reconfigure the context; stale callbacks are discarded.

There is deliberately no environment-variable, command-line, hard-coded token,
server credential fallback, account-as-token adapter, login mock, provider, or
token issuance in this client. Until the trusted host is connected, social
remains unavailable. A verified account ID typed into a target field is only a
target, never authentication.

HTTPS (TLS 1.2 or newer) is required by default, with OS certificate validation. Plain HTTP is
accepted only with the explicit development flag and the exact literal
`127.0.0.1` or `[::1]` origin, with optional valid port. `localhost`, remote
addresses, URL credentials, paths, query strings and fragments are rejected.
Supply an origin without a trailing slash.

The Windows transport uses WinHTTP on a worker with redirects disabled
**before** attaching authorization. Automatic integrated authentication and
cookies are disabled; no server/service credential is used. It never follows
a redirect, including same-origin redirects. Other platforms fail closed:
they need an equivalent reviewed transport rather than silently falling back
to engine-global redirect/security settings.

## UI/API contract and lifetime

Use the owning `ULocalPlayer::GetSubsystem<UProximaSocialSubsystem>()`; never
select the first player or share another player's subsystem. All public calls,
state notifications and completions run on the game thread. `Read`/`Mutate`/
`RetryPendingMutation` return false with a sanitized `FName` on synchronous
dispatch rejection (no completion in that case). Only one active request is
allowed. `OnStateChanged` is a no-argument multicast notification.

`GetSessionGeneration()` changes for every clear/configure attempt, including
failed replacement, and after an authentication rejection. Busy/cancel changes
do not change it. UI must clear cached lists and selections on a session
generation change, weak-capture its owner, and fence callbacks with its own view
generation. `CancelRequest` invalidates callbacks and preserves unresolved
mutations. World cleanup and subsystem teardown cancel outstanding callbacks.
No cancellation or timeout means a remote mutation was rolled back.

Native operations have 5-second stage timeouts and a checked 30-second deadline;
cancellation is cooperative and cannot interrupt an already-blocked native
call until its stage timeout. An in-flight worker retains its credential only
until that native operation ends. Resetting an `FString` is not guaranteed
cryptographic memory erasure. Do not enable credential/header tracing in OS,
proxy or engine diagnostics.

Reads cover friends, incoming/outgoing requests, own guilds, invitations,
transfer offers and guild rosters. Mutation enum names in the header identify
all supported actions. Primary is the request/account/guild/invitation/transfer
ID, or the new guild name. Secondary is required only for invitation, member
removal and ownership proposal (the target account). The client constructs
allowlisted bodies and cannot inject a client-supplied actor identity.

Results expose only an allowlist of error codes, never arbitrary server error
text/bodies. `BLOCKED` is always mapped to `NOT_FOUND_OR_HIDDEN`. UI must not
infer account existence, presence, permission or block state from any result.
Successful mutation results are historical receipts: refresh the relevant
authenticated lists before presenting current state or enabling new actions.

## Retry and privacy

Before dispatching a mutation, the client writes a non-secret journal under
`Saved\Social\<verified-binding>.json`, using a sibling `.pending` staging file
and replacement. It stores only version, binding, origin, operation enum,
primary/secondary payload and random idempotency key. **No bearer credential
is ever serialized or logged.** Journals contain private social IDs and guild
names nonetheless: use synthetic local data, OS-user-only Saved directory
permissions, exclude from source control/cloud sync/support bundles, and
apply an approved retention/erasure policy. This is not encrypted storage.

Only one unresolved mutation per context is allowed. Reads remain available.
`RetryPendingMutation` sends the exact original payload/key after an explicit
user action, including after process restart and reauthentication to the same
verified context. No automatic replay occurs on login. A success removes the
journal. An allowlisted, definitive HTTP 4xx denial on the original
uninterrupted attempt also removes it (the service did not commit that action).
Ambiguous, failed/cancelled and recovered/retried requests keep it, including
denials on retry: those cannot disprove a previous ambiguous commit. Never
delete an unresolved journal merely to make a new operation possible.

An exclusive OS file handle prevents multiple local players/processes from
writing the same binding simultaneously. Corrupt/mismatched journals,
interrupted staging writes, lease failure and persistence/cleanup failures
block new mutations rather than minting another key. Operator recovery needs
trusted receipt reconciliation; no unsafe client "discard pending" exists.
Replacement is process-crash recovery, not a power-loss/fsync guarantee.
No production encrypted journal, transactional identity binding, rate control,
or operator reconciliation workflow is supplied.

## Validation and precise blockers

Offline checks:

```powershell
node --test tools\social-client\social-client-source.test.mjs
```

These check route parity, enum coverage and source-level credential,
persistence, privacy and callback fences; they do **not** execute C++.
On 2026-12-14, the six source checks plus nine existing real Node HTTP,
identity-adapter and local-launcher tests passed (15/15, exit code 0).
`Proxima.Social.OriginPolicy`, `.MutationContract` and `.ResponsePrivacy` are
Unreal automation tests authored for later authorized engine validation.

No Unreal build/editor was run. C++ compilation/linking, WinHTTP execution,
real player credential handoff, split-screen behavior, travel/cancellation,
filesystem fault injection and UI runtime navigation remain unverified.
The social service launcher has no approved live identity provider, credential
issuance or durable binding handoff. Its SQLite identity/policy TOCTOU boundary
is explicitly local-only/non-atomic; this client does not fix that backend race.
Non-Windows transport, production identity, private encrypted storage/retention,
and production deployment are blocked, not implemented providers.

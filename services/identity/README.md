# Identity foundation

Node.js ESM module, **not a live identity service or production-ready deployment**.
Implements a narrow adapter boundary from `docs/backend/IDENTITY_ACCOUNTS_FOUNDATION.md`
and `MATCHMAKING_FOUNDATION.md`. No provider selection, credentials, account-linking policy,
production storage, network endpoints, UE code, or deployment are included.

Run `npm ci --ignore-scripts` and then `node --test` from `services\identity`
(**Node.js 26** for the full suite including built-in `node:sqlite`). The core
module remains usable without loading the optional SQLite adapter.

## API and trust

**Integrated in-memory path:** `createSessionIdentity({provider, sessions, clock, ids})`
returns **only** `validateProviderIdentity` and `validateParticipant`. It needs
`sessions.resolve` and `ids.validate`, not a signer, grant registry, allocation adapter,
grant ID generator or admission config. `tests\service-journey` uses this validation-only
instance with matchmaking's existing grant APIs as the **single admission authority**.
Both constructors share exactly the same canonical session checks; no identity decision
is duplicated in a journey adapter.

**External OIDC ID-token path:** `createOidcProviderVerifier({config, clock, nonceStore})`
uses the maintained `jose` library to verify signed ID tokens; `createOidcSessionIdentity`
combines it with canonical session validation and an explicitly configured authenticated-session
creation port. Configuration has no provider, issuer, audience, algorithm, clock, key, or nonce
defaults. `config` requires exact `issuer`, exact `audience`, a nonempty asymmetric `algorithms`
allowlist (`RS256`, `PS256`, and/or `ES256`), public signing `jwks`, positive
`maxTokenAgeSeconds`, explicit `clockToleranceSeconds` (including `0`), and explicit
`tenantClaim` (a claim name or `null`). JWKS keys must have unique `kid`, `use:"sig"`, a
matching explicit `alg`, and supported public key material; private keys and algorithm/key-type
mismatches are rejected. Only the configured local JWKS is used: verifier construction and
verification perform **no discovery or network fetch**. Deployments must obtain and rotate
approved provider metadata/keys through a separately reviewed configuration process.

ID tokens require `iss`, `sub`, `aud`, `exp`, `iat`, and `nonce`; jose enforces the signature,
configured issuer/audience/algorithms, expiration, `nbf` when present, and maximum token age.
Multi-audience tokens require `azp` to equal the configured audience. The expected nonce must
come from the server-side authentication transaction, not an untrusted client field.
`nonceStore.consume({issuer, nonce})` must atomically return literal `true` only once; this
prevents callback/ID-token replay. The verifier emits only validated issuer, stable subject,
tenant metadata, and provider expiry. The configured `sessions.createAuthenticatedSession`
port must resolve an **already-linked** `(issuer, subject, tenant)` to a canonical account,
refuse unlinked subjects without automatic linking/account creation, mint a fresh non-guessable
application session, and cap its expiry at `providerExpiresAt`. Identity resolves and validates
that session before returning a canonical principal. Authentication transaction state/nonce
creation, account linking, production durable session storage, and application-session refresh/logout
remain the responsibility of trusted production adapters.

Example shape (all values are deployment-owned; this is not a provider configuration):

```js
const verifier = createOidcProviderVerifier({
  config: {
    issuer: approvedIssuer,
    audience: approvedClientId,
    algorithms: ['RS256'],
    jwks: approvedPublicJwks,
    maxTokenAgeSeconds: approvedMaxAgeSeconds,
    clockToleranceSeconds: 0,
    tenantClaim: null
  },
  clock: trustedClock,
  nonceStore: durableAtomicNonceStore
});
const identity = createOidcSessionIdentity({
  verifier, sessions: productionSessions, clock: trustedClock, ids: canonicalIds
});
const result = await identity.authenticateProviderToken({ token: idToken, expectedNonce });
```

`expectedNonce` above is resolved by a trusted server-side callback transaction; never copy it
from an untrusted request body. The nonce store must atomically expire, bind, and consume
high-entropy one-use nonces against the corresponding server-side authorization transaction.
The sample intentionally has no real issuer, keys, credentials, or provider selection. Tests
generate ephemeral signing keys and keep all JWKS/nonce state local.

**Standalone compatibility prototype:**
`createIdentity({provider, sessions, allocations, signer, clock, ids, config})` returns:

- `validateProviderIdentity(credential)` → `{ok:true, principal}` or `{ok:false, reason}`.
  Calls the **trusted provider verification adapter**, never accepts caller assertions of verification.
  The verified issuer/subject/tenant/session must match the existing authoritative session.
  Provider data and credentials are not returned or logged.
- `validateParticipant({accountId, characterId, sessionId, partyId?})` →
  `{ok:true, identityRevision}` or denial. Compatible with matchmaking's synchronous
  `identity.validateParticipant` port. Session IDs are lookup references, **not authentication
  credentials**. This is a trusted backend-only function; callers must already authenticate the
  requester and authorize party/queue operations. It does not verify a client connection.
- `issueAdmissionClaim({schemaVersion:1, ...binding, ttlMs})` →
  `{ok:true, token, expiresAt}` or denial. Issuance requires a current session,
  selected character, party and authoritative pending admission snapshot.
- `verifyAdmissionClaim({schemaVersion:1, ...binding, token})` →
  `{ok:true, claims}` or denial. The expected binding must come from an **authenticated
  assigned server, current allocation and independently authenticated transport principal**,
  never by copying unverified token/client fields. Successful verification atomically consumes
  the grant; retries return `GRANT_REPLAYED`. This is not admission confirmation, spawning,
  reconnect, a lease transition, or a raid outcome.

`binding` requires `accountId`, `characterId`, `sessionId`, `partyId` (explicit `null` for solo),
`allocationId`, `raidInstanceId`, `participantId`, `serverId`, `serverAudience`, `leaseVersion`,
`raidConfigVersion`, `matchmakingPolicyVersion`. This slice deliberately requires a reserved
raid/participant identity before granting entry; it does not generate those IDs.

All ports are synchronous, trusted, non-reentrant. Exceptions become `IDENTITY_UNAVAILABLE`;
missing/unknown evidence, unsupported schema (only v1), versions, revoked/expired sessions,
inactive accounts, stale revisions, mismatches and replay deny access. Unknown asynchronous
results never authorize. An adapter must not throw a rejected Promise: async network adapters
need a separately designed async service facade, not this interface.

## Required ports

| Port | Contract |
| --- | --- |
| `provider.verify(credential)` | Fully verify approved provider signature, issuer, tenant, audience, freshness and authentication context; return `{ok:true, schemaVersion:1, issuer, subject, tenant:null|string, sessionId, expiresAt}`. Resolve an existing, explicitly linked session; never link/create accounts from client-supplied subjects. |
| `sessions.resolve(sessionId)` | Return fresh authoritative session below, or `null`. Own provider/application-session revocation and identity revision propagation. No stale-success cache default. |
| `sessions.registerGrant(claims)` | Record exact signed claims with globally unique grant ID, unused and unrevoked. Return literal `true` only after successful registration; reject duplicate IDs. |
| `sessions.consumeGrant({claims, now})` | Atomically compare registered claims, reject unknown/revoked/used/expired grant and stale/revoked/expired/inactive session, identity revision or ownership/permission mismatch, then mark used. Return `{ok:true}` **only for the single winner**, otherwise `{ok:false, reason}`. Must couple current session/revocation check and consumption, including concurrent processes. |
| `allocations.resolveAdmission(binding)` | Return current authorized snapshot below, or `null`. Must resolve canonical roster, session/party authorization, reserved raid/participant, Operations service identity, audience/current lease and admission state. Do not echo caller fields as authorization. |
| `signer.sign(string)`, `signer.verify(string, signature)` | Cryptographic signature as nonempty base64url string (max 512 characters); verification returns literal boolean. Algorithm, key custody, key distribution and rotation are caller-owned. No built-in key or signing adapter. |
| `clock.now()` | Trusted verification time in integer epoch milliseconds; finite nonnegative safe integer. |
| `ids.next('grant')`, `ids.validate(kind, value)` | Authoritative opaque unique grant ID and strict namespace validation returning literal boolean. Kinds: account, character, session, party, allocation, raid, participant, server, grant. No format selected by this module. |

Session snapshot:

```text
schemaVersion: 1
sessionId, accountId, characterId, partyId: null|string
sessionState: ACTIVE | REVOKED | EXPIRED  (all other states denied)
accountState: ACTIVE | SUSPENDED         (all other states denied)
expiresAt: integer epoch milliseconds
identityRevision: nonnegative integer | nonempty version string
permissions: string[] including "raid:admit"
roles: string[]
providerIdentity: {issuer, subject, tenant: null|string}  (provider validation only)
```

Admission snapshot: `{schemaVersion:1, ...binding, identityRevision, state, expiresAt}`.
Only `ADMISSION_PENDING` with finite future expiry is admitted. Released, expired,
active, failed and unknown states deny. The port must authenticate/correlate the participant
with the allocation; Identity does not own allocation or server liveness state.

Config: `{maxGrantTtlMs, supportedRaidConfigVersions, supportedPolicyVersions}`.
TTL must be explicit positive integer milliseconds; grant expiry is the minimum of requested
TTL, current session and allocation expiry. Numeric test values are not approved product limits.
Bindings and identifiers are bounded to 512 characters; tokens to 16 KiB. Version lists are
caller-supplied. No permissive default TTL, issuer, audience, ID or version list.

## Claim format and replay

Local, versioned format (not JWT or a provider token):
`base64url(UTF-8 JSON claims).base64url(signature)`.
The signer signs `proxima:raid-admission:v1:` plus the encoded body, preventing accidental
reuse as matchmaking's existing signing domain. Claims contain exactly `schemaVersion`,
`grantId`, binding fields, `identityRevision`, `permissions:["raid:admit"]`, `issuedAt`,
`expiresAt`. Unknown claim fields, unsupported purpose/version, future issuance or
unbounded expiry fail closed. The signature authenticates bytes; the registered exact
claims and atomic consumption prevent arbitrary self-contained tokens from admitting.

Grant revocation belongs to the session/revocation port; allocation termination is checked
again on redemption. A deployment must coordinate allocation release/lease change and
grant consumption/admission confirmation. Separate synchronous reads here do **not** provide
distributed atomicity across Identity, Matchmaking and a raid server, clock synchronization,
cross-service durable replay protection or a bounded revocation propagation guarantee.

`src\testing\inMemorySessions.js` is an explicitly **test-only**, process-local adapter,
not exported from the package entry point. It stores cloned seeded sessions and grants,
supports fixture revocation, and checks session state again on consumption. Losing the
process loses all state. Tests use generated ephemeral Ed25519 keys and fictitious verified
evidence; they do not authenticate against any real provider.

## Opt-in LOCAL-DEVELOPMENT SQLite adapter

`LocalDevelopmentSqliteSessions` is exported only from the optional
`@proxima/identity-foundation/local-development/sqlite` subpath
(`src\local-development\sqliteSessions.js`). It uses built-in `node:sqlite`, no npm
dependencies. **Local development only, not a production database selection or live provider.**
The test-only in-memory adapter is preserved unchanged.

```js
import { LocalDevelopmentSqliteSessions } from '@proxima/identity-foundation/local-development/sqlite';

const sessions = new LocalDevelopmentSqliteSessions({
  filename: '.\\identity.local.sqlite', // explicit local file, existing parent directory
  clock: { now: () => Date.now() },     // trusted verification clock, never client time
  busyTimeoutMs: 1000
});
// Supply this sessions port to a local Identity instance; close it when finished.
sessions.close();
```

Do not put real personal data or credentials in development fixtures or commit database/WAL
files. Filenames and clocks are mandatory; `:memory:` and SQLite URI filenames are rejected.
The bounded busy timeout defaults to 1000 ms (0 disables waiting; maximum 60000).
No directory is created implicitly and there is no permissive storage or authentication fallback.

### Local port guarantees

- `resolve`, `registerGrant` and `consumeGrant` implement the existing sessions port.
  Committed canonical session records, exact unsigned claim metadata, revocation and consumption
  flags survive closing and reopening the same file.
- Every mutation uses `BEGIN IMMEDIATE` / `COMMIT`, with rollback on failure.
  SQLite serializes writers across connections/processes sharing **the same supported local
  file**. Grant comparison, fresh session/revocation/ownership/permission/revision checks and
  unused-to-used transition happen inside one transaction. Competing consumers have at most
  one successful winner; duplicate grant registration returns `false`, never resets replay.
- The injected clock is sampled **after acquiring the write transaction**. Registration
  rejects already-expired/future-issued evidence. Consumption rejects an invalid/backwards
  clock, expired grant or session, even if the caller's earlier `now` predates lock waiting.
- `WAL` journal mode and `synchronous=FULL` request SQLite's committed-write persistence.
  Version 1 identity databases are migrated transactionally to version 2; unknown database
  version/application marker, malformed records, storage errors and exhausted
  lock timeout fail closed (`LOCAL_STORE_UNAVAILABLE` exception, mapped by Identity to denial).
  No automatic reset, migration, success retry or adoption of an unrelated database.
- Inputs use explicit whitelists: missing/unsupported fields and unknown credential/token
  fields are rejected. Records store no raw passwords, bearer tokens, provider credentials,
  signatures, signing keys or service credentials. Local password verifiers and bearer hashes
  are stored as described below. Provider identity, if supplied, is limited to
  issuer/subject/tenant adapter metadata. Identifiers and metadata are still privacy-sensitive;
  this local file is plaintext, not encrypted or access-controlled by the adapter.

### Trusted local maintenance (not login or session issuance)

- `setSession(record, {expectedVersion:0})` inserts a validated canonical fixture/reference
  only if absent, returning `{ok:true, version:1}` or `{ok:false, reason:"SESSION_CONFLICT"}`.
- `sessionSnapshot(sessionId)` returns a single-read `{record, version}` or `null`.
  Build updates from this snapshot and pass its version to `setSession`. Updates require an
  exact current version **and an `identityRevision` never previously used for that session**;
  persisted revision history prevents reviving old claims by cycling a revision value.
  Stale writes conflict instead of overwriting. `resolve` returns just the canonical record; `sessionVersion` is a convenience
  lookup, not a coherent read with a separately fetched record.
- `revokeSession` is sticky, transactional and idempotent; it increments the store version
  and cannot be undone by `setSession`, even with the latest version. A fresh authenticated
  session requires a new ID.
- `revokeGrant` preserves consumption history and revokes known grants transactionally.
  Both revoke methods return `false` for unknown IDs, never create missing state.

Revocation/revision racing consumption is ordered by the SQLite transaction winner:
if consumption commits first, it cannot be retroactively undone; if the change commits first,
consumption denies. Subsequent replay remains denied. This adapter does **not** coordinate
allocation release, server admission confirmation, key custody, provider verification or
network authentication. It is not used as a second issuer by the matchmaking journey and
does not make matchmaking's separate in-memory replay registry durable.

### Local account and bearer lifecycle

The same local SQLite adapter provides **explicitly provisioned local-development accounts**.
This is not an external provider, OIDC account linking, or a production login service.
Only a trusted operator may invoke `createLocalAccount`: it sets the canonical account,
character, party, permissions and roles. Never expose it to untrusted callers or grant
client-selected permissions. Duplicate usernames or account IDs conflict; unknown provider
subjects are not linked or provisioned. Session IDs are not credentials.

```js
sessions.createLocalAccount({
  username: localUsername, password: localPassword,
  accountId, characterId, partyId: null, permissions: ['raid:admit'], roles: []
});
// ttlMs is trusted local server configuration (positive, at most 24 hours).
const login = sessions.createLocalSession({ username: localUsername, password: localPassword }, { ttlMs });
const identity = createSessionIdentity({
  provider: { verify: bearer => sessions.verifyLocalBearer(bearer) }, sessions, clock, ids
});
const principal = identity.validateProviderIdentity(login.token);
sessions.revokeLocalBearer(login.token); // logout; idempotent for a known bearer
```

The caller supplies canonical `ids`, a trusted clock, and the same store as `sessions`.
Successful login returns a newly generated 256-bit bearer and expiry, not a provider token;
the store saves only its SHA-256 hash. Passwords must be 12–256 UTF-8 bytes and are stored
as salted scrypt verifiers (N=16384, r=8, p=1), never plaintext. `changeLocalPassword` takes
`({username, password}, newPassword)` and atomically changes the verifier and revokes all
existing account sessions. `disableLocalAccount(username)` is a **trusted operator-only**
action, permanently disables local login and revokes all existing sessions transactionally.
Login rechecks account state and verifier inside the issuing transaction, so concurrent
password change or disable cannot issue a session using stale credentials. Local sessions,
bearer hashes, account state, and revocation survive reopen. `verifyLocalBearer` is a
synchronous provider port; it checks the hashed bearer and fresh account/session state before
emitting internally generated local evidence. It does not authenticate OIDC subjects.
`isLocalAccountActive(accountId)` is a trusted-backend-only existence/active lookup; it
does not authorize social actions, establish opt-in/privacy policy, or fence later operations.

This local API has no transport, TLS, CSRF defenses, rate limiting, account recovery,
MFA, approved password policy or secure credential delivery. Keep its file and credentials
private, use disposable local data, and do not expose it on an untrusted network. Credential
hashes remain sensitive. There is no refresh or automatic re-enablement; sign in again after
expiry or logout. The local issuer is an internal namespace, not an external provider.

Verification and a consumer's separate database operation are not atomic. In particular,
social reads/writes may commit after a concurrent session or policy revocation. A shared
transactional serialization authority covering identity, social policy and each operation
is a future integration dependency; rechecks and separate SQLite files do not provide it.

Limitations: one local database file, trusted non-reentrant synchronous callers, blocking I/O,
no distributed database/replication, no network filesystem guarantees, backup/retention/encryption,
clock synchronization, production account/session creation/refresh or production durability/SLA claim. Persistence
depends on SQLite, the OS and local filesystem; tests establish reopen/uncommitted-rollback
behavior, not resilience to arbitrary hardware failure. Tests use unique fixture directories
under `services\identity\test`, clean them up, and race independent worker-thread connections.

## Production integration still unimplemented

- Provider/vendor and OIDC flow approval; authorization-code + PKCE, state/callback validation,
  redirect URI policy, client registration, TLS termination, and real provider configuration.
  The verifier validates tokens against explicitly provisioned public JWKS but has no discovery,
  network JWKS refresh, or automatic key rollover. Production must operate a reviewed JWKS
  provisioning/rotation path and fail closed during key/configuration outages.
- Production account-link lookup, canonical IDs, non-guessable application-session creation,
  durable session/revocation storage, refresh/logout, and atomic one-use nonce/auth-transaction
  storage. The supplied verifier and facade are ports; there is no production adapter or live
  account/session lifecycle here. Linking must require an independently reviewed verified flow;
  never auto-link an unknown subject or merge by email.
- Provider-specific claim and tenant policy, clock synchronization, rate limiting, abuse
  monitoring, security/privacy audit policy, key/configuration access controls, secure deployment
  secrets, operational response, and penetration/security review.
- Authenticated transport/session correlation, service authentication, and matchmaking/raid
  integration; this API does not authenticate a UE connection or authorize gameplay on its own.
- Live matchmaking allocation/party/Operations/raid snapshot adapter, raid/participant
  reservation, distributed revocation/lease fencing and confirmation coordination.
- HTTP/UE/server transport wiring, reconnect, approved gameplay policy, operational objectives,
  and deployment.

The existing `services\matchmaking` owns a separate admission-token API and in-memory
grant registry. **These new claims are not wire-compatible with
`allocations.validateAdmission`.**
The journey now explicitly selects matchmaking as its sole admission authority and uses
`createSessionIdentity`, so it does not construct or run Identity's standalone issuer.
`createIdentity` and its public claim APIs remain available for isolated prototype tests,
not for composition with matchmaking. No translation or dual verification of tokens is used.
Live service/transport integration still requires the trusted adapters listed above.

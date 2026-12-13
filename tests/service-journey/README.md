# Service journeys

Install Identity's locked dependency, then run the integration-style test:

```powershell
Push-Location ..\..\services\identity
npm ci --ignore-scripts
Pop-Location
node --test
```

The test calls the public identity, matchmaking, settlement, raid-core, and
telemetry APIs in process. Matchmaking receives the real
`createSessionIdentity(...).validateParticipant` port; the integration test does not
reimplement its identity decision. It covers trusted seeded-session validation,
expired/revoked session denial before allocation, grant consumption and confirmation,
identity revision/character/party mismatches, original queued session binding, queue idempotency/conflicts, server
authentication and lease fencing, admission replay, raid-core result
translation, settlement authorization/idempotency, and telemetry validation
and deduplication. It uses the identity module's explicitly test-only
`InMemoryTestSessions`; all credentials, signing keys, clocks, IDs, stores,
and server endpoints are test-only values.

The test does **not** authenticate against a live provider. The provider port
is a fail-closed unused stub; successful participant validation comes from
seeded test session records, not from proving a user logged in.

## Single admission authority

The integrated fixture constructs **only validation-only Identity**, without an Identity
signer, allocation snapshot adapter or admission registry. Matchmaking issues, consumes
and confirms all admission grants using its existing public APIs. Tests assert that the
Identity instance has no admission methods and that its test grant storage is never used.
There is no token conversion or second issuer. Identity's standalone `createIdentity`
claim prototype remains independently testable for API compatibility, not integrated here.

Cross-service tests cover expired grants, session expiry/revocation after issuance or consumption,
identity and party revision changes, prior process lease fencing (including confirmation),
replay without duplicate acceptance, and first confirmation failing after a consumed grant
becomes invalid. Confirmation retries return a prior recorded decision, not a new entry.
The journey also verifies settlement rejects a raid result whose `server_id` conflicts
with the authenticated submitter after admission, makes no reward write, then commits and
replays the unchanged result from the admitted server.

## Local SQLite restart scenario

The restart test uses the real local-development SQLite adapters for Identity sessions,
transactional Matchmaking state/outbox, and Settlement storage. It creates a party
allocation, consumes and confirms matchmaking admission grants, settles a raid reward,
and revokes an identity session. It then closes all three stores, opens the same files,
and constructs fresh service facades. It verifies:

- matchmaking queue/allocation idempotency, consumed-grant replay denial, server lease
  epoch continuity, and pending outbox IDs/events survive its store reopen;
- registering a replacement server gets the next lease and fences an old-lease request;
- the settlement retry returns the original receipt and does not duplicate inventory;
- the revoked identity session remains denied while a non-revoked session remains valid.

The scenario then leaves Matchmaking backed by its reopened SQLite store; it does not
claim that a live UE process or its external effects survive. Unique test-owned files
are created under this directory and removed by the test cleanup hook.

All SQLite adapters are explicitly local-development implementations. They demonstrate
reopen behavior for the same local files/configuration and compatible test ports only,
not production durability, deployment, backup/restore, distributed consistency, or
resilience to arbitrary storage failure.

The ports remain trusted test fixtures: Identity sessions are seeded locally, the
provider verifier is an unused fail-closed stub, Matchmaking server authentication
uses a test-only verifier and signer, and Settlement uses a static test authenticator.
No live provider, production credentials/key custody, UE server, or network transport
is involved. Matchmaking's persisted admission grant format remains its own API and
is not an Identity admission claim.

## Progression and quest-progression integration

`progression-journey.test.js` connects the public `services/progression` facade to
the public `libs/quest-progression` catalog/transitions and the actual
`createSessionIdentity(...).validateParticipant` API. It uses the local-development
SQLite session store and progression store, closes and reopens both files, and checks
authorized goal/evidence transitions, authorization without the quest permission,
idempotent retries, persistent reload, and revoked/expired session denial. Identity
sessions are seeded as test records; the Identity provider verifier is a fail-closed,
unused stub.

The evidence verifier is an explicitly test-only fixture accepting only the journey's
marked test evidence. There is no event-delivery bridge, live UE backend, real identity
provider, production authentication, or production-ready integration here. The
Identity participant-validation API currently checks `raid:admit`; the journey's
progression policy separately requires `quest:progress` from the validated session's
permissions. This demonstrates a local composition of existing APIs, not a dedicated
Identity permission-validation contract for progression.

## Marketplace and Inventory local SQLite journey

`marketplace-inventory-journey.test.js` composes the public Marketplace and
Inventory services with their actual local-development SQLite stores. It
admits one seller item using a clearly test-only source fixture, starts a
listing without custody and verifies it stays private, then closes/reopens
both stores and retries through Inventory's `createMarketplaceCustodyAdapter`.
It verifies listing activation and custody against persisted records, same-key
replay, changed-payload rejection, unauthorized service credentials, and
receipt verification against current stored custody.

The same journey leaves cancellation pending without an adapter, reopens both
stores, and retries the real release; it verifies the item returns to the same
seller and can be listed again. A purchase against that listing remains
`PENDING_SETTLEMENT` on initial request and retries because no settlement
adapter or verifier is configured. Unauthorized retry/cancel requests cannot
advance stored state.

Authentication, authorization, item-source admission, clocks, and credentials
in this test are explicit test-only fixtures. The fixture verifier accepts only
the marked `journey-test-only` admission reference; this is not evidence from a
real item source or live identity provider. The test exercises local SQLite
reopen behavior only. It does not claim production readiness, a live provider,
atomic settlement, cross-service transactions, or purchase completion.

## Shared raid settlement journey

`shared-raid-journey.test.js` connects actual Identity session validation,
transactional Matchmaking, raid-core, and the shared local SQLite raid
coordinator. Matchmaking validates seeded sessions and admits both players.
The lifecycle fixture creates the raid and admitted-participant mappings and
issues a lease-specific settlement credential. The coordinator derives the
settlement identity from those mappings and checks a signed test attestation
over the exact raid-core result and snapshot.

The journey checks extraction, inventory, same-evidence idempotency after
closing and reopening the shared database, altered results/snapshots and
participant substitution, missing attestation/attestor, credential rotation
and revocation, release and server-lease fencing, and session revocation.
Test-owned database files are removed on cleanup.

The provider verifier is a fail-closed unused stub; sessions are test-seeded.
The lifecycle authority, signing key and attestor are explicitly test-only
fixtures. `MockGameServer` is in-process; no live UE server, real attestor,
secure transport, provider login, production credential custody, or
production-ready infrastructure is demonstrated. SQLite reopen here is
local persistence, not a distributed deployment or resilience guarantee.

## Integration seams not established here

- The matchmaking event sink and telemetry ingest have no production bridge.
  The test makes an explicit, test-local projection of journey milestones into
  proposed telemetry event envelopes. It does not show real event delivery,
  retries, durability, ordering, retention, or owner approval.
- `MockGameServer` is an in-process test double. No Unreal Engine server,
  network protocol, process lifecycle, deployment, or real credential/key
  custody is exercised.
- Live provider authentication and trusted client-connection/session correlation remain
  unimplemented. `MockGameServer` assumes its in-process caller supplies the authenticated
  session reference; a session ID alone proves no login. Backend admission requests without
  authenticated server credentials fail closed. Do not expose these functions as a client
  endpoint or claim a token authorizes an arbitrary real transport connection.
- Coordination across production processes and operational revocation propagation
  remain unimplemented. A consumed-but-invalid grant cannot be confirmed or
  silently reissued; no recovery/reconnect policy is invented.
- The original in-memory and separate-store restart journeys use the provisional
  unbound raid-core result bridge. The shared raid journey instead exercises
  local lifecycle mappings and exact result/snapshot attestation, but its
  attestor and lifecycle authority are fixtures, not trusted production sources.
- The default journey and telemetry ingest are process-local. The separate-store
  restart scenario uses SQLite for Identity, Matchmaking and Settlement; the
  shared raid journey uses SQLite for the latter two and in-memory test sessions.
  Neither establishes production durability, backup/restore, distributed
  consistency, or deployment behavior.
- Live identity-provider verification, production identity/session storage,
  gameplay lifecycle behavior, and production policy decisions still require
  service/UE integration.

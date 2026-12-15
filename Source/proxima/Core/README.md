# Core service transport and ammo recovery

## Ammo service contract

`UProximaGameApiSubsystem` exposes the local authoritative-server transport
only. Each method uses `QueueRequest(..., ECredentialScope::Server, ...)`;
`QueueRequest` also verifies the configured server mode and authoritative
process before it reads the bearer token. No player credential or client
receipt is accepted as authority. The matching service endpoints are:

**Transport limitation:** local-listen-server mode uses plain HTTP on
`127.0.0.1`. The bearer credential authenticates the caller to the service,
not the service to Unreal. These routes strictly validate response shape and
bindings but do not independently authenticate the responding process or prove
freshness. References to an authenticated service snapshot or receipt below
describe a required integration property, not one established by loopback
HTTP. Do not treat these responses as sufficient authority or open gameplay
gates without independent service attestation and freshness fencing.

| Purpose | Route |
| --- | --- |
| Current snapshot | `GET /v1/raids/{raidId}/participants/{participantId}/ammo-snapshot?raid_instance_id={raidInstanceId}` |
| Submit/retry operation | `POST /v1/raids/{raidId}/participants/{participantId}/ammo-operations` |
| Recover one operation | `GET /v1/raids/{raidId}/participants/{participantId}/ammo-operations/{operationId}?raid_instance_id={raidInstanceId}` |
| Acknowledge native projection | `POST /v1/raids/{raidId}/participants/{participantId}/ammo-operations/{operationId}/projection-ack` |
| Complete a shot effect | `POST /v1/raids/{raidId}/participants/{participantId}/ammo-operations/{operationId}/effect-completion` |

`GetAmmoSnapshot` requires the caller's admission-bound raid, raid-instance,
participant, account, and character identities. It accepts only the exact
`{ok,snapshot,snapshot_digest}` envelope, checks the complete snapshot
identity, integer ranges, entry shapes, duplicates, and lowercase SHA-256
digest syntax, and returns the raw body only after those checks pass. The
service digest is opaque and is **not** a signature; Core does not recompute it
or treat a historical response as current-state proof.

The operation POST body is exactly:
`{schema_version,operation_id,raid_instance_id,participant_id,weapon_instance_id,lease_epoch,expected_custody_revision,expected_magazine_revision,kind,rounds,debits,effect}`.
The operation ID is lowercase 32-hex GUID text. FIRE requires one round, no
debits, and `{effect_id,payload}`; RELOAD requires a null effect and unique,
positive, bounded debits whose quantities sum exactly to rounds. Core writes
the exact request to the server-local ammo outbox before dispatch. A successful
HTTP status is not success by itself: the exact receipt keys, status, operation
identity, payload digest, revisions, effect status, and identity-bound snapshot
are validated. A malformed receipt or failed local persistence is reported as
uncertain, leaving the same operation ID available for recovery.

Single-operation recovery returns either `{ok:true,state:"UNKNOWN"}` or the
exact known-operation envelope:
`{ok,state,request,receipt,projection_status,acknowledged_epoch,acknowledged_revision,acknowledged_digest,acknowledgement,effect_completion}`.
The request must structurally equal the outbox request; the receipt and
acknowledgement must match its operation and admission. `effect_completion`
must be null or exactly
`{ok,status:"COMPLETED",operation_id,effect_id,payload_digest,commit_id,commit_digest,lease_epoch,replayed}`.
It is accepted only from the server-credential recovery response, must bind to
the original committed FIRE effect and receipt digest, and is persisted in the
same native journal. Extra fields, substituted IDs/digests, inconsistent ACK
metadata, or conflicting persisted values fail closed. `replayed` is the only
field ignored when comparing idempotent retry responses.

The projection ACK request is journaled before POST. Its
`snapshot_digest`/`expected_custody_revision` bind the pre-ACK snapshot; the
ACK response contains a post-ACK snapshot and digest, while the recovery
envelope's `acknowledged_digest` records the request digest. Those two digests
are intentionally not interchangeable.

Effect completion POST accepts exactly
`{schema_version:1,operation_id,effect_id,raid_instance_id,participant_id,lease_epoch,payload_digest}`.
It sends no proof or receipt. The service's trusted combat receiver is the
authority for a durable committed effect; the response must pass the exact
completion decoder before being journaled. A recovered completion is historical
evidence from the authenticated service, not permission to invent a combat
result. The service README states that no receiver is configured by the
launcher today, so this endpoint currently remains blocked with
`COMBAT_RECEIVER_UNAVAILABLE`.

The outbox stores the request and later the receipt, projection ACK, and shot
completion below `GetLocalStateDirectory()/ammo-operation-outbox/{operationId}.json`,
using a `.pending` write and rename. It contains no credentials. Enumerate
journaled IDs with `GetAmmoOutboxOperationIds` and explicitly call
`RecoverAmmoOperation` before retrying or continuing a raid. Corrupt/incomplete
journals fail closed; an `UNKNOWN` service result is not treated as rejection
or permission to replace the ID. This is server-local disk durability only:
process restart on the same host is recoverable, but host/volume loss and
cross-server transfer are not.

## Admission lookup cancellation fence

`RequestRaidAdmission` now accepts an optional final `TFunction<bool()>`
`IsStillWanted`. Core captures the current travel/idempotency-key identity and
checks it after the admission GET and immediately before the side-effecting
POST. The predicate should be cheap, side-effect-free, and false after startup
timeout, cancellation, `EndPlay`, or any transition out of admission-pending.
The GameMode startup flow now supplies this predicate and discards late
admission responses before mutating startup state. Core rechecks the predicate
and travel/idempotency-key identity immediately before queuing the POST. Source
automation exercises both timeout and cancellation after lookup: neither
queues the POST, and each delivers exactly one cancellation result.

Process-loss idempotency is still unresolved: `SetLocalRaidTravelContext`
creates an in-memory key, so a process restart can lose the original key. The
active admission GET recovers an already-persisted admission, but a delayed
original POST racing a new process's GET/POST can still encounter a 404 and a
fresh key. Persist the original key before the first lookup/POST and retain it
until authoritative recovery proves the admission outcome.

## Integration boundary and safety state

Core's current API returns strictly decoded service JSON and journals the exact
operation and ACK requests, receipts, and recovered effect completions. It does
not construct the Inventory `FSnapshot`, invoke Inventory, or coordinate a
weapon magazine. Inventory currently exposes
`PrepareAmmoProjectionOnServer(OperationId, Before, After, WeaponInstanceId,
OutReason)`, `CommitAmmoProjectionOnServer(OperationId, OutReason)`, and
`RollbackAmmoProjectionOnServer(OperationId, OutReason)`. Those methods require
an intact submitted inventory fence established with the exact request bytes
before dispatch. `Before` is the authenticated complete pre-operation snapshot;
`After` is the authenticated committed receipt snapshot with the operation
pending. `CopyAppliedAmmoProjectionItemsOnServer(OperationId, OutItems,
OutReason)` copies the complete carried native postimage only while the exact
operation is applied and its submitted fence and checkpoint remain intact.
The coordinator must compare it with a fresh authenticated service snapshot;
the copy alone proves neither service state nor joint atomicity. Inventory's
`ReadCoherentAmmoProjectionOnServer(OperationId, ExpectedSnapshot, Weapon,
OutView, OutReason)` additionally checks the applied inventory and published
magazine against the exact prepared postimage, but is only an opt-in local
read: it provides no authentication, durable recovery, replication barrier,
or authority to ACK. `FSnapshot` omits item provenance, so independently
verify that data against the authenticated service snapshot as well.
These methods change Inventory only; they do not supply durable crash
recovery, initial-snapshot projection, a fence-finalize/release operation, or
a replication/weapon visibility fence. Weapons now exposes local magazine
prepare/commit/rollback/publish primitives. Its commit stages the magazine;
publish writes `LoadedAmmo`. Staged inspection is not evidence that the
magazine was applied: a coordinator must verify the published postimage before
ACK. These primitives do not provide durable recovery, joint visibility
fencing, or service authority.

The required joint protocol is therefore still blocked: a trusted coordinator
must convert only the strictly validated service snapshot/receipt into the
Inventory `FSnapshot`, verify the journaled request, receipt, operation and
payload digest plus current lease, and prepare both Inventory and magazine
before either becomes observable. It must durably recover both sides, obtain a
fresh service snapshot, verify both native postimages, then ACK its exact
digest/revision and safely release or reacquire the fences. Reconcile all
pending operations and effects before gameplay. Do not treat Inventory's
local commit as a completed ammo transaction or open the independent
weapon-state verification gate. Local-listen-server endpoints are not a
dedicated-server authority contract.

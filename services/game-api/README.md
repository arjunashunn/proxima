# Proxima game API boundary

This package is an actual Node HTTP boundary; it is not a production identity
deployment. It exposes authenticated loadout, source-controlled shipboard
mission, raid-admission, NPC-death and extraction endpoints. The explicitly
selected local mode persists a player's stash, loadout, admission, death
receipts, security incidents, mission-event outbox and extraction receipt in
SQLite. Mission progress uses the existing quest-progression rules and its
transactional local SQLite adapter.
The dedicated-server mode requires separately configured authenticated services,
TLS, an independent result attestor and durable settlement storage; it never
falls back to local mode.

Run the local service with Node.js 26 or newer:

```powershell
npm test
npm run start:local
```

`start:local` requires these values in its process environment and loads the
validated gameplay catalog from `content/game/shipboard-catalog.json`:

| Name | Requirement |
|---|---|
| `PROXIMA_SERVICE_MODE` | Must be exactly `local-listen-server`. |
| `PROXIMA_LOCAL_DATABASE_PATH` | Explicit persistent SQLite filename. The parent directory must already exist. |
| `PROXIMA_LOCAL_HOST` | Must be exactly `127.0.0.1`; other interfaces are rejected. |
| `PROXIMA_LOCAL_PORT` | Explicit port from 1 through 65535. |
| `PROXIMA_LOCAL_PLAYER_TOKEN` | High-entropy bearer secret, at least 32 characters. |
| `PROXIMA_LOCAL_SERVER_TOKEN` | A distinct high-entropy bearer secret, at least 32 characters. Keep it in the server process only. |
| `PROXIMA_LOCAL_LEASE_EPOCH` | Positive epoch issued for the exact server credential by the local launcher lease issuer. |
| `PROXIMA_LOCAL_ACCOUNT_ID` | Canonical local account ID associated with the player credential. |
| `PROXIMA_LOCAL_CHARACTER_ID` | Canonical local character ID associated with the server credential. |
| `PROXIMA_SECURITY_PROBATION_POLICY_PATH` | Optional security policy path; defaults to `content/game/security-probation-policy.json`. |
| `PROXIMA_MISSION_PROVIDER_URL` | Optional real provider origin. HTTPS is required except loopback HTTP in local mode. |
| `PROXIMA_MISSION_PROVIDER_TOKEN` | Required with the provider URL; provider bearer secret, never logged. |
| `PROXIMA_MISSION_PROVIDER_TIMEOUT_MS` | Required with the provider URL; request timeout from 1 to 120000 ms. |

Tokens must be created and handed to the appropriate local process by a
launcher; this package does not mint or recover credentials. The launcher
must issue a fresh credential and epoch through `local-session-issuer.js`;
the store transactionally fences stale epochs. The local bearer
credentials and loopback transport are **not multiplayer security** and must
not be used for a dedicated or public server. Do not commit credentials or the
local database. The database is plaintext and intended only for local
development/listen-server state.

The validated gameplay catalog supplies item and slot definitions, starter
inventory, raid map bindings, static loot sources, and mission views. Invalid
or unavailable catalog content fails closed; service code does not maintain a
second mission/item catalog. The starter grant is committed idempotently to
SQLite on startup. The local mission provider uses persisted quest state and
replay-safe extraction outbox events. Marker-keyed extraction bindings and
tuning are checked against the catalog, but do not prove runtime readiness.
Mission views report `available:false`, `status:"Unavailable"`, and
`RUNTIME_AUTHORITY_UNAVAILABLE` for configured source layouts; accepting them
returns 409. Admission
maps and catalog version are derived from that same validated content.
The security probation policy is read at store startup, pinned to its exact
supported v1 fields and catalog identity/version, and rejects missing, malformed
or mismatched content. Changes require a service restart. It describes local
development behavior, not a deployed security authority.

An explicitly configured remote mission provider may still be selected with
the `PROXIMA_MISSION_PROVIDER_*` variables above. It is an override, not a
default or test fixture.

## HTTP contract

All responses are JSON, non-cacheable, and include `X-Correlation-Id`. Errors
have the form:

```json
{
  "error": {
    "code": "MISSION_PROVIDER_UNAVAILABLE",
    "message": "No mission provider is configured.",
    "retryable": true,
    "correlation_id": "..."
  }
}
```

Local player calls use `Authorization: Bearer <PROXIMA_LOCAL_PLAYER_TOKEN>`.
Raid admission and extraction require
`Authorization: Bearer <PROXIMA_LOCAL_SERVER_TOKEN>`. The authenticated
principal supplies the account and character IDs; requests cannot select
another account by adding identity fields.

- `GET /v1/health/ready` requires a mode-matching bearer and returns mode and
  capability flags. A `false` capability means that API is intentionally
  unavailable, not silently replaced.
- `GET /v1/catalog/gameplay` requires a player bearer and returns
  `{ok,account_id,catalog_id,catalog_version,icon_manifest_id,icon_manifest_version,selected_weapon_slot_id,stash_capacity_slots,items,equipment_slots}`.
  Account identity is credential-derived; items include canonical display
  labels and weapon definitions, while `equipment_slots.allowed_definition_ids`
  is the compatibility authority. Optional icon metadata is validated against
  the catalog and its source manifest before use: each item has an opaque
  `icon_key` or null. Both manifest fields and all item icon keys are null if
  the manifest is absent or invalid; metadata is cached for the service
  lifetime. The API never returns source paths or proposed Unreal packages.
  A key does not establish that an image is imported, cooked, or approved;
  rendering requires a separate vetted client-side asset allowlist.
- `GET /v1/catalog/raids` requires a player bearer and returns
  `{ok,account_id,catalog_id,catalog_version,maps:[{map_id,display_name}]}`.
  These are informational choices, not readiness or admission guarantees, and
  never contain travel paths.
- `GET /v1/profile/loadout` returns
  the account's stash and loadout plus `catalog_id`, `catalog_version`,
  `stash_capacity_slots`, and supported slot definitions. Stash capacity counts
  distinct item instances (a stack counts as one); equipped items remain in the
  stash view at the safehouse and are not counted twice.
  Item instance and raid-instance IDs use canonical, non-zero 32-character
  lowercase hexadecimal `FGuid::Digits` form.
- `PUT /v1/profile/loadout` accepts exactly
  `{expected_revision,expected_account_id,expected_catalog_version,slots:[{slot_id,instance_id}]}`.
  `expected_account_id` is checked against the authenticated principal before
  mutation, is not authority, and prevents a stale UI view from writing after
  credentials change. A stale catalog version returns 409
  `CATALOG_VERSION_CONFLICT`; profile revision is also checked optimistically.
  Slot writes use catalog compatibility rules and only reference items already
  retained for the authenticated account.
- `GET /v1/missions/provider-views` returns
  `{ok,account_id,provider_id,missions:[{mission_id,provider_id,title,status,map_id,map_package,available,unavailable_reason,objectives}]}` from the selected provider. `account_id` comes from the authenticated principal.
  The same response includes an authoritative `security_probation` projection.
  When probation is active, every mission view has `available:false` and
  `unavailable_reason:"SECURITY_PROBATION_ACTIVE"`; lifecycle status and
  objective progress are not altered by the probation overlay. This is a point-in-time
  advisory read, not an acceptance guarantee; `POST /accept` performs the
  authoritative atomic store gate. The existing native mission decoder ignores
  the probation projection and unavailable reason.
- `POST /v1/missions/{missionId}/accept` accepts
  `{schema_version:1,idempotency_key,expected_account_id}`. Success includes
  the authenticated `account_id`, mission ID and durable acceptance receipt.
  The account field
  is only an optimistic identity precondition: it must match the authenticated
  principal before mutation and is never used as authority. Both mission
  responses return the account ID derived from that principal. The local path
  pins the source-controlled quest definition version and persists goal
  acceptance.
- Successful local extraction writes a mission-evidence outbox event in the
  same SQLite transaction as item custody and the extraction receipt. With the
  built-in local provider, it also records whether the relevant goal was active,
  including its goal version and acceptance ID. Acceptance and evidence writes
  hold the same player-store write lock while the progression database is read
  or updated, so event-time eligibility is ordered against them. Ineligible
  events are discarded without credit; eligible events await the matching
  acceptance and mission definition. A failed eligibility read rejects the
  extraction without committing it. Unavailable missions and rejected evidence
  remain pending. A crash after progression commit and before acknowledgement
  replays the prior evidence receipt.

  Events from before this schema or written without the built-in provider have
  unknown eligibility. They remain quarantined, never grant credit and do not
  block later acceptance; credit requires explicit reconciliation, not inference
  from current progress.
  This coordination assumes all local progression writers take the player-store
  lock. It is not a distributed transaction or a dedicated-server authority.
- `POST /v1/raids/{raidId}/admission` accepts exactly
  `{schema_version:1,idempotency_key}`. A trusted
  `admissionProvider.admit({raidId,principal,idempotencyKey})`
  must return the server-derived IDs and selected `map_id`/`map_package`.
  Local mode persists the map, catalog ID/version, and binding before returning
  it, moves each equipped stash item into raid custody, and includes slotted
  `loadout_items` in the response. A retry with the same key returns the
  persisted admission; another active raid cannot reuse those items.
- `GET /v1/raids/active-admission` and
  `GET /v1/raids/{raidId}/admission` are server-bearer recovery reads for the
  authenticated local character/current admission. They return the original
  admission key, raid/participant binding, catalog version, and slotted
  admission loadout; they do not mint a second raid.
- Local server ammo endpoints expose a current point-in-time
  `GET /v1/raids/{raidId}/participants/{participantId}/ammo-snapshot?raid_instance_id=...`,
  submission and recovery under `ammo-operations`, and
  `POST .../ammo-operations/{operationId}/projection-ack`. The ACK body is
  `{schema_version:1,operation_id,raid_instance_id,participant_id,lease_epoch,payload_digest,expected_custody_revision,snapshot_digest}`.
  The local transaction verifies exact operation, current epoch, revision and
  snapshot digest, then records an idempotent ACK; pending projections block
  unrelated custody writes. Historical snapshots/ACKs are not current-state
  proof. Fire effects remain pending after ACK. Their separate completion
  contract is described below; until verified, they block later custody writes
  and settlement. Native atomic inventory/weapon projection, post-ACK fencing
  and durable hit/health authority do not yet exist; weapon admission and
  firing remain disabled.

### Local shot-effect recovery contract (not a combat implementation)

The local server bearer, not a player, may call
`POST /v1/raids/{raidId}/participants/{participantId}/ammo-operations/{operationId}/effect-completion`
with exactly
`{schema_version:1,operation_id,effect_id,raid_instance_id,participant_id,lease_epoch,payload_digest}`.
The operation and effect IDs must identify the same committed FIRE operation;
the digest is its original ammo receipt's `payload_digest`, not a client digest.
The epoch is the **current** launcher lease epoch, including on retries.
Caller-supplied proofs or extra fields are rejected. A projection ACK is not
combat proof; completing an effect does not ACK a projection.

The service only queries a trusted, server-configured
`combatReceiver.verifyCommittedEffect({binding, operation, recovery_lease_epoch})`
passed to `createLocalPlayerStore`. This port is **read-only**: it must
independently look up an already durably committed effect (including a
durably recorded miss), not apply damage or trust the request, bearer,
ammo debit, or a client-provided receipt. The receiver must authenticate its
own authoritative combat owner, enforce owner/epoch fencing on effect commit,
deduplicate by exact operation and effect identity, and retain combat state and
receipts across crashes and ownership transfers. It must return exactly
`{schema_version:1,status:"COMMITTED",binding,commit_id,commit_digest}` only
after independently verifying durable state. `commit_id` is a unique service-wide
stable ID; `commit_digest` is the 64 lowercase-hex SHA-256 digest of the
receiver's immutable committed record. `binding` must exactly equal the
supplied `{raid_id,raid_instance_id,participant_id,account_id,character_id,
operation_id,effect_id,weapon_instance_id,payload_digest,effect_payload_digest,
operation_lease_epoch}`. Digests use SHA-256 over this service's recursively
key-sorted, compact JSON encoding. The supplied `operation` is the original
immutable FIRE request; the port must independently bind its effect and
outcome rather than simply echo these fields. The local ledger adapter described
below additionally returns a version 2 proof with a local projection reference;
the store rechecks its persisted proof and current health postimage inside the
same SQLite transaction that records completion.

The service checks the active lease and participant before and after the
asynchronous lookup, checks the entire proof binding, then atomically persists
the proof and completion in SQLite. Unknown, unavailable, malformed, or
uncommitted proof leaves the effect pending. Unexpected receiver exceptions
propagate from the store; the HTTP boundary logs the error with its correlation
ID and returns an error without completing the effect. Do not put credentials
or player data in receiver error messages. Duplicate commit IDs across
operations are rejected. Concurrent or later exact retries return the stored
completion, including after a lease rotation or finalized admission, but still
require the current authenticated lease and exact identity. Recover by reading
`ammo-operations` for the original request, receipt and `effect_completion`,
querying current `ammo-snapshot`, restoring the combat owner's durable state,
then retrying with the current epoch. The original receipt and projection ACK
are historical; their `effect_status` is not current. A fresh snapshot's
`pending_effects` and the operation's `effect_completion` show current state.
The database and combat receiver must both survive restart: loss of either
store is not evidence that an effect did or did not commit. The local
single-database pending fence is global, not raid-scoped.

For bootstrap without knowing the raid or participant, the current local
server can call `GET /v1/ammo/pending-effects[?after={operationId}]`.
It returns `{ok,lease_epoch,effects,next_cursor}` in operation-ID order, at
most 100 entries per page. Each entry contains `raid_id`, `raid_instance_id`,
`participant_id`, `operation_id`, `effect_id`, `payload_digest`, and
`projection_status`. Follow `next_cursor` as `after` until null, then fetch
each exact operation and current participant snapshot using the existing
endpoints. Results are scoped to the credential-derived account and character,
not the entire global fence; an empty page is not proof that no other account
or orphaned record blocks the database. Pagination is a point-in-time scan,
not a multi-request snapshot: re-read/reconcile under the current lease before
enabling gameplay. It neither validates nor applies an effect.

No receiver is configured by the launcher today, so completion returns
`COMBAT_RECEIVER_UNAVAILABLE` and remains blocked. An in-process adapter is a
trust boundary, not a proof by itself: do not wire a client, an in-memory
combat system, or a callback that just echoes the binding. Dedicated-server
ammo/combat authority, receiver authentication and fencing, crash-safe damage,
native recovery, magazine-aware extraction and multiplayer verification remain
unimplemented. Even verified shot completion does not bypass the separate
weapon-magazine extraction gate.

**Receiver integration requirements:** The native authoritative shot owner
must produce a stable shot/operation/effect identity and a server-validated
trace result (including a miss), raid/catalog/encounter identity, weapon,
shooter and target identity, hit data and damage policy version; raw client
aim, target, damage or completion claims are not evidence. The receiver needs
an authenticated, fenced owner channel and a persisted target baseline with
stable player/NPC identity. It must atomically deduplicate the exact effect,
serialize damage and healing against a monotonic health revision, persist the
resulting health/death and immutable receipt, and commit death/corpse and
civilian-consequence outboxes together or keep completion blocked. Replay
must return the same result without applying damage twice. Restart/transfer
must restore target health, death state, identities, pending outboxes and
ownership high-water marks before any gameplay, and reconcile native state
from durable authority rather than treating an actor callback as a commit.
There is currently no configured independently verifiable authority for
these validations. The existing native health transaction IDs and NPC identity
snapshot validators are not a durable health/hit receiver.

### Isolated combat ledger (not wired to gameplay)

`LocalCombatLedger` is an opt-in, server-process component using the **same**
local player SQLite database and launcher-issued `{epoch,credential}`. It
requires an independently trusted `evidenceSource` at construction; there is
no default implementation. Each SQLite transaction checks
the current credential hash and active lease, including after asynchronous
evidence lookup. Its versioned tables store target baselines, health revisions,
exact committed ammo/effect bindings, independently sourced hit/miss evidence,
and lethal death obligations. Its optional completion adapter and recovery read
are fail-closed unless the separate trusted authorities described below are
configured. The launcher configures none of them and does not enable firing,
respawn, corpse creation, or extraction.

- `registerTarget({raidInstanceId,targetId})` asks
  `resolveTargetBaseline({raid_instance_id,target_id,recovery_lease_epoch})`
  for exactly `{schema_version:1,raid_instance_id,target_id,entity_kind,
  initial_health,max_health,baseline_id,baseline_digest}`. Identity is a
  lowercase 32-hex GUID scoped to the raid. `entity_kind` is `PLAYER`, `GUARD`,
  or `CIVILIAN`; health is positive safe-integer units with initial no greater
  than maximum. The source must authenticate the immutable encounter/player
  identity, catalog and initial state and attest that health has not already
  changed elsewhere. A different baseline is rejected, never used to reset
  health. No such production source currently exists.
- `applyShot({raidId,raidInstanceId,participantId,operationId})` resolves the
  actual committed FIRE operation and exact binding from the player database.
  `getValidatedShot({binding,operation,recovery_lease_epoch})` must independently
  retrieve an authoritative server-validated trace and return exactly
  `{schema_version:1,binding,outcome,target_id,damage,evidence_id,evidence_digest}`.
  A miss requires null target and zero damage; a hit requires a registered
  target GUID and positive safe-integer damage. `evidence_digest` and
  `baseline_digest` are lowercase SHA-256 digests of the source's immutable
  records. A boolean, client-provided hit, echoed request, unsigned claim,
  or untrusted adapter is not proof. The source must independently bind the
  shooter, weapon, raid, catalog, scene, target, validated hit and damage
  policy to the provided immutable ammo binding and retain its evidence.
- The ledger atomically deduplicates operation, effect and evidence IDs;
  updates target health and its revision; and on lethal damage inserts
  `local_combat_deaths` in the same transaction. The immutable death event ID
  is the effect ID. `getTarget` and `getShot` recover persisted state;
  duplicate application returns the original result. A failure during any
  insertion rolls back the health change. A death obligation is **not** an
  existing NPC death receipt, corpse custody, civilian consequence, or native
  presentation. The isolated encounter registry can stage its matching
  identity as `DEATH_PENDING`; this is not settlement or recovery proof.

The ledger can be explicitly passed as `combatReceiver` only with an independent
`projectionSource.verifyDurableProjection` in its constructor. The method is
called with `{recovery,recovery_digest,shot_digest,recovery_lease_epoch}` and
must independently authenticate a durable native combat owner, exact effect,
target health/death and recovery state, including durable death/corpse and
consequence obligations, and an external anti-rollback high-water. It returns
exactly `{schema_version:1,status:"COMMITTED",operation_id,effect_id,
raid_instance_id,shot_digest,recovery_digest,lease_epoch,projection_id,
projection_digest,high_water_revision}` only after that verification. The
projection ID must identify one effect, the digest is lowercase SHA-256 of its
immutable projection proof, and high-water is a positive independently
authenticated revision. A ledger write, client ACK, in-memory UE actor, echoed
digest, or simple boolean is not a projection proof. The adapter persists the
proof, rejects conflicting same-epoch retries and stale postimages, and returns
a version 2 local proof to the ammo store. The ammo completion transaction
reconstructs the exact ledger postimage and checks its persisted projection
proof again before removing the pending-effect fence. A lease change or health
change during verification fails closed. Historical completed retries return
their stored receipt; they do not prove present-day health.

An optional local server-only
`GET /v1/raids/{raidId}/participants/{participantId}/ammo-operations/{operationId}/combat-recovery?raid_instance_id=...`
requires explicitly configured `combatLedger` and
`combatRecoveryAnchor.verifyRecovery`; absent either, it returns 503. It checks
the actual loopback socket, server bearer against the ledger owner, account,
character, path, lease, and exact independently anchored recovery digest before
and after the asynchronous anchor read. The anchor must independently retrieve
the latest authenticated, durable anti-rollback record and return exactly
`{schema_version:1,raid_instance_id,operation_id,effect_id,recovery_digest,
lease_epoch,high_water_revision}`; merely echoing the supplied values is unsafe.
The response is `{ok,lease_epoch,recovery,recovery_canonical,recovery_digest,high_water_revision}`;
`recovery` contains exact `{binding,operation,evidence,result,death,target}`.
`binding` and `operation` are the original FIRE binding/request above;
`evidence` is the exact validated-shot shape. `result` contains
`{ok,operation_id,effect_id,outcome,target_id,damage,previous_health,
resulting_health,health_revision,death,death_event_id,replayed}`. A miss has
null target and health fields; a hit's `target` is
`{raid_instance_id,target_id,entity_kind,baseline,health,revision}`. `death`
is null unless lethal; otherwise it is the original result plus `entity_kind`.
The persisted result has `replayed:false` even when read again: determine
replay from durable identity, not this historical field. All numeric health
values are safe integers. `recovery_digest` is SHA-256 over recursively
key-sorted compact JSON for `recovery`, excluding the outer fields.
`recovery_canonical` is that exact JSON as a UTF-8 string: hash those bytes,
strictly parse them and ensure they equal the separately returned object.
This avoids relying on cross-language JSON number/string reserialization.
The health snapshot is not a native application receipt. Because loopback HTTP
authenticates the caller to the service but not the service to native code,
UE must independently verify a protected service identity/attestation and
revalidate the current lease and high-water before applying any projection.
There is no production anchor, projection source, native decoder or integration.

The ledger is not integrated with UE health or medical actions. Native health
and healing currently mutate memory independently; medical item consumption,
durable receipt and health ordering remain unimplemented. Therefore the
ledger must not be enabled as a second live authority: all damage, healing,
item custody and native projection need one fenced, recoverable ordering and
reconciliation protocol first. No component currently restores ledger health
into native actors, verifies a real hit, integrates the death obligation with
NPC custody/consequences, or checks an independent durable health/identity
high-water mark against database rollback. The existing player-database and
combat evidence backups must survive together. Tests use synthetic trusted
sources and do not establish native integration or security.
- `POST /v1/raids/{raidId}/deaths` requires the local/dedicated server bearer
  and a server-authored event
  `{schema_version,event_id,raid_instance_id,victim:{entity_id,role},instigator_player_id,weapon:{instance_id,definition_id},damage,final_damage_source,equipment_items}`.
  Combatant equipment items must exactly use the extraction snapshot shape
  `{schemaVersion:1,instanceId,definitionId,quantity,provenance:{raidInstanceId,source:"NpcEquipment",transferHistory:[]}}`;
  civilian events must send an empty array. Local mode verifies the active
  admission and non-null player instigator; unattributed deaths are rejected
  with HTTP 400 `INVALID_DEATH_EVENT` and receive no local consequence.
  No non-player death policy is implemented. Local mode deduplicates event/NPC identity and commits the
  death receipt, non-empty corpse custody and audit row in one SQLite
  transaction. A civilian death also activates account security probation in
  that same transaction; duplicate event retries do not reactivate it. Civilian
  responses contain exactly `{ok,event_id,replayed,consequence_id}` for native
  outbox compatibility; current probation is read separately from
  `/v1/profile/security-incidents`. Combatant responses echo only the items committed to custody and
  includes `claim_available:true` and `snapshot_revision:1`. The server-side
  GameMode must approve each definition before constructing this event; the
  repository currently contains no configured production NPC item catalog, so
  no drop is enabled by default.
- `GET /v1/raids/{raidId}/corpses/{custodyId}` is a server-only read of the
  current durable custody revision/items for recovery. A claimed item is no
  longer returned as available loot.
- `POST /v1/raids/{raidId}/corpses/{custodyId}/claims` accepts exactly
  `{schema_version:1,operation_id,participant_id,expected_revision,source_container_id,destination_container_id,item}`.
  A matching durable preclaim registration is mandatory; otherwise the claim
  fails with HTTP 409 `LOOT_OPERATION_NOT_REGISTERED`. The service checks the active raid/participant, exact source item identity,
  transfer-history operation ID and expected custody revision. It atomically
  stores the item in that participant's raid inventory, removes it from the
  corpse, increments the custody revision, and records the committed receipt
  and audit event. Identical operation retries return the committed receipt;
  payload mismatches, stale revisions, and duplicate ownership are rejected.
  Only a matching committed receipt permits the Unreal loot transfer. Dedicated
  mode requires an injected durable death and loot-custody/claim authority.
- Static world loot uses separate durable custody, not NPC death records.
  `POST /v1/raids/{raidId}/loot-sources/{lootId}/open` accepts
  `{schema_version:1,idempotency_key}` and resolves the source from the
  validated map/marker catalog binding. The server verifies the active map and
  returns canonical items plus custody/container IDs.
  `GET /v1/raids/{raidId}/loot-custodies/{custodyId}` reads its current
  snapshot; `POST` to the same path with `/claims` accepts the same exact
  operation/payload contract as corpse claims. Operation IDs are preserved and
  exact retries replay the committed receipt; conflicting payload reuse is
  rejected.
- `GET /v1/raids/{raidId}/loot-operations/{operationId}` is a server-bearer
  recovery lookup returning `Committed` with the exact persisted receipt or
  `Unknown`. `GET /v1/raids/{raidId}/inventory` returns the current carried
  inventory and admission/catalog binding, not the historical admission
  snapshot; original item provenance and transfer history are preserved.
  Recovery callers must reconcile against this current snapshot and retry only
  their persisted original operation payload.
- `GET /v1/raids/{raidId}/participants/{participantId}/loot-operations/{operationId}`
  is the participant-scoped server-bearer recovery route for multiplayer
  servers. The participant ID is only a selector: the authority must verify it
  against the durable admission and bind a committed receipt to that
  admission's account, character, raid instance, and participant before
  returning it. It returns the same exact Committed/Unknown envelopes and
  rejects unadmitted participants; player credentials and caller-supplied
  account/character identities are not accepted. Pending operations return
  HTTP 409 `LOOT_OPERATION_PENDING`, not `Unknown`. Both source kinds are
  supported.
- Before sending a claim, the authenticated server must POST
  `/v1/raids/{raidId}/participants/{participantId}/loot-operations` with
  `{schema_version:1,source_kind,custody_id,request}`, where `source_kind` is
  `NpcEquipment` or `WorldLoot` and `request` is the exact claim request.
  The service durably registers the intent against the active admission.
  GET on the same path discovers the registered intents, including pending
  and committed entries. Both methods return
  `{ok,raid_id,raid_instance_id,participant_id,operations}`, where each entry
  is `{source_kind,custody_id,status,request,receipt,mutation_applied}`.
  Exact registration replay returns the persisted operation even after
  commit; a different payload for the same ID returns 409
  `LOOT_OPERATION_CONFLICT`. Registration does not itself transfer an item.
  After applying a validated committed receipt to the authoritative live
  inventory, POST `/v1/raids/{raidId}/participants/{participantId}/loot-operations/{operationId}/reconciled`
  with `{schema_version:1}` marks it applied and returns the same envelope.
  This marker is idempotent and does not replace recovery of the authoritative
  current inventory. The service SQLite database itself must survive restart;
  no player-authenticated discovery, cross-server production authority, or
  recovery from loss of the service database is provided. Corpse discovery
  without a known custody ID remains separate and unresolved. A registered
  pending claim can later be rejected by the custody authority (for example
  after a competing claim); pending does not assert that a claim will commit.
  Preserve the original operation and surface the conflict for review rather
  than synthesizing a replacement or treating it as a committed receipt.
- Civilian deaths create a durable security incident and activate account
  probation in the same transaction. The authenticated
  `GET /v1/profile/security-incidents` response includes `probation` with
  `status`, `consequence_id`, `effect`, source event/raid/raid-instance IDs, `started_at`,
  `recovery_condition: "SUCCESSFUL_EXTRACTION_IN_LATER_RAID"`, and clear
  raid/time fields. `effect` is `MISSION_ACCEPTANCE_SUSPENDED` while active and
  `NONE` when cleared. No prior incident is represented by `CLEARED`, `NONE`,
  and null source/consequence/clear fields. The built-in local mission provider
  denies acceptance, including retries, with HTTP 409
  `SECURITY_PROBATION_ACTIVE` while probation is active. Its synchronous
  acceptance runs while holding the same SQLite write lock as death recording,
  serializing the check with concurrent deaths. External mission providers,
  custom local death/security authorities, and dedicated mode fail closed with
  HTTP 503 `MISSION_ACCEPTANCE_ATOMIC_GATE_UNAVAILABLE`; no distributed atomic
  acceptance is claimed. Only a committed
  successful extraction in a different raid instance clears probation;
  extraction in the source raid, failed settlement, and process restart do not
  clear or lose the state. Dedicated deployments must provide durable
  `getSecurityProbation` and `getSecurityIncidents` reads backed by the same
  authority that commits civilian-death consequences and successful
  extraction settlement, as well as an integrated atomic acceptance authority
  before mission acceptance can be enabled.
- `POST /v1/raids/{raidId}/extractions` accepts
  `{schema_version:1,result,snapshot}` in local mode. The server bearer
  authenticates the local authoritative process; only a finalized
  `Extracted` result matching its versioned loot snapshot is accepted. The
  extraction idempotency key and unique raid/participant binding are persisted
  with retained items in one SQLite transaction. Existing equipped items in
  that raid's custody are restored by exact instance ID; unreturned equipped
  items are recorded as lost. New snapshot items are retained only when their
  provenance is bound to this raid. The response is returned only after commit
  and includes
  `{ok,settlement_id,replayed,retained_item_ids,lost_item_ids,retained_inventory}`.
  For previously persisted carried ammunition, local settlement accepts a
  lower positive quantity only when the catalog identifies the same item as
  ammunition and its instance, definition and original provenance match.
  The retained quantity and prior/retained/consumed quantities commit together;
  retries do not consume twice. Increases, changed provenance, partial
  non-ammunition stacks and unregistered items in catalog-backed raids fail
  closed. A completely omitted stack remains a lost item; its absence alone
  does not prove whether it was consumed or dropped.
  Dedicated settlement fails closed unless its trusted adapter explicitly
  declares `atomicAmmoConservation: true` and supplies equivalent transactional
  custody/quantity guarantees; the repository does not provide or verify a
  production adapter.

  **Limitation:** partial extraction settlement does not persist reloads,
  shots, or weapon magazines during the raid. Crash recovery can otherwise
  restore spent reserve ammunition or lose loaded rounds. Native composition
  must remain disabled until a durable magazine/operation authority and
  recovery integration exist; these extraction checks are not a substitute.
  Local admission and active-admission replay fail with HTTP 503
  `WEAPON_MAGAZINE_AUTHORITY_UNAVAILABLE` for weapon loadouts or unknown item
  categories. Current-inventory recovery, extraction, and terminal loss fail
  with that code when durable carried custody includes a weapon or an item
  whose category cannot be verified. Extraction checks all carried items,
  even items omitted from the submitted snapshot. The safe category allowlist
  is ammunition, utility, medical, salvage, and mission_record; unknown new
  categories and items with weapon metadata remain blocked. These are temporary
  fail-closed gates, not magazine persistence; weapon play is unavailable.
- `POST /v1/raids/{raidId}/extraction-status` is local-server-only and accepts
  the exact original extraction body. It returns `UNKNOWN` or a frozen
  `COMMITTED` receipt; mismatched payloads conflict. `UNKNOWN`, errors, and
  timeouts are not proof of non-commit and must not release a mutation fence.
- `POST /v1/raids/{raidId}/losses` accepts only a server-authored
  `{schema_version:1,result}` for `Killed`, `Abandoned`, or `Disconnected`.
  The result must match the canonical raid-result schema and its active
  admission's raid instance, participant, account, and character. In one
  SQLite transaction, local mode persists a stable-keyed terminal receipt,
  marks every item in that participant's raid custody (including claimed NPC
  loot) as lost, finalizes the admission, removes lost items from equipped
  slots, advances the profile revision when inventory changed, and writes the
  loss audit. The committed receipt includes
  `{state:"COMMITTED",outcome,loss_id,replayed,account_id,raid_instance_id,participant_id,lost_item_ids,retained_item_ids:[],retained_inventory}`.
  Exact retries return the stored receipt; a mismatched retry or any competing
  extraction/loss for the same raid participant is rejected. No loot snapshot
  is accepted for a loss.

Local extraction response `retained_inventory` is the complete current
`{account_id,revision,stash,slots,loadout_items,supported_slots}` projection, allowing the game to refresh
after a durable receipt. This loopback local-server trust is explicitly not an
anti-cheat claim. The actual game server must be the only caller holding the
server credential; never expose it to UI/client request code.
For already-owned loadout items, extraction reconciles by exact canonical
instance ID, definition and quantity, while preserving the original stored
provenance instead of requiring a round-trip of mutable transfer history.
New items still require provenance bound to the current raid.

Dedicated mode accepts only an explicit HTTPS server (`tls.key` and `tls.cert`
required) and injected `profileProvider`, a mission provider with both view and
acceptance authority, `admissionProvider`, `deathAuthority`,
`lootCustodyAuthority` (corpse and static-loot custody/claim methods, plus
`getLootOperation`, `getLootOperationForParticipant`, and
`getCurrentRaidInventory` for recovery),
`lossAuthority.recordRaidLoss`, `resultAttestor`, and `settlementService`.
`admissionProvider.checkExtractionBinding`
must independently confirm the active raid/server/participant binding;
`resultAttestor.verify` must independently attest the exact result and snapshot
digests; then `settlementService.settleExtractedRaid` must atomically reconcile
loadout custody, persist extracted items, and return a committed receipt with
lost item IDs. The existing generic `settleRaidCoreResult` does not reconcile
previously-owned loadout items and is not sufficient for this endpoint. The API
reads back the settlement and player profile and verifies every extracted item
before returning the complete `retained_inventory`. Missing, invalid, or
unavailable authority fails closed. Production wiring, live identity,
admission/matchmaking, mission provider, result-attestation keys, TLS
certificate management, service deployment and multi-instance storage are not
supplied by this package.

The client-side Core bridge may read `PROXIMA_DEDICATED_SERVER_TOKEN` from its
approved secret-system handoff, but this package does not read or mint that
secret. A dedicated-server `authenticator` must be explicitly constructed in
`dedicated-server` mode by deployment composition and validate the credential
against the server identity authority. Never configure a local authenticator
or local token for dedicated mode.

## Persistence

Local SQLite uses `WAL`, `synchronous=FULL`, `BEGIN IMMEDIATE`, unique
idempotency keys, exact raid/participant binding checks, and schema/application
markers. Loadout updates, mission evidence outbox events, NPC death receipts,
civilian incident/probation records, corpse custody and claim operations, and extraction
loot and terminal loss outcomes are durable across process restart. An extracted item, its settlement receipt, profile revision change and
audit record commit atomically. Equipped item custody, extracted return and
loss of omitted raid items are reconciled without duplicating item instances.
Duplicate identical extraction requests replay
the original receipt; a conflicting payload, reused item instance, unadmitted
participant or stale loadout revision is rejected.

Quest progress is stored beside the player database in
`${PROXIMA_LOCAL_DATABASE_PATH}.missions.sqlite` by the existing local
progression adapter. The player-store outbox and progression transaction are
separate SQLite files; idempotent retry handles a crash between progression
commit and outbox acknowledgement, but this is not a distributed production
transaction.

This local store is single-player local authority; it is not a
production database, distributed transaction, anti-tamper store or backup
system. It starts with an empty stash; no test fixture, seed item, or mock
mission is shipped as a runtime dependency.

No approved starter equipment definitions, supported loadout slots, item
catalog, or onboarding grant content currently exists in the Unreal runtime.
Consequently, this package does not seed per-launch items or claim that a new
account can yet equip a starter item. A one-time onboarding grant requires
approved item/slot content plus matching game-runtime validation before it can
be safely enabled.

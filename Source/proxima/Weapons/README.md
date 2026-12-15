# Native weapon ammunition authority boundary

`ProximaWeaponAmmoAuthority` is a fail-closed native protocol helper for the
local-listen-server service contract. It validates the exact ammo snapshot
identity and structure, constructs bounded `RELOAD`/`FIRE` request bodies from
authoritative magazine and reserve preimages, and constructs a projection
acknowledgement only when the exact operation remains pending in a fresh
service snapshot. It does not perform HTTP, hold credentials, mutate Inventory,
or claim that a request committed.

The server API contract currently implemented by `services/game-api` is:

1. `GET /v1/raids/{raidId}/participants/{participantId}/ammo-snapshot?raid_instance_id={raidInstanceId}`
   returns `{ ok, snapshot, snapshot_digest }`. The snapshot binds account,
   character, participant, raid instance, service lease epoch, custody
   revision, inventory items, magazine revisions, pending effects, pending
   loot operations, and pending ammo projections.
   The per-item `raid_instance_id` is the item's origin/provenance identity;
   current raid custody is established by the authenticated snapshot scope,
   not by requiring that field to equal the active raid instance.
2. `POST .../ammo-operations` submits an idempotent operation with the
   service's exact schema: `schema_version`, `operation_id`,
   `raid_instance_id`, `participant_id`, `weapon_instance_id`, `lease_epoch`,
   `expected_custody_revision`, `expected_magazine_revision`, `kind`,
   `rounds`, `debits`, and `effect`. The service atomically records the
   operation and returns a committed or terminally rejected result with a new
   snapshot and `payload_digest`. Exact retries must reuse the exact request
   and operation ID.
3. Before another operation, the native projection must apply the returned
   snapshot transactionally to the participant inventory and weapon, obtain a
   fresh matching snapshot, then `POST
   .../ammo-operations/{operationId}/projection-ack` with the operation ID,
   payload digest, current custody revision, and current snapshot digest.
   The acknowledgement is an explicit handoff, not proof that local state was
   already projected.
4. A `FIRE` operation leaves a pending effect. The ammo service exposes an
   effect-completion endpoint, but requires verification by a trusted durable
   combat receiver, which is not yet configured. This helper does not resolve
   shot effects or enable firing.

`snapshot_digest` is an opaque service digest, not a signature; callers must
use the authenticated service transport and echo the exact digest for the
snapshot they actually projected. These request builders do not replace a
durable native write-ahead/recovery path, service receipt decoder, admission
gate, inventory transaction, or shot-effect outbox.

## Local magazine projection

`UProximaWeaponComponent` now has server-game-thread-only local magazine
projection methods. This is not a service receipt verifier, a joint Inventory
transaction, or a durable recovery mechanism. In particular, the public
snapshot structures and their opaque digests are not authentication.

1. A trusted coordinator first authenticates admission, lease, catalog and
   the complete current service snapshot, and verifies that the **already
   configured** weapon's visible loaded count equals the service magazine.
   `BindMagazineProjectionBaselineOnServer(Snapshot, Reason)` binds that
   preimage, exact snapshot identity/digest and magazine revision once. It
   does not initialize an unconfigured weapon or bypass `ConfigureWeapon`'s
   existing durable-authority gate. Initial admission projection still needs
   a separately designed joint initialization path. Binding fences new
   fire/reload requests with `MagazineProjectionPending` without storing a
   terminal request result; prior recorded request replays retain their
   original result. It also captures the weapon sequence and preparation
   fails if that sequence changes. `DisableWeapon` remains permitted and
   prevents subsequent commit/publication.
2. Before submission the coordinator must acquire Inventory's mutation
   fence and verify its complete original preimage against the authenticated
   service snapshot and admission/catalog/current lease. It must durably
   journal that preimage and the exact operation request, bind those exact
   request bytes to the Inventory fence, and mark the fence submitted before
   dispatch. Weapon actions remain blocked. After authenticating an exact
   committed receipt, `PrepareMagazineProjectionOnServer(Operation, Before,
   After, Reason)` checks the bound preimage and lease, selected weapon
   identity, sequential custody/magazine revisions, bounded rounds and the
   pending operation/effect. It does **not** validate the receipt, request,
   item conservation, other magazines, latest lease or Inventory fence. Pair
   it with Inventory's matching `PrepareAmmoProjectionOnServer` and the
   coordinator's own strict request/receipt verification. Only committed
   reloads and one-round fires are supported; rejections are not projected.
3. `CommitMagazineProjectionOnServer` **stages** the selected magazine
   postimage privately; it does not apply or publish it. `GetLoadedAmmo` and
   the replicated `LoadedAmmo` remain the old value. Exact commit replay is
   harmless; `InspectStagedMagazineProjectionOnServer` exposes the staged
   postimage only to trusted server C++. It is never evidence for a service
   acknowledgement. `RollbackMagazineProjectionOnServer` before
   publication discards the local staged postimage and is replay-safe. It
   never reverses the service commit; a rolled-back operation remains fenced
   and requires recovery. Disabling the weapon blocks commit/publication but
   still permits rollback.
4. `PublishMagazineProjectionOnServer` explicitly copies the committed
   postimage into `LoadedAmmo` and requests replication, only after the
   coordinator has verified the Inventory postimage under its fence.
   Publication is idempotent and terminal: a published local magazine cannot
   be rolled back, and the operation fence remains held. The method is a
   trusted server-only primitive, not a proof that Inventory was committed.
   It does not check the Inventory component or prevent it from publishing
   first. Inventory currently changes container data during its own commit;
   its notification batch alone is not a cross-component visibility or
   replication barrier. Inventory's `CopyAppliedAmmoProjectionItemsOnServer`
   can copy the intact, fenced applied postimage for a trusted coordinator to
   compare with a fresh authenticated service snapshot; that local copy is
   not proof of service authority or joint atomicity.
   `InspectPublishedMagazineProjectionOnServer` reads the actual local
   `LoadedAmmo` and magazine revision only after publication and checks
   weapon state and sequence; it also is not proof of service authority or
   joint atomicity. Inventory's opt-in `ReadCoherentAmmoProjectionOnServer`
   verifies and copies both local postimages against its retained expected
   snapshot; it neither authenticates that snapshot nor fences other readers
   or replication. The coordinator must revalidate the current service lease
   and receipt and compare both actual postimages against a fresh
   authenticated service snapshot before considering an acknowledgement.
   The suggested local order is to hold an Inventory notification batch and
   an external no-reentrancy/visibility barrier, stage the magazine, commit
   Inventory, then publish the magazine. Before successful publication,
   failures require attempting both local rollbacks; a failed rollback,
   actor destruction, or an already-published magazine remains unresolved.
   Inventory rollback may itself generate deferred notifications; those
   notifications never establish transaction success.

   The two components are **not yet atomic** to server observers or clients.
   The notification batch does not block direct reads or replication, and
   Inventory commit schedules replication. No gameplay publication or
   acknowledgement is safe until the owners provide and verify a real joint
   barrier, fresh authenticated postimages, durable recovery and crash-safe
   fence finalization.

Both fence and replay state are process-local. There is intentionally no
fence-release API. Published/rolled-back operations cannot be reused for a
new operation and must not be interpreted as durable recovery evidence.
`Proxima.Weapons.MagazineProjection` is source automation only; it has not
been compiled or run.

## Integration still required outside Weapons

- **Core:** integrate the server-credential ammo transport and durable
  operation recovery with Raid and Inventory. Do not send the local-server
  credential from a client.
- **Raid:** obtain and validate the fenced ammo snapshot before composing the
  participant, compare its raid/participant/account/character/weapon identity
  with the authenticated admission and catalog, and keep the existing
  admission/active-raid gates closed until its full initial projection is
  verified. Resume must discover/reconcile unresolved operations before
  allowing gameplay.
- **Inventory/Raid:** coordinate the existing local inventory and magazine
  prepare/commit/rollback primitives with a genuine cross-component
  observer/replication barrier. Verify the complete postimages together,
  acknowledge the exact fresh service snapshot, persist the acknowledgement
  and define crash-safe fence release/reacquisition. Client replication of
  separate components is not inherently atomic.
- **Combat/Ballistics and service owner:** supply a trusted durable receiver
  that validates and recovers authoritative shot effects and target health.
  Until that contract is integrated, firing and extraction must continue to
  fail closed on unresolved effects.
- **Service operations:** these routes currently require `local_listen_server`;
  there is no dedicated-server ammo authority contract yet. Define server
  custody ownership, leases, durable effect resolution, and cross-server
  recovery before representing the system as production-ready.

`ProximaWeaponComponent::HasDurableAmmoAuthority()` remains false and the
current weapon request handlers remain fail-closed. The new helper is not
integrated into Raid and does not unblock admission, firing, extraction, or any
other safety gate.

The automation source `ProximaWeaponAmmoAuthorityTests.cpp` covers snapshot
identity, bounded multi-stack reload construction, fire request construction,
projection acknowledgement requirements, and unresolved-operation blocking.
No Unreal compilation or automation was run, per the repository build
prohibition.

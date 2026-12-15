# Inventory ammo projection boundary

The server-game-thread methods on `UProximaInventoryComponent` are a
**local inventory-only** prepare/commit/rollback primitive, not a complete
ammo transaction or a replacement for the existing raid and weapon gates.
Nothing invokes them yet. They do not authenticate a snapshot, verify a
service receipt or request, persist anything, update a magazine, acknowledge
the service, or authorize a shot.

## Contract

1. The trusted coordinator obtains an authenticated, current, fenced service
   snapshot and strictly validates it against raid admission, account,
   character, participant, weapon, catalog, and the active service lease.
   The coordinator must bind that exact snapshot, custody and magazine
   revisions, operation ID and payload to durable recovery state. In
   particular, the opaque snapshot digest is **not** a signature, and the
   public `FSnapshot` structure is not an authentication capability.
2. `BeginInventoryMutationFenceOnServer(OperationId, Preimage, Reason)` takes
   the complete carried preimage; exact retries return that original preimage,
   even after local projection. Compare it with the authenticated snapshot.
   The fence inspection flag named `bOutPreimageIntact` instead verifies the
   latest local checkpoint, which may be the applied postimage; it is not an
   assertion that the original preimage is still installed.
   Persist the exact request and preimage before dispatch; call
   `BindInventoryMutationFenceRequestOnServer` with those exact bytes and
   `MarkInventoryMutationFenceSubmittedOnServer` before submission. The
   in-memory fence/request bytes are not a durable journal.
3. After a strictly decoded **committed** receipt, verify its operation,
   payload digest, request and the returned snapshot against the durable
   journal and authenticated service. Call
   `PrepareAmmoProjectionOnServer(OperationId, Before, After,
   WeaponInstanceId, Reason)`. It validates participant/raid, equal lease and
   account/character identities between snapshots, sequential custody and
   magazine revisions, the pending operation, complete item preimage, and
   conservation of a reload or one-round fire. Non-ammo items and other
   magazines must not change. It stages inventory only; an exact prepare
   retry succeeds while the same intact fence remains prepared, and a
   conflicting retry fails. It does not check the bound request bytes or
   independently establish the freshest lease/revisions: the coordinator
   must do so.
   Terminally rejected operations and initial snapshot projection are not
   implemented by this primitive.
4. With a separately acquired weapon fence and a coordinator-controlled
   observer/replication barrier, call `CommitAmmoProjectionOnServer`.
   It preflights every affected container, then applies all stack changes
   without callbacks between them and increments each affected container
   revision once. It preserves surviving item metadata. A duplicate commit
   for this still-fenced operation succeeds only after verifying the applied
   inventory remains intact. A fire normally has no inventory changes; that
   success means its inventory postimage was verified, **not** that the
   magazine or shot was applied. A surrounding
   `FProximaInventoryNotificationBatch` defers inventory callbacks; it alone
   does not prevent replication or external weapon observation. Once applied,
   `CopyAppliedAmmoProjectionItemsOnServer(OperationId, OutItems, Reason)`
   copies the complete current carried postimage under the intact submitted
   fence. It fails before commit, after rollback, during a local transition,
   or for a different operation. A successful read is not proof of a service
   snapshot, weapon state, current lease or durable outcome; the coordinator
   must compare it with a fresh authenticated service snapshot.
5. If coordination fails, `RollbackAmmoProjectionOnServer` restores the
   preimage while still fenced, with fresh monotonic container revisions.
   Repeated rollback is idempotent and a rolled-back plan cannot be committed
   again. Rollback never undoes a service commit or weapon state; it leaves
   the operation unresolved. If the fence/preimage is damaged or revisions
   are exhausted it fails closed. Commit reserves one revision for rollback,
   but an external coordinator must still handle actor destruction and crashes.

Both commit and rollback leave the submitted fence held. There is deliberately
**no submitted-fence release/finalize API**: independently releasing it after
a local update or an acknowledgement would permit stale custody writes. A
future cross-owner protocol must durably establish the latest lease, reconcile
weapon and inventory together, acknowledge the exact fresh service snapshot,
and define crash-safe recovery and fence release. The current fence and replay
state are process-local and cannot survive actor replacement or restart.
Until that protocol exists this is not usable for normal repeated gameplay.
The inventory fence also requires native carried items to have the current
raid ID, whereas service item `raid_instance_id` is origin provenance. No
conversion between those meanings is performed here.

## Proposed joint weapon ordering

The Weapons owner exposes `BindMagazineProjectionBaselineOnServer`,
`PrepareMagazineProjectionOnServer`, `CommitMagazineProjectionOnServer`,
`RollbackMagazineProjectionOnServer`, `PublishMagazineProjectionOnServer`,
`InspectStagedMagazineProjectionOnServer`, and
`InspectPublishedMagazineProjectionOnServer`. The weapon commit stages its
postimage; it does **not** change `LoadedAmmo`. Staged inspection is not
evidence that the magazine was applied; published inspection reads actual
`LoadedAmmo` and revision after integrity checks.

A future coordinator must authenticate and journal both service snapshots,
request and receipt, then prepare both components. Under a shared
observer/replication barrier and an outer `FProximaInventoryNotificationBatch`,
it would stage the weapon, commit Inventory, publish the weapon, and compare
`InspectPublishedMagazineProjectionOnServer` and
`CopyAppliedAmmoProjectionItemsOnServer` against a fresh authenticated service
snapshot. Before weapon publication, failure
requires rollback of both sides while keeping their submitted fences held.
Inventory rollback advances revisions and may still deliver a deferred
notification of the restored state; that notification is not a success signal.
Weapon publication is terminal and is not rollbackable.

`ReadCoherentAmmoProjectionOnServer(OperationId, ExpectedSnapshot, Weapon,
OutView, Reason)` supplies a **server-local, point-in-time** pair only when
Inventory is applied under the intact submitted fence, the same owner's
matching weapon is actually published, and both item quantities and magazine
rounds/revision match the exact snapshot staged by prepare. The snapshot
identity, digest, entries and their order must match exactly; a later changed
snapshot fails rather than being reconciled by this method. Outputs are reset
on failure. Callers must authenticate the snapshot, receipt and current lease
separately. The weapon helper's snapshot item DTO omits origin/provenance;
this reader does not authenticate that metadata. This is a safe *opt-in read*,
not a visibility barrier for existing readers or a replicated composite.

`InspectAmmoProjectionPhaseOnServer` reports Prepared, Applied or RolledBack
only while the local fence and checkpoint are intact. An exact repeated
prepare, commit or rollback can help reconcile interrupted callers in the
same process. These are recovery hints, not a durable journal or proof of the
service outcome; a lost actor, server restart, failed rollback or stale lease
must remain blocked for external recovery.

**No shared observer or replication barrier is implemented.** The inventory
batch only defers delegates; direct `GetItems()` readers and replication are
not fenced, and `ForceNetUpdate` is scheduled during Inventory commit.
Publication failure, destruction, lease loss or crash can leave an unresolved
operation. The ordering above is not a cross-component atomicity guarantee.
Do not acknowledge projections or enable gameplay using these primitives
until the barrier, durable recovery, fresh lease/receipt verification and safe
fence finalization are implemented and verified.

## Director integration requirements

Keep `bServiceWeaponStateVerified` false, including on admission, resume,
lease loss, uncertain operation or effect, and extraction, until **all** of
the following are actually implemented and verified:

* **Core/Raid:** authenticated server-only ammo snapshot and operation
  discovery/receipt decoding; bind raid ID, raid-instance ID, participant,
  account, character, weapon instance/definition, ammo definition/capacity,
  current lease epoch, custody and magazine revisions and snapshot digest to
  the admitted principal. Compare the entire carried inventory, not merely
  the ammo stacks. Establish durable ordering and reject stale callbacks,
  stale snapshots, and superseded server leases. An opaque digest is not
  authentication.
* **Weapons/Inventory/Raid:** implement initial snapshot projection and a
  joint weapon-magazine plus inventory prepare/commit/rollback and visibility
  fence. For each committed operation, compare the exact journaled request,
  operation ID, payload digest, and result, call the inventory methods above,
  update and verify the corresponding magazine revision and rounds, and
  publish neither side until both succeed. Obtain a fresh authenticated
  snapshot, confirm both native postimages, then build and send
  `BuildProjectionAcknowledgement` with its exact digest/revision. Persist
  acknowledgement and define safe fence release/reacquisition. If either side
  or acknowledgement is uncertain, block and recover, not report completion.
* **Core/service/combat:** durably journal requests, results, native
  projection and effect state; discover and reconcile operations and pending
  effects on restart or server replacement. The current local service has a
  server-authenticated `effect-completion` route requiring
  `schema_version`, `operation_id`, `effect_id`, `raid_instance_id`,
  `participant_id`, `lease_epoch`, and `payload_digest`, and verifies an
  independent combat receiver's committed proof. A route or an ammo receipt
  alone is not proof of durable damage; a real idempotent receiver, native
  integration, verified completion and cross-server recovery are required
  before a shot can reach Ballistics or extraction can proceed.
* **Service operations:** enforce current lease fencing for all mutation and
  recovery paths and establish durable cross-server custody/operation
  ownership. Local-listen-server routes do not establish dedicated-server
  authority. Lease expiry, failed authentication or ambiguous persistence
  closes the gate again.

Automation source covers a multistack reload, mutation/revision checks, stale
and mismatched snapshots, commit replay, rollback, and retained fences. No
Unreal compilation, automation, editor, or runtime validation has been run.

## Proposed medical reservation and receipt boundary

There is no atomic cross-component magazine transaction API, so the joint
coordinator above remains blocked. Inventory now also offers a separate
**server-only, local** medical reservation and receipt projection. This is a
proposed integration contract, not an existing medical service API or a
complete medical transaction. No medical gameplay is enabled by it.

Medical effect amounts and timing may be provisionally designed from the
original game requirements; unspecified numeric tuning alone is not a
blocker. Provisional values do not establish trusted consumption receipts or
durable health.

`FProximaInventoryMedicalOperation` binds action and reservation IDs, service
raid ID and raid instance, participant/account/character, item instance and
definition, effect definition/version, recovery and duration, expected item
quantity, current lease epoch, expected custody revision and pre-snapshot
digest. It consumes exactly one unit. The trusted caller must validate service
raid ID, account, character, immutable content/effect and snapshot against
authenticated admission: Inventory itself only knows the local raid-instance
and bound participant. The pre-snapshot must include the complete carried
preimage and be from the currently fenced authority. The digest is opaque,
not proof. Action and reservation IDs must be distinct; consumed/cancelled IDs
are remembered only for this component's lifetime. Native item raid
provenance limitations above also apply.

1. Install once with `SetMedicalReceiptVerifierOnServer(Verifier)`. The
   synchronous `FProximaInventoryMedicalReceiptVerifier` receives the
   `FProximaInventoryMedicalReceipt` **and the exact bound request bytes**.
   The trusted adapter must independently validate a durable service commit,
   immutable receipt ID, every operation/effect field, exact request and
   payload digest, current lease, sequential custody revision, and the
   complete authenticated post-snapshot/digest, including exactly one unit
   consumed and no other changes. It must fail closed on stale lease,
   unavailable service/recovery, ambiguous outcome or unverifiable data. A
   client flag, a locally generated ID, or this callback alone is not proof.
   Verification runs on the game thread, may be re-entered, and must not
   mutate inventory. It is called again on receipt replay/verification.
2. `ReserveMedicalItemOnServer(Operation, Reason)` checks local identity and
   exact stack preimage and acquires the existing exclusive all-inventory
   mutation fence under `ReservationId`. Exact reserve replay succeeds only
   while the intact reservation remains current. Use
   `IsMedicalReservationCurrentOnServer(Operation)` to implement the
   reservation portion of Medical's `FProximaVerifyMedicalReservation`,
   **after** matching every `FProximaMedicalRequest` and
   `FProximaMedicalEffect` field to the trusted operation. A reservation is
   not a service receipt and it blocks unrelated inventory operations.
3. Before dispatch, durably journal the operation and exact service request.
   `MarkMedicalConsumptionSubmittedOnServer(Operation, ExactRequestBytes,
   Reason)` binds the bytes and marks the existing fence submitted. It is
   idempotent only for the same bytes. An unsubmitted reservation may be
   released with `CancelUnsubmittedMedicalReservationOnServer(Operation,
   Reason)`; once submitted, local cancellation or refund is forbidden.
4. `ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason)` independently
   calls the configured trusted verifier, rechecks the fence, and atomically
   removes one unit locally (removing an empty stack). It preserves metadata,
   advances the affected container revision once, and publishes only after
   the local mutation. Exact replays reverify the authority and never consume
   twice. `IsMedicalConsumptionReceiptCurrentOnServer(Receipt)` succeeds
   only after that local mutation and fresh verifier approval; use it for the
   matching Medical `FProximaVerifyMedicalCommit` after matching the request,
   effect and receipt ID. A forged or conflicting receipt cannot be accepted
   merely by echoing its ID.

Both operation and receipt ledgers, captured preimages and fences are
process-local. A submitted fence is deliberately never released here, even
after a verified receipt. This local projection is **not atomic with health**:
damage/interruption, failed healing, process loss, actor replacement or
authority loss can leave consumption without healing. Nor does it implement
service reservation, durable idempotency, durable health, refunds, receipt
discovery or cross-server recovery. The service and Medical/Combat owners
must jointly define and implement a durable consumption-plus-health
transaction or recoverable saga and safe fence finalization before enabling
the delegates for gameplay. The in-memory callback and IDs do not satisfy that
requirement. `Proxima.Inventory.Medical.ReservationAndReceipt` is source
automation only, as is `Proxima.Inventory.Medical.LastUnit`; neither has been
run or compiled. If a separate caller bypasses the medical cancellation API
and cancels its underlying unsubmitted fence directly, the medical state
cannot be reconciled here and fails closed.

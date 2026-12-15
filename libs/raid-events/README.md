# Shipboard raid events: offline foundation

This server-side Node library schedules three **provisional, informational**
shipboard event windows, one per existing raid map. They are original gameplay
proposals, not established lore, and do not change pressure, transit, filters,
AI, extraction, inventory, progression, or rewards. The separate content file
is pinned to the first-playable gameplay catalog. Unknown content fields,
including effect and reward fields, are rejected.

Run `node --test libs\raid-events\test\*.test.js` from the repository
root with Node 26+. No Unreal build or editor is involved.

## Scheduling and recovery

`RaidEventScheduler` accepts a SQLite filename, parsed event document and the
already validated gameplay catalog. `create(raidId, mapId)` idempotently binds a
nonzero lowercase 32-digit raid ID to a map and the complete normalized
catalog digest. Event starts use SHA-256 of the event catalog identity, revision,
raid ID and event ID, independently per event. Time is integer elapsed
milliseconds, not wall time. The server calls
`advance(raidId, elapsedMs, expectedRevision)` with its recovered authoritative
raid clock; SQLite serializes the read/check/write transaction. Clock regression,
stale revision, invalid state and catalog mismatch fail closed. Same-time
retry at the current revision is a no-op; after an uncertain commit, read
`snapshot` and reconcile before retrying. `create` on an existing matching raid
returns its persisted state, never resets it. Keep old catalog revisions
available for active raid recovery; changing even one content byte in the
normalized revision without a migration makes recovery fail closed.

The current state is a projection: upcoming, warning, active, complete, with
warning and start inclusive and end exclusive. A large clock advance moves the
projection directly to the current phase, but records each crossed transition
in the same SQLite transaction as the clock update and a pending delivery
record. `history(raidId)` returns these bounded, ordered records after restart;
their stable identity is the raid, event and phase. Reconciliation may replace
client presentation from the latest snapshot; a presentation or transition
receipt is not proof of a world effect. Deterministic
scheduling is not cryptographic fairness, an anti-cheat primitive, or an
approved balance model.

## Durable delivery boundary

`deliveryStatus(raidId)` returns pending and acknowledged transitions in
scheduled order. `deliverNext(raidId, adapter)` refuses a missing adapter;
there is no default receiver and **no gameplay receiver is currently wired**.
The host must inject trusted `execute(binding)` and independently authenticated
`verifyCommitted(binding, response)` methods. The response itself is not a
receipt. The verifier must consult or authenticate the actual receiver's
durable record; accepting a client claim or fabricating a proof is unsafe.

The binding has ordered fields `schema_version`, `raid_id`, `map_id`,
`catalog_hash`, `event_id`, `phase`, `at_ms`, `transition_id`. The transition
ID is SHA-256 lowercase hex of UTF-8 `JSON.stringify` of the preceding fields
in that order. New verified proofs must contain exactly `schema_version:2`,
`status:"COMMITTED"`, `transition_id`, `binding_digest` (SHA-256 of UTF-8
`JSON.stringify(binding)`), `commit_id` (lowercase stable identifier), and
`commit_digest` (64 lowercase hex characters), and
`purpose:"TRANSITION_DELIVERY_ONLY"`. Version 1 receipts already stored before
this change remain readable as legacy delivery receipts; new version 1 proofs
are rejected. Neither version proves a gameplay effect. A digest's syntax is not
authentication: the verifier must establish the actual commit and bind its
payload and result. Commit IDs cannot be reused for another transition.

Receipts are stored transactionally only after verification and can be read
back using `deliveryReceipt(raidId, transitionId)`. Exceptions,
unavailable dependencies or mismatched proofs leave delivery pending; a lost
response is retried using the same transition ID. Multiple hosts may retry the
same head concurrently, so the real receiver must atomically deduplicate the
binding with its own mutation and return the same durable receipt. This
library cannot make a remote world mutation and its own acknowledgement
atomic. Transition delivery is at-least-once, not exactly-once effect
execution. Tests use a simulated SQLite receiver, not an actual game receiver.
If the clock advances while an unacknowledged delivery is in flight, its
receipt is not recorded on that attempt. A later retry can still deliver an
old transition: this check is not a clock, lease, expiry, or gameplay-effect
fence, and cannot undo a receiver mutation already made.

On first `create` or `advance` for an older schedule, previously recorded
informational transitions are marked `HISTORICAL`, never delivered. A missing
or mismatched journal row after that upgrade fails closed. This deliberately
does not retroactively execute an event.

The provisional timing controls are the per-event start range, warning
duration, and active duration in the content file. The catalog accepts at most
128 events and therefore at most 384 transitions per raid; no frame-time,
bandwidth, latency, or player-count budget has been measured. The library
returns future schedule details to its trusted caller; a network adapter must
filter those details instead of revealing them to clients before intended.
Clients cannot supply authoritative event outcomes, damage, loot or progress.

## Local clock and world-state ports

`src/local-authority.js` contains a separate, local SQLite authority. It is
not wired into the scheduler, game API, native world, or startup. A privileged
launcher may call `issueEventLocalLease(absolutePath)` to generate a random
credential and monotonically increasing local epoch, or
`revokeEventLocalLease(absolutePath, session)` to revoke it. Every authority
operation verifies that lease inside a SQLite `BEGIN IMMEDIATE` transaction.
Lease rotation or revocation freezes every non-stopped raid at its last
durable checkpoint and changes it to `RECOVERY_REQUIRED`. No credential or
issuer operation belongs in a client. SQLite uses `synchronous=FULL`; preserve
the database and restrict file access. This is a separate lease, **not** the
game API's existing `local_session_lease`. Losing or rolling back this database
can roll back its epoch; an independent non-rollbackable high-water authority
and an authenticated binding to the existing lease are needed for production
or multi-host fencing.

The constructor requires the lease and trusted in-process gate functions.
Missing or rejecting gates fail closed. `admission` must verify the exact
raid-instance GUID, map, admission ID and event catalog digest against the
committed admission; `raidActive`, `raidCanPause` and `raidStopped` must
validate lifecycle and server authority at the operation boundary.
`createRaid` pins that identity and starts paused. `startClock`,
`checkpointClock` and `stopClock` use optimistic revisions and a process-owned
monotonic clock (`process.hrtime.bigint()` by default), never a client
timestamp. `clock()` reads the **last durable checkpoint**, not an implicit
current sample. Pause checkpoints and excludes paused time; stopping requires
all event overlays cleared and all projections resolved. The monotonic source
injection exists for trusted embedding and tests only.

A process restart cannot reuse the previous process's monotonic anchor. The
launcher must issue a new lease; recovery never guesses elapsed wall time.
`recoverClock` leaves elapsed time at its last committed checkpoint and requires
the `recovery` gate to verify the **complete** provided target snapshot and all
other raid recovery gates against the reconstructed world. Pending projections
block recovery. The interval after the last checkpoint is not reconstructed;
the integrating raid owner must explicitly approve this freeze policy and
prove that world and clock are mutually consistent. If that cannot be proven,
the raid remains blocked. Database snapshots are not a substitute for recovered
native health, inventories, NPC identity, death/corpse custody, or admission.

`registerTarget` requires a trusted `worldBinding` verifier. Its only supported
type is a **logical event-owned door-lock overlay**, initialized false; it is
not a native door binding. A future native projection must combine this overlay
with all other lock owners, never blindly unlock a door, and prove a complete,
exclusive binding. The map owner confirms that proposed layout tags are not
validated mounted actors. There are no approved native target bindings today.
The `effect` gate must independently authorize the exact command, catalog,
target, time window, current admission and lease from a real scheduler and
policy; no such production gate exists. Rewards, damage, NPC spawns and arbitrary
effect fields are rejected.

`submitEffect` uses a locally sampled monotonic clock, checks the authored
window and expected target revision, then atomically writes a new **desired**
overlay revision and a pending command. It does not claim that a door changed.
Its exact request fields, in canonical digest order, are `command_id`,
`raid_id`, `target_id`, `event_id`, `locked`, `expected_world_revision`,
`not_before_ms`, and `expires_ms`. Command and raid IDs are nonzero lowercase
32-hex GUIDs; target and event IDs are stable lowercase identifiers. Expiry is
exclusive, and the trusted policy must derive the window and desired overlay
from authorized content, not accept a player's choice.
Commands are idempotent by immutable request and conflict on key reuse. A
pending command blocks additional commands and starting/advancing the raid;
pause is still possible. `confirmProjection` reads the exact pending request
and invokes the independently trusted `projection` verifier, not a caller
supplied receipt. The verifier must authenticate a durable receiver commit
that atomically applied the matching native projection, prove its recovery
state and applied time against the trusted clock and lease, and bind the full
request. Its proof has exactly `raid_id`, `map_id`, `admission_id`,
`catalog_hash`, `command_id`, `target_id`, `world_revision`, `locked`,
`request_digest` (SHA-256 of UTF-8 `JSON.stringify(request)` in the documented
command field order), `accepted_elapsed_ms`, `applied_elapsed_ms`, `receipt_id`
`accepted_lease_epoch`, `projection_lease_epoch`, and `projection_digest`.
The verifier must prove the projection epoch was active at the actual mutation;
checking that an epoch was issued is not enough. The receipt ID and digest must identify and authenticate the
actual receiver commit, not merely have valid syntax. The port verifies those
bindings, time window, and revision before storing a durable
`WORLD_PROJECTION_CONFIRMED` receipt. The proof is historical, not a guarantee
that the target has not subsequently changed. On recovery a proof whose applied
time exceeds the last durable clock checkpoint is rejected; it needs separate
trusted reconciliation, not an inferred timestamp.
There is currently no safe cancellation or negative-receipt protocol for a
pending command: an absent or unverifiable projection stays blocked.

The scheduler delivery receipt is deliberately a different
`TRANSITION_DELIVERY_ONLY` contract; it cannot confirm world projection.
Scheduler, event clock, player admission and world projection are not currently
one atomic transaction. A production integration must fence and coordinate
their transactions, independently verify receipts and reconstruct world state
before resuming. Callback execution is synchronous inside the local database
transaction: adapters must be trusted, bounded and avoid reentrancy. Tests use
a separate **simulated** durable SQLite projection store, not native gameplay.
Director approval of provisional tuning does not validate any actor, port,
native projection, or recovery integration.

## Integration gates and limitations

This package is not exposed by HTTP and is not wired to Unreal or raid startup.
The scheduler itself is a trusted in-process component, not authentication,
admission, server fencing, or an authoritative raid clock. The local authority
above is isolated and does not provide these integrations. A future host must authenticate
the server, fence its lease, bind raid/map/catalog to committed admission, wait
for all existing inventory, weapon, health, world and NPC recovery gates, and
persist and recover the same monotonic raid clock before it calls this library.
Pause/stop and server-failover clock semantics require a raid-owner decision.
The host must prevent advancing stopped raids, control reads and interest
management, and never trust player-supplied time or revision. This SQLite
database is a local foundation, not a distributed authority or an atomic
transaction with raid lifecycle or other systems.

**Gameplay execution is blocked.** Native doors can mutate server state but
have no durable idempotent event receiver or authenticated commit receipt;
health is not durably recovered. The local combat receipt hook is not an event
receiver and has no configured production implementation. The local mission
provider explicitly rejects entitlement verification. None can safely be
repurposed as an event reward authority. No reward or effect fields are
accepted in the event catalog, and the delivery API authorizes no reward.
The map owner confirms there are no validated mounted map bindings or live
stable door IDs. Proposed layout door names and tags are not runtime bindings.
The current native raid game state has no recoverable trusted raid clock. No
native event receiver or door effect has been enabled on this basis.

Before any effect adapter is enabled, the raid owner must approve a specific
effect and target binding, validate active admission and a fenced server lease
at the receiving authority, define authoritative clock/expiry and safe
out-of-order, missed-window, pause, stop and rollback behavior, atomically
commit the real effect with its idempotency receipt, and independently verify
that receipt. A late transition must not recreate an expired hazard or undo
another system's state. Pending effects must participate in raid recovery and
settlement gates. Rewards additionally require an independently authenticated
eligibility and entitlement authority with its own durable custody receipt;
the transition itself does not authorize them. The current code cannot enforce
these cross-service conditions or fence an asynchronous callback, so it must
not be wired to actual gameplay or accept an adapter from a player.

The current native composition explicitly blocks unavailable weapon custody
and resumed health recovery; this component does not bypass those gates. No
native build, multiplayer runtime, performance, security, or scale verification
has been performed. Three informational events are not the 50+ authored
dynamic events requested by the original prompt and do not make the game beta-ready.

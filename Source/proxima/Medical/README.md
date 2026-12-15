# Native medical recovery boundary

This is server-only source, not a player-facing integration. It is not wired to
a player, RPC, UI, inventory, raid lifecycle, or service. It has not been
compiled or run in Unreal. The user's broader beta direction requires medical;
the first-raid deferral in `docs/design/MEDICAL_FOUNDATION.md` is an earlier
proposal, not a basis for omitting beta medical. The rest of that document and
`libs/medical` describe injury treatment, not this health-recovery contract.
There is no native injury, downed, assisted treatment, revival, persistence, or
injury resolution here.

## Contract

Trusted server code must install all four delegates with `ConfigureOnServer`.
No network-exposed or Blueprint-callable method grants healing. The resolver
must map the exact item definition and an approved, immutable, versioned
content definition to a positive finite recovery amount and nonnegative
finite duration. Nothing in this component maps an item to an effect; in
particular, the seal patch is **not** assumed to heal. Eligibility must
authenticate the raid, participant, actor ownership and active nonterminal
state on every call. Reservation verification must establish that the exact
item instance is reserved for that action and participant. Commit verification
must authenticate an immutable, durable, successful consumption receipt,
bound to the same raid, participant, item instance and definition, reservation,
action, effect definition/version and exact parameters, quantity, and unique
receipt ID. A client
claim or a boolean supplied by a client is not verification. If any delegate
is missing or denies the request, recovery fails closed.

An eligible, injured owner starts at most one action. Its effect and server
world start/deadline are captured at start. Completion requires server world
time to reach the deadline, eligibility revalidation, and a verified committed
receipt. Combat applies the recovery once, capped at maximum health, never to
an eliminated actor. The action and receipt ledgers reject conflicting replays
and reuse within this component's lifetime. Damage interrupts an action; the
last committed damage transaction is also checked before and after callbacks
to close reentrant damage ordering. Trusted host code must call interruption
for movement, disconnect, extraction, raid stop, or other approved causes;
there is no automatic hookup for these. Processing is serialized on the game
thread; callers must not invoke the component from worker threads.

## Missing owner contracts and safety limits

* **Content/Medical:** approved item-to-effect/version mapping, units, timing,
  costs, interruption policy, and whether healing is allowed for each item.
* **Inventory/service:** authenticated reservation, atomic durable consumption,
  unique receipts bound to all fields above, release/refund, and replay/query
  APIs. The callback is a trust boundary, not a consumption implementation.
* **Raid/identity:** authenticated membership and active state, shared ordering
  for damage, completion, disconnect and extraction, server lifecycle hooks,
  and restart/reconnect ownership.
* **Persistence:** durable action, health and receipt ledger plus atomic
  recovery with inventory, or a tested outbox/saga with deterministic
  reconciliation and compensation. Current maps and Combat health are
  in-memory only. Process loss, rollback, migration or split brain can lose
  both idempotency and treatment state. A committed item can be lost without
  healing if interruption, health change, callback reentrancy, process failure,
  or a rejected health write occurs after consumption. Conversely, health
  durability is not established by a successful in-memory call. Do not enable
  gameplay until the owners resolve both sides of that transaction.
* **Network/UI:** authenticated intent transport, rate limits, privacy,
  action/result replication, localized feedback and animations.
* **QA/operations:** Unreal compilation and automation, dedicated-server
  multiplayer, restart and transaction-failure tests, telemetry, load,
  security and exploit review are all outstanding.

`Proxima.Medical.AuthorityRecoveryAndInterruption` is source-level Unreal
automation with fixture-only policies and values. It cannot prove the external
contracts, engine runtime, persistence, production performance, or beta
readiness. No test callback is suitable as a production verifier.

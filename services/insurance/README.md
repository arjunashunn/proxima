# Insurance coordination boundary

This package is an **unfinished local integration boundary**, not a playable or
production insurance system. It durably coordinates a trusted item-custody
participant and the real Economy ledger; no permissive custody implementation,
player transport, mock fallback, or production composition is provided. In
particular, **do not deploy or charge players** until the custody contract below
is implemented and independently validated against the actual raid authority.
`ACTIVE` means the injected participant has asserted that contract; it is not
proof that the current game supports insured raids.

## Contract

`createInsuranceService` requires a persistent local SQLite filename,
`authenticator.authenticate`, `authorizer.authorize`, a server-controlled
`quote`, Economy `apply`, an independent `economyVerifier.verify`, a private
Economy service credential and principal ID, and the six custody functions
described below. All ports may be
asynchronous except the Economy authorizer callback. No premium or currency
is invented by this package. The application must configure an approved
Economy **DEBIT** policy and its service-only credential. In the Economy
authorizer, delegate only insurance operations to
`insurance.authorizePremium({ principal, operation })`. This callback checks
the exact persisted pending intent, principal and idempotency key. Never expose
the service credential or the callback as a client endpoint.

`issue(credential, { idempotency_key, instance_id, expected_revision })`
authenticates and authorizes the account inferred from the trusted principal.
It persists the request and price before calling any participant. Identical
retries resume that operation; changed payloads conflict. A SQLite unique
constraint prevents two live policies for the same instance. The participant
reserves and verifies the exact owned item before a premium is charged; it
must preserve that binding throughout the raid. The Economy operation uses a
stable key and full receipt validation. An uncertain debit remains pending and
is retried with that same key. Each receipt must also match an independent
durable Economy operation read. Rejected debits cause an idempotent reservation
release only after this verification is repeated immediately before release;
the release itself is verified before the policy becomes rejected. A timeout,
unrecognized response, or missing durable operation never authorizes release.
`createLocalEconomyVerifier` in `src/local-economy-verifier.js` reads the real
local Economy store; it is not a remote, signed, or production verifier.

`reconcile(credential, policy_id)` is authorized separately for a trusted
worker. The caller supplies **no outcome, item, or raid**. The custody
participant itself derives the raid and outcome from authoritative evidence.
Only a verified `RETURNED` or `FORFEITED` receipt with the exact policy,
account, instance, raid instance and evidence IDs can finalize the policy.
Unavailable, ambiguous, stale or mismatched evidence stays pending.
`listPending(credential, account_id)` lets an authorized worker discover an
account's unfinished policies after restart; account discovery and scheduling
are external responsibilities.

The mandatory custody functions receive `{ policy_id, account_id, instance_id,
expected_revision }`. They must be durable, idempotent by policy ID, and
independently verify their own persisted operations:

* `reserve(subject)` and `verifyReservation(subject, receipt)` reserve the
  already-existing item, confirm exact account and revision, and atomically
  bind the policy to that instance across raid admission. A read followed by a
  separate reservation is insufficient. While covered, the item cannot be
  sold, transferred, used in a different raid, or released without the
  policy's authorized lifecycle.
* `release(subject, reservation)` and `verifyRelease(subject, receipt)` undo
  a reservation only after a durably rejected premium; they must never mint.
* `resolve(subject, reservation)` derives terminal evidence from the raid
  authority. Before returning an item it must prove the policy was bound at
  admission, the insured instance was lost, **all** potential player custody
  and extraction claims have reached a final consistent state, and the
  original instance remains eligible and exclusively controlled. The item
  movement and durable operation receipt must be atomic, preserving identity,
  owner, quantity and provenance. A taken/extracted item must not be returned.
  The return value is exactly `{ state, policy_id, account_id, instance_id,
  raid_instance_id, evidence_id }`, where state is `RETURNED` or `FORFEITED`.
  `verifyResolution(subject, receipt)` independently reads durable authority
  and validates every field and the actual resulting custody. Both operations
  must safely replay after a lost acknowledgment.

Verifier return values must be exactly `true`; errors and other values fail
closed. Ports are privileged trust boundaries, not evidence supplied by a
player, nor permission to infer raid loss from a client or merely from an
absent item. A reservation must continue to be verifiable before a charge is
attempted. The service never directly inserts or manufactures inventory.

## Validation and blockers

Run `node --test services\insurance\test\insurance.test.js` from the repository
root. Tests use actual Inventory and Economy SQLite implementations, test-only
authorization/verification and a **simulated** closed-raid participant. They
exercise retries, different-key contention, multiple connections, uncertain
acknowledgments, restart, insufficient funds, and rejected/misbound evidence.
The simulation does not establish real raid integration.

The current game-api `local_losses` is a participant-level result, not a
raid-wide final item-disposition proof; its inventory is separate from the
Inventory service. Neither supplies the reservation/admission/closed-raid
transaction above. Settlement's authenticated results do not by themselves
establish that no other player extracted an item. Therefore there is **no
shipped custody adapter or actual post-raid return**. Never connect the test
fixture to gameplay, charge based on an unprotected inventory read, or treat a
loss row alone as recovery evidence.

Remaining work includes the actual authority/ownership bridge and secure raid
closure, authenticated API and client/UI, product-approved price and eligibility
rules, recovery scheduling/observability and administrative reconciliation,
refund/compensation policy for permanently stuck paid operations, production
storage and migrations/backup/restore, identity and service credentials, abuse
and security review, performance/multiplayer testing, and operational sign-off.
This local SQLite implementation is not production storage; it has no
cross-database atomic commit, tamper-proof audit log, reconciliation scheduler,
or production durability certification. Beta readiness is not established.

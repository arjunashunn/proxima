# Account inventory and custody boundary

This package is an engine-independent backend boundary for explicitly owned
account items and custody. With the provided marketplace adapter it can be the
local authority for reserving and releasing already-admitted seller items. It
also participates in the genuine shared-store local sale boundary. It is not a
game inventory, loot generator, standalone sale/settlement adapter, or
production-ready account service.

## Scope and invariants

- Every stored item has one `owner_account_id`, a definition, exact
  instance ID, positive quantity, revision, and explicit location (`account`
  or a named `custody` reference).
- Ownership remains immutable for admission and ordinary custody writes.
  Only a verified shared sale may deliver the exact held item to its buyer.
- An item enters account inventory only after an injected authority
  authorizes that account and a required verifier confirms the supplied
  source reference and exact item/account binding. The package defines no
  source and creates no items on its own.
- Marketplace reservation checks the exact seller, item definition/instance,
  quantity, and opaque ownership revision, then atomically changes the item to
  marketplace custody and records a unique listing reservation. Release
  atomically returns that same item to its owner. Ownership does not change.
- Generic custody transitions still require an injected verifier; they cannot
  create or release marketplace custody.
- Same-key, same-payload retries return the original persisted receipt.
  Reusing a key with a different payload is rejected. Revision checks and the
  item location update, reservation, operation record, and hash-linked audit
  event commit in one local SQLite transaction.
- Credentials and raw source/custody receipts are not persisted. Source
  references are stored only as a SHA-256 digest. Inventory reads require
  authorization and return only that account's items, including an opaque
  `ownership_revision` suitable for stale-listing checks.

Admission and generic external-custody verifiers are required trust boundaries,
not ways to manufacture evidence. Marketplace custody instead runs inside this
service's transaction and is verified by re-reading its durable operation,
reservation, and item state. Those verification methods are application-level
checks against the same local store, not portable cryptographic signatures.
A verifier exception fails without recording success; a negative admission or
generic-custody verification is durably rejected for that idempotency key.

## Composition

```js
import { createInventoryService, createLocalSqliteStore } from './src/index.js';

const service = createInventoryService({
  store: createLocalSqliteStore('inventory.local.sqlite'),
  authority: {
    authenticate(credential) { /* return trusted principal or null */ },
    authorize({ principal, action, account_id, payload }) {
      /* return { allowed: true } only for an explicitly authorized request */
    },
  },
  verifier: {
    verifyItemAdmission({ account_id, principal_id, item, source_reference, idempotency_key }) {
      /* independently verify the authoritative source and exact account/item binding */
    },
    verifyLocationTransition({ receipt, expected }) {
      /* verify the committed custody evidence against every expected field */
    },
  },
});

// Keep this adapter inside trusted application composition. Its credential is
// authenticated and authorized for each reserve/release request.
const marketplaceInventory = service.createMarketplaceCustodyAdapter(marketplaceServiceCredential);
// Pass marketplaceInventory as createMarketplaceService({ inventory: ... }).
```

Ports may be asynchronous. The `store.transaction` callback is synchronous and
must not await. `createLocalSqliteStore` requires a persistent filename; it
rejects memory/URI databases, unknown schema versions, corrupt databases, and
unrecognized existing files. It uses `BEGIN IMMEDIATE`, strict tables,
`synchronous=FULL`, integrity/audit validation, and an append-only audit
trigger. Close it only after in-flight work has stopped.

The service methods are:

- `admitItem(credential, request)` — record a verified authoritative grant.
- `recordCustodyTransition(credential, request)` — record a verified
  account-to-custody or custody-to-account location change, using the expected
  item revision. Marketplace custody is reserved/released only through its
  dedicated adapter.
- `getAccountInventory(credential, account_id)` — authorized account-scoped
  inventory read.
- `createMarketplaceCustodyAdapter(credential)` — bind the exact marketplace
  reserve/release port contract; its mutation methods authenticate and
  authorize the marketplace service principal on every call.

The adapter matches the current Marketplace JavaScript port and exact receipt
shapes. `verifyCustodyReceipt` and `verifyReleaseReceipt` independently compare
the receipt with the persisted operation and reservation state. Integration
requires an authorized Marketplace service credential and an authorizer policy
that permits only the trusted Marketplace service to perform
`MARKETPLACE_RESERVE_CUSTODY` and `MARKETPLACE_RELEASE_CUSTODY` on behalf of a
seller. The adapter trusts that authenticated service to have validated and
persisted its listing; Inventory does not query Marketplace state. Do not
expose this adapter as an unauthenticated network endpoint.

SQLite schema v2 adds reservation and operation records and migrates a valid
v1 local inventory file transactionally without discarding existing items.
Schema v3 transactionally upgrades v1/v2 and adds immutable sale-delivery
records and a distinct `DELIVERED` reservation state. Historical audit replay
validates seller-to-buyer ownership, revision and provenance; it also supports
reselling the same instance without invalidating prior reservations.

Inputs use schema version `"1"`. Admission requires an explicit
`account_id`, `item` (`instance_id`, `definition_id`, `quantity`),
`source_reference`, and idempotency key. Custody transitions require the
account, item instance, expected revision, exact destination location,
verifier receipt, and idempotency key. The external source reference and
custody receipt are passed to their verifiers but never treated as proof by
this service.

## Local development and tests

Node.js 26 or newer is required for built-in `node:sqlite`.

```powershell
npm run build
npm test
```

Tests use isolated SQLite files and explicit test-only authority/verifier
fixtures. They cover ownership/location invariants, verification failures,
authorization, stale revisions, same-key replay and payload mismatch,
concurrent writes through separate connections, custody reserve/release,
receipt binding, transaction rollback, schema migration, and close/reopen
persistence.
The fixtures are not runtime defaults or production adapters.

## Explicit gaps / beta readiness

- **Item source:** No source integration exists. In particular, this service
  does not read or import `raid-core` containers, settlement grants, loadouts,
  loot, or any other item source. A source owner must define and implement the
  verified admission contract before real items can enter.
- **Custody integration:** The adapter implements the current in-process
  Marketplace reserve/release contract for this SQLite inventory store. It
  does not make the Marketplace and Inventory databases one transaction;
  retries are idempotent, but the marketplace workflow may remain pending
  after a crash or mismatch. Independent verification is a same-store
  read-back, not a signed receipt suitable for remote verification.
- **Ownership delivery:** `deliverMarketplaceItem` is an internal store view,
  not a player-facing or standalone service API. It refuses delivery outside
  Marketplace's authenticated shared sale capability. Inside that one
  transaction it preserves the instance/provenance, changes seller ownership
  to the authenticated buyer, increments revision and records the terminal
  reservation and delivery audit. `putItem` still rejects ownership changes.
  Do not emulate delivery with seller release plus a new buyer admission.
  See shared-store composition and legacy migration in `services/marketplace/README.md`.
- **Settlement/economy:** This service does not write raid outcomes, wallets,
  currencies, or marketplace state. It makes no claim of atomicity across
  arbitrary independent services. When composed with Marketplace's shared
  authoritative file, ownership, balanced Economy transfer and Marketplace
  outcome commit atomically. Independent-file purchases remain pending.
- **Security/identity:** No production identity provider, account-linking
  policy, concrete authorization implementation, verifier, network API, rate
  limiting, abuse detection, signed remote receipts, or security/exploit
  review is included. The application must protect the Marketplace service
  credential and reject missing, untrusted, or ambiguous authority/evidence.
- **Production storage/operations:** SQLite is local-development-only. There
  is no multi-instance production database, migration/backup/restore plan,
  encryption/key management, crash/power-loss certification, retention policy,
  telemetry/metrics, monitoring, reconciliation worker, or load evidence.
  The local hash chain detects accidental/tamper-evident changes only while
  its database and hashes remain protected; it is not immutable evidence
  against a local attacker who can rewrite the file.
- **Beta:** Real item-source integration, production Marketplace/Inventory
  composition, durable cross-service recovery, sale settlement, end-to-end
  multiplayer tests, performance budgets, security review, abuse review,
  production storage, and release sign-off remain open. This package is an
  in-progress boundary, not a claim that account inventory or Marketplace is
  beta-ready.

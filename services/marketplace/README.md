# Marketplace workflow service

This package is a backend workflow boundary, not a deployed marketplace or a
claim that the game is beta-ready. It implements authenticated listing,
discovery, purchase, cancellation, expiry, idempotency, durable local workflow
records, and append-only hash-linked audit events. It has no transport, client
UI, default currency catalog, seeded listings, production identity adapter,
or production database adapter. Authenticated Inventory custody and a genuine
shared-store atomic sale boundary are available for local development.

## What can operate

`createMarketplaceService` requires an authenticator, an authorizer, a clock,
a persistent store, and a non-empty explicit currency allowlist. Every
operation authenticates and calls the authorizer for the specific action.
Requests have exact schemas, use stable idempotency keys, bind those keys to
the authenticated authority and canonical request, and reject changed-payload
replays. Seller/account identifiers, custody references, and operation details
are kept out of public listing results.

The local SQLite adapter provides persistent transactions (`BEGIN IMMEDIATE`,
`synchronous=FULL`), schema/version checks, strict tables, state-transition
constraints, idempotency uniqueness, append-only audit events, and integrity
checks at transaction boundaries. It is local-development-only; it is not a
production datastore or a scale/durability certification.

Listing creation starts in `PENDING_CUSTODY`. It becomes discoverable only
after an injected Inventory adapter reserves the exact asset and its receipt
passes the required verifier. Cancellation and expiry stay pending until
Inventory proves the matching custody release. Purchase locks the listing in
a durable `PURCHASE_PENDING` state and returns success only after an injected
atomic-settlement adapter returns a committed receipt that a separate verifier
accepts. Missing, timed-out, ambiguous, or unverified integrations remain
non-successful and can be retried with the identical request/key. The adapters
must themselves implement idempotent operations; retries use stable derived
keys. The owner can also call `retryPending(credential, operation_id)` to
resume from the durably stored original request after reconnecting; this still
reauthenticates and reauthorizes the operation.

Partial purchases, price amendments, fees, refunds, reversals, moderation,
rate limits, and automated expiry scheduling are not implemented. Purchases
are whole-listing only. Expiry is a caller-triggered transition. A rejected
purchase is durable for its idempotency key.

## Genuine local-development atomic sales

`createLocalAtomicSaleStore(filename, options)` exposes `stores.inventory`,
`stores.economy`, `stores.marketplace`, `createSettlementAdapter(config)` and
`close()`. These are the actual existing service schemas and validators, not
sale-only copies or mock wallets. All views share **one `DatabaseSync`
connection and one persistent authoritative file**. The shared owner executes
`BEGIN IMMEDIATE`, validates all service histories and cross-sale invariants,
and commits once. Nested service calls join that transaction; they never
independently commit. A caught nested failure also aborts the outer transaction.

An authenticated player first creates a durable purchase claim. The bound
service adapter then authenticates its service credential and, inside the
locked transaction, requires exact authorization for the durable buyer,
seller and purchase intent. It compares the entire supplied settlement
request with authoritative listing/operation records and verifies the exact
held custody reservation and item. It invokes the real Economy transfer with
a separately authenticated service credential and approved transfer policy.

One commit contains both balanced currency legs, both balances, the unique
transfer receipt, Inventory's immutable delivery record, item ownership and
revision change, terminal `DELIVERED` reservation, `SOLD` listing, `COMMITTED`
purchase, request digest and all three audit histories. Provenance, instance,
definition and quantity are preserved; buyer admission is not used to
manufacture a replacement item. The shared validator rejects any sold listing
or committed purchase lacking its matching delivery and currency evidence.

Insufficient funds or recipient cap violations commit a rejected currency/
purchase outcome with no delivery or currency legs and reactivate the listing
at a new revision. A new funded attempt requires a new purchase key. Faults
after currency, item or workflow writes roll back the whole sale. Same-key
retries read the original result; changed payload conflicts. Lost
acknowledgements and process death recover through `retryPending`/same-key
purchase after reopen. Concurrent purchasers serialize on the real database.

The adapter will not adopt a transfer independently committed before the
sale. Marketplace-source currency mutations and item delivery require the
shared authenticated sale capability. A currency-only transfer, seller
release, an independent Inventory file, or a claimed `atomic: true` receipt
does not enable a sale. Ordinary separate-file composition still returns
`PENDING_SETTLEMENT` / `ATOMIC_SETTLEMENT_UNAVAILABLE`; it is never presented
as a successful sale.

### Existing three-file authority migration

The original local custody journey uses separate Marketplace v1, Inventory
and Economy files. Simply pointing the original factories at one file fails
their application-ID/schema checks. Instead, initialize an empty shared file:

```js
const local = createLocalAtomicSaleStore('game-authority.sqlite', {
  legacyFiles: {
    inventory: 'inventory.sqlite',
    economy: 'economy.sqlite',
    marketplace: 'marketplace.sqlite',
  },
});
```

All three existing files are required and must be distinct from each other
and the destination, including symlinks/hard links. Back up the files and
quiesce/close source writers first, especially Marketplace WAL connections.
Valid legacy service schemas are upgraded using their own transactional
migrations. Import then uses one connection, persistent on-disk main,
`synchronous=FULL`, and explicit **DELETE rollback journals for every attached
file**. A single migration transaction copies all authoritative tables,
preserves keys/history, validates the shared state, and marks each source
with a redirect before committing. SQLite's rollback/super-journal protocol,
not chained application commits, covers that multi-file migration.

The source files are retained, but their redirect markers cause original
adapters to reject reads/writes rather than create competing authorities.
Switch **every** service reader and writer to `local.stores`; do not continue
using source handles or manually remove the markers. Reopening an already
initialized shared file does not re-import or reset it. An unsuccessful import
rolls back destination records and source redirect markers. Migration rejects
legacy sold/committed records without actual atomic delivery evidence.

### Explicit trusted composition

```js
const ports = local.createSettlementAdapter({
  credential: protectedSaleServiceCredential,
  authority: {
    authenticate(credential) { /* trusted service principal or null */ },
    authorize({ principal, action, transaction, operation, listing }) {
      /* verify current buyer/seller intent; return exactly { allowed: true } */
    },
  },
  economy: { authenticator, authorizer, currencies, policies, transferPolicies, clock },
  economyCredential: protectedEconomyServiceCredential,
  transferPolicy: { policy_id: approvedTransferPolicy, policy_revision: approvedRevision },
  clock,
});
const inventoryService = createInventoryService({
  store: local.stores.inventory, authority: inventoryAuthority, verifier: sourceVerifier, clock,
});
const marketplace = createMarketplaceService({
  store: local.stores.marketplace, authenticator: playerAuthenticator,
  authorizer: playerAuthorizer, currencies: approvedCurrencyIds, clock,
  inventory: inventoryService.createMarketplaceCustodyAdapter(protectedInventoryServiceCredential),
  ...ports,
});
```

There are no default credentials, catalogs, grants, balances or permissive
authorizers. The sale principal requires a trusted `service`/`*_service` kind
and `marketplace.settle` permission. Sale `authenticate` may be asynchronous;
sale `authorize` **must be synchronous**, because its exact account/source/
current-entitlement checks occur while the database is locked. Economy retains
its own mandatory exact transfer authorization. Inventory's custody authorizer
should check the persisted listing-create/cancel/expire operation and seller,
not just a broad service role. Never expose these internal adapters, store
views, credentials or a raw database to clients.

## Production/storage limitations

This is a supported local single-file atomic sale boundary, not a deployed
game or production-ready marketplace. It supplies no transport, UI, verified
gameplay item/reward source, production identity, currency/policy approval,
fees/refunds, outbox scheduler or operational reconciler. Use persistent
protected local disk, not in-memory/URI databases or an unvalidated network
filesystem. Full-history synchronous validation and SQLite writer contention
are not production-scale guarantees. Back up/restore the shared authority as
a unit. Process-death/reopen tests do not certify power-loss, hardware,
filesystem, multi-region or production durability. A production deployment
still requires an independently validated datastore, identity/secrets,
backup/reconciliation, performance/security/abuse evidence and release sign-off.

There is no production identity, authorization, catalog/policy approval,
durable multi-instance database, transport, reconciler/scheduler, telemetry,
metrics, abuse controls, multiplayer suite, load/performance evidence,
security/exploit review, or beta sign-off. The test-only adapters are fixtures,
not mock runtime dependencies. No runtime data is supplied by this package.

## Composition contract

```js
createMarketplaceService({
  store,
  authenticator: { authenticate(credential) },
  authorizer: { authorize({ principal, action, payload }) },
  clock: { now() },
  currencies: approvedCurrencyIds,
  inventory: {
    reserveForMarketplace(request),
    verifyCustodyReceipt(receipt, expected),
    releaseMarketplaceCustody(request),
    verifyReleaseReceipt(receipt, expected),
  },
  settlement: { settleAtomically(transaction) },
  settlementVerifier: { verifyReceipt(receipt, transaction) },
});
```

Ports may be asynchronous except the store transaction callback, which must be
synchronous. `settleAtomically` must cover buyer currency debit, seller
proceeds, custody-to-buyer delivery, and any approved fees in one real atomic
boundary. Its receipt must be independently verified against the request;
only `status: "COMMITTED"` and `atomic: true` can yield marketplace success.
An unverified `REJECTED` or `COMMITTED` response also remains pending.

The store contract is `transaction(callback)` and `read()`. Both expose
`getListing`, `listListings`, `getOperation`, `getOperationById`, and
`listAudit`; transaction views additionally expose `putListing`,
`putOperation`, and `appendAudit`. The included
`createLocalSqliteStore(filename)` must not be used as a production adapter.

The service methods are `createListing`, `search`, `purchase`, `cancelListing`,
`expireListing`, `getOperation`, and `retryPending`.

## Tests

Run from this directory:

```powershell
npm test
```

Tests verify persistence/reopen, authenticated access, key conflicts, pending
custody and settlement, only exposing confirmed listings, serialized purchase
claims, cancellation release, and receipt-verification failure behavior.
The actual three-service boundary suites, run from repository root, are:

```powershell
node --test tests\marketplace-settlement\*.test.js
```

Run that command from repository root. It exercises real authoritative stores,
verified test-only admission/funding, denied self-mint/self-credit, lost custody
acknowledgement, transaction rollback, reopen/retry, and independent purchaser
processes. The atomic-sale suite additionally verifies real ownership and
currency delivery, all-stage rollback, process death, lost acknowledgements,
concurrent buyers and same-key retries, migration/frozen source stores, source
authorization, insufficient funds and resale of the same owned instance.

# Economy ledger

This package implements an engine-independent authoritative currency ledger:
authenticated, policy-bounded credits, debits and balanced transfers against account/currency
balances. It requires an explicit currency catalog, a versioned operation
policy catalog, an authenticator, an upstream authority/entitlement authorizer,
a clock, and a transactional store. Missing dependencies fail service creation;
there is no permissive/default policy, no client balance setter, no seed data,
and no production mock authenticator or in-memory store.

## Operation contract

`createEconomyService({ store, authenticator, authorizer, clock, currencies,
policies, transferPolicies })` supports `apply(credential, operation)` with this exact
shape:

```js
{
  schema_version: '1',
  idempotency_key: 'stable-producer-operation-key',
  account_id: 'trusted-account-id',
  currency_id: 'configured-currency-id',
  policy_id: 'configured-source-or-sink-policy',
  policy_revision: 'approved-revision',
  amount_minor: 125,
  source_reference: 'upstream-terminal-event-reference'
}
```

Amounts are positive safe integers in the currency's configured smallest
accounting unit. Fractional values, unsafe integers, unknown currencies,
unknown policy revisions, oversized operations, and unexpected request fields
are rejected. This code assigns no currency names, scale, minting source, fee,
or balance limit: callers must provide explicitly approved catalog values.
Each policy pins direction, currency, maximum operation amount, permission,
and allowed principal kinds.

The authenticator must return a trusted principal with an identity, kind, and
permissions. The authorizer is mandatory and must validate that this authority
is entitled to the supplied account, operation, and source reference against
its authoritative upstream system. The economy service proceeds only for the
exact decision `{ allowed: true }`. A permission alone is not proof of a quest,
raid, refund, marketplace, or operator entitlement.

For an authorized operation, the idempotency key binds to the canonical
request and authenticated authority identity. Identical retries return the
original committed or rejected receipt. A changed payload under that key is
rejected and audited. Insufficient funds and balance-cap violations are
durable rejected outcomes; callers must use a new key for a new economic
attempt. Balance, operation, ledger entry, and audit append commit atomically.
The history is append-only; corrections must be new authorized compensating
operations, never edits to past entries.

## Adapters and use

### Balanced transfer prerequisite

`transfer(credential, request)` requires a separate explicit `transferPolicies`
catalog. The default empty catalog enables no transfers. Each transfer policy
uses the same ID, revision, currency, amount limit and permission fields as
ordinary policies, but has **no** `direction` field and permits only principal
kinds named `service` or ending in `_service`. Player/client kinds are rejected
at policy construction. These names are not credentials: the mandatory
authenticator must independently authenticate a trusted service identity.

```js
{
  schema_version: '1',
  idempotency_key: 'stable-payment-key',
  from_account_id: 'payer-account',
  to_account_id: 'recipient-account',
  currency_id: 'approved-currency',
  policy_id: 'approved-transfer-policy',
  policy_revision: 'approved-revision',
  amount_minor: 125,
  source_reference: 'authoritative-payment-intent'
}
```

Both accounts must be distinct valid IDs; amounts must be positive safe
integers. Exact schema validation rejects additional fields and accessors.
The authorizer receives `operation_type: 'TRANSFER'`, both accounts, currency,
amount, policy revision and source reference. It must verify the authoritative
intent and entitlement to debit **that payer** and pay **that recipient**,
not merely a service role or a source prefix. Only the exact decision
`{ allowed: true }` proceeds. Never expose service credentials to clients or
add a credit policy so a player can credit themselves.

One actual Economy `BEGIN IMMEDIATE` transaction writes an immutable transfer
receipt, a normal single-account debit operation/ledger leg, an equal currency
credit operation/ledger leg, both balances and all hash-linked audit events.
The debit and credit are adjacent in ledger order, and history validation
requires their exact account, amount, currency, authority and source bindings.
Existing credit/debit receipt and ledger shapes remain unchanged. Transfer
receipts include both original resulting balances; retries return that original
receipt even if balances subsequently change. The key/digest binds the entire
request and authenticated service identity. Both operation families share the
external key namespace; changed requests conflict rather than overwriting.
Internal leg keys are derived deterministically. A collision with an existing
operation fails the transaction without either transfer leg or balance change.

Insufficient payer funds or recipient balance-cap/unsafe-arithmetic violations
persist a rejected transfer with no debit or credit. Replays retain that
rejection even after funding changes. Transaction failures roll back every
write; lost acknowledgements recover by same-key retry after reopen, without
another transfer. Parallel processes serialize through the actual local store.

The standalone transfer API is **currency-only atomicity**, not marketplace settlement. It neither
delivers ownership nor changes listing/custody state. Sales remain pending
until the actual Inventory ownership and Marketplace workflow participate in
one genuine transaction or an approved recoverable protocol. Marketplace now
provides `createLocalAtomicSaleStore`: its Economy view shares the actual
connection/file with Inventory and Marketplace. The bound authenticated sale
adapter calls this same transfer implementation inside the outer transaction.
Marketplace-source currency writes require its sale capability and cannot be
independently committed then adopted as an atomic sale. See
`services/marketplace/README.md` for composition and source-authority migration.

`createLocalSqliteStore(filename)` is explicitly **local-development-only**.
It uses persistent SQLite, `BEGIN IMMEDIATE`, full synchronous writes,
foreign keys, strict schema/version checks, integer constraints, append-only
triggers, and full ledger/balance/audit-chain validation at transaction
boundaries. It rejects `:memory:`, unknown databases, altered schemas, and
corrupt state; it never silently resets a database. Schema v2 transactionally
validates and upgrades a valid v1 store, preserving its balances, operations,
ledger and audit, and adds immutable transfer records. Its synchronous
full-history validation and single-file contention behavior are not production
scale or durability certification.

The copy-on-write in-memory adapter is exported only as
`@proxima/economy-ledger/testing`. It is for focused tests, not shipping or
production runtime use.

No production database adapter or service transport exists in this package.
Production composition must provide a durable adapter with serializable
account/currency writes, unique idempotency enforcement, atomic ledger and
audit/outbox persistence, schema migration, recovery/reconciliation, and
operational durability guarantees. Until that dependency and its operational
evidence exist, the package must not be represented or deployed as a
production economy. No silent in-memory or SQLite fallback is provided.

## Integration gaps and non-readiness

- Identity and service-to-service credential issuance, rotation, revocation,
  audience binding, and production authentication are not implemented here.
- The mandatory authorizer has no Quest, Raid/Settlement, Inventory, Marketplace,
  Crafting, Hideout, or Operator integration. No caller can currently prove a
  terminal reward, debit authorization, account ownership, or a compensation
  approval from this package alone.
- The proposal in `docs/design/ECONOMY_FOUNDATION.md` leaves actual currency
  definitions, approved sources/sinks, bounds, product semantics, and policies
  undecided. This package invents none and therefore cannot be composed with a
  real economic policy until those approvals exist.
- The operation, account, and currency contract has no external API, transport,
  client query, or user-facing pending/recovery workflow. The implementation is
  synchronous and supports committed/rejected operations and currency transfers only; there is no
  pending outbox, distributed transaction, or refund coordinator. Shared-file
  local Marketplace sale composition is available; independent service files
  do not become atomic through API chaining.
- Marketplace escrow/order settlement and item ownership remain outside this
  ledger. A currency debit is not atomic with an item transfer or listing
  outcome. SQLite v2 now supplies a balanced multi-leg currency transfer by
  binding two existing single-account operations to one immutable transfer.
  Marketplace's local shared-store adapter supplies the transaction shared
  with actual Inventory ownership and Marketplace workflow records.
  Independently applying a buyer debit and seller credit is not settlement;
  a client-visible credit policy must not be added to work around that gap.
  The exact shared-authority migration is in
  `services/marketplace/README.md`.
- Production reconciliation scheduling, backup/restore, key management,
  multi-region behavior, rate limits, privacy/retention policy, abuse alerts,
  metrics, telemetry export, load/performance budgets, and security review are
  not implemented or evidenced.
- No gameplay or economy balance evaluation, integration/multiplayer suite,
  benchmark, exploit review, or beta sign-off is claimed. This is a bounded
  service component, not evidence that the game or economy is beta-ready.

Run the local unit and adapter tests from repository root:

```powershell
node --test services\economy\test\*.test.js
node --test tests\marketplace-settlement\currency-transfer.test.js
```

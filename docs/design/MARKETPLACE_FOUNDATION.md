# Marketplace Foundation Specification

Status: Proposed foundation specification; no economy, market, persistence,
identity, or infrastructure policy is approved by this document.

Scope: Account/character-facing listings, discovery, purchase, cancellation,
listing expiry, atomic currency/item settlement, and market auditability.

Out of scope: Game-specific items or listings, economy balance, dynamic
pricing, crafting and loot prices, monetization or real-money trading,
subscriptions, escrow between players, private trades, delivery by a raid
server, and persistence technology.

## 1. Purpose

The Marketplace lets an eligible player offer owned inventory or another
approved transferable asset in exchange for an approved currency. It must
present a predictable listing lifecycle and settle currency and asset changes
as one auditable transaction.

Marketplace never establishes its own item identities, currency balances,
account identities, or economy rules. It validates references supplied by
Inventory, Economy, Identity, and Content owners, and then commits only
through their service boundaries.

## 2. Dependency on Economy

`docs/design/ECONOMY_FOUNDATION.md` does not exist in the current repository.
Economy and Pricing is therefore a blocking dependency. Until it exists and
is reviewed, this document must not be interpreted as authorizing:

- Currency names or denominations.
- Fees, price units, tax policy, or fee recipients.
- Sink/source, mint/burn, refund, or balance-limit behavior.
- Inflation safeguards or price floors/ceilings.
- Any numerical listing, purchase, expiry, or transaction limits.

| Decision | Owner | Status |
|---|---|---|
| Currency and wallet model | Economy and Pricing | **TBD** |
| Listing and sale fees | Economy and Pricing, Product | **TBD** |
| Listing/purchase/expiry limits | Marketplace, Economy, Security | **TBD** |
| Balance checks and deficit/reversal policy | Economy and Persistence | **TBD** |
| Identity eligibility and account/character mapping | Identity and Accounts | **TBD** |
| Durable market infrastructure | Persistence, Operations | **TBD** |

No balance is derived from a reference game or from examples. All prices,
fees, quantities, durations, and limits in this specification are policy
variables, not approved values.

## 3. Player experience goals

- Show a complete, understandable preview before a player creates or accepts
  a listing.
- Make ownership, quantity, currency, fee responsibility, expiry, and final
  outcome clear before confirmation.
- Prevent surprise partial outcomes: players see `pending`, `committed`,
  `rejected`, or `cancelled`, never an invented success.
- Keep discovery useful and trustworthy without exposing hidden seller or
  account data.
- Make cancellation and refund outcomes as legible as purchase outcomes.
- Retain enough server-confirmed history for players to understand their own
  transactions and for support to investigate disputes.
- Treat stale prices, revoked inventory, expired listings, and interrupted
  settlement as recoverable states, not silent losses.

The UI is transactional, not an accounting console. It may display concise
states and reason codes, but must obtain authority from the backend.

## 4. User stories

1. As a player, I list a transferable owned asset and receive an authoritative
   listing or rejection receipt.
2. As a player, I search or browse listings and see a server-confirmed price,
   quantity, asset summary, and expiry state.
3. As a player, I preview and purchase the available quantity of a listing
   without paying for an unavailable or changed asset.
4. As a player, I cancel my active listing and receive only approved,
   uncommitted assets back.
5. As a player, I retry a purchase or cancellation and receive the original
   logical result.
6. As a buyer or seller, I receive an immutable receipt showing the final
   asset, currency, fee, and transaction state approved for my account.
7. As a player, I am protected when identity, inventory, or market state
   changes while a listing or purchase is in progress.
8. As a support operator, I can correlate a market transaction, related
   inventory transfer, and audit decision without reconstructing state by
   guessing.

## 5. Ownership and authority

| State or record | Authoritative writer | Consumers |
|---|---|---|
| Canonical account/character identity | Identity and Accounts | Marketplace, Economy, Inventory |
| Asset definition and transferable-instance identity | Content Definitions and Inventory | Marketplace listing validation |
| Seller-owned asset state | Inventory | Marketplace settlement |
| Currency and balance state | Economy and Pricing; persistence boundary per approved policy | Marketplace, player wallet |
| Listing definition and lifecycle | Marketplace | Buyers, sellers, Operations |
| Listing search/index projection | Marketplace read model | Player discovery |
| Purchase, cancellation, expiry settlement | Marketplace | Economy, Inventory, Persistence, Telemetry |
| Immutable market/audit receipt | Persistence | Operations, support, reconciliation |
| Abuse risk/context | Security and Moderation | Marketplace controls, case review |

Marketplace is the authority for listing and market-transaction state. It is
not allowed to mutate identity, inventory, or currency directly. Any purchase
or cancellation that changes two or more systems must pass through an approved
atomic or compensating settlement contract.

Persistence technology, schema, consistency model, search technology, and
record-retention policy are **TBD** and must not be assumed by this
specification.

## 6. Conceptual data model

All fields are contractual concepts. Exact types, names, key strategy,
encryption, and schema versions are TBD.

```text
MarketPrincipal
  canonical_account_id
  character_id?                 // required only if approved for market eligibility
  authenticated_session_id
  authorization_context

MarketAssetRef
  asset_id
  instance_id?
  quantity?
  ownership_revision
  schema_version

Listing
  listing_id
  seller_principal
  asset_ref
  currency_id
  unit_price
  quantity_available
  quantity_original
  listing_state
  created_at
  expires_at?
  created_revision
  state_revision

MarketFee
  fee_kind
  fee_amount_or_rule_ref
  fee_payer
  currency_id
  policy_revision

MarketTransaction
  transaction_id
  listing_id
  buyer_principal
  seller_principal
  asset_ref
  quantity
  unit_price
  currency_id
  fees?
  idempotency_key
  state
  created_at
  committed_at?
  reason_code?
```

Listing quantity semantics—stackable, instanced, partial, or whole-only—
are Inventory and Economy decisions. The Marketplace must validate rather
than reinterpret them.

## 7. Listing lifecycle

```mermaid
stateDiagram-v2
    [*] --> Draft: prepare preview
    Draft --> Active: validated create
    Draft --> Rejected: validation or authorization failure
    Active --> PartiallyFilled: approved purchase leaves quantity
    Active --> Sold: approved purchase exhausts quantity
    Active --> Cancelled: seller cancellation or approved moderation action
    Active --> Expired: expiry policy
    Active --> Suspended: security, fraud, or support hold
    PartiallyFilled --> Sold
    PartiallyFilled --> Cancelled
    PartiallyFilled --> Expired
    PartiallyFilled --> Suspended
    Suspended --> Active: approved release
    Suspended --> Cancelled: approved cancellation
    Rejected --> [*]
    Sold --> [*]
    Cancelled --> [*]
    Expired --> [*]
```

### Listing creation

1. Resolve authenticated identity and authorization.
2. Resolve the canonical asset and ownership revision.
3. Validate currency, price, quantity, ownership, schema, fees, and policy
   revisions.
4. Reserve or escrow the offered asset if approved; otherwise use a lease tied
   to its ownership revision. The chosen mechanism is TBD, not an assumption
   that listings always reserve inventory.
5. Create one idempotent listing receipt and expose only server-confirmed
   fields.
6. Publish to discovery only after invariant validation and audit commit.

If asset reservation fails or remains unresolved, no public listing is
created. A failed, duplicate, or stale create request returns the original
result where the same idempotency key was used.

### Listing update

Price and quantity updates are product-policy decisions. Until approved,
Marketplace should use one of: atomic replacement, versioned amendment, or
rejecting updates. It must never silently permit a buyer to purchase under a
different price than was shown.

### Cancellation

1. Verify the current seller, authorization, listing state, and
   no-in-flight-purchase revision.
2. Atomically stop discovery and new acceptance.
3. Release only the quantity still controlled by the listing.
4. Preserve purchased quantities and currency separately.
5. Commit cancellation and return an immutable receipt.

If cancellation races purchase, exactly one wins: cancellation returns an
unchanged listing and its reservation if cancellation is first, or purchase
is the committed winner and cancellation is rejected. Partial cancellation
semantics require explicit policy.

### Expiry

Expiry is a server-owned state transition. On expiry, unavailable/remaining
quantity is released according to the approved inventory policy and the
listing becomes terminal. Expiry must be repeatable, idempotent, and
reconcileable after timeout or scheduler outage.

## 8. Purchase transaction

A purchase is an atomic multi-resource settlement or it remains pending with
a durable reconciliation record. A player-facing success cannot be fabricated
before the settlement is committed or an explicitly approved exception state
exists.

### Required sequence

1. Resolve buyer and seller identities; reject missing, mismatched, expired,
   revoked, or prohibited participants.
2. Read the listing at the transaction revision and freeze quantity and price
   for the request.
3. Validate listing state, expiry, available quantity, buyer limits, seller
   eligibility, currency, asset rules, and approved fee policy.
4. Reserve the listing quantity and buyer funds under one serialized
   transaction or approved distributed protocol.
5. Transfer asset ownership to the buyer and currency/net proceeds to the
   approved parties.
6. Apply fees only once and only according to Economy-approved rules.
7. Commit market, inventory, and economy state together or persist a reversible
   reconciliation record before acknowledging success.
8. Emit a receipt to buyer and seller and publish the updated listing state.

The exact asset transfer, fee accounting, and wallet writes are owned by
Inventory and Economy. Marketplace supplies transaction identity and
reconciliation, but it must not become a second wallet or inventory database.

## 9. Atomic settlement and failure states

```mermaid
stateDiagram-v2
    [*] --> Validating
    Validating --> Rejected: invariant or authorization failure
    Validating --> Pending: reservations or commit accepted
    Pending --> Committed: all authoritative resources settled
    Pending --> Reconciled: approved recovery/action
    Pending --> Rejected: approved terminal failure
    Pending --> Reversed: approved compensating reversal
    Committed --> Reversed: approved dispute/remediation
    Reconciled --> Committed
    Reconciled --> Reversed
    Rejected --> [*]
    Reversed --> [*]
    Committed --> [*]
```

The terminal inventory/economy/persistence policy for reversal is **TBD**.
No partial credit, item grant, or fee grant is permitted. Unknown or ambiguous
settlement remains `Pending`/`Reconciled`; it never becomes a success by
timeout alone.

| Operation | Stable key | Retry behavior |
|---|---|---|
| Listing create/cancel | Seller + listing key or request key | Return original listing receipt |
| Listing expiry | Listing id + expiry revision | Same terminal state and asset release |
| Purchase | Buyer + listing + request key | Return original pending/committed/rejected outcome |
| Fee application | Market transaction + fee kind | Apply once |
| Inventory transfer | Market transaction + inventory action key | No second grant or loss |
| Currency transfer | Market transaction + economy action key | No second debit/credit |
| Dispute/reversal | Market transaction + remediation key | Exactly one approved reversal policy |
| Reconciliation | Market transaction + recovery action key | Idempotently finish or re-quarantine |

Same-key requests with different payloads must reject or quarantine. A new
payload requires a new key. The system assumes at-least-once delivery and
does not assume exactly-once transport.

## 10. Currency and item settlement

Only approved currency and asset types may be referenced. Currency identity,
denominations, precision, wallet or balance model, refund source, fee policy,
and balance limits are **TBD** under Economy and Persistence owners.

Settlement invariants:

- The seller owns the offered quantity at the exact validated ownership
  revision.
- The buyer owns or can obtain the approved amount of currency.
- Listing quantity, buyer quantity, and seller quantity cannot overlap.
- Unit price and all fees are the values shown and authorized for that
  transaction revision.
- Fees, currency credits, and item credits sum through one transaction receipt.
- Commit of all authoritative resources or durable reconciliation must precede
  player success.
- Reversal cannot manufacture currency or assets and cannot erase an
  unauthorized duplicate grant.
- Unknown item/currency/schema versions are quarantined, not partially applied.

The transaction must expose enough data for buyer/seller support to verify
the final economic result without revealing private internal accounting.

## 11. Price discovery and trust

Discovery may include current listings, category or asset summaries, available
quantity, and server-confirmed prices. Exact ranking, search, sorting,
history, and caching are TBD.

Player-facing price discovery must:

- Clearly label whether a value is current ask, last committed sale, or
  derived summary.
- Distinguish nominal price from net proceeds and fees once fee policy exists.
- Prevent stale or cached listings from appearing purchasable at an old price
  without revalidation.
- Prevent low-risk-looking quantities or prices from hiding unavailable assets,
  restrictions, or scam-like terms.
- Present stable reason codes for full, stale, expired, unavailable, restricted,
  or cancelled listings.
- Avoid exposing hidden account identifiers, private wallet state, or more
  transaction history than the privacy policy allows.
- Use timestamps and state versions consistently across list and detail views.

Historical prices are descriptive, not guarantees. Market data availability,
sampling, aggregation, privacy, and retention are TBD under Telemetry and
Economy.

## 12. Abuse and fraud controls

The following threats require server controls and Security/Moderation review:

- Replay or duplicate purchase/cancellation requests.
- Same-key/different-payload and stale revision requests.
- Client or mod impersonating identity, seller, buyer, item, or currency.
- Forged asset/quantity/ownership, unsupported schema, or poisoned metadata.
- Race conditions between purchase, cancellation, expiry, suspension, and
  inventory/currency changes.
- Alternate-account, party, or companion-assisted self-dealing.
- Coordinated wash trading or artificial volume to manipulate discovery.
- Automated scraping, bot purchase, listing rotation, or one-player
  concentration.
- Fee evasion, refund abuse, reversal abuse, and duplicate grants.
- Listing spam, prohibited assets, misleading quantities, or off-platform
  payment solicitation.
- Privilege misuse by moderators or support staff.
- Telemetry spoofing or removing audit records.

Candidate controls include authorization, quantity and rate limits, identity
correlation, cooldowns, anomaly detection, market holds, reversible
transactions, and manual escalation. Numeric thresholds and exact enforcement
must remain TBD until Security, Economy, and Product owners approve them.

Moderation actions must suspend rather than silently mutate authoritative
market, wallet, or inventory state. Releasing, canceling, or restoring affected
listings requires auditable approval and idempotent action keys.

## 13. State and API invariants

Every operation must:

- Authenticate the principal and authorize each account/character/action
  pairing.
- Use a stable operation key and server transaction identity.
- Validate content and schema revisions before lookup or mutation.
- Reject stale state or expose it as a new preview instead of applying it.
- Return the original logical result for an identical retry.
- Produce a durable receipt or reconciliation state.
- Never let the raid server or client become a market persistence authority.
- Never expose settlement keys or internal inventory records as the primary
  player-facing state.

Candidate API operations:

```text
CreateListing(principal, listing_preview, idempotency_key)
GetListing(principal, listing_id, read_revision)
SearchListings(principal, query, paging_revision)
CancelListing(principal, listing_id, state_revision, idempotency_key)
PurchaseListing(principal, listing_id, quantity, state_revision, idempotency_key)
GetMarketReceipt(principal, transaction_id)
ReconcileMarketTransaction(operator_context, transaction_id, action_key)
```

Exact schemas, transport, paging, authorization, and infrastructure are TBD.

## 14. Tests

### Unit tests

- Listing create, update, cancel, expiry, suspension, and terminal states.
- Partial and whole-quantity validation.
- Currency, price, quantity, fee, and schema validation.
- Same-key/same-payload and same-key/different-payload behavior.
- Concurrent cancellation/purchase/expiry precedence.
- Purchase, cancellation, expiry, and reversal idempotency.
- Stale listing revision and expired listing rejection.
- Unauthorized, mismatched, or revoked identity rejection.
- Unknown asset/currency/schema quarantine.

### Integration tests

- Identity through listing creation and purchase.
- Inventory reservation/transfer through Marketplace settlement.
- Economy debit/credit/fee behavior through approved Economy contract.
- Persistence receipt, pending/reconciled, commit, reject, and reversal flows.
- Listing discovery after create, cancel, expiry, sale, and suspension.
- Timeout and retry across buyer, seller, and market services.
- Support receipt lookup and reconciliation correlation.
- Crash/restart at every state boundary.

### Multiplayer/concurrency tests

- Multiple buyers purchase the remaining quantity concurrently.
- Seller cancels while purchase is in flight.
- Expiry races purchase and cancellation.
- Duplicate requests arrive late or through different transport channels.
- Long latency and repeated backend delivery.
- Two listings attempt to reserve the same asset or quantity.
- Market operations coincide with inventory, extraction, or raid disconnect.

### Load and resilience tests

Numeric budgets are **TBD**. Evidence must cover discovery latency,
listing/purchase throughput, reservation contention, settlement retry volume,
reconciliation backlog, cache stale-read behavior, and failure isolation.

### Security and abuse tests

- Replay, stale sequence, mismatched key, and forged state revision.
- Buyer/seller identity substitution and account/character mismatch.
- Forged item, quantity, ownership, currency, price, and fee requests.
- Duplicate currency debit/credit or inventory grant.
- Self-deal, wash-trade, bot, and concentration patterns.
- Moderator/support overreach and unauthorized reversal.
- Listing spam and malformed or prohibited metadata.
- Recovery/rollback cases that must not convert ambiguity into success.

## 15. Telemetry

Minimum server-originated event families:

- `market_listing_created`
- `market_listing_cancelled`
- `market_listing_expired`
- `market_listing_suspended`
- `market_listing_changed`
- `market_purchase_requested`
- `market_purchase_committed`
- `market_purchase_rejected`
- `market_purchase_pending`
- `market_purchase_reconciled`
- `market_purchase_reversed`
- `market_discovery_result`
- `market_abuse_signal`

Events should correlate transaction ID, listing ID, stable account/character
identity policy, asset category/ID policy, quantity, currency ID where
approved, fee policy reference, listing and transaction state revisions,
idempotency key, reason code, server sequence/time, and correlation with
Inventory and Economy receipts.

Minimum metrics:

- Listing create/cancel/expire/suspend counts and age.
- Purchase accepted, pending, rejected, reconciled, reversed, and duplicate
  attempt counts.
- Settlement latency and reconciliation backlog/age.
- Stale, mismatched-key, replay, and concurrency rejection counts.
- Listing and purchase throughput.
- Asset/currency settlement divergence or orphaned reservation counts.
- Abuse/risk hold and release counts.
- Discovery latency and cache freshness.

Sampling, privacy, retention, cardinality, dashboards, alerts, and numeric
thresholds remain **TBD** under Telemetry and Operations.

## 16. Balancing and decision variables

| Variable | Purpose | Decision owner |
|---|---|---|
| Currencies and exchangeability | Define valid market payment assets | Economy |
| Listing/sale fees and recipients | Fund sinks or service policy | Economy, Product |
| Price and quantity precision | Define representable and exact values | Economy, Inventory |
| Listing duration and expiry cadence | Define lifecycle and cleanup cost | Marketplace, Economy, Product |
| Listing/transaction limits | Bound capacity and abuse exposure | Marketplace, Economy, Security |
| Partial purchase/quantity policy | Define fill and cancellation behavior | Economy, Inventory, Product |
| Listing update/price-lock policy | Define buyer preview guarantees | Marketplace, Economy |
| Reservation vs. post-sale inventory transfer | Define asset availability and race behavior | Inventory, Marketplace |
| Reversal/refund/dispute policy | Define remediation after failures or reports | Economy, Persistence, Security |
| Seller/buyer eligibility | Restrict account/character or progression state | Identity, Economy, Security |
| Discovery history and aggregation | Define player trust and data privacy | Marketplace, Telemetry, Security |
| Infrastructure and capacity | Choose and size durable market services | Persistence, Operations |
| Numeric performance and availability budgets | Set implementation and alert targets | Performance, Operations |

## 17. Acceptance summary

1. Listing states and race precedence are owner-approved and testable.
2. Purchase/cancellation/expiry are idempotent and never produce duplicate or
   partial settlement.
3. Currency and asset settlement is atomic or durably reconcilable.
4. Economy Foundation dependencies are resolved; no balance values are
   invented here.
5. Identity, inventory, persistence, and infrastructure remain owned by their
   designated subsystems.
6. Fees, limits, currency, identity, and infrastructure are explicitly marked
   TBD until approved.
7. Player-facing price and outcome states are stale-aware and trust-preserving.
8. Abuse controls, test evidence, telemetry, and reconciliation procedures are
   present for security review.

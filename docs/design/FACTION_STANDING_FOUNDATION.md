# Faction Standing Foundation

**Status:** Proposal for review; not implemented or approved canon  
**Owner:** Faction Standing (#21)  
**Dependencies:** Quests and Progression (#20), Persistence and Data (#27),
Identity (#26), Raid and Extraction Lifecycle (#15), Backend APIs (#33),
World and Narrative (#37), Content Definitions and Balance (#44)

## Purpose and player experience

Standing represents a particular group's response to a player's verified
conduct, not the player's moral worth or an exclusive character class. It
provides legible, recoverable access to optional relationships and opportunities
while preserving the risk of taking a side in a specific dispute. This is a
proposed contract, not authorization to implement or produce faction content.

Players should be able to:

- See their current relationship, the causes of changes, access requirements,
  and practical routes to repair a damaged relationship.
- Make informed choices with distinct costs and opportunities rather than
  discover an irreversible penalty after a concealed calculation.
- Work with multiple groups or remain unaffiliated, subject to the particular
  commitments they knowingly accept.
- Understand which changes are provisional during a raid and which are durable.
- Continue to participate in the core raid and extraction loop without a
  particular allegiance.

### User stories

1. As a player, I can inspect why an opportunity is available or denied and
   what I can do to regain eligibility.
2. Before accepting a consequential contract, I can see its known participants,
   commitments and possible standing consequences, including uncertainty
   explicitly disclosed by approved content.
3. After a validated outcome, I can see the confirmed change or a pending
   settlement status, rather than a client-predicted grant presented as final.
4. If I change my approach, I can repair standing through available, distinct
   activities without erasing the history of earlier decisions.
5. As an operator, I can trace a disputed change to an authoritative source,
   rule version and auditable correction.

## Identity and world constraints

All social blocs in `docs/world/WORLD_FOUNDATION.md`, including the Habitat
Compact, Transit Guilds, Independent Worksite Leagues, Mission Archive /
Earthwarders, and unaffiliated households and crews, are **unapproved
candidates**, not canon or a production roster. Their names are provisional
labels, not stable production IDs. World and Narrative owns approval, identity,
membership, naming and any change to those identities; Content Definitions
owns validated references to approved identities. A proposed standing target
needs a stable opaque ID, approval status, scope and version before use. Do not
derive a faction ID from a display name or map a person to a faction from
appearance, occupation, location, family, or an assumed culture.

Membership can overlap and change. A player can have independent relationships
with several approved targets; a faction's standing is not an assertion that
all its members share an attitude. Unaffiliated people need not form a single
organization or share a standing track. Local contacts and their access rules
require explicit approved identities and scope. No automatic rivalries,
inherited guilt, cultural stereotypes, fixed player classes, or copied factions
are implied by candidate labels.

## Standing, access and reversibility

Each approved standing target has an independent, bounded standing value for
an eligible subject. Display bands may summarize that value, but are derived
from versioned rules rather than separately mutable ranks. The exact value
scale, initial state, band names and boundaries are **TBD**. This document
does not decide whether the subject is an account, character, or another
identity: Identity, Persistence and product must select and publish that scope
before implementation. No sharing, inheritance, reset or transfer between
subjects is assumed. Subject scope is fixed per approved rule version and a
scope change requires an explicit migration and player communication.

An access decision combines the **committed** standing snapshot with the
requested action's approved requirements and any independently authoritative
conditions, such as a quest commitment. Standing is neither membership nor a
universal permission. A sufficiently positive value alone does not grant an
item, bypass other checks, or create a reward. Thresholds, rewards,
progression paths, duration and exclusivity rules are **TBD**. Content must
provide a player-readable reason and a feasible alternative or repair route for
each meaningful standing restriction; balance and narrative review must check
that routes remain available at the lowest supported standing.

Positive and negative changes are governed by explicit, reviewed rules.
Reversal means a player can move back toward eligibility through legitimate
play; it does not mean a button undoes consequences, that identical work
always cancels them, or that a historical event is deleted. Caps, decay,
cooldowns, repeatability and repair costs are **TBD** and cannot silently make
recovery impossible. If a target is retired, changed or a repair route becomes
unavailable, Content, World and Persistence must approve and communicate a
replacement or migration rather than strand affected players. Any emergency
correction uses an audited compensating entry, not a rewritten history.

Standing restrictions must not make a player unable to enter the core loop or
use a viable extraction route. Raid/Extraction owns physical availability and
eligibility: standing-gated optional access must not invalidate an already
authorized extraction in progress. How other in-progress permissions react to
change must be explicitly approved by the relevant owner and disclosed.

## Meaningful choices, not a dominant allegiance

As an illustrative **unapproved** dispute, a player might choose between
delivering a contested component to a habitat repair contact, honoring a
transport commitment, or helping its worksite claimant document the claim.
Each can advance a different legitimate concern and incur an opportunity cost;
none implies any candidate group is good, evil or universally opposed. A
neutral investigation or non-faction route should remain possible where the
content supports it. Specific factions, outcomes, benefits and magnitudes are
not approved by this example.

- A contract must disclose known exclusive obligations and known affected
  standing targets before acceptance; a player can decline it.
- Completing one target's work does not automatically penalize another. An
  authored cross-target consequence requires a specific, disclosed,
  independently validated rule and narrative justification.
- Trade-offs should change *which* opportunities and information are
  available, not grant one group the best outcome in every activity. No
  faction-only reward or progression path is approved here.
- Balance review must compare expected opportunity costs, recovery routes and
  access across solo and group play; investigate if one path dominates or
  conflict can be bypassed without the intended cost. Exact metrics and
  acceptance thresholds are **TBD**.

## State and data model

```mermaid
stateDiagram-v2
    [*] --> Observed: trusted source submits event
    Observed --> Rejected: invalid / ineligible
    Observed --> Pending: validated; settlement prerequisite outstanding
    Observed --> Committed: validated; durable commit allowed
    Pending --> Committed: prerequisite confirmed and commit succeeds
    Pending --> Rejected: authoritative ineligible / cancelled
    Committed --> Corrected: audited compensating event committed
```

`Corrected` preserves the original entry and records the compensation. A
retry returns the prior receipt; it does not traverse the state machine again.
Band and access changes are derived after a commit, not independent states.
An unresolved prerequisite remains pending and is never represented as success.

Conceptual records, with storage schema and retention **TBD**:

| Record | Minimum fields | Authority |
|---|---|---|
| Approved target definition | opaque ID, identity/scope reference, approval and content version, status | World and Narrative; Content Definitions validates references |
| Source event | producer, immutable event ID and type/version, subject, affected target references, authoritative outcome/evidence reference, occurrence time, relevant raid/result reference, rule/config version | Originating system |
| Standing rule | rule ID/version, accepted source type, eligibility and target mapping, change/bounds, disclosure and access/repair references | Faction Standing; authored and published through Content Definitions |
| Standing ledger entry | subject and target IDs, source event ID, rule version, before/change/after, commit sequence, status, idempotency key and correction reference | Faction Standing semantics; Persistence durable record |
| Snapshot | subject and target IDs, committed value, derived band, revision, rule/content version | Derived from committed ledger by Faction Standing |
| Access decision | subject, target, action, allow/deny/unavailable, reason, snapshot revision and evaluated rule version | Faction Standing for standing predicate; action owner for final authorization |

History visibility, granularity and retention require privacy and security
review. Players see their own relevant history and reasons; other players'
standing is not exposed without an approved policy. Subject identity, rule
versions and event IDs are stable references, not presentation strings.

## Authoritative inputs and settlement

Only authenticated, authorized producers may submit source facts. The
Faction Standing rule engine decides if a fact has an approved effect; a
producer cannot submit an arbitrary standing delta. Required candidate inputs:

| Input | Fact authority | Standing handling |
|---|---|---|
| Objective or commitment outcome | Quests and Progression | Consume a finalized, uniquely identified objective/commitment outcome; do not infer completion from a client claim. |
| Raid conduct or interaction | Dedicated server and relevant Interaction, Combat or Raid owner | Consume validated facts only when an approved rule identifies attribution and settlement eligibility. A hostile action is not automatically a faction penalty. |
| Participant terminal outcome | Raid/Extraction | Use the immutable participant `RaidResult`, result version and settlement reference to resolve raid-dependent facts. Do not invent a separate death, disconnect or extraction policy. |
| Repair or other non-raid activity | Owner of the validated activity | Accept a finalized eligible outcome with a unique source ID; no client-issued grant. |
| Correction | Authorized support/operations workflow with Faction Standing and Persistence approval | Append an idempotent, reasoned compensation linked to the original entry; audit actor and authorization. |

Rules must explicitly specify whether a fact is independently durable or
requires terminal raid settlement. For raid-dependent facts, stage until the
authoritative terminal outcome and the prerequisite durable settlement are
confirmed. Extracted, killed, abandoned, disconnected, aborted and server-stop
outcomes follow approved Raid/Persistence and authored eligibility rules; no
outcome here automatically grants or removes standing. If recovery or outcome
is unresolved, remain pending. A rejected or cancelled fact produces no
change. When quest and raid sources describe the same underlying action, an
approved canonical source and effect identity must prevent double credit.

The durable unit must atomically record the deduplication key, ledger entries
and snapshot revision, or use a Persistence-approved recoverable state machine
with equivalent exactly-once *effect*. Deduplicate on producer namespace,
immutable source event ID, subject, target and approved effect identity; retries
with the same key and payload return the original receipt, while a key reused
with different payload is rejected and audited. One source may have multiple
explicitly authored target effects, each applied at most once. Apply concurrent
events in a Persistence-assigned per-subject/target sequence, using the
versioned rule and bounds at commit; duplicates, delayed delivery and recovery
must converge on the same recorded order. Cross-target all-or-nothing behavior
or a durable reconciliation protocol must be agreed with Persistence before
any multi-target rule is enabled. Never claim an uncommitted effect as durable.

## API, networking and ownership

These are proposed logical contracts, not existing endpoints:

```text
SubmitStandingFact(authenticated_producer, source_event)
  -> rejected(reason) | pending(receipt) | committed(receipt, revision)
GetStanding(authenticated_subject, target_id) -> snapshot, visible_history
EvaluateStandingAccess(subject, target_id, action, context)
  -> allow | deny(reason, requirements) | unavailable; revision, rule_version
RequestStandingCorrection(authorized_operator, original_entry, reason, key)
  -> denied | pending(receipt) | committed(receipt)
```

Faction Standing owns validation of its rule and effect semantics, standing
queries, ledger interpretation and the standing predicate. Quests owns
objective facts and quest progression; Raid owns raid results and
extraction; Inventory/Loot and Economy own their respective grants and
transactions. Faction Standing cannot grant those rewards or directly write
their state. Persistence owns durable storage, transactional consistency,
schema evolution, backup, restore and recovery. Backend APIs owns service
conventions and administrative integration; Identity owns authentication and
subject mapping; Security owns authorization review. Content Definitions
publishes validated versioned data, with World approval for target identity.
No new backend service, database technology or deployment is assumed.

The dedicated server validates raid-local facts and uses authenticated
server-to-backend calls; clients may request actions and read their permitted
standing, but cannot author facts, alter standing, or issue access grants. Only
authorized action owners perform the final permission check, including
non-standing conditions. Replicate only authorized, relevant standing/access
presentation data, not another player's private history or a complete ledger.

For an access attempt, the action owner obtains a decision against a committed
revision and version, and revalidates at the owning action's commit boundary;
it must not authorize from a stale client display. If the standing service is
unavailable or the revision is unverifiable, deny or defer **standing-gated
optional** actions with a retryable explanation; never invent eligibility.
The core-loop and extraction protections above still apply. Admission and
in-progress rules, query caching and failure behavior require joint approval
with action, Raid, Persistence and Networking owners.

## Persistence, recovery and player feedback

The server pins approved event/rule versions so a later balance update does not
silently reinterpret already committed history. Rule rollout, migration,
rollback and in-flight event handling require a version compatibility plan;
unsupported or unapproved data is quarantined, not guessed. Persistence
recovers pending events and commit receipts after crashes, deduplicates replay,
and reconciles cross-system settlement; snapshots can be rebuilt from the
ledger without emitting new gameplay effects. Restore must preserve the
deduplication and correction records together with the state they protect.

UI distinguishes pending, confirmed, rejected and corrected outcomes, showing
the target, readable reason, actual confirmed change, resulting band/access
impact, and available repair information. Preview consequences are labeled
as possible and never imply settlement. If a target or event is deliberately
undisclosed for narrative reasons, the content must disclose that uncertainty
before commitment and reveal a useful reason after confirmation, subject to
approved privacy and narrative rules. Accessibility and localization owners
review the presentation.

## Edge cases and abuse

- Duplicate, reordered or replayed events: retain recorded ordering and apply
  each approved effect at most once; mismatched payloads are rejected.
- Crash or network timeout at any commit stage: return pending until recovery
  determines the durable result; a retry returns the original receipt.
- Two simultaneous actions cross a band boundary: serialize committed
  mutations and revalidate permission at the action's commit boundary.
- A raid ends while an interaction or quest fact is in flight: resolve only
  from the owning system's finalized fact and Raid result; unresolved stays
  pending.
- A participant disconnects or a server aborts: apply only the approved
  terminal and settlement policies, never infer a successful extraction.
- Content removal, faction rename, split/merge, subject-scope change, or rule
  rollback: preserve stable references and audit history; require reviewed
  mapping, recovery paths, migration and player communication.
- A party performs an action: attribute credit or consequences only under an
  approved participant-specific rule; proximity or party membership alone
  does not establish responsibility.
- Forged source, impersonated subject, arbitrary delta, stale permission,
  client replay or administrative tampering: reject unauthorized requests,
  constrain permissions, log attributable attempts and audit corrections.
- Repeated trivial events, collusion or deliberate farming: tune eligible
  sources and repeat rules, monitor anomalies, and preserve legitimate repair
  routes; caps or cooldowns cannot silently create permanent lockout.
- Lost settlement messages or contradictory authoritative facts: reconcile
  through source owners and Persistence; do not fabricate a result or silently
  discard a committed entry.

## Performance and balance requirements

No latency, throughput, storage, replication, retention or availability
numbers are approved: all are **TBD** with Performance, Networking,
Persistence and Backend owners. Before implementation, agree measured
per-operation budgets for standing reads, permission checks, event processing,
settlement backlog and recovery, including peak concurrent raid and retry
loads. Standing queries must not block authoritative raid ticks on remote I/O;
bounded asynchronous evaluation and safe unavailable behavior are required.
Measure p95/p99 latency, queue age, duplicate/conflict rates, storage growth,
reconciliation failures and replication cost without logging unnecessary
personal data. Telemetry is observational, not an authority.

Balancing variables **TBD** include initial value, bounds, event effects,
standing thresholds and bands, repair opportunity/cost, repetition limits,
decay, commitments, rewards and progression. Changes require versioned
simulation and review for recovery, access parity and dominant strategies.

## Acceptance and blocking decisions

Before implementation, QA and the owners must agree runnable evidence for:

- Independently changed faction tracks, overlapping identities, neutral play,
  disclosed cross-target consequences and recovery from minimum standing.
- Client forgery, unauthorized producers, replay, key/payload conflict,
  duplicate quest/raid facts and simultaneous permission changes.
- Extracted, killed, disconnected, abandoned and aborted result policies;
  pending prerequisites, delayed events, crash/retry, restore and correction.
- Atomic or recoverable multi-target effects, rule version rollout/rollback,
  removed targets and rebuilding snapshots without duplicate effects.
- Multiplayer attribution, privacy, stale UI versus authoritative access,
  unavailable service behavior and continued viable core extraction.
- Accessible explanations and balance tests demonstrating meaningful
  alternatives rather than a single dominant allegiance.

Blocked decisions include approved faction identities and relationships;
subject scope; source event and quest/result contracts; death and disconnect
eligibility; exact transaction/reconciliation and migration protocols; access
failure and in-progress policies; privacy and audit retention; numeric
performance budgets; and all thresholds, rewards and progression. Ownership
and implementation depend on the architecture gates in
`docs/architecture/SWARM_BASELINE.md`; this proposal supplies no implementation
or beta-readiness claim.

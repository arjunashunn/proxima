# Quests and Progression Foundation

**Status:** Proposed design and interface contract; not implemented or approved

**Owner:** Quests and Progression (#20)

**Scope:** Player goals, objective evaluation, durable progression and reward entitlement handoff for an authoritative PvPvE extraction game

This is a foundation for review, not permission to implement or generate a
content catalog. It follows the planning gates and ownership rules in
`docs/architecture/SWARM_BASELINE.md`. All numeric targets and tuning values,
including content counts, durations, thresholds, limits, reward amounts,
performance budgets and telemetry targets, are **TBD**. The content-generation
prompt's proposed counts are not approved production targets.

## Purpose and player experience

Progression should help players choose what to try next, recognize what they
learned, and retain a meaningful direction after a setback. It must not turn
raids into mandatory chores or require repetition solely to fill a bar.

The proposed **Fieldwork** contract frames a goal as a question the player
chooses to investigate, a set of observable ways to make headway, and a
practical outcome. It is a reusable design grammar, not a predetermined story,
faction, location, mission chain, or content count. World and Narrative (#37)
owns setting and story; individual examples below describe mechanics only.

Player commitments:

- Before accepting, show the goal, location or discovery requirements, eligible
  actions, relevant risks, persistence condition, optional alternatives, and
  reward preview. Explicitly label unknown information and changes.
- Support more than one viable play style where the authored situation permits:
  observing, navigating, interacting, cooperating, or confronting threats.
  Alternative actions may serve the same objective; they do not have to pay
  identically. Avoid forced combat as the universal route.
- Let a player pursue a self-directed raid without accepting a quest. No daily
  attendance, streak, expiring essential unlock, or artificial busywork is
  required to keep fundamental progression accessible.
- Distinguish an in-raid observation from durable progress and from a delivered
  reward. Do not promise retention on death, disconnection, or server failure
  until the Raid and Persistence owners approve the relevant outcome policy.
- A completed goal should unlock a meaningful choice, capability, context, or
  optional cosmetic or material reward, subject to the owning systems' approval;
  power and economy changes are not decided here.

## Player stories and loops

- As a new player, I can select a clearly described, achievable near-term goal
  and understand what I must do and whether I must extract.
- As a player with little time, I can stop, abandon an optional goal, or take an
  alternate route without losing already committed progress or access to the
  main game.
- As a returning or recently eliminated player, I can see what remains mine and
  pick a feasible next action without replaying previously committed steps.
- As a squad member, I can see which contributions are personal and which are
  shared before committing; another participant's action never silently grants
  progress against an undisclosed rule.
- As a content designer, I can author distinct objectives and validate their
  outcomes without directly changing player accounts or inventing world canon.

| Horizon | Player loop | Meaningful payoff and guardrail |
|---|---|---|
| Near term: an encounter or raid | Choose an optional question; inspect its readable action and risk; try an eligible route; receive server-confirmed provisional feedback; extract or otherwise finish under its stated persistence rule. | Learn the situation and see a clear result. The player can leave with partial eligible headway where the authored and approved policy permits; provisional actions are never shown as durable. |
| Mid term: a bounded project across raids | Select a **Fieldwork project** with a finite, authored set of distinct outcomes; pursue its available goals in a chosen order where dependencies permit; review committed evidence and choose a next goal. | A finished project opens an approved choice or useful context. Alternatives can satisfy an outcome without requiring every variant; no endless counter or hidden mandatory repetition. |
| Long term: a personal portfolio | Revisit completed projects and their outcomes; choose among newly available, optional projects or specializations supported by the content and owning systems. | A durable record of decisions and optional new opportunities, not a perpetual power ladder or requirement to complete the catalog. Availability and compatibility depend on approved account, faction and narrative rules. |

Illustrative mechanic only: a project asks the player to establish whether a
route can be used. An authored outcome may accept either a validated survey
interaction or an approved alternate observation. The briefing states whether
the evidence must be extracted. Both alternatives fill the same outcome, not
two obligatory tasks. Locations, events, descriptions, rewards, thresholds and
story are deliberately unspecified.

## Goal clarity, choice and re-entry

The goal view must show prerequisites and why a goal is locked; accessible
plain-language steps, objective progress and required extraction condition;
personal/shared contribution rules; reward preview and delivery status; and
whether progress is provisional, committed, pending reconciliation, or
unavailable. Provide localized text and non-color-only status cues through
UI/UX (#43) and Accessibility and Localization (#48). Never reveal hidden
world details beyond the content's approved discovery policy; describe a
discovery condition rather than a false precise location.

Players can pin or unpin goals for presentation, and abandon an optional active
goal with a clear confirmation of what is preserved. Abandonment stops future
evaluation for that goal but never deletes completed outcomes or already
earned entitlements. Reactivation restores committed objective state; it does
not replay rewards. Pinning is not acceptance, and abandoning cannot reverse a
downstream entitlement. Availability, simultaneous active-goal limits and
whether a particular mutually exclusive choice is reversible are **TBD** and
must be disclosed before commitment.

After a setback, the re-entry view separates confirmed retained progress,
raid-local progress whose fate is pending, and any lost progress, with the
reason and a viable next step. It offers an optional lower-risk eligible goal
or a return to free play; it does not prescribe loadouts or issue items.
Already committed outcomes never decay for inactivity. Catch-up must mean
access to relevant current goals and alternate routes, not hidden progress
grants, forced repetition, or punishment for absence. Any resource assistance,
power normalization, time-limited content access, and historical content
migration require Economy, Account, LiveOps and Product approval; none is
promised here.

## State and invariants

```mermaid
stateDiagram-v2
    [*] --> Locked
    Locked --> Available: prerequisites met
    Available --> Active: player accepts
    Active --> Available: abandon optional goal
    Active --> CompletionPending: eligible outcomes observed
    CompletionPending --> Active: observations not retained or invalid
    CompletionPending --> Completed: authoritative progress committed
    Completed --> [*]
```

In-raid observations are provisional evidence, not a second durable completion
state. An approved immediate-commit objective may become durable before the
raid ends; an extraction-gated objective requires an authoritative eligible
RaidResult. For any other terminal outcome, use the authored policy only after
the Raid and Persistence owners approve it. On unknown or aborted outcomes,
hold evidence for reconciliation rather than silently granting or deleting it.
If eligible evidence for an immediate-commit goal cannot be durably delivered,
show pending rather than committed. Completion and reward delivery are separate:
completion persists while its reward entitlement is pending, delivered, or
under reconciliation. A retry or abandonment cannot make it eligible twice.

Project completion requires its authored finite set of required outcomes, with
alternative branches evaluated as specified. It cannot depend on consuming an
unbounded supply of objectives. Evaluation must use the goal definition and
policy version pinned at acceptance; a published migration may explicitly
supersede it as described below.

## Ownership and data contract

| Domain | Authoritative owner and boundary |
|---|---|
| Goal definition, availability evaluation, objective state, completion and entitlement intent | Quests and Progression (#20); never owns items, currency, faction standing, identity or raid outcomes. |
| Machine-readable content schema, stable IDs, validation, versioned delivery and tuning | Content Definitions and Balance (#44), with LiveOps (#36); Quest owns behavioral semantics and approves changes to them. |
| Account and character identity, access and lifecycle | Identity and Accounts (#26); progression consumes an authorized subject and approved account/character scope. Scope, merges, deletion and recovery policies are **TBD**. |
| Raid events, participant membership and terminal result | Dedicated authoritative raid server and Raid and Extraction Lifecycle (#15); progression consumes verified server-origin evidence and immutable results, never client claims. |
| Durable storage, concurrency, backup, restore and schema migration | Persistence and Data (#27), with Backend APIs (#33); Quest owns logical records and requests changes through the agreed transactional boundary. |
| Reward grant mechanics, inventory and economic settlement | Loot and Rewards (#14), Inventory (#11), Economy and Pricing (#24) and Persistence; Quest issues an entitlement intent and consumes a receipt, never mutates balances or inventories. Currency and item policies are **TBD**. |
| Standing and faction eligibility | Faction Standing (#21); Quest consumes approved eligibility and sends an idempotent intent or event as agreed. Standing effects and rules are **TBD**. |
| Setting, character, dialogue and story constraints | World and Narrative (#37); narrative content, consequences and exclusivity are **TBD**. |

Proposed logical records, with storage layout and wire format **TBD**:

- **ProjectDefinition:** stable ID and version, localized presentation keys,
  finite outcome graph, prerequisites, optionality, alternatives and approved
  narrative references.
- **GoalDefinition:** stable ID and version, project reference, visibility and
  acceptance rules, objective predicates and permitted evidence types,
  contribution policy, persistence condition, reward entitlement references
  and accessibility/localization keys.
- **ProgressRecord:** authorized subject and scope, project/goal IDs and pinned
  versions, acceptance state, committed outcome set, revision, timestamps,
  completion and migration references. Progress values are bounded by the
  authored objective; any numeric threshold is **TBD**.
- **Evidence:** unique server-origin event ID, event/schema version, raid and
  participant identifiers, authoritative occurrence ordering, source and
  eligible contribution references, and a result or settlement reference when
  required. Minimize payload and retain only approved audit data.
- **Entitlement:** stable entitlement ID, subject, goal completion ID, approved
  reward definition/version, grant idempotency key and delivery/reconciliation
  status with owning-service receipt.

Content validation must reject cyclic prerequisites, unreachable required
outcomes, undefined alternatives, unsupported evidence or persistence rules,
missing IDs/localization, incompatible reward references, and objectives
without a bounded completion condition or disclosed contribution policy.
Content owners also review distinctiveness and player value; a count alone is
not acceptance. Thresholds, reward formulas, rarity and loot tables are owned
and approved elsewhere and remain **TBD**.

## Authority, API and persistence proposal

The following are logical interfaces, not implemented endpoints or a protocol
decision. All requests carry an authorized identity or service context and
schema version; mutation requests also carry a stable idempotency key.

```text
ListGoals(subject) -> available/locked/active/completed views and reasons
AcceptGoal(subject, goal_id, definition_version, key) -> receipt or denial
AbandonGoal(subject, goal_id, key) -> receipt or denial
RecordEvidence(verified_server_event, key) -> accepted/pending/rejected receipt
ApplyRaidResult(verified_raid_result, key) -> progress receipt or reconciliation
GetProgress(subject, revision) -> authoritative progress and entitlement states
SubmitEntitlement(completion_id, entitlement, key) -> grant receipt or pending
```

The client requests and renders only; it cannot author evidence, complete
goals, choose an outcome policy, or grant rewards. The raid server validates
in-world interactions and participant membership, emits uniquely identified
evidence, and provides the Raid owner’s final result. Progression validates
event origin, subject, goal version, predicate, eligibility and applicable
result. The backend persists the evidence application, progress revision and
completion/entitlement intent atomically, or through an approved durable
equivalent with explicit reconciliation. A durable outbox/inbox or equivalent
delivers entitlement intents to the owning reward service; completion alone
must not be represented as a delivered reward. Item and currency grants follow
the Loot/Inventory/Economy settlement contracts, including their receipts.

At-least-once delivery must converge to one logical application. Stable keys
bind subject, goal/completion, source event or result and payload; replay of the
same key and payload returns the original receipt, while a changed payload
under that key is rejected or quarantined. Distinct event IDs for the same
underlying contribution must not count twice: source-specific uniqueness rules
are part of each validated objective definition. Concurrent actions use
conditional revisions or equivalent serialization. Out-of-order evidence and
results are held or reconciled deterministically; they cannot bypass a
prerequisite or convert an unknown terminal outcome into success. Retain the
deduplication and audit records for an approved **TBD** period.

Server-confirmed raid feedback can be shown promptly as provisional. Durable
commit and entitlement delivery require their respective authoritative receipts.
No synchronous backend round trip may block the raid simulation tick.
Disconnection, timeout, retry, or crash must resume from durable state and
return the same logical outcome. If result or reward ownership is ambiguous,
show pending and reconcile rather than inventing a grant or claiming failure.

### Content changes and recovery

Active goals retain pinned semantics across rollout and rollback until a
reviewed migration explicitly maps old goal IDs, outcomes and entitlements to
a compatible version. The migration must preserve committed progress and
already issued rewards, be idempotent, auditable and reversible where safe,
and explain changed availability to players. Removed or broken content is
paused and surfaced with a reason; the player is offered an approved
alternative rather than required to repeat committed work. Reversal must not
revoke delivered rewards without a separately approved owner policy. Account
deletion, restoration and cross-scope merges remain subject to Account,
Persistence, Security and privacy decisions.

## Multiplayer and edge cases

- A goal declares personal or shared credit and the qualifying participation
  rule before acceptance. Server-verified participants receive credit only under
  that rule; party membership alone is not evidence. Joining, leaving, death
  and reconnect use membership at the authoritative event and approved result
  policy. Exact sharing, proximity and contribution thresholds are **TBD**.
- Simultaneous alternative actions complete their common outcome at most once.
  Different goals may consume the same verified event only if their definitions
  explicitly permit it; event use cannot multiply the same entitlement.
- If an event arrives before acceptance, is outside its valid raid or scope, or
  references an unsupported definition, reject or quarantine it; do not
  retroactively credit it unless a separately approved migration requires it.
- If completion races abandonment, serialize against the progress revision:
  whichever commits first determines whether that event is eligible; committed
  progress and entitlement are never erased.
- An extraction/elimination race follows the Raid owner's terminal result,
  not a locally inferred outcome. Lost, duplicated or delayed result delivery
  remains pending until reconciled.
- A disconnected participant, server crash, invalid settlement, unavailable
  reward service, content rollback or account state change must not fabricate
  success, duplicate credit, silently lose committed progress, or disclose
  another player's progress. Explicit owner policy governs unresolved cases.

## Abuse, observability and acceptance

Threat review must cover forged client completion, spoofed server events or
subjects, replayed and reordered evidence, conflicting idempotency payloads,
repeated alternative actions, fabricated squad contribution, automated
low-value event farming, collusion and reward duplication. Authenticate and
authorize each boundary, rate-limit through approved security policy, and
quarantine anomalies without automatically punishing a player or discarding
earned progress. Security (#35) and Exploit Testing (#47) own response policy.

Telemetry (#34) receives versioned, privacy-reviewed events for goal exposure,
acceptance, abandonment, valid and rejected evidence, provisional-to-committed
transitions, completion, entitlement delivery, reconciliation and re-entry.
Use pseudonymous identifiers and approved minimization, access, retention and
sampling policies; do not send hidden narrative content or raw personal data
unnecessarily. Measure exposure-to-acceptance and acceptance-to-completion,
abandonment and reasons, alternative-route use, provisional reversals,
re-entry and subsequent engagement, settlement latency/failure, retries,
duplicates and reconciliation backlog. Segment by relevant goal version and
approved cohorts, with safeguards for small populations. Interpret completion
and time spent alongside usability research, not as proof that grind is fun.
All metric definitions, thresholds, retention and alert budgets are **TBD**.

Acceptance requires QA (#45), Security, Performance (#46), UI/UX and the
dependent owners to agree on executable tests and measurable **TBD** budgets:

- Validate finite content graphs, alternatives, missing prerequisites,
  localization and unsupported version rejection; verify a goal is readable
  before acceptance and free play remains available.
- Exercise alternative routes, partial project progress across raids,
  abandonment/reactivation and no-repeat re-entry; verify committed progress
  survives inactivity and provisional progress follows approved outcome rules.
- Exercise solo and squad membership changes, unauthorized clients, forged and
  duplicate events, cross-goal reuse, out-of-order results, simultaneous
  alternatives and completion/abandon races.
- Inject crashes and timeouts before and after progress commit, entitlement
  intent and reward receipt; replay results and recovery operations, including
  conflicting keys, to prove one logical completion and at most one grant.
- Test extraction, elimination, disconnect, abort and server-stop outcomes
  against the Raid and Persistence policies, including pending and recovery UI.
- Test content migration, rollback, removed content, account lifecycle and
  access control without losing committed progress or duplicating rewards.
- Profile objective evaluation, network traffic, persistent writes, contention,
  service outages and backlog recovery at agreed load; publish measured
  latency, throughput, memory, tick-impact and scale evidence against **TBD**
  budgets. Do not treat the repository's account/concurrency ambitions as
  demonstrated capacity.

## Decisions and dependencies before implementation

- **Account (#26), Persistence (#27), Backend (#33):** subject scope,
  authentication, transaction semantics, ordering, retention, recovery and
  migration; all policy and numeric targets **TBD**.
- **Raid (#15), Networking (#30):** authoritative event provenance, final-result
  semantics, evidence buffering and death/disconnect/abort/crash rules; **TBD**.
- **Loot (#14), Inventory (#11), Economy (#24):** entitlement schema, grant
  receipts, resource assistance, reward eligibility and economic balance;
  **TBD**.
- **Faction (#21), Narrative (#37):** standing effects, eligibility,
  consequences, canon and content approval; **TBD**.
- **Content (#44), LiveOps (#36), UI/UX (#43), Accessibility (#48):** schema,
  authoring and rollout, localization, presentation and content migration;
  **TBD**.
- **Product, QA (#45), Telemetry (#34), Security (#35), Performance (#46):**
  player-experience research, abuse controls, privacy, test environments and
  measurable targets; **TBD**.

These are cross-owner proposals, not changes to their systems. No progression,
reward, narrative, or infrastructure implementation is authorized by this
document.

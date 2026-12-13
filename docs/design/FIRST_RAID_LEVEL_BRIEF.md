# First Raid Level Brief

**Status:** Graybox proposal; setting and layout are unapproved  
**Scope:** One compact contested worksite aboard the generation ship for the first authoritative raid slice.

**Related contracts:** [World Foundation](../world/WORLD_FOUNDATION.md), [Raid Foundation](RAID_FOUNDATION_SPEC.md), [Network Foundation](../networking/NETWORK_FOUNDATION.md), [AI Systems Foundation](../ai/AI_SYSTEMS_FOUNDATION.md)

## Design intent

Create a small, learnable raid space where players can gather information before committing, choose between distinct routes, encounter one understandable hostile guard, and decide whether the value already carried justifies extraction or a deeper loot attempt. The space should support avoidance and repositioning as well as combat; the guard is not a mandatory fight or a gate that makes progress impossible.

The design uses only high-level extraction-shooter ideas: incomplete information, consequential risk/reward, and readable environmental choices. Its layout, worksite premise, and encounter are original proposals, not adaptations of any specific game or location.

## Assumptions and open parameters

- **Setting:** A contested service or materials worksite aboard the generation ship. Its exact purpose, ownership, operating history, pressure environment, and reason rival crews can enter remain to be established against the World Foundation.
- **Map assumptions — TBD:** Single connected shipboard play space; exact compartment, entry/spawn arrangement, orientation, verticality, environmental hazards, extraction fiction, and route permissions are undecided. Do not assume a planetary surface, Earth-normal gravity, or a particular transport technology.
- **Scale — TBD:** Overall dimensions, traversal times, player count, party size, spawn count, guard tuning, loot quantity, and server/performance budgets are not set here. Validate scale against the raid, networking, and performance owners before production.
- **Content assumptions — TBD:** Loot identities, capacity/encumbrance rules, access controls, extraction timings, guard sensory/tactical behavior, and whether both proposed exits are available in the first slice require owner approval.
- **Proposal boundary:** These are design requirements for a graybox, not approved canon or authorization to implement. No map, asset, or code production is specified.

## Spatial concept

Use a compact, mostly single-level worksite organized around a **transfer apron**: a broad but exposed central work area where cargo changes hands. A **screened inspection nook** overlooks part of the apron and offers a safe place to pause, observe the guard's current position, and compare the visible approaches. The nook should reveal useful information without revealing every loot or exit detail.

Three connected functional areas make the space legible:

1. **Approach vestibule:** A brief, sheltered arrival area with enough room to orient and inspect the first sightline before entering the contested work area.
2. **Transfer apron and inspection nook:** The central navigation landmark. The apron offers the direct route and the strongest exposure; the nook provides an observation angle and a way to plan, not a protected firing position with control of the whole map.
3. **Service loop and work bays:** A narrower perimeter route with intermittent views into the apron, connecting the approach to the work bays and proposed return points. Short branches lead to the primary parcel and optional salvage. Keep those branches connected; avoid one-way drops, hidden dead ends, or traversal that depends on an unapproved movement ability.

The composition should read as a small worksite at a glance: one obvious center, a visible long route, a less exposed alternative, and two meaningful destinations beyond the first decision. Use graybox silhouettes, openings, lighting contrast, and sightlines to communicate these relationships; no production art language is prescribed.

## Route and objective choices

| Choice | Intended advantage | Intended cost or risk |
|---|---|---|
| Cross the transfer apron | Shortest, easiest-to-read path between approach and work bays | The guard can see or contest the crossing; the player has fewer opportunities to break line of sight |
| Take the service loop | More concealment and opportunities to scout through controlled openings | Longer traversal and a narrower passage where the player must commit or turn back |
| Pause at the inspection nook | Learn the guard's visible location and choose a route before crossing | Observation costs time; the nook must not expose hidden AI state or guarantee a safe view of all routes |
| Search the secondary work bay | Adds optional salvage after the primary objective | Costs time and may require another exposed approach or a return through contested space |

Both principal routes should connect the approach, the central work area, and the loot/extraction network. They should differ in exposure and information, not in whether one is a secret mandatory answer. Players can retreat or change route after learning something new.

## Loot and extraction decision

Propose two loot opportunities with different commitment profiles:

- **Primary parcel:** A compact, clearly signposted objective in a work bay visible or inferable from the apron. It is the reliable “take value and consider leaving” option.
- **Optional salvage:** A second cache on a service-loop branch. It offers additional potential value but costs time and can make the return trip riskier. Its final item type and capacity impact are **TBD**; do not assume a new inventory rule for this level.

Propose two shipboard extraction endpoints, subject to the raid owner confirming credible worksite functions and whether both are in scope: a **near apron-side return point** that is quick to reach but exposed, and a **far service-side return point** reached by the longer loop. Each returns players to an area outside the contested raid space, not off the ship. The endpoints are alternatives, not sequential objectives. Their exact fiction, availability, eligibility, and any shared-use rules are **TBD**.

The intended decision is observable in play: leave promptly with the primary parcel, spend more time for optional salvage and choose a return route, or abandon loot and prioritize a safer exit. Do not balance this through hidden timers or arbitrary access locks. Any extraction hold, cancellation, occupancy, and final outcome must follow the server-authoritative Raid Foundation contract; the level supplies validated endpoint locations and readable approaches, not a separate extraction system.

## One-guard encounter

Place a single hostile guard archetype at the apron/service-loop junction. Give it a modest, server-valid patrol between a recognizable inspection position and a home point near the work bays. The layout should let players perceive the guard's presence and current visible position before crossing its clearest sightline, while allowing sight to be broken by route geometry.

The encounter should support three readable responses: observe and reposition, avoid or evade along the alternate route, or engage. The guard must not block every route or extraction at once. Its perception, state transitions, and combat actions remain owned by AI and combat systems; the level must not imply squad coordination, extra AI, hidden omniscience, or client-authored outcomes.

Build the guard's patrol, home point, approach, and recovery space for the server's navigation profile. Graybox geometry must give it a traversable loop or bounded out-and-back path, clear line-of-sight breaks, and a safe failure/recovery location. Player-only gaps, narrow ledges, or occlusion tricks must not strand the server-controlled guard or let it attack through blocking geometry.

## Intended gameplay flow

1. **Orient:** Enter the vestibule, identify the apron and service-loop openings, and get an initial read on the worksite.
2. **Scout:** Use the nook or a safe edge to observe the guard's visible patrol and infer which route is less exposed. The player receives world cues, not a direct display of hidden AI state.
3. **Commit:** Choose the direct apron crossing or the longer service loop; adapt if the guard or another player changes the situation.
4. **Take value:** Reach the primary parcel. Decide whether the optional salvage is worth the extra time and return exposure.
5. **Extract:** Select an available, eligible endpoint based on carried value, route knowledge, and current danger. The server validates location and all extraction state.
6. **Resolve:** Receive the authoritative extracted, eliminated, abandoned, or aborted result. This brief does not define persistence, item-loss, or settlement policy.

## Graybox acceptance

Accept the level graybox for further review only when all checks below pass in a repeatable client/server test. Record configuration and observed results; this brief makes no claim that any test has been run.

- **Spatial legibility:** A first-time tester can identify the central apron, inspection nook, service loop, primary objective direction, and both proposed return-point directions from in-world cues, without relying on a map overlay or verbal instruction.
- **Real route choice:** From the approach, testers can reach the objective network by both principal routes. One is visibly more exposed and direct; the other offers more concealment/information at a traversal cost. Neither is blocked by an unapproved key, ability, or one-way drop.
- **Scout value:** From the intended observation position, testers can make a useful route decision based on the guard's visible location, while at least one relevant area remains outside that view. No client receives server-private perception or path data.
- **Encounter readability:** The guard's patrol and line of sight are understandable from the graybox. Players can break contact, retreat, or use the alternate route. The guard does not see or attack through solid blockers, become trapped, or monopolize all objectives and exits.
- **Loot tradeoff:** Testers can explain the practical difference between taking the primary parcel and continuing for optional salvage. The choice changes time or exposure and can change which exit is sensible; it does not depend on unapproved item values or hidden rules.
- **Extraction usability:** Each approved endpoint has a distinct, reachable approach and a server-valid interaction/occupancy volume. Start, cancellation, and completion reflect authoritative raid state; duplicate or out-of-range client requests cannot produce success. If only one endpoint is approved, document that scope change rather than silently treating the second as functional.
- **Server navigation:** On the dedicated-server navigation representation, the guard can reach its configured patrol/home points, recover from an invalid or blocked path without an unbounded retry, and remain within its intended work area. Validate that all intended player traversal surfaces and endpoint volumes are reachable and that no graybox collision creates a false route.
- **Multiplayer readability:** In a client/server run with the approved test population (**TBD**), players can distinguish world geometry, guard state cues, loot interactions, and extraction feedback without relying on client-side authority. Concurrent use and obstruction behavior follow the owning gameplay/network contracts.
- **Scope and performance:** Dimensions, player load, guard workload, and target hardware are **TBD**. Record the tested graybox configuration and obtain performance-owner budgets before treating any population or server-cost result as acceptance.

## Decisions before content lock

Confirm the worksite's place in the setting; map footprint and verticality; entry/spawn policy; player and party counts; guard behavior and navigation profile; loot/carry-capacity contract; whether one or two extraction endpoints ship; extraction fiction and availability; environmental hazards; and the target server/performance test profile. Keep unresolved choices marked **TBD** until their accountable owners approve them.

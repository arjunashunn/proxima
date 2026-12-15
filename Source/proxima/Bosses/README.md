# Boss encounter system

This folder owns the boss-specific decision machine and its automation-test
sources. The system reads approved-at-runtime profile data, applies explicit
health-threshold phases, issues a warning window, sends one server-side action
intent, and waits for an exact matching action receipt before recovery. It
rejects client calls, stale frames, stale action receipts, invalid targets, and
unknown content references. The machine selects among current, server-produced
visible candidates only. It never deals damage, moves an actor, spawns an ally,
grants loot, changes a raid result, or replicates hidden target data.

## Integration boundary

`UProximaBossEncounterComponent::ConfigureOnServer` is intentionally
fail-closed. It requires:

- the active authoritative `AProximaGameMode` and matching raid ID;
- a stable boss entity identity already issued by the encounter authority;
- a bound identity-authorization policy that checks the durable registry on
  configuration and every active server tick;
- an existing health component with an authoritative health policy and a
  lethal-damage commit handler;
- a server-owned bounded target provider (candidate visibility is supplied by
  the AI perception owner);
- an action executor that revalidates the raid, target, range, line of sight,
  weapon/effect policy, and persistent combat receipt before executing; and
- a presentation sink for safe telegraph/state cues.

No identity registry, durable boss spawn/death/custody workflow, candidate
provider, action executor, health composition, encounter-map binding, or
presentation transport is wired to this component. There is no boss actor,
spawn-enabled catalog entry, map placement, or loot/reward path here. In
particular, local weapon ammunition and durable shot-effect acknowledgments
are not ready to satisfy the action executor contract. An unresolved action
receipt blocks further actions rather than being retried or guessed. A server
restart must not resume a boss from this in-memory machine.

The interface is an integration-ready authority boundary, not evidence that
encounters are playable. Wiring it requires explicit coordination with the
owners of raid admission, AI perception, combat/damage, persistence, content
delivery, replication/presentation, and rewards. Do not remove their safety
gates to make a boss spawn or attack.

## Authored roster

`content/game/bosses/shipboard-boss-roster.json` defines twenty proposed
shipboard work-role encounters. Each has three distinct phase schedules and
references shared action profiles with authored range, telegraph, recovery,
and cooldown constraints. The roles are original functional concepts, not
established characters, faction membership, timeline events, or fixed map
placements. Their profile values are design proposals, not approved balance.
The source world documentation establishes only the generation-ship setting;
all unapproved history, organizations, violence rules, and technical details
remain unspecified. Content remains `proposed` until reviewed and approved.

The profile `action_kind` and stable ability ID are requests to an external
owner. They do not define damage, hit behavior, a weapon, a hazard, an
environment mutation, or client authority. The executor must explicitly
support each profile before it may be enabled. The roster validator rejects
unknown profiles, non-shipboard scope, incomplete phase sets, and unintegrated
spawn/asset/identity fields.

The native parser intentionally accepts only a content bundle marked
`approved` and containing at least twenty definitions. The checked-in bundle
is still `proposed`, so the parser will reject it until the content owner and
setting reviewers approve it; this prevents draft data from silently becoming
runtime behavior.

## Verification

Run the offline content checks from the repository root:

```powershell
node tools\boss-encounters\validate_catalog.mjs
node --test tools\boss-encounters\test_validate_catalog.mjs
```

`ProximaBossEncounterTests.cpp` covers the native state-machine and parser
contracts but requires the project's Unreal automation runner. No Unreal
build, editor, dedicated-server run, multiplayer test, combat integration, or
performance acceptance is claimed here.

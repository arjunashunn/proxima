# Combat weapon status presentation

## Scope

The local raid HUD displays the owning player's current weapon state and
server-resolved action feedback: unconfigured/awaiting, ready with loaded
rounds, empty, reloading, or disabled; and a bounded message for the latest
fire/reload result. This makes readiness and rejected actions legible without
introducing a new firing, reload, damage, or prediction mechanic.

## Authority and privacy

- `UProximaWeaponComponent` remains the authority for weapon state. The HUD
  reads its existing owner-only replicated state and loaded-ammunition view.
- Action feedback comes from the existing weapon action-resolution delegate,
  which is driven by the server result/RPC; it is not a locally inferred hit.
- The HUD binds only to the locally controlled, currently possessed
  `AProximaCharacter` weapon component. It unbinds on possession loss, component
  teardown, and HUD teardown.
- Display strings are selected from a bounded result allowlist. Unknown server
  result names are rendered as a generic rejection and are never echoed.
- No ammunition, weapon state, aim, hit, damage, health, or elimination value
  can be set by this presentation path. No hidden target/perception state is
  displayed.

## Targeted automation

`Source/proxima/UI/ProximaRaidHUDTests.cpp` adds
`Proxima.UI.WeaponStatusBinding`, covering owner-loaded ammunition, empty and
disabled states, server-result feedback, unknown-result sanitization, binding
isolation across pawn possession, and cleanup. The implementation uses the
existing server-authoritative firing/reload APIs.

The Unreal automation test was not run: this task explicitly prohibits
starting the engine or editor. Compilation, multiplayer replication, runtime
UX, telemetry, exploit review, and performance/load qualification remain
unverified. This scoped UI increment does not satisfy the broader feature or
beta acceptance gates.

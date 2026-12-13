# First-raid integration status

This is an uncommitted integration on `swarm/first-raid-integrated`, based on
`swarm/first-raid-draft` at `74d60acb59a19c93acd7044fe617b632db97cdc2`.
It is **not yet a fully playable game**. No map has been generated, no Unreal
build or editor has been run, and Unreal automation and multiplayer remain
unvalidated. All proposed level geometry is inside a generation ship.

At the last check, `main` had advanced to
`889fe5356e8ac82157bdc4c741e9929f87409b34`, containing this branch's base
and three additional commits. The shared engine gitlink also differs: `main` pins
`e075f2f6fb90321c6f32d0083a9559e54f929cf2`; this branch's unchanged base pins
`f45729c0b6f097038e72b52d366a62baeca3275b`. Recheck the refs and preserve the
intended engine pin when incorporating the uncommitted changes; do not
overwrite `main` or its separate worktree changes. Neither ref nor engine was
changed by this reconciliation.

## Integration and conflicts

Loot, guard AI, weapon HUD, and local graphics settings work were combined.
The only textual conflicts were in `Source/proxima/UI/ProximaRaidHUD.cpp`
(weapon and graphics-menu includes) and `ProximaRaidHUD.h` (loot snapshot and
weapon-feedback fields). Both sides were retained. HUD tests include both
loot and weapon cases. The level authoring scripts and editor-only plugin
configuration are included as unverified authoring inputs, not a map.
No server admission, transfer, access, or weapon validation was relaxed.

For the exact current file inventory, including new files:

```powershell
git status --short --untracked-files=all
git diff --stat
```

## Reconciliation with gameplay-build worktree

`..\ue-dev` was inspected without modification. Its uncommitted compiler and
automation-world changes were merged, not copied over other agents' changes:

* `proxima.Build.cs`: `PublicIncludePaths.Add(ModuleDirectory)`.
* `Player/ProximaCharacter.cpp`: capsule include and local
  `Controller`-to-`PlayerController` rename in shot eligibility.
* `Raid/ProximaGameMode.cpp`: sphere include, `PersistentLevel` access and
  `TriggerVolume.Get()` validity check.
* The `Engine/URL.h` to `Engine/EngineBaseTypes.h` replacement in
  `AI/ProximaGuardActorTests.cpp`, `AI/ProximaGuardPatrolTests.cpp`,
  `Ballistics/ProximaHitscanTests.cpp`,
  `Interaction/ProximaInteractionAutomationTests.cpp`,
  `Inventory/ProximaInventoryTransferTests.cpp`, `Loot/ProximaLootClaimTests.cpp`,
  `Player/ProximaCharacterAutomationTests.cpp`,
  `Player/ProximaNativeInputAutomationTests.cpp`,
  `Raid/Tests/ProximaRaidLifecycleTests.cpp`,
  `Tests/ProximaCrossComponentTests.cpp`, `Tests/ProximaRaidAutomationTests.cpp`,
  and `UI/ProximaRaidHUDTests.cpp` (all paths under `Source/proxima`).
* `AI/ProximaGuardPatrolTests.cpp` and four existing tests in
  `AI/ProximaGuardTests.cpp`: use `EditorContext` in place of
  `ApplicationContextMask`.
* The test worlds use the new `Tests/ProximaAutomationWorld.h` helper to pass
  initialization values during world creation. The same change was applied
  to the additional weapon HUD and graphics-menu tests in this integration.
* `Config/DefaultInput.ini` was copied from `ue-dev` unchanged. It specifies
  Enhanced Input defaults, legacy input scaling and axis settings; effects on
  native and configured controls require runtime validation.

The `ue-dev` change to `Config/DefaultEngine.ini` was **not copied**: it adds
Android file-server settings including a security token and network access.
Those settings are not needed for the source reconciliation, and publishing
the token would be unsafe. Review whether that optional server is needed and
configure any credential outside version control.

The same include replacement was also applied to the newly introduced
`UI/ProximaGraphicsSettingsMenuTests.cpp`, and `EditorContext` to the new
guard action-correlation test. Neither additional fix exists in `ue-dev`.

Ignoring line endings, these `ue-dev` changed files are identical here:
`AI/ProximaGuardPatrolTests.cpp`, `Ballistics/ProximaHitscanTests.cpp`,
`Player/ProximaCharacterAutomationTests.cpp`,
`Tests/ProximaCrossComponentTests.cpp`, `Tests/ProximaRaidAutomationTests.cpp`,
and `proxima.Build.cs`.
The other ten changed `ue-dev` files additionally contain the corresponding
loot, AI, combat, or native gamepad-interaction changes here. For an exact, up-to-date comparison of
any such file before reconciling further build-worker changes, run from this
worktree, substituting its path:

```powershell
git diff --no-index --ignore-space-at-eol -- '..\ue-dev\Source\proxima\Raid\ProximaGameMode.cpp' 'Source\proxima\Raid\ProximaGameMode.cpp'
```

The differing files are `AI/ProximaGuardActorTests.cpp`,
`AI/ProximaGuardTests.cpp`, `Interaction/ProximaInteractionAutomationTests.cpp`,
`Inventory/ProximaInventoryTransferTests.cpp`, `Loot/ProximaLootClaimTests.cpp`,
`Player/ProximaCharacter.cpp`, `Player/ProximaNativeInputAutomationTests.cpp`, `Raid/ProximaGameMode.cpp`,
`Raid/Tests/ProximaRaidLifecycleTests.cpp`, and `UI/ProximaRaidHUDTests.cpp`.
The build worker may make additional changes after this snapshot; compare
again before reconciling. No build-success claim is made for these fixes.

The loot, AI, combat, graphics-settings and level-authoring worktrees were
compared again. No additional unmerged source changes were found. Differences
in the shared HUD and settings files are the integrated loot view, weapon
status, settings coexistence, and test-world changes; the level README uses
this integration worktree. No level asset has been generated.

## Validation and remaining work

`git diff --check` passed. The level-layout Python unit suite passed six tests
and its geometric preflight passed. These checks do not validate Unreal APIs,
runtime behavior, networking, navigation, collisions, or generated content.

The production identity/admission owner must call the authenticated bootstrap
with real server policies. Approved item definitions and server-provisioned loot,
participant inventory, guard configuration, extraction policy and timing,
raid activation, and outcomes/settlement must be composed. A native keyboard
and gamepad loot view now requests takes through the authoritative snapshot
API, but its Unreal tests and runtime behavior have not been verified.
The authoring tool leaves extraction unavailable and loot/guard unconfigured
on purpose. Build the editor target only after coordinating with the engine
build owner; then generate and inspect the map, build navigation, run Unreal
automation, and validate a dedicated server and multiple clients end to end.
Do not replace missing authorization or content with client trust or invented
production grants to make the level appear playable.

## Exact changed and new files at handoff

- `Config/DefaultInput.ini`
- `Source/proxima/AI/ProximaGuardActorTests.cpp`
- `Source/proxima/AI/ProximaGuardComponent.cpp`
- `Source/proxima/AI/ProximaGuardDecision.h`
- `Source/proxima/AI/ProximaGuardPatrolTests.cpp`
- `Source/proxima/AI/ProximaGuardTests.cpp`
- `Source/proxima/AI/README.md`
- `Source/proxima/Ballistics/ProximaHitscanTests.cpp`
- `Source/proxima/Interaction/ProximaInteractionAutomationTests.cpp`
- `Source/proxima/Interaction/ProximaInteractionComponent.cpp`
- `Source/proxima/Interaction/ProximaInteractionComponent.h`
- `Source/proxima/Inventory/ProximaInventoryComponent.cpp`
- `Source/proxima/Inventory/ProximaInventoryComponent.h`
- `Source/proxima/Inventory/ProximaInventoryTransferTests.cpp`
- `Source/proxima/Loot/ProximaLootClaimTests.cpp`
- `Source/proxima/Loot/ProximaLootSource.cpp`
- `Source/proxima/Loot/ProximaLootSource.h`
- `Source/proxima/Player/ProximaCharacter.cpp`
- `Source/proxima/Player/ProximaCharacter.h`
- `Source/proxima/Player/ProximaCharacterAutomationTests.cpp`
- `Source/proxima/Player/ProximaNativeInputAutomationTests.cpp`
- `Source/proxima/Player/README.md`
- `Source/proxima/Raid/ProximaGameMode.cpp`
- `Source/proxima/Raid/ProximaGameMode.h`
- `Source/proxima/Raid/Tests/ProximaRaidLifecycleTests.cpp`
- `Source/proxima/Tests/ProximaCrossComponentTests.cpp`
- `Source/proxima/Tests/ProximaRaidAutomationTests.cpp`
- `Source/proxima/Tests/ProximaAutomationWorld.h`
- `Source/proxima/UI/ProximaRaidHUD.cpp`
- `Source/proxima/UI/ProximaRaidHUD.h`
- `Source/proxima/UI/ProximaRaidHUDTests.cpp`
- `Source/proxima/UI/README.md`
- `Source/proxima/Weapons/ProximaWeaponComponent.h`
- `Source/proxima/proxima.Build.cs`
- `docs/ai/AI_SYSTEMS_FOUNDATION.md`
- `docs/design/LOOT_FOUNDATION.md`
- `docs/design/WEAPONS_FOUNDATION.md`
- `proxima.uproject`
- `Source/proxima/Loot/ProximaLootViewItem.h`
- `Source/proxima/Player/PLAYER_SETTINGS.md`
- `Source/proxima/Player/ProximaPlayerSettingsSubsystem.cpp`
- `Source/proxima/Player/ProximaPlayerSettingsSubsystem.h`
- `Source/proxima/Player/ProximaPlayerSettingsTests.cpp`
- `Source/proxima/UI/ProximaGraphicsSettingsMenu.cpp`
- `Source/proxima/UI/ProximaGraphicsSettingsMenu.h`
- `Source/proxima/UI/ProximaGraphicsSettingsMenuTests.cpp`
- `docs/design/LOOT_INTERACTION_BETA.md`
- `docs/qa/COMBAT_WEAPON_STATUS_PRESENTATION.md`
- `docs/qa/FIRST_RAID_INTEGRATION_STATUS.md`
- `tools/first-raid-level/README.md`
- `tools/first-raid-level/author_level.py`
- `tools/first-raid-level/layout.json`
- `tools/first-raid-level/test_layout.py`
- `tools/first-raid-level/validate_layout.py`

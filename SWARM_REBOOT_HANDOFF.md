# Proxima swarm reboot handoff

## Work-in-progress snapshot

The user requested that the current specialists stop and their work be
integrated into GitHub `main`. This is a development snapshot, **not a
playable beta**. Continue to honor the four-target build prohibition below.

- Marketplace, settlement and service-journey tests passed together: 92 tests.
  Raid-core, medical and faction-standing domain tests passed together: 36 tests.
  These offline results do not validate Unreal gameplay.
- The game still lacks playable Unreal maps and imported character assets.
  Firing and admission remain gated on trusted durable combat, inventory and
  recovery integration. Unreal build, automation, packaging and end-to-end
  playtesting have not been performed.
- Social, matchmaking, missions, insurance, hideout, voice, boss encounters,
  events, localization, accessibility, audio and telemetry have incomplete
  integrations or runtime verification. See their local documentation; do not
  treat local-development adapters, proposed content or authored source tests
  as proof of production or gameplay readiness.
- Preserve local test databases, dependency installations, logs, caches and
  sandbox evidence; they are not included in the snapshot.

## Snapshot update, 2026-12-13

This handoff's remaining sections describe the earlier 2026-12-12 checkpoint.
Subsequent work is included in the work-in-progress snapshot, not a playable
game or verified build. The user requested a snapshot on GitHub main for work
on another machine. No Unreal build, cook, packaging, or runtime test has been
performed since the build prohibition below.

- Three ship-interior geometry studies and item icons were tested in an
  isolated, ignored editor sandbox only; no production gameplay maps or
  approved character/animation assets exist. The sandbox itself is not part
  of the snapshot.
- Native cross-map travel, raid admission, extraction, NPC recovery, loot,
  weapons, and persistent ammunition remain incomplete or unverified.
  Firing, starter-weapon admission, and corpse presentation remain gated.
- The service has local-only ammo operation and probation implementations,
  with passing focused Node tests. Durable damage/effect acknowledgment and
  native inventory reconciliation are not complete. Mission claiming and
  reward fulfillment have no complete contract.
- UI and gameplay source tests were authored but have not been compiled or run
  in Unreal. Do not equate source checks with a working executable.
- Six of nine current specialists reported stopping and no owned helper
  processes. The other three remained stuck in tool discovery when stop was
  requested; their latest changes are preserved in this snapshot.
- Local dependency installations, Python caches, logs, transient SQLite test
  databases, and ignored editor sandbox artifacts are intentionally excluded.

## Earlier checkpoint, 2026-12-12

At that checkpoint all nine specialists reported a safe stop and
no remaining owner-started processes. Preserve the staged, unstaged, untracked,
and ignored working-tree files; do not reset, clean, overwrite, or commit them
without review. Statements below about what was pushed describe that checkpoint.

## Core director prompt

reexamine the prompt library, world documentation, and all other documentation created by me (not your hallucinatory changes unless they are aligned with the original vision I put in those markdowns). Then use the prompt library to get subagents to start development following those prompts and you need to evaluate what they built as game director to ensure the next time I look at the code it:

1. meets expectations from prompt library
2. provides code I can build into a fully functional .exe to run the game
3. provides all primary UX (title screen, loading screen, settings, character/mannequin/stash view like tarkov, mission and NPC mission provider views, at least 3 different maps which are interior areas in a large generation ship at a minimum)
4. at least one playable raid in one of those maps where user selects a loadout of equipment, enters raid, interacts with the environment and lootable objects, can run, walk, crouch, crawl, go prone, stand up, open and close doors, fight, kill, and loot npc enemies, see npc civilians (and kill them if player wishes, with consequences), and extract with loot collected.
Your role is to make sure that all disconnected foundations and subagents align toward and deliver the above 4 targets. Until those are done, do not run builds, do not let subagents idle.

## Non-negotiable direction

- The entire game takes place aboard a generation ship. A planet surface is not
  an acceptable raid map.
- Treat original user-authored prompts and world documentation as authoritative;
  assistant-created lore and design are proposals, not established canon.
- Tarkov, DMZ, The Division 2, Gray Zone Warfare, and The Forever Winter are
  inspirations for quality and engaging loops, not assets or content to copy.
- The user explicitly prohibits builds until the four targets above are
  implemented. An editor content-only workflow is permitted only if it does not
  start compilation or a build; stop if it does.
- Do not claim a playable beta, working executable, shipping quality, or Unreal
  runtime validation without actual end-to-end evidence.

## Starting points

- `.github/SWARM_MASTER_PROMPT.md`, `.github/REPOSITORY_BOOTSTRAP.md`, and
  `.github/prompt_library/`: director role, specialist prompts, and quality bar.
- `docs/world/WORLD_FOUNDATION.md` is assistant-authored proposal material, not
  authoritative user canon.
- `content/game/shipboard-catalog.json`, `content/ship-layouts/`,
  `tools/first-raid-level/`, `content/ship-art/`, and `tools/ship-art/`: current
  draft content, source layouts, and asset authoring pipeline.
- `Source/proxima/{UI,Player,Interaction,AI,Loot,Inventory,Raid}/` and
  `services/game-api/`: active integration areas.

## Known baseline and critical gaps

- GitHub `main` was previously published at `463e461`; subsequent swarm work is
  local and uncommitted. Some Loot/Inventory files were staged previously.
  Inspect both staged and unstaged changes before editing.
- The former editor build was stopped at the user's request. No project build
  has been run since the prohibition. Existing project DLLs are stale.
- Source work and offline tests do not establish that the C++ compiles or that
  the game is playable. Packaging, executable, gameplay, multiplayer, visuals,
  collision, navigation, and accessibility require real validation after the
  user-permitted build point.
- Three layout descriptions and a source content catalog are not three finished
  playable Unreal maps. A content-only editor probe saved and reloaded a test
  map and imported a test mesh, but did not prove gameplay or quality.
- Guard and civilian spawning has been gated on real imported character assets.
  A crude procedural draft humanoid is not beta-quality or an imported asset.
- The local Node/SQLite companion is a development path, not production
  multiplayer authentication or a substitute for authoritative services.
- The service owner reports that local SQLite now records civilian death and
  account probation atomically, rejects mission acceptance with HTTP 409, and
  clears probation on a committed extraction in a distinct later raid. This
  local rule and immediate guard response are not end-to-end verified, and the
  catalog has no corresponding authored rule. Align the director-approved
  design, canonical content, service and UI; do not present this as completed
  production behavior. The owner confirmed the death receipt still has only
  `{ok,event_id,replayed,consequence_id}`; no nested consequence was added.
  A profile probation state exists but lacks the proposed explicit effect and
  profile consequence ID. Local API tests passed per the service owner.
  Reconcile strict native decoders, UI, persistence, replay, and mission gating
  together.
  Do not block raid admission/extraction needed for recovery.
- `services/identity/node_modules/` and `setup.log` are local untracked
  artifacts, not deliverables.

## Specialist handoffs

### Ship environments

- Owned `content/ship-layouts/` and `tools/first-raid-level/`.
- Three geometry maps and 13 mesh assets were saved and reloaded in an
  **isolated sandbox only**, not promoted to game content and not playable.
  Evidence is in `tools/first-raid-level/editor-sandbox/ship-geometry/`; this
  sandbox is ignored by Git and must be preserved if its evidence is needed.
  Twenty-nine offline tests passed; bounds and collision-box metadata passed.
- Line-trace checks were interrupted. Native gameplay classes, physical
  collision, navigation, and runtime play are unverified. Resume trace checks,
  then resolve gameplay assets and native-class blockers before authoring real
  raid maps. No probe editor or helper remained running per the owner.
  No build was observed, although process monitoring was sampled.

### Frontend UX

- Owned `Source/proxima/UI/`: view model, input, layout, service integration,
  data, preview, HUD, graphics menu, tests, and README. Source implements
  service-backed menus, inventory, missions, provider overlay, loot recovery,
  and input cleanup.
- Probation UI awaits the service contract. Maps, imported character assets,
  provider readiness, and shared trusted-view/loot collision interfaces remain
  dependencies. Source and whitespace checks passed; Unreal compilation,
  automation, and runtime behavior are unverified.
- **View-origin risk:** movement reports a subsequent source change adding a
  local opaque `PlayerCameraManager` fade when trusted view origin fails,
  clearing on recovery/unpossession/teardown. This supersedes the earlier
  text-only warning but is uncompiled and unverified in-engine; test spectator,
  camera blending, ownership transitions, and interactions with other fades.
  Civilian collision can overlap the player, potentially causing persistent
  start-penetration, a black view, and denied interaction/firing. Resolve the
  authoritative and replicated collision policy rather than bypassing safety.
- The provider overlay is intended to bind to the confirmed interaction
  result target, not current focus; validate session/target changes and
  authenticated provider matching at runtime.
- The AI/raid owners report that enabled provider composition and interaction
  now exist in source, superseding older statements that they were entirely
  unimplemented. The actual catalog provider remains disabled with null assets;
  enabled composition has not been validated in Unreal.
- There is no authoritative replicated provider-readiness/status-and-reason
  API. UI must say availability is unknown rather than infer an asset failure.
  Add a raid-scoped status reset on session change.
- Integrate authoritative probation/provider status, resolve shared interfaces,
  and validate in Unreal when authorized. No owner-started processes remain.

### Ship art

- Original draft kit, humanoid source, import manifest, and tooling live in
  `content/ship-art/` and `tools/ship-art/`. A sandbox-safe importer adjustment
  was saved and seven offline tests passed.
- No gameplay maps or approved imported character assets were delivered.
  Import, materials, animation, and visual quality remain unverified in Unreal.
  No owner-started processes remain. Coordinate with the environment and
  content owners on real art imports and inventory icons after reboot.

### Combat and AI

- Owned `Source/proxima/AI/`, `Combat/`, `Weapons/`, and `Ballistics/`.
  Authored guard/civilian behavior, provider composition and interaction,
  an immediate civilian-kill guard response, and shared trusted shot-origin
  usage. The catalog currently disables NPCs because usable assets are absent.
- Shared `ResolveTrustedViewOrigin` and the loot collision getter have since
  landed according to the movement owner. Catalog tests 10/10 and source checks
  passed; no Unreal build, tests, or runtime verification. No owner-started
  processes remain.
- Resolve civilian collision/start-penetration risk and import real character
  assets; validate provider interaction, guard response, camera and firing.
- **Recovery blocker:** a stable resumed raid ID does not make newly generated
  NPC entity, equipment, or death IDs stable. Persist encounter identity and
  death/corpse discovery before enabling resumed encounters; fail closed rather
  than regenerating identities. Raid reports a new source-level gate rejecting
  enabled encounters on resumed/replayed admissions; verify it. Pending-claim
  discovery alone is insufficient.

### Player movement and interaction

- Owned `Source/proxima/Player/` and `Interaction/`: locomotion, input, doors,
  interaction, shared stance-aware trusted view/trace origin, tests, and docs.
  Camera, shot, and interaction consumers use the shared origin in source.
- Whitespace checks passed. No Unreal build, tests, or runtime validation was
  performed. Validate camera and fade transitions, collision, replication,
  controller input stack, and provider interaction when authorized; resolve
  the NPC overlap issue above. No owner-started processes remain.
- Loot recovery: the server journals exact operations before POST, but only on
  the server-local persistent volume and only after the client RPC arrives.
  The HUD still originates operation IDs. Service source has participant-scoped
  registration/discovery endpoints, but their native integration and durable
  cross-server recovery remain unresolved. Never trust a client receipt or
  client ID as sole recovery proof.
- Corpse loot spawns after a validated receipt at the guard transform using
  `AdjustIfPossibleButAlwaysSpawn`; initialization failure destroys the actor
  while committed custody remains for retry. There is no floor projection,
  clearance, nav, accessibility, or placement LOS check. World loot also uses
  `AlwaysSpawn`. Interaction performs its normal authoritative range/session/
  LOS checks, but the spawned loot can still be unreachable. Fix and test
  actual placement; actor existence is not proof of accessibility.
- Raid reports that the static world-loot snapshot DTO and borrowed-reservation
  initializer are now connected with group reserve/stage/commit/rollback in
  source. This does not resolve live destroyed-source recovery, and neither
  integration nor placement has been compiled or run.

### Game content

- Owned `content/game/` and `tools/content-validator/`; saved the catalog and
  schema work and nine original source inventory PNGs with an icon manifest.
  The pressure rivet carbine and captive bolt round have no icon.
- Thirty-one validator tests passed; the catalog/icon CLI reported zero errors
  and whitespace checks passed. Icon keys are proposed metadata, not yet
  projected by the service or present in catalog item records. No icon was
  imported, cooked, or rendered in the game; NPC spawning remains disabled.
- Next agree service projection/version, update catalog/layout pins, and
  implement a verified UI texture import and allowlist. Check alpha, sRGB, and
  UI compression. No owner-started processes remain.
- Preserve the shared v1.0.0 catalog IDs and four-slot contract; coordinate and
  version any identity or structural changes across service, AI, raid, and UI.

### Raid, startup, and packaging

- Owned `Source/proxima/Raid/`, relevant `Core` death DTOs, `Config/`,
  `tools/package-game.ps1`, `tools/run-local-game.*`, and
  `docs/pipeline/packaging.md`. Authored catalog-bound startup, local claim
  journal/current-inventory startup recovery, world-loot reservations and
  rollback, resume safety gating, and packaging preflight.
- Six local catalog tests, whitespace checks, and earlier script syntax checks
  passed. New Unreal automation, compilation, executable packaging, and all
  runtime behavior remain unverified. No owner-started processes remain.
- Finish service operation registration/discovery and live recovery wiring;
  persist NPC/death identities, provider readiness, and placement/LOS. Verify
  all shared interfaces before building. Loot and movement owners now confirm
  `GetLootInteractionCollision()` exists in the shared uncommitted header;
  compile correctness is still unverified.

### Loot and inventory

- Owned `Source/proxima/Loot/`, `Inventory/`, and
  `docs/design/LOOT_INTERACTION_BETA.md`. Source changes add generic world-loot
  snapshot initialization, a shared reservation overload, collision getter,
  source-independent committed transfer apply/dedup, and post-apply
  `OnDurableLootTransferApplied(Request, Receipt)`.
- Raid must bind that post-apply event to Core's reconciliation marker and
  Interaction notification. Service source contains both the legacy
  `/v1/raids/{raidId}/loot-operations/{operationId}` route and newer
  participant-scoped operation routes. Owners gave conflicting reports on
  implementation; inspect tests and reconcile exact route, authority,
  participant identity, and response semantics before changing native code.
- No Unreal build, automation, editor, or runtime checks. The director ran
  `git diff --check` and `git diff --cached --check` after the handoffs; both
  passed for tracked changes. No owner-started processes remain. Placement
  remains unverified.

### Game services

- Owned `services/game-api/src/local-player-store.js`, `http-api.js`,
  `test/game-api.test.js`, and `README.md`. Local civilian death, incident,
  probation, mission gate, and later-raid extraction clearance are implemented
  and owner reports 16/16 focused Node tests passed.
- Profile lacks explicit effect and consequence ID; mission views lack
  probation, UI is not integrated, and external-provider mission gating is a
  check-before-call race. Dedicated/external implementation and Unreal runtime
  remain unverified. Make the authoritative gate atomic or fail closed.
- Service-side discovery reports conflict; the source has participant-scoped
  server-authenticated operation list/registration and lookup routes, as well
  as the legacy server lookup. Player-authenticated discovery and native
  reconciliation are not established. Verify actual route tests and durability,
  especially loss of a server volume, rather than assuming either contract.
- Check corpse identity/discovery, world-loot, partial-ammo extraction, and
  the NPC restart risks above. No service-owner processes remain running.

## Resume priorities

1. Read the user directive above and the original prompts/world documents.
   Inspect Git status and specialist handoffs, including incomplete edits,
   before restarting agents with explicit non-overlapping ownership.
2. Finish actual original ship-interior assets and three real Unreal maps; tie
   them to the shared authored catalog and authoritative runtime, not markers
   or JSON alone. Maintain the no-build constraint.
3. Integrate and verify the full loadout-to-raid-to-loot-to-extraction path,
   including durable custody, mission provider interaction, NPC combat,
   civilians and visible consequences, stance-aware camera and safe aim/trace
   origin, doors, and error/recovery UI.
4. Finish title, loading, settings, mannequin/stash, mission/provider and raid
   UX with real content. Do not equate text cards, empty preview, or
   unimported source assets with finished presentation.
5. Once the four implementation targets are actually complete and the user's
   build prohibition no longer applies, build, package, visually inspect, and
   playtest the real executable end to end; fix failures before claiming
   readiness. Full prompt-library beta scope may be broader than these targets.

# Audio Production Foundation

**Status:** Proposed foundation specification; not implemented or production-ready  
**Scope:** First authoritative raid slice and the reusable audio contracts that precede it  
**Owners:** Audio Systems (subsystem 42); integration reviewers include Gameplay, Networking, QA, Performance, Accessibility/Localization, and LiveOps  
**Source basis:** This repository's `SWARM_MASTER_PROMPT.md`, `004_AUDIO_BIBLE.md`, `SWARM_BASELINE.md`, and `RAID_FOUNDATION_SPEC.md`

## 1. Purpose and assumptions

This document establishes a proposed audio taxonomy, event language, runtime boundaries, raid-first content priorities, mixing model, dialogue/localization pipeline, and evidence requirements. It authorizes no assets, code, middleware purchase, platform target, or production commitment.

### Assumptions

1. Unreal 5.8 is the planned engine, but no project, plugin, audio plugin, configuration, map, or build target exists in the checkout.
2. The dedicated authoritative raid server owns raid, combat outcome, extraction, and settlement truth. It is not an asset-authoring authority.
3. The first raid is server-authoritative and may contain two-way player voice, faction/AI speech, weapon and movement presentation, environmental ambience, machinery, and extraction feedback.
4. Middleware is undecided. Wwise is referenced by the audio prompt as a possible integration direction, not as an approved dependency. Unreal Audio Mixer/MetaSounds and Wwise remain alternatives until the Engine/Build and Audio owners record a decision.
5. Numeric platforms, hardware targets, voice capacity, memory limits, source counts, tick/bandwidth budgets, distance models, and loudness/limiting targets are not resolved. The tables below mark such values as open decisions rather than inventing requirements.
6. Dialogue, menu UI, and accessibility text are not assumed to be final localized strings. All player-facing lines require stable keys independent of the audio asset.
7. “Priority” means first playable evidence, not perceived final quality or production readiness.

## 2. Ownership and boundaries

| Boundary | Owner | Audio responsibility |
|---|---|---|
| Authoritative gameplay event | Gameplay, Combat, Raid, or Interaction owner | Emit versioned intent/data (cause, position, actor, server event ID) |
| Audio event contract | Audio Systems | Define stable event names, parameters, buses, limits, and acceptance |
| Runtime playback | Audio Systems | Translate approved gameplay events into middleware/Unreal presentation |
| Server detection | Appropriate gameplay/server owner | Validate, de-duplicate, and sequence events; never require middleware on dedicated server |
| Character and NPC presentation | Characters/Animation plus Audio | Animation/audio synchronization and world-actor attachment |
| UI presentation | UI/UX plus Audio | Accessible, predictable state, cancellation, and extraction feedback |
| Localization | Accessibility/Localization plus Audio | String keys, subtitle timing, voice delivery metadata, fallback policy |
| QA evidence | QA/Automation | Deterministic playback, switching, mix, loudness, and regression evidence |

### Required interface principle

Gameplay should emit semantic events such as `raid.Extraction.HoldStart` or `combat.Weapon.FireConfirm`, not middleware-specific names. The audio runtime adapts semantic events to the selected middleware. Middleware calls must remain presentation-side and must not fabricate authoritative outcomes.

## 3. Audio taxonomy

Taxonomy separates sound function from implementation asset. Every asset and event must belong to one primary category and may belong to approved secondary tags.

| Category | Scope | Examples |
|---|---|---|
| `UI` | Menus and HUD feedback | readiness, extraction HUD, result screen, confirm/cancel |
| `PlayerMove` | Local/replicated player locomotion | step, landing, vault, movement obstruction |
| `PlayerGear` | Player-mounted or carried presentation | armor, equipment rattle, inventory handling |
| `Weapon` | Weapon firing and handling | fire confirmation, dry fire, reload, bolt, safety, attachments |
| `Projectile` | In-flight and impact presentation | supersonic crack, flyby, impact, ballistic debris |
| `CombatHit` | Confirmed hit and damage presentation | surface hit, armor hit, flesh hit, player hurt, elimination |
| `Footstep` | Ground and locomotion contact | surface, speed, stance, actor type, footwear |
| `Environment` | Persistent or regional world sound | wind, weather, room tone, exterior/interior boundary |
| `Ambience` | Large-scale dynamic sound beds | biome, map state, danger, post-raid, time-of-day |
| `Machinery` | Interactive/static mechanical systems | generators, pumps, fans, doors, extraction machinery |
| `Facility` | Staging or social/world facility audio | staging ambience, service systems, party readiness |
| `Extraction` | Raid extraction state and machine feedback | start, held progress, cancelled, complete, unavailable |
| `RaidState` | Raid lifecycle only | creating/waiting/active/closing/aborted presentation |
| `AIVocal` | AI/faction generated speech | alert, search, attack, lost target, surrender/coordination |
| `FactionDialogue` | Recorded faction and narrative speech | faction announcements, in-world radio, mission/comms |
| `VoiceComms` | Live party/raid communication | push-to-talk, mute, channel state, transport feedback |
| `Emergency` | Safety/urgency warning | lethal damage, server stop, alarm, low health, extraction failure |
| `Music` | Dynamic score and stingers | exploration, approach, combat, extraction, result |
| `System` | Audio runtime health/presentation | missing audio, format fallback, voice transport state |

### Asset tags

Use tags rather than encoding variants in the category name:

- `faction`, `actor`, `locale`, `gender?` only if an approved casting schema requires it
- `surface`, `material`, `stance`, `speed`, `weapon`, `caliber`, `action`
- `variation`, `intensity`, `distance`, `interior`, `occlusion`, `weather`
- `platform`, `quality`, `source_version`, `rights_status`

Avoid names that imply unvalidated quality (for example, “Hero” or “Final”) and avoid genre or locale in the category hierarchy.

## 4. Event naming standard

### 4.1 Canonical event names

Use namespaced, stable, past-tense or state names:

```text
<domain>.<Object>.<Action>
```

Examples:

- `combat.Weapon.FireConfirmed`
- `combat.Hit.ArmorApplied`
- `player.Locomotion.Step`
- `player.Locomotion.Land`
- `environment.Door.Opened`
- `machinery.Generator.Started`
- `raid.Extraction.HoldStart`
- `raid.Extraction.HoldCancelled`
- `raid.Extraction.Completed`
- `raid.Player.Eliminated`
- `raid.Player.ResultReady`
- `voice.Comms.ChannelConnected`

Names must not contain map-specific, locale, platform, actor-prototype, or source-file terms.

### 4.2 Payload conventions

An audio event payload is presentation data, never settlement data:

| Field | Requirement |
|---|---|
| `event_id` | Stable semantic event ID plus authority sequence/version when available |
| `server_sequence` | Provided for server-originated meaningful state changes when the upstream contract permits it |
| `actor_id` | Stable actor identity for attachment; audio must not trust a client-owned outcome |
| `position` | Replicated or locally derived valid position; include no secret or account data |
| `rotation` | Optional facing/velocity for directional playback |
| `variant_seed` | Deterministic seed or middleware-owned random domain |
| `locale_key` | Optional localization key, not raw prose |
| `source_authority` | `server` or `client_prediction` for presentation-only prediction |

The payload schema must reject unknown authority or outcome claims for content that requires server confirmation. Deterministic variants should use a declared seed or a stable per-actor random stream rather than nondeterministic network divergence.

### 4.3 Lifecycle and deduplication

Server-confirmed events use the raid and combat sequence as the dedupe key. Duplicate RPC, repeated extraction starts/cancels, reconnects, and repeated results must not restart sounds or stingers. The Audio owner should consume an idempotent event view; implementation details remain open.

Use explicit start/stop state for long actions:

- `...Started`, `...Stopped`, `...Cancelled`, `...Completed`
- Matching an opposite event is preferable to ad hoc destruction of long-playing components.

No two events may rely solely on spelling differences or ad hoc punctuation. Reserved words: `Final`, `Temp`, `Test`, `New`, `Old`, `Hero`, and platform names are prohibited in canonical event names.

## 5. Middleware architecture

### Open decision

Select and approve exactly one first-middleware integration path after a prototype spike:

| Candidate | Primary fit | Open concern |
|---|---|---|
| Unreal 5.8 Audio Mixer + MetaSounds | Native Unreal toolchain, no additional runtime licensing assumption, strong close integration | Repository lacks 5.8 project and profiling evidence |
| Wwise integration | Mature authoring, banks, runtime controls, debugging and dialogue tooling referenced by the prompt | License, plugin/build cost, server plugin exposure, bank pipeline, Unreal compatibility, and expertise are not approved |

A middleware decision is not resolved by either this document or the prompt library. The decision record must capture engine version, editor, platforms, licenses, build ownership, bank/content pipeline, source control, profiling/debug tools, memory, and package strategy.

### 5.1 Thin runtime contract

Whether native or Wwise, gameplay and UI depend on a repository-owned audio API rather than direct middleware calls. The proposed adapter responsibilities are:

1. Register/unregister world actors.
2. Post semantic event IDs with bounded payloads.
3. Set and clear named runtime states.
4. Set named parameters.
5. Stop explicitly owned long sounds.
6. Apply bus/category/mix states.
7. Feed telemetry and debug metadata.
8. Surface content/runtime failures through a QA-visible diagnostic event.

The dedicated server may exclude middleware playback entirely. Any dedicated-server audio package must be limited to validation, no-op stubs, or an explicitly approved test seam; it must not become a synchronized runtime dependency for gameplay authority.

### 5.2 Banks, packages, and fallback

- Every deployable package requires a manifest of event, bus, state, switch, bank/package, and content versions.
- Missing assets must fail safely by category: preserve critical UI and alert fallbacks, but never invent successful extraction or damage feedback.
- Content hot reload and LiveOps delivery may be added only after the live-content versioning and rollback contracts exist.
- Localized dialogue packages must remain separately addressable from universal sound banks.
- Determinism and authority labels must be independent of middleware package names.

## 6. First-raid priority sounds

First-raid priority is defined by authority, comprehension, safety, and testability.

| Priority | Content | Required evidence |
|---|---|---|
| P0 | Extraction unavailable/start/hold/cancel/complete, and raid result Ready/Eliminated/Abandoned/Aborted | Every server state produces one stable audio transition; duplicates/reconnects do not retrigger |
| P0 | Player lethal state and armor/damage surface feedback | Server-elimination event audible and semantically distinct; no client-only kill confirmation |
| P0 | Weapons: fire confirmation, empty/dry fire, reload start/complete, close impact | Fire is server-confirmed or explicitly marked predicted; local/remote player distinction works |
| P0 | Footsteps and landing for local and replicated actors | Surface and stance coverage on first map; occlusion/distance behavior defined |
| P0 | Core voice comms transport status and result | Connect/disconnect/mute/failure states are clear and do not expose unauthorized channels |
| P0 | Critical emergency UI and accessible alerts | Audio, subtitle, and visual indication remain synchronized; no audio-only success/failure |
| P1 | First-map ambience, interior/exterior transitions, weather and machinery | Region/state boundaries measurable and loop-free |
| P1 | Impact families and basic equipment rattle | Surface/material/armor coverage appropriate to available item schema |
| P1 | Dynamic music: exploration, danger, combat, extraction stinger | State transitions are server and time bounded, not tied to cosmetic client state |
| P1 | Faction/AI vocal alert states for at least one prototype archetype | Script, locale key, voiceline and fallback status exist |
| P1 | Staging and raid lifecycle presentation | Waiting/active/closing/stop feedback is not mistaken for live result |
| P2 | Environmental diversity, full weapon matrix, all factions and expansive dialogue | Deferred until stable item, map, faction, and localization schemas exist |

The P0/P1 matrix is a minimum evidence scope. It does not approve every proposed sound or voice line.

## 7. Runtime mixing and dynamic mix

### 7.1 Proposed bus hierarchy

```text
Master
├─ World
│  ├─ Ambience
│  ├─ Machinery
│  ├─ Weapon
│  ├─ Projectile
│  ├─ Combat
│  ├─ Footstep
│  └─ AI Vocal
├─ Voice
│  ├─ Comms
│  └─ Dialogue
├─ Music
├─ UI
└─ Accessibility
```

Bus ownership and names are proposals; no numeric balance, ducking, sidechain, or loudness value is approved.

### 7.2 Open performance and mix decisions

Before Gate G1 implementation, the Performance, Accessibility, and Audio owners must approve:

- target sample rate and output format
- mono/polyvoice ceilings by platform and active raid population
- streaming, memory, CPU, disk/I/O, and bank-loading budgets
- source/bus/voice limits and priority/stealing policy
- spatialization, HRTF, reverb, occlusion, obstruction, room, and distance policy
- minimum/maximum audible distance and head-relative attenuation
- limiter and loudness targets for voice, music, UI, and total mix
- mobile/console/PC mix differences, if platforms are in scope
- dynamic range and accessibility mono/Narration/solo/SFX reduction options

Until values are approved, this foundation must not be cited as a performance or mix budget.

### 7.3 Runtime priorities

Priority order for the first raid must preserve comprehension and authority:

1. extraction/death/raid terminal feedback
2. player safety and critical weapon/combat feedback
3. live player comms and faction/AI intelligibility
4. nearby movement and immediate threats
5. ambience, distant threat, and music

Priority stealing must never silence UI terminal feedback or the Accessibility bus. Footsteps and repeated weapon effects require per-actor and per-category limits to avoid flooding. Parameters must be normalized to declared ranges; no middleware-specific unbounded float is sent directly to gameplay.

### 7.4 Spatial and state rules

- World events use server-validated location and network relevance where available.
- Local player presentation may lead replicated playback by a presentation-only window, but the state remains server-authoritative.
- The player should not hear room tone or spatialized world audio from an actor outside valid relevance.
- Interior/exterior state is one of the named runtime states; no state may remain active after zone cancellation or reconnect reconciliation.
- Occlusion and reverb are presentation effects and must not alter authority or extraction validation.

### 7.5 Dynamic music pipeline

Music is a derived presentation from approved game states:

```text
RaidPhase + ExtractionState + ThreatState + PlayerState -> MusicMode
```

Music state transitions require monotonic server or deterministic encounter context. It must not derive success from local loot or client extraction claims.

Candidate states:

| Music state | Enter condition | Exit condition |
|---|---|---|
| Staging | authenticated staging/lobby presentation | server raid-start state |
| Exploration | raid active, no approved danger threshold | combat/danger or terminal state |
| Combat | server-recognized active encounter state | authorized calm/evade state or timeout |
| Extraction | participant enters server-confirmed extraction hold | complete/cancel/terminal |
| Result | server final raid result committed or presentation-authorized | leave to staging |
| Aborted | server stop/abort presentation | staging or retry |

Music stinger and mode ownership remains audio; product conditions remain gameplay-owned.

## 8. Voice pipeline

The Voice subsystem owns session lifecycle and transport. Audio Systems owns capture/preprocess/playback presentation, subject to privacy, moderation, and platform decisions.

### Voice chain

```text
Capture -> device validation -> noise/limiter policy -> transport -> decode ->
permission/identity gate -> 3D/channel routing -> mix/ducking -> accessibility options
```

Open decisions:

- in-game transport provider
- end-to-end encryption, retention, moderation recording policy
- party/raid channel authorization
- push-to-talk, voice activity, echo, latency and platform format
- local mute/deafen/report integration
- sample/bandwidth/codec/voice capacity
- server-side transcription or moderation, if any

No recorded voice asset or live stream may be assumed to be a localization source. Captured party voice requires explicit privacy and moderation policy before implementation.

### Live comms feedback

The runtime should support a bounded set of semantic events:

- `voice.Comms.ChannelJoined`, `ChannelLeft`
- `voice.Comms.SpeakingStarted`, `SpeakingStopped`
- `voice.Comms.Muted`, `Unmuted`
- `voice.Comms.TransportDegraded`
- `voice.Comms.TransportFailed`
- `voice.Comms.PermissionDenied`

All names and payloads remain presentation-only and must not reveal unauthorized membership or account state in assets or logs.

## 9. AI and faction dialogue pipeline

Dialogue is separated into:

- `dialogue_key`: stable localization key
- `speaker_key`: stable speaker/faction/actor archetype
- `line_role`: alert, acknowledgement, search, attack, extraction, result, and other approved roles
- `locale`: locale identifier
- `recording_master`: source asset identifier and rights status
- `text`: localized subtitle/transcript content, owned by the localization data system
- `audio_asset`: locale-recording reference
- `fallback`: text/subtitle-only or approved fallback voice

No voice line should be embedded directly in gameplay code or middleware event names. Spoken lines require server or encounter context plus client presentation gating. AI-generated lines, if later approved, require content safety, version, provenance, rights, and cost review; this foundation does not authorize synthetic voices or new licensing.

For the first raid, the first dialogue package can include a small, reviewable set of prototype AI/faction role lines. Final line counts and actors are open.

## 10. Localization pipeline

```text
Source dialogue/design key -> text localization -> voice casting/recording ->
audio mastering -> locale package -> packaging validation -> runtime fallback
```

### Required metadata

Every localized dialogue or spoken UI item requires:

1. stable source key and event ID
2. source language and text
3. target locale and translation status
4. approved speaker/casting reference
5. audio asset checksum/length/format
6. cue timing and subtitle timing
7. rights and review status
8. fallback rule

The locale pipeline must support subtitle text if no localized voice exists. It must not substitute text from a different context or silently mix locale content.

### Validation

- missing locale fallback is deterministic and recorded
- text, audio, subtitle timing, and event context belong to the same version
- no raw prose is used as an event or file key
- voice and subtitle timing are checked for clipping and overlap
- locale assets cannot override authority or system messages
- live packages enforce compatibility and rollback rules

## 11. Asset and import conventions

Until project configuration exists, the repository proposes these conventions for later review:

- source masters and processed runtime assets use separate, reviewable locations
- filenames include category and semantic descriptors, never middleware object names
- assets remain tagged with source, rights, locale, sample format, channel layout, and version metadata
- all destructive edits preserve approved source masters
- renaming or moving canonical event IDs requires a compatibility alias and migration record
- editor-only assets and debug voiceovers cannot enter production packages

No directories or assets are created by this foundation.

## 12. Validation and QC evidence

### 12.1 Functional evidence

Use the smallest deterministic test environment first:

| Evidence | Test |
|---|---|
| Event contract | Every P0/P1 event has one canonical name, schema, owner, and playback/telemetry outcome |
| Raid lifecycle | Creating, waiting, active, closing, complete, aborted states do not retrigger or leak audio |
| Extraction | Start/holding/cancel/complete and elimination race follow server authority |
| Duplicate delivery | Duplicate or stale extraction/RPC/result events produce no duplicate stinger or result audio |
| Reconnect | Reconciled world, mix, music, and voice states match authoritative state |
| Replication | Local and remote weapons, footsteps, impacts, and elimination presentation remain distinct |
| Dead/mute/comms | Terminal/deaf/mute/permission states are tested and never expose unauthorized audio |
| Missing content | Missing bank, locale, voice, or asset follows explicit fallback and QA diagnostics |

### 12.2 Audio QC evidence

The final evidence package for each approved milestone should contain:

- normalized playtest recording or playback log
- event trace and server authority sequence
- voice-over and subtitle review sheet
- peak, loudness, limiter, clipping, and dropout report (after targets exist)
- voice/footstep/weapon/machinery polarity and phase spot checks
- loop seam and tail check
- localization completeness and fallback report
- platform/device matrix used
- CPU, memory, streaming, voice-count, and package-size measurements
- known limitations and unexecuted tests

The values and format of evidence are open decisions. The existence of reproducible evidence is mandatory even if numeric targets change.

### 12.3 Performance evidence

Before a raid audio design can be considered implementation-ready, report:

- voice/source count during raid peak
- CPU and memory delta versus baseline
- async disk/streaming stalls or bank loads
- network bandwidth added by presentation events, if any
- overhead of occlusion/reverb/spatialization
- mix bus, long-tail, and duplicated state leakage
- result and reconnect behavior under packet loss

These measurements require the future approved hardware/network matrix.

### 12.4 Replay and defect records

Each defect should identify:

- raid instance/build and platform
- middleware/native runtime and package/bank version
- event ID and sequence
- actor/position/region/locale
- authority state and duplicate/reconnect condition
- expected and observed presentation
- audio trace, logs, and video capture

No defect verdict may claim content correctness without an authority trace and reproducible build.

## 13. Blocking decisions

The following remain open and must be resolved before implementation:

| Decision | Proposed owner |
|---|---|
| Middleware path: MetaSounds/native vs Wwise or another approved option | Audio, Engine/Build |
| Unreal 5.8 project/plugin/module dependency boundaries | Engine Foundation, Plugin Architecture |
| Numeric platform/voice/memory/CPU/network budgets | Performance |
| Loudness, dynamics, limiter, and accessibility mix targets | Audio, Accessibility/UX |
| First-map faction, AI archetype, weapon, surface, and machinery scope | Level, Combat, AI, World/Narrative |
| Voice transport, channels, privacy, moderation and retention | Voice, Identity, Security |
| Localization locales, casting, rights, fallback, and package workflow | Accessibility/Localization |
| Live content delivery, bank/package versioning and rollback | LiveOps, CI/Release |
| Test environment, deterministic random streams and evidence storage | QA/Automation |
| Canonical event schemas and payload approval | Gameplay and Audio |

## 14. Acceptance boundary

This document is accepted as a foundation specification only when reviewers agree on:

1. canonical taxonomy and event namespace;
2. middleware candidate and adapter boundaries;
3. P0/P1 raid scope and no undocumented P0 gaps;
4. server/client authority and deduplication rules;
5. voice and localization ownership/fallback policies;
6. open numeric budgets and who is responsible for filling them;
7. test and QC evidence types and storage.

It does not establish middleware readiness, content readiness, or beta readiness.

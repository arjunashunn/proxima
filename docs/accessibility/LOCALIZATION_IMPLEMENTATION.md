# Proxima localization status

## Requirement and current implementation

The original prompt library's `.github/prompt_library/014_BETA_READY_CRITERIA.md`
requires a **Localization Framework** for beta. The prompt does not select target
languages, define a fallback policy, or state an acceptance matrix. The project
UI documentation explicitly says localization is not provided.

The runtime `UGameInstanceSubsystem` validates language IDs against the
configured allowlist, switches Unreal's current culture, persists the selected
language in `GameUserSettings.ini`, restores it at game-instance startup, and
broadcasts changes. Regional IDs such as `fr-CA` resolve to the supported base
language. Unsupported or malformed saved values are ignored. The source-owned
JSON catalog has a schema version and English-source fallback; its configured
languages and data file are staged with builds.

The provisionally configured languages are English (`en`), Spanish (`es`), and
French (`fr`). Spanish and French are partial **draft-unreviewed** preview
catalogs—not verified or complete language support. This is an implementation
choice, not a language commitment authorized by the prompt. Localization owners
must approve the actual language, regional variant, voice/subtitle, and fallback
matrix.

## Authored text coverage

`Localization/ProximaUI.json` contains English source entries for 19 common
menu/language labels plus 116 raid HUD status, interaction, and loot-overlay
keys under `hud.*`. Spanish and French contain selected draft translations for
those menu labels and high-visibility HUD status/instructions; all omitted keys
fall back to English. Catalog metadata explicitly labels both target languages
`draft-unreviewed`.

The graphics-settings language selector is integrated by its owner. The
released native raid HUD source, `Source/proxima/UI/ProximaRaidHUD.cpp`, now
routes rendered text through the catalog. Existing pure status text and server
semantics are unchanged; dynamic values are preserved through named format
arguments where implemented. The selector can affect translated catalog keys,
but other UI surfaces are not yet localized.

## Exact remaining UI work

The native primary menu in `Source/proxima/UI/ProximaFrontendMenu.cpp` still
renders hard-coded English across all pages: server/admission and travel
messages, terminal results, profile/loadout, mission/provider status and
availability, probation/security messages, raid catalog and map errors,
navigation hints, and request feedback. Dynamic mission/provider text and
service feedback also arrive as raw strings and have no source-locale metadata.
Examples of untranslated literals include “Raid admission and server startup
have not completed.”, “Waiting for authoritative session state.”, “Mission
acceptance suspended.”, “Recover: extract in a later-started raid.”,
“Online admission unavailable. Local map travel requires
-ProximaLocalRaid.”, and “Catalog entries do not prove admission or mission
acceptance.” The raid HUD's static labels/instructions now have stable `hud.*`
keys and localizer calls, but many are English fallbacks; item IDs, provider
names, raw interaction prompts/reasons, and live service feedback are not
translated. The graphics settings surface has a staged language selector and
warns that localization is partial/unreviewed. Remaining UI, accessibility,
dialogue/subtitles, content names, backend-provided text, and errors need
inventory, stable keys, authored translations, and review.

For **each** draft locale (`es`, `fr`), 55 of 116 HUD keys currently have no
translation and therefore render English: `hud.extraction.settlement`;
`hud.stance.*`; `hud.view.unavailable`; `hud.weapon_action.*`;
`hud.loot.another_take_unresolved`, `hud.loot.recovery_unresolved_item`,
`hud.loot.take_requested`, `hud.loot.view_expired`,
`hud.loot.operation_conflict`, `hud.loot.recovery_unresolved`,
`hud.loot.take_pending`, `hud.loot.retry_original_source`,
`hud.loot.retry_requested`, `hud.loot.select_current_item`,
`hud.loot.take_waiting_confirmation`, `hud.loot.fresh_view_retry`,
`hud.loot.retry_needs_original`, `hud.loot.snapshot_confirmed`,
`hud.loot.view_unavailable`, `hud.loot.search_no_view`,
`hud.loot.search_unavailable`, `hud.loot.durable_receipt_pending`,
`hud.loot.source_unavailable`, `hud.loot.retry_after_search`,
`hud.loot.recovery_pending`, `hud.loot.recovery_conflict`,
`hud.loot.take_accepted`, `hud.loot.take_unavailable`, and
`hud.interaction_result.*`. The source checker reports these omissions without
rejecting the catalog because runtime source fallback is intentional.

The subsystem API available to Blueprint/native UI callers is:
`GetAvailableLanguages`, `GetCurrentLanguage`, `SetLanguage`,
`GetLocalizedText`, and `OnLanguageChanged`. No localization runtime has yet
been wired into the primary menu; the selector and partial HUD catalog do not
constitute full localization.

## Verification required

1. Approve the language/region, source language, and fallback matrix.
2. Verify the graphics selector's apply/save and conflict behavior, and migrate
   every displayed primary-menu label and formatted message to stable keys
   (with locale-aware number/date/plural formatting).
3. Add source/translation ownership, glossary and review status for all
   player-facing UI, dialogue/subtitles, and service-provided text.
4. Run `node tools/validate-localization.js` and the
   `Proxima.Localization.AuthoredCatalogCoverage` automation test for
   source/catalog checks. Validate
   translation quality, pseudo-localization, text expansion/clipping, Unicode
   fonts, fallback behavior, saved preference across restart, and live culture
   change on every target platform.
5. Run Unreal localization gather/cook/package and in-editor/runtime tests for
   every approved culture. No Unreal build/editor was run for this change.

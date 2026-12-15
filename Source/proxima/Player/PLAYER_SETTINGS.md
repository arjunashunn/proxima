# Local graphics settings

`UProximaPlayerSettingsSubsystem` is an automatically created game-instance
subsystem. The native raid HUD provides a graphics settings menu, described
below. Other screens may read `FProximaPlayerGraphicsSettings` and call
`ApplyAndSaveGraphicsSettings`. Read again before applying: the engine settings
object is shared and a stale snapshot can overwrite changes.
The subsystem is not created in a dedicated-server executable; calls also fail
without a local player or initialized engine settings. It sends no RPC and has no gameplay authority.
Settings are machine/process-wide, not per-account or per-split-screen player.

The supported fields are VSync, frame-rate limit (zero means unlimited), and
UE's overall scalability preset (0 low through 4 cinematic). `-1` means custom:
it preserves individual quality levels on apply. Requests with non-finite
frame limits, enabled limits below one FPS, or unknown quality values are
rejected as a whole. UE's tick limiter uses `1 / FPS`; the one-FPS minimum
limits the requested frame interval to one second and avoids reciprocal overflow.
Unchanged engine settings are not intentionally edited; the engine's
`ApplyNonResolutionSettings` nevertheless applies *all* staged non-resolution
settings and `SaveSettings` saves the shared engine settings object. Coordinate
other settings writers and do not save while another UI has unconfirmed changes.
The engine may clamp presets to platform quality levels, and configuration,
console-variable priority, platform or engine overrides may prevent a requested
value from becoming the effective runtime value. Readback is the stored setting,
not proof of the rendered result.

UE loads and persists its game user settings; no project config subclass or
startup hook is required for these fields. A true return indicates the request
was accepted and handed to UE's apply/save APIs, which do not report disk
failure; it does not certify durability or effective hardware state. Resolution
and fullscreen require platform-supported mode discovery and a timed
confirm/revert UI and are deliberately not exposed here. The menu also exposes
limited subsystem-owned audio gains, captions, text size, local field of view,
and a partial language preview, described in
`Source/proxima/Accessibility/README.md`. Audio and text controls cover only
the documented surfaces; language changes the process-wide culture.
Sensitivity and remapping need an agreed contract covering native and Enhanced
Input paths. No beta sign-off is claimed.

## Raid HUD menu

The existing raid HUD creates the menu automatically. In a rendering local
client, press **F1** or the gamepad **Menu/Start** button. Use arrow keys or
the D-pad to select and change values; Enter or the gamepad south button
changes a selected value or activates Apply. Escape, the east button, F1 or
Menu/Start closes and discards unapplied edits. The menu shows pending edits,
unavailable/rejected requests and conflicts. Graphics, audio, text and language
edits are staged until Apply. They use separate persistence APIs and a combined
request is not atomic; see the accessibility README for failure handling. The
feedback does not promise a successful disk write or effective hardware change.

The frame-limit selector offers unlimited, 30, 60, 120, 144 and 240 FPS for
convenience; these are UI choices, not engine-supported limits. An existing
other limit is preserved until edited. Custom graphics quality is preserved
unless a preset is selected. Before apply, the menu re-reads engine state and
merges untouched fields; an externally changed edited field (including
individual custom quality levels and resolution scale) stops the request.
Close and reopen to reload after a conflict. The engine's shared
`ApplyNonResolutionSettings` and `SaveSettings` still affect the other staged
engine settings described above.

The menu is local, does not pause the raid, and has no server authority. It
blocks lower-priority gameplay input while open, without changing input mode or
cursor state; inputs already queued in the opening frame may still execute.
Closing or HUD teardown removes the block. The input binding is removed when
the local controller, visible HUD, fonts, or rendering capability is lost.
F1 and gamepad Menu/Start are reserved even when closed. Future input/UI owners
must coordinate these keys, input-stack priority and modal focus; a higher
priority component can intercept them. Debug HUD mode hides this menu. No
settings or input bindings are installed on dedicated-server executables.
The same input component owns the loot view: Tab or gamepad Back toggles it
when settings are closed. Those keys are reserved even when the view is
closed. While loot is open, F1/Menu closes it and opens graphics settings;
the loot toggle does nothing while graphics settings are open. Both views
block lower-priority gameplay input and do not pause the raid.

The canvas menu uses high-contrast text, a textual selection marker and
keyboard/D-pad operation rather than color alone. **It is not fully
accessible**: Canvas has no semantic widget/focus tree for a screen reader,
and this menu has no mouse/touch interaction. Menu text size can be previewed
and saved at 100%, 125%, 150% or 200%; see
`Source/proxima/Accessibility/README.md` for scope and limitations.
The existing runtime module has no declared Slate/UMG dependency and shared
build configuration was explicitly out of scope. Accessible widget semantics
require an approved Slate/UMG integration, input/focus ownership and platform
assistive-technology testing. Long unbroken strings can still scale down to fit;
small viewports, localized text and platform-specific controller glyphs also
require validation. These are release blockers, not completed
accessibility support.

## Verification and integration still required

Build the editor with the pinned UE 5.8 and run
`Automation RunTests Proxima.Player.Settings` and
`Automation RunTests Proxima.UI.GraphicsSettings`. The automated tests exercise
validation, atomic rejection and staging on a transient engine settings object;
menu editing, concurrent changes and native input lifecycle are also covered.
The input lifecycle test explicitly skips in a non-rendering/NullRHI session.
These tests do not touch the user's config or prove persistence. In a packaged
client, test apply, restart and readback for each supported
setting, custom scalability preservation, invalid requests, and config
write-failure behavior on supported platforms. Verify actual VSync/frame rate
and quality with platform and command-line overrides, and verify split-screen,
listen-server and separate dedicated-server clients. Test concurrent writers
and pending display changes. Verify real native and Enhanced Input dispatch,
held keys, opening-frame actions, pause/debug/HUD changes, overlapping UI,
controller disconnection and ownership teardown. Verify layout across
resolutions, localization, assistive technology, performance and the full beta
acceptance matrix before claiming completion.
Use a disposable user profile: applying in PIE can change shared editor/engine
settings and save configuration.
No such build, runtime, multiplayer or performance result is asserted here.

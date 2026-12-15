# Accessibility settings

The native graphics settings screen now offers menu text sizes of 100%, 125%,
150%, and 200%. Changes preview in that screen, require Apply, and are discarded
when closing without applying. The canvas layout wraps words and scrolls to the
selected setting; unusually long unbroken words shrink to fit. It also scales
raid status, caption and loot-panel text, the main-menu and raid-selection
option lists, and the selected social entry. Enlarged option lists page around
the selection and update pointer hit regions; the social list shows the
selected entry and its index. Raid and loot text enlargement is bounded by
available space; long loot content can still shrink below the requested size.
Long social or option labels may also shrink to fit. Other frontend content,
including loadout and mission pages, is not scaled. These canvas surfaces are
not screen-reader-compatible semantic widgets.

The choice is a machine-wide UE `GameUserSettings` config property, not an
account or split-screen preference. Invalid stored values fall back to 100%.
Saving uses UE's config API, which cannot report write failure; restart and
platform durability are unverified. In-process edits to the same preference
conflict rather than overwrite; concurrent processes are not coordinated.
Graphics changes are not submitted when only text size changed. If both are
changed, graphics is applied first; a later text-save rejection can leave
graphics applied.

The same screen exposes master, UI and world linear volume gains in 10% steps.
They apply only to voices produced by `UProximaAudioSubsystem`, not to other
audio or live voice. Master multiplies category gain. Untouched fields,
including the currently unused music and dialogue gains, are preserved; edited
fields conflict if changed elsewhere. A successful setter means accepted and
flushed, not proof of persistence or audibility. Audio content and playback
have not been verified. See `Source/proxima/Audio/README.md` for audio limitations.

The **Sound captions (partial)** option defaults off and is saved locally.
The HUD presents up to three recent cues for three seconds after the native
audio subsystem successfully spawns a local UI event: menu confirm/cancel or
extraction hold/completion cues. Repeated cues refresh.
Captions use English source labels and do not provide speech transcripts,
speaker identity or direction. World events are not captioned because spawn
and distance do not establish audibility. Other audio systems, unavailable sound
assets, unavailable audio devices, failed audio component spawns, dedicated
servers and split-screen are not captioned. Muted audio may still produce a
caption if a component spawns. The setting is marked
unavailable when there is no audio subsystem or more than one local player.
Rendering requires the local HUD and its fonts. Active captions reserve space
below the loot panel; on a viewport too short for both, loot takes priority.
On frontend screens captions are limited to the space below action hitboxes;
excess cues are hidden and footer text may be covered. Captions are hidden
while the settings modal is open.
This is not a guarantee of audible playback, nor a complete substitute for audio. No caption is used
to authorize gameplay.

The local first-person **field of view** setting offers the authored default
or 75, 90, 100 and 110 degrees. It is saved locally and applied to the
local `AProximaCharacter` view; remote/server views and other cameras are not
changed. This is a fixed override, not a complete motion-sickness feature:
future weapon/camera zoom implementations must coordinate with it.

The Language row stages a choice from `UProximaLocalizationSubsystem`; Apply
sets the culture and saves via that subsystem. The language label and language
names use its catalog, but most screen text remains English. Spanish and French
translations are partial, unreviewed previews, not release-ready localization.
Culture is process-wide, not a per-player or split-screen setting.
Missing catalogs or unavailable cultures may cause a request to fail; a true
return is not evidence that the disk write succeeded or that all UI is
translated. Concurrent changes to the edited language cause a conflict.

The text, captions, field of view, audio and language choices remain available if the game instance
exists but engine graphics settings are unavailable. If a combined request fails
after an earlier part was applied, those earlier changes are not rolled back;
close and reopen to reload.

`Proxima.UI.GraphicsSettings.AccessibleMenuText` and
`Proxima.UI.GraphicsSettings.AudioControls` and
`Proxima.UI.GraphicsSettings.LanguageControls`, plus
`Proxima.Accessibility.Captions.Queue`, `Proxima.Accessibility.Layout.Selection`
and `Proxima.Accessibility.FieldOfView.LocalOnly`, cover source logic. No Unreal
build, automation, rendering, restart, localization,
screen-reader, input-device, multiplayer, or platform tests were run. Small
viewports, long translations and languages without word spaces still need
hands-on testing. The settings screen still requires its existing local native
input, HUD, font and rendering prerequisites.
Run `node --test tests\accessibility\native-integration.test.js content\game\audio\test_audio.js`
to check source wiring and audio asset contracts without running Unreal; it
cannot establish gameplay, rendering or audio behavior.

Accessibility is not complete. Speech subtitles, caption localization and
complete audio-event coverage, nonvisual audio cues, system-wide audio mixing
or mono controls, color-vision support, full frontend scaling,
remapping, hold/toggle controls, sensitivity, other camera/motion reduction, full
controller coverage, semantic focus and assistive-technology support require
their owning UI, audio, input, and gameplay systems and acceptance testing.
This is not a beta accessibility claim.

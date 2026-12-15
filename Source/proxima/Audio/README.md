# Native audio integration handoff

This is a **source-level implementation, not an audible integrated build**.
UI input, door transitions and a primary-local-player gameplay observer are
present, but no sounds have been imported, cooked, or verified audible. Unreal
compilation, automation, runtime, replication and spatial behavior have not
been tested; the current build/editor prohibition applies.
Native Unreal Audio Mixer is the implementation path for this slice, not an
approved replacement for a future middleware decision.

## Contract and hookups

1. Follow `content/game/audio/README.md` to import and cook all twelve WAVs.
   The first eligible local post automatically and synchronously loads the
   exact paths in the manifest, verifies mono/nonlooping `SoundWave`s, and
   creates and validates a transient bank. Failure leaves it unbound and logs
   a warning once; `TryBindDefaultBank()` explicitly retries, or restart the
   client. This first-use synchronous load may hitch. Runtime string paths are
   **not cook references**: package the directory explicitly or add hard
   references from cooked content. The default 3D attenuation is provisional:
   spherical, 2 m inner radius plus 18 m falloff, with no configured occlusion.
2. A startup owner may alternatively call `BindBank(Bank)` with a cooked,
   hard-referenced data asset. Missing/duplicate/bad bindings cause all-or-
   nothing rejection, leaving the previous bank intact. `TryBindDefaultBank`
   never replaces an existing bank. The instance survives travel; explicit
   rebinding stops its active voices and clears dedup.
3. Frontend keyboard/gamepad accept/back and valid pointer hits now play UI
   input sounds locally. They acknowledge input, **not** service success,
   extraction success, or even a change in menu state. They are not wired to
   the graphics settings overlay, other HUD actions or non-frontend widgets.
4. The door server now sends an unreliable multicast only after a validated
   open/closed transition. Currently relevant clients and listen hosts post
   the 3D sound once; dedicated servers do not. New relevance, join-in-progress
   and property replication do not replay the transition. Packets may be lost.
   No player or client request is trusted as proof.
   `UProximaGameplayAudioSubsystem` automatically tracks the primary local
   player's current `AProximaCharacter`, rebinds on possession changes and
   detaches on teardown. Local grounded movement emits distance-paced
   placeholder footsteps; airborne, stationary, long-frame and teleport
   samples reset/skip. This is not animation-contact or surface-aware audio.
   It subscribes to that pawn's `OnAcceptedShot`, validating shot identity,
   raid identity and owner. Current weapon source does **not** broadcast this
   delegate and durable ammo remains gated, so this is not yet a working fire
   sound. Reload remains silent: `OnActionResolved` has no typed action or
   confirmed phase and can repeat, so it is not a safe reload audio contract.
   The weapon owner must emit validated, identified fire and typed reload-phase
   events to the owning client and implement relevance-filtered remote
   presentation after durable acknowledgment. No remote player footsteps or
   weapon audio are produced by this observer.
5. The same observer samples only its local pawn's replicated extraction
   state, sequence, attempt and finalized result. Hold/cancel cues are
   best-effort state presentation, not success. A success cue additionally
   requires a previously observed active attempt and an owner-only
   `Extracted` finalized result matching the active idempotency key and
   current raid, with a participant and positive finalized sequence. A
   `Settling` state by itself is **never** success. Current extraction code
   remains in Settling while reconciliation is unavailable and does not
   publish an extracted finalized result, so completion audio is not currently
   reachable on that path. The separately replicated fields are **not atomic**:
   coalescing, late join or reordering can lose or mis-time cues; sequence is
   not a transaction fence. Replace sampling with an atomic owner-only,
   versioned event/snapshot contract for production. The first observation
   is baselined rather than deliberately replayed; late initial property
   delivery can still look like a subsequent transition.
6. IDs are nonempty strings of at most 128 characters, unique for the entire
   session across *all* events; include session/raid identity, source identity,
   semantic event and authority sequence (or a local monotonic UI sequence).
   Do not include personal data. The 256-entry FIFO is only a bounded
   best-effort duplicate filter, not durable replay or stale-event protection;
   upstream must reject old/replayed events and reconcile reconnect/travel.
7. The native settings screen now exposes master, UI and world gains through
   `GetAudioSettings`/`SetAudioSettings`, preserving music and dialogue values
   and checking for edit conflicts. This integration is not runtime-verified.
   The subsystem validates all values atomically, applies them to its active
   one-shots and saves to the local game-user-settings INI. A true return means
   the request was accepted/flushed, not that disk persistence or a mix was
   independently verified. These are linear gains; master multiplies category.
   They do not control other systems or live voice. Mono and dynamic-range
   controls are not implemented. Partial event captions are documented in
   `Source/proxima/Accessibility/README.md`.

`OnEventPresented` is a local native delegate carrying only the copied event,
category and route after component spawn and occurrence recording; it contains
no location or identity. The persistent caption preference currently enables
local UI-event captions for one local player only; world audio is deliberately
excluded. Spawn does not prove audibility, and a failed spawn or unavailable
audio device can prevent captions, including when audio is muted. This is not
complete audio accessibility; the integration remains runtime-unverified.

| Semantic event | Native enum | Route / category |
|---|---|---|
| `ui.Action.Confirmed` | `UiConfirm` | 2D / UI |
| `ui.Action.Cancelled` | `UiCancel` | 2D / UI |
| `combat.Weapon.FireConfirmed` | `WeaponFireConfirmed` | 3D / World |
| `combat.Weapon.DryFire` | `WeaponDryFire` | 3D / World |
| `combat.Weapon.ReloadStarted` | `WeaponReloadStarted` | 3D / World |
| `combat.Weapon.ReloadCompleted` | `WeaponReloadCompleted` | 3D / World |
| `player.Locomotion.Step` | `Footstep` | 3D / World |
| `environment.Door.Opened` | `DoorOpened` | 3D / World |
| `environment.Door.Closed` | `DoorClosed` | 3D / World |
| `raid.Extraction.HoldStart` | `ExtractionHoldStart` | 2D / UI |
| `raid.Extraction.HoldCancelled` | `ExtractionHoldCancelled` | 2D / UI |
| `raid.Extraction.Completed` | `ExtractionCompleted` | 2D / UI |

`Post*` returns true only when Unreal returns a spawned audio component, not
proof that a sound was heard or a gameplay event occurred. Missing bindings
warn and return false; no fallback implies successful gameplay. A dedicated
server creates no subsystem and calls also guard dedicated worlds. Local
client/listen-host playback requires a local player and an audio device.
Events should execute on the game thread. World locations must come from an
authorized relevant source; the subsystem does not validate network authority,
occlusion, visibility or anti-cheat. World sounds require an attenuating,
spatializing `USoundAttenuation`; import mono sources.
Only the primary local player is observed and 2D output is not isolated per
split-screen listener. Multi-local-player routing and attenuation tuning
require design and runtime validation.

One-shots only: looping sounds are rejected. There is a 64-active-component
cap with no priority stealing; at capacity the new event is dropped. It is not
a shipping voice budget or critical-event guarantee. No persistent ambience,
music state, voice transport, dialogue, localization/subtitles, surface
variation, actor attachment, or audio-class-wide mixing is implemented.
Music/dialogue gain settings are reserved for future subsystem bindings; they
currently affect no sound. Other systems' audio bypasses these settings.
Synthetic effects are placeholders for quality review, not production masters.

## Verification after the handoff gate

Run the focused Unreal automations `Proxima.Audio.Contract` and
`Proxima.Audio.GameplayTracking`, then compile,
import, cook and test the actual target only when permitted. Exercise both
dedicated server and clients, listen host, volume persistence and live changes,
near/far spatial playback, wrong/missing bank, cap, duplicate and reconnect
cases, travel, extraction authority, and packaged asset inclusion. Obtain
recorded audibility, mixing, loudness and performance evidence. Offline checks:
`node --test content\game\audio\test_audio.js` and
`UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -B content\game\audio\test_import_audio.py`;
these cannot prove Unreal works.

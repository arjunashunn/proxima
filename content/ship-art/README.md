# Ship art source handoff

Status: **draft source only**, not imported, visually reviewed, or
production/beta approved. Epic template rights are discussed separately below.
The guarded character sandbox attempt on 2026-12-14 timed out during Editor
startup without reaching import; details are in the character handoff.

The separate [modular ship kit](kit/README.md) contains draft structural,
area-accent, prop and material studies with offline validation and layout-fit
evidence. It is not a finished level or an Unreal-approved asset kit.

## Pressure-door study

`doors/SM_ShipDoor_Leaf.obj`, `doors/SM_ShipDoor_Frame.obj`, and
`doors/ShipDoor.mtl` are original geometry and flat color swatches authored
for this project by `tools/ship-art/generate-door.js`; no external mesh,
texture, logo, or design reference was copied. The layered, chamfered pieces
are separate intersecting shells, not a watertight manufacturing mesh. Face
UVs occupy 0–1 per face; the overlapping islands are appropriate only for
these untextured swatches, not for lightmap baking or unique texture painting.
No texture maps, LODs, bespoke normals, physical materials, or Unreal materials
have been authored or reviewed. The OBJ material values are not proof of
Unreal PBR appearance.

Reproduce and check from the repository root with Node.js:

```powershell
node .\tools\ship-art\generate-door.js
node .\tools\ship-art\validate-door.js
```

Coordinates are centimetres, +Z up; the common pivot is the floor at the
opening's left edge. The leaf is X=-4..4, Y=0..296, Z=0..396. The frame is
X=-12..12, Y=-16..316, Z=0..416; its clear opening is Y=0..300, Z=0..400.
The frame overlaps the bulkhead by 16 cm at each side and above. For a closed
door, place both pivots together; +90 degrees about Z swings the leaf towards
-X. At that rotation the modeled leaf occupies local Y=-4..4, leaving
approximately 296 cm clear, before character radius and wall/hinge details.
The motion owner's separate leaf collision is a box centered (0,148,198),
half-extents (4,148,198), attached to the hinge and blocking Pawn and
Visibility. Disable leaf mesh collision to avoid a competing shape.

For static frame collision, use three simple boxes with centers/half-extents
respectively `(0,-8,200)/(12,8,200)`, `(0,308,200)/(12,8,200)`, and
`(0,150,408)/(12,166,8)`. Do not use a single automatic bounding box across
the aperture. Assign the frame static component collision and navigation
behavior in Unreal; test both open and closed paths with the actual AI.

Layout `axis=x` uses yaw 0 with pivot at opening-center Y minus 150 cm;
`axis=y` uses yaw 90 with pivot at opening-center X plus 150 cm. Both pivots
are at floor Z. These describe the authored coordinate contract; neither OBJ
import axis conversion nor floor height was tested in the editor.

Intended Unreal object paths, **not assets currently present**:

* `/Game/ShipArt/Doors/SM_ShipDoor_Leaf.SM_ShipDoor_Leaf`
* `/Game/ShipArt/Doors/SM_ShipDoor_Frame.SM_ShipDoor_Frame`

After director authorization, import the two OBJs individually as static
meshes into `/Game/ShipArt/Doors`, retaining source pivot, then explicitly
verify pivot, handedness, dimensions, orientation, slots, normals, triangles,
materials, both hinge directions and collision in the editor. OBJ import
settings or axis conversions may need adjustment; never compensate silently
in the map. Construct or assign the three independent frame collision boxes,
and verify that no automatic collision spans the aperture. Author proper
material instances and lightmap UVs if required. Test Pawn/Visibility traces,
navigation, doorway fit in both layout orientations, lighting, silhouette,
performance and interaction/replication before acceptance. The offline
validator checks finite positions, triangle area, indices, normals, UV range,
material names, bounds, frame aperture vertices, and the mathematical open
position; it does not prove render quality, watertightness, collision, imported
coordinates, navigation or gameplay.

## Original character source study

An original rigged, animated and fully clothed procedural character study,
with civilian, security and player colorways, is in
[`characters/original-crew/`](characters/original-crew/README.md). It is not
an imported Unreal mesh or approved character. Placeholder graphics are now
permitted, and an unexecuted, isolated two-role import candidate has been
added; the README records its safety conditions and remaining visual,
animation, dependency and actor-integration blockers. NPC gameplay gates
remain unchanged.

The [v2 ACCAD retarget experiment](characters/accad-crew-retarget-v2/README.md)
adds sampled floor-lift and loop-seam diagnostics for that rejected rig.
Floating feet, face-up poses and visible intersections remain blockers.

## Character template investigation

The local Unreal distribution contains actual files under
`UnrealEngine\Templates\TemplateResources\High\Characters\Content\Mannequins`:
`Meshes\SKM_Manny_Simple.uasset`, `Meshes\SKM_Quinn_Simple.uasset`,
`Meshes\SK_Mannequin.uasset`, `Anims\Unarmed\ABP_Unarmed.uasset`, and
`Anims\Unarmed\MM_Idle.uasset`, plus animations, rigs, materials and textures.
The Third Person template manifest requests the `Characters` High feature
pack. Embedded package references identify these intended package names:

* `/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple`
* `/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple`
* `/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin`
* `/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle`
* `/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C`
  (generated class notation is not editor-verified).

The source mesh and idle/animation blueprint binaries reference the same
`SK_Mannequin` package; this is evidence of a candidate shared skeleton, not
proof that the animation blueprint works with the project's actors.
These paths are **not present in this project's Content** and are not an
approved civilian or enemy design. Engine `LICENSE.md` refers to Epic's
Unreal Engine EULA. An [Epic-hosted EULA version](https://cdn2.unrealengine.com/unreal-engine-end-user-license-agreement-18-1-a8e14000e547.pdf)
defines artwork in the installed Samples and Templates directories as Examples
and permits distribution of Examples, including modified versions, in source
or object code to third parties. Its Product terms require incorporated
Licensed Technology in object code as an inseparable part of the Product and
include end-user license disclaimer requirements. The separate Examples and
Product provisions and other applicable terms must be read together; rights
for one component do not establish rights for its dependencies. Epic's
[current EULA page](https://www.unrealengine.com/en-US/eula/unreal) returned
403 to our reader; search-index excerpts of Epic's PDF were available, but
which EULA revision the project's licensee accepted is unknown.
Cooking these template assets into a UE game is therefore a plausible licensed
route, **not an unconditional redistribution clearance**: the licensee must
confirm its governing terms, entitlement, notices, royalties and any
asset-specific restrictions. This is not legal advice. Do not copy Epic
assets into a public repository merely because an EULA version was found.

Run `node .\tools\ship-art\audit-template-characters.js` to repeat the offline
file and embedded-package-string inventory on this engine checkout. It does
not load or parse Unreal assets and cannot establish compatibility.

The local pack additionally contains six death-named files and directional
unarmed, pistol and rifle walk/jog files; its `Rigs` directory contains
`CR_Mannequin_Body`, `CR_Mannequin_FootIK`, `CR_Mannequin_Procedural` and
`PA_Mannequin` files. No standalone file named with `IK_`, `IKR_`, `RTG_` or
`Retarget` prefixes was found inside that pack. Names and embedded strings are
not proof of the Unreal object classes, retargeter configuration, animation
content, root-motion settings or visual quality. The installed templates also
produced no filenames containing crouch, prone or crawl; differently named
clips have not been opened to establish their poses.

### Deterministic candidate provisioning

The local 5.8.4 engine's `CharactersHigh` feature-pack manifest declares
`DestinationFilesFolder` as `Characters` and lists the entire Characters High
`Content` directory. `characters/characters-high.lock.json` pins that
manifest, engine build version, and SHA-256 and size for all 128 source files.
Review the lock before updating it for a different engine; do not silently
refresh hashes to bypass a mismatch.

```powershell
node .\tools\ship-art\character-pack.js --verify
node .\tools\ship-art\character-pack.js --plan
node --test .\tools\ship-art\test-character-pack.js
```

These are offline reads. The plan checks the exact project destination
`Content\Characters`, rejects differing existing files and symlinks, and
requires all locked source hashes. It found 128 missing files in this checkout.
**No file was installed in project Content.** The project-targeted installer
requires explicit confirmation of verified entitlement and project ownership,
and is blocked while any package string remains unresolved; its former
acknowledgement override no longer permits copying. An assertion flag does not
itself verify entitlement. Do not use the project-targeted installer for this
investigation: sandbox inspection and separate project promotion approval
must come first. The install path has not been executed here and does not
start Unreal, compile, mount, validate or cook anything.
Alternatively use the editor's Third Person/Characters High feature-pack
workflow or dependency-aware Migrate with a staging project. Never copy an
isolated `.uasset` and assume dependencies are complete.

The offline binary-string closure from the two meshes and animation blueprint
visits 49 package names, including three unresolved references embedded in
`CR_Mannequin_Body`: `/Game/Developers/Jeremie/MetaHuman/FootRoll/FootRoll_A`,
`/Game/Developers/Jeremie/MetaHuman/IKSpine/IKSpine_A_003`, and
`/Game/Developers/Jeremie/MetaHuman/MetaHuman_ControlRig_Functions`. These may
be stale/editor-only strings or real dependencies; byte scanning cannot tell.
Asset Registry/reference viewer inspection and loading are mandatory before
relying on them. Do not assume the lock proves the pack is self-contained.

An independent full-lock byte scan finds each of the three exact strings only
in `Mannequins/Rigs/CR_Mannequin_Body.uasset`. No corresponding `.uasset`
filename was found under this checkout's `UnrealEngine` or project `content`,
and the exact `/Game/Developers/...` project paths are absent. This identifies
their origin and missing local candidates, **not** whether they are hard,
soft, editor-only, stale, or required for runtime; none is resolved. The
offline audit cannot determine graph execution, skeleton compatibility, or
asset-load success.

The same binary also contains fully qualified `RigVMFunctionLibrary` labels:
`FootRoll_A` names `Forward Reverse Foot` and `Setup Reverse Foot`;
`IKSpine_A_003` names `BSpline Passing thru 4 Points`, `Setup Spine` and
`Forward Spine`; `MetaHuman_ControlRig_Functions` names setup, forward and
backward limb functions. These make the strings material to inspect, but do
not show that the named functions still exist, execute, or are cook-time
dependencies. The expanded offline audit prints the labels reproducibly.

#### Sandbox verification gate

The exclusive Editor owner must first receive explicit confirmation from the
project licensee that the installed Epic version, each asset and intended
sandbox use are entitled, and that later source/game distribution is
permitted. A command-line acknowledgement is not proof of those rights.
Without that confirmation, stop before provisioning or importing any Epic
assets; do not infer consent from this plan.

Once confirmed, use a fresh isolated sandbox, never project Content, and
preserve the existing sandboxes. Record pack version, hashes, entitlement
approval and exact source/destination paths. The owner can then use Unreal's
feature-pack workflow or dependency-aware Migrate for the locked candidate
pack, without overwriting existing assets. Do not use the project-targeted
`--install` command for this sandbox inspection. Inspect Asset Registry
dependencies for `CR_Mannequin_Body` separately by hard/soft and game/editor
categories using UE's
[dependency options](https://dev.epicgames.com/documentation/en-us/unreal-engine/python-api/class/AssetRegistryDependencyOptions).
For all three names, record category, whether the registry resolves a package,
and load/graph diagnostics. A missing hard dependency or unresolved required
soft reference blocks promotion; an absent entry is not itself proof that a
binary string is harmless. Avoid assigning the control rig to anything while
its reference status is unresolved.

Load the two meshes, skeleton, idle, walk, jog, death and candidate animation
blueprint, record actual classes and skeleton identities, and inspect motion,
root-motion flags, poses and dependencies. Test a compatible in-place
animation instance on each actual actor type only when the necessary native
classes are safely available. No game integration, Blueprint compilation,
shader compilation, builds, cooking, or runtime claims are authorized by
this plan. Visual review is a separate gate: the owner's D3D12 screenshot
attempt with `-NoShaderCompile` failed at engine startup, so do not circumvent
that prohibition. In particular, editor loading and matching binary names do
not approve the mannequin as final shipboard art.

#### Missing motion and legitimate candidates

No approved crouched idle, crouched locomotion, prone idle, prone crawl, or
transitions into and out of these stances have been identified locally. This
is a filename and approval finding, not proof that no differently named
animation contains one of those poses. Required directions, foot contacts,
weapon variants and transition timings must be checked against actual player
movement and reviewed; prone visuals must not imply that the current vertical
collision capsule covers the extended body.

**First-party mocap candidate:** [Open Motion Project, ACCAD / The Ohio State
University](https://accad.osu.edu/research/motion-lab/mocap-system-and-data)
provides its own [Female 1 BVH archive](https://accad.osu.edu/sites/accad.osu.edu/files/Female1_bvh.zip)
under [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The license
permits commercial sharing and adaptation with appropriate attribution, a
license link and indication of derivatives; review the full terms and other
applicable rights. Retain the source notice and credit, including in
distributed derivatives: “Open Motion Project by ACCAD / The Ohio State
University, CC BY 3.0,” with the source and license links, and clearly state
any conversion or retargeting. The mannequin's Epic terms remain separate.

The archive was acquired non-destructively as source-only
`characters/accad-female1-source.zip`, not Unreal project gameplay content.
SHA-256:
`84543297a24fe9900449675837b5b7758c5208d0f56b699d10a3eb362a46530a`.
Its eight inspected skeletal BVH files have the same ordered 22 joint names,
69 channels, finite numeric frames and 0.0333333-second frame intervals:
`Female1_A07_Crouch`, `A08_CrouchToLie`, `A09_LieT2`,
`A10_LieToCrouch`, `A11_CrawlForward`, `A12_CrawlBackwards`,
`B24_WalkToCrouch`, and `B25_CrouchToWalk` (all prefixed `Female1_` and
ending `.bvh`). ACCAD's
[description](https://accad.osu.edu/sites/accad.osu.edu/files/ACCAD_mocap_Data_Female_1_General.pdf)
calls the intermediate lying pose not completely flat. `A09_LieT2` is a
transition to flat, not a proven prone idle loop. The forward/backward takes
are moving mocap, not verified seamless in-place loops. Body orientation,
contacts, feet, floor, transition timings, direction, visual fidelity and
compatibility are **not verified**. No sideways crawl or dedicated prone idle
was established. This is a legitimate source candidate, not an approved
production animation set.

Run the read-only preflight against the unmodified source archive:

```powershell
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\audit_accad_bvh.py .\content\ship-art\characters\accad-female1-source.zip
```

It verifies the archive and eight clip hashes, names, ordered joints, channel
counts, numeric frames and frame counts; it does not extract or import files.
Do not silently re-pin a changed archive. The editor owner can stage selected
clips only after source, license and sandbox ownership review, and must retain
the above attribution and archive hash with all derived data. The original
`tools/ship-art/convert_accad_bvh.py` generates glTF source-rig inspection
clips and marker meshes, not a retargeted character; the result and sampled
software pose review are in
[`characters/accad-inspection-v1/README.md`](characters/accad-inspection-v1/README.md).
The glTF conversion has not been tested in Unreal; an entitled, loadable target
rig is still absent. Once available, verify axes, scale, frame rate,
root-motion removal and stable bind pose; import a source skeleton and
animation in a fresh sandbox; create source and target IK rigs and retarget
chains; then inspect contacts, stance transitions, floor/capsule fit, in-place
motion, weapon pose and quality before separately authorized promotion.
Do not assign the unresolved template control rig or substitute the rejected
crew mesh.

An offline retarget experiment using that rejected original rig as a **test
carrier only** is documented in
[`characters/accad-crew-retarget-v1/README.md`](characters/accad-crew-retarget-v1/README.md).
It includes repeatable source/target integrity checks, end-pose loop blending,
sampled skinned-floor diagnostics and an offline visual preview. Loop velocity
discontinuities, floor penetration, and face-up lying samples remain blockers;
neither the character nor the resulting motions are approved.

* [Quaternius Universal Animation Library](https://quaternius.com/packs/universalanimationlibrary)
  states CC0, commercial use, and root-motion and in-place exports. The
  creator's [tier chart](https://quaternius.com/assets/images/fullres/universalanimationlibrary/standard.jpg)
  advertises crouch idle and forward in free Standard; Pro and Source add
  crouch enter/exit and other directions, and crawling idle, enter/exit,
  forward, backward, left and right. These are marketing labels, not inspected
  clips; whether crawl is actually prone, or transitions connect the game's
  standing/crouch/prone states, is unknown. A
  [third-party combined Libraries 1 and 2 listing](https://www.tyrbo.ai/free-game-assets/quaternius-universal-animation-library)
  names `Crawl_Enter`, `Crawl_Exit`, `Crawl_Fwd_Loop`, `Crawl_Idle_Loop`,
  `Crouch_Enter`, `Crouch_Exit`, and `Crouch_Idle_Loop`; it does not prove
  which creator distribution or version contains them.
  The [creator's changelog](https://quaternius.itch.io/universal-animation-library)
  reports a UE export change from FBX to GLB to address scaling/double root,
  a 24-to-30-fps correction, and later root-motion fixes. Versions must
  therefore be pinned; no file, rig or exact bone hierarchy has been
  inspected, and the advertised UE compatibility does not establish
  compatibility with our unmounted mannequin or an approved human rig.
  Its separately published
  [QAL](https://quaternius.com/license) prohibits standalone asset
  redistribution for assets released under that license. Confirm the
  applicable license for the precise release; do not assume the two licenses
  are interchangeable.
* [Fabbio Mendoza's Ultimate Animation Library demo](https://store.godotengine.org/asset/fabbio-mendoza/ultimate-animation-library/)
  advertises a prone crawl and crouch-to-standing fire among 20 GLB clips with
  in-place and root-motion versions. It uses a custom license, **not CC0**,
  forbids standalone redistribution, and discloses AI-assisted animation.
  The complete license, content, rig and quality are unverified; this is a
  lead, not a rights clearance or visual recommendation.
* [MakeHuman core assets](https://static.makehumancommunity.org/about/license.html)
  are stated to be CC0; its application code is separately AGPL and MPFB code
  GPL. This is a character-source option, not evidence that suitable
  animations, shipboard clothing or production-quality presentation exist.
* [Adobe Mixamo](https://helpx.adobe.com/creative-cloud/faq/mixamo-faq.html)
  states its animations may be used royalty-free in games, subject to Adobe
  account availability and applicable terms. Its
  [licensing FAQ](https://community.adobe.com/questions-696/mixamo-faq-licensing-royalties-ownership-eula-and-tos-589400)
  restricts distributing raw files as asset products. Actual stance clips,
  entitlement and distribution terms have not been checked.

These are research leads, not approved or downloaded content. Do not upload
project characters to a third-party service or acquire assets without the
necessary authorization. Any selected source needs per-file provenance,
rights review, retarget/motion inspection and the director's anatomical,
clothing, deformation and animation-quality approval.

### Exact candidate integration and blockers

The following are candidate object paths **only after separately authorized
provisioning**; none was found in the project Content directory during the
offline audit. The corresponding source files in `CharactersHigh`
are present and hash-locked. All four animation candidates contain the
`SK_Mannequin` package string, but binary strings do not prove their actual
class, pose, shared-skeleton compatibility or dependency closure.

| Purpose | Proposed object path |
|---|---|
| Player/preview mesh | `/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple` |
| Alternate mesh | `/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple` |
| Skeleton | `/Game/Characters/Mannequins/Meshes/SK_Mannequin.SK_Mannequin` |
| Idle | `/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle` |
| Walk | `/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd.MF_Unarmed_Walk_Fwd` |
| Jog | `/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd` |
| Death candidate | `/Game/Characters/Mannequins/Anims/Death/MM_Death_Front_01.MM_Death_Front_01` |
| Existing unarmed ABP candidate | `/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C` |

This is an Epic mannequin, **not original shipboard clothing or an approved
realistic character**. There are no filenames containing crouch, prone or
crawl in the pinned 128-file pack; that filename audit does not establish
whether any differently named asset contains such poses. No usable, approved
stance clips or retargeted animations have been demonstrated. The available
`ABP_Unarmed` contains a `CharacterMovement` string; guard and civilian are
sphere-root `AActor`s moved by sweeps, not `ACharacter`s, so its locomotion
cannot be assumed to work for them. NPC animation must derive a smoothed
visual speed from actor-position deltas, reset on teleport, and never drive
server movement. The player animation graph may use the native stance/gait
and CharacterMovement interfaces. Death must be bound to the authoritative
death state and tested, not inferred from a clip filename.

Only after the licensee confirms governing Epic terms, entitlement, project
ownership, and the three unresolved package strings, the **exclusive Editor
owner** may use the documented locked feature-pack workflow or Unreal's
dependency-aware feature-pack/Migrate path in a fresh sandbox. Do not copy
individual assets into the game or run `--install` merely to make the paths
resolve. In the sandbox, inspect the Asset Registry/reference graph and load
both meshes, skeleton, idle, walk, jog, death and ABP; record exact object
classes, skeleton references, root motion, dependency closure and finite
bounds. Check axis/floor/capsule/camera and animation visibly. Use a valid
tested animation instance/class for each actor type, not a bare `UAnimInstance`
presented as animated. Acquire or author legitimate crouch/prone/crawl and
transitions separately and, if using another rig, establish source/target IK
rigs, retargeter mappings, roots, bind poses and in-place motion before
retargeting. The rejected procedural crew rig is not approved as that source.

Animation Blueprint creation/compilation, package cooking, actual gameplay
integration, and runtime verification remain prohibited until the applicable
user authorization. Before promotion, separately verify cooking of every
soft-referenced mesh, animation class and dependency; merely loading an
editor asset or adding an always-cook fragment does not prove a packaged
build works. The current game catalog and trusted preview provider remain
unmodified and no NPC visibility gate has been bypassed.

The configuration fragment `characters/DefaultGame.cook.ini` is a proposed
project-owner merge into `Config/DefaultGame.ini`: it marks the character
directory always-cook, including assets reached only via soft paths. Epic's
[packaging settings](https://dev.epicgames.com/documentation/unreal-engine/API/Developer/DeveloperToolSettings/UProjectPackagingSettings)
describe that behavior. It is not active in this repository. Before enabling
the whole directory, resolve any missing dependencies and review unwanted
editor-only assets and package size. A later owner-authorized cook and packaged
client test must confirm assets and their dependencies are present; no cook or
build was run here.

### Consumer contract and acceptance

For player, guards and civilians, assign either candidate skeletal mesh and the
shared skeleton-compatible animation blueprint to the existing replicated
character's skeletal mesh component, after loading and checking their actual
classes. Keep replication and collision on the gameplay actor/capsule. Set
mesh offset and facing after comparing with the capsule, and check animation
movement inputs on each actor; embedded names alone do not prove compatibility.
For a frontend preview, use a separate presentation skeletal mesh and scene
capture rather than spawning an authoritative raid actor. Verify animation
and material load, lighting and preview visibility; the UX owner defines the
binding API.

After import, confirm object paths and dependencies in the Asset Registry;
inspect mesh/materials, compare skeletons, validate the animation blueprint,
test its movement inputs and capsule alignment, and verify replicated AI and
character-view rendering in a cooked client. Distinct shipboard civilian/enemy
appearance, clothing, role readability, custom animation, retargeting and art
approval remain separate production work. Generic template mannequins are
development references, not final character art.

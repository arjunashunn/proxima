# Original shipboard crew source study

**Director-rejected draft: not production/beta art or a working in-game
character.** A fully clothed, sealed work-suit silhouette is provided in
three colorways: civilian, security and player. They share the **same mesh**,
rig and animations; color alone is not a finished faction-identification,
accessibility or character-customization system. The segmented shapes look
toy-like in the offline preview and need skilled character-art refinement.
There is no face, exposed skin, hair, detailed cloth, realistic material
textures, authored facial rig, weapons, gear, equipment sockets, LODs, or
physics asset.

The user now permits placeholder graphics, so this original draft may be
investigated as a temporary placeholder; that permission is not production
art approval or permission to omit NPC gameplay. No actor, gameplay gate or
asset has been enabled by this change.

## Two-role placeholder import preparation

`tools/ship-art/import_placeholder_crew.py` is an **unreached in-engine**
content-only sandbox import candidate. It uses only the locked original
procedural civilian and security glTFs above; it does not use the third-party
ACCAD files. It imports the two roles to separate folders and skeletons, and
requires each to produce a skeletal mesh and all nine named source clips with
matching skeleton and positive duration before saving either role. It records
the actual imported object paths, classes, bounds, clip durations, and source
hashes. These checks are not proof that the clips play correctly. It does not
create an animation blueprint or class, modify a map, or change the catalog.
Importer-generated names and API behavior are not yet verified in Unreal; it
may fail closed and leave partial sandbox output.

The script requires an explicitly selected content-only project, with no
project modules or Source directory and an initially empty Content directory,
strictly below `tools\ship-art\editor-sandbox\`. It refuses an existing marker,
destination, or asset registry contents, uses `replace_existing=False`, and
leaves an exclusive incomplete marker on failure. Preserve failed sandboxes:
do not rerun or delete them to conceal evidence. A save failure can leave
partial on-disk assets. Source locking and mocked offline checks do not prove
the Unreal importer is deterministic or produces compatible output.

### Guarded Editor attempt, 2026-12-14

The prebuilt `UnrealEditor-Cmd.exe` was launched once in the new ignored
`tools\ship-art\editor-sandbox\original-crew-20261214-01` content-only project,
with `-NoCompile -NoCompileEditor -NoShaderCompile -NullRHI`, local DDC,
`UE_SKIP_UBT_SDK_SETUP=1` and a Windows job limiting the Editor to one process.
The job was assigned before resuming the suspended Editor, disallowed
breakaway and denied child-process creation; its behavior was separately
tested. This is stronger than sampled process monitoring, but does not detect
compilation within the Editor itself or by an unrelated external service.
The Python import script does not invoke compilation. The shader prohibition
must remain in force; never build native code or compile Blueprints.

The Editor logged that starting `UnrealTraceServer.exe` was denied by the job
with Windows error 1816. It then progressed to loading
`AndroidTargetPlatformSettings` but did not complete startup before the
600-second timeout. The guard terminated the Editor; the import script was
never reached, and no result marker or `.uasset` was produced. On 2026-12-14,
the observed Editor PID 23216 and launcher PID 21420 were checked explicitly;
neither PID nor any process with either as parent was present. The final
logged module is not proof of the hang's cause,
nor does the trace-server failure prove a compiler is needed. The separately
preserved D3D12 visual attempt did fail at `AllowShaderCompiling()` with
`-NoShaderCompile`. These observations do not establish a viable no-build
character-import or visual-review path. Do not remove no-build safeguards,
assume compilation is necessary, or retry into the same sandbox.

`tools\ship-art\run_placeholder_probe.py` now also passes the source-documented
`-notraceserver` switch to avoid that known denied helper, writes failure
evidence on exceptions, and records the Editor and launcher PIDs after job
assignment but before Editor resumption. It waits for the Editor to terminate
on cleanup. These adjustments have **not** been run in the Editor. Any future
attempt must use a new sandbox, establish why guarded
startup stalls and maintain the no-compilation restrictions. Even a successful
import requires reviewing every asset, dependency, axis, scale, material and
motion in-engine. Never use this script on the actual game project.

Offline checks, from the repository root:

```powershell
$env:PYTHONDONTWRITEBYTECODE='1'
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -m unittest discover -s tools\ship-art -p test_import_placeholder_crew.py -v
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -m unittest discover -s tools\ship-art -p test_no_compile_job.py -v
node .\tools\ship-art\validate-crew.js
```

No imported `.uasset` skeletal mesh or playable Unreal animation has been
produced by this pipeline. Before either NPC can be enabled, the gameplay
owners must supply and verify an appropriate animation class and movement
signals, actor-relative transforms, collision and trusted-view behavior,
stable encounter/death identities and recovery, navigation, replication,
combat, civilian consequences, dependencies and cook paths. These are
independent gates; placeholders do not waive them. Source poses have foot
sliding, penetration and capsule-fit issues documented below.

## Files and provenance

* `crew_civilian.gltf`, `crew_security.gltf`, `crew_player.gltf` reference the
  same `crew.bin` and three `crew_fabric_*.png` files; keep all four beside
  any glTF file.
* `preview.png` is a deterministic software sketch: civilian rest pose front,
  security idle three-quarter, player walk three-quarter. It is not Unreal,
  a physically based render, or a full animation review.
* `preview-stances.png` sketches crouch, prone and crawl poses.
* `tools/ship-art/generate-crew.js` creates the geometry, material factors,
  skeleton and animation from original numeric shapes and curves. No Epic
  mannequin files, third-party mesh/texture, trademarks or motion capture
  were used. This source is authored for this project; project ownership and
  distribution policies still apply.

Reproduce and validate from the repository root with Node.js built-ins only:

```powershell
node .\tools\ship-art\generate-crew.js
node .\tools\ship-art\validate-crew.js
node .\tools\ship-art\render-crew-preview.js
node .\tools\ship-art\render-crew-preview.js --stances
```

The source has 22,020 vertices, 34,552 triangles and eight material slots;
many overlapping shells and material draws require profiling and optimization.
Primary UVs are simple procedural projections. The suit and undersuit use
original 256×256 tileable fabric base-color, tangent-normal and glTF-packed
metallic/roughness texture studies; other material slots are flat factors.
These are not realistic clothing materials. Joint transitions were subdivided
and now have 1,388 blended vertices, but rigid attached pieces and simplified
skinning remain visibly stiff and can interpenetrate. This is not a quality
approval. The sealed visor is opaque, not a
modeled or animated face.

## Rig, coordinates and motion

glTF 2.0 uses metres, +Y up, +Z forward; the root is at the floor and the
bind-pose model reaches approximately 1.885 m. Do not equate this directly
with Unreal +Z-up centimetres: the importer's transform, front direction,
pivot, normals, tangents and scale must be inspected after an authorized
import. All three glTFs have identical 18-joint bind skeletons:

```text
root
└─ hips
   ├─ spine → chest → neck → head
   │              ├─ upperarm_l → forearm_l → hand_l
   │              └─ upperarm_r → forearm_r → hand_r
   ├─ thigh_l → shin_l → foot_l
   └─ thigh_r → shin_r → foot_r
```

Joint names describe source sides; their mapping to UE left/right and
retargeting must be confirmed. Source clips share one bind skeleton:
`idle_breath`, `walk_in_place`, `run_in_place`, `crouch_idle`,
`crouch_walk_in_place`, `prone_idle`, `prone_crawl_in_place`,
`stand_to_crouch` and `crouch_to_prone`. Reverse transitions are not authored.
There is no horizontal root motion, gait matching, IK, aim, weapon grip,
hit, interaction, death, or locomotion blend logic. The procedural walk
slides and the CPU-skinned feet penetrate the floor by about 1 cm at some
sampled frames; no motion is production animation.

The offline validator checks glTF binary/accessor bounds (including float32
encoded extrema), index validity,
finite normals, positive triangle area/winding, skin weights, hierarchy and
inverse binds, bind-pose preservation, quaternion key normalization and loop
continuity, transition endpoint matching, PNG CRCs and fabric packed
channels, and sampled CPU skinning. Nine samples per crouch/prone loop fit
the 120 cm/72 cm vertical envelope with a 1 cm floor tolerance; this does not
establish continuous-time or horizontal capsule fit. A horizontal prone body
extends beyond the 32 cm radius upright capsule. During transitions the pose
also exceeds the destination capsule height until the transition ends; the
native stance change is not synchronized to these source clips.
It is **not** a full Khronos conformance
validator and does not check all time samples, self-intersections, normal
shading, foot locking, rendering, performance or gameplay.

## Project integration is still blocked

The engine checkout's Interchange glTF translator contains skinned-mesh and
skeletal-animation import code, but this character has **never been imported
or tested** with it. No `.uasset`, Unreal `USkeletalMesh`, skeleton,
`UAnimSequence`, animation blueprint, `UAnimInstance` class or object path
exists for this study. No existing game actor, catalog, appearance provider
or approval gate has been changed. Engine plugin support, importer-generated
asset names, dependencies, cooking and packaging must be verified, not
inferred from source inspection. No Blender, glTF conformance validator or
FBX converter was available locally; Node generation does not depend on them.

Once separately authorized, import and inspect in a disposable Unreal project
first. Verify scale, pose, axis conversion, handedness, material slots,
skeleton and both clips; create a real `UAnimInstance`/animation blueprint
on the imported skeleton and verify dependency/cook paths. The civilian and
guard configs require a valid skeletal mesh **and animation class** plus an
explicit mesh-relative transform. Their roots are collision spheres, not
necessarily floor origins. Determine floor offset and facing from the actual
spawn setup rather than inventing a transform. The frontend preview accepts
a mesh and optional animation class from its trusted account-appearance
provider; it frames the finite local bounds from +X, so confirm that the
converted character actually faces its camera. These NPCs move collision
spheres through component movement; an animation blueprint must establish a
tested speed signal for those actors rather than assuming ordinary Character
Movement velocity. Do not enable spawn or claim visibility until the real
assets, class, transforms, lighting and replicated animation are validated.

`source-lock.json` pins the generated source dependencies. The exclusive
Editor owner may optionally run `tools/ship-art/crew_import_probe.py` in a
**fresh disposable** `tools/first-raid-level/editor-sandbox/` project after
explicitly selecting its absolute project directory with
`CREW_PROBE_SANDBOX_DIR`. The script rejects changed sources and existing probe
folders, imports only the civilian draft and attempts to save discovered mesh,
skeleton and animation assets. It creates no animation blueprint. It is
untested in Unreal and may leave partial assets on failure: inspect rather than
retry into the same folder. Material/shader import might trigger engine work;
the operator must use the authorized no-build/no-compilation procedure and
stop if it triggers prohibited processes. Neither success nor saved assets
would lift the director's rejection.

Potential replacement leads, **not downloaded or approved**: MakeHuman reports
its [core assets are CC0](https://static.makehumancommunity.org/about/license.html)
while software has separate AGPL/GPL terms; per-asset review and a working
authoring tool are needed for clothing and usable exports. Quaternius labels
its [Universal Animation Library](https://quaternius.com/packs/universalanimationlibrary.html)
CC0 and lists in-place clips; the complete pack and source are not all free,
and licensing must be verified for the exact release and dependencies. These
are research leads, not proof of quality, license clearance, ownership, access,
retargeting or a replacement for an original generation-ship character.

The player uses `AProximaCharacter`'s inherited skeletal mesh component,
with no native mesh or animation class assigned. Its default standing capsule
is 34 cm radius and 88 cm half-height; the source's 188.5 cm height exceeds
that capsule's 176 cm height. Confirm alignment, clearance and camera clipping
in the actual content class. Stance shifts the mesh vertically while the
capsule remains upright even when prone. An eventual player animation graph
can read `GetMovementStance()`, `GetMovementGait()` and CharacterMovement
velocity; it must supply crouch/prone poses, first-person visibility and
weapon handling that this source does not have. Use in-place motion; the
server's CharacterMovement owns displacement. None of these integrations
has been tested.

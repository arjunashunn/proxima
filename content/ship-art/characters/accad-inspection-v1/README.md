# ACCAD motion inspection — not game content

Source: [Open Motion Project by ACCAD / The Ohio State University](https://accad.osu.edu/research/motion-lab/mocap-system-and-data),
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The source is
`../accad-female1-source.zip`, SHA-256
`84543297a24fe9900449675837b5b7758c5208d0f56b699d10a3eb362a46530a`.
These glTF files are derivatives: BVH rotations were converted to quaternion
tracks, a marker mesh was added, and horizontal root motion was removed.
Retain this credit, source, license link and derivative notice with any copy
or further adaptation; comply with the full license.

The eight glTF/bin pairs are **source-rig inspection assets**, not a realistic
character, retarget, playable animation, approved mannequin, or verified Unreal
import. The original marker boxes exist solely to carry skin weights; they are
not character art. The engine's eligible target mannequin is not mounted and
its entitlement/dependency closure is unconfirmed. No Blueprint, Unreal asset,
gameplay change or engine test was produced.

Conversion assumes the selected BVH numeric distances are centimetres and
+Y is up, ignores the root OFFSET in favor of root position channels, preserves
the ordered Z/X/Y joint rotations, and sets horizontal root position to zero
on every frame. These assumptions and the resulting in-place motion require
independent engine/DCC validation. The conversion does not create loops,
foot locks, blends, collision, or an animation state machine.

`contact-sheet.png` shows sampled source skeletons at the start, midpoint and
end of each take. Each sample has an XY then a ZY orthographic view; rows are
in the order of the filenames in `tools/ship-art/audit_accad_bvh.py`. The
offline sketch shows low horizontal poses in the lying and crawling takes,
and crouch/lying transitions, but without a skinned model it cannot establish
face-down orientation, joint deformation, contacts or anatomical quality.
The continuous animation was not visually reviewed.

The whole takes are **not loops**: first-to-last maximum joint-angle
differences are approximately 64° for forward crawl and 90° for backward
crawl. The end of `A09_LieT2` versus the start of `A10_LieToCrouch` differs
by approximately 105° at the worst joint. These are simple source-rig endpoint
measurements, not perceptual scores; loop selection, blending and transition
authoring remain necessary.

To reproduce, use a **new** direct child under `content/ship-art/characters`;
existing directories are refused:

```powershell
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\convert_accad_bvh.py --archive .\content\ship-art\characters\accad-female1-source.zip --output .\content\ship-art\characters\accad-inspection-repro
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\render_accad_bvh.py --archive .\content\ship-art\characters\accad-female1-source.zip --output .\content\ship-art\characters\accad-inspection-repro\contact-sheet.png
```

Both verify the source hash. The visualizer uses the same conversion math as
the generated animation, not an independent DCC or Unreal implementation.
An authorized Editor owner must inspect axes, unit scale, pose, skin,
animation, retarget mapping, packaging and material behavior in a fresh
sandbox before any use. Do not start a build or shader compilation to do so.

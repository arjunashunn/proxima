# Experimental mocap retarget — rejected test character

**Not approved, playable, production-ready, or Unreal-verified.** The target is
the director-rejected original crew mesh and rig, used solely for testing.
The images retain its visibly toy-like and segmented appearance.

Motion: [Open Motion Project by ACCAD / The Ohio State University](https://accad.osu.edu/research/motion-lab/mocap-system-and-data),
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The motion was
converted from BVH, retargeted to the original project rig, made in-place and,
for two crawl takes, loop-blended. Preserve this attribution, source link,
license link and derivative notice with any redistribution or adaptation.
Source `../accad-female1-source.zip` SHA-256:
`84543297a24fe9900449675837b5b7758c5208d0f56b699d10a3eb362a46530a`.

`retargeted.gltf` and `retargeted.bin` contain six experimental clips and a
copy of the locked original civilian mesh/rig and fabric textures. The
converter verifies both source archive and original target locks before
writing into a new isolated directory. It uses explicit bone-name mappings,
180° source yaw, bind-direction alignment, an approximate pelvis-height scale,
and removes horizontal root motion. These are assumptions for this particular
test rig, not a general-purpose IK retargeter. There is no foot IK, calibrated
rest-pose/twist mapping, skinned floor constraint, UE animation blueprint, or
gameplay integration.

`diagnostics.json` reports every-frame ankle-joint height and near-floor joint
speed proxies before and after the loop blend. `skin-diagnostics.json` samples
nine CPU-skinned poses per clip, estimates each foot's lowest weighted vertex
and centroid, and reports whole-mesh lowest height against an assumed Y=0
floor. Neither report detects real contacts, continuous-time penetration or
sliding, capsule fit, or actual game movement. Empty near-floor sets are not
proof that feet are planted.

The 30-frame end blend closes both crawl takes' quaternion/hips **position
seams**, from approximately 84.6°/101.0° worst-joint differences to 0°.
It does not guarantee velocity continuity: the largest first/last-frame
angular-speed magnitude differences are approximately 170°/s and 22°/s.
No loop is approved; the long takes and the crossfade still require a human
animation review, foot locking and timing work.

`retarget-preview.png` shows six CPU-rendered stills: crouch, crouch-to-lying,
lying, two forward-crawl samples, and one backward-crawl sample. The lying
stills appear face-up, not established prone; some joints/garments visibly
intersect and the target remains rejected. This is not a continuous-motion
review. Sparse skinned samples reach **17.3 cm below** the assumed floor in
the crouch-to-lying take and **13.2 cm below** in forward crawl. At the nine
forward-crawl samples neither foot's weighted vertices meet the ±3 cm
near-floor proxy. These observations block use; the current pipeline is an
experiment, not a usable shipped animation solution.

Reproduce the retarget into a **new** direct child of
`content/ship-art/characters`; existing folders are never overwritten:

```powershell
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\retarget_accad_crew.py --archive .\content\ship-art\characters\accad-female1-source.zip --output .\content\ship-art\characters\accad-crew-retarget-repro
node .\tools\ship-art\render-retarget-preview.js .\content\ship-art\characters\accad-crew-retarget-repro
node .\tools\ship-art\diagnose-retarget-skin.js .\content\ship-art\characters\accad-crew-retarget-repro
```

The preview and skinned diagnostics scripts refuse to overwrite their outputs.
All eight generated files reproduce
byte-for-byte; tests exercise source/target integrity, quaternion alignment,
loop closure, finite curves and CPU skinning. None constitutes visual or
runtime approval. Further work needs a qualified animator, a suitable
approved rig, explicit bone-axis mapping, floor/hand/foot constraints,
collision-aware transitions and independent Unreal validation.

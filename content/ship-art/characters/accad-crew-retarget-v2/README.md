# Rejected-rig retarget experiment, v2

**Source-only diagnostic; rejected character and motions are not approved or
usable for production.** No Unreal import, gameplay or continuous-motion
review was performed.

Motion adapted from [Open Motion Project, ACCAD / The Ohio State University](https://accad.osu.edu/research/motion-lab/mocap-system-and-data),
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The BVH motion was
converted, retargeted to the original project rig, made in-place, loop-blended
and further adapted with seam conditioning and vertical floor lift. Preserve
this attribution, source and license links, and change notice when sharing.
Source `../accad-female1-source.zip` SHA-256:
`84543297a24fe9900449675837b5b7758c5208d0f56b699d10a3eb362a46530a`.

The v1 source and underlying conversion assumptions are documented in
[`../accad-crew-retarget-v1/README.md`](../accad-crew-retarget-v1/README.md).
The v2 postprocessor conditions both crawl loops over six samples at each end.
It holds the first two and last two samples at the same transform, giving zero
discrete linear and angular velocity at the wrap seam; this deliberately
introduces a short pause and does not guarantee natural motion. It then lifts
hips vertically to satisfy a 2 mm floor margin for every CPU-skinned vertex
at each keyframe and the quarter, half and three-quarter points between keys.
The lift is rate-limited approximately to 0.8 m/s by spreading it to adjacent
frames, which can add floating; this is not foot IK or contact correction.

`repair-diagnostics.json` records 7,902 sampled times across the six clips.
Before float32 serialization, the lowest modeled mesh point in every clip is
at least 2 mm above the assumed Y=0 floor at those times; this is **not a
continuous-time bound**. Independent `skin-diagnostics.json` samples the
saved glTF nine times per clip and measured minimum values of approximately
2 mm. The independent automated test also samples five points per clip and
verifies exact seam transforms in the saved float32 curves. Neither procedure
verifies Unreal's importer or interpolation.

The lift reaches 18.6 cm and is not an anatomical solution. In the forward
crawl, the dense proxy's lowest foot-weighted vertices are still at least
8.5 cm and 8.8 cm above the floor; the independent nine samples contain no
near-floor foot samples. Sparse centroid sliding estimates are not physical
contact measurements. Cross-clip transition continuity, body self-collision,
collision capsules, hands, and floor clearance between the sampled times
remain unverified.

`retarget-preview.png` and `retarget-floor-preview.png` are CPU-rendered still
contact sheets, not Unreal renders or motion reviews. The latter overlays an
assumed Y=0 reference grid, without ground occlusion or shadows. The lying samples still appear face-up, not
established prone; joint and garment intersections and the rejected toy-like
character are visible. None of these clips is approved as prone, crawl, or
any other production animation.

Reproduce without overwriting existing folders:

```powershell
node .\tools\ship-art\repair-retarget.js .\content\ship-art\characters\accad-crew-retarget-v1 .\content\ship-art\characters\accad-crew-retarget-v2-repro
node .\tools\ship-art\diagnose-retarget-skin.js .\content\ship-art\characters\accad-crew-retarget-v2-repro
node .\tools\ship-art\render-retarget-preview.js .\content\ship-art\characters\accad-crew-retarget-v2-repro
node .\tools\ship-art\render-retarget-preview.js .\content\ship-art\characters\accad-crew-retarget-v2-repro --floor-guide
node --test .\tools\ship-art\test-retarget-repair.js .\tools\ship-art\test-retarget-crew.js
```

The test targets this v2 experiment, not the reproduction directory.
The scripts create no Unreal assets. A suitable approved character, proper
retarget calibration, animator review and genuine ground-contact constraints
remain prerequisites for any use.

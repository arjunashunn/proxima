# Ship-interior modular source studies

**Draft, not production art.** These are original procedural geometry and
textures created for this project, with no external meshes, artwork, fonts or
template mannequin content. They are not imported, visually reviewed in
Unreal, or approved. They do not constitute three finished interiors. The
separate mesh shells intersect, UV projections overlap by face, and there are
no authored lightmap UVs, LODs, baked lighting, Unreal materials or collision.

## Reproduce and inspect offline

From the repository root, using Node.js:

```powershell
node .\tools\ship-art\generate-ship-kit.js
node .\tools\ship-art\generate-materials.js
node .\tools\ship-art\generate-material-gltf.js
node .\tools\ship-art\validate-ship-kit.js
node .\tools\ship-art\validate-materials.js
node .\tools\ship-art\validate-material-gltf.js
node .\tools\ship-art\validate-kit-layout-fit.js
node .\tools\ship-art\render-kit-preview.js
node .\tools\ship-art\render-kit-preview.js --scenes
```

`preview.png` is a simple orthographic software render of twenty source meshes,
not an Unreal or physically based render. Left to right, top to bottom: deck,
service deck, standard and conduit bulkheads; intake bulkhead, two overhead
undersides and 200 cm cover; three area signs and fixture underside; bench,
cart, manifold and vessel; kiosk, transit bench, 250 cm cover and narrow
bulkhead. `scene-preview.png` is three small **illustrative compositions**, not
the actual maps: maintenance, transit and reclamation, left to right. The
software renderer samples the actual source base-color, roughness and normal
maps with approximate lighting, not a PBR implementation. Both previews were
inspected offline: the detailed panels and mechanical silhouettes read better,
but the rooms remain repetitive, dim and sparsely furnished. They need real
level composition, lighting and material review.
The map owner's authorized isolated editor attempt was stopped before visual
review after it unexpectedly launched build-related validation processes;
no further editor session was launched by this owner.
On 2026-12-13 the map owner subsequently ran the full compensated importer in
the disposable `tools/first-raid-level/editor-sandbox/art-full-reflected`
project: the log reports zero errors and the owner reports 71 saved assets.
The map owner reports all 71 draft assets saved and reloaded with bounds,
slot, UV-channel/index and box-collision metadata checks, and three
geometry-only studies saved and reloaded using the corrected kit. Sampled
WorldStatic overlaps found floors at 44/44 marker positions and clear
aperture centers at 13/13. These studies are not gameplay maps and do not
validate capsule traversal, line of sight, dynamic navigation, appearance or
gameplay. Native door, guard, extraction and loot classes were not loaded in
the content-only project; no assets were promoted.
The owner observed no build/compile in a sampled process monitor, which may
miss short-lived processes. Legacy OBJ imports warned of missing smoothing
groups; authored normals and resulting shading require visual verification.

The mesh validator checks bounds, triangle area, indices, explicit normal
winding, material names, metric UV triangle area and edge lengths, and the absence of the OBJ smoothing
statement that caused Interchange warnings during an earlier door attempt.
Texture checks cover PNG integrity, dimensions, roughness channels, normal
length, variation, edge continuity and glTF metallic/roughness channel
packing. The glTF sanity checker verifies material slots and buffer ranges,
not full Khronos conformance. Layout checks prove only dimensional
decomposition against the three current JSON footprints. None verifies Unreal
import, texture shading, placement, silhouette at gameplay distance, lighting,
navigation, collision, performance, replication or a shipping build.

## Structural module contract

Dimensions are centimetres, +Z up. Structural pivots are at their bounding
box centers. Intended structural package names are
`/Game/ShipLayouts/Assets/<name>.<name>` (for example
`/Game/ShipLayouts/Assets/SM_Deck_300.SM_Deck_300`); these packages **do not
exist yet**. Source OBJ files and `ShipKit.mtl` are in this directory.

| Name | Local X × Y × Z cm | Use |
|---|---:|---|
| `SM_Deck_300` | 300 × 300 × 100 | Deck field, top at Z=+50 |
| `SM_Deck_300_Service` | 300 × 300 × 100 | Same-bounds maintenance hatch variant |
| `SM_Deck_50x300`, `SM_Deck_50` | 50 × 300 × 100; 50 × 50 × 100 | Deck strips and corners |
| `SM_Overhead_300` | 300 × 300 × 100 | Overhead field, detailed underside at Z=−50 |
| `SM_Overhead_300_Service` | 300 × 300 × 100 | Same-bounds service-access variant |
| `SM_Overhead_50x300`, `SM_Overhead_50` | 50 × 300 × 100; 50 × 50 × 100 | Overhead strips and corners |
| `SM_Bulkhead_300x600`, `SM_Bulkhead_50x600`, `SM_Bulkhead_25x600` | 50 × 300/50/25 × 600 | 600 cm walls and endpoint infills |
| `SM_Bulkhead_300x600_Conduit`, `SM_Bulkhead_300x600_Intake` | 50 × 300 × 600 | Optional same-bounds service/vent variants |
| `SM_Cover_300`, `SM_Cover_50` | 50 × 300/50 × 200 | 200 cm cover |
| `SM_Cover_300x250`, `SM_Cover_50x250` | 50 × 300/50 × 250 | 250 cm reclamation cover |

Use unscaled 300 cm modules, 50 cm infills, and 25 cm bulkhead endpoints.
Tile floors and ceilings using 300 squares, 50×300 strips, and 50 squares
at corners; rotate strips 90 degrees where needed. For the existing layouts,
deck Z-center −50 gives floor Z=0 and overhead Z-center 650 gives underside
Z=600. Wall pivot Z=300 and cover pivot Z=100 or 125 place bottoms at Z=0.
The map owner's current tiler instances the base modules at unit scale; that
does not validate their Unreal import or actual maps. Do not cover door apertures with modules.
Door hinge-side wall collision must leave the movement owner's requested
clearance; the 25 cm infill does not by itself solve the 7 cm hinge gap.
Investigate floor/door-box tangency and door sweeps in Chaos before approval.

Use simple box collision for each wall, deck, overhead or cover segment,
or dedicated independent gameplay collision volumes. Do not derive collision
from decorative triangle shells. Avoid duplicate overlapping wall collision,
especially at module corners and doors; verify visibility, pawn, projectiles,
navigation, slope and adjacency in-engine. Decorative objects should have no
collision unless deliberately authored and approved. Luminaire geometry does
not emit light: a separately placed/tuned Unreal light and emissive material are
required.

## Area accents and source materials

`SM_Sign_Maintenance`, `SM_Sign_Transit`, `SM_Sign_Reclamation` are 10 × 180 ×
60 cm, and face local +X. Their arrows point along local +Y; each `_Reverse`
variant points along −Y without negative actor scale. These three pictogram and
color studies do not encode an approved language, universal wayfinding
meanings or accessibility guarantee.
`SM_Luminaire_180` is 180 × 36 × 20 cm. `SM_ServiceBench` (180 × 80 × 102),
`SM_TransitBench` (200 × 60 × 112), `SM_ReclamationVessel` (96 × 94 × 178),
`SM_CoolantManifold` (220 × 150 × 224), `SM_TransitKiosk` (104 × 140 × 222),
and `SM_ServiceCart` (164 × 108 × 165) are visual studies; their modeling
origins are not necessarily bounding-box centers. Gauges, wheels, fixtures,
screen and valves are static visuals, not functional machinery. Proposed
props/sign/light package names are
`/Game/ShipArt/Kit/<name>.<name>`; none exists yet. Keep them out of traversal
and door sweeps until clearances and any gameplay collision are verified.

As starting compositions only: maintenance uses the service bench and warm
safety sign; transit uses the seat and blue-green sign; reclamation uses the
vessel and green sign. All three use a common luminaire, structural palette
and scene-specific fixture placement. These few assets cannot by themselves
establish distinct finished environments.

For the director's benchmark brief, apply only the broad design principles
from [The Forever Winter guide](https://store.epicgames.com/news/forever-winter-guide-how-to-survive-character-classes-water/)
and [The Division Dark Zone guide](https://www.ubisoft.com/en-us/game/the-division/news-updates/4nt1X6YmHKWn2FxfrbuHx1/tips-tutorials-what-awaits-you-in-the-dark-zones/),
not their assets, lore or layouts. Use original shipboard route signs at
junctions, repeated landmarks visible from approaches, and plausible work
areas rather than decoration in navigation paths. Keep a quiet alternate route
legible alongside exposed shortcuts; use cover rhythm to preserve both
approach choices and readable sightlines. Place lighting to reveal route and
human silhouettes without communicating a false extraction or safety state.
The map, gameplay and audio owners must provide and test overlapping routes,
audible/visible civilians, stronger autonomous forces, valuable loot,
extraction tradeoffs and clear consequences. No such behavior is implemented
by these meshes or the preview.

`../materials/` contains six independently generated 512×512 tileable texture
studies: Hull, Deck, Safety, Transit, Reclamation and bare Metal. Each has
RGB BaseColor, grayscale RGB Roughness, RGB tangent Normal, and a glTF-packed
MetallicRoughness PNG (green roughness, blue metallic); `materials.json` records
the paint-versus-metal scalar intent. `material-swatches.gltf` binds these to
actual standard glTF 2.0 metallic-roughness material definitions on six
swatches. The offline checks verify the map channels and glTF references, but
do not establish physical fidelity, full format conformance or render quality.
Import BaseColor as sRGB; import Roughness, packed maps and Normal as linear,
assign normal-map compression, and verify the green-axis convention. Create
and review actual Unreal materials/instances; `ShipKit.mtl` contains only flat
preview swatches and does not bind the texture studies.

The kit's primary UV projections use one UV unit per 100 cm of surface; values
outside 0–1 intentionally repeat. Offline triangle edge/area checks verify
approximately uniform density, not unique unwraps, seam invisibility or
lightmap suitability. Do not assume OBJ import preserves UV orientation,
scale, axes, pivot, material slots or normals without engine inspection. The
main bulkhead now has 5,820 triangles and six material slots, while the
manifold has eight material slots. Hundreds of repeated modules may be costly:
atlas/instance strategy, triangle count, draw calls, LODs and memory require
profiling and optimization before any beta-quality claim.

## Draft Unreal import pipeline

`../import-manifest.json` locks 32 source OBJs, both MTL libraries,
`materials.json`, and 18 used PNGs by SHA-256, with source slots, bounds and
intended packages. The 13 required structural modules go to
`/Game/ShipLayouts/Assets/`; optional variants and props go to
`/Game/ShipArt/Kit/`, and doors to `/Game/ShipArt/Doors/`. The map tiler
selects only the base modules. Materials and textures are under
`/Game/ShipArt/Materials/`. This manifest describes **intended** assets;
none has been imported or approved.

Run offline checks from the repository root with the bundled Python:

```powershell
$env:PYTHONDONTWRITEBYTECODE='1'
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\ship_import_contract.py
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe .\tools\ship-art\prepare_ue_obj.py --prepare
& .\UnrealEngine\Engine\Binaries\ThirdParty\Python3\Win64\python.exe -m unittest discover -s .\tools\ship-art -p test_import_pipeline.py -v
```

Only after reviewing deliberate source changes, regenerate the lock with
`ship_import_contract.py --write-manifest` and rerun all source validators.
Regeneration accepts the current source; it is not an art approval.
The UE legacy OBJ importer was observed to reflect Y: an unadjusted door
frame imported at Y −316..16 instead of −16..316. The prepare step derives
`../ue-obj/` sources from the locked originals by negating Y for positions
and normals and reversing triangle winding while retaining UV references.
It refuses to overwrite a different existing file. The Unreal importer
revalidates every derived file against its original and imports those instead;
never edit them directly. A fresh in-engine check of the compensated leaf,
frame, signs, winding, normals, UVs and pivot is still required. Geometry
studies using the original OBJs may have mirrored details even when centered
module bounds and box collision appear correct.

The future operator must first obtain separate authorization for an isolated
Unreal Editor session. Do not run this as a build or unattended startup.
The importer does not explicitly request shader compilation; graph editing can
still trigger engine work, and real shader/visual validation needs separate
authorization. Ensure the Python and Editor Scripting Utilities plugins
are enabled and the legacy OBJ factory is active
(`Interchange.FeatureFlags.Import.OBJ` is `0`). Record and restore any
operator-changed console settings; the script does not change this variable.
In the authorized project Editor, run `py` with the absolute path to
`tools\ship-art\import_ship_art.py` from the Editor Python console.
For an explicitly selected disposable project under
`tools\first-raid-level\editor-sandbox\`, set `SHIP_ART_SANDBOX_DIR` to that
project's absolute directory before starting the Editor. The importer refuses
an unmatched project or an override outside this sandbox and checks on-disk
destinations inside the selected project. Never point it at another owner's
existing assets. This sandbox option and the full importer remain untested.

The entry point refuses an unexpected project, source hash/slot/tiler drift,
or any existing destination asset or on-disk package. It imports with
materials and textures disabled on the OBJ factory, scale 1, authored
normals, generated tangents and lightmap UVs, then binds explicit material
graphs. Base-color textures are sRGB, normal and roughness textures linear;
normal and masks compression and sampler types are set explicitly. The source
normal maps import with green flip **off as a provisional convention**, not
as proof of correct handedness. Base colors are tinted per original MTL
slot; seals, markings, screens and diffusers use flat draft materials.
Metric kit UVs use channel 0 with unit tiling; door UVs have their own source
projection. Packed glTF maps are not used in Unreal graphs.

Imports check output paths, bounds and pivots, slot names and binding, at least
one source UV channel, at least two render UV channels and a valid nonzero
lightmap index, plus structural collision count and inspectable box dimensions.
This tests channel presence, not the generated unwrap's non-overlap or quality.
Structural boxes are simple-and-complex, intended for component-owned
`BlockAll`; door and decorative meshes have no simple collision and door
components must disable mesh collision in favor of their native boxes.
Reflection access, legacy OBJ conversion, generated lightmap quality and
import options have **not** been tested against a live Editor. Any missing
API, inaccessible collision data, wrong shape or other mismatch stops the
script. It does not roll back: a failure, including one while saving, may
leave partial session or disk assets; inspect and remove those manually
before retrying. Do not overwrite another owner's assets.

No source or mocked check proves Unreal axis/UV preservation, tangent-space
handedness, generated lightmap unwraps, visually correct shading, physical
collision, navigability, shader compilation, dependency cooking, performance,
or final visual quality. Inspect these in an authorized Unreal session,
including both door orientations and swings, before integration or approval.

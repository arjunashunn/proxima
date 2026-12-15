# FPS environment direction studies

These are **blockouts, not photorealistic or production-ready environments**.
They explore the supplied references through original geometry, without
embedding reference images or copying specific film sets. They do not replace
the draft component library or represent complete ship areas.

| Study | Scene | Direction explored |
|---|---|---|
| `industrial-fps.png` | `Industrial FPS work bay` | Machinery, maintenance benches, overhead services, task lighting and worn metal |
| `organic-fps.png` | `Organic FPS life support` | Cultivation racks, grow lighting and water-processing equipment |
| `clean-fps.png` | `Clean FPS public atrium` | Bright surfaces, rounded supports, integrated lights and restrained controls |

`fps-direction-studies.blend` contains all three scenes; the separately
saved `industrial-fps.blend` contains the industrial study. Both copies also
contain scenes already present in Blender when saved. The images are Eevee
renders at 1600 x 900, with cameras 1.65 m above the modeled floor and a
21 mm lens. The camera height is a presentation reference, not a validated
gameplay camera contract.

The images remain substantially below the requested photorealistic target:
geometry is simplified and repetitive, foliage is schematic, and materials
lack authored production texture sets and realistic surface detail. The
industrial render is an early work-bay study, not a finished machine shop.
There are no approved modular exports, lightmap UVs, LODs, gameplay collision,
interactions, navigation or Unreal lighting/performance validation. The scenes
are closed compositions rather than playable maps. They require a substantial
asset, material, lighting and in-engine review pass before production use.

## Refined lighting and detail pass

The separate `refined-fps-scenes.blend` preserves the revised scenes without
overwriting the earlier Blender files. The `*-refined.png` images are actual
1920 x 1080 Cycles renders, using 96 samples with denoising and the same
1.65 m eye-height reference, not image-generated paintovers.

- Industrial: replaced coarse noise materials with fine surface response;
  added bent service runs, analog instruments, machinery fittings, floor
  grating, a detailed lathe, drill press, hand tools and a recovery cart.
- Organic: replaced the original schematic foliage with individually varied,
  curved leaves and material variants; added irrigation branches, brackets,
  reflectors, drainage, vessel fittings and container details.
- Clean: added curved reception and seating assemblies, ceiling coves,
  brushed trim, floor inlays, screen typography and a deeper portal composition.

These are improved offline presentation studies, **not an accepted
photorealistic art benchmark or a production-ready FPS environment**.
Close-up assets, foliage, usage-driven wear, material variety and composition
still need further art review against the supplied references. Procedural
Blender shaders have not been baked or translated into Unreal materials.
The existing export, collision, gameplay and performance limitations above
still apply; these renders do not prove real-time quality or frame rate.
The refined file also retains earlier scenes and hidden superseded geometry.

## Reference-led spatial revision v02

`reference-revision-v02.blend` adds two new scenes; the earlier scenes and
saved Blender revisions remain intact. Organic was not revised in this pass.
Use Blender's scene selector to choose:

- **Industrial layered control bay v02:** angled instrument banks, chamfered
  structural frames, overhanging equipment coffers, ribbed utility runs,
  analog gauges, suspended monitors and asymmetric warm/cool practicals.
  The new composition replaces the plain-cabinet visual rhythm.
- **Clean observation atrium v02:** an approximately 11.6 m-high central
  volume, galleries at 3.8 m and 7.6 m, modeled stairs, glass balustrades,
  swept structural supports, and four approximately 11 m-high pressure-window
  panes. Original distant stars and exterior ship trusses sit beyond the
  transmissive glazing. This is a deep-space visual study, not an Earth-orbit
  or mission-location decision.

| Render | Camera and output |
|---|---|
| `industrial-v02.png` | Ground eye height 1.65 m; 1920 x 1080; Cycles, 64 samples |
| `industrial-v02-detail.png` | Close instrument-bank view at 1.65 m; 1600 x 1000; 48 samples |
| `clean-v02.png` | Ground eye height 1.65 m; 1920 x 1440; Cycles, 64 samples |
| `clean-v02-upper.png` | Upper-gallery eye height 5.45 m, 1.65 m above its deck; 1600 x 1200; 48 samples |

Both scenes include the alternate camera objects. Main cameras and render
settings are retained in the saved file. The four final PNGs are actual scene
renders with denoising; the smaller `*-v02-preview.png` files are draft views.

The supplied industrial screenshots and fan art guided density, equipment
layering and lighting; the clean references guided vertical circulation and
observation glazing. No reference images, logos, film sets, external meshes
or textures are embedded in these scenes.

Checks confirmed that the two stair openings pass through both their slab
and walking-surface meshes, the observation material has full transmission
with IOR 1.46, and the modeled window thickness is 35 mm. These checks do
**not** establish structural/pressure engineering, human egress compliance,
capsule clearance, navigation, gameplay safety or photorealism acceptance.
The upper camera is an art-review view, not a validated playable viewpoint.
All existing Unreal import, collision, performance and release limitations
still apply.

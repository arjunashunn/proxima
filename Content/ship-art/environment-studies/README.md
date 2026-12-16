# Ship environment direction studies

**Draft concept models, not photorealistic or production-ready.** This is a
first set of 33 original studies, not an exhaustive ship asset inventory or
three finished interiors. Film and television references informed broad mood
only; no external meshes or artwork were used.

| Collection | Components |
|---|---|
| Clean | Wall, deck, ceiling, door frame, door leaf, light, terminal, cabinet, case, bench |
| Organic | Wall, grow rack, grow light, water tank, biofilter, nutrient pump, manifold, basin, filter, seed case, control panel |
| Industrial | Wall, deck, beam, vent, conduit, bulk crate, pressure vessel, engine module, machine bench, tool chest, light, control panel |

`environment-studies.blend` contains a scene for each collection. Each scene
has a hidden `<Style> source meshes` collection: unhide it in Blender to edit
the original-sized meshes. The visible gallery copies are scaled for display
and **are not to scale relative to one another**. The file also contains the
previously open default and bulkhead-study scenes. The three
`<style>-overview.png` files show every component with a label. Individual
FBX exports are in the corresponding style directory.

The FBX files round-tripped through Blender with one mesh each, nonempty
geometry and material slots, and dimensions within 2 mm of the Blender
sources. This does not verify Unreal import, appearance, axes, collision,
UVs, or gameplay. These files are not included in the existing locked import
manifest and have not been integrated into the game.

## Important limitations

- The meshes are simple intersecting shells with flat preview materials;
  foliage is schematic. They have no authored production textures, unique
  lightmap UVs, LODs, or collision, and no photorealism or performance
  claim is made.
- Fixtures are geometry, not functioning lights. Cases, cabinets, controls,
  pumps, machinery and doors have no interaction, animation, simulation,
  inventory or loot behavior. No gameplay meaning is assigned by appearance.
- Meshes are built in Blender metres, +Z up, with an origin at the floor
  center and a front facing approximately -Y. They are **not** drop-in
  replacements for the existing kit: wall thickness, axes and pivots differ,
  and the door leaf does not use the specified hinge pivot or thickness.
  Match each asset to the owning layout and door contract before any use.
- Further work requires detailed reference and material development, foliage,
  mechanical plausibility, modular fit, authored collision, production UVs,
  lighting, performance budgets and in-engine visual/gameplay review.

# Bulkhead direction studies

**Status: draft; not photorealistic or production approved.** Two original
wall modules explore a clean passenger-facing finish and a more exposed
service finish. They are not finished interiors, maps, or replacements for the
locked ship kit. The shapes and materials are original project studies, not
copies of film assets or locations.

The Blender source is `bulkhead-studies.blend`; its `Bulkhead studies` scene
contains both meshes and a preview setup. `bulkhead-studies.png` is an Eevee
preview, not an Unreal render. Individual FBXs are exported at a centered
pivot before being arranged for the preview. The copy also contains Blender's
original default scene.

Both modules occupy 50 x 300 x 600 cm, with +Z up and the detailed face on
local +X in Blender. An isolated Unreal 5.8 content-only import confirmed
centered bounds of approximately [-25, -150, -300] to [25, 150, 300] cm;
the clean mesh had five material slots and the industrial mesh four.
The final FBX import completed with zero warnings and errors. This check
did not establish imported face orientation, normals, lightmap quality,
material appearance, collision, navigation, or performance. The imported
assets were saved only in a disposable probe, not the game project.

The models use intersecting component shells, overlapping primitive UVs,
and flat material values. They have no authored production texture maps,
bespoke lightmap UVs, LODs, or collision. The light strips are not emissive.
The preview does not demonstrate photorealism. Before gameplay use, create
and review appropriate materials and UVs, specify collision separately from
decorative details, verify axis/pivot and tiling in Unreal, assess in-level
lighting and readability, and profile against agreed budgets. Follow the
existing layout and art-owner approval gates; do not add these exports to the
locked import manifest or replace existing modules without that review.

`tools/ship-art/blender-bulkhead-study.py` describes the Blender construction.
It refuses to overwrite the listed outputs; use a clean destination when
regenerating. Running it saves a copy of the active Blender file, including
any pre-existing scenes and data, so use a fresh Blender session.

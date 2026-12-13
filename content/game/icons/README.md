# Shipboard item icon sources

`icon-manifest.json` records eleven original per-item PNG source illustrations
for canonical catalog definitions. Each image is 256×256 RGBA with a
transparent background; there is no atlas. The opaque versioned keys follow
`icon.shipboard.<item-token>.v1`. The manifest records source SHA-256 values
and proposed Unreal package names.

The mapping is independently versioned as
`proxima.shipboard.item_icons` `1.2.0` and bound to the exact catalog ID and
revision in the manifest. Increment the manifest version whenever source
art or its definition-to-key mapping changes; never reuse an existing manifest
revision for different content. This does not revise the canonical catalog.

The manifest is **source-only**: no texture has been promoted to the game
project, cooked, or added to a UI allowlist. The proposed package names are not
runtime references.
The current ship-art importer supports its fixed PBR source set and does not
process item UI icons. A future authorized import must use an independent UI
texture workflow that preserves alpha, sRGB intent, and UI compression, then
validate actual `UTexture2D` dependencies before the UI owner adds hard
references to its vetted registry.

The canonical gameplay catalog does not contain these keys. The local service's
authenticated gameplay catalog envelope adds `icon_manifest_id` and
`icon_manifest_version`, both strings or both null, and adds a nullable
`icon_key` to each item. Null manifest fields mean projection unavailable;
an item key is null where there is no validated mapping. The service fails
closed to null fields for invalid or catalog-mismatched manifest bindings.
The response never carries
source or package paths. A client must match account, catalog ID/version and
an approved manifest ID/version before looking up a key in an approved
cooked hard-reference allowlist; otherwise it displays text. The service
owner reports Node-level projection tests passing; native and runtime behavior
have not been verified. No approved texture integration exists yet.

The weapon and ammunition icons are original AI-generated concept sources,
derived from the source image IDs recorded in the manifest. Both were
downsampled from the generated RGBA image to 256×256; the ammunition icon
also has a manually drawn tether from the bolt to the cartridge. Their
silhouettes are presentation concepts, not verified models or engineering
specifications. All eleven assets still require provenance, visual consistency,
actual UI-size review and import approval before in-game use.
The transit manifest was regenerated from its prior concept after a visual
review rejected its halo and clipped top. Its new source was downsampled and
near-transparent noise removed, then inspected against dark and light
backgrounds. Automated checks also enforce edge padding and flag excess pale
semi-transparent fringe pixels. The director passed the source visual gate for
this revision only; provenance, production import, cook and in-game rendering
remain separate approval gates.

## Isolated editor probe

Only the designated map/editor owner may execute
`tools/content-validator/editor/import_shipboard_icons.py`, in a fresh
explicitly selected `ShipProbe.uproject` directly under
`tools/first-raid-level/editor-sandbox/`. Set
`PROXIMA_ICON_SANDBOX_PROJECT` to that project directory and
`PROXIMA_ICON_MODE=create`; run the script through the editor's Python
facility with compilation, shader compilation, and cooking disabled. Run the
same script in a **fresh editor process** with `PROXIMA_ICON_MODE=verify`
to reload saved assets. Never run this script in the game project.

The script pins the manifest SHA-256, catalog and manifest versions, all
source hashes and safe destination mappings. The locked mapping authorizes
only this sandbox probe, not production assets or a UI registry. It rejects
existing destination assets and evidence; it does not overwrite or clean
them. Failure may leave partial sandbox assets for the editor owner to
inspect; do not retry into that sandbox. The verify phase checks the
reloaded `Texture2D` dimensions, sRGB, `TC_EDITOR_ICON` (uncompressed RGBA8),
UI texture group, and alpha-not-disabled setting, and writes separate
create/verify evidence files. This engine version has no `TC_UserInterface2D`;
the importer fails before import if its RGBA8/UI equivalents are unavailable.
Source alpha is validated offline, but those settings do not prove rendered transparency,
actual UI appearance, cook, runtime behavior, or approval. A first create
attempt failed before saving because the engine lacks `TC_USER_INTERFACE2D`;
its partial sandbox was retained. A fresh isolated
`tools/first-raid-level/editor-sandbox/icons-source-lock-2/` probe then
created and reloaded all eleven assets in separate editor processes; see
`result-icons-create.json` and `result-icons-verify.json` in that sandbox.
Those results cover the superseded `1.1.0` manifest. For `1.2.0`, the editor
owner reports successful create and independent-process reload in the fresh
`tools/first-raid-level/editor-sandbox/icons-source-lock-3/`; its
`result-icons-create.json` and `result-icons-verify.json` pin manifest SHA-256
`7eb939c97da4be65da4fe3a4f4574fb7aecde23a6b22c4b4c413a20cec8ecaa7`.
The probe checks settings and dimensions, not rendered alpha or game use.
The editor owner reports sampled process monitoring saw no compiler or build;
sampling cannot exclude short-lived processes. These sandbox results are not
production imports or visual approval.

Validate catalog, icon metadata, references, hashes, PNG dimensions, RGBA
encoding, and alpha coverage with:

```powershell
node tools\content-validator\bin\validate-shipboard-catalog.js content\game\shipboard-catalog.json
```

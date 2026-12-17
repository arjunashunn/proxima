# Art Production Foundation

**Status:** Provisional production guidance; not an approved art bible or
authorization to produce assets. The repository baseline describes art and
gameplay systems as planned, and the world foundation is explicitly a setting
proposal. All setting, faction, technology, location, and visual assumptions
below are **unapproved** pending review. This document defines no canon,
implemented systems, asset counts, or delivery dates.

## Provisional visual language

**Working direction (unapproved):** restrained, tactile industrial realism for
a generation ship where maintenance and logistics are visible in the
built environment. Favor functional forms, repairable construction, clear
human scale, and evidence of repeated use over spectacle, pristine
science-fiction luxury, or generic military ornament. Environments should
suggest people maintaining essential infrastructure without depicting
constant catastrophe or a uniformly ruined ship.

- **Silhouette and composition:** establish readable shapes at gameplay
  distance; use structural rhythm, access routes, and controlled sightlines to
  make spaces legible. Reserve unique silhouettes for navigation landmarks and
  important characters or objects. Keep clutter out of critical traversal,
  combat, and interaction reads.
- **Form and detail:** communicate function before decoration. Use layered,
  serviceable assemblies, visible fasteners, guards, labels, and repair
  patches where justified. Avoid unsupported exotic machinery or invented
  technology presented as established fact.
- **Color and value:** begin with a mostly quiet neutral value structure, then
  use limited, consistent accents for wayfinding, safety, and authored
  distinctions. Do not assign fixed faction colors or gameplay meanings until
  approved. Maintain contrast between interactable/readable elements and
  background without making every important object glow.
- **Materials and wear:** define a small, reusable material family spanning
  painted and bare metal, polymer/composite, glass, fabric, and structural
  surfaces. Wear should follow use, exposure, handling, and repair; avoid
  random grunge as a substitute for history. Pressure boundaries and safety
  equipment must read clearly where the design requires them.
- **Lighting and atmosphere:** favor plausible, motivated fixtures and
  legible gameplay values. Distinct lighting conditions may support orientation
  and mood, but must not obscure threats, routes, or interaction cues. Any
  exterior, gravity, or habitat assumptions remain unapproved; playable
  environments remain aboard the ship.
- **Human presence:** use clothing, equipment, and personal objects to imply
  varied roles and lived experience, not fixed moral alignment or
  faction-wide uniformity. Avoid implying a finalized culture, language, or
  military doctrine.
- **UI and visual effects:** prioritize hierarchy, readable state, restrained
  effects, and accessibility. Art defines visual presentation; gameplay/UI
  owners define state meaning, input behavior, and authoritative feedback.

These are direction tests, not locked palette values, physical specifications,
or a replacement for concept approval. Resolve the world foundation's open
decisions—especially habitat and gravity model, playable era, faction identity,
and violence constraints—before treating a visual choice as canon.

## Asset taxonomy

Classify each deliverable by type, content domain, and intended use. Keep the
taxonomy independent of any unapproved setting details.

| Family | Typical contents | Production notes |
|---|---|---|
| Environment | Raid spaces, habitat/worksite modules, structural pieces, traversal landmarks | Separate reusable kit parts from map-specific composition. Coordinate dimensions, traversal, and sightlines with Level Design. |
| Character | Player/NPC bodies, clothing, equipment, portraits | Identify rig, body/gear variants, animation needs, and customization constraints at handoff. No faction-wide visual lock without approval. |
| Weapon and equipment | Weapon bodies, attachments, armor, carried tools | Keep visual variants distinct from gameplay item identity and tuning. Confirm first-person/third-person presentation needs. |
| Props and interactables | Containers, cargo, doors, terminals, repair objects, set dressing | Distinguish gameplay-critical reads from decorative props; gameplay defines interaction and state. |
| Vehicle and transport | Vehicles, carts, docking/transfer equipment | Produce only after vehicle role, scale, access, and gameplay ownership are specified. |
| Materials and textures | Shared surfaces, trims, decals, labels, wear masks | Reuse approved material families; localize text and symbols through the content/UI process. |
| Effects | Dust, sparks, impact, atmosphere, damage presentation | Must support readability and performance; gameplay defines event/state triggers. |
| UI imagery | Icons, portraits, maps, overlays, menu art | Bind presentation to approved UI flows, localization, and accessibility requirements. |
| Animation support | Rigs, sockets, animation-ready meshes, presentation poses | Rig and socket contracts are shared with Character/Animation and gameplay owners. |

Asset families and individual assets are proposals only. No specific map,
character, weapon, faction emblem, vehicle, or prop is asserted to exist.

## Naming, source organization, and metadata

Adopt this **proposed** Unreal-friendly convention, subject to project and
engine-owner approval:

`<Type>_<Domain>_<Subject>[_<Variant>][_<Purpose>]_v<NN>`

Examples of type prefixes: `SM` static mesh, `SK` skeletal mesh, `T` texture,
`M` material, `MI` material instance, `A` animation, and `FX` effect. Use
consistent PascalCase tokens, stable descriptive subjects, two-digit revision
numbers, and no spaces, ambiguous abbreviations, personal names, or
environment-specific assumptions in a shared asset's identity. Examples here
illustrate naming only; they do not request or imply asset creation.

Organize by content family and ownership domain, then by asset family (for
example, environment kit, characters, weapons/equipment, props, materials,
effects, and UI). Keep source files and approved exports traceable to their
engine asset; use the eventual project folder convention rather than inventing
a competing layout here.

Each submitted asset should carry a lightweight manifest or equivalent review
metadata: stable asset ID, asset type, owner, source/revision, intended use,
dependencies, target platform/view, scale or rig reference where applicable,
LOD/collision expectations where applicable, localization needs, and approval
state. Mark assumptions and dependencies explicitly. Do not encode item stats,
damage, loot value, interaction rules, or faction reputation in art names or
visual-only metadata.

## Validation and QC pipeline

Validation is a proposed acceptance process, not a claim that tooling or
automation exists. Build the project-owned validator only after the content
schema, engine/import conventions, and ownership boundaries are agreed.

1. **Request and brief:** confirm owner, purpose, gameplay criticality, target
   views/platforms, reference approval, dependencies, and acceptance criteria.
   Return incomplete briefs rather than silently inventing canon or behavior.
2. **Naming and metadata check:** verify naming grammar, uniqueness, required
   metadata, revision, ownership, and dependency references.
3. **Source review:** check dimensions, formats, color-space intent, scale,
   pivots/orientation, rig/socket compatibility, material assignment, and
   source-to-export traceability as relevant to the asset family.
4. **Engine import review:** in the eventual project pipeline, check import
   settings, references, collision/LODs where required, material and texture
   budgets, and warnings. No validator, script, or engine asset is created by
   this document.
5. **Visual and gameplay-context review:** inspect intended distances, camera
   views, lighting conditions, interaction/readability, color accessibility,
   and neighboring assets in the representative raid slice.
6. **Performance and integration review:** measure against budgets set by
   Performance/Build owners; check load behavior, memory, draw cost, and
   network-relevant presentation constraints as applicable. Numeric budgets
   remain unapproved and must be specified before production acceptance.
7. **Disposition:** record pass, revise, or reject with evidence and owner.
   Only approved, versioned assets enter a production content build; revalidate
   after material changes or dependency updates.

**Minimum QC gates:** clear silhouette and intended-use readability; consistent
scale/orientation; clean topology and UVs appropriate to use; no unintended
holes, overlaps, shading artifacts, broken references, or unsupported
materials; correct collision and LOD behavior when required; acceptable
performance on the agreed target; no unapproved logos, text, symbols, or
setting claims; and successful integration with the owning gameplay contract.
Family-specific thresholds must be documented once targets and pipeline are
approved. A visual pass does not imply gameplay, accessibility, performance, or
release acceptance.

## First raid-slice production priorities

The first slice is a planning target, not a defined map or approved feature
scope. A plausible test context is a **contested logistics/worksite raid** with
a recoverable cargo objective and an extraction route; these setting and
gameplay assumptions are **unapproved** and must be checked against the world
foundation and raid/level design before concept production.

1. **Lock the slice brief and constraints.** Confirm map footprint, traversal,
   player scale, camera distances, gameplay-critical routes, interactable
   types, target hardware, and the approved fiction. Use graybox and gameplay
   contracts as inputs; do not make detailed assets to solve unknown layout.
2. **Prove visual readability.** Establish representative values, material
   families, scale references, wayfinding grammar, and one environment
   composition study. Review visibility of players, cover, routes, and
   interactables at expected gameplay distances.
3. **Support the playable loop.** Prioritize only the art needed to identify
   the raid space, objective/cargo, access points, extraction/readout cues, and
   major traversal landmarks. These are categories to scope, not a committed
   asset list.
4. **Build reusable kit coverage.** Favor a small, coherent set of modular
   structural pieces and shared surfaces that can represent the approved
   space. Validate scale, assembly, collision ownership, and reuse before
   expanding variants.
5. **Add character and equipment recognition.** Define the minimum player/NPC
   and weapon/equipment presentation necessary for combat readability and
   camera needs, after character, weapon, animation, and gameplay owners agree
   on contracts.
6. **Defer high-cost breadth.** Hold optional faction sets, extensive cosmetic
   variants, bespoke vehicles, large prop libraries, narrative collectibles,
   and final polish until the slice runs and its readability, performance, and
   production assumptions are validated.

At each step, use placeholders or graybox only as clearly identified
development aids owned by the relevant implementation team—not as accepted
production art. No asset counts, budgets, or completion claims are established
here.

## Art-to-gameplay handoff boundaries

Art owns visual design, asset construction standards, visual variants,
presentation quality, source traceability, and asset-level QC evidence.
Gameplay, level, character/animation, UI, and performance owners retain their
authoritative systems and must provide the contracts that make art shippable.

| Handoff | Art provides | Receiving owner defines/approves |
|---|---|---|
| Environment and props | Scale/orientation, visual landmarks, assembly guidance, intended-use and collision recommendations | Traversal, authoritative collision, cover rules, interaction volumes/states, navigation, map layout |
| Weapons, gear, and loot presentation | Meshes/materials, attachment/rig compatibility notes, visual differentiation | Stable item IDs, firing/damage behavior, stats, inventory, loot value, ownership and persistence |
| Characters and animation support | Mesh/rig/socket deliverables, visual variants, animation constraints | Character state, movement/combat animation contract, replication, hitboxes, customization rules |
| Interactables and objective cues | Readable visual states and cue proposals | Interaction eligibility, authoritative state transitions, objective rules, extraction conditions |
| UI and effects | Visual hierarchy, iconography, animation/effect assets, accessibility evidence | State semantics, input, event triggers, localization keys, network authority, UX acceptance |
| Runtime quality | Asset-side profiling evidence and suggested LOD/material setup | Platform budgets, packaging/build gates, runtime fallback and final performance acceptance |

Before handoff, agree on stable IDs, scale and orientation, intended camera
views, dependencies, collision/rig/socket expectations, permitted visual
states, import ownership, and acceptance evidence. Art may recommend collision,
LODs, or cues but does not silently define gameplay behavior. Gameplay owners
must not repurpose art variants as authoritative state or balance data without
the owning content/system contract. Changes that cross ownership boundaries
require an interface proposal and integration review, consistent with the
repository baseline.

## Canonical Art Sheets & Visual Style Guides

The following 5 authoritative *Helios Arc* visual reference sheets live in
`docs/art/` and serve as the canonical source of truth for UI layout, operator
equipment, faction NPCs, lootable containers, and lootable items:

| Sheet | Scope | Primary Downstream Outputs |
|---|---|---|
| [`helios_arc_raid_selection_ui_guide.png`](./helios_arc_raid_selection_ui_guide.png) | Raid Selection Map & Operations Hub UI Style Guide | HUD/menu palette, sector map iconography, raid selection & hub widgets |
| [`helios_arc_player_equipment_asset_sheet.png`](./helios_arc_player_equipment_asset_sheet.png) | Player Model, 9 Weapons, 9 Attachments, 8 Magazines, 7 Calibers, 3 Armor Rigs, 3 Helmets, 4 Hearing Protection | `content/game/ui/equipment/` (47 sprites), `content/ship-art/weapons/` (9 weapon OBJs), `/Game/UI/Equipment/`, `/Game/ShipArt/Weapons/` |
| [`helios_arc_npc_asset_sheet.png`](./helios_arc_npc_asset_sheet.png) | 6 Factions / 32 Archetypes: Security, Civilians, Scavengers, Rebels, Quadruped Drones, Elite Units | `content/game/npc-archetypes.json`, `content/game/ui/npcs/`, `/Game/UI/NPCs/`, quadruped drone & faction character assets |
| [`containers.png`](./containers.png) | 23 Lootable Container Types — Closed & Open States | `content/game/loot-containers.json`, `content/game/ui/containers/` (23 icons), `content/ship-art/containers/` (8 hard-sci-fi 3D container OBJs), `/Game/UI/Containers/`, `/Game/ShipArt/Containers/` |
| [`lootables.png`](./lootables.png) | 82 Lootable Items across Generic, Food & Drink, Quest, Spendables, Valuables, and Equipment | `content/game/ui/lootables/` (82 icons), `content/game/database/items.json` (`helios.loot.*`), `/Game/UI/Lootables/` |

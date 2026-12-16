# First-playable shipboard catalog

`shipboard-catalog.json` is the canonical, server-consumable source for the
first authored shipboard item definitions, starter issue, map loot, guard
loadout profiles, NPC mission provider, extraction tuning, and quest-backed
mission views. Its content schema is `1`; its immutable content revision is
`1.0.0`. Increment `catalog_version` when authored content changes; do not
reuse definition, slot, encounter, loot, provider, or mission identifiers.

Validate the file with:

```powershell
node tools\content-validator\bin\validate-shipboard-catalog.js content\game\shipboard-catalog.json
```

Each item definition is a stable string identifier. Runtime item-instance IDs,
raid-instance IDs, NPC entity IDs, weapon IDs, and NPC equipment instance IDs remain
server-issued GUIDs. `npc_entity_seed` is a stable spawn-point key, not an
instance identity. A server must create distinct IDs and `NpcEquipment`
provenance for each encounter instance. Item categories are restricted to
those understood by the local service, and a weapon-category item must have
a weapon definition. This validation does not enable weapon custody.

The validator also checks that each ship layout pins this exact catalog
revision and its exact native allowlisted ship map package, every guard and
loot marker has exactly one canonical binding, and
provider anchor/tag/waypoints match the layout's ordered civilian route. Each
extraction marker must have a unique name and one catalog endpoint; orphan
endpoint bindings are rejected.

The local service derives raid admission-provider bindings from these
versioned missions; `Config/local-raids.json` mirrors the map IDs and packages
but does not carry a catalog version. UI selection currently uses the native
map catalog, not an authenticated player-service projection. Matching source
identities do not establish loaded maps, cross-map travel, or mission
availability.

`security-probation-policy.json` is a separately versioned, catalog-bound
authored description of the local development rule: a committed
player-attributed civilian death suspends mission acceptance; the most recent
death determines recovery, a successful extraction from a distinct raid
admitted not before that death. Raid admission and extraction remain allowed.
The local player store loads and validates the exact supported policy before
opening its database, including the configured catalog identity. Its
transactional rules implement those fixed semantics; this is not a general
policy interpreter. Restart the service after policy changes. This does not
establish production enforcement, an atomic external-service gate, or
end-to-end gameplay validation.

`player-health-policy.json` is a separately versioned, catalog-bound policy
for local development. A genuinely new raid participant starts with 100 of
100 health and accepts individual damage transactions up to 100; larger
transactions are rejected, not clamped. These values are provisional. Health
is raid-memory only, not durable profile state. A resumed or replayed admission
must not initialize again: without verified recovery it remains fail-closed.
Raid source loads and validates the policy with the runtime catalog, then uses
it in fresh-participant composition; that path has not been runtime-verified.
Both policy revisions are pinned to catalog `proxima.shipboard.first_playable`
`1.0.0`; rebinding requires a revised policy and coordinated consumer update.

The starter issue contains the selected `weapon_primary` weapon, reserve
ammunition, utility lamp, and two seal patches. The 18-round reserve is a
persisted inventory stack, and the weapon's configured six-round initial
magazine is tracked durably in `local_weapon_magazines` on starter grant and
raid admission (kept separate from the reserve stack). Firing, reloading from
reserve, extraction, and re-admission preserve the durable magazine and reserve
state in SQLite, while unknown/unrecognized categories or weapons lacking
verified magazine custody remain fail-closed. The seal patch is described as
material for repairing a suit or glove seal; neither suit repair nor healing is
implemented for it. The `medical` category and slot grant no effect or use
action. There is no durable consumable debit or health-effect recovery path,
and the UI does not offer patch use. Starter content alone does not establish
survivability or a playable raid.

Mission goals advance only from the existing,
server-authored successful extraction event for that mission's area. The
optional parcel contents are real authored loot but are not falsely represented
as mission prerequisites.

The local service creates a generic `shipboard.raid.extracted` outbox event
after a committed extraction and maps its admitted map to that map's mission
event type. This first-playable catalog specifies one extraction per goal and
one mission per map:

| Admitted map | Goal evidence event |
| --- | --- |
| `ship_maintenance_bay` | `shipboard.extraction.maintenance_bay` |
| `ship_transit_concourse` | `shipboard.extraction.transit_concourse` |
| `ship_reclamation_plant` | `shipboard.extraction.reclamation_plant` |

`UProximaExtractionComponent::AdvanceOnServer` invokes
`AProximaGameMode::RecordExtractionOutcome` after an eligible hold. The game
API sends `POST /v1/raids/{raidId}/extractions` with
`{schema_version:1,result,snapshot}`; only a committed local settlement
creates the generic outbox event. The mission provider maps the admitted map
and uses the settlement, admission, raid-instance and participant identifiers
as evidence. A failed or replayed request must not create another progress
credit. No mission currently requires the parcel's record or loot pickup.
The inventory/weapon authority gate currently blocks native extraction.
The actual starter weapon loadout also fails local admission until durable
magazine authority exists. An available extraction zone additionally requires
an active, healthy participant, server-checked overlap, range and line of sight,
and an injected policy; source markers alone do not prove these conditions.

When accepted, one committed matching extraction is intended to complete a
goal automatically. These missions have no authored reward or entitlement
and no claim action; completion is not a claimed reward. A separate
authoritative claim and reward contract would be needed before promising one.

Source marker bindings and validation are not runtime availability. The
local service now validates the marker-keyed endpoints but deliberately
returns `RUNTIME_AUTHORITY_UNAVAILABLE`. Its local provider records event-time
eligibility with settlement while extraction, acceptance and evidence drain
share the player database write lock. Eligible events retain their exact
acceptance and goal version for retry; ineligible events do not grant credit.
Legacy or provider-absent `UNKNOWN` events remain quarantined, do not block
new acceptance, and require explicit adjudication for any credit. This depends
on all local progression writers honoring the lock and does not establish
atomicity for dedicated servers or external providers. Do not enable the
mission without authoritative runtime readiness.
Raid admission, extraction, NPC provider interaction and end-to-end
progression are not yet verified.

NPC `presentation.mesh_relative_transform` arrays are ordered as translation
`[x_cm, y_cm, z_cm]`, Unreal `FRotator` `[pitch_deg, yaw_deg, roll_deg]`, then
one uniform scale. Identity is `[0, 0, 0, 0, 0, 0, 1]`.

Guard encounters and the civilian mission-provider actor (`Iven Daro`) are
`spawn_enabled: true` using the mounted `CharactersHigh` mannequin assets
(`/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple.SKM_Manny_Simple`,
`/Game/Characters/Mannequins/Meshes/SKM_Quinn_Simple.SKM_Quinn_Simple`, and
`/Game/Characters/Mannequins/Anims/Unarmed/ABP_Unarmed.ABP_Unarmed_C`) with
`mesh_relative_transform` `[0, 0, -50, 0, -90, 0, 1]` matching the 50 cm
`nav_surface_offset_cm` root height and UE5 mannequin forward axis. The
validator rejects enabled NPCs without valid source asset references and
existing `.uasset` files. This catalog validation does not establish
navigation, map-editor binding, server composition, runtime playability, or
beta readiness.

This is a bounded first-playable slice, not the full content scope or beta.
Eleven catalog item icon sources and their proposed, non-runtime metadata are
tracked under `content/game/icons/`; see that directory's README for import
status and the authenticated text-fallback contract.

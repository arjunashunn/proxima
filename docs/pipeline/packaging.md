# Windows packaged game

The project has a native game target (`Source/proxima.Target.cs`). Package a
Windows standalone game from the repository root with:

```powershell
.\tools\package-game.ps1 -Configuration Shipping -ArchiveDirectory 'dist\windows'
```

Set `PROXIMA_UE_ROOT` when the configured Unreal Engine 5.8 source build is not
in the repository's `UnrealEngine` directory. The script checks the explicit
game and server startup maps, all three cooked raid maps, and the actual
`.umap` files before invoking Unreal Automation Tool. It fails instead of
packaging engine fallback maps or substituting generated geometry.
`Config/DefaultEngine.ini` also selects `RecastNavMesh` `RuntimeGeneration=Dynamic`;
the packaging preflight rejects a missing or changed setting. This enables
runtime navmesh updates for moving door modifiers but is not runtime proof that
door-state replication, path invalidation, and AI path recomputation work.
It also requires each authored layout's `runtime_contracts` to contain approved
door, loot-target, and extraction endpoint/tuning values; `null` contracts are
not accepted as playable content. It also checks guard/startup contracts,
approved loot and corpse custody configuration, and dynamic navigation.
Contracts explicitly marked `status: blocked` also fail preflight; populated
draft objects do not establish readiness.

After UAT succeeds, packaging bundles the local game API source, allowlist, and
the Node.js 26 runtime and its accompanying distribution license beside the cooked game.
The Node executable selected on PATH must have its `LICENSE` file beside it.
It preserves repository-relative
imports for settlement, progression, matchmaking, and quest-progression modules,
and includes approved layout contracts, the canonical
`content/game/shipboard-catalog.json`, and its zero-dependency validator/schema.
Native code reads the same catalog from staged NonUFS `Content/game`; packaging
and the launcher check that native/service copies have the same SHA-256 digest.
They also require and hash-check the separately versioned player-health policy.
This is distribution consistency checking, not a signature or multiplayer trust
boundary. Launch a packaged build through
`run-local-game.cmd` (or `run-local-game.ps1`), not `proxima.exe` directly, to
start the loopback-only service and game as one managed session. The launcher
uses the recorded executable and project-content paths; archive discovery rejects
missing or ambiguous packaged layouts. Filesystem-only checks can be run with
`.\tools\test-packaged-layout.ps1` without invoking UAT.
The launcher
creates separate high-entropy player/server tokens at runtime, keeps them only
in the launcher and child process environments and validates the service
readiness response and listener process ownership. It takes an exclusive
state-directory lock and starts each child suspended in a named Windows job
configured to terminate its process tree when the launcher exits. An existing
job prevents another launch until its processes have terminated. Failure to
create or assign the job blocks startup; there is no silent takeover.
Under that lock the launcher invokes the local database lease issuer with a
fresh server credential, then starts the companion with its issued epoch.
On normal shutdown it terminates and verifies both child process trees before
requesting revocation. Failed cleanup is reported rather than silently treated
as revocation.
No production credentials are bundled. Local profile/database and client
idempotency state persist under `%LOCALAPPDATA%\Proxima`; the service is
single-player local mode, not a multiplayer trust boundary. This assumes
trusted same-user processes and ordinary Windows `CreateProcess` descendants;
WMI-created processes can escape job inheritance. The job and lock are not
an independently authenticated production lease issuer, or durable
weapon authority. Their crash behavior and the packaged launcher have not
been runtime-tested.
Non-extracted `Killed`, `Abandoned`, and `Disconnected` results use an atomic
service loss transaction. Native requests are journaled before HTTP dispatch
under `raid-loss-outbox`, retried with their original result/key after restart,
and are not shown as finalized until a matching committed receipt is received.
Corrupt or conflicting journal records are preserved and fail closed.
`Aborted`/`ServerStopped` settlement policies remain unsupported; they are not
silently treated as abandonment or extraction.

NPC death submission journals the exact actor-independent event before dispatch.
Core can enumerate an admitted raid's local death records, replay their original
requests, and read a matching persisted receipt; malformed or conflicting
records fail closed. The receipt is historical, not a current corpse inventory:
source exposure must separately read current service custody. The outbox flushes
the staged file before renaming, but power-loss durability, directory flushes,
process fencing and Unreal execution have not been verified. Incomplete staged
writes are retained and block discovery rather than inventing a new event.
No automatic NPC reconstruction or raid-wide service death discovery exists;
resumed enabled encounters remain blocked.

## Local startup and claim recovery

On explicit local raid travel, destination GameMode waits for a possessed local
character and calls the catalog-driven admission/composition path. It first
queries the service's active map admission, resuming its original binding after
restart; only `404 ADMISSION_NOT_FOUND` permits creating a new admission. A
different active map, catalog mismatch, missing primary equipment slot, missing
marker, or invalid authoritative receipt fails closed.

The selected weapon instance comes from the persisted catalog-selected slot,
not a client-selected identity or a newly invented replacement. Native startup
configures its catalog weapon/hitscan rules, validates marker-bound extraction
endpoints, invokes the AI catalog adapter, and opens authored world-loot custody
through the authenticated service. World loot is separate from NPC deaths.
Raid activation waits for composition, including authoritative loot snapshots;
missing/disabled NPC presentation is not replaced with invisible actors.

Every native durable loot claim is saved under `raid-claim-outbox` **before**
HTTP submission, including the original operation ID, exact payload, source
route, and authenticated admission binding. Credentials are never journaled.
The server registers the exact operation with the participant-scoped service
outbox before submitting a claim. Restart recovery discovers that outbox and
queries the same operation; `Unknown` or registered `LOOT_OPERATION_PENDING`
permits registering and replaying its unchanged request in the same admission. A validated
committed receipt is persisted separately from the local reconciliation marker.
Authenticated payload/revision conflicts are retained as `NeedsReview` with the
same operation/payload; they do not prove the original operation was rejected
and never create an item grant. Such records produce a nonterminal owner-scoped
conflict notice while the current inventory snapshot can still be restored.

Inventory reconstruction uses only the service's **current carried-inventory
snapshot**, preserving original provenance and transfer history. Historical
receipts never grant an item again: gear already absent from current custody is
not resurrected. Reconciled operations regenerate owner-scoped notifications
after restart; notifications wait for an active current possession session.
Repeated per-session delivery is idempotent, and persistent refusal is logged
and retained rather than retried forever or treated as a successful grant.
Live source-loss recovery also retries the original operation, then applies
only the matching current snapshot through the Inventory-owned revision guard;
an applied callback queues the service reconciliation acknowledgment. Divergent
or already-consumed items fail closed. These integrations are source-only and
have not been compiled or run. Journal corruption prevents replacement operation IDs. These file writes use
same-directory staging/rename; power-loss/fsync durability has not been certified.

If local startup fails before activation, returning to the frontend preserves
the service admission/custody for a same-map retry rather than inventing an
extraction or silently losing the admitted loadout. Production dedicated
allocation/reconnection is not implemented: its issuer must supply a trusted
binding and invoke equivalent recovery before bootstrap. Automatic recovery
currently enters through the local standalone/listen startup path.

The approved map IDs and packages are:

| Stable ID | Unreal package |
| --- | --- |
| `ship_maintenance_bay` | `/Game/ShipLayouts/Maps/L_MaintenanceBayRaid` |
| `ship_transit_concourse` | `/Game/ShipLayouts/Maps/L_TransitConcourseRaid` |
| `ship_reclamation_plant` | `/Game/ShipLayouts/Maps/L_ReclamationPlantRaid` |

`-ProximaLocalRaid` is an explicit local listen/standalone map-travel opt-in.
It is not online authentication, dedicated-server admission, or a multiplayer
security boundary. Production dedicated servers must be launched by the
authenticated allocation/service path and do not accept player-directed map
travel.

## Current packaging blockers

The repository currently has no tracked Unreal `.umap` or `.uasset` files.
An original versioned gameplay catalog, native weapon/extraction policies,
admission caller, and durable custody/recovery source paths now exist, but
they have not been compiled or run in Unreal. Guards and the mission-provider
NPC are explicitly spawn-disabled while their presentation assets are absent;
enabled provider composition exists in source but remains uncompiled and
runtime-unvalidated. Civilian/player overlap can also cause trusted-clearance
denials; a validated authoritative collision policy is still required, not a
clearance bypass. Map runtime/art contracts
and native source/session-loss reconciliation still require validation.
Resumed or replayed admissions reject enabled encounters for the selected map
until persistent NPC/entity/equipment identity reconstruction exists; generating
new encounter GUIDs on restart would break death and custody idempotency.
Local raid composition also fails closed because no authenticated durable
weapon-magazine snapshot, shot/reload transaction, or settlement representation
exists. Existing or looted weapon ammunition must not be inferred from catalog
defaults; admitted custody remains reserved for recovery.
Extraction now gathers all registered carried containers and refuses unresolved
loot operations, but does not yet have a comprehensive asynchronous inventory
mutation fence. Direct server-side container mutation can bypass participant
eligibility while settlement is pending. Do not remove the extraction gate until
that fence and uncertain-settlement recovery are implemented and validated.
Direct claim callbacks also apply a committed receipt without a freshly fenced
current snapshot. A multi-process authority must prevent stale receipt grants
with an admission epoch/fence or current-state reconciliation before enabling
that path; local single-session assumptions are not production proof.
NPC death recovery can query a server-authenticated, event-bound current
custody projection after persisting the historical receipt. This is a snapshot,
not an atomic installation or proof of stable corpse placement. Partial and
empty snapshots cannot safely restore actor inventory with the current loot
layer; NPC resume remains blocked.
The explicit local player-health policy initializes 100/100 health with a
100-damage cap only for a newly admitted participant. Health is raid-memory
only; resumed or replayed admissions remain blocked until a verified health
recovery mechanism exists. This does not add healing or profile health.
The Loot-owned `FProximaWorldLootCustodySnapshot` and borrowed-reservation
initializer now match the Raid world-loot collaborator. Composition reserves
all remaining source item IDs together, stages all actors, and commits once;
failure destroys staged actors and rolls back the batch. This source integration
has not been compiled or run. World loot does not fabricate NPC death events.
Loot/Inventory now exposes source-independent snapshot reconciliation and a
post-apply signal; Raid wires these into claim recovery and acknowledgment.
Compilation and full recovery behavior remain unverified. Changed destination
identity, session loss, or unrelated inventory divergence can block live recovery.
The game mode keeps invalid composition pending/rejected and does not claim
playable raids until all required inputs exist. The packaging preflight intentionally
stops before UAT until real maps and approved runtime contracts are created,
reviewed, and cooked. Direct engine fallback behavior has not been runtime
tested; explicit defaults point at the Maintenance Bay package and packaging
fails closed when its real asset is absent.

Dedicated mode is separate: the Core bridge accepts only HTTPS and an
externally injected `PROXIMA_DEDICATED_SERVER_TOKEN`; it does not mint or
bundle that credential. Production identity, mission, admission, attestation,
death-authority, and atomic extraction settlement providers remain required.
No build, editor, or packaging command was run while implementing this entry
point.

# Interaction

## Authoritative interaction flow

`AProximaCharacter` owns a `UProximaInteractionComponent`. The camera trace is
only a local suggestion; `RequestInteraction()` sends the target through the
owning connection's reliable server RPC. The server requires the current
possession session and active raid participant, then rechecks target validity,
server-observed range, visibility line of sight, `IProximaInteractable`
availability, and availability again before invoking `Interact`.
For native doors, range and line of sight use the nearest point on the
authoritative leaf collision rather than the floor-level hinge origin; a missing
or non-queryable leaf fails closed. Other targets retain actor-origin range
checks. Player line of sight starts at the same stance-derived, clearance-checked
origin as player shots; resolution failure rejects the interaction.
Door motion also fails closed when the world has no collision scene.
`ECC_Visibility` is the current suggestion and line-of-sight channel. Any
interactable mesh or target primitive must block it. A client-selected actor,
prompt, or hit assertion never changes server state by itself.
Local UI can capture `GetLocalInteractionSessionId()` when opening and close
when it becomes invalid or changes. It is an owner-gated epoch, not an
authorization credential; clients observe rotation only after replication.

Loot sources are a special case and do not implement `IProximaInteractable`.
The trace resolver maps a hit on an attached target primitive to its
`AProximaLootSource` parent. `RequestLootSearch()` and
`RequestLootTake(ItemId, OperationId)` retain the existing server session,
range/line-of-sight, active-participant, browse-snapshot, item-allowlist, and
inventory transfer checks. Source setup and access policy belong to trusted
raid composition (`ConfigureLootSourceOnServer` and
`SetLootAccessValidator`); a trace collider is not authorization. A source
uses a native query sphere; configured target primitives must block
`ECC_Visibility`. Other trace-channel choices require matching collision
configuration.

Corpse custody and approved inventory content are owned by the loot and raid
services, not by Interaction. Durable takes report `DurableCommitPending`
through `OnLootTakeProgress`, not as a successful or failed take. A verified
committed transfer or terminal rejection completes the original operation once
through `OnLootTakeResult`. Retryable progress retains that operation: search
the same source again, then request the same item and operation ID with the
fresh snapshot. Retries recheck the session, participant, rate, source, range
and line of sight; a stale snapshot cannot authorize a retry. Ownership loss
drops old-session feedback rather than delivering it to a new owner. A lost
source reports nonterminal `SourceUnavailable`; it does not establish whether
the service committed. Trusted raid reconciliation can call
`QueueLootRecoveryUpdateOnServer` on the game thread for the currently active,
authenticated participant; it must verify the service outcome and inventory
reconciliation before reporting `Committed`. Interaction neither queries the
service nor applies inventory. Its session-gated `OnLootRecoveryUpdate` reports
`Pending`, `Committed`, `Rejected`, or nonterminal `Conflict` by operation and
item ID. Bind the delegate before reading `GetCurrentLootRecoveryUpdates` for
late HUD binding. Failed queue calls must not be discarded by the raid
reconciler. Delivery waits until the current owner confirms its replicated
session; session replacement clears the local cache, so the trusted reconciler
must reissue updates to the newly authenticated owner. Service availability,
durable replay/reconciliation, reconnect recovery and end-to-end behavior
still require integration and runtime validation.

## Native doors

`AProximaDoor` (`/Script/proxima.ProximaDoor`) implements
`IProximaInteractable` and replicates `bIsOpen` and `bLocked`. The player's
existing interaction path performs the participant/range/line-of-sight checks;
`CanInteract` and `Interact` also require authority. Server-owned callers may
use `SetDoorOpenOnServer(APawn*, bool)` and `SetDoorLockedOnServer(bool)`.

Before a state change, the server checks the entire leaf swing, including both
end poses, against query-enabled static geometry, props, and actors. It ignores
the door's own components, but not the interacting pawn; it blocks only when
both the leaf and the other component configure `Block` for the other's object
channel. A blocked swing leaves state and hinge unchanged and returns
`EProximaInteractionResult::Obstructed` through the existing validated response.
Inflated midpoint boxes conservatively enclose the continuous arc, so nearby
geometry (including touching surfaces) can deny movement without actual
intersection. `MaxClearanceStepDegrees` defaults to 0.5° and must remain in
0.25–2°; smaller steps reduce over-conservatism at increased query cost.
At the default dimensions, upright unit scale, and 0.5° steps, independent
wall collision should end at local Y ≤ -7 cm on the hinge side and begin at
Y ≥ 300 cm on the far side. The own frame is ignored. The default leaf
bottom and floor top both lie at Z=0; although axial sweep inflation is zero,
Chaos may report contact as overlap, so a clear floor collision gap may be
needed. These source-derived margins require actual map/physics validation.

Physics-only bodies are absent from Unreal scene queries. The server scans
their physics bounds, filters them to the swing, and conservatively tests
those bounds against each inflated slice; distant bodies do not block a door.
Bounds rather than exact physics shapes can produce false positives. Skeletal
and instanced static meshes are checked per body; unknown multi-body primitive
types also use their component bounds and must report conservative bounds.
`MaxClearanceInspectionCount` bounds the world-wide actor/component/body scan
and slice checks (default 50000, valid 1–1000000); exhaustion, invalid
bounds, missing leaf query collision, invalid geometry/configuration, and
nonuniform or mirrored scales fail closed as `Unavailable`. Runtime performance
and actual collision shapes require in-engine validation.

Interaction outcomes are tracked per request and can arrive after the player
looks away or opens a menu. They are dropped on possession/session loss and
cannot be delivered to a different local controller.

`DoorFrameMesh` is a static frame component attached to `DoorRoot`;
`DoorMesh` is the movable leaf attached to `Hinge`. Both are intentionally
unassigned by native code. The current layout contract is a 300 × 400 cm clear
opening and a 296 × 8 × 396 cm leaf. The actor origin and hinge are at the
opening's left edge and floor; the frame shares that pivot, with its aperture
at local Y=0..300 and Z=0..400. Lay out an X-axis opening at
`(centerX, centerY - 150, 0)` with yaw 0, or a Y-axis opening at
`(centerX + 150, centerY, 0)` with yaw 90. `ClosedRelativeRotation` defaults
to zero and `OpenYawDegrees` to +90; the leaf mesh has its hinge at local
origin and extends +Y/+Z. The planned assets are
`/Game/ShipArt/Doors/SM_ShipDoor_Leaf.SM_ShipDoor_Leaf` and
`/Game/ShipArt/Doors/SM_ShipDoor_Frame.SM_ShipDoor_Frame`; they are not yet
imported or visually validated. Original OBJ sources are now available under
`content/ship-art/doors/` with a draft material. The art specialist reports
that offline validation passes dimensions, winding, UVs, and geometric open
position; import axis/scale/pivot still require Unreal verification. The frame
uses three native jamb/header collision boxes, not one bounding box, and the
leaf uses its native box component. These are draft sources, not approved
production art, so the class does not substitute an engine primitive or
fabricated art.

The leaf mesh has collision disabled. A dedicated `LeafCollision` box attached
to the hinge uses simple query geometry, blocks all channels by default, and
follows the replicated hinge rotation. Its default center is
`(0, 148, 198)` with half-extents `(4, 148, 198)`. The frame mesh also has
collision disabled. Root-attached `FrameLeftCollision`, `FrameRightCollision`
and `FrameHeaderCollision` provide QueryAndPhysics collision on gameplay
channels without spanning the aperture; their respective local centers are
`(0,-8,200)`, `(0,308,200)`, `(0,150,408)` and half-extents are
`(12,8,200)`, `(12,8,200)`, `(12,166,8)`. They move with the actor but not
the hinge. All four boxes are navigation-relevant; the replicated open state
rotates the hinge and the closed state restores its authored rotation. A
`UNavModifierComponent` marks the door bounds as
`UNavArea_Null` while closed and restores `UNavArea_Default` while open. Runtime
path updates therefore require a dynamic/rebuilding navmesh on the authoritative
world; a static baked navmesh cannot reflect door state changes. Test the actual
asset pivots, collision, navmesh mode, and doorway clearance in the target
Unreal editor before shipping content.

## Automation coverage

`Proxima.Interaction.Door.ServerAuthorityAndCollision` covers native interface
dispatch, open/close hinge rotation, locked-door rejection, collision box
layout and responses, and an unobstructed open aperture.
`Proxima.Interaction.Door.ObstructionDeniesMotion` covers opening/closing arc
and endpoint pawn obstructions, self-obstruction, unchanged state on denial,
and fail-closed invalid scale. `Proxima.Interaction.Door.WorldAndPhysicsObstructions`
covers static and simulated-prop blockers, both sides' collision responses,
physics-only fail-closed behavior, invalid step and exhausted budget. Loot search/take and
ownership-session, deferred result, retry refusal, recovery notification
conflict and session-isolation
automation remains in `ProximaInteractionAutomationTests.cpp`. Source tests
have not been compiled or run.

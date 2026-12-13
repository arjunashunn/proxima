# First-raid loot browsing and taking

**Status:** Server composition implemented; first-raid content/map integration and validation remain incomplete
**Scope:** Raid-local search snapshot and single-item transfer through the server-owned Inventory transaction

## Authority and state

- The loot source owns its contents, server content revision, and per-participant browse snapshot. Each successful search creates a server-issued opaque snapshot ID containing that participant's session, the current content revision, and the item-instance IDs visible in that snapshot.
- The owning interaction component sends only the view fields needed by the client: item ID, definition ID, and quantity. Provenance, raid IDs, and transfer history stay server-side.
- Taking requires an item in the participant's current server snapshot. The server rechecks the participant's authenticated owning pawn/session, active raid eligibility, access policy, current server-observed range and line of sight, snapshot ID, and item availability.
- The client does not supply a destination. Inventory resolves the participant's server-assigned primary destination and runs its required transfer policy. Source consumption occurs only through the Inventory transaction.
- Content mutation immediately invalidates all browse snapshots for that source; authority/session rotation drops the participant's capabilities immediately. Interaction ticks invalidate snapshots after changes in access, eligibility, range, or line of sight. A rejected take revalidates the browse state. The client clears its cached view on target/session change and on server invalidation.
- The HUD presents only the latest accepted server view. Its keyboard/gamepad
  loot panel selects an item and explicitly requests a take through the
  existing snapshot API; it does not grant, predict, or persist an item. See
  `Source/proxima/UI/README.md` for controls and accessibility limits.

## Server composition

`AProximaGameMode::BootstrapAuthenticatedParticipant` now composes loot policy with the existing authenticated participant bootstrap:

- It configures the character's interaction component with a server-selected 250 cm reach, replicated owner-only for client targeting but independently checked on the server, plus a token bucket with burst 6 and refill 3 requests/second.
- Request validation rechecks the live registered participant and eligibility. Loot access is shared among active participants in the same raid; no personal/party ownership rule is inferred.
- It creates and registers a participant-owned primary inventory destination with 20 item slots (server GameMode configuration allows 1–100), and binds transfer validation to current raid membership, active eligibility, source/destination ownership/access, the canonical item raid ID, a server-approved definition/stack limit, and destination capacity.
- `InitializeLootOnServer` binds the source access validator and rejects items not listed in the GameMode's server-authored `LootItemDefinitions`. Duplicate definition IDs and quantities beyond a definition's `MaxStackQuantity` fail closed. The list is deliberately empty by default.
- Generic Inventory transfers enforce slot capacity independently of the GameMode policy and recheck it after validator callbacks.

The bootstrap still accepts an already-authenticated participant identity and injected admission/weapon/extraction policies; it does not authenticate, derive, or synthesize identity. Missing delegates, invalid eligibility, unknown items, stale snapshots, unassigned destinations, invalid configuration, or failed transfer validation fail closed. No client-supplied identity, range, item quantity, snapshot contents, or destination is trusted.

## Remaining blockers and limits

- The game-mode definition catalog is empty by default. The only repository item definitions are explicitly test-only fixtures, so no production item has been allowlisted; loot placement therefore fails closed until Content Definitions supplies approved entries and their stack limits.
- No `.umap` or Unreal content assets are present in this checkout, and no world loot placement/collision source is authored. The server API can initialize a placed source, but no real first-raid source is provisioned.
- The bootstrap has no production call site in the runtime source tree. It can safely compose inventory, request/access/transfer validators, and participant destination when invoked, but the upstream identity/admission owner must call it with its authenticated identity and existing policies. No identity issuer or safe caller exists in this checkout.
- The numeric choices above are bounded first-playable defaults, not approved balance or canonical Inventory/Content Definitions contracts. They remain server-editable where appropriate.
- Party visibility/sharing, reconnect and crash recovery, durable provenance, settlement, death/loss disposition, and extraction integration remain owned by the Loot, Inventory, Raid, Persistence, and product contracts. This work does not claim to implement them.
- Access and eligibility policies have no change-notification interface. Their revocations are detected on the next server interaction tick and at request/transfer validation. The reliable invalidation message can arrive later than the server-side change; clients must treat content as a last server-confirmed view, never as authorization.
- `prompt_library/008_NET_CODE.md`, `prompt_library/011_FEATURE_PROTOCOLS.md`, and `prompt_library/014_BETA_READY_CRITERIA.md` are absent from this checkout, so their project-specific requirements could not be read. `.github/SWARM_MASTER_PROMPT.md`, `docs/design/LOOT_FOUNDATION.md`, and `docs/design/INTERACTION_FOUNDATION.md` were available.

## Focused automation

`Proxima.Loot.Claim.AuthoritativeSearchAndTake` covers fail-closed policy/range/access, unknown definitions and stack limits, slot-capacity rejection, server-created browse snapshots, item/snapshot tampering, direct inventory bypass, eligibility loss, content mutation invalidation, proximity invalidation, multi-participant snapshot invalidation, contention, and terminal eligibility. `Proxima.Raid.Lifecycle.TrustedParticipantBootstrap` now exercises the composed request/access/transfer validators and participant destination through an actual test loot claim.

`Proxima.Interaction.OwnershipSession` covers snapshot-capability removal on unpossession/session rotation. `Proxima.UI.InteractionBinding` covers refusing to display a search response that is not backed by a current local server snapshot.

No Unreal Engine build, automation run, or multiplayer runtime validation was performed for this change.

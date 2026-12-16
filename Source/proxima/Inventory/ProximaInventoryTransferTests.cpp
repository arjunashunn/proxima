#if WITH_DEV_AUTOMATION_TESTS

#include "Inventory/ProximaInventoryComponent.h"
#include "Weapons/ProximaWeaponAmmoAuthority.h"

#include "Engine/GameInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"

namespace
{
    struct FInventoryTransferTestWorld
    {
        UWorld* World = nullptr;

        bool Initialize(bool bWithRaid = false)
        {
            World = ProximaAutomation::CreateTestWorld(TEXT("ProximaInventoryTransferTestWorld"), UWorld::InitializationValues()
                .AllowAudioPlayback(false)
                .RequiresHitProxies(false)
                .CreatePhysicsScene(false)
                .CreateNavigation(false)
                .CreateAISystem(false)
                .ShouldSimulatePhysics(false)
                .SetTransactional(false));
            if (!World)
            {
                return false;
            }
            if (bWithRaid)
            {
                UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
                if (!GameInstance) return false;
                World->SetGameInstance(GameInstance);
                World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
                if (!World->SetGameMode(FURL())) return false;
            }
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            return true;
        }

        template <typename T>
        T* AddComponent(AActor* Owner)
        {
            T* Component = NewObject<T>(Owner);
            Owner->AddInstanceComponent(Component);
            Component->RegisterComponent();
            return Component;
        }

        ~FInventoryTransferTestWorld()
        {
            if (World)
            {
                World->DestroyWorld(false);
            }
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventorySynchronousTransferTest,
    "Proxima.Inventory.Transfer.SynchronousAuthority",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventorySynchronousTransferTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* OtherParticipant = TestWorld.World->SpawnActor<AActor>();
    AActor* SourceActor = TestWorld.World->SpawnActor<AActor>();
    AActor* DestinationActor = TestWorld.World->SpawnActor<AActor>();
    AActor* RestrictedActor = TestWorld.World->SpawnActor<AActor>();
    AActor* WrongRaidActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !OtherParticipant || !SourceActor || !DestinationActor || !RestrictedActor || !WrongRaidActor)
    {
        AddError(TEXT("Could not spawn inventory test actors."));
        return false;
    }

    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Source = TestWorld.AddComponent<UProximaInventoryContainerComponent>(SourceActor);
    UProximaInventoryContainerComponent* Destination = TestWorld.AddComponent<UProximaInventoryContainerComponent>(DestinationActor);
    UProximaInventoryContainerComponent* Restricted = TestWorld.AddComponent<UProximaInventoryContainerComponent>(RestrictedActor);
    UProximaInventoryContainerComponent* WrongRaid = TestWorld.AddComponent<UProximaInventoryContainerComponent>(WrongRaidActor);

    const FGuid RaidId = FGuid::NewGuid();
    const FGuid SourceId = FGuid::NewGuid();
    const FGuid DestinationId = FGuid::NewGuid();
    const FGuid RestrictedId = FGuid::NewGuid();
    const FGuid WrongRaidId = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Source initializes"), Source->InitializeContainer(SourceId, RaidId, Participant));
    TestTrue(TEXT("Destination capacity configures before initialization"), Destination->SetMaxItemSlotsOnServer(1));
    TestTrue(TEXT("Destination initializes"), Destination->InitializeContainer(DestinationId, RaidId, Participant));
    TestTrue(TEXT("Restricted container initializes"), Restricted->InitializeContainer(RestrictedId, RaidId, OtherParticipant));
    TestTrue(TEXT("Other raid container initializes"), WrongRaid->InitializeContainer(WrongRaidId, FGuid::NewGuid(), Participant));
    TestTrue(TEXT("Source registers"), Inventory->RegisterContainer(Source));
    TestTrue(TEXT("Destination registers"), Inventory->RegisterContainer(Destination));
    TestTrue(TEXT("Restricted container registers"), Inventory->RegisterContainer(Restricted));
    TestFalse(TEXT("Other raid container cannot register"), Inventory->RegisterContainer(WrongRaid));

    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.item");
    Item.Quantity = 1;
    Item.RaidInstanceId = RaidId;
    Item.ProvenanceSource = TEXT("test.source");
    TestTrue(TEXT("Source accepts item"), Source->AddItem(Item));

    FName Reason;
    int64 Version = 0;
    const FGuid MissingPolicyId = FGuid::NewGuid();
    TestFalse(TEXT("Unconfigured policy denies transfer"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, MissingPolicyId, 0, Reason, Version));
    TestEqual(TEXT("Missing policy reason"), Reason, FName(TEXT("PolicyUnavailable")));

    bool bPolicyAllows = false;
    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [&bPolicyAllows](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            return bPolicyAllows;
        }));
    TestFalse(TEXT("Bound policy can deny transfer"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 1, Reason, Version));
    TestEqual(TEXT("Policy rejection reason"), Reason, FName(TEXT("TransferPolicyRejected")));
    bPolicyAllows = true;
    TestFalse(TEXT("Rejected operation retains its original result after policy changes"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, MissingPolicyId, 0, Reason, Version));
    TestEqual(TEXT("Rejected replay reason"), Reason, FName(TEXT("PolicyUnavailable")));
    TestFalse(TEXT("Access check denies a restricted destination"),
        Inventory->TransferItemOnServer(SourceId, RestrictedId, Item.InstanceId, FGuid::NewGuid(), 2, Reason, Version));
    TestEqual(TEXT("Access rejection reason"), Reason, FName(TEXT("Unauthorized")));
    TestFalse(TEXT("Other raid destination remains unavailable"),
        Inventory->TransferItemOnServer(SourceId, WrongRaidId, Item.InstanceId, FGuid::NewGuid(), 3, Reason, Version));
    TestEqual(TEXT("Unregistered destination reason"), Reason, FName(TEXT("ContainerUnavailable")));
    TestEqual(TEXT("Failed transfers preserve source"), Source->GetItems().Num(), 1);
    TestEqual(TEXT("Failed transfers do not populate destination"), Destination->GetItems().Num(), 0);

    const FGuid OperationId = FGuid::NewGuid();
    TestTrue(TEXT("Validated transfer succeeds"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, OperationId, 4, Reason, Version));
    const int64 CommittedVersion = Version;
    TestEqual(TEXT("Source consumed once"), Source->GetItems().Num(), 0);
    TestEqual(TEXT("Destination receives one item"), Destination->GetItems().Num(), 1);
    if (Destination->GetItems().Num() != 1)
    {
        return false;
    }
    TestEqual(TEXT("Provenance is retained"), Destination->GetItems()[0].ProvenanceSource, Item.ProvenanceSource);
    TestEqual(TEXT("Operation is recorded once"), Destination->GetItems()[0].TransferHistory.Num(), 1);

    TestTrue(TEXT("Matching operation replay returns success"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, OperationId, 4, Reason, Version));
    TestEqual(TEXT("Replay returns original version"), Version, CommittedVersion);
    TestEqual(TEXT("Replay does not duplicate the item"), Destination->GetItems().Num(), 1);
    Inventory->ServerTransferItem(SourceId, DestinationId, Item.InstanceId, OperationId, 4);
    TestEqual(TEXT("RPC replay of a synchronous operation does not duplicate"), Destination->GetItems().Num(), 1);
    TestEqual(TEXT("RPC replay does not add another history entry"), Destination->GetItems()[0].TransferHistory.Num(), 1);
    TestFalse(TEXT("Operation ID cannot be reused with a different payload"),
        Inventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId, OperationId, 4, Reason, Version));
    TestEqual(TEXT("Payload mismatch reason"), Reason, FName(TEXT("IdempotencyPayloadMismatch")));
    TestFalse(TEXT("A new operation cannot reuse the sequence"),
        Inventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId, FGuid::NewGuid(), 4, Reason, Version));
    TestEqual(TEXT("Stale sequence reason"), Reason, FName(TEXT("StaleSequence")));

    const FGuid RpcOperationId = FGuid::NewGuid();
    Inventory->ServerTransferItem(DestinationId, SourceId, Item.InstanceId, RpcOperationId, 5);
    TestTrue(TEXT("Synchronous API replays the RPC's shared operation record"),
        Inventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId, RpcOperationId, 5, Reason, Version));
    TestEqual(TEXT("RPC and synchronous replay move one item"), Source->GetItems().Num(), 1);
    TestEqual(TEXT("RPC and synchronous replay leave destination empty"), Destination->GetItems().Num(), 0);

    bool bNestedAccepted = true;
    FName NestedReason;
    int64 NestedVersion = 0;
    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [&](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            bNestedAccepted = Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId,
                FGuid::NewGuid(), 7, NestedReason, NestedVersion);
            return true;
        }));
    TestTrue(TEXT("Outer transfer succeeds despite denied reentrant request"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 6, Reason, Version));
    TestFalse(TEXT("Nested transfer is denied"), bNestedAccepted);
    TestEqual(TEXT("Nested rejection reason"), NestedReason, FName(TEXT("TransferInProgress")));
    TestEqual(TEXT("Reentrant attempt does not duplicate"), Destination->GetItems().Num(), 1);

    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [&](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            FProximaInventoryItem Extra = Item;
            Extra.InstanceId = FGuid::NewGuid();
            Source->AddItem(Extra);
            return true;
        }));
    TestFalse(TEXT("Mutation during policy validation invalidates the transfer"),
        Inventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId, FGuid::NewGuid(), 7, Reason, Version));
    TestEqual(TEXT("Changed-state reason"), Reason, FName(TEXT("TransferStateChanged")));
    TestEqual(TEXT("Original item remains in its source"), Destination->GetItems().Num(), 1);

    UProximaInventoryComponent* OtherInventory = TestWorld.AddComponent<UProximaInventoryComponent>(OtherParticipant);
    Source->bAllowParticipantAccess = true;
    Destination->bAllowParticipantAccess = true;
    TestTrue(TEXT("Second inventory initializes"), OtherInventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Second inventory registers source"), OtherInventory->RegisterContainer(Destination));
    TestTrue(TEXT("Second inventory registers destination"), OtherInventory->RegisterContainer(Source));
    OtherInventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            return true;
        }));
    bool bCompetingAccepted = false;
    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [&](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            FName CompetingReason;
            int64 CompetingVersion = 0;
            bCompetingAccepted = OtherInventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId,
                FGuid::NewGuid(), 0, CompetingReason, CompetingVersion);
            return true;
        }));
    TestFalse(TEXT("Competing transfer invalidates the first request"),
        Inventory->TransferItemOnServer(DestinationId, SourceId, Item.InstanceId, FGuid::NewGuid(), 8, Reason, Version));
    TestTrue(TEXT("Competing inventory transferred the item"), bCompetingAccepted);
    TestEqual(TEXT("Competing transfer is detected"), Reason, FName(TEXT("TransferStateChanged")));
    TestEqual(TEXT("Contested item leaves its original container"), Destination->GetItems().Num(), 0);
    TestEqual(TEXT("Only one contested item reaches the destination"), Source->GetItems().Num(), 2);

    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
        {
            return true;
        }));
    TestTrue(TEXT("Destination accepts one item up to capacity"), Inventory->TransferItemOnServer(
        SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 9, Reason, Version));
    const FGuid OverflowInstanceId = Source->GetItems()[0].InstanceId;
    TestFalse(TEXT("Transfer rejects a full destination"), Inventory->TransferItemOnServer(
        SourceId, DestinationId, OverflowInstanceId, FGuid::NewGuid(), 10, Reason, Version));
    TestEqual(TEXT("Full destination has a stable rejection reason"), Reason, FName(TEXT("DestinationFull")));
    TestEqual(TEXT("Capacity rejection preserves source"), Source->GetItems().Num(), 1);
    TestEqual(TEXT("Capacity rejection leaves destination unchanged"), Destination->GetItems().Num(), 1);

    UProximaInventoryComponent* UnownedInventory = NewObject<UProximaInventoryComponent>();
    TestFalse(TEXT("Unowned component cannot transfer"),
        UnownedInventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 0, Reason, Version));
    TestEqual(TEXT("Authority failure reason"), Reason, FName(TEXT("NotAuthority")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryPrimaryDestinationTest,
    "Proxima.Inventory.Destination.ServerAssigned",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryPrimaryDestinationTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* OtherParticipant = TestWorld.World->SpawnActor<AActor>();
    AActor* FirstActor = TestWorld.World->SpawnActor<AActor>();
    AActor* ForeignActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !OtherParticipant || !FirstActor || !ForeignActor)
    {
        AddError(TEXT("Could not spawn inventory test actors."));
        return false;
    }

    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* First = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Second = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Foreign = TestWorld.AddComponent<UProximaInventoryContainerComponent>(ForeignActor);
    UProximaInventoryContainerComponent* WrongRaid = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    // Logically owned by Participant but attached to another actor, so its replication would follow that actor's connection.
    UProximaInventoryContainerComponent* Detached = TestWorld.AddComponent<UProximaInventoryContainerComponent>(FirstActor);
    UProximaInventoryContainerComponent* Uninitialized = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);

    const FGuid RaidId = FGuid::NewGuid();
    const FGuid FirstId = FGuid::NewGuid();
    const FGuid SecondId = FGuid::NewGuid();
    TestTrue(TEXT("First initializes"), First->InitializeContainer(FirstId, RaidId, Participant));
    TestTrue(TEXT("Second initializes"), Second->InitializeContainer(SecondId, RaidId, Participant));
    TestTrue(TEXT("Foreign initializes"), Foreign->InitializeContainer(FGuid::NewGuid(), RaidId, OtherParticipant));
    TestTrue(TEXT("Wrong-raid container initializes"), WrongRaid->InitializeContainer(FGuid::NewGuid(), FGuid::NewGuid(), Participant));
    const FGuid DetachedId = FGuid::NewGuid();
    TestTrue(TEXT("Detached container initializes"), Detached->InitializeContainer(DetachedId, RaidId, Participant));

    FGuid Resolved;
    TestFalse(TEXT("Uninitialized inventory cannot assign"), Inventory->AssignPrimaryDestination(First));
    TestFalse(TEXT("Unassigned destination does not resolve"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));
    TestFalse(TEXT("Unassigned destination id is invalid"), Inventory->GetPrimaryDestinationId().IsValid());

    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestFalse(TEXT("Null container cannot be assigned"), Inventory->AssignPrimaryDestination(nullptr));
    TestFalse(TEXT("Uninitialized container cannot be assigned"), Inventory->AssignPrimaryDestination(Uninitialized));
    TestFalse(TEXT("Wrong-owner container cannot be assigned"), Inventory->AssignPrimaryDestination(Foreign));
    TestFalse(TEXT("Cross-raid container cannot be assigned"), Inventory->AssignPrimaryDestination(WrongRaid));
    TestFalse(TEXT("Component on another actor cannot be assigned despite logical ownership"), Inventory->AssignPrimaryDestination(Detached));
    TestFalse(TEXT("Failed assignments leave no destination"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));

    TestTrue(TEXT("Owned container is assigned"), Inventory->AssignPrimaryDestination(First));
    TestTrue(TEXT("Assigned destination resolves"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));
    TestEqual(TEXT("Resolved destination is the first container"), Resolved, FirstId);
    TestEqual(TEXT("Destination id is exposed to the owner copy"), Inventory->GetPrimaryDestinationId(), FirstId);

    TestFalse(TEXT("Rejected reassignment is refused"), Inventory->AssignPrimaryDestination(Foreign));
    TestTrue(TEXT("Rejected reassignment keeps the previous destination"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));
    TestEqual(TEXT("Previous destination retained"), Resolved, FirstId);

    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.item");
    Item.Quantity = 1;
    Item.RaidInstanceId = RaidId;
    TestTrue(TEXT("First accepts item"), First->AddItem(Item));
    FName Reason;
    int64 Version = 0;
    TestFalse(TEXT("Rejected wrong-owner candidate was not registered"),
        Inventory->TransferItemOnServer(FirstId, Foreign->GetContainerId(), Item.InstanceId, FGuid::NewGuid(), 0, Reason, Version));
    TestEqual(TEXT("Wrong-owner candidate unavailable"), Reason, FName(TEXT("ContainerUnavailable")));
    TestFalse(TEXT("Rejected cross-raid candidate was not registered"),
        Inventory->TransferItemOnServer(FirstId, WrongRaid->GetContainerId(), Item.InstanceId, FGuid::NewGuid(), 1, Reason, Version));
    TestEqual(TEXT("Cross-raid candidate unavailable"), Reason, FName(TEXT("ContainerUnavailable")));
    TestFalse(TEXT("Rejected detached candidate was not registered"),
        Inventory->TransferItemOnServer(FirstId, DetachedId, Item.InstanceId, FGuid::NewGuid(), 2, Reason, Version));
    TestEqual(TEXT("Detached candidate unavailable"), Reason, FName(TEXT("ContainerUnavailable")));

    TestTrue(TEXT("Eligible reassignment succeeds"), Inventory->AssignPrimaryDestination(Second));
    TestTrue(TEXT("Reassigned destination resolves"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));
    TestEqual(TEXT("Resolved destination is the second container"), Resolved, SecondId);

    Second->DestroyComponent();
    TestFalse(TEXT("Destroyed destination fails closed"), Inventory->ResolvePrimaryDestinationOnServer(Resolved));
    TestFalse(TEXT("Failed resolve clears the output"), Resolved.IsValid());
    TestFalse(TEXT("Lost destination invalidates the owner hint"), Inventory->GetPrimaryDestinationId().IsValid());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryContentRevisionTest,
    "Proxima.Inventory.Content.RevisionNotification",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryContentRevisionTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* SourceActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !SourceActor)
    {
        AddError(TEXT("Could not spawn inventory test actors."));
        return false;
    }

    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Source = TestWorld.AddComponent<UProximaInventoryContainerComponent>(SourceActor);
    UProximaInventoryContainerComponent* Destination = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    const FGuid RaidId = FGuid::NewGuid();
    const FGuid SourceId = FGuid::NewGuid();
    const FGuid DestinationId = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Source initializes"), Source->InitializeContainer(SourceId, RaidId, Participant));
    TestTrue(TEXT("Destination initializes"), Destination->InitializeContainer(DestinationId, RaidId, Participant));
    TestTrue(TEXT("Source registers"), Inventory->RegisterContainer(Source));
    TestTrue(TEXT("Destination registers"), Inventory->RegisterContainer(Destination));
    Source->bAllowParticipantAccess = true;

    int32 SourceNotifications = 0;
    int32 DestinationNotifications = 0;
    uint64 LastSourceRevision = 0;
    Source->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent*, const uint64 Revision)
    {
        ++SourceNotifications;
        LastSourceRevision = Revision;
    });
    Destination->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent*, const uint64)
    {
        ++DestinationNotifications;
    });

    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.item");
    Item.Quantity = 3;
    Item.RaidInstanceId = RaidId;
    TestEqual(TEXT("Revision starts at zero"), Source->GetContentRevision(), static_cast<uint64>(0));
    TestTrue(TEXT("Add succeeds"), Source->AddItem(Item));
    TestEqual(TEXT("Add bumps revision"), Source->GetContentRevision(), static_cast<uint64>(1));
    TestEqual(TEXT("Add notifies once"), SourceNotifications, 1);
    TestEqual(TEXT("Notification carries the revision"), LastSourceRevision, static_cast<uint64>(1));
    TestFalse(TEXT("Duplicate add is rejected"), Source->AddItem(Item));
    TestEqual(TEXT("Rejected add keeps revision"), Source->GetContentRevision(), static_cast<uint64>(1));
    TestEqual(TEXT("Rejected add does not notify"), SourceNotifications, 1);

    FName Reason;
    int64 Version = 0;
    TestFalse(TEXT("Transfer without policy is rejected"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 0, Reason, Version));
    TestEqual(TEXT("Rejected transfer keeps source revision"), Source->GetContentRevision(), static_cast<uint64>(1));
    TestEqual(TEXT("Rejected transfer keeps destination revision"), Destination->GetContentRevision(), static_cast<uint64>(0));
    TestEqual(TEXT("Rejected transfer does not notify"), SourceNotifications + DestinationNotifications, 1);

    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
    TestTrue(TEXT("Transfer succeeds"),
        Inventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 1, Reason, Version));
    TestEqual(TEXT("Transfer bumps source revision"), Source->GetContentRevision(), static_cast<uint64>(2));
    TestEqual(TEXT("Transfer bumps destination revision"), Destination->GetContentRevision(), static_cast<uint64>(1));
    TestEqual(TEXT("Transfer notifies source"), SourceNotifications, 2);
    TestEqual(TEXT("Transfer notifies destination"), DestinationNotifications, 1);

    // A listener that mutates the container must not recurse or lose the newest revision.
    FProximaInventoryItem Reentrant = Item;
    Reentrant.InstanceId = FGuid::NewGuid();
    bool bReentered = false;
    Source->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent* Container, uint64)
    {
        if (!bReentered)
        {
            bReentered = true;
            Container->AddItem(Reentrant);
        }
    });
    FProximaInventoryItem Trigger = Item;
    Trigger.InstanceId = FGuid::NewGuid();
    TestTrue(TEXT("Add with reentrant listener succeeds"), Source->AddItem(Trigger));
    TestEqual(TEXT("Both mutations are counted"), Source->GetContentRevision(), static_cast<uint64>(4));
    TestEqual(TEXT("Listener observed the newest revision"), LastSourceRevision, static_cast<uint64>(4));

    int32 Committed = 0;
    int32 Reserved = 0;
    const FGuid AmmoOperation = FGuid::NewGuid();
    TestTrue(TEXT("Ammo reserves"), Inventory->ReserveAmmo(TEXT("test.item"), 1, AmmoOperation, Reserved));
    int32 MismatchedReservation = 0;
    TestFalse(TEXT("Ammo reservation operation cannot be reused for a different requested quantity"),
        Inventory->ReserveAmmo(TEXT("test.item"), 2, AmmoOperation, MismatchedReservation));
    const uint64 BeforeCommit = Destination->GetContentRevision();
    TestTrue(TEXT("Ammo commits"), Inventory->CommitAmmoReservation(AmmoOperation, Committed));
    TestTrue(TEXT("Ammo commit bumps a container revision"),
        Destination->GetContentRevision() > BeforeCommit || Source->GetContentRevision() > 4);
    const uint64 AfterCommit = Source->GetContentRevision() + Destination->GetContentRevision();
    TestTrue(TEXT("Replayed commit does not mutate"), Inventory->CommitAmmoReservation(AmmoOperation, Committed));
    TestEqual(TEXT("Replayed commit keeps revisions"), Source->GetContentRevision() + Destination->GetContentRevision(), AfterCommit);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryDurableAmmoGuardTest,
    "Proxima.Inventory.Ammo.AuthenticatedLocalCommitDenied",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryDurableAmmoGuardTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    if (!Participant)
    {
        AddError(TEXT("Could not spawn participant."));
        return false;
    }
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Container = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    const FGuid RaidId = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Container initializes"), Container->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Container registers"), Inventory->RegisterContainer(Container));
    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.ammo");
    Item.Quantity = 3;
    Item.RaidInstanceId = RaidId;
    TestTrue(TEXT("Container accepts ammo"), Container->AddItem(Item));
    const FGuid OperationId = FGuid::NewGuid();
    int32 Quantity = 0;
    TestTrue(TEXT("Local reservation can precede identity binding"), Inventory->ReserveAmmo(Item.DefinitionId, 2, OperationId, Quantity));
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("participant");
    TestTrue(TEXT("Identity binds while reservation is pending"), Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    const uint64 Revision = Container->GetContentRevision();
    Quantity = -1;
    TestFalse(TEXT("Authenticated inventory refuses local-only commit"), Inventory->CommitAmmoReservation(OperationId, Quantity));
    TestEqual(TEXT("Refusal returns no committed rounds"), Quantity, 0);
    TestEqual(TEXT("Refusal leaves the stack unchanged"), Container->GetItems()[0].Quantity, 3);
    TestEqual(TEXT("Refusal leaves the revision unchanged"), Container->GetContentRevision(), Revision);
    TestTrue(TEXT("Rejected local reservation remains releasable"), Inventory->ReleaseAmmoReservation(OperationId));

    AActor* Other = TestWorld.World->SpawnActor<AActor>();
    if (!Other)
    {
        AddError(TEXT("Could not spawn second participant."));
        return false;
    }
    UProximaInventoryComponent* OtherInventory = TestWorld.AddComponent<UProximaInventoryComponent>(Other);
    UProximaInventoryContainerComponent* OtherContainer = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Other);
    TestTrue(TEXT("Other inventory initializes"), OtherInventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Other container initializes"), OtherContainer->InitializeContainer(FGuid::NewGuid(), RaidId, Other));
    TestTrue(TEXT("Other container registers"), OtherInventory->RegisterContainer(OtherContainer));
    Item.InstanceId = FGuid::NewGuid();
    TestTrue(TEXT("Other container accepts ammo"), OtherContainer->AddItem(Item));
    const FGuid OtherOperation = FGuid::NewGuid();
    TestTrue(TEXT("Legacy reservation succeeds"), OtherInventory->ReserveAmmo(Item.DefinitionId, 1, OtherOperation, Quantity));
    TestTrue(TEXT("Legacy local commit succeeds before identity binding"), OtherInventory->CommitAmmoReservation(OtherOperation, Quantity));
    TestFalse(TEXT("Locally consumed ammo cannot be attached to durable custody"),
        OtherInventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    return true;
}

struct FProximaInventoryTestAccess
{
    static void SetRevision(UProximaInventoryContainerComponent* Container, const uint64 Revision)
    {
        Container->ContentRevision = Revision;
        Container->LastPublishedRevision = Revision;
    }

    static bool MarkLootClaimOnly(UProximaInventoryContainerComponent* Container)
    {
        return Container && Container->MarkLootClaimOnly();
    }

    static bool BeginLootClaim(UProximaInventoryContainerComponent* Container, AActor* Participant)
    {
        return Container && Container->BeginLootClaim(Participant);
    }

    static bool HasPendingOperation(const UProximaInventoryComponent* Inventory, const FGuid& OperationId)
    {
        return Inventory && Inventory->PendingDurableTransfers.Contains(OperationId);
    }

    static bool IsPendingInFlight(const UProximaInventoryComponent* Inventory, const FGuid& OperationId)
    {
        const UProximaInventoryComponent::FPendingDurableTransfer* Pending =
            Inventory ? Inventory->PendingDurableTransfers.Find(OperationId) : nullptr;
        return Pending && Pending->bInFlight;
    }

    static bool HasAcceptedOperation(const UProximaInventoryComponent* Inventory, const FGuid& OperationId)
    {
        const UProximaInventoryComponent::FTransferRecord* Record =
            Inventory ? Inventory->TransferOperations.Find(OperationId) : nullptr;
        return Record && Record->bAccepted;
    }

    static void SetPendingLoot(UProximaInventoryComponent* Inventory, const FGuid& OperationId, bool bPending)
    {
        if (bPending)
        {
            Inventory->PendingDurableTransfers.Add(OperationId, UProximaInventoryComponent::FPendingDurableTransfer());
        }
        else
        {
            Inventory->PendingDurableTransfers.Remove(OperationId);
        }
    }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryStaleLootCompletionTest,
    "Proxima.Inventory.DurableLoot.StaleCompletion",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryStaleLootCompletionTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* SourceActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !SourceActor) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Destination = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Source = TestWorld.AddComponent<UProximaInventoryContainerComponent>(SourceActor);
    const FGuid Raid = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(Raid));
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("participant");
    TestTrue(TEXT("Participant binds"), Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Destination initializes"), Destination->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Destination becomes primary"), Inventory->AssignPrimaryDestination(Destination));
    TestTrue(TEXT("Source is claim-only"), FProximaInventoryTestAccess::MarkLootClaimOnly(Source));
    TestTrue(TEXT("Source initializes"), Source->InitializeContainer(FGuid::NewGuid(), Raid, SourceActor));
    TestTrue(TEXT("Source opens for participant"), FProximaInventoryTestAccess::BeginLootClaim(Source, Participant));
    TestTrue(TEXT("Source registers"), Inventory->RegisterContainer(Source));
    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.loot");
    Item.Quantity = 1;
    Item.RaidInstanceId = Raid;
    Item.ProvenanceSource = TEXT("WorldLoot");
    TestTrue(TEXT("Source takes item"), Source->AddItem(Item));
    const FProximaInventoryTransferValidator Allow =
        FProximaInventoryTransferValidator::CreateLambda(
            [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*,
                const FProximaInventoryItem&) { return true; });
    Inventory->SetTransferValidator(Allow);
    TArray<FProximaInventoryDurableTransferCompletion> Callbacks;
    TestTrue(TEXT("Provider binds"), Inventory->SetDurableTransferCommitterOnServer(
        FProximaInventoryDurableTransferCommitter::CreateLambda(
            [&Callbacks](const FProximaInventoryDurableTransferRequest&, FProximaInventoryDurableTransferCompletion Callback)
            {
                Callbacks.Add(MoveTemp(Callback));
                return Callbacks.Num() != 2;
            })));
    int32 RetryableCallbacks = 0;
    const FProximaInventoryDurableTransferCompletionHandler Handler =
        FProximaInventoryDurableTransferCompletionHandler::CreateLambda(
            [&RetryableCallbacks](EProximaInventoryDurableTransferStatus Status,
                const FProximaInventoryDurableTransferReceipt&, FName)
            {
                if (Status == EProximaInventoryDurableTransferStatus::RetryableFailure) ++RetryableCallbacks;
            });
    const FGuid Operation = FGuid::NewGuid();
    const FGuid Custody = FGuid::NewGuid();
    const FGuid SourceId = Source->GetContainerId();
    const FGuid DestinationId = Destination->GetContainerId();
    FName Reason;
    int64 StateVersion = 0;
    auto StartAttempt = [&]()
    {
        return Inventory->RequestDurableTransferOnServer(SourceId, DestinationId, Item.InstanceId, Operation, 1,
            Custody, 1, Allow, Allow, Handler, Reason, StateVersion);
    };
    TestEqual(TEXT("First attempt queues"), StartAttempt(), EProximaInventoryDurableTransferRequestResult::Queued);
    if (Callbacks.Num() != 1) return false;
    Callbacks[0].Execute(EProximaInventoryDurableTransferStatus::RetryableFailure, FProximaInventoryDurableTransferReceipt());
    TestEqual(TEXT("Retryable result is reported once"), RetryableCallbacks, 1);
    TestEqual(TEXT("Provider refusal retains original operation"), StartAttempt(), EProximaInventoryDurableTransferRequestResult::Queued);
    TestEqual(TEXT("Refusal is reported as retryable"), RetryableCallbacks, 2);
    TestTrue(TEXT("Refusal keeps pending operation"), FProximaInventoryTestAccess::HasPendingOperation(Inventory, Operation));
    TestEqual(TEXT("Third attempt queues"), StartAttempt(), EProximaInventoryDurableTransferRequestResult::Queued);
    if (Callbacks.Num() != 3) return false;
    Callbacks[0].Execute(EProximaInventoryDurableTransferStatus::Rejected, FProximaInventoryDurableTransferReceipt());
    Callbacks[1].Execute(EProximaInventoryDurableTransferStatus::Committed, FProximaInventoryDurableTransferReceipt());
    TestEqual(TEXT("Stale callbacks cannot complete or disturb current attempt"), RetryableCallbacks, 2);
    TestTrue(TEXT("Newer attempt remains in flight"), FProximaInventoryTestAccess::IsPendingInFlight(Inventory, Operation));
    Callbacks[2].Execute(EProximaInventoryDurableTransferStatus::Rejected, FProximaInventoryDurableTransferReceipt());
    TestEqual(TEXT("Unproven rejection remains retryable"), RetryableCallbacks, 3);
    Callbacks[2].Execute(EProximaInventoryDurableTransferStatus::Committed, FProximaInventoryDurableTransferReceipt());
    TestEqual(TEXT("Duplicate callback after completion is ignored"), RetryableCallbacks, 3);
    TestTrue(TEXT("Original operation remains pending"), FProximaInventoryTestAccess::HasPendingOperation(Inventory, Operation));
    TestTrue(TEXT("Source can disappear while recovery is pending"), SourceActor->Destroy());
    Inventory->NotifyLootSourceUnavailableOnServer(Operation, Item.InstanceId);
    TArray<FProximaInventoryItem> Preimage;
    TestFalse(TEXT("Uncertain loot blocks a new submitted inventory fence"),
        Inventory->BeginInventoryMutationFenceOnServer(FGuid::NewGuid(), Preimage, Reason));
    TestTrue(TEXT("No receipt grants an item"), Destination->GetItems().IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryFenceDuringReceiptTest,
    "Proxima.Inventory.DurableFence.ReceiptVerifierReentrancy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryFenceDuringReceiptTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Claimant = TestWorld.World->SpawnActor<AActor>();
    AActor* DestinationOwner = TestWorld.World->SpawnActor<AActor>();
    AActor* LootOwner = TestWorld.World->SpawnActor<AActor>();
    if (!Claimant || !DestinationOwner || !LootOwner) return false;
    UProximaInventoryComponent* ClaimantInventory = TestWorld.AddComponent<UProximaInventoryComponent>(Claimant);
    UProximaInventoryComponent* DestinationInventory = TestWorld.AddComponent<UProximaInventoryComponent>(DestinationOwner);
    UProximaInventoryContainerComponent* Destination = TestWorld.AddComponent<UProximaInventoryContainerComponent>(DestinationOwner);
    UProximaInventoryContainerComponent* Source = TestWorld.AddComponent<UProximaInventoryContainerComponent>(LootOwner);
    const FGuid Raid = FGuid::NewGuid();
    TestTrue(TEXT("Claimant inventory initializes"), ClaimantInventory->InitializeInventory(Raid));
    TestTrue(TEXT("Destination inventory initializes"), DestinationInventory->InitializeInventory(Raid));
    FProximaParticipantId ClaimantId;
    ClaimantId.Value = TEXT("claimant");
    FProximaParticipantId OwnerId;
    OwnerId.Value = TEXT("destination-owner");
    TestTrue(TEXT("Claimant identity binds"), ClaimantInventory->SetAuthenticatedParticipantIdOnServer(ClaimantId));
    TestTrue(TEXT("Destination identity binds"), DestinationInventory->SetAuthenticatedParticipantIdOnServer(OwnerId));
    TestTrue(TEXT("Destination initializes"), Destination->InitializeContainer(FGuid::NewGuid(), Raid, DestinationOwner));
    Destination->bAllowParticipantAccess = true;
    TestTrue(TEXT("Destination is owned primary"), DestinationInventory->AssignPrimaryDestination(Destination));
    TestTrue(TEXT("Source is claim-only"), FProximaInventoryTestAccess::MarkLootClaimOnly(Source));
    TestTrue(TEXT("Source initializes"), Source->InitializeContainer(FGuid::NewGuid(), Raid, LootOwner));
    TestTrue(TEXT("Source opens for claimant"), FProximaInventoryTestAccess::BeginLootClaim(Source, Claimant));
    TestTrue(TEXT("Claimant registers source"), ClaimantInventory->RegisterContainer(Source));
    TestTrue(TEXT("Claimant registers accessible destination"), ClaimantInventory->RegisterContainer(Destination));
    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.loot");
    Item.Quantity = 1;
    Item.RaidInstanceId = Raid;
    Item.ProvenanceSource = TEXT("WorldLoot");
    TestTrue(TEXT("Source takes item"), Source->AddItem(Item));
    const FProximaInventoryTransferValidator Allow =
        FProximaInventoryTransferValidator::CreateLambda(
            [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*,
                const FProximaInventoryItem&) { return true; });
    ClaimantInventory->SetTransferValidator(Allow);
    const FGuid FenceOperation = FGuid::NewGuid();
    bool bFenceAcquired = false;
    const FProximaInventoryDurableTransferReceiptVerifier Verifier =
        FProximaInventoryDurableTransferReceiptVerifier::CreateLambda(
            [&](const FProximaInventoryDurableTransferRequest& Request, FProximaInventoryDurableTransferReceipt& Receipt)
            {
                if (!bFenceAcquired)
                {
                    TArray<FProximaInventoryItem> Preimage;
                    FName Reason;
                    bFenceAcquired = DestinationInventory->BeginInventoryMutationFenceOnServer(FenceOperation, Preimage, Reason);
                }
                Receipt.OperationId = Request.OperationId;
                Receipt.LootCustodyId = Request.LootCustodyId;
                Receipt.CommittedCustodyRevision = Request.ExpectedCustodyRevision + 1;
                Receipt.SourceContainerId = Request.SourceContainerId;
                Receipt.DestinationContainerId = Request.DestinationContainerId;
                Receipt.Item = Request.Item;
                return EProximaInventoryDurableTransferStatus::Committed;
            });
    const FGuid TransferOperation = FGuid::NewGuid();
    const FGuid Custody = FGuid::NewGuid();
    FName Reason;
    int64 StateVersion = 0;
    const FGuid EarlyFence = FGuid::NewGuid();
    TArray<FProximaInventoryItem> EarlyPreimage;
    TestTrue(TEXT("Destination owner can fence first"),
        DestinationInventory->BeginInventoryMutationFenceOnServer(EarlyFence, EarlyPreimage, Reason));
    TestFalse(TEXT("Transfer against an already-fenced destination fails without a terminal record"),
        ClaimantInventory->TransferItemOnServer(Source->GetContainerId(), Destination->GetContainerId(),
            Item.InstanceId, TransferOperation, 1, Reason, StateVersion, Allow, Verifier, Custody, 1));
    TestEqual(TEXT("Existing fence reports retryable reason"), Reason, FName(TEXT("InventoryMutationFenced")));
    TestFalse(TEXT("Existing fence prevents service verifier invocation"), bFenceAcquired);
    TestTrue(TEXT("Early unsubmitted fence can be cancelled"),
        DestinationInventory->CancelUnsubmittedInventoryMutationFenceOnServer(EarlyFence));
    TestFalse(TEXT("Committed receipt cannot mutate a newly fenced destination"),
        ClaimantInventory->TransferItemOnServer(Source->GetContainerId(), Destination->GetContainerId(),
            Item.InstanceId, TransferOperation, 1, Reason, StateVersion, Allow, Verifier, Custody, 1));
    TestTrue(TEXT("Verifier actually acquired the competing fence"), bFenceAcquired);
    TestEqual(TEXT("Fence conflict is a state-change retry"), Reason, FName(TEXT("TransferStateChanged")));
    TestEqual(TEXT("Source item remains present"), Source->GetItems().Num(), 1);
    TestTrue(TEXT("Destination remains empty"), Destination->GetItems().IsEmpty());
    TestTrue(TEXT("Unsubmitted competing fence can be cancelled"),
        DestinationInventory->CancelUnsubmittedInventoryMutationFenceOnServer(FenceOperation));
    TestTrue(TEXT("Exact committed operation remains retryable after the fence clears"),
        ClaimantInventory->TransferItemOnServer(Source->GetContainerId(), Destination->GetContainerId(),
            Item.InstanceId, TransferOperation, 1, Reason, StateVersion, Allow, Verifier, Custody, 1));
    TestTrue(TEXT("Retry moves the item exactly once"), Source->GetItems().IsEmpty() && Destination->GetItems().Num() == 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryCarriedSnapshotTest,
    "Proxima.Inventory.Extraction.AllCarriedItems",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryCarriedSnapshotTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }
    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* LootActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !LootActor)
    {
        AddError(TEXT("Could not spawn snapshot actors."));
        return false;
    }
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Pouch = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Loot = TestWorld.AddComponent<UProximaInventoryContainerComponent>(LootActor);
    const FGuid RaidId = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Pack initializes"), Pack->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Pouch initializes"), Pouch->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Loot is claim-only"), FProximaInventoryTestAccess::MarkLootClaimOnly(Loot));
    TestTrue(TEXT("Loot initializes"), Loot->InitializeContainer(FGuid::NewGuid(), RaidId, LootActor));
    TestTrue(TEXT("Pack becomes primary"), Inventory->AssignPrimaryDestination(Pack));
    TestTrue(TEXT("Pouch registers"), Inventory->RegisterContainer(Pouch));
    TestTrue(TEXT("Loot registers"), Inventory->RegisterContainer(Loot));
    FProximaInventoryItem Ammo;
    Ammo.InstanceId = FGuid::NewGuid();
    Ammo.DefinitionId = TEXT("test.ammo");
    Ammo.Quantity = 3;
    Ammo.RaidInstanceId = RaidId;
    Ammo.ProvenanceSource = TEXT("Account");
    TestTrue(TEXT("Pack takes ammo"), Pack->AddItem(Ammo));
    FProximaInventoryItem OtherAmmo = Ammo;
    OtherAmmo.InstanceId = FGuid::NewGuid();
    OtherAmmo.Quantity = 1;
    TestTrue(TEXT("Pouch takes ammo"), Pouch->AddItem(OtherAmmo));
    FProximaInventoryItem LootItem = Ammo;
    LootItem.InstanceId = FGuid::NewGuid();
    TestTrue(TEXT("Loot takes ammo"), Loot->AddItem(LootItem));

    TArray<FProximaInventoryItem> Items{LootItem};
    FName Reason;
    TestFalse(TEXT("Unbound participant cannot gather custody"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Failure clears output"), Items.IsEmpty());
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("participant");
    TestTrue(TEXT("Participant binds"), Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Both carried containers are gathered"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestEqual(TEXT("Loot-only item is excluded"), Items.Num(), 2);
    TestTrue(TEXT("Retained stack quantities remain exact"), Items.ContainsByPredicate([&](const FProximaInventoryItem& Item)
        { return Item.InstanceId == Ammo.InstanceId && Item.Quantity == Ammo.Quantity; }) &&
        Items.ContainsByPredicate([&](const FProximaInventoryItem& Item)
        { return Item.InstanceId == OtherAmmo.InstanceId && Item.Quantity == OtherAmmo.Quantity; }));
    int32 Reserved = 0;
    const FGuid Operation = FGuid::NewGuid();
    TestTrue(TEXT("Ammo can be reserved"), Inventory->ReserveAmmo(Ammo.DefinitionId, 1, Operation, Reserved));
    TestFalse(TEXT("An open reservation blocks settlement snapshot"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Busy failure clears output"), Items.IsEmpty());
    TestTrue(TEXT("Reservation releases"), Inventory->ReleaseAmmoReservation(Operation));
    FProximaInventoryTestAccess::SetPendingLoot(Inventory, Operation, true);
    TestFalse(TEXT("An unresolved loot claim blocks settlement snapshot"),
        Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Pending loot failure clears output"), Items.IsEmpty());
    FProximaInventoryTestAccess::SetPendingLoot(Inventory, Operation, false);
    Loot->DestroyComponent();
    TestTrue(TEXT("A destroyed registered loot source is excluded"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestEqual(TEXT("Both carried items remain"), Items.Num(), 2);
    TestTrue(TEXT("Another carried container can contain a duplicate instance"), Pouch->AddItem(Ammo));
    TestFalse(TEXT("Cross-container duplicate fails closed"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Duplicate failure clears output"), Items.IsEmpty());
    Pouch->DestroyComponent();
    TestFalse(TEXT("Destroyed carried container cannot be silently omitted"), Inventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Invalid container failure clears output"), Items.IsEmpty());

    UProximaInventoryComponent* OtherInventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Foreign = TestWorld.AddComponent<UProximaInventoryContainerComponent>(LootActor);
    TestTrue(TEXT("Other inventory initializes"), OtherInventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Other inventory binds participant"), OtherInventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Other inventory assigns pack"), OtherInventory->AssignPrimaryDestination(Pack));
    TestTrue(TEXT("Foreign container initializes"), Foreign->InitializeContainer(FGuid::NewGuid(), RaidId, LootActor));
    Foreign->bAllowParticipantAccess = true;
    TestTrue(TEXT("Accessible foreign container registers"), OtherInventory->RegisterContainer(Foreign));
    TestFalse(TEXT("Accessible foreign storage is not carried custody"),
        OtherInventory->GatherAllCarriedItemsOnServer(Items, Reason));
    TestTrue(TEXT("Foreign storage failure clears output"), Items.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryMutationFenceTest,
    "Proxima.Inventory.DurableFence.LocalIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryMutationFenceTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }
    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    AActor* ExternalActor = TestWorld.World->SpawnActor<AActor>();
    if (!Participant || !ExternalActor) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Pouch = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* NewContainer = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* ExternalContainer = TestWorld.AddComponent<UProximaInventoryContainerComponent>(ExternalActor);
    const FGuid Raid = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(Raid));
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("participant");
    TestTrue(TEXT("Identity binds"), Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Pack initializes"), Pack->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Pouch initializes"), Pouch->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Pack becomes primary"), Inventory->AssignPrimaryDestination(Pack));
    TestTrue(TEXT("Pouch registers"), Inventory->RegisterContainer(Pouch));
    FProximaInventoryItem Ammo;
    Ammo.InstanceId = FGuid::NewGuid();
    Ammo.DefinitionId = TEXT("test.ammo");
    Ammo.Quantity = 3;
    Ammo.RaidInstanceId = Raid;
    Ammo.ProvenanceSource = TEXT("Account");
    TestTrue(TEXT("Pack contains ammo"), Pack->AddItem(Ammo));

    TArray<FProximaInventoryItem> Preimage;
    FName Reason;
    const FGuid FirstOperation = FGuid::NewGuid();
    FGuid InspectedOperation = FGuid::NewGuid();
    bool bSubmitted = true;
    bool bIntact = true;
    TestFalse(TEXT("No fence has no diagnostic state"),
        Inventory->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("No-fence inspection clears outputs"), !InspectedOperation.IsValid() && !bSubmitted && !bIntact);
    TestTrue(TEXT("Externally hosted owned container initializes before fencing"),
        ExternalContainer->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestFalse(TEXT("Unregistered participant-owned storage prevents an incomplete fence"),
        Inventory->BeginInventoryMutationFenceOnServer(FirstOperation, Preimage, Reason));
    ExternalContainer->DestroyComponent();
    ExternalContainer = TestWorld.AddComponent<UProximaInventoryContainerComponent>(ExternalActor);
    TestTrue(TEXT("Fence captures preimage"), Inventory->BeginInventoryMutationFenceOnServer(FirstOperation, Preimage, Reason));
    TestTrue(TEXT("Actor-level gate sees prepared fence"),
        UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(Participant));
    TestTrue(TEXT("Prepared fence can be inspected"),
        Inventory->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("Prepared inspection preserves identity and preimage"),
        InspectedOperation == FirstOperation && !bSubmitted && bIntact);
    TestEqual(TEXT("Fence captures the exact stack"), Preimage.Num(), 1);
    FProximaInventoryItem Additional = Ammo;
    Additional.InstanceId = FGuid::NewGuid();
    TestFalse(TEXT("Direct container writes are fenced"), Pack->AddItem(Additional));
    TestFalse(TEXT("Externally hosted participant container initialization is fenced"),
        ExternalContainer->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestFalse(TEXT("New participant containers cannot initialize"),
        NewContainer->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestFalse(TEXT("Container registration is fenced"), Inventory->RegisterContainer(Pouch));
    TestFalse(TEXT("Destination reassignment is fenced"), Inventory->AssignPrimaryDestination(Pouch));
    int32 Quantity = -1;
    TestFalse(TEXT("Ammo reservation is fenced"), Inventory->ReserveAmmo(Ammo.DefinitionId, 1, FGuid::NewGuid(), Quantity));
    int64 StateVersion = 0;
    TestFalse(TEXT("Inventory transfer is fenced"), Inventory->TransferItemOnServer(
        Pack->GetContainerId(), Pouch->GetContainerId(), Ammo.InstanceId, FGuid::NewGuid(), 1, Reason, StateVersion));
    TestEqual(TEXT("Fence rejection is explicitly retryable"), Reason, FName(TEXT("InventoryMutationFenced")));
    TestFalse(TEXT("Different operation cannot replace fence"),
        Inventory->BeginInventoryMutationFenceOnServer(FGuid::NewGuid(), Preimage, Reason));
    TestTrue(TEXT("Same operation can rediscover exact preimage"),
        Inventory->BeginInventoryMutationFenceOnServer(FirstOperation, Preimage, Reason));
    if (Preimage.Num() == 1) TestEqual(TEXT("Replay retains original quantity"), Preimage[0].Quantity, 3);
    else AddError(TEXT("Fence replay did not return one item."));
    TestFalse(TEXT("Different operation cannot cancel"), Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(FGuid::NewGuid()));
    TestTrue(TEXT("Unsubmitted intact fence can be cancelled"), Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(FirstOperation));
    TestFalse(TEXT("Actor-level gate clears only after safe cancellation"),
        UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(Participant));
    TestFalse(TEXT("A late submission cannot revive a cancelled operation"),
        Inventory->MarkInventoryMutationFenceSubmittedOnServer(FirstOperation));
    TestFalse(TEXT("Cancelled operation cannot be reused"),
        Inventory->BeginInventoryMutationFenceOnServer(FirstOperation, Preimage, Reason));
    TestTrue(TEXT("Mutation resumes after safe local cancellation"), Pack->AddItem(Additional));

    const FGuid SubmittedOperation = FGuid::NewGuid();
    TestTrue(TEXT("New operation acquires fence"), Inventory->BeginInventoryMutationFenceOnServer(SubmittedOperation, Preimage, Reason));
    const TArray<uint8> RequestBytes{0x7b, 0x7d};
    const TArray<uint8> ChangedBytes{0x7b, 0x20, 0x7d};
    TArray<uint8> CopiedBytes;
    TestFalse(TEXT("Unbound operation cannot be submitted"),
        Inventory->MarkInventoryMutationFenceSubmittedOnServer(SubmittedOperation));
    TestFalse(TEXT("Empty request cannot bind"), Inventory->BindInventoryMutationFenceRequestOnServer(SubmittedOperation, {}));
    TestFalse(TEXT("Wrong operation cannot bind"), Inventory->BindInventoryMutationFenceRequestOnServer(FirstOperation, RequestBytes));
    TestTrue(TEXT("Exact request binds"), Inventory->BindInventoryMutationFenceRequestOnServer(SubmittedOperation, RequestBytes));
    TestTrue(TEXT("Exact request binding replays"), Inventory->BindInventoryMutationFenceRequestOnServer(SubmittedOperation, RequestBytes));
    TestFalse(TEXT("Same operation cannot bind changed bytes"),
        Inventory->BindInventoryMutationFenceRequestOnServer(SubmittedOperation, ChangedBytes));
    TestTrue(TEXT("Submitted transition succeeds"), Inventory->MarkInventoryMutationFenceSubmittedOnServer(SubmittedOperation));
    TestTrue(TEXT("Submitted transition is idempotent"), Inventory->MarkInventoryMutationFenceSubmittedOnServer(SubmittedOperation));
    TestFalse(TEXT("Submitted request cannot be changed"),
        Inventory->BindInventoryMutationFenceRequestOnServer(SubmittedOperation, ChangedBytes));
    TestTrue(TEXT("Submitted request bytes can be retried exactly"),
        Inventory->CopyInventoryMutationFenceRequestOnServer(SubmittedOperation, CopiedBytes));
    TestTrue(TEXT("Copied request preserves exact bytes"), CopiedBytes == RequestBytes);
    TestFalse(TEXT("Stale operation cannot copy another request"),
        Inventory->CopyInventoryMutationFenceRequestOnServer(FirstOperation, CopiedBytes));
    TestTrue(TEXT("Mismatched copy clears output"), CopiedBytes.IsEmpty());
    TestFalse(TEXT("A stale operation cannot mark the current fence submitted"),
        Inventory->MarkInventoryMutationFenceSubmittedOnServer(FirstOperation));
    TestTrue(TEXT("Submitted fence can be inspected"),
        Inventory->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("Submitted inspection reports original operation"), InspectedOperation == SubmittedOperation && bSubmitted && bIntact);
    TestTrue(TEXT("Submitted operation may reread only its original preimage"),
        Inventory->BeginInventoryMutationFenceOnServer(SubmittedOperation, Preimage, Reason));
    TestEqual(TEXT("Submitted replay keeps both original stacks"), Preimage.Num(), 2);
    TestFalse(TEXT("Submitted fence cannot be cancelled on uncertainty"),
        Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(SubmittedOperation));
    FProximaInventoryItem Third = Ammo;
    Third.InstanceId = FGuid::NewGuid();
    TestFalse(TEXT("Submitted fence continues to block mutation"), Pack->AddItem(Third));
    Inventory->DestroyComponent();
    TestTrue(TEXT("Actor-level gate sees orphaned submitted fence"),
        UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(Participant));
    TestTrue(TEXT("Invalid actor fails closed"),
        UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(nullptr));
    UProximaInventoryComponent* Replacement = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    TestFalse(TEXT("Actor guard survives inventory component destruction"), Replacement->InitializeInventory(Raid));
    TestTrue(TEXT("Replacement can inspect orphaned live guard"),
        Replacement->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("Orphan inspection cannot claim preimage validity"),
        InspectedOperation == SubmittedOperation && bSubmitted && !bIntact);
    TestTrue(TEXT("Live orphan guard retains exact request as a recovery hint"),
        Replacement->CopyInventoryMutationFenceRequestOnServer(SubmittedOperation, CopiedBytes));
    TestTrue(TEXT("Orphan recovery hint retains the original bytes"), CopiedBytes == RequestBytes);
    TestFalse(TEXT("Replacement cannot release the orphaned fence"),
        Replacement->CancelUnsubmittedInventoryMutationFenceOnServer(SubmittedOperation));
    TestFalse(TEXT("Known container remains fenced after inventory destruction"), Pack->AddItem(Third));
    TestFalse(TEXT("New containers remain blocked after inventory destruction"),
        NewContainer->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    UProximaInventoryFenceGuardComponent* Guard = Participant->FindComponentByClass<UProximaInventoryFenceGuardComponent>();
    if (!Guard)
    {
        AddError(TEXT("Could not find actor fence guard."));
        return false;
    }
    Guard->DestroyComponent();
    Pack->DestroyComponent();
    Pouch->DestroyComponent();
    TestTrue(TEXT("Actor record retains submitted fence after all captured components are destroyed"),
        UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(Participant));
    TestFalse(TEXT("Replacement inventory still cannot initialize"), Replacement->InitializeInventory(Raid));
    TestFalse(TEXT("New container remains blocked after component teardown"),
        NewContainer->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Actor record still exposes original operation for recovery"),
        Replacement->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("Actor record does not claim an intact preimage"),
        InspectedOperation == SubmittedOperation && bSubmitted && !bIntact);
    TestTrue(TEXT("Actor record retains exact bound request"),
        Replacement->CopyInventoryMutationFenceRequestOnServer(SubmittedOperation, CopiedBytes) && CopiedBytes == RequestBytes);

    AActor* Other = TestWorld.World->SpawnActor<AActor>();
    if (!Other) return false;
    UProximaInventoryComponent* OtherInventory = TestWorld.AddComponent<UProximaInventoryComponent>(Other);
    UProximaInventoryContainerComponent* OtherPack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Other);
    TestTrue(TEXT("Other inventory initializes"), OtherInventory->InitializeInventory(Raid));
    TestTrue(TEXT("Other participant binds"), OtherInventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Other pack initializes"), OtherPack->InitializeContainer(FGuid::NewGuid(), Raid, Other));
    TestTrue(TEXT("Other pack becomes primary"), OtherInventory->AssignPrimaryDestination(OtherPack));
    TestTrue(TEXT("Other pack accepts ammo"), OtherPack->AddItem(Ammo));
    const FGuid OtherOperation = FGuid::NewGuid();
    TestTrue(TEXT("Other fence captures preimage"), OtherInventory->BeginInventoryMutationFenceOnServer(OtherOperation, Preimage, Reason));
    TestTrue(TEXT("Other request binds"), OtherInventory->BindInventoryMutationFenceRequestOnServer(OtherOperation, RequestBytes));
    FProximaInventoryTestAccess::SetRevision(OtherPack, OtherPack->GetContentRevision() + 1);
    TestTrue(TEXT("Invalidated fence still reports its original operation"),
        OtherInventory->InspectInventoryMutationFenceOnServer(InspectedOperation, bSubmitted, bIntact));
    TestTrue(TEXT("Invalidated preimage is not reported valid"),
        InspectedOperation == OtherOperation && !bSubmitted && !bIntact);
    TestFalse(TEXT("Changed preimage cannot be submitted"), OtherInventory->MarkInventoryMutationFenceSubmittedOnServer(OtherOperation));
    TestFalse(TEXT("Changed preimage cannot be unlocked"), OtherInventory->CancelUnsubmittedInventoryMutationFenceOnServer(OtherOperation));
    TestFalse(TEXT("Changed preimage remains fenced"), OtherPack->AddItem(Third));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryCommittedLootSourceLossTest,
    "Proxima.Inventory.DurableLoot.SourceLossRecovery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryCommittedLootSourceLossTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize(true))
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
    AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
    AProximaCharacter* Participant = TestWorld.World->SpawnActor<AProximaCharacter>();
    APlayerController* Controller = TestWorld.World->SpawnActor<APlayerController>();
    AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
        AProximaExtractionZone::StaticClass(), FTransform::Identity, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    AActor* LootActor = TestWorld.World->SpawnActor<AActor>();
    if (!GameMode || !GameState || !Participant || !Controller || !Zone || !LootActor)
    {
        AddError(TEXT("Could not spawn inventory test actors."));
        return false;
    }

    Controller->InitPlayerState();
    Controller->Possess(Participant);
    Zone->EndpointId.Value = TEXT("inventory-test-exit");
    Zone->ZoneRadius = 300.0f;
    Zone->HoldDurationSeconds = 10.0f;
    Zone->FinishSpawning(FTransform::Identity);
    Zone->SetAvailable(true);
    GameMode->LootInteractionRangeCm = 250.0f;
    GameMode->LootRequestBurstCapacity = 6.0f;
    GameMode->LootRequestsPerSecond = 3.0f;
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("inventory-recovery-participant");
    const FProximaRaidParticipantAdmissionPolicy Admission =
        FProximaRaidParticipantAdmissionPolicy::CreateLambda(
            [](const FProximaRaidId&, const FProximaParticipantId&) { return true; });
    const FProximaWeaponEligibilityCheck Weapon =
        FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; });
    const FProximaHitscanShotValidator Shot =
        FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; });
    const FProximaExtractionEligibilityCheck Extraction =
        FProximaExtractionEligibilityCheck::CreateLambda(
            [](const APawn*, const AProximaExtractionZone*) { return true; });
    if (!TestTrue(TEXT("Authenticated participant bootstraps"),
        GameMode->BootstrapAuthenticatedParticipant(Participant, ParticipantId, FGuid::NewGuid(),
            Admission, Weapon, Shot, Extraction)) ||
        !TestTrue(TEXT("Raid activates"), GameMode->ActivateRaid()))
    {
        return false;
    }

    UProximaInventoryComponent* Inventory = Participant->GetInventoryComponent();
    UProximaInventoryContainerComponent* Source = TestWorld.AddComponent<UProximaInventoryContainerComponent>(LootActor);
    UProximaInventoryContainerComponent* Destination = Participant->GetRaidInventoryDestination();
    FGuid RaidId;
    if (!Inventory || !Destination || !GameState->RaidInstanceId.TryToGuid(RaidId)) return false;
    const FGuid SourceId = FGuid::NewGuid();
    const FGuid DestinationId = Destination->GetContainerId();
    const FGuid CustodyId = FGuid::NewGuid();
    const FGuid OperationId = FGuid::NewGuid();
    const FGuid ItemId = FGuid::NewGuid();
    TestTrue(TEXT("Loot source is marked claim-only before initialization"),
        FProximaInventoryTestAccess::MarkLootClaimOnly(Source));
    TestTrue(TEXT("Loot source initializes"), Source->InitializeContainer(SourceId, RaidId, LootActor));

    FProximaInventoryItem Item;
    Item.InstanceId = ItemId;
    Item.DefinitionId = TEXT("test.loot");
    Item.Quantity = 1;
    Item.RaidInstanceId = RaidId;
    Item.ProvenanceSource = TEXT("WorldLoot");
    TestTrue(TEXT("Loot source stores the item"), Source->AddItem(Item));
    TestTrue(TEXT("Loot source opens for this participant"),
        FProximaInventoryTestAccess::BeginLootClaim(Source, Participant));
    TestTrue(TEXT("Source registers"), Inventory->RegisterContainer(Source));
    TestTrue(TEXT("Destination is assigned"), Inventory->AssignPrimaryDestination(Destination));
    Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
        [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*,
            const FProximaInventoryItem&) { return true; }));

    FProximaInventoryDurableTransferRequest SubmittedRequest;
    FProximaInventoryDurableTransferCompletion DeferredCompletion;
    TestTrue(TEXT("Durable provider binds"), Inventory->SetDurableTransferCommitterOnServer(
        FProximaInventoryDurableTransferCommitter::CreateLambda(
            [&SubmittedRequest, &DeferredCompletion](
                const FProximaInventoryDurableTransferRequest& Request,
                FProximaInventoryDurableTransferCompletion Completion)
            {
                SubmittedRequest = Request;
                DeferredCompletion = MoveTemp(Completion);
                return true;
            })));

    EProximaInventoryDurableTransferStatus CompletionStatus = EProximaInventoryDurableTransferStatus::Rejected;
    int32 AppliedNotifications = 0;
    int32 RecoveryHints = 0;
    Inventory->OnLootRecoveryNeeded().AddLambda([&RecoveryHints, OperationId, ItemId](FGuid Operation, FGuid Item)
    {
        if (Operation == OperationId && Item == ItemId)
        {
            ++RecoveryHints;
        }
    });
    int32 ItemsAtAppliedNotification = 0;
    FGuid AppliedOperationId;
    FGuid AppliedDestinationId;
    Inventory->OnDurableLootTransferApplied().AddLambda(
        [&AppliedNotifications, &ItemsAtAppliedNotification, &AppliedOperationId, &AppliedDestinationId, Destination](
            const FProximaInventoryDurableTransferRequest& Request,
            const FProximaInventoryDurableTransferReceipt& AppliedReceipt)
        {
            ++AppliedNotifications;
            ItemsAtAppliedNotification = Destination->GetItems().Num();
            AppliedOperationId = Request.OperationId;
            AppliedDestinationId = AppliedReceipt.DestinationContainerId;
        });
    FProximaInventoryDurableTransferCompletionHandler CompletionHandler =
        FProximaInventoryDurableTransferCompletionHandler::CreateLambda(
            [&CompletionStatus](EProximaInventoryDurableTransferStatus Status,
                const FProximaInventoryDurableTransferReceipt&, FName)
            {
                CompletionStatus = Status;
            });
    const FProximaInventoryTransferValidator Validator = FProximaInventoryTransferValidator::CreateLambda(
        [](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*,
            const FProximaInventoryItem&) { return true; });
    FName RequestReason;
    int64 StateVersion = 0;
    const EProximaInventoryDurableTransferRequestResult RequestResult = Inventory->RequestDurableTransferOnServer(
        SourceId, DestinationId, ItemId, OperationId, 1, CustodyId, 7,
        Validator, Validator, CompletionHandler, RequestReason, StateVersion);
    TestEqual(TEXT("Claim is pending before durable service response"), RequestResult,
        EProximaInventoryDurableTransferRequestResult::Queued);
    TestTrue(TEXT("Service request contains exact server-bound item"), SubmittedRequest.Item.InstanceId == ItemId);
    TArray<TPair<FGuid, FGuid>> PendingOperations;
    Inventory->GetPendingLootRecoveryOperationsOnServer(PendingOperations);
    TestTrue(TEXT("Server can rediscover the exact pending operation after a missed hint"),
        PendingOperations.Num() == 1 && PendingOperations[0].Key == OperationId && PendingOperations[0].Value == ItemId);
    Inventory->NotifyLootSourceUnavailableOnServer(OperationId, FGuid::NewGuid());
    TestEqual(TEXT("An unrelated item cannot trigger recovery"), RecoveryHints, 0);
    Inventory->NotifyLootSourceUnavailableOnServer(OperationId, ItemId);
    TestEqual(TEXT("Source-loss hint is scoped to the pending operation and item"), RecoveryHints, 1);
    TestTrue(TEXT("Source actor is destroyed before service completion"), LootActor->Destroy());

    FProximaInventoryDurableTransferReceipt Receipt;
    Receipt.OperationId = OperationId;
    Receipt.LootCustodyId = CustodyId;
    Receipt.SourceContainerId = SourceId;
    Receipt.DestinationContainerId = DestinationId;
    Receipt.CommittedCustodyRevision = 8;
    Receipt.Item = SubmittedRequest.Item;

    FProximaInventoryDurableTransferReceipt InvalidReceipt = Receipt;
    InvalidReceipt.Item.TransferHistory.Reset();
    DeferredCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, Receipt);
    TestEqual(TEXT("Committed receipt after source loss requires current snapshot recovery"), CompletionStatus,
        EProximaInventoryDurableTransferStatus::RetryableFailure);
    TestTrue(TEXT("Historical receipt does not mutate destination"), Destination->GetItems().IsEmpty());
    TestEqual(TEXT("Historical receipt emits no post-apply notification"), AppliedNotifications, 0);
    TestEqual(TEXT("Unapplied committed response requests recovery"), RecoveryHints, 2);
    TestTrue(TEXT("Source loss keeps the operation pending"),
        FProximaInventoryTestAccess::HasPendingOperation(Inventory, OperationId));
    DeferredCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, InvalidReceipt);
    TestEqual(TEXT("A duplicate completion cannot produce a second recovery hint"), RecoveryHints, 2);

    FGuid CapturedDestination;
    uint64 CapturedRevision = 0;
    TestTrue(TEXT("Recovery captures the owned destination and revision"),
        Inventory->CaptureLootRecoveryDestinationOnServer(CapturedDestination, CapturedRevision));
    TestTrue(TEXT("Recovery keeps the original destination"), CapturedDestination == DestinationId);
    FProximaInventoryItem OtherItem = Item;
    OtherItem.InstanceId = FGuid::NewGuid();
    OtherItem.DefinitionId = TEXT("test.ammo");
    OtherItem.Quantity = 10;
    TestTrue(TEXT("Concurrent inventory change occurs"), Destination->AddItem(OtherItem));
    FName RecoveryReason;
    TArray<FProximaInventoryItem> Snapshot{OtherItem, Receipt.Item};
    TestFalse(TEXT("A stale captured revision cannot overwrite concurrent changes"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, Snapshot, CapturedRevision, RecoveryReason));
    TestEqual(TEXT("Stale recovery leaves local contents unchanged"), Destination->GetItems().Num(), 1);
    TestTrue(TEXT("Recovery can capture the updated revision"),
        Inventory->CaptureLootRecoveryDestinationOnServer(CapturedDestination, CapturedRevision));
    TArray<FProximaInventoryItem> StaleAmmoSnapshot = Snapshot;
    StaleAmmoSnapshot[0].Quantity += 1;
    TestFalse(TEXT("A stale service ammo quantity cannot overwrite local inventory"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, StaleAmmoSnapshot, CapturedRevision, RecoveryReason));
    StaleAmmoSnapshot[0].Quantity = OtherItem.Quantity - 1;
    TestFalse(TEXT("A lower service ammo quantity cannot silently discard locally retained rounds"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, StaleAmmoSnapshot, CapturedRevision, RecoveryReason));
    TestFalse(TEXT("An exhausted service stack cannot silently remove locally retained ammo"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, {Receipt.Item}, CapturedRevision, RecoveryReason));
    FProximaInventoryItem ExhaustedLocally = OtherItem;
    ExhaustedLocally.InstanceId = FGuid::NewGuid();
    TArray<FProximaInventoryItem> SnapshotWithExtraAmmo = Snapshot;
    SnapshotWithExtraAmmo.Add(ExhaustedLocally);
    TestFalse(TEXT("Service ammo absent locally cannot be restored by loot recovery"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, SnapshotWithExtraAmmo, CapturedRevision, RecoveryReason));
    TArray<FProximaInventoryItem> AlteredAmmoProvenance = Snapshot;
    AlteredAmmoProvenance[0].TransferHistory.Add(FGuid::NewGuid());
    TestFalse(TEXT("A retained ammo stack with altered transfer provenance cannot be reconciled"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, AlteredAmmoProvenance, CapturedRevision, RecoveryReason));
    TestEqual(TEXT("Rejected ammo snapshots leave the local stack unchanged"),
        Destination->GetItems()[0].Quantity, OtherItem.Quantity);
    TestFalse(TEXT("A current snapshot missing the claimed item cannot grant the historical receipt"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, {OtherItem}, CapturedRevision, RecoveryReason));
    TestFalse(TEXT("A mismatched receipt cannot be applied through recovery"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, InvalidReceipt, Snapshot, CapturedRevision, RecoveryReason));
    FProximaInventoryDurableTransferRequest ForeignRequest = SubmittedRequest;
    ForeignRequest.ParticipantId.Value = TEXT("another-participant");
    TestFalse(TEXT("A different participant cannot use this pending operation"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            ForeignRequest, Receipt, Snapshot, CapturedRevision, RecoveryReason));
    FProximaInventoryDurableTransferRequest DifferentDestination = SubmittedRequest;
    DifferentDestination.DestinationContainerId = FGuid::NewGuid();
    TestFalse(TEXT("A different destination cannot be substituted during recovery"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            DifferentDestination, Receipt, Snapshot, CapturedRevision, RecoveryReason));
    TArray<FProximaInventoryItem> DuplicateSnapshot = Snapshot;
    DuplicateSnapshot.Add(Receipt.Item);
    TestFalse(TEXT("Duplicate item IDs in a snapshot cannot be applied"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, DuplicateSnapshot, CapturedRevision, RecoveryReason));
    TestEqual(TEXT("Rejected recovery never emits a post-apply notification"), AppliedNotifications, 0);
    TestTrue(TEXT("Exact current snapshot reconciles after the source disappears"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, Snapshot, CapturedRevision, RecoveryReason));
    TestEqual(TEXT("Verified durable receipt completes"), CompletionStatus,
        EProximaInventoryDurableTransferStatus::Committed);
    TestEqual(TEXT("Source-independent recovery retains existing items and applies one loot item"), Destination->GetItems().Num(), 2);
    TestTrue(TEXT("Applied item retains the committed operation identity"),
        Destination->GetItems().ContainsByPredicate([&](const FProximaInventoryItem& Applied)
        {
            return Applied.InstanceId == ItemId && Applied.TransferHistory.Contains(OperationId);
        }));
    TestTrue(TEXT("Post-apply notification carries the exact pending operation"), AppliedOperationId == OperationId);
    TestTrue(TEXT("Post-apply notification preserves destination binding"), AppliedDestinationId == DestinationId);
    TestEqual(TEXT("Notification fires only after item is present"), ItemsAtAppliedNotification, 2);
    TestEqual(TEXT("Exactly one post-apply notification is emitted"), AppliedNotifications, 1);
    TestTrue(TEXT("Operation is durably reconciled in local transfer state"),
        FProximaInventoryTestAccess::HasAcceptedOperation(Inventory, OperationId));
    TestFalse(TEXT("Completed operation is no longer pending"),
        FProximaInventoryTestAccess::HasPendingOperation(Inventory, OperationId));
    Inventory->GetPendingLootRecoveryOperationsOnServer(PendingOperations);
    TestTrue(TEXT("Completed operation is no longer rediscovered as pending"), PendingOperations.IsEmpty());
    TestFalse(TEXT("Snapshot replay after completion cannot grant again"),
        Inventory->ReconcileLootFromCurrentSnapshotOnServer(
            SubmittedRequest, Receipt, Snapshot, CapturedRevision, RecoveryReason));

    DeferredCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, Receipt);
    TestEqual(TEXT("Duplicate service response cannot duplicate the item"), Destination->GetItems().Num(), 2);
    TestEqual(TEXT("Duplicate response does not repeat post-apply notification"), AppliedNotifications, 1);

    AActor* NextLootActor = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Second loot source exists"), NextLootActor)) return false;
    UProximaInventoryContainerComponent* NextSource =
        TestWorld.AddComponent<UProximaInventoryContainerComponent>(NextLootActor);
    const FGuid NextSourceId = FGuid::NewGuid();
    const FGuid NextOperationId = FGuid::NewGuid();
    FProximaInventoryItem NextItem = Item;
    NextItem.InstanceId = FGuid::NewGuid();
    TestTrue(TEXT("Second source is claim-only"), FProximaInventoryTestAccess::MarkLootClaimOnly(NextSource));
    TestTrue(TEXT("Second source initializes"), NextSource->InitializeContainer(NextSourceId, RaidId, NextLootActor));
    TestTrue(TEXT("Second source stores the item"), NextSource->AddItem(NextItem));
    TestTrue(TEXT("Second source opens for participant"), FProximaInventoryTestAccess::BeginLootClaim(NextSource, Participant));
    TestTrue(TEXT("Second source registers"), Inventory->RegisterContainer(NextSource));
    TestEqual(TEXT("Second claim queues"), Inventory->RequestDurableTransferOnServer(
        NextSourceId, DestinationId, NextItem.InstanceId, NextOperationId, 2, CustodyId, 9,
        Validator, Validator, CompletionHandler, RequestReason, StateVersion),
        EProximaInventoryDurableTransferRequestResult::Queued);
    FProximaInventoryDurableTransferReceipt NextReceipt;
    NextReceipt.OperationId = NextOperationId;
    NextReceipt.LootCustodyId = CustodyId;
    NextReceipt.SourceContainerId = NextSourceId;
    NextReceipt.DestinationContainerId = DestinationId;
    NextReceipt.CommittedCustodyRevision = 10;
    NextReceipt.Item = SubmittedRequest.Item;
    DeferredCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, NextReceipt);
    TestEqual(TEXT("Direct committed receipt applies once"), Destination->GetItems().Num(), 3);
    TestTrue(TEXT("Direct commit removes the original source item"), NextSource->GetItems().IsEmpty());
    TestEqual(TEXT("Direct commit emits one more post-apply notification"), AppliedNotifications, 2);
    DeferredCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, NextReceipt);
    TestEqual(TEXT("Repeated direct callback is harmless"), Destination->GetItems().Num(), 3);
    TestEqual(TEXT("Repeated direct callback does not re-emit"), AppliedNotifications, 2);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryContentHardeningTest,
    "Proxima.Inventory.Content.BatchEndPlayOverflow",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryContentHardeningTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize the inventory test world."));
        return false;
    }

    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    if (!Participant)
    {
        AddError(TEXT("Could not spawn inventory test actor."));
        return false;
    }
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Pouch = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    const FGuid RaidId = FGuid::NewGuid();
    TestTrue(TEXT("Inventory initializes"), Inventory->InitializeInventory(RaidId));
    TestTrue(TEXT("Pack initializes"), Pack->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Pouch initializes"), Pouch->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Pack registers"), Inventory->RegisterContainer(Pack));
    TestTrue(TEXT("Pouch registers"), Inventory->RegisterContainer(Pouch));

    auto MakeAmmo = [&RaidId](const int32 Quantity)
    {
        FProximaInventoryItem Item;
        Item.InstanceId = FGuid::NewGuid();
        Item.DefinitionId = TEXT("test.ammo");
        Item.Quantity = Quantity;
        Item.RaidInstanceId = RaidId;
        return Item;
    };
    TestTrue(TEXT("Pack takes first stack"), Pack->AddItem(MakeAmmo(1)));
    TestTrue(TEXT("Pack takes second stack"), Pack->AddItem(MakeAmmo(1)));
    TestTrue(TEXT("Pouch takes a stack"), Pouch->AddItem(MakeAmmo(1)));

    // Batched commit: listeners stay quiet until the caller finishes, then see the committed state once.
    int32 PackNotifications = 0;
    int32 PackItemsSeen = -1;
    Pack->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent* Container, uint64)
    {
        ++PackNotifications;
        PackItemsSeen = Container->GetItems().Num();
    });
    int32 Reserved = 0;
    int32 Committed = 0;
    const FGuid Operation = FGuid::NewGuid();
    TestTrue(TEXT("Ammo reserves"), Inventory->ReserveAmmo(TEXT("test.ammo"), 2, Operation, Reserved));
    const int32 NotificationsBefore = PackNotifications;
    {
        FProximaInventoryNotificationBatch Batch(Inventory);
        TestTrue(TEXT("Ammo commits in batch"), Inventory->CommitAmmoReservation(Operation, Committed));
        TestEqual(TEXT("No notification inside the batch"), PackNotifications, NotificationsBefore);
    }
    TestEqual(TEXT("Notification fires once when the batch ends"), PackNotifications, NotificationsBefore + 1);
    TestEqual(TEXT("Listener sees the fully committed state"), PackItemsSeen, 0);
    TestEqual(TEXT("Both stacks cost a single revision"), Pack->GetContentRevision(), static_cast<uint64>(3));

    // Listener destroying its own container mid-broadcast must not run into a cleared or freed delegate.
    UProximaInventoryContainerComponent* Doomed = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    TestTrue(TEXT("Doomed initializes"), Doomed->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TSharedRef<int32> Token = MakeShared<int32>(7);
    int32 DoomedNotifications = 0;
    Doomed->OnContentChanged().AddLambda([&DoomedNotifications, Token](UProximaInventoryContainerComponent* Container, uint64)
    {
        ++DoomedNotifications;
        Container->DestroyComponent();
        DoomedNotifications += *Token - 7;
    });
    TestTrue(TEXT("Doomed accepts an item"), Doomed->AddItem(MakeAmmo(1)));
    TestEqual(TEXT("Destroying listener ran exactly once"), DoomedNotifications, 1);

    // Overflow: one revision per container per commit, preflighted so nothing is partially consumed.
    UProximaInventoryContainerComponent* Edge = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Full = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    TestTrue(TEXT("Edge initializes"), Edge->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Full initializes"), Full->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Edge registers"), Inventory->RegisterContainer(Edge));
    TestTrue(TEXT("Full registers"), Inventory->RegisterContainer(Full));
    TestTrue(TEXT("Edge first stack"), Edge->AddItem(MakeAmmo(1)));
    TestTrue(TEXT("Edge second stack"), Edge->AddItem(MakeAmmo(1)));
    TestTrue(TEXT("Full stack"), Full->AddItem(MakeAmmo(5)));
    FProximaInventoryTestAccess::SetRevision(Edge, MAX_uint64 - 1);
    FProximaInventoryTestAccess::SetRevision(Full, MAX_uint64);
    FProximaInventoryTestAccess::SetRevision(Pouch, MAX_uint64);
    TestFalse(TEXT("Exhausted container refuses additions"), Full->AddItem(MakeAmmo(1)));

    const FGuid EdgeOperation = FGuid::NewGuid();
    TestTrue(TEXT("Reservation skips exhausted containers"), Inventory->ReserveAmmo(TEXT("test.ammo"), 7, EdgeOperation, Reserved));
    TestEqual(TEXT("Only the Edge stacks are reservable"), Reserved, 2);
    TestTrue(TEXT("Commit consumes both Edge stacks"), Inventory->CommitAmmoReservation(EdgeOperation, Committed));
    TestEqual(TEXT("Edge stacks fully consumed"), Edge->GetItems().Num(), 0);
    TestEqual(TEXT("Edge used exactly one revision"), Edge->GetContentRevision(), MAX_uint64);
    TestEqual(TEXT("Exhausted container untouched"), Full->GetItems().Num(), 1);
    TestEqual(TEXT("Exhausted container stack intact"), Full->GetItems()[0].Quantity, 5);

    // Result callbacks may destroy the inventory: the flush must already have delivered the notification.
    UProximaInventoryComponent* ShortLived = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Live = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    TestTrue(TEXT("ShortLived initializes"), ShortLived->InitializeInventory(RaidId));
    TestTrue(TEXT("Live initializes"), Live->InitializeContainer(FGuid::NewGuid(), RaidId, Participant));
    TestTrue(TEXT("Live registers"), ShortLived->RegisterContainer(Live));
    TestTrue(TEXT("Live takes ammo"), Live->AddItem(MakeAmmo(1)));
    int32 LiveNotifications = 0;
    Live->OnContentChanged().AddLambda([&LiveNotifications](UProximaInventoryContainerComponent*, uint64)
    {
        ++LiveNotifications;
    });
    const FGuid LiveOperation = FGuid::NewGuid();
    TestTrue(TEXT("Live ammo reserves"), ShortLived->ReserveAmmo(TEXT("test.ammo"), 1, LiveOperation, Reserved));
    const int32 LiveBefore = LiveNotifications;
    {
        FProximaInventoryNotificationBatch Outer(ShortLived);
        {
            FProximaInventoryNotificationBatch Batch(ShortLived);
            TestTrue(TEXT("Live ammo commits"), ShortLived->CommitAmmoReservation(LiveOperation, Committed));
            TestEqual(TEXT("Held inside the batch"), LiveNotifications, LiveBefore);
            Batch.Flush();
            TestEqual(TEXT("Inner flush of a nested batch still holds"), LiveNotifications, LiveBefore);
        }
        ShortLived->DestroyComponent();
        TestEqual(TEXT("Still held until the outermost batch ends"), LiveNotifications, LiveBefore);
    }
    TestEqual(TEXT("Outer batch delivers once even after the inventory died"), LiveNotifications, LiveBefore + 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryAmmoProjectionTest,
    "Proxima.Inventory.Ammo.FencedProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryAmmoProjectionTest::RunTest(const FString& Parameters)
{
    using namespace ProximaWeaponAmmoAuthority;
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Participant = TestWorld.World->SpawnActor<AActor>();
    if (!Participant) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    UProximaInventoryContainerComponent* Pouch = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Participant);
    const FGuid Raid = FGuid::NewGuid();
    const FGuid Operation = FGuid::NewGuid();
    const FGuid Weapon = FGuid::NewGuid();
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("participant");
    TestTrue(TEXT("Initialize inventory"), Inventory->InitializeInventory(Raid));
    TestTrue(TEXT("Bind participant"), Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId));
    TestTrue(TEXT("Initialize pack"), Pack->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Initialize pouch"), Pouch->InitializeContainer(FGuid::NewGuid(), Raid, Participant));
    TestTrue(TEXT("Register pack"), Inventory->RegisterContainer(Pack));
    TestTrue(TEXT("Register pouch"), Inventory->RegisterContainer(Pouch));
    TestTrue(TEXT("Assign destination"), Inventory->AssignPrimaryDestination(Pack));
    auto MakeItem = [&Raid](FGuid Id, FName Definition, int32 Quantity)
    {
        FProximaInventoryItem Item;
        Item.InstanceId = Id;
        Item.DefinitionId = Definition;
        Item.Quantity = Quantity;
        Item.RaidInstanceId = Raid;
        Item.ProvenanceSource = TEXT("test");
        return Item;
    };
    const FProximaInventoryItem Gun = MakeItem(Weapon, TEXT("test.weapon"), 1);
    const FProximaInventoryItem First = MakeItem(FGuid::NewGuid(), TEXT("test.ammo"), 2);
    const FProximaInventoryItem Second = MakeItem(FGuid::NewGuid(), TEXT("test.ammo"), 5);
    TestTrue(TEXT("Add weapon"), Pack->AddItem(Gun));
    TestTrue(TEXT("Add first stack"), Pack->AddItem(First));
    TestTrue(TEXT("Add second stack"), Pouch->AddItem(Second));
    auto IdText = [](const FGuid& Id) { return Id.ToString(EGuidFormats::DigitsLower); };
    FSnapshot Before;
    Before.RaidId = TEXT("raid");
    Before.RaidInstanceId = IdText(Raid);
    Before.ParticipantId = ParticipantId.Value;
    Before.AccountId = TEXT("account");
    Before.CharacterId = TEXT("character");
    Before.LeaseEpoch = 3;
    Before.CustodyRevision = 10;
    Before.Digest = TEXT("before");
    Before.Items.Add({ IdText(Weapon), TEXT("test.weapon"), 1 });
    Before.Items.Add({ IdText(First.InstanceId), TEXT("test.ammo"), 2 });
    Before.Items.Add({ IdText(Second.InstanceId), TEXT("test.ammo"), 5 });
    Before.Magazines.Add({ IdText(Weapon), TEXT("test.ammo"), 10, 1, 8 });
    FSnapshot After = Before;
    After.CustodyRevision = 11;
    After.Digest = TEXT("after");
    After.PendingProjectionOperationIds.Add(IdText(Operation));
    After.Items.RemoveAt(1);
    After.Items[1].Quantity = 4;
    After.Magazines[0].LoadedRounds = 4;
    After.Magazines[0].Revision = 9;
    TArray<FProximaInventoryItem> Preimage;
    FName Reason;
    TestTrue(TEXT("Fence acquired"), Inventory->BeginInventoryMutationFenceOnServer(Operation, Preimage, Reason));
    const TArray<uint8> RequestBytes = { 1, 2, 3 };
    TestTrue(TEXT("Request bound"), Inventory->BindInventoryMutationFenceRequestOnServer(Operation, RequestBytes));
    TestFalse(TEXT("Unsubmitted projection refused"),
        Inventory->PrepareAmmoProjectionOnServer(Operation, Before, After, Weapon, Reason));
    TestTrue(TEXT("Fence marked submitted"), Inventory->MarkInventoryMutationFenceSubmittedOnServer(Operation));
    EProximaInventoryAmmoProjectionPhase Phase = EProximaInventoryAmmoProjectionPhase::Prepared;
    TestFalse(TEXT("Unprepared operation has no projection phase"),
        Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
    TestTrue(TEXT("Unavailable phase is explicit"), Phase == EProximaInventoryAmmoProjectionPhase::Unavailable);
    FSnapshot Bad = After;
    Bad.ParticipantId = TEXT("other");
    TestFalse(TEXT("Participant mismatch refused"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, Bad, Weapon, Reason));
    Bad = After;
    Bad.CustodyRevision = Before.CustodyRevision;
    TestFalse(TEXT("Stale custody refused"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, Bad, Weapon, Reason));
    Bad = After;
    Bad.Magazines[0].Revision = Before.Magazines[0].Revision;
    TestFalse(TEXT("Stale magazine refused"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, Bad, Weapon, Reason));
    Bad = After;
    Bad.Items[1].Quantity = 5;
    TestFalse(TEXT("Nonconserving debit refused"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, Bad, Weapon, Reason));
    TestEqual(TEXT("Refusals do not change pack"), Pack->GetItems().Num(), 2);
    TestEqual(TEXT("Refusals do not change pouch"), Pouch->GetItems()[0].Quantity, 5);
    TestTrue(TEXT("Prepare exact projection"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, After, Weapon, Reason));
    TestTrue(TEXT("Exact prepare retry succeeds"),
        Inventory->PrepareAmmoProjectionOnServer(Operation, Before, After, Weapon, Reason));
    Bad = After;
    Bad.Digest = TEXT("different");
    TestFalse(TEXT("Conflicting prepare retry fails"),
        Inventory->PrepareAmmoProjectionOnServer(Operation, Before, Bad, Weapon, Reason));
    TestTrue(TEXT("Prepared phase is recoverable while fenced"),
        Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
    TestTrue(TEXT("Phase is prepared"), Phase == EProximaInventoryAmmoProjectionPhase::Prepared);
    FProximaInventoryJointAmmoView JointView;
    JointView.OperationId = Operation;
    JointView.Items.Add(Gun);
    TestFalse(TEXT("Missing weapon cannot produce joint view"),
        Inventory->ReadCoherentAmmoProjectionOnServer(Operation, After, nullptr, JointView, Reason));
    TestFalse(TEXT("Failed joint view clears identity"), JointView.OperationId.IsValid());
    TestTrue(TEXT("Failed joint view clears items"), JointView.Items.IsEmpty());
    TestEqual(TEXT("Prepare does not mutate"), Pouch->GetItems()[0].Quantity, 5);
    TArray<FProximaInventoryItem> AppliedItems;
    TestFalse(TEXT("Prepared projection has no applied postimage"),
        Inventory->CopyAppliedAmmoProjectionItemsOnServer(Operation, AppliedItems, Reason));
    ++Pack->MaxItemSlots;
    TestFalse(TEXT("Changed container metadata fences commit"), Inventory->CommitAmmoProjectionOnServer(Operation, Reason));
    --Pack->MaxItemSlots;
    int32 Notifications = 0;
    Pack->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent*, uint64)
    {
        ++Notifications;
        TestEqual(TEXT("Listener observes both containers committed"), Pouch->GetItems()[0].Quantity, 4);
    });
    const uint64 Revision = Pack->GetContentRevision();
    {
        FProximaInventoryNotificationBatch Batch(Inventory);
        TestFalse(TEXT("Wrong operation cannot commit"), Inventory->CommitAmmoProjectionOnServer(FGuid::NewGuid(), Reason));
        TestTrue(TEXT("Projection committed"), Inventory->CommitAmmoProjectionOnServer(Operation, Reason));
        TestEqual(TEXT("Notifications held"), Notifications, 0);
        TestEqual(TEXT("First stack removed"), Pack->GetItems().Num(), 1);
        TestEqual(TEXT("Second stack debited"), Pouch->GetItems()[0].Quantity, 4);
        TestTrue(TEXT("Applied phase is recoverable while fenced"),
            Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
        TestTrue(TEXT("Phase is applied"), Phase == EProximaInventoryAmmoProjectionPhase::Applied);
        ++Pouch->MaxItemSlots;
        TestFalse(TEXT("Damaged fence cannot report a recovery phase"),
            Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
        TestFalse(TEXT("Changed checkpoint cannot be read as applied"),
            Inventory->CopyAppliedAmmoProjectionItemsOnServer(Operation, AppliedItems, Reason));
        --Pouch->MaxItemSlots;
        TestFalse(TEXT("Wrong operation cannot inspect the postimage"),
            Inventory->CopyAppliedAmmoProjectionItemsOnServer(FGuid::NewGuid(), AppliedItems, Reason));
        TestTrue(TEXT("Applied postimage is available while fenced"),
            Inventory->CopyAppliedAmmoProjectionItemsOnServer(Operation, AppliedItems, Reason));
        TestEqual(TEXT("Applied postimage excludes consumed stack"), AppliedItems.Num(), 2);
        const FProximaInventoryItem* AppliedSecond = AppliedItems.FindByPredicate([&](const FProximaInventoryItem& Item)
        {
            return Item.InstanceId == Second.InstanceId;
        });
        if (TestNotNull(TEXT("Applied postimage contains second stack"), AppliedSecond))
        {
            TestEqual(TEXT("Applied postimage contains debited quantity"), AppliedSecond->Quantity, 4);
        }
        TArray<FProximaInventoryItem> RetriedPreimage;
        TestTrue(TEXT("Fence retry returns original preimage"),
            Inventory->BeginInventoryMutationFenceOnServer(Operation, RetriedPreimage, Reason));
        TestEqual(TEXT("Original preimage retains removed stack"), RetriedPreimage.Num(), 3);
        const FProximaInventoryItem* OriginalSecond = RetriedPreimage.FindByPredicate([&](const FProximaInventoryItem& Item)
        {
            return Item.InstanceId == Second.InstanceId;
        });
        if (TestNotNull(TEXT("Original preimage retains second stack"), OriginalSecond))
        {
            TestEqual(TEXT("Original quantity is not replaced by postimage"), OriginalSecond->Quantity, 5);
        }
        TestTrue(TEXT("Commit replay succeeds"), Inventory->CommitAmmoProjectionOnServer(Operation, Reason));
        TestEqual(TEXT("Replay does not mutate"), Pack->GetContentRevision(), Revision + 1);
    }
    TestEqual(TEXT("Notification delivered once"), Notifications, 1);
    Pack->OnContentChanged().Clear();
    TestTrue(TEXT("Rollback restores inventory"), Inventory->RollbackAmmoProjectionOnServer(Operation, Reason));
    TestTrue(TEXT("Rolled back phase is recoverable while fenced"),
        Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
    TestTrue(TEXT("Phase is rolled back"), Phase == EProximaInventoryAmmoProjectionPhase::RolledBack);
    TestFalse(TEXT("Rolled back projection has no applied postimage"),
        Inventory->CopyAppliedAmmoProjectionItemsOnServer(Operation, AppliedItems, Reason));
    TestEqual(TEXT("Failed postimage read clears output"), AppliedItems.Num(), 0);
    TestEqual(TEXT("Restored stack"), Pack->GetItems().Num(), 2);
    TestEqual(TEXT("Restored quantity"), Pouch->GetItems()[0].Quantity, 5);
    TestTrue(TEXT("Rollback replay succeeds"), Inventory->RollbackAmmoProjectionOnServer(Operation, Reason));
    TestFalse(TEXT("Rolled back projection cannot be recommitted"), Inventory->CommitAmmoProjectionOnServer(Operation, Reason));
    TestTrue(TEXT("Submitted fence remains held"), Inventory->HasInventoryMutationFenceOnServer());
    TestFalse(TEXT("Submitted fence cannot be cancelled"), Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(Operation));
    Inventory->DestroyComponent();
    TestFalse(TEXT("Destroyed component cannot report a recoverable phase"),
        Inventory->InspectAmmoProjectionPhaseOnServer(Operation, Phase, Reason));
    TestTrue(TEXT("Destroyed component yields unavailable phase"), Phase == EProximaInventoryAmmoProjectionPhase::Unavailable);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryAmmoFireProjectionTest,
    "Proxima.Inventory.Ammo.FireProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryAmmoFireProjectionTest::RunTest(const FString& Parameters)
{
    using namespace ProximaWeaponAmmoAuthority;
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Owner = TestWorld.World->SpawnActor<AActor>();
    if (!Owner) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Owner);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Owner);
    const FGuid Raid = FGuid::NewGuid(), Weapon = FGuid::NewGuid(), Operation = FGuid::NewGuid();
    FProximaParticipantId Participant;
    Participant.Value = TEXT("participant");
    TestTrue(TEXT("Initialize"), Inventory->InitializeInventory(Raid));
    TestTrue(TEXT("Participant bound"), Inventory->SetAuthenticatedParticipantIdOnServer(Participant));
    TestTrue(TEXT("Pack initialized"), Pack->InitializeContainer(FGuid::NewGuid(), Raid, Owner));
    TestTrue(TEXT("Pack registered"), Inventory->RegisterContainer(Pack));
    TestTrue(TEXT("Destination set"), Inventory->AssignPrimaryDestination(Pack));
    FProximaInventoryItem Item;
    Item.InstanceId = Weapon;
    Item.DefinitionId = TEXT("test.weapon");
    Item.Quantity = 1;
    Item.RaidInstanceId = Raid;
    Item.ProvenanceSource = TEXT("test");
    TestTrue(TEXT("Weapon carried"), Pack->AddItem(Item));
    auto Text = [](const FGuid& Id) { return Id.ToString(EGuidFormats::DigitsLower); };
    FSnapshot Before;
    Before.RaidId = TEXT("raid");
    Before.RaidInstanceId = Text(Raid);
    Before.ParticipantId = Participant.Value;
    Before.AccountId = TEXT("account");
    Before.CharacterId = TEXT("character");
    Before.LeaseEpoch = 1;
    Before.CustodyRevision = 0;
    Before.Digest = TEXT("before");
    Before.Items.Add({ Text(Weapon), TEXT("test.weapon"), 1 });
    Before.Magazines.Add({ Text(Weapon), TEXT("test.ammo"), 10, 2, 1 });
    FSnapshot After = Before;
    After.CustodyRevision = 1;
    After.Digest = TEXT("after");
    After.Magazines[0].LoadedRounds = 1;
    After.Magazines[0].Revision = 2;
    After.PendingProjectionOperationIds.Add(Text(Operation));
    TArray<FProximaInventoryItem> Preimage;
    FName Reason;
    TestTrue(TEXT("Fence"), Inventory->BeginInventoryMutationFenceOnServer(Operation, Preimage, Reason));
    TestTrue(TEXT("Bind bytes"), Inventory->BindInventoryMutationFenceRequestOnServer(Operation, TArray<uint8>{ 1 }));
    TestTrue(TEXT("Mark submitted"), Inventory->MarkInventoryMutationFenceSubmittedOnServer(Operation));
    TestFalse(TEXT("Fire without pending effect refused"),
        Inventory->PrepareAmmoProjectionOnServer(Operation, Before, After, Weapon, Reason));
    After.PendingEffectOperationIds.Add(Text(Operation));
    FSnapshot Mismatch = Before;
    Mismatch.Items[0].Quantity = 2;
    TestFalse(TEXT("Local preimage mismatch refused"),
        Inventory->PrepareAmmoProjectionOnServer(Operation, Mismatch, After, Weapon, Reason));
    TestTrue(TEXT("Fire inventory prepared"), Inventory->PrepareAmmoProjectionOnServer(Operation, Before, After, Weapon, Reason));
    const uint64 Revision = Pack->GetContentRevision();
    TestTrue(TEXT("Unchanged inventory postimage verified"), Inventory->CommitAmmoProjectionOnServer(Operation, Reason));
    TestEqual(TEXT("No invented inventory mutation"), Pack->GetContentRevision(), Revision);
    TestTrue(TEXT("Fire rollback"), Inventory->RollbackAmmoProjectionOnServer(Operation, Reason));
    TestEqual(TEXT("Rollback also leaves item unchanged"), Pack->GetItems()[0].Quantity, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryMedicalReservationTest,
    "Proxima.Inventory.Medical.ReservationAndReceipt",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryMedicalReservationTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Owner = TestWorld.World->SpawnActor<AActor>();
    if (!Owner) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Owner);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Owner);
    const FGuid Raid = FGuid::NewGuid();
    FProximaParticipantId Participant;
    Participant.Value = TEXT("participant");
    TestTrue(TEXT("Inventory initialized"), Inventory->InitializeInventory(Raid));
    TestTrue(TEXT("Participant bound"), Inventory->SetAuthenticatedParticipantIdOnServer(Participant));
    TestTrue(TEXT("Container initialized"), Pack->InitializeContainer(FGuid::NewGuid(), Raid, Owner));
    TestTrue(TEXT("Container registered"), Inventory->RegisterContainer(Pack));
    TestTrue(TEXT("Destination assigned"), Inventory->AssignPrimaryDestination(Pack));
    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.medical");
    Item.Quantity = 2;
    Item.RaidInstanceId = Raid;
    Item.ProvenanceSource = TEXT("test");
    TestTrue(TEXT("Item added"), Pack->AddItem(Item));
    FProximaInventoryMedicalOperation Operation;
    Operation.ActionId = FGuid::NewGuid();
    Operation.ReservationId = FGuid::NewGuid();
    Operation.RaidId = TEXT("raid");
    Operation.RaidInstanceId = Raid;
    Operation.ParticipantId = Participant.Value;
    Operation.AccountId = TEXT("account");
    Operation.CharacterId = TEXT("character");
    Operation.ItemInstanceId = Item.InstanceId;
    Operation.ItemDefinitionId = Item.DefinitionId;
    Operation.EffectDefinitionId = TEXT("test.recovery");
    Operation.EffectVersion = TEXT("v1");
    Operation.HealthRecovery = 20.0f;
    Operation.DurationSeconds = 2.0f;
    Operation.ExpectedItemQuantity = 2;
    Operation.LeaseEpoch = 5;
    Operation.ExpectedCustodyRevision = 10;
    Operation.BeforeSnapshotDigest = FString::ChrN(64, TEXT('a'));
    FName Reason;
    TestFalse(TEXT("No authority means no reservation"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    bool bServiceVerified = false;
    int32 Verifications = 0;
    TestTrue(TEXT("Trusted verifier installed"), Inventory->SetMedicalReceiptVerifierOnServer(
        FProximaInventoryMedicalReceiptVerifier::CreateLambda(
            [&](const FProximaInventoryMedicalReceipt&, const TArray<uint8>& RequestBytes)
            {
                ++Verifications;
                return bServiceVerified && RequestBytes == TArray<uint8>{ 7, 8, 9 };
            })));
    FProximaInventoryMedicalOperation Wrong = Operation;
    Wrong.ParticipantId = TEXT("other");
    TestFalse(TEXT("Wrong participant refused"), Inventory->ReserveMedicalItemOnServer(Wrong, Reason));
    Wrong = Operation;
    Wrong.ExpectedItemQuantity = 1;
    TestFalse(TEXT("Wrong item preimage refused"), Inventory->ReserveMedicalItemOnServer(Wrong, Reason));
    TestTrue(TEXT("Item reserved"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    TestTrue(TEXT("Exact reservation replay"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    Wrong = Operation;
    Wrong.EffectVersion = TEXT("v2");
    TestFalse(TEXT("Conflicting effect rejected"), Inventory->IsMedicalReservationCurrentOnServer(Wrong));
    TestTrue(TEXT("Unsubmitted reservation cancelled"), Inventory->CancelUnsubmittedMedicalReservationOnServer(Operation, Reason));
    TestTrue(TEXT("Cancellation replay"), Inventory->CancelUnsubmittedMedicalReservationOnServer(Operation, Reason));
    TestFalse(TEXT("Cancelled identifiers cannot be reused"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    Operation.ActionId = FGuid::NewGuid();
    Operation.ReservationId = FGuid::NewGuid();
    TestTrue(TEXT("New action can reserve"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    FProximaInventoryMedicalReceipt Receipt;
    Receipt.Operation = Operation;
    Receipt.ReceiptId = FGuid::NewGuid();
    Receipt.CommittedCustodyRevision = 11;
    Receipt.RemainingItemQuantity = 1;
    Receipt.PayloadDigest = FString::ChrN(64, TEXT('b'));
    Receipt.AfterSnapshotDigest = FString::ChrN(64, TEXT('c'));
    TestFalse(TEXT("Unsubmitted receipt refused"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    const TArray<uint8> Bytes = { 7, 8, 9 };
    TestTrue(TEXT("Submission records bytes"), Inventory->MarkMedicalConsumptionSubmittedOnServer(Operation, Bytes, Reason));
    TestTrue(TEXT("Exact submission replay"), Inventory->MarkMedicalConsumptionSubmittedOnServer(Operation, Bytes, Reason));
    TestFalse(TEXT("Different submitted bytes refused"),
        Inventory->MarkMedicalConsumptionSubmittedOnServer(Operation, TArray<uint8>{ 7, 8 }, Reason));
    TestFalse(TEXT("Submitted reservation cannot cancel"), Inventory->CancelUnsubmittedMedicalReservationOnServer(Operation, Reason));
    FProximaInventoryMedicalReceipt Bad = Receipt;
    Bad.CommittedCustodyRevision = 10;
    TestFalse(TEXT("Stale receipt refused"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Bad, Reason));
    TestFalse(TEXT("Unverified service receipt refused"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    TestEqual(TEXT("No consumption on failures"), Pack->GetItems()[0].Quantity, 2);
    bServiceVerified = true;
    ++Pack->MaxItemSlots;
    TestFalse(TEXT("Changed fenced container refuses receipt"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    --Pack->MaxItemSlots;
    int32 Notifications = 0;
    bool bVisibleDuringCommit = true;
    Pack->OnContentChanged().AddLambda([&](UProximaInventoryContainerComponent*, uint64)
    {
        ++Notifications;
        bVisibleDuringCommit = Inventory->IsMedicalConsumptionReceiptCurrentOnServer(Receipt);
    });
    const uint64 Revision = Pack->GetContentRevision();
    TestTrue(TEXT("Verified receipt consumes one item"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    TestEqual(TEXT("Quantity decremented"), Pack->GetItems()[0].Quantity, 1);
    TArray<FProximaInventoryItem> OriginalPreimage;
    TestTrue(TEXT("Medical fence retry returns original preimage"),
        Inventory->BeginInventoryMutationFenceOnServer(Operation.ReservationId, OriginalPreimage, Reason));
    if (TestEqual(TEXT("Medical preimage has the original stack"), OriginalPreimage.Num(), 1))
    {
        TestEqual(TEXT("Medical preimage retains original quantity"), OriginalPreimage[0].Quantity, 2);
    }
    TestEqual(TEXT("Provenance preserved"), Pack->GetItems()[0].ProvenanceSource, Item.ProvenanceSource);
    TestEqual(TEXT("One notification"), Notifications, 1);
    TestFalse(TEXT("Verifier cannot observe success during commit callbacks"), bVisibleDuringCommit);
    TestTrue(TEXT("Exact receipt now verifies"), Inventory->IsMedicalConsumptionReceiptCurrentOnServer(Receipt));
    TestTrue(TEXT("Receipt replay does not consume twice"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    TestEqual(TEXT("One content revision"), Pack->GetContentRevision(), Revision + 1);
    TestEqual(TEXT("One notification on replay"), Notifications, 1);
    Bad = Receipt;
    Bad.ReceiptId = FGuid::NewGuid();
    TestFalse(TEXT("Conflicting receipt refused"), Inventory->IsMedicalConsumptionReceiptCurrentOnServer(Bad));
    bServiceVerified = false;
    TestFalse(TEXT("Lost lease or authority closes verification"), Inventory->IsMedicalConsumptionReceiptCurrentOnServer(Receipt));
    TestTrue(TEXT("Submitted fence remains held"), Inventory->HasInventoryMutationFenceOnServer());
    TestFalse(TEXT("Generic fence cancellation remains blocked"), Inventory->CancelUnsubmittedInventoryMutationFenceOnServer(Operation.ReservationId));
    TestTrue(TEXT("Verifier actually called"), Verifications >= 3);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FProximaInventoryMedicalLastUnitTest,
    "Proxima.Inventory.Medical.LastUnit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryMedicalLastUnitTest::RunTest(const FString& Parameters)
{
    FInventoryTransferTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AActor* Owner = TestWorld.World->SpawnActor<AActor>();
    if (!Owner) return false;
    UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Owner);
    UProximaInventoryContainerComponent* Pack = TestWorld.AddComponent<UProximaInventoryContainerComponent>(Owner);
    const FGuid Raid = FGuid::NewGuid();
    FProximaParticipantId Participant;
    Participant.Value = TEXT("participant");
    TestTrue(TEXT("Initialize"), Inventory->InitializeInventory(Raid));
    TestTrue(TEXT("Bind participant"), Inventory->SetAuthenticatedParticipantIdOnServer(Participant));
    TestTrue(TEXT("Initialize container"), Pack->InitializeContainer(FGuid::NewGuid(), Raid, Owner));
    TestTrue(TEXT("Register container"), Inventory->RegisterContainer(Pack));
    TestTrue(TEXT("Set destination"), Inventory->AssignPrimaryDestination(Pack));
    FProximaInventoryItem Item;
    Item.InstanceId = FGuid::NewGuid();
    Item.DefinitionId = TEXT("test.medical");
    Item.Quantity = 1;
    Item.RaidInstanceId = Raid;
    Item.ProvenanceSource = TEXT("test");
    TestTrue(TEXT("Add last unit"), Pack->AddItem(Item));
    FProximaInventoryMedicalOperation Operation;
    Operation.ActionId = FGuid::NewGuid();
    Operation.ReservationId = FGuid::NewGuid();
    Operation.RaidId = TEXT("raid");
    Operation.RaidInstanceId = Raid;
    Operation.ParticipantId = Participant.Value;
    Operation.AccountId = TEXT("account");
    Operation.CharacterId = TEXT("character");
    Operation.ItemInstanceId = Item.InstanceId;
    Operation.ItemDefinitionId = Item.DefinitionId;
    Operation.EffectDefinitionId = TEXT("test.recovery");
    Operation.EffectVersion = TEXT("v1");
    Operation.HealthRecovery = 1.0f;
    Operation.ExpectedItemQuantity = 1;
    Operation.LeaseEpoch = 1;
    Operation.BeforeSnapshotDigest = FString::ChrN(64, TEXT('a'));
    FProximaInventoryMedicalReceipt Receipt;
    Receipt.Operation = Operation;
    Receipt.ReceiptId = FGuid::NewGuid();
    Receipt.CommittedCustodyRevision = 1;
    Receipt.RemainingItemQuantity = 0;
    Receipt.PayloadDigest = FString::ChrN(64, TEXT('b'));
    Receipt.AfterSnapshotDigest = FString::ChrN(64, TEXT('c'));
    TestTrue(TEXT("Install fixture verifier"), Inventory->SetMedicalReceiptVerifierOnServer(
        FProximaInventoryMedicalReceiptVerifier::CreateLambda(
            [&Receipt](const FProximaInventoryMedicalReceipt& Candidate, const TArray<uint8>& Bytes)
            { return Candidate == Receipt && Bytes == TArray<uint8>{ 1 }; })));
    FName Reason;
    TestTrue(TEXT("Reserve"), Inventory->ReserveMedicalItemOnServer(Operation, Reason));
    TestTrue(TEXT("Mark submitted"), Inventory->MarkMedicalConsumptionSubmittedOnServer(Operation, TArray<uint8>{ 1 }, Reason));
    TestTrue(TEXT("Apply"), Inventory->ApplyMedicalConsumptionReceiptOnServer(Receipt, Reason));
    TestEqual(TEXT("Empty stack removed"), Pack->GetItems().Num(), 0);
    TestTrue(TEXT("Replay verifies removed postimage"), Inventory->IsMedicalConsumptionReceiptCurrentOnServer(Receipt));
    return true;
}

#endif

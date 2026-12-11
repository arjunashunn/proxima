#if WITH_DEV_AUTOMATION_TESTS

#include "Inventory/ProximaInventoryComponent.h"

#include "Engine/URL.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

namespace
{
    struct FInventoryTransferTestWorld
    {
        UWorld* World = nullptr;

        bool Initialize()
        {
            World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaInventoryTransferTestWorld"));
            if (!World)
            {
                return false;
            }
            World->InitializeNewWorld(UWorld::InitializationValues()
                .AllowAudioPlayback(false)
                .RequiresHitProxies(false)
                .CreatePhysicsScene(false)
                .CreateNavigation(false)
                .CreateAISystem(false)
                .ShouldSimulatePhysics(false)
                .SetTransactional(false));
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

    UProximaInventoryComponent* UnownedInventory = NewObject<UProximaInventoryComponent>();
    TestFalse(TEXT("Unowned component cannot transfer"),
        UnownedInventory->TransferItemOnServer(SourceId, DestinationId, Item.InstanceId, FGuid::NewGuid(), 0, Reason, Version));
    TestEqual(TEXT("Authority failure reason"), Reason, FName(TEXT("NotAuthority")));
    return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Loot/ProximaLootSource.h"

#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

namespace
{
	struct FLootTestWorld
	{
		UWorld* World = nullptr;

		bool Initialize()
		{
			World = ProximaAutomation::CreateTestWorld(TEXT("ProximaLootClaimTestWorld"), UWorld::InitializationValues()
				.AllowAudioPlayback(false)
				.RequiresHitProxies(false)
				.CreatePhysicsScene(true)
				.CreateNavigation(false)
				.CreateAISystem(false)
				.ShouldSimulatePhysics(false)
				.SetTransactional(false));
			if (!World)
			{
				return false;
			}
			World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
			World->SetGameMode(FURL());
			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			return true;
		}

		template<typename T>
		T* AddComponent(AActor* Owner)
		{
			T* Component = NewObject<T>(Owner);
			Owner->AddInstanceComponent(Component);
			Component->RegisterComponent();
			return Component;
		}

		~FLootTestWorld()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}
	};

	struct FLootParticipant
	{
		APlayerController* Controller = nullptr;
		APawn* Pawn = nullptr;
		UProximaExtractionComponent* Extraction = nullptr;
		UProximaInventoryComponent* Inventory = nullptr;
		UProximaInteractionComponent* Interaction = nullptr;
		UProximaInventoryContainerComponent* Destination = nullptr;
	};

	FLootParticipant SpawnLootParticipant(FLootTestWorld& TestWorld, int32 PlayerId, const FGuid& RaidId)
	{
		FLootParticipant P;
		P.Controller = TestWorld.World->SpawnActor<APlayerController>();
		P.Pawn = TestWorld.World->SpawnActor<APawn>();
		if (!P.Controller || !P.Pawn)
		{
			return P;
		}
		P.Pawn->SetReplicates(true);
		P.Controller->InitPlayerState();
		APlayerState* PlayerState = P.Controller->GetPlayerState<APlayerState>();
		if (!PlayerState)
		{
			return P;
		}
		PlayerState->SetPlayerId(PlayerId);
		P.Controller->Possess(P.Pawn);
		P.Extraction = TestWorld.AddComponent<UProximaExtractionComponent>(P.Pawn);
		P.Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(P.Pawn);
		P.Interaction = TestWorld.AddComponent<UProximaInteractionComponent>(P.Pawn);
		P.Destination = TestWorld.AddComponent<UProximaInventoryContainerComponent>(P.Pawn);
		FProximaParticipantId ParticipantId;
		ParticipantId.Value = FString::Printf(TEXT("loot-test-%d"), PlayerId);
		if (!P.Extraction->BindParticipantIdentity(ParticipantId) || !P.Extraction->SetParticipantEligible(true) ||
			!P.Inventory->InitializeInventory(RaidId) ||
			!P.Destination->InitializeContainer(FGuid::NewGuid(), RaidId, P.Pawn) ||
			!P.Inventory->RegisterContainer(P.Destination) ||
			!P.Inventory->AssignPrimaryDestination(P.Destination))
		{
			P.Extraction = nullptr;
		}
		return P;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaLootClaimTest,
	"Proxima.Loot.Claim.AuthoritativeSearchAndTake",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLootClaimTest::RunTest(const FString& Parameters)
{
	FLootTestWorld TestWorld;
	if (!TestWorld.Initialize())
	{
		AddError(TEXT("Could not initialize the loot test world."));
		return false;
	}
	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	FGuid RaidId;
	if (!GameMode || !GameState || !GameState->RaidInstanceId.TryToGuid(RaidId))
	{
		AddError(TEXT("Raid authority or canonical raid ID is unavailable."));
		return false;
	}
	TestFalse(TEXT("Unknown item definitions fail closed"),
		GameMode->IsLootItemDefinitionApprovedOnServer(TEXT("test.loot"), 1));
	for (const FName DefinitionId : { FName(TEXT("test.loot")), FName(TEXT("test.mutable-loot")), FName(TEXT("test.added-loot")) })
	{
		FProximaLootItemDefinition Definition;
		Definition.DefinitionId = DefinitionId;
		Definition.MaxStackQuantity = 4;
		GameMode->LootItemDefinitions.Add(Definition);
	}
	TestTrue(TEXT("Approved server item definition accepts an in-range stack"),
		GameMode->IsLootItemDefinitionApprovedOnServer(TEXT("test.loot"), 4));
	TestFalse(TEXT("Definition stack limits are authoritative"),
		GameMode->IsLootItemDefinitionApprovedOnServer(TEXT("test.loot"), 5));
	AActor* CapacityOwner = TestWorld.World->SpawnActor<AActor>();
	UProximaInventoryContainerComponent* CapacityContainer = CapacityOwner
		? TestWorld.AddComponent<UProximaInventoryContainerComponent>(CapacityOwner) : nullptr;
	TestNotNull(TEXT("Capacity test container exists"), CapacityContainer);
	if (CapacityContainer)
	{
		TestTrue(TEXT("Capacity can be fixed before initialization"), CapacityContainer->SetMaxItemSlotsOnServer(1));
		TestTrue(TEXT("Capacity container initializes"), CapacityContainer->InitializeContainer(FGuid::NewGuid(), RaidId, CapacityOwner));
		FProximaInventoryItem CapacityItem;
		CapacityItem.InstanceId = FGuid::NewGuid();
		CapacityItem.DefinitionId = TEXT("test.loot");
		CapacityItem.Quantity = 1;
		CapacityItem.RaidInstanceId = RaidId;
		TestTrue(TEXT("Empty one-slot container accepts one item"), CapacityContainer->AddItem(CapacityItem));
		CapacityItem.InstanceId = FGuid::NewGuid();
		TestFalse(TEXT("Full container refuses a second item"), CapacityContainer->CanFitItemOnServer(CapacityItem));
	}

	FLootParticipant First = SpawnLootParticipant(TestWorld, 1, RaidId);
	FLootParticipant Second = SpawnLootParticipant(TestWorld, 2, RaidId);
	if (!First.Extraction || !Second.Extraction)
	{
		AddError(TEXT("Could not initialize registered loot participants."));
		return false;
	}
	TestTrue(TEXT("Raid activates"), GameMode->ActivateRaid());
	TestTrue(TEXT("Registered participant is eligible"), GameMode->IsActiveParticipant(First.Pawn));
	TestTrue(TEXT("Destination is a replicated component on the participant pawn"),
		First.Destination->GetOwner() == First.Pawn && First.Destination->GetIsReplicated() && First.Pawn->GetIsReplicated());
	First.Interaction->MaxInteractionRange = 1000.0f;
	Second.Interaction->MaxInteractionRange = 1000.0f;
	First.Interaction->SynchronizeAuthoritySession();
	Second.Interaction->SynchronizeAuthoritySession();
	const FGuid FirstSession = First.Interaction->InteractionSessionId;
	const FGuid SecondSession = Second.Interaction->InteractionSessionId;
	if (!TestTrue(TEXT("First participant has a server-issued interaction session"), FirstSession.IsValid()) ||
		!TestTrue(TEXT("Second participant has a server-issued interaction session"), SecondSession.IsValid()))
	{
		return false;
	}

	AProximaLootSource* Loot = TestWorld.World->SpawnActor<AProximaLootSource>();
	if (!Loot)
	{
		AddError(TEXT("Could not spawn loot source."));
		return false;
	}
	FProximaInventoryItem Item;
	Item.InstanceId = FGuid::NewGuid();
	Item.DefinitionId = TEXT("test.loot");
	Item.Quantity = 1;
	Item.RaidInstanceId = RaidId;
	Item.ProvenanceSource = TEXT("test.placement");
	FProximaInventoryItem WrongRaidItem = Item;
	WrongRaidItem.RaidInstanceId = FGuid::NewGuid();
	TestFalse(TEXT("Cross-raid placement is rejected"), Loot->InitializeLootOnServer(WrongRaidItem));
	TestTrue(TEXT("Server initializes raid-local loot"), Loot->InitializeLootOnServer(Item));
	AProximaLootSource* DuplicateLoot = TestWorld.World->SpawnActor<AProximaLootSource>();
	TestNotNull(TEXT("Duplicate source is created"), DuplicateLoot);
	if (DuplicateLoot)
	{
		TestFalse(TEXT("A loot instance ID cannot seed another source"), DuplicateLoot->InitializeLootOnServer(Item));
	}
	TestFalse(TEXT("Loot contents are not replicated as public world state"), Loot->Contents->GetIsReplicated());
	const auto FirstSnapshotId = [&]()
	{
		return First.Interaction->SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(Loot));
	};
	const auto SecondSnapshotId = [&]()
	{
		return Second.Interaction->SessionLootSnapshotIds.FindRef(TWeakObjectPtr<AProximaLootSource>(Loot));
	};
	const auto TakeFirst = [&](const FGuid& ItemId, const FGuid& OperationId, uint32 RequestId)
	{
		First.Interaction->ServerRequestLootTake_Implementation(Loot, ItemId, FirstSnapshotId(),
			OperationId, FirstSession, RequestId);
	};
	const auto TakeSecond = [&](const FGuid& ItemId, const FGuid& OperationId, uint32 RequestId)
	{
		Second.Interaction->ServerRequestLootTake_Implementation(Loot, ItemId, SecondSnapshotId(),
			OperationId, SecondSession, RequestId);
	};

	Second.Interaction->ServerRequestLootSearch_Implementation(Loot, SecondSession, 1);
	TestTrue(TEXT("Unconfigured request rate policy denies search"), Loot->BrowseSnapshots.IsEmpty());
	First.Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	Second.Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 1);
	TestTrue(TEXT("Unconfigured access policy denies search"), Loot->BrowseSnapshots.IsEmpty());
	bool bAccessAllowed = true;
	Loot->SetLootAccessValidator(FProximaLootAccessValidator::CreateLambda(
		[&bAccessAllowed](const APawn*, const AProximaLootSource*) { return bAccessAllowed; }));
	TakeFirst(Item.InstanceId, FGuid::NewGuid(), 2);
	TestEqual(TEXT("Taking without searching grants nothing"), First.Destination->GetItems().Num(), 0);
	First.Interaction->MaxInteractionRange = 0.0f;
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 3);
	TestTrue(TEXT("Unconfigured range denies search"), Loot->BrowseSnapshots.IsEmpty());
	First.Interaction->MaxInteractionRange = 1000.0f;
	TestFalse(TEXT("Unreasonably short server interaction range is rejected"),
		First.Interaction->ConfigureLootInteractionOnServer(25.0f, 6.0f, 3.0f));
	TestFalse(TEXT("Unbounded request bursts are rejected"),
		First.Interaction->ConfigureLootInteractionOnServer(1000.0f, 101.0f, 3.0f));
	TestTrue(TEXT("First participant receives bounded server interaction configuration"),
		First.Interaction->ConfigureLootInteractionOnServer(1000.0f, 100.0f, 10.0f));
	TestTrue(TEXT("Second participant receives bounded server interaction configuration"),
		Second.Interaction->ConfigureLootInteractionOnServer(1000.0f, 100.0f, 10.0f));
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 4);
	Second.Interaction->ServerRequestLootSearch_Implementation(Loot, SecondSession, 2);
	TestEqual(TEXT("Eligible participants can search"), Loot->BrowseSnapshots.Num(), 2);
	FName SnapshotFailureReason;
	TestFalse(TEXT("A client-chosen snapshot token is not accepted"), Loot->TakeOnServer(First.Pawn, First.Interaction,
		Item.InstanceId, FGuid::NewGuid(), FGuid::NewGuid(), SnapshotFailureReason));

	APawn* Intruder = TestWorld.World->SpawnActor<APawn>();
	APlayerController* IntruderController = TestWorld.World->SpawnActor<APlayerController>();
	if (!Intruder || !IntruderController)
	{
		AddError(TEXT("Could not spawn the unregistered pawn."));
		return false;
	}
	IntruderController->InitPlayerState();
	IntruderController->Possess(Intruder);
	UProximaInteractionComponent* IntruderInteraction = TestWorld.AddComponent<UProximaInteractionComponent>(Intruder);
	IntruderInteraction->MaxInteractionRange = 1000.0f;
	IntruderInteraction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	IntruderInteraction->SynchronizeAuthoritySession();
	TestTrue(TEXT("Unregistered pawn has a valid interaction session"), IntruderInteraction->InteractionSessionId.IsValid());
	IntruderInteraction->ServerRequestLootSearch_Implementation(Loot, IntruderInteraction->InteractionSessionId, 1);
	TestEqual(TEXT("Unregistered pawn cannot search"), Loot->BrowseSnapshots.Num(), 2);

	FGuid WrongSession = FirstSession;
	WrongSession.A ^= 1;
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, FirstSnapshotId(),
		FGuid::NewGuid(), WrongSession, 5);
	TestEqual(TEXT("Wrong session cannot advance request sequence"), First.Interaction->LastLootRequestId, 4u);
	TestEqual(TEXT("Wrong session cannot claim"), First.Destination->GetItems().Num(), 0);
	bAccessAllowed = false;
	TakeFirst(Item.InstanceId, FGuid::NewGuid(), 5);
	TestEqual(TEXT("Revoked loot policy denies take"), Loot->Contents->GetItems().Num(), 1);
	TestFalse(TEXT("Revoked access invalidates the search snapshot"), First.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(Loot)));
	bAccessAllowed = true;
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 6);
	TakeFirst(Item.InstanceId, FGuid::NewGuid(), 7);
	TestEqual(TEXT("Missing inventory policy denies take"), Loot->Contents->GetItems().Num(), 1);

	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
	First.Inventory->ServerTransferItem(Loot->Contents->GetContainerId(), First.Destination->GetContainerId(), Item.InstanceId, FGuid::NewGuid(), 1);
	TestEqual(TEXT("Direct inventory RPC cannot bypass loot claim"), Loot->Contents->GetItems().Num(), 1);
	TestFalse(TEXT("Registered loot source remains inaccessible outside its claim"), Loot->Contents->CanParticipantAccess(First.Pawn));
	int32 ReservedQuantity = 0;
	TestFalse(TEXT("Ammo reservation cannot consume loot"), First.Inventory->ReserveAmmo(Item.DefinitionId, 1, FGuid::NewGuid(), ReservedQuantity));

	AActor* ForeignActor = TestWorld.World->SpawnActor<AActor>();
	if (!ForeignActor)
	{
		AddError(TEXT("Could not spawn the foreign container."));
		return false;
	}
	UProximaInventoryContainerComponent* Foreign = TestWorld.AddComponent<UProximaInventoryContainerComponent>(ForeignActor);
	TestTrue(TEXT("Foreign container initializes"), Foreign->InitializeContainer(FGuid::NewGuid(), FGuid::NewGuid(), First.Pawn));
	TestFalse(TEXT("Foreign raid container cannot register"), First.Inventory->RegisterContainer(Foreign));
	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
	Second.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
	TestTrue(TEXT("Server can register the other participant's same-raid container for access validation"),
		First.Inventory->RegisterContainer(Second.Destination));
	TakeFirst(FGuid::NewGuid(), FGuid::NewGuid(), 8);
	TestEqual(TEXT("Forged item identity cannot claim loot"), First.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("Forged item identity leaves source intact"), Loot->Contents->GetItems().Num(), 1);
	TestEqual(TEXT("No client-selected destination is part of the transfer request"), Second.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("No client-selected destination is part of the transfer request"), Foreign->GetItems().Num(), 0);
	TakeFirst(Item.InstanceId, FGuid::NewGuid(), 8);
	TestEqual(TEXT("Replayed request ID cannot claim"), First.Destination->GetItems().Num(), 0);

	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[&First](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
		{
			First.Extraction->SetParticipantEligible(false);
			return true;
		}));
	TakeFirst(Item.InstanceId, FGuid::NewGuid(), 9);
	TestEqual(TEXT("Lost eligibility before commit prevents grant"), First.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("Lost eligibility leaves source intact"), Loot->Contents->GetItems().Num(), 1);
	TestTrue(TEXT("Participant can regain eligibility before terminalization"), First.Extraction->SetParticipantEligible(true));
	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 10);
	const FGuid OperationId = FGuid::NewGuid();
	TakeFirst(Item.InstanceId, OperationId, 11);
	TestEqual(TEXT("Validated claim consumes source"), Loot->Contents->GetItems().Num(), 0);
	TestEqual(TEXT("Validated claim transfers exactly one item"), First.Destination->GetItems().Num(), 1);
	if (First.Destination->GetItems().Num() == 1)
	{
		TestEqual(TEXT("Provenance survives claim"), First.Destination->GetItems()[0].ProvenanceSource, Item.ProvenanceSource);
		TestTrue(TEXT("Claim operation is recorded"), First.Destination->GetItems()[0].TransferHistory.Contains(OperationId));
	}
	TakeFirst(Item.InstanceId, OperationId, 12);
	TakeSecond(Item.InstanceId, FGuid::NewGuid(), 3);
	TestEqual(TEXT("Replay does not duplicate"), First.Destination->GetItems().Num(), 1);
	TestEqual(TEXT("Contested item cannot be claimed twice"), Second.Destination->GetItems().Num(), 0);

	AProximaLootSource* MutableLoot = TestWorld.World->SpawnActor<AProximaLootSource>();
	if (!TestNotNull(TEXT("Second loot source exists"), MutableLoot))
	{
		return false;
	}
	FProximaInventoryItem MutableItem;
	MutableItem.InstanceId = FGuid::NewGuid();
	MutableItem.DefinitionId = TEXT("test.mutable-loot");
	MutableItem.Quantity = 1;
	MutableItem.RaidInstanceId = RaidId;
	MutableItem.ProvenanceSource = TEXT("test.placement");
	TestTrue(TEXT("Second source initializes"), MutableLoot->InitializeLootOnServer(MutableItem));
	First.Interaction->ServerRequestLootSearch_Implementation(MutableLoot, FirstSession, 13);
	Second.Interaction->ServerRequestLootSearch_Implementation(MutableLoot, SecondSession, 4);
	TestTrue(TEXT("Both current sessions have a source-specific snapshot"),
		First.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)) &&
		Second.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));
	First.Pawn->SetActorLocation(FVector(5000.0f, 0.0f, 0.0f));
	First.Interaction->ValidateLootBrowseSnapshotsOnServer();
	TestFalse(TEXT("Server-observed proximity loss invalidates browsing"),
		First.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));
	TestTrue(TEXT("Another participant keeps only their still-valid snapshot"),
		Second.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));
	First.Pawn->SetActorLocation(FVector::ZeroVector);
	TestTrue(TEXT("Raid eligibility can be revoked"),
		Second.Extraction->SetParticipantEligible(false));
	Second.Interaction->ValidateLootBrowseSnapshotsOnServer();
	TestFalse(TEXT("Raid ineligibility invalidates browsing"),
		Second.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));
	TestTrue(TEXT("Participant can regain eligibility before terminalization"),
		Second.Extraction->SetParticipantEligible(true));
	First.Interaction->ServerRequestLootSearch_Implementation(MutableLoot, FirstSession, 14);
	Second.Interaction->ServerRequestLootSearch_Implementation(MutableLoot, SecondSession, 5);
	FProximaInventoryItem AddedItem = MutableItem;
	AddedItem.InstanceId = FGuid::NewGuid();
	AddedItem.DefinitionId = TEXT("test.added-loot");
	TestTrue(TEXT("Server content mutation succeeds"), MutableLoot->Contents->AddItem(AddedItem));
	TestFalse(TEXT("Content change immediately invalidates the first snapshot"),
		First.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));
	TestFalse(TEXT("Content change immediately invalidates other participant snapshots"),
		Second.Interaction->SessionLootSnapshotIds.Contains(TWeakObjectPtr<AProximaLootSource>(MutableLoot)));

	TestTrue(TEXT("Participant can be terminalized"),
		GameMode->FinalizeParticipantOutcome(Second.Extraction, EProximaRaidOutcome::Killed, TEXT("test")));
	TestFalse(TEXT("Terminal participant is not eligible"), GameMode->IsActiveParticipant(Second.Pawn));
	return true;
}

#endif

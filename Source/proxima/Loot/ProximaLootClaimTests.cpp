#if WITH_DEV_AUTOMATION_TESTS

#include "Loot/ProximaLootSource.h"

#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Misc/AutomationTest.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"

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
			UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
			if (!GameInstance)
			{
				return false;
			}
			World->SetGameInstance(GameInstance);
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
		P.Controller->Player = NewObject<ULocalPlayer>(GEngine);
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
			!P.Inventory->SetAuthenticatedParticipantIdOnServer(ParticipantId) ||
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
	IntruderController->Player = NewObject<ULocalPlayer>(GEngine);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaNpcCorpseLootIntegrationTest,
	"Proxima.Loot.Corpse.CommittedMultiItemClaim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcCorpseLootIntegrationTest::RunTest(const FString& Parameters)
{
	FLootTestWorld TestWorld;
	if (!TestWorld.Initialize())
	{
		AddError(TEXT("Could not initialize the corpse-loot test world."));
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

	for (const FName DefinitionId : {
		FName(TEXT("test.corpse.weapon")), FName(TEXT("test.corpse.armor")), FName(TEXT("test.corpse.medical")) })
	{
		FProximaLootItemDefinition Definition;
		Definition.DefinitionId = DefinitionId;
		Definition.MaxStackQuantity = 1;
		GameMode->LootItemDefinitions.Add(Definition);
	}

	FLootParticipant Participant = SpawnLootParticipant(TestWorld, 31, RaidId);
	if (!Participant.Extraction)
	{
		AddError(TEXT("Could not initialize the corpse-loot participant."));
		return false;
	}
	TestTrue(TEXT("Raid activates for corpse looting"), GameMode->ActivateRaid());
	Participant.Interaction->MaxInteractionRange = 1000.0f;
	Participant.Interaction->SynchronizeAuthoritySession();
	const FGuid SessionId = Participant.Interaction->InteractionSessionId;
	TestTrue(TEXT("Participant receives a server interaction session"), SessionId.IsValid());
	Participant.Interaction->ConfigureLootInteractionOnServer(1000.0f, 100.0f, 10.0f);
	Participant.Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	Participant.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
		{
			return true;
		}));

	AActor* Guard = TestWorld.World->SpawnActor<AActor>();
	AProximaLootSource* Corpse = TestWorld.World->SpawnActor<AProximaLootSource>();
	UProximaInventoryContainerComponent* Equipment = Guard
		? TestWorld.AddComponent<UProximaInventoryContainerComponent>(Guard) : nullptr;
	if (!TestNotNull(TEXT("Guard exists"), Guard) || !TestNotNull(TEXT("Corpse source exists"), Corpse) ||
		!TestNotNull(TEXT("Guard equipment container exists"), Equipment))
	{
		return false;
	}
	TestTrue(TEXT("Loot source has a query-only interaction collision component"),
		Corpse->LootCollision && Corpse->LootCollision->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
	TestEqual(TEXT("Loot source blocks the configured visibility target trace"),
		Corpse->LootCollision->GetCollisionResponseToChannel(ECC_Visibility), ECR_Block);
	TestEqual(TEXT("Loot source does not block pawn movement sweeps"),
		Corpse->LootCollision->GetCollisionResponseToChannel(ECC_Pawn), ECR_Ignore);
	TestEqual(TEXT("Loot source ignores unrelated collision channels"),
		Corpse->LootCollision->GetCollisionResponseToChannel(ECC_WorldStatic), ECR_Ignore);

	FProximaInventoryItem Weapon;
	Weapon.InstanceId = FGuid::NewGuid();
	Weapon.DefinitionId = TEXT("test.corpse.weapon");
	Weapon.Quantity = 1;
	Weapon.RaidInstanceId = RaidId;
	Weapon.ProvenanceSource = TEXT("NpcEquipment");
	FProximaInventoryItem Armor = Weapon;
	Armor.InstanceId = FGuid::NewGuid();
	Armor.DefinitionId = TEXT("test.corpse.armor");
	FProximaInventoryItem Medical = Weapon;
	Medical.InstanceId = FGuid::NewGuid();
	Medical.DefinitionId = TEXT("test.corpse.medical");
	TestTrue(TEXT("Guard equipment container initializes"),
		Equipment->InitializeContainer(FGuid::NewGuid(), RaidId, Guard));
	TestTrue(TEXT("Guard equipment retains weapon identity"), Equipment->AddItem(Weapon));
	TestTrue(TEXT("Guard equipment retains armor identity"), Equipment->AddItem(Armor));
	TestTrue(TEXT("Guard equipment retains medical identity"), Equipment->AddItem(Medical));

	FProximaLootCustodyCommitReceipt CommitReceipt;
	CommitReceipt.EventId = FGuid::NewGuid();
	CommitReceipt.LootCustodyId = FGuid::NewGuid();
	CommitReceipt.CorpseContainerId = FGuid::NewGuid();
	CommitReceipt.SnapshotRevision = 1;
	CommitReceipt.bClaimAvailable = true;
	CommitReceipt.Items = { Weapon, Armor, Medical };
	FProximaLootCustodyCommitReceipt MissingRevisionReceipt = CommitReceipt;
	MissingRevisionReceipt.SnapshotRevision = 0;
	TestFalse(TEXT("Receipt without a positive durable snapshot revision fails closed"),
		Corpse->InitializeNpcCorpseLootOnServer(MissingRevisionReceipt, Equipment));
	TestTrue(TEXT("Committed receipt initializes corpse custody"),
		Corpse->InitializeNpcCorpseLootOnServer(CommitReceipt, Equipment));
	TestTrue(TEXT("Corpse binds the service custody identifier"), Corpse->GetLootCustodyId() == CommitReceipt.LootCustodyId);
	TestEqual(TEXT("Corpse preserves committed snapshot revision"), Corpse->GetLootCustodyRevision(), uint64(1));
	TestEqual(TEXT("All committed items move into corpse custody"), Corpse->Contents->GetItems().Num(), 3);
	TestEqual(TEXT("Guard equipment ownership is retired atomically"), Equipment->GetItems().Num(), 0);
	TestTrue(TEXT("Duplicate callback with the same receipt is idempotent"),
		Corpse->InitializeNpcCorpseLootOnServer(CommitReceipt, Equipment));
	FProximaLootCustodyCommitReceipt ConflictingReceipt = CommitReceipt;
	ConflictingReceipt.Items[0].Quantity += 1;
	TestFalse(TEXT("Conflicting receipt cannot reinitialize custody"),
		Corpse->InitializeNpcCorpseLootOnServer(ConflictingReceipt, Equipment));
	TestEqual(TEXT("Conflicting receipt leaves corpse contents intact"), Corpse->Contents->GetItems().Num(), 3);
	TestEqual(TEXT("Conflicting receipt leaves guard contents intact"), Equipment->GetItems().Num(), 0);

	AProximaLootSource* WorldLoot = TestWorld.World->SpawnActor<AProximaLootSource>();
	FProximaInventoryItem WorldItem = Weapon;
	WorldItem.InstanceId = FGuid::NewGuid();
	WorldItem.ProvenanceSource = TEXT("WorldLoot");
	FProximaInventoryItem SecondWorldItem = WorldItem;
	SecondWorldItem.InstanceId = FGuid::NewGuid();
	FProximaWorldLootCustodySnapshot WorldSnapshot;
	WorldSnapshot.LootCustodyId = FGuid::NewGuid();
	WorldSnapshot.ContainerId = FGuid::NewGuid();
	WorldSnapshot.RaidInstanceId = RaidId;
	WorldSnapshot.SnapshotRevision = 1;
	WorldSnapshot.bClaimAvailable = true;
	WorldSnapshot.Items.Add(WorldItem);
	AProximaLootSource* WrongRaidWorldLoot = TestWorld.World->SpawnActor<AProximaLootSource>();
	FProximaWorldLootCustodySnapshot WrongRaidWorldSnapshot = WorldSnapshot;
	WrongRaidWorldSnapshot.RaidInstanceId = FGuid::NewGuid();
	if (!TestNotNull(TEXT("Wrong-raid world loot source exists"), WrongRaidWorldLoot)) return false;
	TestFalse(TEXT("WorldLoot snapshot must identify the exact current raid"),
		WrongRaidWorldLoot->InitializeWorldLootFromDurableCustodySnapshotOnServer(WrongRaidWorldSnapshot));
	FProximaWorldLootCustodySnapshot SecondWorldSnapshot = WorldSnapshot;
	SecondWorldSnapshot.LootCustodyId = FGuid::NewGuid();
	SecondWorldSnapshot.ContainerId = FGuid::NewGuid();
	SecondWorldSnapshot.Items = { SecondWorldItem };
	TArray<FGuid> WorldLootInstanceIds { WorldItem.InstanceId, SecondWorldItem.InstanceId };
	FGuid WorldLootReservationId;
	TestTrue(TEXT("WorldLoot group reserves all item IDs before actor initialization"),
		GameMode->ReserveLootInstancesOnServer(RaidId, WorldLootInstanceIds, WorldLootReservationId));
	TestTrue(TEXT("Catalog-backed WorldLoot snapshot stages under the shared reservation without a death event"),
		WorldLoot && WorldLoot->InitializeWorldLootFromDurableCustodySnapshotOnServer(
		WorldSnapshot, WorldLootReservationId));
	AProximaLootSource* SecondWorldLoot = TestWorld.World->SpawnActor<AProximaLootSource>();
	TestTrue(TEXT("A second source stages under the same reservation"),
		SecondWorldLoot && SecondWorldLoot->InitializeWorldLootFromDurableCustodySnapshotOnServer(
		SecondWorldSnapshot, WorldLootReservationId));
	TestTrue(TEXT("WorldLoot group commits its reservation after every source is staged"),
		GameMode->CommitLootInstanceReservationOnServer(WorldLootReservationId));
	FGuid DuplicateWorldLootReservation;
	TestFalse(TEXT("Committed group reservation retains every registered instance ID"),
		GameMode->ReserveLootInstancesOnServer(RaidId, { WorldItem.InstanceId }, DuplicateWorldLootReservation));
	TestTrue(TEXT("WorldLoot initialization preserves service custody and container IDs"),
		WorldLoot && WorldLoot->GetLootCustodyId() == WorldSnapshot.LootCustodyId &&
		WorldLoot->Contents->GetContainerId() == WorldSnapshot.ContainerId);
	TestTrue(TEXT("WorldLoot initialization retains WorldLoot provenance and no synthetic event"),
		WorldLoot && WorldLoot->Contents->GetItems().Num() == 1 &&
		WorldLoot->Contents->GetItems()[0].ProvenanceSource == FName(TEXT("WorldLoot")) &&
		!WorldLoot->LootEventId.IsValid());

	AActor* RetryGuard = TestWorld.World->SpawnActor<AActor>();
	AProximaLootSource* RetryCorpse = TestWorld.World->SpawnActor<AProximaLootSource>();
	UProximaInventoryContainerComponent* RetryEquipment = RetryGuard
		? TestWorld.AddComponent<UProximaInventoryContainerComponent>(RetryGuard) : nullptr;
	TestNotNull(TEXT("Retry guard exists"), RetryGuard);
	TestNotNull(TEXT("Retry corpse exists"), RetryCorpse);
	TestNotNull(TEXT("Retry guard equipment exists"), RetryEquipment);
	if (!RetryGuard || !RetryCorpse || !RetryEquipment)
	{
		return false;
	}
	FProximaInventoryItem RetryItem = Weapon;
	RetryItem.InstanceId = FGuid::NewGuid();
	TestTrue(TEXT("Retry equipment container initializes"),
		RetryEquipment->InitializeContainer(FGuid::NewGuid(), RaidId, RetryGuard));
	TestTrue(TEXT("Retry equipment retains its canonical item"), RetryEquipment->AddItem(RetryItem));
	FProximaLootCustodyCommitReceipt RetryReceipt;
	RetryReceipt.EventId = FGuid::NewGuid();
	RetryReceipt.LootCustodyId = FGuid::NewGuid();
	RetryReceipt.CorpseContainerId = FGuid::NewGuid();
	RetryReceipt.SnapshotRevision = 1;
	RetryReceipt.bClaimAvailable = true;
	RetryReceipt.Items.Add(RetryItem);
	RetryCorpse->Contents->bLootClaimOnly = true;
	TestFalse(TEXT("Failed post-reservation setup rolls back the full item batch"),
		RetryCorpse->InitializeNpcCorpseLootOnServer(RetryReceipt, RetryEquipment));
	TestFalse(TEXT("Failed corpse setup leaves its container uninitialized"),
		RetryCorpse->Contents->GetContainerId().IsValid());
	TestTrue(TEXT("Failed corpse setup leaves its contents empty"), RetryCorpse->Contents->GetItems().IsEmpty());
	TestEqual(TEXT("Failed corpse setup leaves equipment untouched"), RetryEquipment->GetItems().Num(), 1);
	RetryCorpse->Contents->bLootClaimOnly = false;
	TestTrue(TEXT("Same committed receipt can retry after reservation rollback"),
		RetryCorpse->InitializeNpcCorpseLootOnServer(RetryReceipt, RetryEquipment));
	TestEqual(TEXT("Retry moves the canonical item into corpse custody"), RetryCorpse->Contents->GetItems().Num(), 1);
	TestTrue(TEXT("Successful retry retires equipment exactly once"), RetryEquipment->GetItems().IsEmpty());

	bool bAccessAllowed = true;
	Corpse->SetLootAccessValidator(FProximaLootAccessValidator::CreateLambda(
		[&bAccessAllowed](const APawn*, const AProximaLootSource*) { return bAccessAllowed; }));
	Participant.Interaction->ServerRequestLootSearch_Implementation(Corpse, SessionId, 1);
	AProximaLootSource* ConfirmedSource = nullptr;
	TArray<FProximaLootViewItem> ConfirmedItems;
	TestTrue(TEXT("Interaction returns its server-confirmed snapshot"),
		Participant.Interaction->GetServerConfirmedLootSnapshot(ConfirmedSource, ConfirmedItems));
	TestTrue(TEXT("Confirmed snapshot belongs to the corpse"), ConfirmedSource == Corpse);
	TestEqual(TEXT("Search exposes each committed item"), ConfirmedItems.Num(), 3);
	const FGuid SnapshotId = Corpse->BrowseSnapshots.FindRef(TWeakObjectPtr<AActor>(Participant.Pawn)).SnapshotId;
	TestTrue(TEXT("Search produces an authority-owned snapshot"), SnapshotId.IsValid());
	const FGuid FirstOperationId = FGuid::NewGuid();
	Participant.Interaction->ServerRequestLootTake_Implementation(Corpse, Weapon.InstanceId, SnapshotId,
		FirstOperationId, SessionId, 2);
	TestEqual(TEXT("Unbound durable provider denies local transfer"), Corpse->Contents->GetItems().Num(), 3);
	TestEqual(TEXT("Unbound durable provider leaves destination unchanged"), Participant.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("Unbound durable provider leaves guard custody retired"), Equipment->GetItems().Num(), 0);

	uint64 ServiceRevision = 1;
	int32 ProviderRequestCount = 0;
	TMap<FGuid, FProximaInventoryDurableTransferCompletion> PendingCompletions;
	TMap<FGuid, FProximaInventoryDurableTransferRequest> PendingRequests;
	TMap<FGuid, FProximaInventoryDurableTransferReceipt> ServiceReceipts;
	TestTrue(TEXT("Inventory binds its async durable service adapter"),
		Participant.Inventory->SetDurableTransferCommitterOnServer(FProximaInventoryDurableTransferCommitter::CreateLambda(
		[&](const FProximaInventoryDurableTransferRequest& Request, FProximaInventoryDurableTransferCompletion Completion)
		{
			if (const FProximaInventoryDurableTransferReceipt* Existing = ServiceReceipts.Find(Request.OperationId))
			{
				Completion.Execute(EProximaInventoryDurableTransferStatus::Committed, *Existing);
				return true;
			}
			if (Request.SchemaVersion != 1 || Request.LootCustodyId != CommitReceipt.LootCustodyId ||
				Request.ExpectedCustodyRevision != ServiceRevision ||
				Request.RaidInstanceId != RaidId || Request.ParticipantId.Value != TEXT("loot-test-31") ||
				Request.SourceContainerId != CommitReceipt.CorpseContainerId ||
				Request.DestinationContainerId != Participant.Destination->GetContainerId() ||
				Request.Participant != Participant.Pawn)
			{
				Completion.Execute(EProximaInventoryDurableTransferStatus::Rejected,
					FProximaInventoryDurableTransferReceipt());
				return true;
			}
			++ProviderRequestCount;
			PendingRequests.Add(Request.OperationId, Request);
			PendingCompletions.Add(Request.OperationId, MoveTemp(Completion));
			return true;
		})));

	int64 SequenceBeforeQueuedClaim = -1;
	TestTrue(TEXT("Inventory exposes the next sequence before the durable claim"),
		Participant.Inventory->GetNextTransferSequenceOnServer(SequenceBeforeQueuedClaim));
	FName TakeRequestReason;
	int32 TakeCompletionCount = 0;
	FGuid TakeCompletionOperationId;
	EProximaInventoryDurableTransferStatus TakeCompletionStatus = EProximaInventoryDurableTransferStatus::Rejected;
	bool bTakeCompletionAccepted = false;
	FName TakeCompletionReason;
	TestFalse(TEXT("Durable take queues without synchronous success"),
		Corpse->TakeOnServer(Participant.Pawn, Participant.Interaction, Weapon.InstanceId, SnapshotId,
			FirstOperationId, TakeRequestReason,
			FProximaLootTakeCompletion::CreateLambda([&](FGuid ResolvedOperationId,
				EProximaInventoryDurableTransferStatus Status, FName Reason)
			{
				++TakeCompletionCount;
				TakeCompletionOperationId = ResolvedOperationId;
				TakeCompletionStatus = Status;
				bTakeCompletionAccepted = Status == EProximaInventoryDurableTransferStatus::Committed;
				TakeCompletionReason = Reason;
			})));
	TestEqual(TEXT("Queued result remains pending"), TakeRequestReason, FName(TEXT("DurableCommitPending")));
	TestEqual(TEXT("Queued service claim leaves corpse item untouched"), Corpse->Contents->GetItems().Num(), 3);
	TestEqual(TEXT("Queued service claim grants no local item"), Participant.Destination->GetItems().Num(), 0);
	TestTrue(TEXT("First service request is pending asynchronously"), PendingCompletions.Contains(FirstOperationId));
	int64 SequenceAfterQueuedClaim = -1;
	TestTrue(TEXT("Next sequence remains available while durable claim is pending"),
		Participant.Inventory->GetNextTransferSequenceOnServer(SequenceAfterQueuedClaim));
	TestEqual(TEXT("Queued service claim does not consume transfer sequence"),
		SequenceAfterQueuedClaim, SequenceBeforeQueuedClaim);
	TestEqual(TEXT("Queued service claim has not reported completion"), TakeCompletionCount, 0);
	FProximaInventoryDurableTransferCompletion RetryableCompletion =
		MoveTemp(PendingCompletions.FindChecked(FirstOperationId));
	PendingCompletions.Remove(FirstOperationId);
	RetryableCompletion.Execute(EProximaInventoryDurableTransferStatus::RetryableFailure,
		FProximaInventoryDurableTransferReceipt());
	TestEqual(TEXT("Retryable callback still leaves corpse unchanged"), Corpse->Contents->GetItems().Num(), 3);
	TestEqual(TEXT("Retryable callback reports visible progress"), TakeCompletionCount, 1);
	TestTrue(TEXT("Retryable progress preserves the durable operation ID"), TakeCompletionOperationId == FirstOperationId);
	TestTrue(TEXT("Retryable progress uses its nonterminal status"),
		TakeCompletionStatus == EProximaInventoryDurableTransferStatus::RetryableFailure);
	TestEqual(TEXT("Retryable progress carries an explicit reason"), TakeCompletionReason, FName(TEXT("DurableCommitRetryable")));
	int64 SequenceAfterRetryableFailure = -1;
	TestTrue(TEXT("Retryable operation remains eligible for same-sequence retry"),
		Participant.Inventory->GetNextTransferSequenceOnServer(SequenceAfterRetryableFailure));
	TestEqual(TEXT("Retryable failure does not consume transfer sequence"),
		SequenceAfterRetryableFailure, SequenceBeforeQueuedClaim);
	Corpse->ForgetBrowseSnapshot(Participant.Pawn, Participant.Interaction, SessionId);
	TestFalse(TEXT("Invalidated browse snapshot cannot retry the pending operation"),
		Corpse->TakeOnServer(Participant.Pawn, Participant.Interaction, Weapon.InstanceId, SnapshotId,
			FirstOperationId, TakeRequestReason));
	TestTrue(TEXT("Stale browse rejection preserves the pending operation"), Corpse->PendingLootTakes.Contains(Weapon.InstanceId));
	Participant.Interaction->ServerRequestLootSearch_Implementation(Corpse, SessionId, 3);
	const FGuid RefreshedSnapshotId = Corpse->BrowseSnapshots.FindRef(TWeakObjectPtr<AActor>(Participant.Pawn)).SnapshotId;
	TestTrue(TEXT("A fresh server browse snapshot is available for retry"), RefreshedSnapshotId.IsValid());
	TestFalse(TEXT("Retryable claim remains pending when retried"),
		Corpse->TakeOnServer(Participant.Pawn, Participant.Interaction, Weapon.InstanceId, RefreshedSnapshotId,
			FirstOperationId, TakeRequestReason,
			FProximaLootTakeCompletion::CreateLambda([&](FGuid ResolvedOperationId,
				EProximaInventoryDurableTransferStatus Status, FName Reason)
			{
				++TakeCompletionCount;
				TakeCompletionOperationId = ResolvedOperationId;
				TakeCompletionStatus = Status;
				bTakeCompletionAccepted = Status == EProximaInventoryDurableTransferStatus::Committed;
				TakeCompletionReason = Reason;
			})));
	TestTrue(TEXT("Same idempotency key retries the async service request"),
		PendingCompletions.Contains(FirstOperationId));
	const FProximaInventoryDurableTransferRequest FirstRequest = PendingRequests.FindChecked(FirstOperationId);
	FProximaInventoryDurableTransferReceipt FirstReceipt;
	FirstReceipt.OperationId = FirstRequest.OperationId;
	FirstReceipt.LootCustodyId = FirstRequest.LootCustodyId;
	FirstReceipt.CommittedCustodyRevision = ++ServiceRevision;
	FirstReceipt.SourceContainerId = FirstRequest.SourceContainerId;
	FirstReceipt.DestinationContainerId = FirstRequest.DestinationContainerId;
	FirstReceipt.Item = FirstRequest.Item;
	ServiceReceipts.Add(FirstOperationId, FirstReceipt);
	FProximaInventoryDurableTransferCompletion FirstCompletion =
		MoveTemp(PendingCompletions.FindChecked(FirstOperationId));
	PendingCompletions.Remove(FirstOperationId);
	FirstCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, FirstReceipt);
	TestEqual(TEXT("Committed local transfer resolves after retryable progress"), TakeCompletionCount, 2);
	TestTrue(TEXT("Completion preserves stable operation identity"), TakeCompletionOperationId == FirstOperationId);
	TestTrue(TEXT("Committed callback reports the committed terminal status"),
		TakeCompletionStatus == EProximaInventoryDurableTransferStatus::Committed);
	TestTrue(TEXT("Take callback reports success only after committed transfer"), bTakeCompletionAccepted);
	TestTrue(TEXT("Successful take callback has no failure reason"), TakeCompletionReason.IsNone());
	TestEqual(TEXT("Confirmed claim removes only the claimed corpse item"), Corpse->Contents->GetItems().Num(), 2);
	TestEqual(TEXT("Confirmed claim grants exactly one item"), Participant.Destination->GetItems().Num(), 1);
	TestEqual(TEXT("Durable custody revision advances from the service receipt"), Corpse->GetLootCustodyRevision(), uint64(2));
	TestTrue(TEXT("Transferred canonical identity and history are retained"),
		Participant.Destination->GetItems().Num() == 1 &&
		Participant.Destination->GetItems()[0].InstanceId == Weapon.InstanceId &&
		Participant.Destination->GetItems()[0].TransferHistory.Contains(FirstOperationId));

	const FGuid SecondOperationId = FGuid::NewGuid();
	Participant.Interaction->ServerRequestLootSearch_Implementation(Corpse, SessionId, 5);
	const FGuid SecondSnapshotId = Corpse->BrowseSnapshots.FindRef(TWeakObjectPtr<AActor>(Participant.Pawn)).SnapshotId;
	TestTrue(TEXT("Remaining item can be searched after content revision changes"), SecondSnapshotId.IsValid());
	TestFalse(TEXT("Second item claim queues asynchronously"),
		Corpse->TakeOnServer(Participant.Pawn, Participant.Interaction, Armor.InstanceId, SecondSnapshotId,
			SecondOperationId, TakeRequestReason,
			FProximaLootTakeCompletion::CreateLambda([&](FGuid ResolvedOperationId,
				EProximaInventoryDurableTransferStatus Status, FName Reason)
			{
				++TakeCompletionCount;
				TakeCompletionOperationId = ResolvedOperationId;
				TakeCompletionStatus = Status;
				bTakeCompletionAccepted = Status == EProximaInventoryDurableTransferStatus::Committed;
				TakeCompletionReason = Reason;
			})));
	TestTrue(TEXT("Second item claim is pending asynchronously"), PendingCompletions.Contains(SecondOperationId));
	const FProximaInventoryDurableTransferRequest SecondRequest = PendingRequests.FindChecked(SecondOperationId);
	FProximaInventoryDurableTransferReceipt SecondReceipt;
	SecondReceipt.OperationId = SecondRequest.OperationId;
	SecondReceipt.LootCustodyId = SecondRequest.LootCustodyId;
	SecondReceipt.CommittedCustodyRevision = ++ServiceRevision;
	SecondReceipt.SourceContainerId = SecondRequest.SourceContainerId;
	SecondReceipt.DestinationContainerId = SecondRequest.DestinationContainerId;
	SecondReceipt.Item = SecondRequest.Item;
	ServiceReceipts.Add(SecondOperationId, SecondReceipt);
	FProximaInventoryDurableTransferCompletion SecondCompletion =
		MoveTemp(PendingCompletions.FindChecked(SecondOperationId));
	PendingCompletions.Remove(SecondOperationId);
	SecondCompletion.Execute(EProximaInventoryDurableTransferStatus::Committed, SecondReceipt);
	TestEqual(TEXT("Second committed claim removes only the selected item"), Corpse->Contents->GetItems().Num(), 1);
	TestEqual(TEXT("Second committed claim produces one additional take completion"), TakeCompletionCount, 3);
	TestTrue(TEXT("Second completion carries its stable operation identity"), TakeCompletionOperationId == SecondOperationId);
	TestTrue(TEXT("Second completion reports committed status"), TakeCompletionStatus == EProximaInventoryDurableTransferStatus::Committed);
	TestTrue(TEXT("Second take completion is accepted"), bTakeCompletionAccepted);
	TestEqual(TEXT("Multi-item snapshot transfers both distinct items"), Participant.Destination->GetItems().Num(), 2);
	TestEqual(TEXT("Durable service returns one receipt per claimed item"), ServiceReceipts.Num(), 2);

	const FGuid ThirdOperationId = FGuid::NewGuid();
	Participant.Interaction->ServerRequestLootSearch_Implementation(Corpse, SessionId, 7);
	const FGuid ThirdSnapshotId = Corpse->BrowseSnapshots.FindRef(TWeakObjectPtr<AActor>(Participant.Pawn)).SnapshotId;
	TestTrue(TEXT("Final corpse item remains searchable"), ThirdSnapshotId.IsValid());
	TestFalse(TEXT("Third item claim queues asynchronously"),
		Corpse->TakeOnServer(Participant.Pawn, Participant.Interaction, Medical.InstanceId, ThirdSnapshotId,
			ThirdOperationId, TakeRequestReason,
			FProximaLootTakeCompletion::CreateLambda([&](FGuid ResolvedOperationId,
				EProximaInventoryDurableTransferStatus Status, FName Reason)
			{
				++TakeCompletionCount;
				TakeCompletionOperationId = ResolvedOperationId;
				TakeCompletionStatus = Status;
				bTakeCompletionAccepted = Status == EProximaInventoryDurableTransferStatus::Committed;
				TakeCompletionReason = Reason;
			})));
	TestTrue(TEXT("Third item service claim is pending"), PendingCompletions.Contains(ThirdOperationId));
	FProximaInventoryDurableTransferCompletion RejectedCompletion =
		MoveTemp(PendingCompletions.FindChecked(ThirdOperationId));
	PendingCompletions.Remove(ThirdOperationId);
	RejectedCompletion.Execute(EProximaInventoryDurableTransferStatus::Rejected,
		FProximaInventoryDurableTransferReceipt());
	TestEqual(TEXT("Terminal service rejection reports one completion"), TakeCompletionCount, 4);
	TestTrue(TEXT("Rejected completion carries stable operation identity"), TakeCompletionOperationId == ThirdOperationId);
	TestTrue(TEXT("Terminal rejection reports rejected status"),
		TakeCompletionStatus == EProximaInventoryDurableTransferStatus::Rejected);
	TestFalse(TEXT("Terminal rejection reports failure"), bTakeCompletionAccepted);
	TestEqual(TEXT("Terminal rejection reason is preserved"), TakeCompletionReason, FName(TEXT("DurableCommitRejected")));
	TestEqual(TEXT("Rejected durable claim does not remove source item"), Corpse->Contents->GetItems().Num(), 1);
	TestEqual(TEXT("Rejected durable claim does not grant destination item"), Participant.Destination->GetItems().Num(), 2);

	const uint64 PriorContentRevision = Participant.Destination->GetContentRevision();
	FName ReplayReason;
	int64 ReplayStateVersion = 0;
	FProximaInventoryDurableTransferReceipt ReplayedReceipt;
	const EProximaInventoryDurableTransferRequestResult ReplayResult =
		Participant.Inventory->RequestDurableTransferOnServer(CommitReceipt.CorpseContainerId,
			Participant.Destination->GetContainerId(), Weapon.InstanceId, FirstOperationId, 0,
			CommitReceipt.LootCustodyId, 1, FProximaInventoryTransferValidator(),
			FProximaInventoryTransferValidator(),
			FProximaInventoryDurableTransferCompletionHandler::CreateLambda(
				[&ReplayedReceipt](EProximaInventoryDurableTransferStatus,
					const FProximaInventoryDurableTransferReceipt& Receipt, FName)
				{
					ReplayedReceipt = Receipt;
				}), ReplayReason, ReplayStateVersion);
	TestTrue(TEXT("Committed transfer replay returns the prior receipt without duplication"),
		ReplayResult == EProximaInventoryDurableTransferRequestResult::CommittedReplay);
	TestTrue(TEXT("Replay completion identifies the original operation"), ReplayedReceipt.OperationId == FirstOperationId);
	TestEqual(TEXT("Replay returns the original committed custody revision"), ReplayedReceipt.CommittedCustodyRevision, uint64(2));
	TestEqual(TEXT("Replay leaves destination content revision unchanged"),
		Participant.Destination->GetContentRevision(), PriorContentRevision);
	TestEqual(TEXT("Replay does not duplicate claimed items"), Participant.Destination->GetItems().Num(), 2);

	TestTrue(TEXT("Operation ID cannot replay with a different custody revision"),
		Participant.Inventory->RequestDurableTransferOnServer(CommitReceipt.CorpseContainerId,
			Participant.Destination->GetContainerId(), Weapon.InstanceId, FirstOperationId, 0,
			CommitReceipt.LootCustodyId, 2, FProximaInventoryTransferValidator(),
			FProximaInventoryTransferValidator(), FProximaInventoryDurableTransferCompletionHandler(),
			ReplayReason, ReplayStateVersion) == EProximaInventoryDurableTransferRequestResult::Rejected);
	TestEqual(TEXT("Mismatched replay cannot mutate destination"), Participant.Destination->GetItems().Num(), 2);
	TestEqual(TEXT("Mismatched replay cannot mutate corpse contents"), Corpse->Contents->GetItems().Num(), 1);

	AProximaLootSource* RecoveredCorpse = TestWorld.World->SpawnActor<AProximaLootSource>();
	FProximaInventoryItem RecoveredItem = Weapon;
	RecoveredItem.InstanceId = FGuid::NewGuid();
	FProximaLootCustodyCommitReceipt RecoverySnapshot;
	RecoverySnapshot.EventId = FGuid::NewGuid();
	RecoverySnapshot.LootCustodyId = FGuid::NewGuid();
	RecoverySnapshot.CorpseContainerId = FGuid::NewGuid();
	RecoverySnapshot.SnapshotRevision = 7;
	RecoverySnapshot.bClaimAvailable = true;
	RecoverySnapshot.Items.Add(RecoveredItem);
	TestTrue(TEXT("Durable GET snapshot can reconstruct a corpse without a guard source"),
		RecoveredCorpse && RecoveredCorpse->InitializeLootFromDurableCustodySnapshotOnServer(RecoverySnapshot));
	TestTrue(TEXT("Recovery preserves the service-owned custody ID"),
		RecoveredCorpse && RecoveredCorpse->GetLootCustodyId() == RecoverySnapshot.LootCustodyId);
	TestEqual(TEXT("Recovery preserves the service snapshot revision"),
		RecoveredCorpse ? RecoveredCorpse->GetLootCustodyRevision() : 0, uint64(7));
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Loot/ProximaLootSource.h"

#include "Engine/URL.h"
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

namespace
{
	struct FLootTestWorld
	{
		UWorld* World = nullptr;

		bool Initialize()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaLootClaimTestWorld"));
			if (!World)
			{
				return false;
			}
			World->InitializeNewWorld(UWorld::InitializationValues()
				.AllowAudioPlayback(false)
				.RequiresHitProxies(false)
				.CreatePhysicsScene(true)
				.CreateNavigation(false)
				.CreateAISystem(false)
				.ShouldSimulatePhysics(false)
				.SetTransactional(false));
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
			!P.Inventory->RegisterContainer(P.Destination))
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

	Second.Interaction->ServerRequestLootSearch_Implementation(Loot, SecondSession, 1);
	TestTrue(TEXT("Unconfigured request rate policy denies search"), Loot->Searchers.IsEmpty());
	First.Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	Second.Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateLambda([](const APawn*) { return true; }));
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 1);
	TestTrue(TEXT("Unconfigured access policy denies search"), Loot->Searchers.IsEmpty());
	bool bAccessAllowed = true;
	Loot->SetLootAccessValidator(FProximaLootAccessValidator::CreateLambda(
		[&bAccessAllowed](const APawn*, const AProximaLootSource*) { return bAccessAllowed; }));
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 2);
	TestEqual(TEXT("Taking without searching grants nothing"), First.Destination->GetItems().Num(), 0);
	First.Interaction->MaxInteractionRange = 0.0f;
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 3);
	TestTrue(TEXT("Unconfigured range denies search"), Loot->Searchers.IsEmpty());
	First.Interaction->MaxInteractionRange = 1000.0f;
	First.Interaction->ServerRequestLootSearch_Implementation(Loot, FirstSession, 4);
	Second.Interaction->ServerRequestLootSearch_Implementation(Loot, SecondSession, 2);
	TestEqual(TEXT("Eligible participants can search"), Loot->Searchers.Num(), 2);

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
	TestEqual(TEXT("Unregistered pawn cannot search"), Loot->Searchers.Num(), 2);

	FGuid WrongSession = FirstSession;
	WrongSession.A ^= 1;
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), WrongSession, 5);
	TestEqual(TEXT("Wrong session cannot advance request sequence"), First.Interaction->LastLootRequestId, 4u);
	TestEqual(TEXT("Wrong session cannot claim"), First.Destination->GetItems().Num(), 0);
	bAccessAllowed = false;
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 5);
	TestEqual(TEXT("Revoked loot policy denies take"), Loot->Contents->GetItems().Num(), 1);
	bAccessAllowed = true;
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 6);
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
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, Second.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 7);
	TestEqual(TEXT("Claim cannot place loot in another participant's container"), Second.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("Unauthorized destination leaves source intact"), Loot->Contents->GetItems().Num(), 1);
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, Foreign->GetContainerId(), FGuid::NewGuid(), FirstSession, 8);
	TestEqual(TEXT("Cross-raid destination grants nothing"), Foreign->GetItems().Num(), 0);
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 8);
	TestEqual(TEXT("Replayed request ID cannot claim"), First.Destination->GetItems().Num(), 0);

	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[&First](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&)
		{
			First.Extraction->SetParticipantEligible(false);
			return true;
		}));
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), FGuid::NewGuid(), FirstSession, 9);
	TestEqual(TEXT("Lost eligibility before commit prevents grant"), First.Destination->GetItems().Num(), 0);
	TestEqual(TEXT("Lost eligibility leaves source intact"), Loot->Contents->GetItems().Num(), 1);
	TestTrue(TEXT("Participant can regain eligibility before terminalization"), First.Extraction->SetParticipantEligible(true));
	First.Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateLambda(
		[](const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&) { return true; }));
	const FGuid OperationId = FGuid::NewGuid();
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), OperationId, FirstSession, 10);
	TestEqual(TEXT("Validated claim consumes source"), Loot->Contents->GetItems().Num(), 0);
	TestEqual(TEXT("Validated claim transfers exactly one item"), First.Destination->GetItems().Num(), 1);
	if (First.Destination->GetItems().Num() == 1)
	{
		TestEqual(TEXT("Provenance survives claim"), First.Destination->GetItems()[0].ProvenanceSource, Item.ProvenanceSource);
		TestTrue(TEXT("Claim operation is recorded"), First.Destination->GetItems()[0].TransferHistory.Contains(OperationId));
	}
	First.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, First.Destination->GetContainerId(), OperationId, FirstSession, 11);
	Second.Interaction->ServerRequestLootTake_Implementation(Loot, Item.InstanceId, Second.Destination->GetContainerId(), FGuid::NewGuid(), SecondSession, 3);
	TestEqual(TEXT("Replay does not duplicate"), First.Destination->GetItems().Num(), 1);
	TestEqual(TEXT("Contested item cannot be claimed twice"), Second.Destination->GetItems().Num(), 0);

	TestTrue(TEXT("Participant can be terminalized"),
		GameMode->FinalizeParticipantOutcome(Second.Extraction, EProximaRaidOutcome::Killed, TEXT("test")));
	TestFalse(TEXT("Terminal participant is not eligible"), GameMode->IsActiveParticipant(Second.Pawn));
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SphereComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Engine/EngineBaseTypes.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Net/UnrealNetwork.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "UObject/UnrealType.h"

namespace
{
	struct FScopedProximaTestWorld
	{
		UWorld* World = nullptr;

		bool Initialize(const FName WorldName, const bool bWithRaidGameMode = false)
		{
			World = ProximaAutomation::CreateTestWorld(WorldName, UWorld::InitializationValues()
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


			if (bWithRaidGameMode)
			{
				UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
				if (!GameInstance)
				{
					return false;
				}
				World->SetGameInstance(GameInstance);
				World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
				World->SetGameMode(FURL());
			}

			World->InitializeActorsForPlay(FURL());
			World->BeginPlay();
			return true;
		}

		~FScopedProximaTestWorld()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		AActor* SpawnActor()
		{
			return World ? World->SpawnActor<AActor>() : nullptr;
		}

		AProximaGameMode* GetRaidGameMode() const
		{
			return World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
		}

		template <typename T>
		T* AddComponent(AActor* Owner)
		{
			if (!Owner)
			{
				return nullptr;
			}

			T* Component = NewObject<T>(Owner);
			Owner->AddInstanceComponent(Component);
			Component->RegisterComponent();
			return Component;
		}
	};

	struct FProximaTestParticipant
	{
		APlayerController* Controller = nullptr;
		AProximaCharacter* Character = nullptr;
		APlayerState* PlayerState = nullptr;
		UProximaExtractionComponent* Extraction = nullptr;
		bool bIdentityBound = false;
	};

	FProximaTestParticipant SpawnRaidParticipant(
		FScopedProximaTestWorld& TestWorld,
		const int32 PlayerId,
		const FString& RequestedIdentity = FString())
	{
		FProximaTestParticipant Participant;
		Participant.Controller = TestWorld.World->SpawnActor<APlayerController>();
		Participant.Character = TestWorld.World->SpawnActor<AProximaCharacter>();
		if (!Participant.Controller || !Participant.Character)
		{
			return Participant;
		}

		Participant.Controller->InitPlayerState();
		Participant.PlayerState = Participant.Controller->GetPlayerState<APlayerState>();
		if (!Participant.PlayerState)
		{
			return Participant;
		}

		Participant.PlayerState->SetPlayerId(PlayerId);
		Participant.Controller->Possess(Participant.Character);
		Participant.Extraction = Participant.Character->FindComponentByClass<UProximaExtractionComponent>();
		if (Participant.Extraction)
		{
			FProximaParticipantId ParticipantId;
			ParticipantId.Value = RequestedIdentity.IsEmpty()
				? FString::Printf(TEXT("PlayerId:%d"), PlayerId)
				: RequestedIdentity;
			Participant.bIdentityBound = Participant.Character->BindRaidParticipantIdentity(ParticipantId);
		}
		return Participant;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidLifecycleAutomationTest,
	"Proxima.Raid.Lifecycle.AuthoritativeTransitions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidLifecycleAutomationTest::RunTest(const FString& Parameters)
{
	FScopedProximaTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidLifecycleAutomationWorld"), true))
	{
		AddError(TEXT("Could not initialize the transient gameplay test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.GetRaidGameMode();
	TestNotNull(TEXT("Raid game mode is installed as the world's authority game mode"), GameMode);
	if (!GameMode)
	{
		return false;
	}

	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	TestNotNull(TEXT("Raid game state is created"), GameState);
	if (!GameState)
	{
		return false;
	}

	TestTrue(TEXT("Standalone test world has authoritative game mode"), GameMode->HasAuthority());
	TestTrue(TEXT("Standalone test world has authoritative game state"), GameState->HasAuthority());
	TestTrue(TEXT("Raid starts with a valid instance id"), GameState->RaidInstanceId.IsValid());
	TestTrue(TEXT("Raid starts waiting for players"), GameState->RaidPhase == EProximaRaidPhase::WaitingPlayers);
	TestTrue(TEXT("Raid initialization advances sequence once"), GameState->RaidSequence == 1);

	TestFalse(TEXT("Raid cannot activate before an eligible participant registers"), GameMode->ActivateRaid());
	TestFalse(TEXT("Raid cannot complete before any participant outcome is finalized"), GameMode->CompleteRaid());
	TestTrue(TEXT("Rejected transition preserves waiting phase"), GameState->RaidPhase == EProximaRaidPhase::WaitingPlayers);
	TestTrue(TEXT("Rejected transition preserves sequence"), GameState->RaidSequence == 1);

	FProximaTestParticipant FirstParticipant = SpawnRaidParticipant(TestWorld, 7);
	FProximaTestParticipant SecondParticipant = SpawnRaidParticipant(TestWorld, 8);
	FProximaTestParticipant IdentityCollision = SpawnRaidParticipant(TestWorld, 9, FString(TEXT("PlayerId:7")));
	TestNotNull(TEXT("First player controller is initialized"), FirstParticipant.Controller);
	TestNotNull(TEXT("First Proxima character is initialized"), FirstParticipant.Character);
	TestNotNull(TEXT("First player state is initialized"), FirstParticipant.PlayerState);
	TestNotNull(TEXT("First participant extraction component is attached"), FirstParticipant.Extraction);
	TestTrue(TEXT("First participant identity binds"), FirstParticipant.bIdentityBound);
	TestNotNull(TEXT("Second player controller is initialized"), SecondParticipant.Controller);
	TestNotNull(TEXT("Second Proxima character is initialized"), SecondParticipant.Character);
	TestNotNull(TEXT("Second player state is initialized"), SecondParticipant.PlayerState);
	TestNotNull(TEXT("Second participant extraction component is attached"), SecondParticipant.Extraction);
	TestTrue(TEXT("Second participant identity binds"), SecondParticipant.bIdentityBound);
	TestNotNull(TEXT("Identity-collision controller is initialized"), IdentityCollision.Controller);
	TestNotNull(TEXT("Identity-collision character is initialized"), IdentityCollision.Character);
	TestNotNull(TEXT("Identity-collision extraction component is attached"), IdentityCollision.Extraction);
	TestFalse(TEXT("Existing participant identity cannot be claimed by another controller"), IdentityCollision.bIdentityBound);
	if (!FirstParticipant.Controller || !FirstParticipant.Character || !FirstParticipant.PlayerState || !FirstParticipant.Extraction ||
		!FirstParticipant.bIdentityBound || !SecondParticipant.Controller || !SecondParticipant.Character ||
		!SecondParticipant.PlayerState || !SecondParticipant.Extraction || !SecondParticipant.bIdentityBound ||
		!IdentityCollision.Controller || !IdentityCollision.Character || !IdentityCollision.Extraction)
	{
		return false;
	}

	TestTrue(TEXT("First controller possesses its raid character"), FirstParticipant.Controller->GetPawn() == FirstParticipant.Character);
	TestTrue(TEXT("Second controller possesses its raid character"), SecondParticipant.Controller->GetPawn() == SecondParticipant.Character);
	TestTrue(TEXT("First test participant has its deterministic registration id"), FirstParticipant.PlayerState->GetPlayerId() == 7);
	TestTrue(TEXT("Second test participant has its deterministic registration id"), SecondParticipant.PlayerState->GetPlayerId() == 8);
	FProximaParticipantId MismatchedIdentity;
	MismatchedIdentity.Value = TEXT("different-participant");
	TestFalse(TEXT("Bound participant identity cannot be replaced"),
		FirstParticipant.Extraction->BindParticipantIdentity(MismatchedIdentity));
	FProximaParticipantId FirstParticipantId;
	FirstParticipantId.Value = TEXT("PlayerId:7");
	TestTrue(TEXT("Repeated binding of the same identity is idempotent"),
		FirstParticipant.Extraction->BindParticipantIdentity(FirstParticipantId));
	TestFalse(TEXT("Character rejects a missing participant identity"),
		FirstParticipant.Character->BindRaidParticipantIdentity(FProximaParticipantId()));
	TestFalse(TEXT("Colliding identity cannot make the second controller eligible"),
		IdentityCollision.Extraction->SetParticipantEligible(true));

	TestTrue(TEXT("First registered participant becomes eligible"), FirstParticipant.Extraction->SetParticipantEligible(true));
	TestTrue(TEXT("Second registered participant becomes eligible"), SecondParticipant.Extraction->SetParticipantEligible(true));
	TestTrue(TEXT("Registered participant allows raid activation"), GameMode->ActivateRaid());
	TestTrue(TEXT("Activation updates phase"), GameState->RaidPhase == EProximaRaidPhase::Active);
	TestTrue(TEXT("Activation advances sequence"), GameState->RaidSequence == 2);
	TestFalse(TEXT("Cannot activate an already active raid"), GameMode->ActivateRaid());
	TestFalse(TEXT("Cannot complete an active raid without closing"), GameMode->CompleteRaid());
	TestTrue(TEXT("Rejected active transitions preserve phase"), GameState->RaidPhase == EProximaRaidPhase::Active);
	TestTrue(TEXT("Rejected active transitions preserve sequence"), GameState->RaidSequence == 2);
	TestFalse(TEXT("Extraction outcome is rejected by the generic terminal-outcome API"),
		GameMode->FinalizeParticipantOutcomeById(FirstParticipantId, EProximaRaidOutcome::Extracted, TEXT("unverified")));
	TestTrue(TEXT("Rejected outcome does not create a raid result"), GameState->FinalizedRaidResults.IsEmpty());

	const FTransform ZoneTransform(FRotator::ZeroRotator, FirstParticipant.Character->GetActorLocation());
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), ZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("Extraction endpoint is spawned"), Zone);
	if (!Zone || !Zone->TriggerVolume)
	{
		AddError(TEXT("Extraction endpoint or its collision volume was not created."));
		return false;
	}
	Zone->EndpointId.Value = TEXT("first-raid-exit");
	Zone->ZoneRadius = 300.0f;
	Zone->HoldDurationSeconds = 1.0f;
	Zone->FinishSpawning(ZoneTransform);
	Zone->SetAvailable(true);
	Zone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("First player is inside the configured endpoint"), Zone->IsActorInside(FirstParticipant.Character));

	FirstParticipant.Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Eligible participant begins extraction"),
		FirstParticipant.Extraction->ExtractionState == EProximaExtractionState::Starting);
	TestTrue(TEXT("Extraction attempt and idempotency identity are assigned"),
		FirstParticipant.Extraction->AttemptId.IsValid() && FirstParticipant.Extraction->IdempotencyKey.IsValid());

	TestWorld.World->Tick(LEVELTICK_All, 0.01f);
	TestTrue(TEXT("Extraction enters its hold state"),
		FirstParticipant.Extraction->ExtractionState == EProximaExtractionState::Holding);
	TestTrue(TEXT("Incomplete hold does not finalize a raid result"), GameState->FinalizedRaidResults.IsEmpty());
	TestTrue(TEXT("Raid remains active during extraction hold"), GameState->RaidPhase == EProximaRaidPhase::Active);

	TestWorld.World->Tick(LEVELTICK_All, 1.1f);
	TestTrue(TEXT("Completed hold finalizes extraction"),
		FirstParticipant.Extraction->ExtractionState == EProximaExtractionState::Complete);
	TestTrue(TEXT("Completed extraction advances its state sequence"), FirstParticipant.Extraction->Sequence == 3);
	TestTrue(TEXT("Extraction finalizes one raid result"), GameState->FinalizedRaidResults.Num() == 1);
	if (GameState->FinalizedRaidResults.Num() == 1)
	{
		const FProximaRaidResult& ExtractionResult = GameState->FinalizedRaidResults[0];
		TestTrue(TEXT("Finalized result records extraction outcome"), ExtractionResult.Outcome == EProximaRaidOutcome::Extracted);
		TestTrue(TEXT("Finalized result preserves the raid identity"),
			ExtractionResult.RaidInstanceId.Value == GameState->RaidInstanceId.Value);
		TestTrue(TEXT("Finalized result preserves the registered participant id"),
			ExtractionResult.ParticipantId.Value == TEXT("PlayerId:7"));
		TestTrue(TEXT("Finalized result has an idempotency key"), ExtractionResult.IdempotencyKey.IsValid());
		TestTrue(TEXT("Result sequence follows the active raid sequence"), ExtractionResult.FinalizedSequence == 3);
		TestTrue(TEXT("Participant receives its finalized result"),
			FirstParticipant.Extraction->FinalizedResult.ParticipantId.Value == ExtractionResult.ParticipantId.Value &&
			FirstParticipant.Extraction->FinalizedResult.Outcome == EProximaRaidOutcome::Extracted);
		TestFalse(TEXT("Duplicate finalization is rejected while another participant remains"),
			GameMode->FinalizeParticipantOutcomeById(ExtractionResult.ParticipantId, EProximaRaidOutcome::Killed, TEXT("duplicate")));
	}
	else
	{
		AddError(TEXT("Expected exactly one finalized extraction result before resolving the second participant."));
	}

	TestTrue(TEXT("Raid stays active until every registered participant is finalized"),
		GameState->RaidPhase == EProximaRaidPhase::Active);
	FProximaParticipantId SecondParticipantId;
	SecondParticipantId.Value = TEXT("PlayerId:8");
	TestTrue(TEXT("Server can finalize the remaining registered participant"),
		GameMode->FinalizeParticipantOutcomeById(SecondParticipantId, EProximaRaidOutcome::Killed, TEXT("test-elimination")));
	TestTrue(TEXT("Both participant outcomes are retained"), GameState->FinalizedRaidResults.Num() == 2);
	TestTrue(TEXT("Second participant receives its finalized result"),
		SecondParticipant.Extraction->FinalizedResult.ParticipantId.Value == SecondParticipantId.Value &&
		SecondParticipant.Extraction->FinalizedResult.Outcome == EProximaRaidOutcome::Killed);
	TestTrue(TEXT("All finalized participants close and complete the raid"), GameState->RaidPhase == EProximaRaidPhase::Complete);
	TestTrue(TEXT("Raid phase sequence includes activation, closing, and completion"), GameState->RaidSequence == 4);
	TestFalse(TEXT("Completed raid cannot be aborted"), GameMode->AbortRaid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidResultPrivacyAutomationTest,
	"Proxima.Raid.Results.OwnerOnlyReplicationPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidResultPrivacyAutomationTest::RunTest(const FString& Parameters)
{
	FScopedProximaTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidResultPrivacyAutomationWorld")))
	{
		AddError(TEXT("Could not initialize the transient gameplay test world."));
		return false;
	}

	AProximaCharacter* Character = TestWorld.World->SpawnActor<AProximaCharacter>();
	TestNotNull(TEXT("Proxima character is spawned"), Character);
	if (!Character)
	{
		return false;
	}

	UProximaExtractionComponent* Extraction = Character->FindComponentByClass<UProximaExtractionComponent>();
	TestNotNull(TEXT("Character has its extraction/result component"), Extraction);
	if (!Extraction)
	{
		return false;
	}

	TArray<FLifetimeProperty> LifetimeProperties;
	Extraction->GetLifetimeReplicatedProps(LifetimeProperties);
	const FProperty* FinalizedResultProperty = FindFProperty<FProperty>(
		Extraction->GetClass(), FName(TEXT("FinalizedResult")));
	TestNotNull(TEXT("Finalized result is a reflected property"), FinalizedResultProperty);
	if (!FinalizedResultProperty)
	{
		return false;
	}
	TestTrue(TEXT("Finalized result is marked for network replication"),
		FinalizedResultProperty->HasAnyPropertyFlags(CPF_Net));

	const uint16 FinalizedResultRepIndex = FinalizedResultProperty->RepIndex;
	const FLifetimeProperty* FinalizedResultReplication = LifetimeProperties.FindByPredicate(
		[FinalizedResultRepIndex](const FLifetimeProperty& LifetimeProperty)
		{
			return LifetimeProperty.RepIndex == FinalizedResultRepIndex;
		});
	TestNotNull(TEXT("Finalized result participates in replication"), FinalizedResultReplication);
	if (FinalizedResultReplication)
	{
		TestTrue(TEXT("Finalized result replication is owner-only"),
			FinalizedResultReplication->Condition == COND_OwnerOnly);
	}

	const FProperty* PublicRaidResultHistory = FindFProperty<FProperty>(
		AProximaGameState::StaticClass(), FName(TEXT("FinalizedRaidResults")));
	TestNull(TEXT("Raid-wide result history is not a reflected GameState property"), PublicRaidResultHistory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidEliminationLogoutAutomationTest,
	"Proxima.Raid.Results.EliminationAndDisconnect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidEliminationLogoutAutomationTest::RunTest(const FString& Parameters)
{
	FScopedProximaTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidEliminationLogoutAutomationWorld"), true))
	{
		AddError(TEXT("Could not initialize the transient gameplay test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.GetRaidGameMode();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	TestNotNull(TEXT("Raid game mode is installed"), GameMode);
	TestNotNull(TEXT("Raid game state is created"), GameState);
	if (!GameMode || !GameState)
	{
		return false;
	}

	FProximaTestParticipant EliminatedParticipant = SpawnRaidParticipant(TestWorld, 17);
	FProximaTestParticipant DisconnectedParticipant = SpawnRaidParticipant(TestWorld, 18);
	TestNotNull(TEXT("Elimination participant extraction component exists"), EliminatedParticipant.Extraction);
	TestNotNull(TEXT("Disconnect participant extraction component exists"), DisconnectedParticipant.Extraction);
	TestTrue(TEXT("Elimination participant identity binds"), EliminatedParticipant.bIdentityBound);
	TestTrue(TEXT("Disconnect participant identity binds"), DisconnectedParticipant.bIdentityBound);
	if (!EliminatedParticipant.Character || !EliminatedParticipant.Extraction ||
		!DisconnectedParticipant.Controller || !DisconnectedParticipant.Extraction ||
		!EliminatedParticipant.bIdentityBound || !DisconnectedParticipant.bIdentityBound)
	{
		return false;
	}

	TestTrue(TEXT("Raid activates after both participants register"), GameMode->ActivateRaid());

	UProximaHealthComponent* Health = EliminatedParticipant.Character->GetHealthComponent();
	TestNotNull(TEXT("Elimination participant has health"), Health);
	if (!Health)
	{
		return false;
	}

	FFloatProperty* MaxAcceptedDamage = FindFProperty<FFloatProperty>(
		UProximaHealthComponent::StaticClass(), FName(TEXT("MaxAcceptedDamage")));
	TestNotNull(TEXT("Health has a configurable server damage limit"), MaxAcceptedDamage);
	if (!MaxAcceptedDamage)
	{
		return false;
	}
	// Model an approved content-configured limit; production exposes no runtime setter.
	MaxAcceptedDamage->SetPropertyValue_InContainer(Health, 100.0f);
	TestTrue(TEXT("Health initializes on the authoritative character"), Health->InitializeHealth(100.0f));

	AActor* DamageSource = TestWorld.SpawnActor();
	TestNotNull(TEXT("Damage source actor is spawned"), DamageSource);
	if (!DamageSource)
	{
		return false;
	}

	const FGuid DamageTransactionId = FGuid::NewGuid();
	TestTrue(TEXT("Lethal server damage transaction is accepted"),
		Health->ApplyDamageTransaction(DamageTransactionId, DamageSource, 100.0f));
	TestTrue(TEXT("Lethal damage eliminates the character"), Health->IsEliminated() && Health->GetHealth() == 0.0f);
	TestTrue(TEXT("Character elimination finalizes a killed result"),
		GameState->FinalizedRaidResults.Num() == 1 &&
		GameState->FinalizedRaidResults[0].Outcome == EProximaRaidOutcome::Killed);
	TestTrue(TEXT("Elimination result is privately attached to its participant"),
		EliminatedParticipant.Extraction->FinalizedResult.Outcome == EProximaRaidOutcome::Killed &&
		EliminatedParticipant.Extraction->FinalizedResult.ParticipantId.Value == TEXT("PlayerId:17"));
	TestTrue(TEXT("Raid remains active while the other participant is unresolved"),
		GameState->RaidPhase == EProximaRaidPhase::Active);

	TestTrue(TEXT("Repeating the identical damage transaction is idempotent"),
		Health->ApplyDamageTransaction(DamageTransactionId, DamageSource, 100.0f));
	TestTrue(TEXT("Repeated damage does not append another result"), GameState->FinalizedRaidResults.Num() == 1);

	GameMode->Logout(DisconnectedParticipant.Controller);
	TestTrue(TEXT("Logout finalizes the disconnected participant"),
		GameState->FinalizedRaidResults.Num() == 2 &&
		GameState->FinalizedRaidResults[1].Outcome == EProximaRaidOutcome::Disconnected);
	TestTrue(TEXT("Disconnect result uses the server lifecycle reason"),
		GameState->FinalizedRaidResults.Num() == 2 &&
		GameState->FinalizedRaidResults[1].Reason == TEXT("PlayerDisconnected"));
	TestTrue(TEXT("Disconnect result is privately attached to that participant"),
		DisconnectedParticipant.Extraction->FinalizedResult.Outcome == EProximaRaidOutcome::Disconnected &&
		DisconnectedParticipant.Extraction->FinalizedResult.ParticipantId.Value == TEXT("PlayerId:18"));
	TestTrue(TEXT("Raid completes after both outcomes are finalized"), GameState->RaidPhase == EProximaRaidPhase::Complete);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaExtractionValidationAutomationTest,
	"Proxima.Raid.Extraction.InvalidRequestsFailClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaExtractionValidationAutomationTest::RunTest(const FString& Parameters)
{
	FScopedProximaTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaExtractionValidationAutomationWorld"), true))
	{
		AddError(TEXT("Could not initialize the transient gameplay test world."));
		return false;
	}

	AActor* Participant = TestWorld.SpawnActor();
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActor<AProximaExtractionZone>();
	AProximaGameMode* GameMode = TestWorld.GetRaidGameMode();
	UProximaExtractionComponent* Extraction = TestWorld.AddComponent<UProximaExtractionComponent>(Participant);
	TestNotNull(TEXT("Participant actor is spawned"), Participant);
	TestNotNull(TEXT("Extraction zone is spawned"), Zone);
	TestNotNull(TEXT("Raid game mode is installed"), GameMode);
	TestNotNull(TEXT("Extraction component is attached"), Extraction);
	if (!Participant || !Zone || !GameMode || !Extraction)
	{
		return false;
	}

	TestTrue(TEXT("Extraction owner is authoritative in standalone world"), Participant->HasAuthority());
	Extraction->ServerRequestBeginExtraction(nullptr);
	TestTrue(TEXT("Null-zone request leaves extraction inactive"), Extraction->ExtractionState == EProximaExtractionState::Inactive);
	TestTrue(TEXT("Null-zone request does not advance sequence"), Extraction->Sequence == 0);

	Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Unconfigured endpoint request leaves extraction inactive"), Extraction->ExtractionState == EProximaExtractionState::Inactive);
	TestTrue(TEXT("Unconfigured endpoint request does not advance sequence"), Extraction->Sequence == 0);

	Zone->EndpointId.Value = TEXT("test-endpoint");
	Zone->ZoneRadius = 100.0f;
	Zone->HoldDurationSeconds = 1.0f;
	Zone->SetAvailable(true);
	TestTrue(TEXT("Configured endpoint passes endpoint configuration checks"), Zone->IsConfigured());

	TestFalse(TEXT("Participant cannot become eligible without a bound identity"), Extraction->SetParticipantEligible(true));
	TestFalse(TEXT("Invalid participant identity cannot be bound"), Extraction->BindParticipantIdentity(FProximaParticipantId()));
	FProximaParticipantId UnregisteredParticipantId;
	UnregisteredParticipantId.Value = TEXT("unregistered-test-participant");
	TestTrue(TEXT("Valid identity can be bound before registration"), Extraction->BindParticipantIdentity(UnregisteredParticipantId));
	TestFalse(TEXT("A non-pawn actor cannot register as an eligible participant"), Extraction->SetParticipantEligible(true));
	Extraction->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Ineligible participant cannot start extraction"), Extraction->ExtractionState == EProximaExtractionState::Cancelled);
	TestTrue(TEXT("Ineligible extraction records the reason"), Extraction->CancellationReason == TEXT("Ineligible"));
	TestTrue(TEXT("Rejected extraction advances sequence once"), Extraction->Sequence == 1);
	TestFalse(TEXT("Non-pawn participant cannot register or activate the raid"), GameMode->ActivateRaid());
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	TestNotNull(TEXT("Raid game state remains available"), GameState);
	if (GameState)
	{
		TestTrue(TEXT("Failed participant registration leaves the raid waiting"),
			GameState->RaidPhase == EProximaRaidPhase::WaitingPlayers);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaInventoryAmmoAutomationTest,
	"Proxima.Inventory.AmmoReservation.AuthoritativeCommit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaInventoryAmmoAutomationTest::RunTest(const FString& Parameters)
{
	FScopedProximaTestWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaInventoryAmmoAutomationWorld")))
	{
		AddError(TEXT("Could not initialize the transient gameplay test world."));
		return false;
	}

	AActor* Participant = TestWorld.SpawnActor();
	AActor* ContainerActor = TestWorld.SpawnActor();
	UProximaInventoryComponent* Inventory = TestWorld.AddComponent<UProximaInventoryComponent>(Participant);
	UProximaInventoryContainerComponent* Container = TestWorld.AddComponent<UProximaInventoryContainerComponent>(ContainerActor);
	TestNotNull(TEXT("Participant actor is spawned"), Participant);
	TestNotNull(TEXT("Container actor is spawned"), ContainerActor);
	TestNotNull(TEXT("Inventory component is attached"), Inventory);
	TestNotNull(TEXT("Inventory container component is attached"), Container);
	if (!Participant || !ContainerActor || !Inventory || !Container)
	{
		return false;
	}

	TestTrue(TEXT("Inventory owner is authoritative in standalone world"), Participant->HasAuthority());
	const FGuid RaidId = FGuid::NewGuid();
	const FGuid ContainerId = FGuid::NewGuid();
	TestFalse(TEXT("Inventory rejects invalid raid identity"), Inventory->InitializeInventory(FGuid()));
	TestTrue(TEXT("Inventory initializes for a raid"), Inventory->InitializeInventory(RaidId));
	TestFalse(TEXT("Inventory cannot be initialized twice"), Inventory->InitializeInventory(RaidId));
	TestTrue(TEXT("Container initializes for the same raid"), Container->InitializeContainer(ContainerId, RaidId, Participant));

	FProximaInventoryItem Ammo;
	Ammo.InstanceId = FGuid::NewGuid();
	Ammo.DefinitionId = TEXT("ammo.light");
	Ammo.Quantity = 8;
	Ammo.RaidInstanceId = RaidId;
	TestFalse(TEXT("Container rejects an item with mismatched raid identity"), Container->AddItem(FProximaInventoryItem()));
	TestTrue(TEXT("Container accepts a valid ammo stack"), Container->AddItem(Ammo));
	TestTrue(TEXT("Inventory registers the participant-owned container"), Inventory->RegisterContainer(Container));
	TestTrue(TEXT("Container registration is idempotent"), Inventory->RegisterContainer(Container));

	const FGuid FirstReservationId = FGuid::NewGuid();
	const FGuid SecondReservationId = FGuid::NewGuid();
	int32 ReservedQuantity = 0;
	TestTrue(TEXT("Ammo can be reserved"), Inventory->ReserveAmmo(TEXT("ammo.light"), 5, FirstReservationId, ReservedQuantity));
	TestTrue(TEXT("Reservation is capped at requested quantity"), ReservedQuantity == 5);
	TestTrue(TEXT("Repeated reservation request is idempotent"), Inventory->ReserveAmmo(TEXT("ammo.light"), 5, FirstReservationId, ReservedQuantity));
	TestTrue(TEXT("Repeated request returns original reservation"), ReservedQuantity == 5);
	TestTrue(TEXT("A separate reservation can reserve the unreserved remainder"), Inventory->ReserveAmmo(TEXT("ammo.light"), 5, SecondReservationId, ReservedQuantity));
	TestTrue(TEXT("Second reservation is limited to remaining ammo"), ReservedQuantity == 3);

	int32 CommittedQuantity = 0;
	TestTrue(TEXT("First reservation commits"), Inventory->CommitAmmoReservation(FirstReservationId, CommittedQuantity));
	TestTrue(TEXT("First commit consumes its reserved amount"), CommittedQuantity == 5);
	TestTrue(TEXT("Committed ammo is removed from the container stack"), Container->GetItems().Num() == 1 && Container->GetItems()[0].Quantity == 3);
	TestTrue(TEXT("Repeated commit is idempotent"), Inventory->CommitAmmoReservation(FirstReservationId, CommittedQuantity));
	TestTrue(TEXT("Repeated commit does not consume ammo twice"), Container->GetItems().Num() == 1 && Container->GetItems()[0].Quantity == 3);

	TestTrue(TEXT("Second reservation commits the remaining ammo"), Inventory->CommitAmmoReservation(SecondReservationId, CommittedQuantity));
	TestTrue(TEXT("Exhausted stack is removed"), Container->GetItems().IsEmpty());
	TestFalse(TEXT("Invalid operation id cannot reserve ammo"), Inventory->ReserveAmmo(TEXT("ammo.light"), 1, FGuid(), ReservedQuantity));
	TestFalse(TEXT("Non-positive quantity cannot reserve ammo"), Inventory->ReserveAmmo(TEXT("ammo.light"), 0, FGuid::NewGuid(), ReservedQuantity));

	return true;
}

#endif

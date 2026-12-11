#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SphereComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/URL.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Player/ProximaCharacter.h"
#include "UI/ProximaRaidHUD.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"

namespace
{
	struct FScopedRaidClosureWorld
	{
		UWorld* World = nullptr;

		bool Initialize(const FName WorldName)
		{
			World = UWorld::CreateWorld(EWorldType::Game, false, WorldName);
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

		~FScopedRaidClosureWorld()
		{
			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		AProximaCharacter* SpawnParticipant(const FString& Identity)
		{
			if (!World)
			{
				return nullptr;
			}

			APlayerController* Controller = World->SpawnActor<APlayerController>();
			AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
			if (!Controller || !Character)
			{
				return nullptr;
			}

			Controller->InitPlayerState();
			if (!Controller->GetPlayerState<APlayerState>())
			{
				return nullptr;
			}

			Controller->Possess(Character);
			FProximaParticipantId ParticipantId;
			ParticipantId.Value = Identity;
			return Character->BindRaidParticipantIdentity(ParticipantId) ? Character : nullptr;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidNativeClassDefaultsTest,
	"Proxima.Raid.Configuration.NativeClassDefaults",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidNativeClassDefaultsTest::RunTest(const FString& Parameters)
{
	const AProximaGameMode* GameModeDefaults = GetDefault<AProximaGameMode>();
	TestNotNull(TEXT("Raid game mode defaults exist"), GameModeDefaults);
	if (!GameModeDefaults)
	{
		return false;
	}

	TestTrue(TEXT("Raid game mode spawns the native Proxima character"),
		GameModeDefaults->DefaultPawnClass == AProximaCharacter::StaticClass());
	TestTrue(TEXT("Raid game mode uses the native raid HUD"),
		GameModeDefaults->HUDClass == AProximaRaidHUD::StaticClass());
	TestTrue(TEXT("Raid game mode uses its native replicated game state"),
		GameModeDefaults->GameStateClass == AProximaGameState::StaticClass());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidLifecycleTest, "Proxima.Raid.Lifecycle.TerminalFinalizationGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidLifecycleTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("An empty raid cannot complete vacuously"), AProximaGameMode::CanFinalizeRaid(0, 0));
	TestFalse(TEXT("A participant without a result keeps the raid open"), AProximaGameMode::CanFinalizeRaid(1, 0));
	TestFalse(TEXT("A partially finalized roster keeps the raid open"), AProximaGameMode::CanFinalizeRaid(2, 1));
	TestTrue(TEXT("A fully finalized non-empty roster can complete"), AProximaGameMode::CanFinalizeRaid(2, 2));
	TestFalse(TEXT("Result count cannot exceed roster size"), AProximaGameMode::CanFinalizeRaid(1, 2));

	TestTrue(TEXT("Active raids may enter closing"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Closing));
	TestFalse(TEXT("Active raids cannot skip directly to complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Complete));
	TestTrue(TEXT("Only closing raids may complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Closing, EProximaRaidPhase::Complete));
	TestFalse(TEXT("Terminal raids cannot transition again"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Complete, EProximaRaidPhase::Active));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidClosingFinalizationTest,
	"Proxima.Raid.Lifecycle.ClosingFinalizesUnresolvedParticipants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidClosingFinalizationTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidClosingFinalizationWorld")))
	{
		AddError(TEXT("Could not initialize the transient raid test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaCharacter* ExtractedCharacter = TestWorld.SpawnParticipant(TEXT("closing-extracted-participant"));
	AProximaCharacter* ExtractingCharacter = TestWorld.SpawnParticipant(TEXT("closing-extracting-participant"));
	AProximaCharacter* UnresolvedCharacter = TestWorld.SpawnParticipant(TEXT("closing-unresolved-participant"));
	TestNotNull(TEXT("Raid game mode exists"), GameMode);
	TestNotNull(TEXT("Raid game state exists"), GameState);
	TestNotNull(TEXT("Previously extracted participant registers with an explicit identity"), ExtractedCharacter);
	TestNotNull(TEXT("Participant with an incomplete hold registers with an explicit identity"), ExtractingCharacter);
	TestNotNull(TEXT("Unresolved participant registers with an explicit identity"), UnresolvedCharacter);
	if (!GameMode || !GameState || !ExtractedCharacter || !ExtractingCharacter || !UnresolvedCharacter)
	{
		return false;
	}

	UProximaExtractionComponent* ExtractedParticipant = ExtractedCharacter->FindComponentByClass<UProximaExtractionComponent>();
	UProximaExtractionComponent* ExtractingParticipant = ExtractingCharacter->FindComponentByClass<UProximaExtractionComponent>();
	UProximaExtractionComponent* UnresolvedParticipant = UnresolvedCharacter->FindComponentByClass<UProximaExtractionComponent>();
	TestNotNull(TEXT("Previously extracted participant has extraction state"), ExtractedParticipant);
	TestNotNull(TEXT("First participant has extraction state"), ExtractingParticipant);
	TestNotNull(TEXT("Second participant has extraction state"), UnresolvedParticipant);
	if (!ExtractedParticipant || !ExtractingParticipant || !UnresolvedParticipant)
	{
		return false;
	}

	TestTrue(TEXT("Registered participant allows raid activation"), GameMode->ActivateRaid());

	const FTransform CompletedZoneTransform(FRotator::ZeroRotator, ExtractedCharacter->GetActorLocation());
	AProximaExtractionZone* CompletedZone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), CompletedZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("Completed extraction endpoint is created"), CompletedZone);
	if (!CompletedZone || !CompletedZone->TriggerVolume)
	{
		return false;
	}

	CompletedZone->EndpointId.Value = TEXT("completed-test-exit");
	CompletedZone->ZoneRadius = 300.0f;
	CompletedZone->HoldDurationSeconds = 0.01f;
	CompletedZone->FinishSpawning(CompletedZoneTransform);
	CompletedZone->SetAvailable(true);
	CompletedZone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("Previously extracted participant is inside the endpoint"), CompletedZone->IsActorInside(ExtractedCharacter));
	ExtractedParticipant->ServerRequestBeginExtraction(CompletedZone);
	TestWorld.World->Tick(LEVELTICK_All, 0.01f);
	TestWorld.World->Tick(LEVELTICK_All, 0.02f);
	TestTrue(TEXT("A completed extraction is finalized before raid closure"),
		ExtractedParticipant->ExtractionState == EProximaExtractionState::Complete);
	TestTrue(TEXT("Raid remains active while other participants are unresolved"),
		GameState->RaidPhase == EProximaRaidPhase::Active);

	const FTransform ZoneTransform(FRotator::ZeroRotator, ExtractingCharacter->GetActorLocation());
	AProximaExtractionZone* Zone = TestWorld.World->SpawnActorDeferred<AProximaExtractionZone>(
		AProximaExtractionZone::StaticClass(), ZoneTransform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	TestNotNull(TEXT("Incomplete extraction endpoint is created"), Zone);
	if (!Zone || !Zone->TriggerVolume)
	{
		return false;
	}

	Zone->EndpointId.Value = TEXT("closing-test-exit");
	Zone->ZoneRadius = 300.0f;
	Zone->HoldDurationSeconds = 10.0f;
	Zone->FinishSpawning(ZoneTransform);
	Zone->SetAvailable(true);
	Zone->TriggerVolume->UpdateOverlaps();
	TestTrue(TEXT("Participant is inside the extraction endpoint"), Zone->IsActorInside(ExtractingCharacter));
	ExtractingParticipant->ServerRequestBeginExtraction(Zone);
	TestTrue(TEXT("Extraction hold starts"), ExtractingParticipant->ExtractionState == EProximaExtractionState::Starting);
	TestWorld.World->Tick(LEVELTICK_All, 0.01f);
	TestTrue(TEXT("Extraction is still incomplete while holding"), ExtractingParticipant->ExtractionState == EProximaExtractionState::Holding);

	TestTrue(TEXT("Normal closing finalizes every unresolved participant"), GameMode->BeginRaidClosing());
	TestTrue(TEXT("All terminal outcomes complete the raid"), GameState->RaidPhase == EProximaRaidPhase::Complete);
	TestTrue(TEXT("Closing cancels an incomplete extraction hold"),
		ExtractingParticipant->ExtractionState == EProximaExtractionState::Cancelled);
	TestTrue(TEXT("Cancellation identifies normal raid closure"), ExtractingParticipant->CancellationReason == TEXT("RaidClosed"));
	TestTrue(TEXT("Closing preserves a previously finalized extraction"),
		ExtractedParticipant->FinalizedResult.Outcome == EProximaRaidOutcome::Extracted);
	TestTrue(TEXT("Incomplete extraction does not become success"),
		ExtractingParticipant->FinalizedResult.Outcome == EProximaRaidOutcome::Abandoned);
	TestTrue(TEXT("Unresolved participant receives a terminal result"),
		UnresolvedParticipant->FinalizedResult.Outcome == EProximaRaidOutcome::Abandoned);
	TestEqual(TEXT("One result is stored for each registered participant"), GameState->FinalizedRaidResults.Num(), 3);

	TMap<FString, FString> ResultKeysByParticipant;
	for (const FProximaRaidResult& Result : GameState->FinalizedRaidResults)
	{
		if (Result.ParticipantId.Value == TEXT("closing-extracted-participant"))
		{
			TestTrue(TEXT("Normal closure preserves the original extraction result"),
				Result.Outcome == EProximaRaidOutcome::Extracted && Result.Reason == TEXT("ExtractionCompleted"));
		}
		else
		{
			TestTrue(TEXT("Normal closure records abandonment rather than fabricated extraction or abort"),
				Result.Outcome == EProximaRaidOutcome::Abandoned);
			TestTrue(TEXT("Normal closure records the precise unresolved reason"),
				Result.Reason == TEXT("RaidClosedUnextracted"));
		}
		TestTrue(TEXT("Each finalized result has an idempotency key"), Result.IdempotencyKey.IsValid());
		ResultKeysByParticipant.Add(Result.ParticipantId.Value, Result.IdempotencyKey.Value);
	}

	const int32 ClosedSequence = GameState->RaidSequence;
	TestTrue(TEXT("Repeated close is idempotent"), GameMode->BeginRaidClosing());
	TestTrue(TEXT("Transitioning to Closing cannot bypass close finalization"),
		GameMode->TransitionRaidPhase(EProximaRaidPhase::Closing));
	TestEqual(TEXT("Repeated close does not add duplicate results"), GameState->FinalizedRaidResults.Num(), 3);
	TestEqual(TEXT("Repeated close does not advance the terminal lifecycle"), GameState->RaidSequence, ClosedSequence);
	for (const FProximaRaidResult& Result : GameState->FinalizedRaidResults)
	{
		TestTrue(TEXT("Repeated close preserves the original idempotency key"),
			ResultKeysByParticipant.FindRef(Result.ParticipantId.Value) == Result.IdempotencyKey.Value);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidAbortOutcomeTest,
	"Proxima.Raid.Lifecycle.AbortUsesAbortOutcome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidAbortOutcomeTest::RunTest(const FString& Parameters)
{
	FScopedRaidClosureWorld TestWorld;
	if (!TestWorld.Initialize(TEXT("ProximaRaidAbortOutcomeWorld")))
	{
		AddError(TEXT("Could not initialize the transient raid test world."));
		return false;
	}

	AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
	AProximaGameState* GameState = TestWorld.World->GetGameState<AProximaGameState>();
	AProximaCharacter* Character = TestWorld.SpawnParticipant(TEXT("abort-test-participant"));
	TestNotNull(TEXT("Raid game mode exists"), GameMode);
	TestNotNull(TEXT("Raid game state exists"), GameState);
	TestNotNull(TEXT("Participant registers with an explicit identity"), Character);
	if (!GameMode || !GameState || !Character)
	{
		return false;
	}

	TestTrue(TEXT("Registered participant allows raid activation"), GameMode->ActivateRaid());
	TestTrue(TEXT("Abort records the raid failure"), GameMode->AbortRaid());
	TestTrue(TEXT("Raid enters the aborted phase"), GameState->RaidPhase == EProximaRaidPhase::Aborted);
	TestEqual(TEXT("Abort finalizes the participant once"), GameState->FinalizedRaidResults.Num(), 1);
	if (GameState->FinalizedRaidResults.Num() == 1)
	{
		const FProximaRaidResult& Result = GameState->FinalizedRaidResults[0];
		TestTrue(TEXT("Abort uses the aborted outcome"), Result.Outcome == EProximaRaidOutcome::Aborted);
		TestTrue(TEXT("Abort records its specific reason"), Result.Reason == TEXT("RaidAborted"));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidResultPrivacyTest, "Proxima.Raid.Security.ParticipantResultsNotGloballyReflected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidResultPrivacyTest::RunTest(const FString& Parameters)
{
	const FArrayProperty* GlobalResults = FindFProperty<FArrayProperty>(AProximaGameState::StaticClass(), TEXT("FinalizedRaidResults"));
	TestNull(TEXT("Participant results are not reflected on the globally replicated GameState"), GlobalResults);
	return true;
}
#endif

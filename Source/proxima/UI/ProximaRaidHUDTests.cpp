#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaRaidHUD.h"
#include "Engine/URL.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDStatusTest, "Proxima.UI.RaidStatus", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDStatusTest::RunTest(const FString& Parameters)
{
	FProximaRaidHUDStatus Status = FProximaRaidHUDStatus::ReadLocal(nullptr);
	TestEqual(TEXT("Missing raid state is not active"), Status.RaidText(), FString(TEXT("Raid: awaiting state")));
	TestEqual(TEXT("Missing extraction is not an available exit"), Status.ExtractionText(), FString(TEXT("Extraction: awaiting state")));
	TestEqual(TEXT("Missing health is not elimination"), Status.HealthText(), FString(TEXT("Health: awaiting state")));

	Status.bHasRaidState = true;
	Status.RaidPhase = EProximaRaidPhase::Active;
	TestEqual(TEXT("Active phase is shown"), Status.RaidText(), FString(TEXT("Raid: active")));
	Status.RaidPhase = EProximaRaidPhase::Aborted;
	TestEqual(TEXT("Abort is shown"), Status.RaidText(), FString(TEXT("Raid: aborted")));
	Status.RaidPhase = static_cast<EProximaRaidPhase>(255);
	TestEqual(TEXT("Unknown phase fails closed"), Status.RaidText(), FString(TEXT("Raid: unknown")));

	Status.bHasExtractionState = true;
	Status.ExtractionState = EProximaExtractionState::Holding;
	TestEqual(TEXT("Holding is not completion"), Status.ExtractionText(), FString(TEXT("Extraction: holding")));
	Status.ExtractionState = EProximaExtractionState::Cancelled;
	TestEqual(TEXT("Cancellation is visible"), Status.ExtractionText(), FString(TEXT("Extraction: cancelled")));
	Status.ExtractionState = EProximaExtractionState::Complete;
	TestEqual(TEXT("Completion is visible"), Status.ExtractionText(), FString(TEXT("Extraction: complete")));
	Status.ExtractionState = static_cast<EProximaExtractionState>(255);
	TestEqual(TEXT("Unknown extraction fails closed"), Status.ExtractionText(), FString(TEXT("Extraction: unknown")));

	Status.bHasHealth = true;
	TestEqual(TEXT("Uninitialized zero health is not elimination"), Status.HealthText(), FString(TEXT("Health: awaiting state")));
	Status.Health = 42.0f;
	TestEqual(TEXT("Replicated health is shown"), Status.HealthText(), FString(TEXT("Health: 42.0")));
	Status.Health = 0.0f;
	Status.bEliminated = true;
	TestEqual(TEXT("Replicated elimination is shown"), Status.HealthText(), FString(TEXT("Health: eliminated")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDThreatTest, "Proxima.UI.ThreatBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDThreatTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("ProximaHUDThreatTest"));
	if (!TestNotNull(TEXT("Test world exists"), World))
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
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaRaidHUD* HUD = World->SpawnActor<AProximaRaidHUD>();
	AProximaCharacter* First = World->SpawnActor<AProximaCharacter>();
	AProximaCharacter* Second = World->SpawnActor<AProximaCharacter>();
	FBoolProperty* Active = FindFProperty<FBoolProperty>(UProximaThreatWarningComponent::StaticClass(), TEXT("bThreatWarningActive"));
	if (!TestNotNull(TEXT("Controller exists"), Controller) || !TestNotNull(TEXT("HUD exists"), HUD) ||
		!TestNotNull(TEXT("First character exists"), First) || !TestNotNull(TEXT("Second character exists"), Second) ||
		!TestNotNull(TEXT("Replicated warning exists"), Active))
	{
		World->DestroyWorld(false);
		return false;
	}

	HUD->PlayerOwner = Controller;
	Controller->Possess(First);
	UProximaThreatWarningComponent* FirstWarning = First->GetThreatWarningComponent();
	UProximaThreatWarningComponent* SecondWarning = Second->GetThreatWarningComponent();
	if (!TestNotNull(TEXT("First warning exists"), FirstWarning) || !TestNotNull(TEXT("Second warning exists"), SecondWarning))
	{
		World->DestroyWorld(false);
		return false;
	}

	// Simulate the replicated value already arriving before the HUD binds.
	Active->SetPropertyValue_InContainer(FirstWarning, true);
	HUD->RefreshThreatWarningBinding();
	TestTrue(TEXT("Initial active state is read after binding"), HUD->bThreatWarningActive);
	TestTrue(TEXT("Only the possessed character is bound"), HUD->BoundThreatWarning.Get() == FirstWarning);
	Active->SetPropertyValue_InContainer(FirstWarning, false);
	FirstWarning->OnThreatWarningChanged.Broadcast(false);
	TestFalse(TEXT("Inactive event clears the cue"), HUD->bThreatWarningActive);
	Active->SetPropertyValue_InContainer(FirstWarning, true);
	FirstWarning->OnThreatWarningChanged.Broadcast(true);
	TestTrue(TEXT("Active event shows the cue"), HUD->bThreatWarningActive);
	SecondWarning->OnThreatWarningChanged.Broadcast(false);
	TestTrue(TEXT("Another character cannot clear the cue"), HUD->bThreatWarningActive);

	Controller->Possess(Second);
	HUD->RefreshThreatWarningBinding();
	TestFalse(TEXT("Possession change clears the old cue"), HUD->bThreatWarningActive);
	TestTrue(TEXT("New possessed character is bound"), HUD->BoundThreatWarning.Get() == SecondWarning);
	TestFalse(TEXT("Old component was unbound"), FirstWarning->OnThreatWarningChanged.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleThreatWarningChanged));
	FirstWarning->OnThreatWarningChanged.Broadcast(true);
	TestFalse(TEXT("Old character cannot restore the cue"), HUD->bThreatWarningActive);
	Active->SetPropertyValue_InContainer(SecondWarning, true);
	SecondWarning->OnThreatWarningChanged.Broadcast(true);
	TestTrue(TEXT("New character's warning is shown"), HUD->bThreatWarningActive);
	SecondWarning->DestroyComponent();
	HUD->RefreshThreatWarningBinding();
	TestFalse(TEXT("Component teardown clears the cue"), HUD->bThreatWarningActive);
	TestFalse(TEXT("Component teardown clears the binding"), HUD->BoundThreatWarning.IsValid());

	Controller->Possess(First);
	Active->SetPropertyValue_InContainer(FirstWarning, true);
	HUD->RefreshThreatWarningBinding();
	TestTrue(TEXT("Warning rebinds after possession"), HUD->bThreatWarningActive);
	HUD->Destroy();
	TestFalse(TEXT("HUD teardown unbinds the warning"), FirstWarning->OnThreatWarningChanged.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleThreatWarningChanged));
	World->DestroyWorld(false);
	return true;
}

#endif

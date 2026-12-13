#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaRaidHUD.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDStatusTest, "Proxima.UI.RaidStatus", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDStatusTest::RunTest(const FString& Parameters)
{
	FProximaRaidHUDStatus Status = FProximaRaidHUDStatus::ReadLocal(nullptr);
	TestEqual(TEXT("Missing raid state is not active"), Status.RaidText(), FString(TEXT("Raid: awaiting state")));
	TestEqual(TEXT("Missing extraction is not an available exit"), Status.ExtractionText(), FString(TEXT("Extraction: awaiting state")));
	TestEqual(TEXT("Missing health is not elimination"), Status.HealthText(), FString(TEXT("Health: awaiting state")));
	TestEqual(TEXT("Missing weapon is not reported as ready"), Status.WeaponText(), FString(TEXT("Weapon: unavailable")));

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDWeaponTest, "Proxima.UI.WeaponStatusBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDWeaponTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHUDWeaponTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(true)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world exists"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaRaidHUD* HUD = World->SpawnActor<AProximaRaidHUD>();
	AProximaCharacter* First = World->SpawnActor<AProximaCharacter>();
	AProximaCharacter* Second = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Controller exists"), Controller) || !TestNotNull(TEXT("HUD exists"), HUD) ||
		!TestNotNull(TEXT("First character exists"), First) || !TestNotNull(TEXT("Second character exists"), Second))
	{
		World->DestroyWorld(false);
		return false;
	}

	auto Configure = [this](UProximaWeaponComponent* Weapon, const int32 LoadedAmmo)
	{
		return TestNotNull(TEXT("Weapon component exists"), Weapon) &&
			TestTrue(TEXT("Local weapon configuration succeeds"), Weapon->ConfigureWeapon(
				FGuid::NewGuid(), FGuid::NewGuid(), TEXT("TestWeapon"), 4, LoadedAmmo, 0.25f, 1.0f,
				TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
	};
	UProximaWeaponComponent* FirstWeapon = First->GetWeaponComponent();
	UProximaWeaponComponent* SecondWeapon = Second->GetWeaponComponent();
	if (!Configure(FirstWeapon, 3) || !Configure(SecondWeapon, 0))
	{
		World->DestroyWorld(false);
		return false;
	}

	HUD->PlayerOwner = Controller;
	Controller->Possess(First);
	HUD->RefreshWeaponBinding();
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("HUD binds only the possessed weapon"), HUD->BoundWeapon.Get() == FirstWeapon);
	TestTrue(TEXT("Interaction remains bound alongside the weapon"), HUD->BoundInteraction.Get() == First->GetInteractionComponent());
	First->GetInteractionComponent()->OnLootTakeResult.Broadcast(FGuid::NewGuid(), true, TEXT("Accepted"));
	TestEqual(TEXT("Loot feedback is preserved alongside weapon feedback"), HUD->LastLootFeedback, FString(TEXT("Last loot take: accepted")));
	TestEqual(TEXT("Owner sees authoritative loaded rounds"), FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(),
		FString(TEXT("Weapon: ready (3 loaded)")));
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("Empty"));
	TestEqual(TEXT("Rejected empty fire receives clear feedback"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: empty")));
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("UnrecognizedServerReason"));
	TestEqual(TEXT("Unknown result is not echoed into UI"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: not accepted")));
	SecondWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("Accepted"));
	TestEqual(TEXT("Another pawn cannot change local feedback"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: not accepted")));

	Controller->Possess(Second);
	HUD->RefreshWeaponBinding();
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("Possession change binds the new weapon"), HUD->BoundWeapon.Get() == SecondWeapon);
	TestTrue(TEXT("Possession change clears prior feedback"), HUD->LastWeaponFeedback.IsEmpty());
	TestTrue(TEXT("Possession change clears old loot feedback"), HUD->LastLootFeedback.IsEmpty());
	TestTrue(TEXT("Possession change binds the new interaction"), HUD->BoundInteraction.Get() == Second->GetInteractionComponent());
	TestEqual(TEXT("Zero loaded rounds are shown as empty"), FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(),
		FString(TEXT("Weapon: empty (0 loaded)")));
	TestFalse(TEXT("Previous weapon is unbound"), FirstWeapon->OnActionResolved.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleWeaponActionResolved));
	SecondWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("ReloadStarted"));
	TestEqual(TEXT("Reload start is confirmed from the weapon result"), HUD->LastWeaponFeedback,
		FString(TEXT("Last weapon action: reload started")));
	SecondWeapon->DisableWeapon(TEXT("Eliminated"));
	TestEqual(TEXT("Terminal weapon state is visible"), FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(),
		FString(TEXT("Weapon: disabled")));

	SecondWeapon->DestroyComponent();
	HUD->RefreshWeaponBinding();
	TestFalse(TEXT("Component teardown clears the binding"), HUD->BoundWeapon.IsValid());
	TestTrue(TEXT("Component teardown clears stale feedback"), HUD->LastWeaponFeedback.IsEmpty());
	HUD->Destroy();
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDThreatTest, "Proxima.UI.ThreatBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDThreatTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHUDThreatTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(true)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world exists"), World))
	{
		return false;
	}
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDInteractionTest, "Proxima.UI.InteractionBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDInteractionTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHUDInteractionTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(true)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("Test world exists"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();

	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaRaidHUD* HUD = World->SpawnActor<AProximaRaidHUD>();
	AProximaCharacter* First = World->SpawnActor<AProximaCharacter>();
	AProximaCharacter* Second = World->SpawnActor<AProximaCharacter>();
	if (!TestNotNull(TEXT("Controller exists"), Controller) || !TestNotNull(TEXT("HUD exists"), HUD) ||
		!TestNotNull(TEXT("First character exists"), First) || !TestNotNull(TEXT("Second character exists"), Second))
	{
		World->DestroyWorld(false);
		return false;
	}

	TestFalse(TEXT("Search without a local pawn is not dispatched"), HUD->RequestLootSearch());
	HUD->PlayerOwner = Controller;
	Controller->Possess(First);
	UProximaInteractionComponent* FirstInteraction = First->GetInteractionComponent();
	UProximaInteractionComponent* SecondInteraction = Second->GetInteractionComponent();
	if (!TestNotNull(TEXT("First interaction exists"), FirstInteraction) ||
		!TestNotNull(TEXT("Second interaction exists"), SecondInteraction))
	{
		World->DestroyWorld(false);
		return false;
	}

	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("Local interaction is bound"), HUD->BoundInteraction.Get() == FirstInteraction);
	TestTrue(TEXT("No target still dispatches through the interaction API"), HUD->RequestLootSearch());
	TestEqual(TEXT("No target reports unavailable"), HUD->LastLootFeedback, FString(TEXT("Last loot search: unavailable")));
	FirstInteraction->OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::OutOfRange);
	TestEqual(TEXT("Server interaction rejection is shown"), HUD->LastInteractionFeedback, FString(TEXT("Last interaction: out of range")));

	TArray<FProximaLootViewItem> Items;
	FProximaLootViewItem Item;
	Item.ItemId = FGuid::NewGuid();
	Item.DefinitionId = FName(TEXT("PrivateTestItem"));
	Items.Add(Item);
	FirstInteraction->OnLootSearchResult.Broadcast(nullptr, true, true, Items);
	TestEqual(TEXT("A response without a current interaction snapshot is not presented as current"),
		HUD->LastLootFeedback, FString(TEXT("Last loot search: no current view")));
	TestTrue(TEXT("Unconfirmed item data is not retained by the HUD"), HUD->LootSnapshotItems.IsEmpty());
	TArray<FProximaLootViewItem> CurrentLootView;
	TestFalse(TEXT("Blueprint loot panel cannot read an unconfirmed snapshot"), HUD->GetLootSnapshot(CurrentLootView));
	TestTrue(TEXT("Failed snapshot read returns no stale item data"), CurrentLootView.IsEmpty());
	SecondInteraction->OnLootTakeResult.Broadcast(FGuid::NewGuid(), false, FName(TEXT("Unavailable")));
	TestEqual(TEXT("Another character cannot change feedback"), HUD->LastLootFeedback, FString(TEXT("Last loot search: no current view")));

	AProximaLootSource* Source = World->SpawnActor<AProximaLootSource>();
	if (!TestNotNull(TEXT("Loot source exists"), Source))
	{
		World->DestroyWorld(false);
		return false;
	}
	FProximaLootViewItem OtherItem;
	OtherItem.ItemId = FGuid::NewGuid();
	OtherItem.DefinitionId = TEXT("SecondItem");
	Items.Add(OtherItem);
	FirstInteraction->SetInteractionTarget(Source);
	FirstInteraction->CurrentLootSnapshotTarget = Source;
	FirstInteraction->CurrentLootSnapshotId = FGuid::NewGuid();
	FirstInteraction->CurrentLootSnapshotItems = Items;
	FirstInteraction->OnLootSearchResult.Broadcast(Source, true, true, Items);
	HUD->ToggleLootView();
	TestTrue(TEXT("Opening a current snapshot selects its first item"), HUD->SelectedLootItemId == Item.ItemId);
	HUD->MoveLootSelection(1);
	TestTrue(TEXT("Down selects the next item"), HUD->SelectedLootItemId == OtherItem.ItemId);
	HUD->MoveLootSelection(1);
	TestTrue(TEXT("Selection wraps"), HUD->SelectedLootItemId == Item.ItemId);
	HUD->PendingLootOperationId = FGuid::NewGuid();
	const FGuid Pending = HUD->PendingLootOperationId;
	HUD->LastLootFeedback = TEXT("Take requested; awaiting server.");
	HUD->MoveLootSelection(1);
	TestTrue(TEXT("Selection is held while a take is pending"), HUD->SelectedLootItemId == Item.ItemId);
	FirstInteraction->OnLootTakeResult.Broadcast(FGuid::NewGuid(), true, TEXT("Accepted"));
	TestTrue(TEXT("Unrelated results do not complete the pending operation"), HUD->PendingLootOperationId == Pending);
	TestEqual(TEXT("Unrelated results do not report the pending take as accepted"), HUD->LastLootFeedback,
		FString(TEXT("Take requested; awaiting server.")));
	FirstInteraction->OnLootTakeResult.Broadcast(Pending, false, TEXT("Unavailable"));
	TestFalse(TEXT("Matching result clears pending state"), HUD->PendingLootOperationId.IsValid());
	Swap(FirstInteraction->CurrentLootSnapshotItems[0], FirstInteraction->CurrentLootSnapshotItems[1]);
	HUD->RequestSelectedLootTake();
	TestEqual(TEXT("Changed item order cannot dispatch a stale selection"), HUD->LastLootFeedback,
		FString(TEXT("Loot view expired. Close and search again.")));
	TestFalse(TEXT("Stale selection does not leave a pending take"), HUD->PendingLootOperationId.IsValid());

	FirstInteraction->CurrentLootSnapshotItems = Items;
	FirstInteraction->OnLootSearchResult.Broadcast(Source, true, true, Items);
	HUD->MoveLootSelection(1);
	TestTrue(TEXT("A fresh server view permits explicit selection"), HUD->SelectedLootItemId.IsValid());
	FirstInteraction->ClearCurrentLootSnapshot();
	TestFalse(TEXT("Invalidation clears selected item"), HUD->SelectedLootItemId.IsValid());
	HUD->RequestSelectedLootTake();
	TestEqual(TEXT("Invalidated view cannot request a take"), HUD->LastLootFeedback,
		FString(TEXT("Loot view expired. Close and search again.")));
	TestFalse(TEXT("Invalidated data is not exposed"), HUD->GetLootSnapshot(CurrentLootView));
	TestTrue(TEXT("Invalidated data is cleared"), CurrentLootView.IsEmpty());
	HUD->CloseLootView();

	Controller->Possess(Second);
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("New pawn is bound"), HUD->BoundInteraction.Get() == SecondInteraction);
	TestTrue(TEXT("Old feedback is cleared"), HUD->LastInteractionFeedback.IsEmpty() && HUD->LastLootFeedback.IsEmpty());
	TestFalse(TEXT("Old interaction is unbound"), FirstInteraction->OnLootSearchResult.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootSearchResult));
	FirstInteraction->OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::Success);
	TestTrue(TEXT("Old pawn cannot restore feedback"), HUD->LastInteractionFeedback.IsEmpty());
	SecondInteraction->OnLootTakeResult.Broadcast(FGuid::NewGuid(), true, FName(TEXT("Accepted")));
	TestEqual(TEXT("Take result reports server response only"), HUD->LastLootFeedback, FString(TEXT("Last loot take: accepted")));
	SecondInteraction->DestroyComponent();
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("Component teardown clears feedback"), HUD->LastLootFeedback.IsEmpty());
	TestFalse(TEXT("Component teardown clears binding"), HUD->BoundInteraction.IsValid());
	Controller->Possess(First);
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("Interaction rebinds after possession"), HUD->BoundInteraction.Get() == FirstInteraction);
	HUD->Destroy();
	TestFalse(TEXT("HUD teardown unbinds interaction"), FirstInteraction->OnInteractionResult.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleInteractionResult));
	TestFalse(TEXT("HUD teardown unbinds search"), FirstInteraction->OnLootSearchResult.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootSearchResult));
	TestFalse(TEXT("HUD teardown unbinds take"), FirstInteraction->OnLootTakeResult.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootTakeResult));
	World->DestroyWorld(false);
	return true;
}

#endif

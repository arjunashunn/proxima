#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaRaidHUD.h"
#include "UI/ProximaFrontendBetaApi.h"
#include "UI/ProximaFrontendLayout.h"
#include "Combat/ProximaHealthComponent.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendHitTest,
	"Proxima.UI.FrontendHitRegions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendHitTest::RunTest(const FString& Parameters)
{
	FProximaFrontendLayout Layout;
	Layout.CanvasSize = FVector2D(800.0, 600.0);
	Layout.PageTag = 1;
	Layout.ModeTag = 2;
	TestTrue(TEXT("Current page and mode accept pointer input"), Layout.IsCurrent(1, 2));
	TestFalse(TEXT("A stale page cannot accept pointer input"), Layout.IsCurrent(2, 2));
	TestFalse(TEXT("A stale frontend mode cannot accept pointer input"), Layout.IsCurrent(1, 3));
	FVector2D Local;
	TestTrue(TEXT("Split-screen mouse coordinates map to local canvas"),
		FProximaFrontendLayout::ViewportToCanvas(FVector2D(1500, 250), FVector2D(2000, 1000),
			FVector2D(0.5, 0), FVector2D(0.5, 1), FVector2D(1000, 1000), Local));
	TestTrue(TEXT("The local canvas position is correct"), Local.Equals(FVector2D(500, 250)));
	TestFalse(TEXT("A different split-screen player cannot click this canvas"),
		FProximaFrontendLayout::ViewportToCanvas(FVector2D(500, 250), FVector2D(2000, 1000),
			FVector2D(0.5, 0), FVector2D(0.5, 1), FVector2D(1000, 1000), Local));
	TestFalse(TEXT("A zero-sized player viewport cannot accept clicks"),
		FProximaFrontendLayout::ViewportToCanvas(FVector2D(0, 0), FVector2D(2000, 1000),
			FVector2D(0, 0), FVector2D(0, 1), FVector2D(1000, 1000), Local));
	Layout.Add(FBox2D(FVector2D(10.0, 10.0), FVector2D(100.0, 100.0)),
		EProximaFrontendHitAction::Slot, 4);
	Layout.Add(FBox2D(FVector2D(50.0, 50.0), FVector2D(90.0, 90.0)),
		EProximaFrontendHitAction::StashItem, 8);
	Layout.Add(FBox2D(FVector2D(5.0, 5.0), FVector2D(5.0, 20.0)),
		EProximaFrontendHitAction::Save);
	const FProximaFrontendHitRegion* Hit = Layout.HitTest(FVector2D(60.0, 60.0));
	TestTrue(TEXT("Last drawn overlapping control wins"), Hit &&
		Hit->Action == EProximaFrontendHitAction::StashItem && Hit->Index == 8);
	Hit = Layout.HitTest(FVector2D(20.0, 20.0));
	TestTrue(TEXT("Uncovered slot is selectable"), Hit && Hit->Action == EProximaFrontendHitAction::Slot && Hit->Index == 4);
	TestNull(TEXT("Outside and zero-sized controls do not hit"), Layout.HitTest(FVector2D(5.0, 15.0)));
	Layout.Reset();
	TestNull(TEXT("Reset invalidates prior hit regions"), Layout.HitTest(FVector2D(60.0, 60.0)));
	TestTrue(TEXT("Reset invalidates canvas and page/mode tags"),
		Layout.CanvasSize.IsZero() && Layout.PageTag == INDEX_NONE && Layout.ModeTag == INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidHUDStatusTest, "Proxima.UI.RaidStatus", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidHUDStatusTest::RunTest(const FString& Parameters)
{
	FProximaRaidHUDStatus Status = FProximaRaidHUDStatus::ReadLocal(nullptr);
	TestEqual(TEXT("Missing raid state is not active"), Status.RaidText(), FString(TEXT("Raid: awaiting state")));
	TestEqual(TEXT("Missing extraction is not an available exit"), Status.ExtractionText(), FString(TEXT("Extraction: awaiting state")));
	TestTrue(TEXT("Missing extraction has no cancellation instruction"), Status.ExtractionHintText().IsEmpty());
	TestEqual(TEXT("Missing health is not elimination"), Status.HealthText(), FString(TEXT("Health: awaiting state")));
	TestEqual(TEXT("Missing weapon is not reported as ready"), Status.WeaponText(), FString(TEXT("Weapon: unavailable")));
	TestEqual(TEXT("Missing pawn does not imply a stance"), Status.StanceText(), FString(TEXT("Stance: unavailable")));
	TestEqual(TEXT("Owner prediction is distinguished from server state"),
		FProximaRaidHUDStatus::FormatStance(static_cast<uint8>(EProximaPlayerStance::Crouched), true),
		FString(TEXT("Stance: crouched (local prediction)")));
	TestEqual(TEXT("An authoritative stance is labeled as server state"),
		FProximaRaidHUDStatus::FormatStance(static_cast<uint8>(EProximaPlayerStance::Prone), false),
		FString(TEXT("Stance: prone (server state)")));
	TestEqual(TEXT("Unknown stance does not imply standing"),
		FProximaRaidHUDStatus::FormatStance(255, true), FString(TEXT("Stance: unknown")));
	TestEqual(TEXT("Durable ammunition authority failure is explained"),
		FProximaRaidHUDStatus::WeaponActionText(TEXT("DurableAmmoUnavailable")),
		FString(TEXT("Weapon unavailable: persistent ammunition authority is unavailable.")));
	TestEqual(TEXT("Unknown weapon result remains generic"),
		FProximaRaidHUDStatus::WeaponActionText(TEXT("Unknown")), FString(TEXT("Last weapon action: not accepted")));
	TestEqual(TEXT("Unresolved reload action does not claim a committed or cancelled result"),
		FProximaRaidHUDStatus::WeaponActionText(TEXT("ReloadResolutionPending")),
		FString(TEXT("Last reload action: unresolved; no outcome confirmed.")));
	TestTrue(TEXT("No observed reload ID implies no unresolved reload message"), Status.ReloadResolutionText().IsEmpty());
	TestFalse(TEXT("A missing local pawn does not claim an obstructed view"), Status.bLocalViewUnavailable);

	Status.bHasRaidState = true;
	Status.RaidPhase = EProximaRaidPhase::Active;
	TestEqual(TEXT("Active phase is shown"), Status.RaidText(), FString(TEXT("Raid: active")));
	Status.RaidPhase = EProximaRaidPhase::Aborted;
	TestEqual(TEXT("Abort is shown"), Status.RaidText(), FString(TEXT("Raid: aborted")));
	Status.RaidPhase = static_cast<EProximaRaidPhase>(255);
	TestEqual(TEXT("Unknown phase fails closed"), Status.RaidText(), FString(TEXT("Raid: unknown")));

	Status.bHasExtractionState = true;
	Status.ExtractionState = EProximaExtractionState::Starting;
	TestFalse(TEXT("Starting offers a cancellation request"), Status.ExtractionHintText().IsEmpty());
	Status.ExtractionState = EProximaExtractionState::Holding;
	TestEqual(TEXT("Holding is not completion"), Status.ExtractionText(),
		FString(TEXT("Extraction: holding (server state; not yet extracted)")));
	TestEqual(TEXT("Holding exposes a request, not guaranteed cancellation"), Status.ExtractionHintText(),
		FString(TEXT("Interact with the active extraction zone to request cancellation.")));
	Status.ExtractionState = EProximaExtractionState::Cancelled;
	TestEqual(TEXT("Stopped extraction does not assert settlement failed"), Status.ExtractionText(),
		FString(TEXT("Extraction: stopped; settlement outcome may be unconfirmed")));
	Status.ExtractionState = EProximaExtractionState::Settling;
	TestEqual(TEXT("Pending settlement is not presented as extraction success"), Status.ExtractionText(),
		FString(TEXT("Extraction: settlement pending; outcome unconfirmed")));
	TestTrue(TEXT("Settlement offers no cancellation"), Status.ExtractionHintText().IsEmpty());
	Status.ExtractionSettlementFeedback = TEXT("Settlement committed; inventory reconciliation remains unavailable.");
	TestEqual(TEXT("Committed settlement feedback is displayed without inventing reconciliation"),
		Status.ExtractionSettlementText(),
		FString(TEXT("Extraction settlement: Settlement committed; inventory reconciliation remains unavailable.")));
	Status.ExtractionState = EProximaExtractionState::Complete;
	TestEqual(TEXT("Completion is attributed to server state"), Status.ExtractionText(), FString(TEXT("Extraction: complete (server state)")));
	Status.ExtractionSettlementFeedback.Reset();
	TestTrue(TEXT("No replicated settlement feedback is not fabricated"), Status.ExtractionSettlementText().IsEmpty());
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaPrimaryMenuNavigationTest,
	"Proxima.UI.PrimaryMenuNavigation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPrimaryMenuNavigationTest::RunTest(const FString& Parameters)
{
	FProximaPrimaryMenuState State;
	TestTrue(TEXT("Menu starts at the title page"), State.Page == EProximaPrimaryMenuPage::Main);
	TestEqual(TEXT("Menu starts on its first option"), State.SelectedOption, 0);

	State.Move(-1);
	TestEqual(TEXT("Main menu selection wraps upward to quit"), State.SelectedOption, 7);
	TestTrue(TEXT("Quit is a local menu action"), State.Confirm() == EProximaPrimaryMenuAction::Exit);
	TestTrue(TEXT("Quit does not invent a gameplay transition"), State.Page == EProximaPrimaryMenuPage::Main);
	State.SelectedOption = 2;
	TestTrue(TEXT("Traders & Marketplace opens commerce view"), State.Confirm() == EProximaPrimaryMenuAction::TradersMarketplace &&
		State.Page == EProximaPrimaryMenuPage::TradersMarketplace && State.GetActiveHubTab() == 2);
	State.Back();
	State.SelectedOption = 3;
	TestTrue(TEXT("Hideout & Crafting opens hideout view"), State.Confirm() == EProximaPrimaryMenuAction::HideoutCrafting &&
		State.Page == EProximaPrimaryMenuPage::HideoutCrafting && State.GetActiveHubTab() == 3);
	State.Back();
	State.SelectedOption = 5;
	TestTrue(TEXT("Social opens the social & voice page"), State.Confirm() == EProximaPrimaryMenuAction::Social &&
		State.Page == EProximaPrimaryMenuPage::Social && State.GetActiveHubTab() == 5);
	State.Back();

	TestTrue(TEXT("Hub tab selector switches directly to Hideout"),
		State.SelectHubTab(3) == EProximaPrimaryMenuAction::HideoutCrafting &&
		State.Page == EProximaPrimaryMenuPage::HideoutCrafting);
	State.Back();

	State.SelectedOption = 1;
	TestTrue(TEXT("Character entry opens its view"),
		State.Confirm() == EProximaPrimaryMenuAction::CharacterLoadout);
	TestTrue(TEXT("Character view is selected"), State.Page == EProximaPrimaryMenuPage::CharacterLoadout);
	TestTrue(TEXT("A detail view cannot submit another main-menu action"),
		State.Confirm() == EProximaPrimaryMenuAction::None);
	State.Back();
	TestTrue(TEXT("Back returns to the title menu"), State.Page == EProximaPrimaryMenuPage::Main);

	State.SelectedOption = 0;
	TestTrue(TEXT("Deploy entry opens 12-sector raid selection"),
		State.Confirm() == EProximaPrimaryMenuAction::RaidSelection);
	TestEqual(TEXT("Raid catalog selection starts at its first real option"), State.SelectedOption, 0);
	State.Move(-1, 12);
	TestEqual(TEXT("Catalog selection wraps within the supplied option count"), State.SelectedOption, 11);
	State.Page = EProximaPrimaryMenuPage::Loading;
	State.Move(1, 12);
	TestEqual(TEXT("An accepted travel request cannot change its loading selection"), State.SelectedOption, 11);
	TestTrue(TEXT("Loading cannot submit another action"), State.Confirm() == EProximaPrimaryMenuAction::None);
	State.Back();
	TestTrue(TEXT("Loading cannot be dismissed into a false-ready menu"), State.Page == EProximaPrimaryMenuPage::Loading);
	State.Page = EProximaPrimaryMenuPage::RaidSelection;
	State.SelectedOption = 2;
	State.Move(1, 0);
	TestEqual(TEXT("An empty catalog clears a stale selection"), State.SelectedOption, 0);
	TestEqual(TEXT("Live NPC status text reports On Station"),
		FProximaRaidHUDStatus::ShipboardNpcStatusText(EProximaShipboardNpcStatus::OnStation),
		FString(TEXT("Shipboard Dispatch: Iven Daro ON STATION")));
	TestEqual(TEXT("Eliminated NPC status text reports Security Probation"),
		FProximaRaidHUDStatus::ShipboardNpcStatusText(EProximaShipboardNpcStatus::Eliminated),
		FString(TEXT("Shipboard Dispatch: Iven Daro ELIMINATED (Security Probation)")));
	TestEqual(TEXT("Lower conduit deck maps cleanly"),
		FProximaRaidHUDStatus::FormatDeckIndicator(25.0f), FString(TEXT("DECK 0 — LOWER CONDUIT")));
	TestEqual(TEXT("Main workfloor deck maps cleanly"),
		FProximaRaidHUDStatus::FormatDeckIndicator(220.0f), FString(TEXT("DECK 1 — MAIN WORKFLOOR")));
	TestEqual(TEXT("Upper gantry deck maps cleanly"),
		FProximaRaidHUDStatus::FormatDeckIndicator(600.0f), FString(TEXT("DECK 2 — UPPER GANTRY")));
	TestEqual(TEXT("Overhead scaffolding deck maps cleanly"),
		FProximaRaidHUDStatus::FormatDeckIndicator(950.0f), FString(TEXT("DECK 3 — OVERHEAD SCAFFOLDING")));
	TestEqual(TEXT("Boss phase thresholds map accurately"),
		FProximaRaidHUDStatus::FormatBossPhase(0.85f), FString(TEXT("PHASE I")));
	TestEqual(TEXT("Boss mid phase maps accurately"),
		FProximaRaidHUDStatus::FormatBossPhase(0.50f), FString(TEXT("PHASE II")));
	TestEqual(TEXT("Boss final phase maps accurately"),
		FProximaRaidHUDStatus::FormatBossPhase(0.20f), FString(TEXT("PHASE III")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaDiscardConfirmationTest,
	"Proxima.UI.DiscardConfirmation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaDiscardConfirmationTest::RunTest(const FString& Parameters)
{
	FProximaDiscardConfirmation Confirmation;
	TestTrue(TEXT("A clean profile leaves immediately"), Confirmation.Confirm(EProximaDiscardAction::Back, false));
	TestFalse(TEXT("Dirty edits require confirmation"), Confirmation.Confirm(EProximaDiscardAction::Back, true));
	TestFalse(TEXT("A different action cannot reuse the previous confirmation"),
		Confirmation.Confirm(EProximaDiscardAction::Refresh, true));
	TestTrue(TEXT("Repeating the same action confirms discarding edits"),
		Confirmation.Confirm(EProximaDiscardAction::Refresh, true));
	TestFalse(TEXT("Confirmation is consumed after use"), Confirmation.Confirm(EProximaDiscardAction::Refresh, true));
	Confirmation.Reset();
	TestFalse(TEXT("Other interaction cancels a pending confirmation"),
		Confirmation.Confirm(EProximaDiscardAction::Refresh, true));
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

	UProximaWeaponComponent* FirstWeapon = First->GetWeaponComponent();
	UProximaWeaponComponent* SecondWeapon = Second->GetWeaponComponent();
	FEnumProperty* StateProperty = FindFProperty<FEnumProperty>(UProximaWeaponComponent::StaticClass(), TEXT("State"));
	FIntProperty* AmmoProperty = FindFProperty<FIntProperty>(UProximaWeaponComponent::StaticClass(), TEXT("LoadedAmmo"));
	FStructProperty* ReloadIdProperty = FindFProperty<FStructProperty>(UProximaWeaponComponent::StaticClass(), TEXT("ActiveReloadOperationId"));
	if (!TestNotNull(TEXT("First weapon exists"), FirstWeapon) || !TestNotNull(TEXT("Second weapon exists"), SecondWeapon) ||
		!TestNotNull(TEXT("Replicated state property exists"), StateProperty) || !TestNotNull(TEXT("Replicated ammo property exists"), AmmoProperty) ||
		!TestNotNull(TEXT("Replicated reload operation property exists"), ReloadIdProperty))
	{
		World->DestroyWorld(false);
		return false;
	}
	TestFalse(TEXT("Real configuration fails without durable ammunition authority"), FirstWeapon->ConfigureWeapon(
		FGuid::NewGuid(), FGuid::NewGuid(), TEXT("TestWeapon"), 4, 3, 0.25f, 1.0f,
		TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
	auto SetPresentationFixture = [StateProperty, AmmoProperty](UProximaWeaponComponent* Weapon, int32 LoadedAmmo)
	{
		StateProperty->GetUnderlyingProperty()->SetIntPropertyValue(
			StateProperty->ContainerPtrToValuePtr<void>(Weapon), static_cast<int64>(EProximaWeaponState::Ready));
		AmmoProperty->SetPropertyValue_InContainer(Weapon, LoadedAmmo);
	};
	SetPresentationFixture(FirstWeapon, 3);
	SetPresentationFixture(SecondWeapon, 0);

	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	HUD->PlayerOwner = Controller;
	Controller->Possess(First);
	HUD->RefreshWeaponBinding();
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("HUD binds only the possessed weapon"), HUD->BoundWeapon.Get() == FirstWeapon);
	TestTrue(TEXT("Interaction remains bound alongside the weapon"), HUD->BoundInteraction.Get() == First->GetInteractionComponent());
	AProximaExtractionZone* Zone = World->SpawnActor<AProximaExtractionZone>();
	if (TestNotNull(TEXT("Extraction zone fixture exists"), Zone))
	{
		First->GetInteractionComponent()->OnInteractionResult.Broadcast(Zone, EProximaInteractionResult::Success);
		TestEqual(TEXT("An extraction interaction acknowledgement is not extraction completion"), HUD->LastInteractionFeedback,
			FString(TEXT("Last extraction interaction: acknowledged; check server extraction state.")));
		First->GetInteractionComponent()->OnInteractionResult.Broadcast(Zone, EProximaInteractionResult::Unauthorized);
		TestEqual(TEXT("Rejected extraction interaction remains visible"), HUD->LastInteractionFeedback,
			FString(TEXT("Last extraction interaction: not permitted")));
	}
	HUD->PendingLootOperationId = FGuid::NewGuid();
	First->GetInteractionComponent()->OnLootTakeResult.Broadcast(HUD->PendingLootOperationId, true, TEXT("Accepted"));
	TestEqual(TEXT("Loot feedback is preserved alongside weapon feedback"), HUD->LastLootFeedback, FString(TEXT("Last loot take: accepted")));
	TestEqual(TEXT("Owner sees presentation fixture loaded rounds"), FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(),
		FString(TEXT("Weapon state: ready (3 loaded; fire server-checked)")));
	TestEqual(TEXT("Authority-owned local stance is not labeled predicted"),
		FProximaRaidHUDStatus::ReadLocal(Controller).StanceText(), FString(TEXT("Stance: standing (server state)")));
	FGuid* ReloadId = ReloadIdProperty->ContainerPtrToValuePtr<FGuid>(FirstWeapon);
	*ReloadId = FGuid::NewGuid();
	TestEqual(TEXT("Retained reload ID is presented as unresolved, not committed"),
		FProximaRaidHUDStatus::ReadLocal(Controller).ReloadResolutionText(),
		FString(TEXT("Reload: local operation unresolved; no outcome confirmed.")));
	StateProperty->GetUnderlyingProperty()->SetIntPropertyValue(
		StateProperty->ContainerPtrToValuePtr<void>(FirstWeapon), static_cast<int64>(EProximaWeaponState::Disabled));
	TestFalse(TEXT("Disabled weapon still shows its unresolved reload ID"),
		FProximaRaidHUDStatus::ReadLocal(Controller).ReloadResolutionText().IsEmpty());
	StateProperty->GetUnderlyingProperty()->SetIntPropertyValue(
		StateProperty->ContainerPtrToValuePtr<void>(FirstWeapon), static_cast<int64>(EProximaWeaponState::Unconfigured));
	TestFalse(TEXT("Unconfigured weapon still shows its unresolved reload ID"),
		FProximaRaidHUDStatus::ReadLocal(Controller).ReloadResolutionText().IsEmpty());
	SetPresentationFixture(FirstWeapon, 3);
	FirstWeapon->UnregisterComponent();
	TestTrue(TEXT("Unregistered weapon cannot expose a stale reload ID"),
		FProximaRaidHUDStatus::ReadLocal(Controller).ReloadResolutionText().IsEmpty());
	FirstWeapon->RegisterComponent();
	ReloadId->Invalidate();
	AmmoProperty->SetPropertyValue_InContainer(FirstWeapon, -1);
	TestEqual(TEXT("Invalid ammo cannot be presented as an empty magazine"),
		FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(), FString(TEXT("Weapon: ammo state unavailable")));
	AmmoProperty->SetPropertyValue_InContainer(FirstWeapon, 3);
	FirstWeapon->UnregisterComponent();
	TestEqual(TEXT("An unregistered weapon is not shown as a current magazine"),
		FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(), FString(TEXT("Weapon: unavailable")));
	FirstWeapon->RegisterComponent();
	UProximaHealthComponent* Health = First->GetHealthComponent();
	UProximaExtractionComponent* Extraction = First->FindComponentByClass<UProximaExtractionComponent>();
	if (TestNotNull(TEXT("Health component exists"), Health) && TestNotNull(TEXT("Extraction component exists"), Extraction))
	{
		Health->UnregisterComponent();
		Extraction->UnregisterComponent();
		const FProximaRaidHUDStatus Unregistered = FProximaRaidHUDStatus::ReadLocal(Controller);
		TestFalse(TEXT("Unregistered health is not current"), Unregistered.bHasHealth);
		TestFalse(TEXT("Unregistered extraction state is not current"), Unregistered.bHasExtractionState);
		Health->RegisterComponent();
		Extraction->RegisterComponent();
	}
	UCapsuleComponent* Capsule = First->GetCapsuleComponent();
	if (TestNotNull(TEXT("Local character capsule exists"), Capsule))
	{
		const float OriginalRadius = Capsule->GetUnscaledCapsuleRadius();
		const float OriginalHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
		Capsule->SetCapsuleSize(1.0f, 1.0f);
		TestTrue(TEXT("Invalid local view origin produces a warning"), FProximaRaidHUDStatus::ReadLocal(Controller).bLocalViewUnavailable);
		Capsule->SetCapsuleSize(OriginalRadius, OriginalHalfHeight);
	}
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("Empty"));
	TestEqual(TEXT("Rejected empty fire receives clear feedback"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: empty")));
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("DurableAmmoUnavailable"));
	TestEqual(TEXT("Unavailable durable ammo is explained"), HUD->LastWeaponFeedback,
		FString(TEXT("Weapon unavailable: persistent ammunition authority is unavailable.")));
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("ReloadResolutionPending"));
	TestEqual(TEXT("Pending reload response remains unconfirmed"), HUD->LastWeaponFeedback,
		FString(TEXT("Last reload action: unresolved; no outcome confirmed.")));
	FirstWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("UnrecognizedServerReason"));
	TestEqual(TEXT("Unknown result is not echoed into UI"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: not accepted")));
	SecondWeapon->OnActionResolved.Broadcast(FGuid::NewGuid(), TEXT("Accepted"));
	TestEqual(TEXT("Another pawn cannot change local feedback"), HUD->LastWeaponFeedback, FString(TEXT("Last weapon action: not accepted")));

	*ReloadId = FGuid::NewGuid();
	Controller->Possess(Second);
	HUD->RefreshWeaponBinding();
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("Possession change binds the new weapon"), HUD->BoundWeapon.Get() == SecondWeapon);
	TestTrue(TEXT("Previous pawn reload state is not shown for the new owner"),
		FProximaRaidHUDStatus::ReadLocal(Controller).ReloadResolutionText().IsEmpty());
	TestTrue(TEXT("Possession change clears prior feedback"), HUD->LastWeaponFeedback.IsEmpty());
	TestTrue(TEXT("Possession change clears old loot feedback"), HUD->LastLootFeedback.IsEmpty());
	TestTrue(TEXT("Possession change binds the new interaction"), HUD->BoundInteraction.Get() == Second->GetInteractionComponent());
	TestEqual(TEXT("Zero loaded rounds are shown as empty"), FProximaRaidHUDStatus::ReadLocal(Controller).WeaponText(),
		FString(TEXT("Weapon state: empty (0 loaded)")));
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

	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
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
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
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
	TestEqual(TEXT("Server interaction rejection is shown"), HUD->LastInteractionFeedback,
		FString(TEXT("Last interaction response [target unavailable]: out of range")));
	FirstInteraction->OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::Obstructed);
	TestEqual(TEXT("Server door obstruction is shown distinctly"), HUD->LastInteractionFeedback,
		FString(TEXT("Last interaction response [target unavailable]: door obstructed")));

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
	FirstInteraction->OnInteractionResult.Broadcast(Source, EProximaInteractionResult::OutOfRange);
	TestTrue(TEXT("Interaction responses identify their target without claiming request order"),
		HUD->LastInteractionFeedback.Contains(Source->GetName()) && HUD->LastInteractionFeedback.StartsWith(TEXT("Last interaction response")));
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
	HUD->PendingLootItemId = Item.ItemId;
	HUD->PendingLootSource = Source;
	HUD->LastLootFeedback = TEXT("Take requested; awaiting server.");
	HUD->MoveLootSelection(1);
	TestTrue(TEXT("Selection is held while a take is pending"), HUD->SelectedLootItemId == Item.ItemId);
	FirstInteraction->OnLootTakeProgress.Broadcast(FGuid::NewGuid(), TEXT("DurableCommitRetryable"));
	TestFalse(TEXT("Progress for another operation cannot enable retry"), HUD->bLootTakeRetryable);
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("DurableCommitPending"));
	TestTrue(TEXT("Durable commit progress retains the operation and does not report completion"),
		HUD->PendingLootOperationId == Pending && !HUD->bLootTakeRetryable &&
		HUD->LastLootFeedback.Contains(TEXT("pending")));
	TestFalse(TEXT("A duplicate take while pending is suppressed"), HUD->RequestLootTake(0));
	TestTrue(TEXT("A duplicate take does not mint another operation"), HUD->PendingLootOperationId == Pending);
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("DurableCommitRetryable"));
	TestTrue(TEXT("Retryable progress preserves the original operation"), HUD->bLootTakeRetryable && HUD->PendingLootOperationId == Pending);
	FirstInteraction->ClearCurrentLootSnapshot();
	TestTrue(TEXT("Browse invalidation does not complete the take"), HUD->PendingLootOperationId == Pending);
	TestFalse(TEXT("Retry requires a fresh snapshot"), HUD->RetryPendingLootTake());
	TestTrue(TEXT("A blocked retry keeps the original operation"), HUD->PendingLootOperationId == Pending);
	FirstInteraction->CurrentLootSnapshotTarget = Source;
	FirstInteraction->CurrentLootSnapshotId = FGuid::NewGuid();
	FirstInteraction->CurrentLootSnapshotItems = Items;
	FirstInteraction->OnLootSearchResult.Broadcast(Source, true, true, Items);
	TestTrue(TEXT("A fresh view of the same source and item enables retry"), HUD->bLootRetrySnapshotReady);
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("SourceUnavailable"));
	TestTrue(TEXT("Unavailable source remains unresolved, not rejected"),
		HUD->PendingLootOperationId == Pending && !HUD->bLootTakeRetryable && HUD->LastLootFeedback.Contains(TEXT("unresolved")));
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("OperationItemConflict"));
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("DurableCommitRetryable"));
	TestTrue(TEXT("Operation/item conflict remains unresolved and cannot be made retryable by later progress"),
		HUD->PendingLootOperationId == Pending && HUD->bLootOperationConflict && !HUD->bLootTakeRetryable);
	TestFalse(TEXT("Operation/item conflict cannot be retried locally"), HUD->RetryPendingLootTake());
	HUD->SelectedLootItemId = Item.ItemId;
	HUD->LastLootFeedback = TEXT("Take requested; awaiting server.");
	FirstInteraction->OnLootTakeResult.Broadcast(FGuid::NewGuid(), true, TEXT("Accepted"));
	TestTrue(TEXT("Unrelated results do not complete the pending operation"), HUD->PendingLootOperationId == Pending);
	TestEqual(TEXT("Unrelated results do not report the pending take as accepted"), HUD->LastLootFeedback,
		FString(TEXT("Take requested; awaiting server.")));
	FirstInteraction->OnLootTakeResult.Broadcast(Pending, false, TEXT("Unavailable"));
	TestFalse(TEXT("Matching result clears pending state"), HUD->PendingLootOperationId.IsValid());
	TestFalse(TEXT("Terminal result clears operation conflict"), HUD->bLootOperationConflict);
	FirstInteraction->OnLootTakeProgress.Broadcast(Pending, TEXT("DurableCommitRetryable"));
	TestFalse(TEXT("Late progress cannot revive a terminal operation"), HUD->PendingLootOperationId.IsValid());
	TestEqual(TEXT("Late progress does not replace terminal feedback"), HUD->LastLootFeedback,
		FString(TEXT("Last loot take: unavailable")));
	FirstInteraction->OnLootTakeResult.Broadcast(Pending, true, TEXT("Accepted"));
	TestEqual(TEXT("A duplicate or late success cannot replace terminal feedback"), HUD->LastLootFeedback,
		FString(TEXT("Last loot take: unavailable")));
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
	const FGuid RecoverySession = FGuid::NewGuid();
	FirstInteraction->InteractionSessionId = RecoverySession;
	FirstInteraction->ConfirmedRecoverySession = RecoverySession;
	FirstInteraction->RecoveryReadyController = Controller;
	FirstInteraction->RecoveryReadyLocalPlayer = Controller->GetLocalPlayer();
	FProximaLootRecoveryUpdate Recovery;
	Recovery.OperationId = FGuid::NewGuid();
	Recovery.ItemId = Item.ItemId;
	Recovery.Status = EProximaLootRecoveryStatus::Pending;
	Recovery.Reason = TEXT("Pending");
	HUD->PendingLootOperationId = Recovery.OperationId;
	HUD->PendingLootItemId = Recovery.ItemId;
	HUD->bLootTakeRetryable = true;
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestTrue(TEXT("An update absent from the session snapshot is ignored"), HUD->bLootTakeRetryable);
	FirstInteraction->CurrentLootRecoveryUpdates.Add(Recovery.OperationId, Recovery);
	HUD->PendingLootItemId = FGuid::NewGuid();
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestTrue(TEXT("A mismatched recovery item cannot change the pending take"), HUD->bLootTakeRetryable);
	HUD->PendingLootItemId = Recovery.ItemId;
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestTrue(TEXT("Recovered pending status remains nonterminal"), HUD->PendingLootOperationId == Recovery.OperationId && !HUD->bLootTakeRetryable);
	Recovery.Status = EProximaLootRecoveryStatus::Conflict;
	Recovery.Reason = TEXT("Conflict");
	FirstInteraction->CurrentLootRecoveryUpdates.Add(Recovery.OperationId, Recovery);
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestTrue(TEXT("Recovery conflict remains unresolved"), HUD->PendingLootOperationId == Recovery.OperationId &&
		HUD->LastLootFeedback.Contains(TEXT("reconciliation")));
	FirstInteraction->OnLootTakeProgress.Broadcast(Recovery.OperationId, TEXT("DurableCommitRetryable"));
	TestFalse(TEXT("Retryable progress cannot override a recovery conflict"), HUD->bLootTakeRetryable);
	TestFalse(TEXT("A conflict cannot be retried locally"), HUD->RetryPendingLootTake());
	Recovery.Status = EProximaLootRecoveryStatus::Committed;
	Recovery.Reason = TEXT("Committed");
	FirstInteraction->CurrentLootRecoveryUpdates.Add(Recovery.OperationId, Recovery);
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestFalse(TEXT("A matching committed receipt completes the pending operation"), HUD->PendingLootOperationId.IsValid());
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestFalse(TEXT("A repeated committed receipt does not revive an operation"), HUD->PendingLootOperationId.IsValid());
	FProximaLootRecoveryUpdate OtherRecovery = Recovery;
	OtherRecovery.OperationId = FGuid::NewGuid();
	OtherRecovery.Status = EProximaLootRecoveryStatus::Rejected;
	FirstInteraction->CurrentLootRecoveryUpdates.Add(OtherRecovery.OperationId, OtherRecovery);
	HUD->PendingLootOperationId = OtherRecovery.OperationId;
	HUD->PendingLootItemId = OtherRecovery.ItemId;
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(Recovery.OperationId, Recovery.ItemId, Recovery.Status, Recovery.Reason);
	TestTrue(TEXT("An unrelated recovery does not resolve the tracked take"), HUD->PendingLootOperationId == OtherRecovery.OperationId);
	FirstInteraction->OnLootRecoveryUpdate.Broadcast(OtherRecovery.OperationId, OtherRecovery.ItemId, OtherRecovery.Status, OtherRecovery.Reason);
	TestFalse(TEXT("A matching rejection resolves the tracked take without acceptance"), HUD->PendingLootOperationId.IsValid());
	TestEqual(TEXT("A rejected receipt is not presented as accepted"), HUD->LastLootFeedback, FString(TEXT("Last loot take: unavailable")));
	OtherRecovery.OperationId = FGuid::NewGuid();
	OtherRecovery.Status = EProximaLootRecoveryStatus::Pending;
	FirstInteraction->CurrentLootRecoveryUpdates.Add(OtherRecovery.OperationId, OtherRecovery);
	HUD->LootSnapshotTarget = Source;
	HUD->LootSnapshotItems = Items;
	TestFalse(TEXT("An unresolved recovered item cannot be submitted as a new operation"), HUD->RequestLootTake(0));
	TestFalse(TEXT("The blocked recovered item did not mint an operation"), HUD->PendingLootOperationId.IsValid());
	TestTrue(TEXT("The recovered item block explains reconciliation"), HUD->LastLootFeedback.Contains(TEXT("recovery unresolved")));
	TArray<FProximaLootRecoveryUpdate> RecoveryUpdates;
	TestTrue(TEXT("The local recovery view is available"), HUD->GetLootRecoveryUpdates(RecoveryUpdates));
	TestEqual(TEXT("Multiple recovered operations remain visible"), RecoveryUpdates.Num(), 3);
	HUD->MoveLootRecoveryPage(1);
	TestEqual(TEXT("Recovery view pages across operations"), HUD->LootRecoveryOffset, 1);
	HUD->ClearInteractionBinding();
	HUD->RefreshInteractionBinding();
	HUD->GetLootRecoveryUpdates(RecoveryUpdates);
	TestEqual(TEXT("Late binding reads the current recovery snapshot"), RecoveryUpdates.Num(), 3);
	FirstInteraction->ConfirmedRecoverySession.Invalidate();
	HUD->GetLootRecoveryUpdates(RecoveryUpdates);
	TestTrue(TEXT("Losing the recovery session hides its old snapshot"), RecoveryUpdates.IsEmpty());
	FirstInteraction->ConfirmedRecoverySession = RecoverySession;
	HUD->CloseLootView();

	Controller->Possess(Second);
	HUD->RefreshInteractionBinding();
	TestTrue(TEXT("New pawn is bound"), HUD->BoundInteraction.Get() == SecondInteraction);
	HUD->GetLootRecoveryUpdates(RecoveryUpdates);
	TestTrue(TEXT("Recovery updates from the previous pawn are not exposed"), RecoveryUpdates.IsEmpty());
	TestTrue(TEXT("Old feedback is cleared"), HUD->LastInteractionFeedback.IsEmpty() && HUD->LastLootFeedback.IsEmpty());
	TestFalse(TEXT("Old interaction is unbound"), FirstInteraction->OnLootSearchResult.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootSearchResult));
	FirstInteraction->OnInteractionResult.Broadcast(nullptr, EProximaInteractionResult::Success);
	TestTrue(TEXT("Old pawn cannot restore feedback"), HUD->LastInteractionFeedback.IsEmpty());
	SecondInteraction->OnLootTakeResult.Broadcast(FGuid::NewGuid(), true, FName(TEXT("Accepted")));
	TestTrue(TEXT("Unsolicited take success is not presented as a local operation"), HUD->LastLootFeedback.IsEmpty());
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
	TestFalse(TEXT("HUD teardown unbinds progress"), FirstInteraction->OnLootTakeProgress.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootTakeProgress));
	TestFalse(TEXT("HUD teardown unbinds recovery"), FirstInteraction->OnLootRecoveryUpdate.IsAlreadyBound(HUD, &AProximaRaidHUD::HandleLootRecoveryUpdate));
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaBetaApiParsersTest, "Proxima.UI.BetaApiParsers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaBetaApiParsersTest::RunTest(const FString& Parameters)
{
	auto ParseObj = [](const FString& Json) -> TSharedPtr<FJsonObject>
	{
		TSharedPtr<FJsonObject> Obj;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Obj);
		return Obj;
	};

	FProximaBetaWallet Wallet;
	TestFalse(TEXT("Malformed wallet fails closed"), Wallet.Read(ParseObj(TEXT("{\"ok\":true}"))));
	TestTrue(TEXT("Live wallet response parses credits and XP"),
		Wallet.Read(ParseObj(TEXT("{\"ok\":true,\"credits\":4250,\"operator_level\":7,\"xp\":320,\"next_level_xp\":1000}"))) &&
		Wallet.Credits == 4250 && Wallet.OperatorLevel == 7 && Wallet.CurrentXp == 320);

	TArray<FProximaBetaHideoutStation> Stations;
	TestTrue(TEXT("Hideout stations parse from service payload"),
		FProximaBetaApiBridge::ParseHideoutStations(ParseObj(
			TEXT("{\"ok\":true,\"stations\":[{\"station_id\":\"workbench\",\"display_name\":\"Workbench\",\"level\":2,\"max_level\":5,\"passive_bonus\":\"+10% craft speed\",\"upgrade_cost_credits\":500}]}")), Stations) &&
		Stations.Num() == 1 && Stations[0].Level == 2 && Stations[0].UpgradeCostCredits == 500);

	FProximaBetaCraftingCatalog Crafting;
	TestTrue(TEXT("Paginated crafting catalog parses total recipe count"),
		Crafting.Read(ParseObj(
			TEXT("{\"ok\":true,\"total\":1024,\"page\":1,\"total_pages\":128,\"recipes\":[{\"recipe_id\":\"r1\",\"display_name\":\"Rivet Pack\",\"station_id\":\"workbench\",\"output_quantity\":2,\"craftable\":true}]}"))) &&
		Crafting.TotalCount == 1024 && Crafting.Recipes.Num() == 1 && Crafting.Recipes[0].bCraftable);

	FProximaBetaQuestCatalog Quests;
	TestTrue(TEXT("Paginated 500+ quest catalog parses rewards and claimable state"),
		Quests.Read(ParseObj(
			TEXT("{\"ok\":true,\"total\":512,\"page\":1,\"total_pages\":64,\"quests\":[{\"quest_id\":\"q1\",\"title\":\"Clear Conduit\",\"tier\":\"beginning\",\"status\":\"claimable\",\"claimable\":true,\"reward_credits\":300,\"reward_xp\":150}]}"))) &&
		Quests.TotalCount == 512 && Quests.Quests.Num() == 1 && Quests.Quests[0].bClaimable);

	TArray<FProximaBetaFactionStanding> Factions;
	TestTrue(TEXT("Faction standings parse rank and unlocked trader tier"),
		FProximaBetaApiBridge::ParseFactionStandings(ParseObj(
			TEXT("{\"ok\":true,\"factions\":[{\"faction_id\":\"hull_wardens\",\"display_name\":\"Hull Wardens\",\"standing\":240,\"next_rank_threshold\":500,\"rank_label\":\"Trusted\",\"unlocked_trader_tier\":2}]}")), Factions) &&
		Factions.Num() == 1 && Factions[0].UnlockedTraderTier == 2);

	FProximaBetaInsuranceState Insurance;
	TestTrue(TEXT("Insurance policies parse active and claimable counts"),
		Insurance.Read(ParseObj(
			TEXT("{\"ok\":true,\"estimated_premium_credits\":180,\"policies\":[{\"policy_id\":\"p1\",\"status\":\"RETURNED\",\"claimable\":true}]}"))) &&
		Insurance.ClaimableCount == 1 && Insurance.EstimatedPremiumCredits == 180);

	FProximaBetaVoiceState Voice;
	TestTrue(TEXT("Voice session parses channel and cycles cleanly"),
		Voice.Read(ParseObj(TEXT("{\"ok\":true,\"channel\":\"proximity\",\"push_to_talk\":true,\"connected\":true}"))) &&
		Voice.DisplayChannelUpper() == TEXT("PROXIMITY") && Voice.NextChannel() == TEXT("squad"));

	TArray<FProximaBetaWorldEvent> Events;
	TestTrue(TEXT("Dynamic shipboard events parse active countdown"),
		FProximaBetaApiBridge::ParseWorldEvents(ParseObj(
			TEXT("{\"ok\":true,\"events\":[{\"event_id\":\"e1\",\"title\":\"Coolant Surge\",\"sector_id\":\"ship_reclamation_plant\",\"remaining_seconds\":180,\"active\":true}]}")), Events) &&
		Events.Num() == 1 && Events[0].RemainingSeconds == 180);

	return true;
}

#endif

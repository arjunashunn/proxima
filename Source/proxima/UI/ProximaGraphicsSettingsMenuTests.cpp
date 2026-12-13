#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaGraphicsSettingsMenu.h"

#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"
#include "Loot/ProximaLootSource.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UI/ProximaRaidHUD.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGraphicsMenuStateTest,
	"Proxima.UI.GraphicsSettings.EditAndConflict", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGraphicsMenuStateTest::RunTest(const FString& Parameters)
{
	FProximaPlayerGraphicsSettings Initial;
	Initial.FrameRateLimit = 73.0f;
	Initial.OverallQuality = -1;
	Initial.QualityLevels = { 0, 1 };
	Initial.ResolutionQuality = 80.0f;
	FProximaGraphicsMenuState State;
	State.Reset(Initial);
	TestFalse(TEXT("Opening has no edits"), State.HasChanges());
	State.Adjust(1);
	TestTrue(TEXT("VSync edit is pending"), State.HasChanges());

	FProximaPlayerGraphicsSettings Current = Initial;
	Current.FrameRateLimit = 90.0f;
	Current.QualityLevels = { 2, 1 };
	FProximaPlayerGraphicsSettings Request;
	TestTrue(TEXT("Unedited external fields can be merged"), State.BuildRequest(Current, Request));
	TestTrue(TEXT("VSync edit retained"), Request.bVSync);
	TestEqual(TEXT("Concurrent frame limit retained"), Request.FrameRateLimit, 90.0f);
	TestEqual(TEXT("Custom quality stays custom"), Request.OverallQuality, -1);
	TestTrue(TEXT("Concurrent custom levels retained"), Request.QualityLevels == Current.QualityLevels);
	Current.bVSync = true;
	TestFalse(TEXT("Concurrent edit to the same field conflicts"), State.BuildRequest(Current, Request));

	State.Reset(Initial);
	State.Move(1);
	State.Adjust(1);
	TestEqual(TEXT("Non-preset limit can be adjusted upward"), State.Edited.FrameRateLimit, 120.0f);
	State.Adjust(-1);
	TestEqual(TEXT("Limit can be adjusted downward"), State.Edited.FrameRateLimit, 60.0f);
	State.Move(1);
	State.Adjust(1);
	TestEqual(TEXT("Custom quality can select a preset"), State.Edited.OverallQuality, 0);
	Current = Initial;
	Current.QualityLevels[0] = 2;
	TestFalse(TEXT("Different custom levels conflict even when both report custom"), State.BuildRequest(Current, Request));
	Current = Initial;
	Current.ResolutionQuality = 90.0f;
	TestFalse(TEXT("Changed custom resolution scale conflicts"), State.BuildRequest(Current, Request));
	Current = Initial;
	TestTrue(TEXT("Unchanged source permits the edit"), State.BuildRequest(Current, Request));
	TestEqual(TEXT("Selected quality is in request"), Request.OverallQuality, 0);
	State.Reset(Initial);
	TestFalse(TEXT("Reset discards edits"), State.HasChanges());
	TestEqual(TEXT("Non-preset frame limit is preserved"), State.Edited.FrameRateLimit, 73.0f);
	State.Move(-1);
	TestTrue(TEXT("Navigation wraps to apply"), State.Selected == EProximaGraphicsMenuRow::Apply);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGraphicsMenuInputTest,
	"Proxima.UI.GraphicsSettings.InputLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGraphicsMenuInputTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Input lifecycle requires a rendering-capable session; not exercised under NullRHI."));
		return true;
	}
	if (!TestNotNull(TEXT("Engine exists"), GEngine))
	{
		return false;
	}
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaGraphicsMenuInputTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false)
		.RequiresHitProxies(false)
		.CreatePhysicsScene(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false));
	if (!TestNotNull(TEXT("World exists"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaRaidHUD* HUD = World->SpawnActor<AProximaRaidHUD>();
	if (!TestNotNull(TEXT("Controller exists"), Controller) || !TestNotNull(TEXT("HUD exists"), HUD))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	HUD->PlayerOwner = Controller;
	UProximaGraphicsSettingsMenu* Menu = HUD->FindComponentByClass<UProximaGraphicsSettingsMenu>();
	if (!TestNotNull(TEXT("HUD owns menu"), Menu))
	{
		World->DestroyWorld(false);
		return false;
	}
	Menu->RefreshInput();
	if (!TestNotNull(TEXT("Local input installed"), Menu->MenuInput.Get()))
	{
		World->DestroyWorld(false);
		return false;
	}
	UInputComponent* MenuInput = Menu->MenuInput;
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Source = World->SpawnActor<AProximaLootSource>();
	if (!TestNotNull(TEXT("Character exists"), Character) || !TestNotNull(TEXT("Loot source exists"), Source))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Possess(Character);
	UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
	if (!TestNotNull(TEXT("Interaction exists"), Interaction))
	{
		World->DestroyWorld(false);
		return false;
	}
	HUD->RefreshInteractionBinding();
	Interaction->SetInteractionTarget(Source);
	FProximaLootViewItem FirstItem;
	FirstItem.ItemId = FGuid::NewGuid();
	FirstItem.DefinitionId = TEXT("First");
	FProximaLootViewItem SecondItem;
	SecondItem.ItemId = FGuid::NewGuid();
	SecondItem.DefinitionId = TEXT("Second");
	const TArray<FProximaLootViewItem> Items{ FirstItem, SecondItem };
	Interaction->CurrentLootSnapshotTarget = Source;
	Interaction->CurrentLootSnapshotId = FGuid::NewGuid();
	Interaction->CurrentLootSnapshotItems = Items;
	Interaction->OnLootSearchResult.Broadcast(Source, true, true, Items);
	TestTrue(TEXT("Input is on the controller stack"), Controller->IsInputComponentInStack(MenuInput));
	Menu->RefreshInput();
	TestTrue(TEXT("Repeated refresh retains input"), Menu->MenuInput == MenuInput);
	UInputComponent* Gameplay = NewObject<UInputComponent>(Controller);
	int32 GameplayPresses = 0;
	FInputKeyBinding GameplayBinding(FInputChord(EKeys::E), IE_Pressed);
	GameplayBinding.KeyDelegate.GetDelegateForManualSet().BindLambda([&GameplayPresses]() { ++GameplayPresses; });
	Gameplay->KeyBindings.Add(MoveTemp(GameplayBinding));
	const TArray<UInputComponent*> Stack{ Gameplay, MenuInput };
	const FInputDeviceId Keyboard = FInputDeviceId::CreateFromInternalId(0);
	auto Key = [Controller, Keyboard](FKey PressedKey, EInputEvent Event)
	{
		Controller->PlayerInput->InputKey(FInputKeyParams(PressedKey, Event, Event == IE_Pressed ? 1.0 : 0.0, PressedKey.IsGamepadKey(), Keyboard));
	};
	auto Process = [Controller, &Stack]() { Controller->PlayerInput->ProcessInputStack(Stack, 1.0f / 60.0f, false); };
	Key(EKeys::E, IE_Pressed);
	Process();
	TestEqual(TEXT("Closed menu leaves gameplay input available"), GameplayPresses, 1);
	Key(EKeys::E, IE_Released);
	Key(EKeys::F1, IE_Pressed);
	Process();
	TestTrue(TEXT("F1 opens the menu"), Menu->bOpen);
	TestFalse(TEXT("No game instance reports unavailable rather than success"), Menu->bAvailable);
	TestTrue(TEXT("Open menu blocks lower input"), MenuInput->bBlockInput);
	Key(EKeys::F1, IE_Released);
	Key(EKeys::E, IE_Pressed);
	Process();
	TestEqual(TEXT("Open menu prevents gameplay key"), GameplayPresses, 1);
	Key(EKeys::E, IE_Released);
	Key(EKeys::Escape, IE_Pressed);
	Process();
	TestFalse(TEXT("Escape closes even when settings unavailable"), Menu->bOpen);
	TestFalse(TEXT("Closing releases the input block"), MenuInput->bBlockInput);
	Key(EKeys::Escape, IE_Released);
	Key(EKeys::E, IE_Pressed);
	Process();
	TestEqual(TEXT("Gameplay input resumes"), GameplayPresses, 2);
	Key(EKeys::E, IE_Released);
	Key(EKeys::Gamepad_Special_Right, IE_Pressed);
	Process();
	TestTrue(TEXT("Gamepad menu button opens"), Menu->bOpen);
	Key(EKeys::Gamepad_Special_Right, IE_Released);
	Key(EKeys::Gamepad_Special_Left, IE_Pressed);
	Process();
	TestFalse(TEXT("Loot cannot open over graphics settings"), HUD->IsLootViewOpen());
	TestTrue(TEXT("Graphics stays open when loot toggle is pressed"), Menu->bOpen);
	Key(EKeys::Gamepad_Special_Left, IE_Released);
	Key(EKeys::Escape, IE_Pressed);
	Process();
	TestFalse(TEXT("Escape closes settings"), Menu->bOpen);
	Key(EKeys::Escape, IE_Released);
	Key(EKeys::Tab, IE_Pressed);
	Process();
	TestTrue(TEXT("Tab opens loot view"), HUD->IsLootViewOpen());
	TestTrue(TEXT("Loot view blocks gameplay input"), MenuInput->bBlockInput);
	Key(EKeys::Tab, IE_Released);
	Key(EKeys::Down, IE_Pressed);
	Process();
	TestTrue(TEXT("Keyboard navigation selects next item"), HUD->SelectedLootItemId == SecondItem.ItemId);
	Key(EKeys::Down, IE_Released);
	Key(EKeys::Gamepad_DPad_Up, IE_Pressed);
	Process();
	TestTrue(TEXT("D-pad navigation selects previous item"), HUD->SelectedLootItemId == FirstItem.ItemId);
	Key(EKeys::Gamepad_DPad_Up, IE_Released);
	Key(EKeys::Enter, IE_Pressed);
	Process();
	TestTrue(TEXT("Take key dispatches or receives a server rejection"), HUD->PendingLootOperationId.IsValid() ||
		HUD->LastLootFeedback == TEXT("Last loot take: unavailable"));
	Key(EKeys::Enter, IE_Released);
	Interaction->ClearCurrentLootSnapshot();
	Key(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed);
	Process();
	TestEqual(TEXT("Gamepad take refuses an invalidated view"), HUD->LastLootFeedback,
		FString(TEXT("Loot view expired. Close and search again.")));
	Key(EKeys::Gamepad_FaceButton_Bottom, IE_Released);
	Key(EKeys::E, IE_Pressed);
	Process();
	TestEqual(TEXT("Loot view prevents gameplay interaction"), GameplayPresses, 2);
	Key(EKeys::E, IE_Released);
	Key(EKeys::F1, IE_Pressed);
	Process();
	TestFalse(TEXT("Opening settings closes loot view"), HUD->IsLootViewOpen());
	TestTrue(TEXT("F1 opens settings from loot"), Menu->bOpen);
	Key(EKeys::F1, IE_Released);
	Key(EKeys::Escape, IE_Pressed);
	Process();
	Key(EKeys::Escape, IE_Released);
	Key(EKeys::Gamepad_Special_Left, IE_Pressed);
	Process();
	TestTrue(TEXT("Gamepad back opens loot"), HUD->IsLootViewOpen());
	Key(EKeys::Gamepad_Special_Left, IE_Released);
	Key(EKeys::Gamepad_FaceButton_Right, IE_Pressed);
	Process();
	TestFalse(TEXT("Gamepad east closes loot"), HUD->IsLootViewOpen());
	TestFalse(TEXT("Closing loot restores gameplay input"), MenuInput->bBlockInput);
	Key(EKeys::Gamepad_FaceButton_Right, IE_Released);
	Key(EKeys::Gamepad_Special_Right, IE_Pressed);
	Process();
	TestTrue(TEXT("Settings can be reopened after loot"), Menu->bOpen);
	HUD->bShowHUD = false;
	Menu->RefreshInput();
	TestFalse(TEXT("Hiding the HUD closes the menu"), Menu->bOpen);
	TestFalse(TEXT("Hiding the HUD removes menu input"), Controller->IsInputComponentInStack(MenuInput));
	HUD->bShowHUD = true;
	Menu->RefreshInput();
	MenuInput = Menu->MenuInput;
	TestTrue(TEXT("Showing the HUD restores menu input"), Controller->IsInputComponentInStack(MenuInput));
	HUD->Destroy();
	TestFalse(TEXT("HUD teardown removes menu input"), Controller->IsInputComponentInStack(MenuInput));
	Controller->Player = nullptr;
	World->DestroyWorld(false);
	return true;
}

#endif

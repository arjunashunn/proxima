#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaGraphicsSettingsMenu.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Accessibility/ProximaCaptionsComponent.h"
#include "AI/ProximaCivilianActor.h"
#include "Components/InputComponent.h"
#include "Dom/JsonObject.h"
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
#include "Player/ProximaCharacterMovement.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UI/ProximaFrontEndHUD.h"
#include "UI/ProximaRaidHUD.h"
#include "UObject/UnrealType.h"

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAccessibilityMenuTextTest,
	"Proxima.UI.GraphicsSettings.AccessibleMenuText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAccessibilityMenuTextTest::RunTest(const FString& Parameters)
{
	FProximaPlayerGraphicsSettings Initial;
	FProximaGraphicsMenuState State;
	State.Reset(Initial, 125);
	State.Move(-1);
	State.Move(-1);
	State.Move(-1);
	TestTrue(TEXT("Text size is before Language"), State.Selected == EProximaGraphicsMenuRow::MenuTextSize);
	State.Adjust(1);
	TestEqual(TEXT("Text size increases"), State.EditedMenuTextScale, 150);
	TestTrue(TEXT("Text edit is pending"), State.HasChanges());
	TestFalse(TEXT("Text edit does not change graphics"), State.HasGraphicsChanges());
	TestTrue(TEXT("Unchanged source permits text edit"), State.CanMergeMenuTextScale(125));
	TestFalse(TEXT("Concurrent text edit conflicts"), State.CanMergeMenuTextScale(200));
	State.Adjust(1);
	State.Adjust(1);
	TestEqual(TEXT("Text choices wrap"), State.EditedMenuTextScale, 100);
	State.Adjust(-1);
	TestEqual(TEXT("Text choices wrap backward"), State.EditedMenuTextScale, 200);
	State.Reset(Initial, 125);
	TestFalse(TEXT("Reset discards text edits"), State.HasChanges());
	TestTrue(TEXT("Unedited external text size is preserved"), State.CanMergeMenuTextScale(200));
	TestTrue(TEXT("Supported size is valid"), ProximaAccessibility::IsValidMenuTextScale(200));
	TestFalse(TEXT("Unsupported size is rejected"), ProximaAccessibility::IsValidMenuTextScale(175));
	State.Reset(Initial, 175);
	TestEqual(TEXT("Invalid stored size falls back safely"), State.EditedMenuTextScale, 100);
	State.Reset(Initial, 125, nullptr, false);
	State.Adjust(1);
	TestFalse(TEXT("Unavailable graphics cannot be edited"), State.HasGraphicsChanges());
	State.Selected = EProximaGraphicsMenuRow::MenuTextSize;
	State.Adjust(1);
	TestTrue(TEXT("Text size remains editable without graphics"), State.HasChanges());
	TestEqual(TEXT("Text size still advances without graphics"), State.EditedMenuTextScale, 150);
	State.Selected = EProximaGraphicsMenuRow::Captions;
	State.Adjust(1);
	TestTrue(TEXT("Captions can be enabled"), State.bEditedCaptions);
	TestTrue(TEXT("Unchanged caption source permits edit"), State.CanMergeCaptions(false));
	TestFalse(TEXT("Concurrent caption edit conflicts"), State.CanMergeCaptions(true));
	State.Reset(Initial, 100, nullptr, false, FString(), TArray<FString>(), true);
	TestTrue(TEXT("Stored caption preference loads"), State.bEditedCaptions);
	State.Adjust(1);
	TestTrue(TEXT("Unavailable graphics does not change caption preference"), State.bEditedCaptions);
	State.Selected = EProximaGraphicsMenuRow::FieldOfView;
	State.Adjust(1);
	TestEqual(TEXT("Camera FOV can be selected without graphics"), State.EditedFieldOfView, 75);
	TestTrue(TEXT("Unchanged FOV permits edit"), State.CanMergeFieldOfView(0));
	TestFalse(TEXT("Concurrent FOV edit conflicts"), State.CanMergeFieldOfView(90));
	State.Selected = EProximaGraphicsMenuRow::MouseSensitivity;
	State.Adjust(1);
	TestEqual(TEXT("Mouse sensitivity steps upward"), State.EditedMouseSensitivity, 125);
	TestTrue(TEXT("Unchanged sensitivity permits edit"), State.CanMergeMouseSensitivity(100));
	TestFalse(TEXT("Concurrent sensitivity edit conflicts"), State.CanMergeMouseSensitivity(150));
	State.Reset(Initial, 100, nullptr, false, FString(), TArray<FString>(), false, 0, false);
	State.Selected = EProximaGraphicsMenuRow::Captions;
	State.Adjust(1);
	TestFalse(TEXT("Unavailable captions cannot be enabled"), State.bEditedCaptions);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAccessibilityLanguageMenuTest,
	"Proxima.UI.GraphicsSettings.LanguageControls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAccessibilityLanguageMenuTest::RunTest(const FString& Parameters)
{
	FProximaPlayerGraphicsSettings Graphics;
	const TArray<FString> Languages{ TEXT("en"), TEXT("es"), TEXT("fr") };
	FProximaGraphicsMenuState State;
	State.Reset(Graphics, 100, nullptr, false, TEXT("en"), Languages);
	State.Selected = EProximaGraphicsMenuRow::Language;
	State.Adjust(1);
	TestEqual(TEXT("Language advances"), State.EditedLanguage, FString(TEXT("es")));
	TestTrue(TEXT("Language edit is pending"), State.HasLanguageChanges());
	TestTrue(TEXT("Unchanged source permits language edit"), State.CanMergeLanguage(TEXT("en")));
	TestFalse(TEXT("Concurrent language edit conflicts"), State.CanMergeLanguage(TEXT("fr")));
	State.Adjust(-1);
	State.Adjust(-1);
	TestEqual(TEXT("Language choices wrap"), State.EditedLanguage, FString(TEXT("fr")));
	State.Reset(Graphics, 100, nullptr, false, TEXT("unknown"), Languages);
	State.Selected = EProximaGraphicsMenuRow::Language;
	State.Adjust(1);
	TestFalse(TEXT("Missing current language cannot be edited"), State.HasLanguageChanges());
	TestTrue(TEXT("Unedited external language is preserved"), State.CanMergeLanguage(TEXT("es")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAccessibilityAudioMenuTest,
	"Proxima.UI.GraphicsSettings.AudioControls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAccessibilityAudioMenuTest::RunTest(const FString& Parameters)
{
	FProximaPlayerGraphicsSettings Graphics;
	FProximaAudioSettings Audio;
	Audio.Master = 0.55f;
	Audio.Music = 0.3f;
	Audio.Dialogue = 0.4f;
	FProximaGraphicsMenuState State;
	State.Reset(Graphics, 100, &Audio);
	State.Selected = EProximaGraphicsMenuRow::MasterVolume;
	State.Adjust(1);
	TestEqual(TEXT("Non-preset volume moves to next step"), State.EditedAudio.Master, 0.6f);
	TestTrue(TEXT("Audio edit is pending"), State.HasAudioChanges());
	TestFalse(TEXT("Audio edit does not modify graphics"), State.HasGraphicsChanges());

	FProximaAudioSettings Current = Audio;
	Current.UI = 0.5f;
	Current.Music = 0.2f;
	Current.Dialogue = 0.7f;
	FProximaAudioSettings Request;
	TestTrue(TEXT("Unedited external audio settings merge"), State.BuildAudioRequest(Current, Request));
	TestEqual(TEXT("Edited master retained"), Request.Master, 0.6f);
	TestEqual(TEXT("External UI retained"), Request.UI, 0.5f);
	TestEqual(TEXT("External music retained"), Request.Music, 0.2f);
	TestEqual(TEXT("External dialogue retained"), Request.Dialogue, 0.7f);
	Current.Master = 0.7f;
	TestFalse(TEXT("Concurrent edited gain conflicts"), State.BuildAudioRequest(Current, Request));
	State.Reset(Graphics);
	State.Selected = EProximaGraphicsMenuRow::WorldVolume;
	State.Adjust(-1);
	TestFalse(TEXT("Missing audio is not editable"), State.HasAudioChanges());
	TestFalse(TEXT("Missing audio cannot build request"), State.BuildAudioRequest(Audio, Request));
	State.Reset(Graphics, 100, &Audio);
	State.Selected = EProximaGraphicsMenuRow::UIVolume;
	State.Adjust(1);
	TestEqual(TEXT("Gain remains clamped at maximum"), State.EditedAudio.UI, 1.0f);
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
	TestNotNull(TEXT("HUD owns caption presenter"), HUD->FindComponentByClass<UProximaCaptionsComponent>());
	Menu->RefreshInput();
	if (!TestNotNull(TEXT("Local input installed"), Menu->MenuInput.Get()))
	{
		World->DestroyWorld(false);
		return false;
	}
	UInputComponent* MenuInput = Menu->MenuInput;
	Menu->OpenFromMenu();
	TestTrue(TEXT("Primary menu can open the real graphics settings view"), Menu->IsOpen());
	TestTrue(TEXT("Opened settings block lower-priority gameplay input"), MenuInput->bBlockInput);
	Menu->CloseFromMenu();
	TestFalse(TEXT("Primary menu can return from settings"), Menu->IsOpen());
	TestFalse(TEXT("Closing settings restores lower-priority input"), MenuInput->bBlockInput);
	Menu->OpenFromMenu();
	FProximaPlayerGraphicsSettings EditableSettings;
	Menu->State.Reset(EditableSettings);
	Menu->bAvailable = true;
	Menu->State.Adjust(1);
	TestFalse(TEXT("First close asks before discarding settings"), Menu->RequestCloseFromMenu());
	TestTrue(TEXT("Settings remain open and retain their input block on confirmation"), Menu->bOpen && MenuInput->bBlockInput);
	Menu->Down();
	TestTrue(TEXT("Navigation clears the canceled discard warning"), Menu->Feedback.IsEmpty());
	TestFalse(TEXT("Navigation cancels an outstanding discard confirmation"), Menu->RequestCloseFromMenu());
	TestTrue(TEXT("Second close explicitly discards pending settings"), Menu->RequestCloseFromMenu());
	TestFalse(TEXT("Confirmed settings close releases gameplay input"), MenuInput->bBlockInput);
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaLootSource* Source = World->SpawnActor<AProximaLootSource>();
	if (!TestNotNull(TEXT("Character exists"), Character) || !TestNotNull(TEXT("Loot source exists"), Source))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Possess(Character);
	UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(Character->GetCharacterMovement());
	if (TestNotNull(TEXT("Character movement exists"), Movement))
	{
		Movement->RequestRun(true);
		Menu->Toggle();
		TestEqual(TEXT("Opening graphics cancels held run intent"), Movement->GetDesiredIntent(),
			UProximaCharacterMovement::EncodeIntent(0, false));
		Menu->Close();
		Movement->RequestRun(true);
		Menu->ToggleLoot();
		TestEqual(TEXT("Opening loot cancels held run intent"), Movement->GetDesiredIntent(),
			UProximaCharacterMovement::EncodeIntent(0, false));
		Menu->ToggleLoot();
	}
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
	const TArray<FString> Languages{ TEXT("en"), TEXT("es"), TEXT("fr") };
	Menu->State.Reset(EditableSettings, 100, nullptr, false, TEXT("en"), Languages);
	Menu->State.Selected = EProximaGraphicsMenuRow::MenuTextSize;
	Menu->bAvailable = true;
	Key(EKeys::Gamepad_DPad_Down, IE_Pressed);
	Process();
	TestTrue(TEXT("D-pad selects the language row"), Menu->State.Selected == EProximaGraphicsMenuRow::Language);
	Key(EKeys::Gamepad_DPad_Down, IE_Released);
	Key(EKeys::Gamepad_DPad_Right, IE_Pressed);
	Process();
	TestEqual(TEXT("D-pad adjusts language"), Menu->State.EditedLanguage, FString(TEXT("es")));
	Key(EKeys::Gamepad_DPad_Right, IE_Released);
	Menu->bAvailable = false;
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
	Menu->ToggleLoot();
	TestTrue(TEXT("Reopened loot blocks gameplay"), HUD->IsLootViewOpen() && MenuInput->bBlockInput);
	HUD->CloseLootView();
	TestFalse(TEXT("Directly closing loot releases gameplay input"), MenuInput->bBlockInput);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFrontendModeInputTest,
	"Proxima.UI.FrontendModeInput", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFrontendModeInputTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender() || !GEngine)
	{
		AddWarning(TEXT("Frontend input transitions require a rendering-capable session."));
		return true;
	}
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaFrontendModeInput"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("World exists"), World))
	{
		return false;
	}
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	APlayerController* Controller = World->SpawnActor<APlayerController>();
	AProximaFrontEndHUD* HUD = World->SpawnActor<AProximaFrontEndHUD>();
	AProximaGameState* State = World->SpawnActor<AProximaGameState>();
	if (!TestNotNull(TEXT("Controller exists"), Controller) || !TestNotNull(TEXT("HUD exists"), HUD) ||
		!TestNotNull(TEXT("Game state exists"), State))
	{
		World->DestroyWorld(false);
		return false;
	}
	Controller->Player = NewObject<ULocalPlayer>(GEngine);
	Controller->PlayerInput = NewObject<UPlayerInput>(Controller);
	HUD->PlayerOwner = Controller;
	World->SetGameState(State);
	Controller->bShowMouseCursor = false;
	State->FrontendMode = EProximaFrontendMode::Title;
	TestFalse(TEXT("Title is not a terminal result"), FProximaFrontendTerminalView::FromState(State).bVisible);
	HUD->RefreshPrimaryMenuInput();
	UInputComponent* Input = HUD->PrimaryMenuInput;
	if (!TestNotNull(TEXT("Title installs menu input"), Input))
	{
		Controller->Player = nullptr;
		World->DestroyWorld(false);
		return false;
	}
	TestTrue(TEXT("Title input blocks gameplay"), Controller->IsInputComponentInStack(Input) && Input->bBlockInput);
	TestTrue(TEXT("Title input makes the pointer visible"), Controller->bShowMouseCursor);
	UProximaGraphicsSettingsMenu* SettingsMenu = HUD->FindComponentByClass<UProximaGraphicsSettingsMenu>();
	if (TestNotNull(TEXT("Title has graphics settings"), SettingsMenu))
	{
		SettingsMenu->RefreshInput();
		HUD->OpenGraphicsSettingsFromMenu();
		HUD->RefreshPrimaryMenuInput();
		TestFalse(TEXT("Primary input yields while settings are open"), Input->bBlockInput);
		SettingsMenu->Toggle();
		TestTrue(TEXT("Settings toggle immediately restores title input blocking"), Input->bBlockInput);
	}
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::CharacterLoadout;
	HUD->Frontend.bFrontendDataAvailable = true;
	HUD->Frontend.bFrontendProfileEdited = true;
	HUD->Frontend.bFrontendRequestPending = true;
	HUD->Frontend.PrimaryMenuFeedback = TEXT("Saving loadout; waiting for service confirmation.");
	HUD->AcceptPrimaryMenuSelection();
	HUD->MovePrimaryMenu(1);
	TestEqual(TEXT("Repeated input cannot erase pending save feedback"), HUD->Frontend.PrimaryMenuFeedback,
		FString(TEXT("Saving loadout; waiting for service confirmation.")));
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Leaving a pending save explains that it may still complete"),
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("may complete")) && HUD->Frontend.bFrontendRequestPending);
	HUD->MovePrimaryMenu(1);
	HUD->AcceptPrimaryMenuSelection();
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Ignored pending input preserves the leave confirmation"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Main);
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	HUD->Frontend.bFrontendRequestPending = true;
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("A pending mission request warns before leaving without edits"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders &&
		HUD->Frontend.bFrontendRequestPending && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("may complete")));
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Leaving pending service request invalidates its local view"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Main && !HUD->Frontend.bFrontendRequestPending);
	TestTrue(TEXT("Leaving a pending request retains reconciliation guidance"),
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("may still complete")) && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("Refresh")));
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::RaidSelection;
	HUD->Frontend.PrimaryMenuFeedback = TEXT("Raid catalog unavailable.");
	HUD->MovePrimaryMenu(1);
	TestEqual(TEXT("Navigation cannot erase an unavailable raid catalog message"),
		HUD->Frontend.PrimaryMenuFeedback, FString(TEXT("Raid catalog unavailable.")));
	HUD->Frontend.bFrontendRaidMapsAvailable = true;
	FProximaFrontendRaidMapChoice FirstRaid;
	FirstRaid.MapId = FName(TEXT("ship_maintenance_bay"));
	FProximaFrontendRaidMapChoice SecondRaid;
	SecondRaid.MapId = FName(TEXT("ship_transit_concourse"));
	HUD->Frontend.FrontendRaidMaps.Maps = { FirstRaid, SecondRaid };
	HUD->MovePrimaryMenu(1);
	TestEqual(TEXT("Raid navigation selects only an authenticated list index"), HUD->Frontend.PrimaryMenuState.SelectedOption, 1);
	HUD->Frontend.FrontendRaidMaps.Maps[1].MapId = FName(TEXT("engine_default_planet"));
	HUD->RequestSelectedLocalRaidMap();
	TestTrue(TEXT("Unknown selected map is rejected before travel"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection &&
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("native map allowlist")));
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Leaving raid selection clears its authenticated choices"),
		!HUD->Frontend.bFrontendRaidMapsAvailable && HUD->Frontend.FrontendRaidMaps.Maps.IsEmpty());
	HUD->Frontend.ClearData();
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::CharacterLoadout;
	HUD->Frontend.bFrontendDataAvailable = true;
	FProximaFrontendItem FocusItem;
	FocusItem.InstanceId = TEXT("1234567890abcdef1234567890abcdef");
	FocusItem.DefinitionId = TEXT("item");
	FocusItem.Quantity = 1;
	HUD->Frontend.FrontendProfile.Stash.Add(FocusItem);
	FProximaFrontendSupportedSlot FocusSlot;
	FocusSlot.SlotId = TEXT("slot");
	FocusSlot.AllowedDefinitionIds.Add(TEXT("item"));
	HUD->Frontend.FrontendProfile.SupportedSlots.Add(FocusSlot);
	HUD->PrimaryMenuRight();
	TestTrue(TEXT("Directional stash focus does not equip"), HUD->Frontend.SelectedStashItem == 0 &&
		HUD->Frontend.FrontendProfile.Slots.IsEmpty());
	HUD->PrimaryMenuAccept();
	TestTrue(TEXT("Confirm assigns the focused stash item"), HUD->Frontend.FrontendProfile.Slots.Num() == 1 &&
		HUD->Frontend.bFrontendProfileEdited);
	HUD->PrimaryMenuClearSlot();
	TestTrue(TEXT("Clear action restores the confirmed empty slot"), HUD->Frontend.FrontendProfile.Slots.IsEmpty() &&
		!HUD->Frontend.bFrontendProfileEdited);
	HUD->Frontend.ClearData();
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	HUD->Frontend.bFrontendDataAvailable = true;
	FProximaFrontendMission Mission;
	Mission.Objectives = { TEXT("One"), TEXT("Two"), TEXT("Three"), TEXT("Four") };
	HUD->Frontend.FrontendMissions.Missions.Add(Mission);
	HUD->PrimaryMenuRight();
	HUD->PrimaryMenuRight();
	TestEqual(TEXT("Controller objective scrolling stops at the last full page"), HUD->Frontend.FrontendObjectiveOffset, 1);
	HUD->PrimaryMenuLeft();
	TestEqual(TEXT("Controller objective scrolling returns to the first page"), HUD->Frontend.FrontendObjectiveOffset, 0);
	HUD->Frontend.ClearData();
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::Main;
	State->FrontendMode = EProximaFrontendMode::AdmissionPending;
	HUD->RefreshPrimaryMenuInput();
	TestTrue(TEXT("Admission pending retains blocking menu input"), HUD->PrimaryMenuInput == Input && Input->bBlockInput);
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Admission wait can request explicit exit without claiming cancellation"),
		HUD->Frontend.bWaitingExitConfirmation && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("cannot be cancelled")));
	State->FrontendMode = EProximaFrontendMode::Rejected;
	State->FrontendFailureReason = TEXT("admission denied");
	const FProximaFrontendTerminalView Rejected = FProximaFrontendTerminalView::FromState(State);
	TestTrue(TEXT("Rejection shows the server reason"), Rejected.bVisible && Rejected.bRejected &&
		Rejected.Status.Contains(TEXT("admission denied")));
	HUD->RefreshPrimaryMenuInput();
	TestTrue(TEXT("Rejection retains actionable menu input"), HUD->PrimaryMenuInput == Input && Input->bBlockInput);
	TestFalse(TEXT("Admission exit confirmation is cleared when admission resolves"), HUD->Frontend.bWaitingExitConfirmation);
	TestFalse(TEXT("Resolved admission does not retain waiting-only exit guidance"),
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("cannot be cancelled")));
	State->FrontendMode = EProximaFrontendMode::Raid;
	HUD->RefreshPrimaryMenuInput();
	HUD->Frontend.bFrontendRequestPending = true;
	HUD->Frontend.bFrontendRaidMapsAvailable = true;
	const uint64 StaleMapGeneration = HUD->Frontend.FrontendRequestGeneration;
	HUD->RefreshPrimaryMenuInput();
	TestTrue(TEXT("Raid mode clears pending menu data even after menu input was already removed"),
		!HUD->Frontend.bFrontendRequestPending && !HUD->Frontend.bFrontendRaidMapsAvailable &&
		!HUD->Frontend.IsCurrentRequest(StaleMapGeneration, true));
	State->RaidInstanceId.Value = TEXT("raid-a");
	State->RaidPhase = EProximaRaidPhase::Active;
	State->ProviderReadiness.RaidInstanceId = TEXT("raid-b");
	State->ProviderReadiness.Status = EProximaProviderReadiness::Available;
	State->ProviderReadiness.ProviderId = TEXT("provider");
	TestTrue(TEXT("A stale raid cannot show provider readiness"),
		FProximaRaidHUDStatus::ProviderReadinessText(State).Contains(TEXT("unknown")));
	State->ProviderReadiness.RaidInstanceId = TEXT("raid-a");
	TestTrue(TEXT("Current raid provider presence does not claim interaction access"),
		FProximaRaidHUDStatus::ProviderReadinessText(State).Contains(TEXT("access checked")));
	State->ProviderReadiness.Status = EProximaProviderReadiness::Unavailable;
	State->ProviderReadiness.Reason = TEXT("ProviderDisabled");
	TestTrue(TEXT("Disabled provider is shown without inventing asset failure"),
		FProximaRaidHUDStatus::ProviderReadinessText(State).Contains(TEXT("disabled")));
	TestFalse(TEXT("Raid removes title input from controller"), Controller->IsInputComponentInStack(Input));
	TestNull(TEXT("Raid clears title input"), HUD->PrimaryMenuInput.Get());
	TestFalse(TEXT("Raid restores the previous pointer visibility"), Controller->bShowMouseCursor);
	AProximaCharacter* Character = World->SpawnActor<AProximaCharacter>();
	AProximaCivilianActor* Provider = World->SpawnActor<AProximaCivilianActor>();
	FStrProperty* ProviderId = FindFProperty<FStrProperty>(AProximaCivilianActor::StaticClass(), TEXT("ReplicatedMissionProviderId"));
	if (TestNotNull(TEXT("Provider interaction character exists"), Character) &&
		TestNotNull(TEXT("Provider exists"), Provider) && TestNotNull(TEXT("Replicated provider identity exists"), ProviderId))
	{
		Controller->Possess(Character);
		HUD->RefreshInteractionBinding();
		Character->GetInteractionComponent()->SetInteractionTarget(Provider);
		ProviderId->SetPropertyValue_InContainer(Provider, TEXT("provider"));
		HUD->HandleInteractionResult(Provider, EProximaInteractionResult::OutOfRange);
		TestFalse(TEXT("Rejected provider interaction does not open a view"), HUD->bMissionProviderOverlayOpen);
		UProximaCharacterMovement* Movement = Cast<UProximaCharacterMovement>(Character->GetCharacterMovement());
		if (Movement) { Movement->RequestRun(true); }
		HUD->HandleInteractionResult(Provider, EProximaInteractionResult::Success);
		TestTrue(TEXT("Confirmed provider interaction opens the matching mission view"),
			HUD->bMissionProviderOverlayOpen && HUD->ExpectedMissionProviderId == TEXT("provider") &&
			HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders &&
			IsValid(HUD->PrimaryMenuInput) && HUD->PrimaryMenuInput->bBlockInput);
		if (Movement)
		{
			TestEqual(TEXT("Opening provider overlay cancels held run intent"), Movement->GetDesiredIntent(),
				UProximaCharacterMovement::EncodeIntent(0, false));
		}
		FProximaGameApiResponse ProviderResponse;
		ProviderResponse.bSucceeded = true;
		ProviderResponse.Body = MakeShared<FJsonObject>();
		ProviderResponse.Body->SetBoolField(TEXT("ok"), true);
		ProviderResponse.Body->SetStringField(TEXT("account_id"), TEXT("account"));
		ProviderResponse.Body->SetStringField(TEXT("provider_id"), TEXT("other"));
		ProviderResponse.Body->SetArrayField(TEXT("missions"), TArray<TSharedPtr<FJsonValue>>());
		HUD->HandleFrontendDataResponse(ProviderResponse, false);
		TestTrue(TEXT("Mismatched provider response fails closed"),
			!HUD->Frontend.bFrontendDataAvailable && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("did not match")));
		ProviderResponse.Body->SetStringField(TEXT("provider_id"), TEXT("provider"));
		HUD->HandleFrontendDataResponse(ProviderResponse, false);
		TestTrue(TEXT("Matching authenticated provider view is shown"), HUD->Frontend.bFrontendDataAvailable);
		HUD->BackPrimaryMenu();
		TestFalse(TEXT("Back closes the provider view and releases its input"),
			HUD->bMissionProviderOverlayOpen || IsValid(HUD->PrimaryMenuInput));
		HUD->HandleInteractionResult(Provider, EProximaInteractionResult::Success);
		const FGuid OldSession = HUD->MissionProviderSessionId;
		Controller->UnPossess();
		Character->GetInteractionComponent()->SetInteractionTarget(nullptr);
		Controller->Possess(Character);
		Character->GetInteractionComponent()->SetInteractionTarget(Provider);
		TestTrue(TEXT("Repossessing rotates the interaction session"),
			OldSession.IsValid() && Character->GetInteractionComponent()->GetLocalInteractionSessionId() != OldSession);
		HUD->HandleFrontendDataResponse(ProviderResponse, false);
		TestFalse(TEXT("A response from a rotated interaction session closes the view"), HUD->bMissionProviderOverlayOpen);
		HUD->HandleInteractionResult(Provider, EProximaInteractionResult::Success);
		ProviderId->SetPropertyValue_InContainer(Provider, TEXT(""));
		HUD->RefreshPrimaryMenuInput();
		TestFalse(TEXT("Provider identity loss closes its view"), HUD->bMissionProviderOverlayOpen);
		TestTrue(TEXT("Provider loss remains visible"), HUD->LastInteractionFeedback.Contains(TEXT("unavailable")));
		ProviderId->SetPropertyValue_InContainer(Provider, TEXT("provider"));
		HUD->HandleInteractionResult(Provider, EProximaInteractionResult::Success);
		HUD->bShowHUD = false;
		HUD->RefreshPrimaryMenuInput();
		TestFalse(TEXT("Losing HUD visibility closes the provider overlay and releases input"),
			HUD->bMissionProviderOverlayOpen || IsValid(HUD->PrimaryMenuInput));
		HUD->bShowHUD = true;
	}
	UProximaGraphicsSettingsMenu* GraphicsMenu = HUD->GraphicsSettingsMenu;
	GraphicsMenu->RefreshInput();
	if (TestNotNull(TEXT("Raid overlay input exists"), GraphicsMenu->MenuInput.Get()))
	{
		GraphicsMenu->ToggleLoot();
		TestTrue(TEXT("Raid loot opens and blocks gameplay"), HUD->bLootViewOpen && GraphicsMenu->MenuInput->bBlockInput);
	}
	Controller->bShowMouseCursor = true;
	State->FrontendMode = EProximaFrontendMode::Results;
	State->FrontendStatusMessage = TEXT("settlement committed");
	const FProximaFrontendTerminalView Results = FProximaFrontendTerminalView::FromState(State);
	TestTrue(TEXT("Results show the authoritative status"), Results.bVisible && !Results.bRejected &&
		Results.Status.Contains(TEXT("settlement committed")));
	TestTrue(TEXT("Missing result does not invent an outcome"), Results.Outcome.Contains(TEXT("unavailable")));
	TestTrue(TEXT("Results do not invent item receipts"), Results.ItemDetails.Contains(TEXT("unavailable")));
	State->RaidInstanceId.Value = TEXT("raid-a");
	FProximaRaidResult LocalResult;
	LocalResult.RaidInstanceId.Value = TEXT("raid-a");
	LocalResult.Outcome = EProximaRaidOutcome::Extracted;
	TestTrue(TEXT("A result without participant identity is not displayed"),
		FProximaFrontendTerminalView::FromState(State, &LocalResult).Outcome.Contains(TEXT("unavailable")));
	LocalResult.ParticipantId.Value = TEXT("participant");
	LocalResult.RaidInstanceId.Value = TEXT("raid-b");
	TestTrue(TEXT("A result from another raid is not displayed"),
		FProximaFrontendTerminalView::FromState(State, &LocalResult).Outcome.Contains(TEXT("unavailable")));
	LocalResult.RaidInstanceId.Value = TEXT("raid-a");
	TestTrue(TEXT("Incomplete finalized results are not displayed"),
		FProximaFrontendTerminalView::FromState(State, &LocalResult).Outcome.Contains(TEXT("unavailable")));
	LocalResult.FinalizedSequence = 1;
	LocalResult.IdempotencyKey.Value = TEXT("result-key");
	TestEqual(TEXT("An owner result from the current raid displays its outcome"),
		FProximaFrontendTerminalView::FromState(State, &LocalResult).Outcome, FString(TEXT("Outcome: extracted")));
	LocalResult.Outcome = static_cast<EProximaRaidOutcome>(255);
	TestTrue(TEXT("Unknown outcomes remain unavailable"),
		FProximaFrontendTerminalView::FromState(State, &LocalResult).Outcome.Contains(TEXT("unavailable")));
	HUD->RefreshPrimaryMenuInput();
	TestFalse(TEXT("Results close an open raid loot view"), HUD->bLootViewOpen);
	if (GraphicsMenu->MenuInput)
	{
		TestFalse(TEXT("Results release the stale raid loot input block"), GraphicsMenu->MenuInput->bBlockInput);
	}
	TestTrue(TEXT("Results restores menu input for return"), IsValid(HUD->PrimaryMenuInput) &&
		Controller->IsInputComponentInStack(HUD->PrimaryMenuInput));
	State->FrontendMode = EProximaFrontendMode::Title;
	HUD->RefreshPrimaryMenuInput();
	TestTrue(TEXT("Returning to title retains menu input"), IsValid(HUD->PrimaryMenuInput) &&
		Controller->IsInputComponentInStack(HUD->PrimaryMenuInput));
	State->FrontendMode = EProximaFrontendMode::Raid;
	HUD->RefreshPrimaryMenuInput();
	TestTrue(TEXT("An already-visible pointer remains visible after menu focus ends"), Controller->bShowMouseCursor);
	State->FrontendMode = EProximaFrontendMode::Title;
	HUD->RefreshPrimaryMenuInput();
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::Loading;
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Loading back offers exit without pretending to cancel travel"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading &&
		HUD->Frontend.bWaitingExitConfirmation && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("may still complete")));
	HUD->MovePrimaryMenu(1);
	TestTrue(TEXT("Ignored movement preserves loading feedback"), HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("may still complete")));
	HUD->HandleFrontendTravelFailure(nullptr, ETravelFailure::LoadMapFailure, TEXT("unrelated"));
	TestTrue(TEXT("Unrelated world failure does not alter travel"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading);
	const FString BeforeNetworkFailure = HUD->Frontend.PrimaryMenuFeedback;
	HUD->HandleFrontendNetworkFailure(World, nullptr, ENetworkFailure::ConnectionLost, TEXT("unrelated network"));
	TestEqual(TEXT("An unrelated network failure does not replace waiting feedback"),
		HUD->Frontend.PrimaryMenuFeedback, BeforeNetworkFailure);
	HUD->HandleFrontendTravelFailure(World, ETravelFailure::LoadMapFailure, TEXT("map failed"));
	TestTrue(TEXT("Uncorrelated travel failure does not unlock another request"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading && HUD->Frontend.bFrontendTravelFailureObserved);
	TestTrue(TEXT("Travel error reports the detail and unconfirmed outcome"),
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("map failed")) && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("unconfirmed")));
	TestFalse(TEXT("Travel failure clears the pending exit confirmation"), HUD->Frontend.bWaitingExitConfirmation);
	HUD->Frontend.FinishRaidTravelDispatch(false);
	TestTrue(TEXT("A synchronous failure event cannot be overwritten by dispatch rejection"),
		HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading &&
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("map failed")));
	State->FrontendMode = EProximaFrontendMode::Results;
	HUD->Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::RaidSelection;
	HUD->Frontend.bFrontendReturnTravelPending = true;
	HUD->Frontend.bFrontendTravelFailureObserved = false;
	HUD->BackPrimaryMenu();
	TestTrue(TEXT("Return wait offers exit without claiming travel cancelled"),
		HUD->Frontend.bFrontendReturnTravelPending && HUD->Frontend.bWaitingExitConfirmation &&
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("cannot be cancelled")));
	HUD->HandleFrontendTravelFailure(World, ETravelFailure::LoadMapFailure, TEXT("return failed"));
	TestTrue(TEXT("Return error remains pending and unconfirmed"),
		HUD->Frontend.bFrontendReturnTravelPending && HUD->Frontend.bFrontendTravelFailureObserved &&
		!HUD->Frontend.bWaitingExitConfirmation && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("return failed")) &&
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("unconfirmed")));
	HUD->Frontend.FinishReturnTravelDispatch(false);
	TestTrue(TEXT("A synchronous return failure remains unresolved after dispatch rejection"),
		HUD->Frontend.bFrontendReturnTravelPending && HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("return failed")));
	HUD->Frontend.bFrontendReturnTravelPending = false;
	HUD->HandleFrontendTravelFailure(World, ETravelFailure::LoadMapFailure, TEXT("stale"));
	TestFalse(TEXT("A failure without a pending travel cannot replace the last response"),
		HUD->Frontend.PrimaryMenuFeedback.Contains(TEXT("stale")));
	HUD->Destroy();
	Controller->Player = nullptr;
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaUiMouseAndHoverTest,
	"Proxima.UI.MouseInputAndClickHandling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaUiMouseAndHoverTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaUiMouseAndHoverTest"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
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
	Controller->bShowMouseCursor = false;
	Controller->bEnableClickEvents = false;
	Controller->bEnableMouseOverEvents = false;

	// Verify ApplyUiMouseInputMode activates cursor and click/hover events
	HUD->ApplyUiMouseInputMode(Controller, true);
	TestTrue(TEXT("UI mouse mode shows cursor"), Controller->bShowMouseCursor);
	TestTrue(TEXT("UI mouse mode enables click events"), Controller->bEnableClickEvents);
	TestTrue(TEXT("UI mouse mode enables mouse-over events"), Controller->bEnableMouseOverEvents);

	// Verify Pause Menu opens and closes cursor cleanly
	Controller->bShowMouseCursor = false;
	HUD->TogglePauseMenu();
	TestTrue(TEXT("Pause menu opens and reports overlay active"), HUD->IsPauseMenuOpen() && HUD->IsAnyUiOverlayOpen());
	TestTrue(TEXT("Pause menu enables mouse cursor"), Controller->bShowMouseCursor);
	HUD->ClosePauseMenu();
	TestFalse(TEXT("Closing pause menu clears overlay state"), HUD->IsPauseMenuOpen() || HUD->IsAnyUiOverlayOpen());
	TestFalse(TEXT("Closing pause menu restores hidden cursor"), Controller->bShowMouseCursor);

	// Verify Loot View opens and restores cursor cleanly
	HUD->ToggleLootView();
	TestTrue(TEXT("Loot view opens and reports overlay active"), HUD->IsLootViewOpen() && HUD->IsAnyUiOverlayOpen());
	TestTrue(TEXT("Loot view enables mouse cursor"), Controller->bShowMouseCursor);
	HUD->CloseLootView();
	TestFalse(TEXT("Closing loot view clears overlay state"), HUD->IsLootViewOpen() || HUD->IsAnyUiOverlayOpen());
	TestFalse(TEXT("Closing loot view restores hidden cursor"), Controller->bShowMouseCursor);

	// Verify Settings menu mouse click handling for toggle, left/right chevron, slider, reset, and close
	UProximaGraphicsSettingsMenu* Menu = HUD->GraphicsSettingsMenu;
	if (TestNotNull(TEXT("HUD owns settings menu"), Menu))
	{
		FProximaPlayerGraphicsSettings Graphics;
		Graphics.bVSync = false;
		Graphics.OverallQuality = 2;
		FProximaAudioSettings Audio;
		Audio.Master = 0.5f;
		Menu->bOpen = true;
		Menu->bAvailable = true;
		Menu->State.Reset(Graphics, 100, &Audio, true);
		Menu->HitRegions.Reset();
		Menu->HitRegions.Add({ FBox2D(FVector2D(10, 10), FVector2D(100, 40)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::RowToggle, EProximaGraphicsMenuRow::VSync });
		Menu->HitRegions.Add({ FBox2D(FVector2D(10, 50), FVector2D(40, 80)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::RowLeft, EProximaGraphicsMenuRow::Quality });
		Menu->HitRegions.Add({ FBox2D(FVector2D(60, 50), FVector2D(90, 80)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::RowRight, EProximaGraphicsMenuRow::Quality });
		Menu->HitRegions.Add({ FBox2D(FVector2D(100, 100), FVector2D(300, 130)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::RowSlider, EProximaGraphicsMenuRow::MasterVolume });
		Menu->HitRegions.Add({ FBox2D(FVector2D(10, 150), FVector2D(100, 180)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::ResetButton, EProximaGraphicsMenuRow::VSync });
		Menu->HitRegions.Add({ FBox2D(FVector2D(120, 150), FVector2D(200, 180)), UProximaGraphicsSettingsMenu::EProximaSettingsHitKind::CloseButton, EProximaGraphicsMenuRow::Apply });

		TestTrue(TEXT("Toggle click flips VSync"), Menu->HandleCanvasClick(FVector2D(50, 25)) && Menu->State.Edited.bVSync);
		TestTrue(TEXT("Left chevron decrements quality"), Menu->HandleCanvasClick(FVector2D(25, 65)) && Menu->State.Edited.OverallQuality == 1);
		TestTrue(TEXT("Right chevron increments quality"), Menu->HandleCanvasClick(FVector2D(75, 65)) && Menu->State.Edited.OverallQuality == 2);
		TestTrue(TEXT("Slider click sets audio master proportionally"), Menu->HandleCanvasClick(FVector2D(260, 115)) && FMath::IsNearlyEqual(Menu->State.EditedAudio.Master, 0.8f, 0.01f));
		TestTrue(TEXT("Reset button reverts pending edits"), Menu->HandleCanvasClick(FVector2D(50, 165)) && !Menu->State.HasChanges());
		TestTrue(TEXT("Close button closes settings when clean"), Menu->HandleCanvasClick(FVector2D(160, 165)) && !Menu->bOpen);
	}

	HUD->Destroy();
	Controller->Player = nullptr;
	World->DestroyWorld(false);
	return true;
}

#endif

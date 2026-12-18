#include "UI/ProximaGraphicsSettingsMenu.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Components/InputComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"
#include "Localization/ProximaLocalizationSubsystem.h"
#include "Misc/App.h"
#include "Player/ProximaCharacter.h"
#include "UI/ProximaRaidHUD.h"

#define LOCTEXT_NAMESPACE "ProximaGraphicsSettingsMenu"

namespace
{
	// Convenient choices, not limits on the value supported by the settings subsystem.
	constexpr float FrameLimits[] = { 0.0f, 30.0f, 60.0f, 120.0f, 144.0f, 240.0f };
	constexpr int32 MenuTextScales[] = { 100, 125, 150, 200 };
	constexpr int32 FieldOfViews[] = { 0, 75, 90, 100, 110 };
	constexpr int32 MouseSensitivities[] = { 25, 50, 75, 100, 125, 150, 200 };

	struct FProximaControlBindingLine
	{
		const TCHAR* Key;
		const TCHAR* Action;
	};

	const FProximaControlBindingLine ShipboardControls[] = {
		{ TEXT("WASD / L-Stick"), TEXT("Move") },
		{ TEXT("Mouse / R-Stick"), TEXT("Look / Aim") },
		{ TEXT("L-Shift / L3"), TEXT("Run / Sprint") },
		{ TEXT("C / B (Hold)"), TEXT("Crouch Toggle") },
		{ TEXT("Z / Ctrl"), TEXT("Prone / Crawl") },
		{ TEXT("Space / A"), TEXT("Stand / Confirm") },
		{ TEXT("E / X"), TEXT("Interact / Doors / Talk") },
		{ TEXT("LMB / RT"), TEXT("Fire Weapon") },
		{ TEXT("R / X (Hold)"), TEXT("Reload") },
		{ TEXT("L / D-Pad Up"), TEXT("Toggle Handlamp") },
		{ TEXT("H / D-Pad Down"), TEXT("Apply Seal Patch") },
		{ TEXT("V / D-Pad Left"), TEXT("Voice Channel / PTT") },
		{ TEXT("F / Tab / View"), TEXT("Loot Container Panel") },
		{ TEXT("LB / RB  [ / ]"), TEXT("Hub Tabs Navigation") },
		{ TEXT("F1 / Start"), TEXT("Settings & Controls") },
		{ TEXT("Esc / B"), TEXT("Pause Menu / Back") }
	};

	FText ColorblindModeText(int32 Mode)
	{
		switch (Mode)
		{
		case 1: return LOCTEXT("Deuteranopia", "Deuteranopia");
		case 2: return LOCTEXT("Protanopia", "Protanopia");
		case 3: return LOCTEXT("Tritanopia", "Tritanopia");
		default: return LOCTEXT("ColorblindOff", "Off");
		}
	}

	bool SameFrameLimit(float A, float B)
	{
		return A == B || (FMath::IsNaN(A) && FMath::IsNaN(B));
	}

	FText QualityText(int32 Quality)
	{
		switch (Quality)
		{
		case -1: return LOCTEXT("Custom", "Custom (preserved)");
		case 0: return LOCTEXT("Low", "Low");
		case 1: return LOCTEXT("Medium", "Medium");
		case 2: return LOCTEXT("High", "High");
		case 3: return LOCTEXT("Epic", "Epic");
		case 4: return LOCTEXT("Cinematic", "Cinematic");
		default: return LOCTEXT("InvalidQuality", "Invalid - change to repair");
		}
	}

	FText LanguageText(UProximaLocalizationSubsystem* Localization, const FString& Code)
	{
		if (Code.IsEmpty()) { return LOCTEXT("LanguageUnavailable", "unavailable"); }
		const TCHAR* Key = Code == TEXT("en") ? TEXT("menu.english") :
			Code == TEXT("es") ? TEXT("menu.spanish") : Code == TEXT("fr") ? TEXT("menu.french") : nullptr;
		if (Localization && Key)
		{
			const FText Result = Localization->GetLocalizedText(Key);
			if (Result.ToString() != Key) { return Result; }
		}
		return FText::FromString(Code);
	}
}

void FProximaGraphicsMenuState::Reset(const FProximaPlayerGraphicsSettings& Current, int32 MenuTextScale,
	const FProximaAudioSettings* Audio, bool bHasGraphics, const FString& Language, const TArray<FString>& Languages,
	bool bCaptions, int32 FieldOfView, bool bCaptionSupported, int32 MouseSensitivity,
	int32 Colorblind, bool bHighContrast)
{
	Original = Edited = Current;
	OriginalMenuTextScale = EditedMenuTextScale = ProximaAccessibility::IsValidMenuTextScale(MenuTextScale) ? MenuTextScale : 100;
	bGraphicsAvailable = bHasGraphics;
	bAudioAvailable = Audio && ProximaAudio::IsValidSettings(*Audio);
	OriginalAudio = EditedAudio = bAudioAvailable ? *Audio : FProximaAudioSettings();
	AvailableLanguages = Languages;
	OriginalLanguage = EditedLanguage = AvailableLanguages.Contains(Language) ? Language : FString();
	bOriginalCaptions = bEditedCaptions = bCaptions;
	bCaptionsAvailable = bCaptionSupported;
	OriginalColorblindMode = EditedColorblindMode = ProximaAccessibility::IsValidColorblindMode(Colorblind) ? Colorblind : 0;
	bOriginalHighContrast = bEditedHighContrast = bHighContrast;
	OriginalFieldOfView = EditedFieldOfView = ProximaAccessibility::IsValidFieldOfView(FieldOfView) ? FieldOfView : 0;
	OriginalMouseSensitivity = EditedMouseSensitivity =
		ProximaAccessibility::IsValidMouseSensitivity(MouseSensitivity) ? MouseSensitivity : 100;
	Selected = EProximaGraphicsMenuRow::VSync;
}

void FProximaGraphicsMenuState::Move(int32 Direction)
{
	const int32 Count = static_cast<int32>(EProximaGraphicsMenuRow::Count);
	const int32 Step = Direction > 0 ? 1 : Direction < 0 ? -1 : 0;
	Selected = static_cast<EProximaGraphicsMenuRow>((static_cast<int32>(Selected) + Step + Count) % Count);
}

void FProximaGraphicsMenuState::Adjust(int32 Direction)
{
	if (Direction == 0)
	{
		return;
	}
	const int32 Step = Direction > 0 ? 1 : -1;
	switch (Selected)
	{
	case EProximaGraphicsMenuRow::VSync:
		if (bGraphicsAvailable) { Edited.bVSync = !Edited.bVSync; }
		break;
	case EProximaGraphicsMenuRow::FrameLimit:
	{
		if (!bGraphicsAvailable) { break; }
		const int32 Count = UE_ARRAY_COUNT(FrameLimits);
		int32 Index = Step > 0 ? 0 : Count - 1;
		if (FMath::IsFinite(Edited.FrameRateLimit))
		{
			if (Step > 0)
			{
				for (int32 I = 0; I < Count; ++I)
				{
					if (FrameLimits[I] > Edited.FrameRateLimit) { Index = I; break; }
				}
			}
			else
			{
				for (int32 I = Count - 1; I >= 0; --I)
				{
					if (FrameLimits[I] < Edited.FrameRateLimit) { Index = I; break; }
				}
			}
		}
		Edited.FrameRateLimit = FrameLimits[Index];
		break;
	}
	case EProximaGraphicsMenuRow::Quality:
		if (!bGraphicsAvailable) { break; }
		if (Edited.OverallQuality < 0 || Edited.OverallQuality > 4)
		{
			Edited.OverallQuality = Step > 0 ? 0 : 4;
		}
		else
		{
			Edited.OverallQuality = (Edited.OverallQuality + Step + 5) % 5;
		}
		break;
	case EProximaGraphicsMenuRow::MasterVolume:
	case EProximaGraphicsMenuRow::UIVolume:
	case EProximaGraphicsMenuRow::WorldVolume:
	{
		if (!bAudioAvailable) { break; }
		float& Value = Selected == EProximaGraphicsMenuRow::MasterVolume ? EditedAudio.Master :
			Selected == EProximaGraphicsMenuRow::UIVolume ? EditedAudio.UI : EditedAudio.World;
		const int32 Level = Step > 0 ? FMath::FloorToInt(Value * 10.0f + 0.0001f) + 1 :
			FMath::CeilToInt(Value * 10.0f - 0.0001f) - 1;
		Value = FMath::Clamp(Level, 0, 10) / 10.0f;
		break;
	}
	case EProximaGraphicsMenuRow::MenuTextSize:
	{
		int32 Index = 0;
		for (int32 I = 0; I < UE_ARRAY_COUNT(MenuTextScales); ++I)
		{
			if (MenuTextScales[I] == EditedMenuTextScale) { Index = I; break; }
		}
		EditedMenuTextScale = MenuTextScales[(Index + Step + UE_ARRAY_COUNT(MenuTextScales)) % UE_ARRAY_COUNT(MenuTextScales)];
		break;
	}
	case EProximaGraphicsMenuRow::Captions:
		if (bCaptionsAvailable) { bEditedCaptions = !bEditedCaptions; }
		break;
	case EProximaGraphicsMenuRow::ColorblindMode:
		EditedColorblindMode = (EditedColorblindMode + Step + 4) % 4;
		break;
	case EProximaGraphicsMenuRow::HighContrast:
		bEditedHighContrast = !bEditedHighContrast;
		break;
	case EProximaGraphicsMenuRow::FieldOfView:
	{
		int32 Index = 0;
		for (int32 I = 0; I < UE_ARRAY_COUNT(FieldOfViews); ++I)
		{
			if (FieldOfViews[I] == EditedFieldOfView) { Index = I; break; }
		}
		EditedFieldOfView = FieldOfViews[(Index + Step + UE_ARRAY_COUNT(FieldOfViews)) % UE_ARRAY_COUNT(FieldOfViews)];
		break;
	}
	case EProximaGraphicsMenuRow::MouseSensitivity:
	{
		int32 Index = 3;
		for (int32 I = 0; I < UE_ARRAY_COUNT(MouseSensitivities); ++I)
		{
			if (MouseSensitivities[I] == EditedMouseSensitivity) { Index = I; break; }
		}
		EditedMouseSensitivity = MouseSensitivities[(Index + Step + UE_ARRAY_COUNT(MouseSensitivities)) % UE_ARRAY_COUNT(MouseSensitivities)];
		break;
	}
	case EProximaGraphicsMenuRow::Language:
	{
		const int32 Index = AvailableLanguages.IndexOfByKey(EditedLanguage);
		if (Index != INDEX_NONE && !AvailableLanguages.IsEmpty())
		{
			EditedLanguage = AvailableLanguages[(Index + Step + AvailableLanguages.Num()) % AvailableLanguages.Num()];
		}
		break;
	}
	default:
		break;
	}
}

bool FProximaGraphicsMenuState::HasChanges() const
{
	return HasGraphicsChanges() || HasAudioChanges() || HasLanguageChanges() ||
		EditedMenuTextScale != OriginalMenuTextScale || bEditedCaptions != bOriginalCaptions ||
		EditedColorblindMode != OriginalColorblindMode || bEditedHighContrast != bOriginalHighContrast ||
		EditedFieldOfView != OriginalFieldOfView || EditedMouseSensitivity != OriginalMouseSensitivity;
}

bool FProximaGraphicsMenuState::HasGraphicsChanges() const
{
	return bGraphicsAvailable && (Edited.bVSync != Original.bVSync ||
		!SameFrameLimit(Edited.FrameRateLimit, Original.FrameRateLimit) ||
		Edited.OverallQuality != Original.OverallQuality);
}

bool FProximaGraphicsMenuState::CanMergeMenuTextScale(int32 Current) const
{
	return EditedMenuTextScale == OriginalMenuTextScale || Current == OriginalMenuTextScale;
}

bool FProximaGraphicsMenuState::CanMergeCaptions(bool bCurrent) const
{
	return bEditedCaptions == bOriginalCaptions || bCurrent == bOriginalCaptions;
}

bool FProximaGraphicsMenuState::CanMergeColorblindMode(int32 Current) const
{
	return EditedColorblindMode == OriginalColorblindMode || Current == OriginalColorblindMode;
}

bool FProximaGraphicsMenuState::CanMergeHighContrast(bool bCurrent) const
{
	return bEditedHighContrast == bOriginalHighContrast || bCurrent == bOriginalHighContrast;
}

bool FProximaGraphicsMenuState::CanMergeFieldOfView(int32 Current) const
{
	return EditedFieldOfView == OriginalFieldOfView || Current == OriginalFieldOfView;
}

bool FProximaGraphicsMenuState::CanMergeMouseSensitivity(int32 Current) const
{
	return EditedMouseSensitivity == OriginalMouseSensitivity || Current == OriginalMouseSensitivity;
}

bool FProximaGraphicsMenuState::HasLanguageChanges() const
{
	return !OriginalLanguage.IsEmpty() && EditedLanguage != OriginalLanguage;
}

bool FProximaGraphicsMenuState::CanMergeLanguage(const FString& Current) const
{
	return !HasLanguageChanges() || Current == OriginalLanguage;
}

bool FProximaGraphicsMenuState::HasAudioChanges() const
{
	return bAudioAvailable && (EditedAudio.Master != OriginalAudio.Master || EditedAudio.UI != OriginalAudio.UI ||
		EditedAudio.World != OriginalAudio.World);
}

bool FProximaGraphicsMenuState::BuildAudioRequest(const FProximaAudioSettings& Current, FProximaAudioSettings& OutRequest) const
{
	const bool bMasterChanged = EditedAudio.Master != OriginalAudio.Master;
	const bool bUIChanged = EditedAudio.UI != OriginalAudio.UI;
	const bool bWorldChanged = EditedAudio.World != OriginalAudio.World;
	if (!bAudioAvailable || !ProximaAudio::IsValidSettings(Current) ||
		(bMasterChanged && Current.Master != OriginalAudio.Master) ||
		(bUIChanged && Current.UI != OriginalAudio.UI) ||
		(bWorldChanged && Current.World != OriginalAudio.World))
	{
		return false;
	}
	OutRequest = Current;
	if (bMasterChanged) { OutRequest.Master = EditedAudio.Master; }
	if (bUIChanged) { OutRequest.UI = EditedAudio.UI; }
	if (bWorldChanged) { OutRequest.World = EditedAudio.World; }
	return ProximaAudio::IsValidSettings(OutRequest);
}

bool FProximaGraphicsMenuState::BuildRequest(const FProximaPlayerGraphicsSettings& Current, FProximaPlayerGraphicsSettings& OutRequest) const
{
	const bool bVSyncChanged = Edited.bVSync != Original.bVSync;
	const bool bFrameLimitChanged = !SameFrameLimit(Edited.FrameRateLimit, Original.FrameRateLimit);
	const bool bQualityChanged = Edited.OverallQuality != Original.OverallQuality;
	if ((bVSyncChanged && Current.bVSync != Original.bVSync) ||
		(bFrameLimitChanged && !SameFrameLimit(Current.FrameRateLimit, Original.FrameRateLimit)) ||
		(bQualityChanged && (Current.OverallQuality != Original.OverallQuality ||
			Current.QualityLevels != Original.QualityLevels ||
			!SameFrameLimit(Current.ResolutionQuality, Original.ResolutionQuality))))
	{
		return false;
	}
	OutRequest = Current;
	if (bVSyncChanged) { OutRequest.bVSync = Edited.bVSync; }
	if (bFrameLimitChanged) { OutRequest.FrameRateLimit = Edited.FrameRateLimit; }
	if (bQualityChanged) { OutRequest.OverallQuality = Edited.OverallQuality; }
	return true;
}

UProximaGraphicsSettingsMenu::UProximaGraphicsSettingsMenu()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

void UProximaGraphicsSettingsMenu::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	RefreshInput();
}

void UProximaGraphicsSettingsMenu::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	RemoveInput();
	Super::EndPlay(EndPlayReason);
}

void UProximaGraphicsSettingsMenu::RefreshInput()
{
	const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
	APlayerController* Controller = HUD ? HUD->PlayerOwner : nullptr;
	if (IsRunningDedicatedServer() || !FApp::CanEverRender() || !GEngine || !GEngine->GetSmallFont() ||
		!GEngine->GetMediumFont() || !HUD || !HUD->bShowHUD || HUD->bShowDebugInfo ||
		!IsValid(Controller) || !Controller->IsLocalController() ||
		!Controller->GetLocalPlayer() || !Controller->PlayerInput)
	{
		RemoveInput();
		return;
	}
	if (InputOwner.Get() == Controller && IsValid(MenuInput))
	{
		if (!Controller->IsInputComponentInStack(MenuInput))
		{
			Close();
			if (AProximaRaidHUD* MutableHUD = Cast<AProximaRaidHUD>(GetOwner()))
			{
				MutableHUD->CloseLootView();
				MutableHUD->ClosePauseMenu();
			}
			Controller->PushInputComponent(MenuInput);
		}
		return;
	}
	RemoveInput();
	MenuInput = NewObject<UInputComponent>(GetOwner());
	MenuInput->Priority = 1;
	MenuInput->RegisterComponent();
	auto Bind = [this](const FKey& Key, void (UProximaGraphicsSettingsMenu::*Handler)(), bool bConsume)
	{
		FInputKeyBinding& Binding = MenuInput->BindKey(Key, IE_Pressed, this, Handler);
		Binding.bConsumeInput = bConsume;
		Binding.bExecuteWhenPaused = true;
	};
	Bind(EKeys::F1, &UProximaGraphicsSettingsMenu::Toggle, true);
	Bind(EKeys::Gamepad_Special_Right, &UProximaGraphicsSettingsMenu::Toggle, true);
	Bind(EKeys::Tab, &UProximaGraphicsSettingsMenu::ToggleLoot, true);
	Bind(EKeys::F, &UProximaGraphicsSettingsMenu::ToggleLoot, false);
	Bind(EKeys::V, &UProximaGraphicsSettingsMenu::CycleVoice, false);
	Bind(EKeys::Gamepad_Special_Left, &UProximaGraphicsSettingsMenu::ToggleLoot, true);
	Bind(EKeys::Escape, &UProximaGraphicsSettingsMenu::DismissEscape, false);
	Bind(EKeys::Gamepad_FaceButton_Right, &UProximaGraphicsSettingsMenu::Dismiss, false);
	Bind(EKeys::LeftMouseButton, &UProximaGraphicsSettingsMenu::PointerClick, false);
	Bind(EKeys::MouseScrollUp, &UProximaGraphicsSettingsMenu::ScrollUp, false);
	Bind(EKeys::MouseScrollDown, &UProximaGraphicsSettingsMenu::ScrollDown, false);
	Bind(EKeys::Up, &UProximaGraphicsSettingsMenu::Up, false);
	Bind(EKeys::Down, &UProximaGraphicsSettingsMenu::Down, false);
	Bind(EKeys::Left, &UProximaGraphicsSettingsMenu::Left, false);
	Bind(EKeys::Right, &UProximaGraphicsSettingsMenu::Right, false);
	Bind(EKeys::Gamepad_DPad_Up, &UProximaGraphicsSettingsMenu::Up, false);
	Bind(EKeys::Gamepad_DPad_Down, &UProximaGraphicsSettingsMenu::Down, false);
	Bind(EKeys::Gamepad_DPad_Left, &UProximaGraphicsSettingsMenu::Left, false);
	Bind(EKeys::Gamepad_DPad_Right, &UProximaGraphicsSettingsMenu::Right, false);
	Bind(EKeys::Gamepad_LeftStick_Up, &UProximaGraphicsSettingsMenu::Up, false);
	Bind(EKeys::Gamepad_LeftStick_Down, &UProximaGraphicsSettingsMenu::Down, false);
	Bind(EKeys::Gamepad_LeftStick_Left, &UProximaGraphicsSettingsMenu::Left, false);
	Bind(EKeys::Gamepad_LeftStick_Right, &UProximaGraphicsSettingsMenu::Right, false);
	Bind(EKeys::Enter, &UProximaGraphicsSettingsMenu::Accept, false);
	Bind(EKeys::Gamepad_FaceButton_Bottom, &UProximaGraphicsSettingsMenu::Accept, false);
	InputOwner = Controller;
	Controller->PushInputComponent(MenuInput);
}

void UProximaGraphicsSettingsMenu::RemoveInput()
{
	Close();
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		HUD->CloseLootView();
		HUD->ClosePauseMenu();
	}
	if (APlayerController* Controller = InputOwner.Get())
	{
		Controller->PopInputComponent(MenuInput);
	}
	if (IsValid(MenuInput))
	{
		MenuInput->DestroyComponent();
	}
	MenuInput = nullptr;
	InputOwner.Reset();
}

UProximaPlayerSettingsSubsystem* UProximaGraphicsSettingsMenu::GetSettings() const
{
	const APlayerController* Controller = InputOwner.Get();
	UGameInstance* GameInstance = Controller ? Controller->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UProximaPlayerSettingsSubsystem>() : nullptr;
}

UProximaAudioSubsystem* UProximaGraphicsSettingsMenu::GetAudio() const
{
	const APlayerController* Controller = InputOwner.Get();
	UGameInstance* GameInstance = Controller ? Controller->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UProximaAudioSubsystem>() : nullptr;
}

UProximaLocalizationSubsystem* UProximaGraphicsSettingsMenu::GetLocalization() const
{
	const APlayerController* Controller = InputOwner.Get();
	UGameInstance* GameInstance = Controller ? Controller->GetGameInstance() : nullptr;
	return GameInstance ? GameInstance->GetSubsystem<UProximaLocalizationSubsystem>() : nullptr;
}

void UProximaGraphicsSettingsMenu::Toggle()
{
	if (bOpen)
	{
		if (RequestClose())
		{
			if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
			{
				HUD->RefreshPrimaryMenuInput();
			}
		}
		return;
	}
	if (!InputOwner.IsValid() || !MenuInput)
	{
		return;
	}
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		HUD->CloseLootView();
		HUD->ClosePauseMenu();
	}
	CancelHeldRunInput();
	bOpen = true;
	bDiscardConfirmationPending = false;
	MenuInput->bBlockInput = true;
	if (APlayerController* OpenController = InputOwner.Get())
	{
		if (!bSavedMouseCursor)
		{
			bPreviousMouseCursor = OpenController->bShowMouseCursor;
			bSavedMouseCursor = true;
		}
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			HUD->ApplyUiMouseInputMode(OpenController, true);
		}
	}
	FProximaPlayerGraphicsSettings Current;
	UProximaPlayerSettingsSubsystem* Settings = GetSettings();
	const bool bGraphicsAvailable = Settings && Settings->ReadGraphicsSettings(Current);
	const APlayerController* Controller = InputOwner.Get();
	bAvailable = Controller && Controller->GetGameInstance();
	if (bAvailable)
	{
		UProximaAudioSubsystem* Audio = GetAudio();
		UProximaLocalizationSubsystem* Localization = GetLocalization();
		const FProximaAudioSettings AudioSettings = Audio ? Audio->GetAudioSettings() : FProximaAudioSettings();
		State.Reset(Current, ProximaAccessibility::ReadMenuTextScale(), Audio ? &AudioSettings : nullptr, bGraphicsAvailable,
			Localization ? Localization->GetCurrentLanguage() : FString(),
			Localization ? Localization->GetAvailableLanguages() : TArray<FString>(), ProximaAccessibility::ReadCaptionsEnabled(),
			ProximaAccessibility::ReadFieldOfView(), Audio && Controller->GetGameInstance()->GetNumLocalPlayers() == 1,
			ProximaAccessibility::ReadMouseSensitivity(), ProximaAccessibility::ReadColorblindMode(),
			ProximaAccessibility::ReadHighContrastUI());
		Feedback = LOCTEXT("NotPaused", "The raid continues while this menu is open.");
	}
	else
	{
		Feedback = LOCTEXT("Unavailable", "Settings unavailable. Close and try again.");
	}
}

void UProximaGraphicsSettingsMenu::OpenFromMenu()
{
	RefreshInput();
	if (!bOpen)
	{
		Toggle();
	}
}

void UProximaGraphicsSettingsMenu::CloseFromMenu()
{
	Close();
}

bool UProximaGraphicsSettingsMenu::RequestCloseFromMenu()
{
	return RequestClose();
}

void UProximaGraphicsSettingsMenu::OnLootViewClosed()
{
	if (MenuInput)
	{
		const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
		MenuInput->bBlockInput = bOpen || (HUD && HUD->IsPauseMenuOpen());
	}
}

void UProximaGraphicsSettingsMenu::OnPauseMenuStateChanged(bool bPaused)
{
	if (MenuInput)
	{
		const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
		MenuInput->bBlockInput = bOpen || bPaused || (HUD && HUD->IsLootViewOpen());
	}
}

void UProximaGraphicsSettingsMenu::ToggleLoot()
{
	if (bOpen || !InputOwner.IsValid() || !MenuInput)
	{
		return;
	}
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		if (HUD->IsPrimaryMenuContext() || HUD->IsPauseMenuOpen())
		{
			return;
		}
		HUD->ToggleLootView();
		if (HUD->IsLootViewOpen()) { CancelHeldRunInput(); }
		MenuInput->bBlockInput = HUD->IsLootViewOpen();
	}
}

void UProximaGraphicsSettingsMenu::CycleVoice()
{
	if (bOpen || !InputOwner.IsValid())
	{
		return;
	}
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		if (!HUD->IsPrimaryMenuContext() && !HUD->IsPauseMenuOpen() && !HUD->IsLootViewOpen())
		{
			HUD->CycleInRaidVoiceChannel();
		}
	}
}

void UProximaGraphicsSettingsMenu::CancelHeldRunInput() const
{
	const APlayerController* Controller = InputOwner.Get();
	if (AProximaCharacter* Character = Controller ? Cast<AProximaCharacter>(Controller->GetPawn()) : nullptr)
	{
		Character->CancelHeldRunInput();
	}
}

void UProximaGraphicsSettingsMenu::DismissEscape()
{
	if (bOpen)
	{
		Dismiss();
		return;
	}
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		if (HUD->IsLootViewOpen())
		{
			HUD->CloseLootView();
			if (MenuInput) { MenuInput->bBlockInput = false; }
			return;
		}
		if (!HUD->IsPrimaryMenuContext())
		{
			HUD->TogglePauseMenu();
			if (HUD->IsPauseMenuOpen())
			{
				CancelHeldRunInput();
			}
			return;
		}
	}
	Dismiss();
}

void UProximaGraphicsSettingsMenu::Dismiss()
{
	if (bOpen)
	{
		if (RequestClose())
		{
			if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
			{
				HUD->RefreshPrimaryMenuInput();
			}
		}
		return;
	}
	if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
	{
		if (HUD->IsPauseMenuOpen())
		{
			HUD->ClosePauseMenu();
			return;
		}
		HUD->CloseLootView();
	}
	if (MenuInput)
	{
		MenuInput->bBlockInput = false;
	}
}

void UProximaGraphicsSettingsMenu::PointerClick()
{
	if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsPauseMenuOpen())
			{
				HUD->HandlePauseMenuClick();
			}
			else if (HUD->IsLootViewOpen())
			{
				HUD->HandleLootViewClick();
			}
		}
		return;
	}

	APlayerController* Controller = InputOwner.Get();
	ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
	if (!Controller || !LocalPlayer || LastCanvasSize.X <= 0.0 || LastCanvasSize.Y <= 0.0)
	{
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	int32 ViewportX = 0;
	int32 ViewportY = 0;
	Controller->GetViewportSize(ViewportX, ViewportY);
	FVector2D Local;
	if (!Controller->GetMousePosition(MouseX, MouseY) ||
		!FProximaFrontendLayout::ViewportToCanvas(
			FVector2D(MouseX, MouseY), FVector2D(ViewportX, ViewportY),
			LocalPlayer->Origin, LocalPlayer->Size, LastCanvasSize, Local))
	{
		return;
	}
	HandleCanvasClick(Local);
}

bool UProximaGraphicsSettingsMenu::HandleCanvasClick(const FVector2D& CanvasPos)
{
	if (!bOpen)
	{
		return false;
	}
	for (int32 i = HitRegions.Num() - 1; i >= 0; --i)
	{
		if (!HitRegions[i].Bounds.IsInside(CanvasPos))
		{
			continue;
		}
		const FProximaSettingsHitRegion Hit = HitRegions[i];
		switch (Hit.Kind)
		{
		case EProximaSettingsHitKind::RowLeft:
			if (bAvailable)
			{
				CancelDiscardConfirmation();
				State.Selected = Hit.Row;
				State.Adjust(-1);
				Feedback = FText::GetEmpty();
			}
			return true;
		case EProximaSettingsHitKind::RowRight:
			if (bAvailable)
			{
				CancelDiscardConfirmation();
				State.Selected = Hit.Row;
				State.Adjust(1);
				Feedback = FText::GetEmpty();
			}
			return true;
		case EProximaSettingsHitKind::RowToggle:
			if (bAvailable)
			{
				CancelDiscardConfirmation();
				State.Selected = Hit.Row;
				State.Adjust(1);
				Feedback = FText::GetEmpty();
			}
			return true;
		case EProximaSettingsHitKind::RowSlider:
			if (bAvailable && State.bAudioAvailable)
			{
				CancelDiscardConfirmation();
				State.Selected = Hit.Row;
				const float TrackW = FMath::Max(1.0f, static_cast<float>(Hit.Bounds.Max.X - Hit.Bounds.Min.X));
				const float Ratio = FMath::Clamp(static_cast<float>(CanvasPos.X - Hit.Bounds.Min.X) / TrackW, 0.0f, 1.0f);
				const float Snapped = FMath::Clamp(FMath::RoundToInt(Ratio * 10.0f), 0, 10) / 10.0f;
				if (Hit.Row == EProximaGraphicsMenuRow::MasterVolume) { State.EditedAudio.Master = Snapped; }
				else if (Hit.Row == EProximaGraphicsMenuRow::UIVolume) { State.EditedAudio.UI = Snapped; }
				else if (Hit.Row == EProximaGraphicsMenuRow::WorldVolume) { State.EditedAudio.World = Snapped; }
				Feedback = FText::GetEmpty();
			}
			return true;
		case EProximaSettingsHitKind::RowBody:
			if (bAvailable)
			{
				CancelDiscardConfirmation();
				State.Selected = Hit.Row;
				if (Hit.Row == EProximaGraphicsMenuRow::Apply)
				{
					Accept();
				}
			}
			return true;
		case EProximaSettingsHitKind::ApplyButton:
			if (bAvailable)
			{
				State.Selected = EProximaGraphicsMenuRow::Apply;
				Accept();
			}
			return true;
		case EProximaSettingsHitKind::ResetButton:
			ResetPendingChanges();
			return true;
		case EProximaSettingsHitKind::CloseButton:
			Dismiss();
			return true;
		default:
			return false;
		}
	}
	return false;
}

void UProximaGraphicsSettingsMenu::ResetPendingChanges()
{
	if (!bOpen || !bAvailable)
	{
		return;
	}
	CancelDiscardConfirmation();
	State.Edited = State.Original;
	State.EditedAudio = State.OriginalAudio;
	State.EditedMenuTextScale = State.OriginalMenuTextScale;
	State.bEditedCaptions = State.bOriginalCaptions;
	State.EditedColorblindMode = State.OriginalColorblindMode;
	State.bEditedHighContrast = State.bOriginalHighContrast;
	State.EditedFieldOfView = State.OriginalFieldOfView;
	State.EditedMouseSensitivity = State.OriginalMouseSensitivity;
	State.EditedLanguage = State.OriginalLanguage;
	Feedback = LOCTEXT("ResetDone", "Pending changes reset to current saved values.");
}

void UProximaGraphicsSettingsMenu::Close()
{
	const bool bWasOpen = bOpen;
	bOpen = false;
	bAvailable = false;
	bDiscardConfirmationPending = false;
	HitRegions.Reset();
	if (MenuInput)
	{
		const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
		MenuInput->bBlockInput = HUD && (HUD->IsLootViewOpen() || HUD->IsPauseMenuOpen());
	}
	if (bWasOpen && bSavedMouseCursor)
	{
		bSavedMouseCursor = false;
		if (APlayerController* Controller = InputOwner.Get())
		{
			if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
			{
				if (!HUD->IsAnyUiOverlayOpen())
				{
					Controller->bShowMouseCursor = bPreviousMouseCursor;
					HUD->ApplyUiMouseInputMode(Controller, false);
				}
			}
		}
	}
}

bool UProximaGraphicsSettingsMenu::RequestClose()
{
	if (bOpen && bAvailable && State.HasChanges() && !bDiscardConfirmationPending)
	{
		bDiscardConfirmationPending = true;
		Feedback = LOCTEXT("DiscardConfirmation", "Changes are not applied. Close again to discard.");
		return false;
	}
	Close();
	return true;
}

void UProximaGraphicsSettingsMenu::CancelDiscardConfirmation()
{
	if (bDiscardConfirmationPending)
	{
		bDiscardConfirmationPending = false;
		Feedback = FText::GetEmpty();
	}
}

void UProximaGraphicsSettingsMenu::Up()
{
	CancelDiscardConfirmation();
	if (bOpen && bAvailable) { State.Move(-1); }
	else if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsPauseMenuOpen()) { HUD->MovePauseMenu(-1); }
			else { HUD->MoveLootSelection(-1); }
		}
	}
}
void UProximaGraphicsSettingsMenu::Down()
{
	CancelDiscardConfirmation();
	if (bOpen && bAvailable) { State.Move(1); }
	else if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsPauseMenuOpen()) { HUD->MovePauseMenu(1); }
			else { HUD->MoveLootSelection(1); }
		}
	}
}
void UProximaGraphicsSettingsMenu::Left()
{
	CancelDiscardConfirmation();
	if (bOpen && bAvailable) { State.Adjust(-1); Feedback = FText::GetEmpty(); }
	else if (!bOpen) { if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner())) { HUD->MoveLootRecoveryPage(-1); } }
}
void UProximaGraphicsSettingsMenu::Right()
{
	CancelDiscardConfirmation();
	if (bOpen && bAvailable) { State.Adjust(1); Feedback = FText::GetEmpty(); }
	else if (!bOpen) { if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner())) { HUD->MoveLootRecoveryPage(1); } }
}
void UProximaGraphicsSettingsMenu::ScrollUp()
{
	if (bOpen && bAvailable)
	{
		CancelDiscardConfirmation();
		State.Move(-1);
		return;
	}
	if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsLootViewOpen()) { HUD->MoveLootSelection(-1); }
			else if (HUD->IsPauseMenuOpen()) { HUD->MovePauseMenu(-1); }
		}
	}
}
void UProximaGraphicsSettingsMenu::ScrollDown()
{
	if (bOpen && bAvailable)
	{
		CancelDiscardConfirmation();
		State.Move(1);
		return;
	}
	if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsLootViewOpen()) { HUD->MoveLootSelection(1); }
			else if (HUD->IsPauseMenuOpen()) { HUD->MovePauseMenu(1); }
		}
	}
}

void UProximaGraphicsSettingsMenu::Accept()
{
	CancelDiscardConfirmation();
	if (!bOpen)
	{
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner()))
		{
			if (HUD->IsPauseMenuOpen()) { HUD->AcceptPauseMenuSelection(); }
			else { HUD->RequestSelectedLootTake(); }
		}
		return;
	}
	if (!bAvailable)
	{
		return;
	}
	if (State.Selected != EProximaGraphicsMenuRow::Apply)
	{
		Right();
		return;
	}
	if (!State.HasChanges())
	{
		Feedback = LOCTEXT("NoChanges", "No changes to apply.");
		return;
	}
	UProximaPlayerSettingsSubsystem* Settings = GetSettings();
	FProximaPlayerGraphicsSettings Current;
	FProximaPlayerGraphicsSettings Request;
	if (State.HasGraphicsChanges() &&
		(!Settings || !Settings->ReadGraphicsSettings(Current) || !State.BuildRequest(Current, Request)))
	{
		Feedback = LOCTEXT("Conflict", "Graphics changed or unavailable. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeMenuTextScale(ProximaAccessibility::ReadMenuTextScale()))
	{
		Feedback = LOCTEXT("TextScaleConflict", "Text size changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeCaptions(ProximaAccessibility::ReadCaptionsEnabled()))
	{
		Feedback = LOCTEXT("CaptionsConflict", "Captions changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeColorblindMode(ProximaAccessibility::ReadColorblindMode()))
	{
		Feedback = LOCTEXT("ColorblindConflict", "Colorblind mode changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeHighContrast(ProximaAccessibility::ReadHighContrastUI()))
	{
		Feedback = LOCTEXT("HighContrastConflict", "Contrast setting changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeFieldOfView(ProximaAccessibility::ReadFieldOfView()))
	{
		Feedback = LOCTEXT("FOVConflict", "Field of view changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!State.CanMergeMouseSensitivity(ProximaAccessibility::ReadMouseSensitivity()))
	{
		Feedback = LOCTEXT("SensitivityConflict", "Mouse sensitivity changed elsewhere. Close and reopen to reload.");
		return;
	}
	UProximaAudioSubsystem* Audio = GetAudio();
	FProximaAudioSettings AudioRequest;
	if (State.HasAudioChanges() && (!Audio || !State.BuildAudioRequest(Audio->GetAudioSettings(), AudioRequest)))
	{
		Feedback = LOCTEXT("AudioConflict", "Audio changed or unavailable. Close and reopen to reload.");
		return;
	}
	const APlayerController* CurrentController = InputOwner.Get();
	if (State.bEditedCaptions != State.bOriginalCaptions &&
		(!Audio || !CurrentController || !CurrentController->GetGameInstance() ||
		 CurrentController->GetGameInstance()->GetNumLocalPlayers() != 1))
	{
		Feedback = LOCTEXT("CaptionsUnavailable", "Captions unavailable. Close and reopen to reload.");
		return;
	}
	UProximaLocalizationSubsystem* Localization = GetLocalization();
	if (State.HasLanguageChanges() && (!Localization || !State.CanMergeLanguage(Localization->GetCurrentLanguage())))
	{
		Feedback = LOCTEXT("LanguageConflict", "Language changed or unavailable. Close and reopen to reload.");
		return;
	}
	if (State.HasGraphicsChanges() && !Settings->ApplyAndSaveGraphicsSettings(Request))
	{
		Feedback = LOCTEXT("ApplyFailed", "Request rejected; check the values and try again.");
		return;
	}
	if (State.HasAudioChanges() && !Audio->SetAudioSettings(AudioRequest))
	{
		Feedback = LOCTEXT("AudioFailed", "Audio request rejected. Graphics changes may already be applied.");
		return;
	}
	if (State.HasLanguageChanges() && !Localization->SetLanguage(State.EditedLanguage))
	{
		Feedback = LOCTEXT("LanguageFailed", "Language rejected. Earlier settings may already be applied.");
		return;
	}
	if (State.EditedMenuTextScale != State.OriginalMenuTextScale &&
		!ProximaAccessibility::SaveMenuTextScale(State.EditedMenuTextScale))
	{
		Feedback = LOCTEXT("TextScaleFailed", "Text size not saved. Earlier settings may already be applied.");
		return;
	}
	if (State.bEditedCaptions != State.bOriginalCaptions &&
		!ProximaAccessibility::SaveCaptionsEnabled(State.bEditedCaptions))
	{
		Feedback = LOCTEXT("CaptionsFailed", "Captions not saved. Earlier settings may already be applied.");
		return;
	}
	if (State.EditedColorblindMode != State.OriginalColorblindMode &&
		!ProximaAccessibility::SaveColorblindMode(State.EditedColorblindMode))
	{
		Feedback = LOCTEXT("ColorblindFailed", "Colorblind mode not saved. Earlier settings may already be applied.");
		return;
	}
	if (State.bEditedHighContrast != State.bOriginalHighContrast &&
		!ProximaAccessibility::SaveHighContrastUI(State.bEditedHighContrast))
	{
		Feedback = LOCTEXT("HighContrastFailed", "Contrast setting not saved. Earlier settings may already be applied.");
		return;
	}
	if (State.EditedFieldOfView != State.OriginalFieldOfView &&
		!ProximaAccessibility::SaveFieldOfView(State.EditedFieldOfView))
	{
		Feedback = LOCTEXT("FOVFailed", "Field of view not saved. Earlier settings may already be applied.");
		return;
	}
	if (State.EditedMouseSensitivity != State.OriginalMouseSensitivity)
	{
		if (!ProximaAccessibility::SaveMouseSensitivity(State.EditedMouseSensitivity))
		{
			Feedback = LOCTEXT("SensitivityFailed", "Mouse sensitivity not saved. Earlier settings may already be applied.");
			return;
		}
		if (Settings)
		{
			Settings->SetMouseSensitivity(static_cast<float>(State.EditedMouseSensitivity) / 100.0f);
		}
	}
	const APlayerController* Controller = InputOwner.Get();
	if (Controller && Controller->GetGameInstance())
	{
		const bool bGraphicsAvailable = Settings && Settings->ReadGraphicsSettings(Current);
		const FProximaAudioSettings AudioSettings = Audio ? Audio->GetAudioSettings() : FProximaAudioSettings();
		State.Reset(Current, ProximaAccessibility::ReadMenuTextScale(), Audio ? &AudioSettings : nullptr, bGraphicsAvailable,
			Localization ? Localization->GetCurrentLanguage() : FString(),
			Localization ? Localization->GetAvailableLanguages() : TArray<FString>(), ProximaAccessibility::ReadCaptionsEnabled(),
			ProximaAccessibility::ReadFieldOfView(), Audio && Controller->GetGameInstance()->GetNumLocalPlayers() == 1,
			ProximaAccessibility::ReadMouseSensitivity(), ProximaAccessibility::ReadColorblindMode(),
			ProximaAccessibility::ReadHighContrastUI());
	}
	else
	{
		bAvailable = false;
	}
	Feedback = LOCTEXT("Applied", "Request sent. Save and effective output are not verified.");
}

void UProximaGraphicsSettingsMenu::Draw(AProximaRaidHUD& HUD, UCanvas& Canvas) const
{
	if (!GEngine || !GEngine->GetMediumFont() || !InputOwner.IsValid())
	{
		return;
	}
	if (!bOpen)
	{
		return;
	}

	UFont* Font = GEngine->GetMediumFont();
	UFont* SmallFont = GEngine->GetSmallFont() ? GEngine->GetSmallFont() : Font;
	const float W = Canvas.SizeX;
	const float H = Canvas.SizeY;
	if (W <= 64.0f || H <= 64.0f)
	{
		return;
	}

	HitRegions.Reset();
	LastCanvasSize = FVector2D(W, H);

	const float UiScale = FMath::Clamp(W / 1600.0f, 0.84f, 1.28f);
	const float PreferredScale = (bAvailable ? State.EditedMenuTextScale : ProximaAccessibility::ReadMenuTextScale()) / 100.0f;
	const float TextScale = FMath::Clamp(UiScale * (0.86f + (PreferredScale - 1.0f) * 0.25f), 0.78f, 1.20f);

	const FLinearColor Primary(0.945f, 0.961f, 0.976f, 1.0f);       // #F1F5F9
	const FLinearColor Muted(0.580f, 0.680f, 0.745f, 1.0f);         // #94ADC0
	const FLinearColor Emerald(0.220f, 0.878f, 0.557f, 1.0f);       // #38E08E
	const FLinearColor Cyan(0.294f, 0.886f, 0.961f, 1.0f);          // #4BE2F5
	const FLinearColor Amber(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor GlassBg(0.039f, 0.090f, 0.133f, 0.94f);      // #0A1722
	const FLinearColor Hairline(0.129f, 0.259f, 0.322f, 0.92f);     // #214252

	auto DrawFit = [&HUD](UFont* InFont, const FString& Text, const FLinearColor& Color,
		float X, float Y, float MaxW, float DesiredScale, bool bCenterX = false)
	{
		if (Text.IsEmpty() || !InFont) { return; }
		float Tw = 0.0f, Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, InFont);
		const float FitScale = (Tw > 0.0f && MaxW > 8.0f) ? FMath::Min(DesiredScale, MaxW / Tw) : DesiredScale;
		const float DrawX = bCenterX ? (X + FMath::Max(0.0f, (MaxW - Tw * FitScale) * 0.5f)) : X;
		HUD.DrawText(Text, Color, DrawX, Y, InFont, FitScale);
	};

	// Deep-space translucent vignette backdrop
	HUD.DrawRect(FLinearColor(0.014f, 0.032f, 0.052f, 0.76f), 0.0f, 0.0f, W, H);
	HUD.DrawRect(FLinearColor(0.008f, 0.018f, 0.030f, 0.38f), 0.0f, 0.0f, W, H * 0.07f);
	HUD.DrawRect(FLinearColor(0.008f, 0.018f, 0.030f, 0.44f), 0.0f, H * 0.93f, W, H * 0.07f);

	const float LeftX = W * 0.045f;
	const float TopY = H * 0.055f;
	const float LeftW = W * 0.535f;
	const float PanelH = H * 0.890f;

	FProximaFrontendLayout::DrawHeliosPanel(HUD, LeftX, TopY, LeftW, PanelH, GlassBg, Hairline, Emerald, true);
	HUD.DrawRect(Emerald, LeftX, TopY, 3.0f, PanelH);

	// Header
	const float InnerX = LeftX + 18.0f;
	const float InnerW = LeftW - 36.0f;
	DrawFit(Font, LOCTEXT("Title", "SETTINGS & CONTROLS").ToString(), Primary,
		InnerX, TopY + 14.0f, InnerW * 0.68f, UiScale * 1.24f);
	DrawFit(SmallFont, TEXT("Click controls, scroll, or use Arrows / D-Pad   |   Esc / F1: Close"), Muted,
		InnerX, TopY + 46.0f * UiScale, InnerW, UiScale * 0.86f);
	HUD.DrawRect(Hairline, InnerX, TopY + 68.0f * UiScale, InnerW, 1.0f);

	// Bottom action buttons bar: APPLY CHANGES | RESET | CLOSE
	const float BtnBarH = FMath::Clamp(40.0f * UiScale, 34.0f, 48.0f);
	const float BtnBarY = TopY + PanelH - BtnBarH - 16.0f;
	const float BtnGap = 10.0f;
	const float ApplyW = InnerW * 0.44f;
	const float ResetW = InnerW * 0.26f;
	const float CloseW = InnerW - ApplyW - ResetW - BtnGap * 2.0f;

	const float StatusBandY = BtnBarY - 38.0f * UiScale;
	const float RowsTopY = TopY + 78.0f * UiScale;
	const float RowsAvailH = FMath::Max(120.0f, StatusBandY - RowsTopY - 8.0f);

	if (bAvailable)
	{
		UProximaLocalizationSubsystem* Localization = GetLocalization();
		FText LanguageLabel = Localization ? Localization->GetLocalizedText(TEXT("menu.language")) : LOCTEXT("LanguageLabel", "Language");
		if (LanguageLabel.ToString() == TEXT("menu.language")) { LanguageLabel = LOCTEXT("LanguageFallback", "Language"); }

		const int32 SettingRowCount = static_cast<int32>(EProximaGraphicsMenuRow::Apply); // 13 rows before Apply
		const float RowGap = FMath::Clamp(4.0f * UiScale, 2.5f, 6.0f);
		const float RowH = FMath::Clamp((RowsAvailH - RowGap * (SettingRowCount - 1)) / static_cast<float>(SettingRowCount), 22.0f, 44.0f);

		auto DrawSliderRow = [&](EProximaGraphicsMenuRow RowEnum, float Ry, const FString& Label, float Value01, bool bEnabled)
		{
			const bool bSelected = (State.Selected == RowEnum);
			const bool bRowHovered = HUD.IsCanvasRectHovered(InnerX, Ry, InnerW, RowH);
			const FLinearColor RowBg = !bEnabled ? FLinearColor(0.031f, 0.066f, 0.098f, 0.78f)
				: bSelected ? FLinearColor(0.055f, 0.188f, 0.204f, 0.94f)
				: bRowHovered ? FLinearColor(0.055f, 0.133f, 0.188f, 0.92f)
				: FLinearColor(0.035f, 0.078f, 0.118f, 0.88f);
			HUD.DrawRect(RowBg, InnerX, Ry, InnerW, RowH);
			const FLinearColor RowBorder = bSelected ? Emerald : (bRowHovered ? Cyan : Hairline);
			HUD.DrawRect(RowBorder, InnerX, Ry, InnerW, 1.0f);
			HUD.DrawRect(RowBorder, InnerX, Ry + RowH - 1.0f, InnerW, 1.0f);
			HUD.DrawRect(bSelected ? Emerald : (bRowHovered ? Cyan : Hairline), InnerX, Ry, (bSelected || bRowHovered) ? 3.5f : 2.0f, RowH);

			const float LabelW = InnerW * 0.44f;
			const float LabelY = Ry + (RowH - Font->GetMaxCharHeight() * TextScale) * 0.44f;
			DrawFit(Font, Label, !bEnabled ? Muted : (bSelected ? Emerald : Primary), InnerX + 12.0f, LabelY, LabelW - 14.0f, TextScale);

			const float CtrlX = InnerX + LabelW + 6.0f;
			const float CtrlW = InnerW - LabelW - 14.0f;
			const float CtrlH = FMath::Max(16.0f, RowH - 6.0f);
			const float CtrlY = Ry + (RowH - CtrlH) * 0.5f;
			const float ChevW = FMath::Clamp(CtrlH * 1.0f, 22.0f, 30.0f);
			const float PctW = 48.0f * UiScale;

			const float StepLeftX = CtrlX;
			const float StepRightX = CtrlX + CtrlW - ChevW;
			const float TrackX = StepLeftX + ChevW + 6.0f;
			const float TrackW = FMath::Max(32.0f, StepRightX - TrackX - PctW - 10.0f);
			const float PctX = TrackX + TrackW + 6.0f;

			const FBox2D LeftBox(FVector2D(StepLeftX, CtrlY), FVector2D(StepLeftX + ChevW, CtrlY + CtrlH));
			const FBox2D RightBox(FVector2D(StepRightX, CtrlY), FVector2D(StepRightX + ChevW, CtrlY + CtrlH));
			const FBox2D TrackBox(FVector2D(TrackX, CtrlY), FVector2D(TrackX + TrackW, CtrlY + CtrlH));

			const bool bLeftHov = bEnabled && HUD.IsCanvasBoxHovered(LeftBox);
			const bool bRightHov = bEnabled && HUD.IsCanvasBoxHovered(RightBox);
			const bool bTrackHov = bEnabled && HUD.IsCanvasBoxHovered(TrackBox);

			// < and > chevrons
			auto DrawStep = [&](const FBox2D& Box, const TCHAR* Glyph, bool bHov)
			{
				const float Bx = static_cast<float>(Box.Min.X);
				const float By = static_cast<float>(Box.Min.Y);
				const float Bw = static_cast<float>(Box.Max.X - Box.Min.X);
				const float Bh = static_cast<float>(Box.Max.Y - Box.Min.Y);
				if (bHov)
				{
					HUD.DrawRect(FLinearColor(Emerald.R, Emerald.G, Emerald.B, 0.28f), Bx - 2.0f, By - 2.0f, Bw + 4.0f, Bh + 4.0f);
				}
				HUD.DrawRect(bHov ? FLinearColor(0.070f, 0.384f, 0.282f, 0.98f) : FLinearColor(0.043f, 0.102f, 0.149f, 0.94f), Bx, By, Bw, Bh);
				HUD.DrawRect(bHov ? Emerald : Hairline, Bx, By, Bw, 1.0f);
				HUD.DrawRect(bHov ? Emerald : Hairline, Bx, By + Bh - 1.0f, Bw, 1.0f);
				DrawFit(Font, Glyph, !bEnabled ? Muted : (bHov ? Primary : Cyan), Bx, By + (Bh - Font->GetMaxCharHeight() * TextScale) * 0.44f, Bw, TextScale, true);
			};
			DrawStep(LeftBox, TEXT("<"), bLeftHov);
			DrawStep(RightBox, TEXT(">"), bRightHov);

			// Slider track + filled bar + bright thumb knob
			const float BarH = FMath::Clamp(CtrlH * 0.38f, 6.0f, 10.0f);
			const float BarY = CtrlY + (CtrlH - BarH) * 0.5f;
			const float Clamped = FMath::Clamp(Value01, 0.0f, 1.0f);
			HUD.DrawRect(FLinearColor(0.024f, 0.055f, 0.086f, 0.96f), TrackX, BarY, TrackW, BarH);
			HUD.DrawRect(bTrackHov ? Cyan : Hairline, TrackX, BarY, TrackW, 1.0f);
			HUD.DrawRect(bTrackHov ? Cyan : Hairline, TrackX, BarY + BarH - 1.0f, TrackW, 1.0f);
			if (bEnabled && Clamped > 0.0f)
			{
				HUD.DrawRect(bSelected || bTrackHov ? Emerald : Cyan, TrackX, BarY, TrackW * Clamped, BarH);
			}
			if (bEnabled)
			{
				const float KnobW = 8.0f;
				const float KnobH = CtrlH * 0.72f;
				const float KnobX = FMath::Clamp(TrackX + TrackW * Clamped - KnobW * 0.5f, TrackX, TrackX + TrackW - KnobW);
				const float KnobY = CtrlY + (CtrlH - KnobH) * 0.5f;
				HUD.DrawRect(bTrackHov || bSelected ? Primary : Emerald, KnobX, KnobY, KnobW, KnobH);
			}

			// Percentage label
			const FString PctText = bEnabled
				? FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Clamped * 100.0f))
				: TEXT("N/A");
			DrawFit(SmallFont, PctText, !bEnabled ? Muted : (bSelected ? Emerald : Cyan),
				PctX, CtrlY + (CtrlH - SmallFont->GetMaxCharHeight() * TextScale * 0.92f) * 0.44f, PctW, TextScale * 0.92f, true);

			HitRegions.Add({ FBox2D(FVector2D(InnerX, Ry), FVector2D(InnerX + InnerW, Ry + RowH)), EProximaSettingsHitKind::RowBody, RowEnum });
			if (bEnabled)
			{
				HitRegions.Add({ TrackBox, EProximaSettingsHitKind::RowSlider, RowEnum });
				HitRegions.Add({ LeftBox, EProximaSettingsHitKind::RowLeft, RowEnum });
				HitRegions.Add({ RightBox, EProximaSettingsHitKind::RowRight, RowEnum });
			}
		};

		auto DrawSelectorRow = [&](EProximaGraphicsMenuRow RowEnum, float Ry, const FString& Label, const FString& ValueText, bool bEnabled)
		{
			const bool bSelected = (State.Selected == RowEnum);
			const bool bRowHovered = HUD.IsCanvasRectHovered(InnerX, Ry, InnerW, RowH);
			const float LabelW = InnerW * 0.48f;
			const float CtrlX = InnerX + LabelW + 6.0f;
			const float CtrlW = InnerW - LabelW - 14.0f;
			const float CtrlH = FMath::Max(16.0f, RowH - 6.0f);
			const float CtrlY = Ry + (RowH - CtrlH) * 0.5f;
			const float ChevW = FMath::Clamp(CtrlH * 1.05f, 22.0f, 34.0f);
			int32 HoverSide = 0;
			if (bEnabled && HUD.IsCanvasRectHovered(CtrlX, CtrlY, ChevW, CtrlH)) { HoverSide = -1; }
			else if (bEnabled && HUD.IsCanvasRectHovered(CtrlX + CtrlW - ChevW, CtrlY, ChevW, CtrlH)) { HoverSide = 1; }

			FBox2D LeftHit, RightHit;
			FProximaFrontendLayout::DrawHeliosSelector(HUD, *Font, InnerX, Ry, InnerW, RowH,
				Label, ValueText, TextScale, bSelected, bRowHovered, HoverSide, LeftHit, RightHit, bEnabled);
			HitRegions.Add({ FBox2D(FVector2D(InnerX, Ry), FVector2D(InnerX + InnerW, Ry + RowH)), EProximaSettingsHitKind::RowBody, RowEnum });
			if (bEnabled)
			{
				if (LeftHit.bIsValid) { HitRegions.Add({ LeftHit, EProximaSettingsHitKind::RowLeft, RowEnum }); }
				if (RightHit.bIsValid) { HitRegions.Add({ RightHit, EProximaSettingsHitKind::RowRight, RowEnum }); }
			}
		};

		auto DrawToggleRow = [&](EProximaGraphicsMenuRow RowEnum, float Ry, const FString& Label, bool bOn, bool bEnabled)
		{
			const bool bSelected = (State.Selected == RowEnum);
			const bool bRowHovered = HUD.IsCanvasRectHovered(InnerX, Ry, InnerW, RowH);
			FBox2D ToggleHit;
			FProximaFrontendLayout::DrawHeliosToggle(HUD, *Font, InnerX, Ry, InnerW, RowH,
				Label, bOn, TextScale, bSelected, bRowHovered, ToggleHit, bEnabled);
			if (bEnabled)
			{
				HitRegions.Add({ FBox2D(FVector2D(InnerX, Ry), FVector2D(InnerX + InnerW, Ry + RowH)), EProximaSettingsHitKind::RowToggle, RowEnum });
			}
			else
			{
				HitRegions.Add({ FBox2D(FVector2D(InnerX, Ry), FVector2D(InnerX + InnerW, Ry + RowH)), EProximaSettingsHitKind::RowBody, RowEnum });
			}
		};

		const FString FrameVal = !State.bGraphicsAvailable ? TEXT("Unavailable")
			: (!FMath::IsFinite(State.Edited.FrameRateLimit) || State.Edited.FrameRateLimit < 0.0f ||
				(State.Edited.FrameRateLimit > 0.0f && State.Edited.FrameRateLimit < 1.0f))
			? TEXT("Invalid - change to repair")
			: State.Edited.FrameRateLimit == 0.0f ? TEXT("Unlimited")
			: FString::Printf(TEXT("%d FPS"), FMath::RoundToInt(State.Edited.FrameRateLimit));

		const FString FovVal = State.EditedFieldOfView == 0
			? TEXT("Default") : FString::Printf(TEXT("%d deg"), State.EditedFieldOfView);

		float CurY = RowsTopY;
		DrawToggleRow(EProximaGraphicsMenuRow::VSync, CurY, TEXT("VSync"), State.Edited.bVSync, State.bGraphicsAvailable);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::FrameLimit, CurY, TEXT("Frame Rate Limit"), FrameVal, State.bGraphicsAvailable);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::Quality, CurY, TEXT("Graphics Quality"),
			State.bGraphicsAvailable ? QualityText(State.Edited.OverallQuality).ToString() : TEXT("Unavailable"), State.bGraphicsAvailable);
		CurY += RowH + RowGap;
		DrawSliderRow(EProximaGraphicsMenuRow::MasterVolume, CurY, TEXT("Audio Master"), State.EditedAudio.Master, State.bAudioAvailable);
		CurY += RowH + RowGap;
		DrawSliderRow(EProximaGraphicsMenuRow::UIVolume, CurY, TEXT("Audio UI"), State.EditedAudio.UI, State.bAudioAvailable);
		CurY += RowH + RowGap;
		DrawSliderRow(EProximaGraphicsMenuRow::WorldVolume, CurY, TEXT("Audio World"), State.EditedAudio.World, State.bAudioAvailable);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::FieldOfView, CurY, TEXT("First-Person FOV"), FovVal, true);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::MouseSensitivity, CurY, TEXT("Mouse Sensitivity"),
			FString::Printf(TEXT("%d%%"), State.EditedMouseSensitivity), true);
		CurY += RowH + RowGap;
		DrawToggleRow(EProximaGraphicsMenuRow::Captions, CurY, TEXT("Sound Captions"), State.bEditedCaptions, State.bCaptionsAvailable);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::ColorblindMode, CurY, TEXT("Colorblind Palette"),
			ColorblindModeText(State.EditedColorblindMode).ToString(), true);
		CurY += RowH + RowGap;
		DrawToggleRow(EProximaGraphicsMenuRow::HighContrast, CurY, TEXT("High Contrast UI"), State.bEditedHighContrast, true);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::MenuTextSize, CurY, TEXT("Menu Text Size"),
			FString::Printf(TEXT("%d%%"), State.EditedMenuTextScale), true);
		CurY += RowH + RowGap;
		DrawSelectorRow(EProximaGraphicsMenuRow::Language, CurY, LanguageLabel.ToString(),
			LanguageText(Localization, State.EditedLanguage).ToString(), !State.AvailableLanguages.IsEmpty());

		// Status / feedback band above buttons
		const FString StatusMsg = !Feedback.IsEmpty()
			? Feedback.ToString()
			: (State.HasChanges() ? TEXT("Unsaved changes pending. Click APPLY CHANGES to commit.") : TEXT("All settings match current saved configuration."));
		const FLinearColor StatusColor = bDiscardConfirmationPending ? Amber
			: (!Feedback.IsEmpty() ? Cyan : (State.HasChanges() ? Emerald : Muted));
		HUD.DrawRect(FLinearColor(0.024f, 0.055f, 0.082f, 0.88f), InnerX, StatusBandY, InnerW, 30.0f * UiScale);
		HUD.DrawRect(StatusColor, InnerX, StatusBandY, 3.0f, 30.0f * UiScale);
		DrawFit(SmallFont, StatusMsg, StatusColor, InnerX + 10.0f,
			StatusBandY + (30.0f * UiScale - SmallFont->GetMaxCharHeight() * UiScale * 0.88f) * 0.44f,
			InnerW - 20.0f, UiScale * 0.88f);
	}
	else
	{
		DrawFit(Font, Feedback.IsEmpty() ? TEXT("Settings unavailable. Close and try again.") : Feedback.ToString(),
			Amber, InnerX, RowsTopY + 12.0f, InnerW, UiScale * 0.98f);
	}

	// Bottom buttons: APPLY CHANGES | RESET | CLOSE
	const bool bCanApply = bAvailable && State.HasChanges();
	const bool bApplySelected = bAvailable && State.Selected == EProximaGraphicsMenuRow::Apply;
	const FBox2D ApplyBox(FVector2D(InnerX, BtnBarY), FVector2D(InnerX + ApplyW, BtnBarY + BtnBarH));
	FProximaFrontendLayout::DrawHeliosButton(HUD, *Font, InnerX, BtnBarY, ApplyW, BtnBarH,
		TEXT("APPLY CHANGES"), UiScale * 0.92f, bApplySelected, bAvailable && HUD.IsCanvasBoxHovered(ApplyBox),
		bCanApply, bAvailable, true);
	if (bAvailable)
	{
		HitRegions.Add({ ApplyBox, EProximaSettingsHitKind::ApplyButton, EProximaGraphicsMenuRow::Apply });
	}

	const float ResetX = InnerX + ApplyW + BtnGap;
	const FBox2D ResetBox(FVector2D(ResetX, BtnBarY), FVector2D(ResetX + ResetW, BtnBarY + BtnBarH));
	FProximaFrontendLayout::DrawHeliosButton(HUD, *Font, ResetX, BtnBarY, ResetW, BtnBarH,
		TEXT("RESET"), UiScale * 0.92f, false, bCanApply && HUD.IsCanvasBoxHovered(ResetBox),
		false, bCanApply, true);
	if (bCanApply)
	{
		HitRegions.Add({ ResetBox, EProximaSettingsHitKind::ResetButton, EProximaGraphicsMenuRow::VSync });
	}

	const float CloseX = ResetX + ResetW + BtnGap;
	const FBox2D CloseBox(FVector2D(CloseX, BtnBarY), FVector2D(CloseX + CloseW, BtnBarY + BtnBarH));
	FProximaFrontendLayout::DrawHeliosButton(HUD, *Font, CloseX, BtnBarY, CloseW, BtnBarH,
		bDiscardConfirmationPending ? TEXT("DISCARD") : TEXT("CLOSE"), UiScale * 0.92f,
		false, HUD.IsCanvasBoxHovered(CloseBox), false, true, true);
	HitRegions.Add({ CloseBox, EProximaSettingsHitKind::CloseButton, EProximaGraphicsMenuRow::Apply });

	// Right-hand Controls Reference Helios Arc glassmorphic panel
	const float CtrlX = W * 0.595f;
	const float CtrlW = W * 0.360f;
	const float CtrlH = PanelH;
	FProximaFrontendLayout::DrawHeliosPanel(HUD, CtrlX, TopY, CtrlW, CtrlH, GlassBg, Hairline, Cyan, true);

	DrawFit(Font, TEXT("CONTROLS REFERENCE"), Cyan, CtrlX + 18.0f, TopY + 14.0f, CtrlW - 36.0f, UiScale * 1.18f);
	DrawFit(SmallFont, TEXT("KEYBOARD / MOUSE  &  GAMEPAD CONTROLLER"), Muted, CtrlX + 18.0f, TopY + 46.0f * UiScale, CtrlW - 36.0f, UiScale * 0.88f);
	HUD.DrawRect(Hairline, CtrlX + 16.0f, TopY + 68.0f * UiScale, CtrlW - 32.0f, 1.0f);

	float Cy = TopY + 80.0f * UiScale;
	const float RowStep = FMath::Min(38.0f * UiScale, (CtrlH - 96.0f * UiScale) / static_cast<float>(UE_ARRAY_COUNT(ShipboardControls)));
	const float KeyColW = CtrlW * 0.38f;
	const float ActionColX = CtrlX + CtrlW * 0.43f;
	const float ActionColW = CtrlW * 0.53f;
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(ShipboardControls); ++Idx)
	{
		if (Cy + RowStep > TopY + CtrlH - 10.0f) { break; }
		if (Idx % 2 == 0)
		{
			HUD.DrawRect(FLinearColor(0.024f, 0.055f, 0.082f, 0.72f), CtrlX + 12.0f, Cy - 3.0f, CtrlW - 24.0f, RowStep - 2.0f);
		}
		// Subtle keycap pill background
		HUD.DrawRect(FLinearColor(0.045f, 0.110f, 0.155f, 0.88f), CtrlX + 16.0f, Cy - 1.0f, KeyColW - 8.0f, RowStep - 6.0f);
		HUD.DrawRect(Emerald, CtrlX + 16.0f, Cy - 1.0f, 2.0f, RowStep - 6.0f);
		DrawFit(SmallFont, ShipboardControls[Idx].Key, Emerald, CtrlX + 24.0f, Cy + 2.0f, KeyColW - 20.0f, UiScale * 0.90f);
		DrawFit(SmallFont, ShipboardControls[Idx].Action, Primary, ActionColX, Cy + 2.0f, ActionColW, UiScale * 0.92f);
		Cy += RowStep;
	}
}

#undef LOCTEXT_NAMESPACE

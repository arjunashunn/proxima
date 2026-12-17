#include "UI/ProximaGraphicsSettingsMenu.h"

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Components/InputComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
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
		}
	}
}

void UProximaGraphicsSettingsMenu::Close()
{
	bOpen = false;
	bAvailable = false;
	bDiscardConfirmationPending = false;
	if (MenuInput)
	{
		const AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner());
		MenuInput->bBlockInput = HUD && (HUD->IsLootViewOpen() || HUD->IsPauseMenuOpen());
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
	const FLinearColor Primary(0.92f, 0.96f, 0.96f, 1.0f);
	const FLinearColor Muted(0.64f, 0.72f, 0.75f, 1.0f);
	const FLinearColor Accent(0.95f, 0.63f, 0.24f, 1.0f);
	const FLinearColor Cyan(0.32f, 0.78f, 0.90f, 1.0f);

	TArray<FText> Lines;
	Lines.Add(LOCTEXT("Title", "SETTINGS & CONTROLS"));
	Lines.Add(LOCTEXT("Controls", "Arrows / D-pad: select and change"));
	Lines.Add(LOCTEXT("Actions", "Enter / South: apply   Esc / East: close"));
	if (bAvailable)
	{
		UProximaLocalizationSubsystem* Localization = GetLocalization();
		FText LanguageLabel = Localization ? Localization->GetLocalizedText(TEXT("menu.language")) : LOCTEXT("LanguageLabel", "Language");
		if (LanguageLabel.ToString() == TEXT("menu.language")) { LanguageLabel = LOCTEXT("LanguageFallback", "Language"); }
		const FText Values[] = {
			State.bGraphicsAvailable ? FText::Format(LOCTEXT("VSyncValue", "VSync: {0}"), State.Edited.bVSync ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off")) : LOCTEXT("VSyncUnavailable", "VSync: unavailable"),
			State.bGraphicsAvailable ? FText::Format(LOCTEXT("FrameValue", "Frame limit: {0}"),
				!FMath::IsFinite(State.Edited.FrameRateLimit) || State.Edited.FrameRateLimit < 0.0f ||
				(State.Edited.FrameRateLimit > 0.0f && State.Edited.FrameRateLimit < 1.0f)
				? LOCTEXT("InvalidFrameLimit", "Invalid - change to repair")
				: State.Edited.FrameRateLimit == 0.0f ? LOCTEXT("Unlimited", "Unlimited")
				: FText::Format(LOCTEXT("FramesPerSecond", "{0} FPS"), FText::AsNumber(State.Edited.FrameRateLimit))) : LOCTEXT("FrameUnavailable", "Frame limit: unavailable"),
			State.bGraphicsAvailable ? FText::Format(LOCTEXT("QualityValue", "Quality: {0}"), QualityText(State.Edited.OverallQuality)) : LOCTEXT("QualityUnavailable", "Quality: unavailable"),
			State.bAudioAvailable ? FText::Format(LOCTEXT("MasterValue", "Audio master: {0}%"), FText::AsNumber(FMath::RoundToInt(State.EditedAudio.Master * 100.0f))) : LOCTEXT("MasterUnavailable", "Audio master: unavailable"),
			State.bAudioAvailable ? FText::Format(LOCTEXT("UIValue", "Audio UI: {0}%"), FText::AsNumber(FMath::RoundToInt(State.EditedAudio.UI * 100.0f))) : LOCTEXT("UIUnavailable", "Audio UI: unavailable"),
			State.bAudioAvailable ? FText::Format(LOCTEXT("WorldValue", "Audio world: {0}%"), FText::AsNumber(FMath::RoundToInt(State.EditedAudio.World * 100.0f))) : LOCTEXT("WorldUnavailable", "Audio world: unavailable"),
			FText::Format(LOCTEXT("FOVValue", "First-person field of view: {0}"), State.EditedFieldOfView == 0
				? LOCTEXT("DefaultFOV", "Default") : FText::AsNumber(State.EditedFieldOfView)),
			FText::Format(LOCTEXT("MouseSensValue", "Mouse sensitivity: {0}%"), FText::AsNumber(State.EditedMouseSensitivity)),
			State.bCaptionsAvailable ? FText::Format(LOCTEXT("CaptionsValue", "Sound captions: {0}"),
				State.bEditedCaptions ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off"))
				: LOCTEXT("CaptionsValueUnavailable", "Sound captions: unavailable"),
			FText::Format(LOCTEXT("ColorblindValue", "Colorblind palette: {0}"), ColorblindModeText(State.EditedColorblindMode)),
			FText::Format(LOCTEXT("HighContrastValue", "High contrast UI: {0}"),
				State.bEditedHighContrast ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off")),
			FText::Format(LOCTEXT("TextScaleValue", "Text size (supported screens): {0}%"), FText::AsNumber(State.EditedMenuTextScale)),
			FText::Format(LOCTEXT("LanguageValue", "{0}: {1}"), LanguageLabel,
				LanguageText(Localization, State.EditedLanguage)),
			LOCTEXT("Apply", "[ APPLY CHANGES ]")
		};
		static_assert(UE_ARRAY_COUNT(Values) == static_cast<int32>(EProximaGraphicsMenuRow::Count),
			"Every settings row needs a display value");
		for (int32 I = 0; I < UE_ARRAY_COUNT(Values); ++I)
		{
			Lines.Add(FText::Format(LOCTEXT("Selection", "{0} {1}"),
				I == static_cast<int32>(State.Selected) ? LOCTEXT("Selected", ">") : LOCTEXT("NotSelected", " "), Values[I]));
			if (I == static_cast<int32>(State.Selected) && !Feedback.IsEmpty())
			{
				Lines.Add(Feedback);
			}
		}
		Lines.Add(State.HasChanges() ? LOCTEXT("Unsaved", "Changes not applied.") : LOCTEXT("Unchanged", "No pending changes."));
		if (!State.OriginalLanguage.IsEmpty())
		{
			Lines.Add(LOCTEXT("LanguagePreview", "Language changes apply immediately across shipboard HUD and terminal screens."));
		}
	}
	if (!bAvailable && !Feedback.IsEmpty())
	{
		Lines.Add(Feedback);
	}
	Lines.Add(LOCTEXT("CloseHint", "F1 / Menu button also closes without applying."));

	// Cinematic translucent vignette backdrop so the live 3D ship interior breathes behind settings & controls.
	const FLinearColor AmberAccent(0.910f, 0.627f, 0.208f, 1.0f);   // #E8A035
	const FLinearColor TacticalCyan(0.220f, 0.776f, 0.910f, 1.0f);  // #38C6E8
	const FLinearColor FrostedSteel(0.05f, 0.075f, 0.105f, 0.90f);
	const FLinearColor DropShadow(0.004f, 0.008f, 0.014f, 0.58f);
	const FLinearColor SteelBorder(0.18f, 0.28f, 0.35f, 0.88f);
	HUD.DrawRect(FLinearColor(0.02f, 0.03f, 0.045f, 0.68f), 0.0f, 0.0f, Canvas.SizeX, Canvas.SizeY);
	HUD.DrawRect(FLinearColor(0.01f, 0.015f, 0.024f, 0.36f), 0.0f, 0.0f, Canvas.SizeX, Canvas.SizeY * 0.08f);
	HUD.DrawRect(FLinearColor(0.01f, 0.015f, 0.024f, 0.42f), 0.0f, Canvas.SizeY * 0.92f, Canvas.SizeX, Canvas.SizeY * 0.08f);

	const float LeftX = Canvas.SizeX * 0.05f;
	const float AvailableWidth = Canvas.SizeX * 0.51f;
	const float AvailableHeight = Canvas.SizeY * 0.88f;
	const float TopY = Canvas.SizeY * 0.06f;

	float LineHeight = 0.0f;
	for (const FText& Line : Lines)
	{
		float Width = 0.0f;
		float Height = 0.0f;
		HUD.GetTextSize(Line.ToString(), Width, Height, Font);
		LineHeight = FMath::Max(LineHeight, Height);
	}
	if (LineHeight <= 0.0f || AvailableWidth <= 16.0f || AvailableHeight <= 16.0f)
	{
		return;
	}
	const float UiScale = FMath::Clamp(Canvas.SizeX / 1600.0f, 0.90f, 1.35f);
	const float PreferredScale = (bAvailable ? State.EditedMenuTextScale : ProximaAccessibility::ReadMenuTextScale()) / 100.0f;
	const float Scale = FMath::Max(0.95f, UiScale * PreferredScale);
	const float RowPitch = LineHeight * Scale + 6.0f * UiScale;
	const int32 VisibleLines = FMath::FloorToInt((AvailableHeight - 36.0f) / RowPitch);
	if (VisibleLines < 1)
	{
		return;
	}
	TArray<FString> Wrapped;
	int32 SelectedLine = 0;
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		if (bAvailable && LineIndex == 3 + static_cast<int32>(State.Selected))
		{
			SelectedLine = Wrapped.Num();
		}
		TArray<FString> Words;
		Lines[LineIndex].ToString().ParseIntoArrayWS(Words);
		FString CurrentLine;
		for (const FString& Word : Words)
		{
			const FString Candidate = CurrentLine.IsEmpty() ? Word : CurrentLine + TEXT(" ") + Word;
			float Width = 0.0f, Height = 0.0f;
			HUD.GetTextSize(Candidate, Width, Height, Font);
			if (!CurrentLine.IsEmpty() && Width * Scale > AvailableWidth - 32.0f)
			{
				Wrapped.Add(CurrentLine);
				CurrentLine = Word;
			}
			else
			{
				CurrentLine = Candidate;
			}
		}
		Wrapped.Add(CurrentLine);
	}
	const int32 LastPage = FMath::Max(0, Wrapped.Num() - VisibleLines);
	const int32 Start = bAvailable && State.Selected == EProximaGraphicsMenuRow::Apply
		? FMath::Min(SelectedLine, LastPage)
		: FMath::Clamp(SelectedLine - VisibleLines / 2, 0, LastPage);
	const int32 End = FMath::Min(Start + VisibleLines, Wrapped.Num());
	const float PanelH = FMath::Max(RowPitch * (End - Start) + 40.0f, Canvas.SizeY * 0.80f);

	// Left Settings frosted-steel panel with drop-shadow & 2px amber top accent bar.
	HUD.DrawRect(DropShadow, LeftX + 5.0f, TopY + 6.0f, AvailableWidth, PanelH);
	HUD.DrawRect(SteelBorder, LeftX - 1.0f, TopY - 1.0f, AvailableWidth + 2.0f, PanelH + 2.0f);
	HUD.DrawRect(FrostedSteel, LeftX, TopY, AvailableWidth, PanelH);
	HUD.DrawRect(AmberAccent, LeftX, TopY, AvailableWidth, 2.0f);
	HUD.DrawRect(AmberAccent, LeftX, TopY, 3.0f, PanelH);

	for (int32 I = Start; I < End; ++I)
	{
		float Width = 0.0f, Height = 0.0f;
		HUD.GetTextSize(Wrapped[I], Width, Height, Font);
		const float DesiredLineScale = I == 0 ? FMath::Max(Scale * 1.25f, UiScale * 1.30f) : Scale;
		const float LineScale = Width > 0.0f ? FMath::Min(DesiredLineScale, (AvailableWidth - 32.0f) / Width) : DesiredLineScale;
		const bool bIsSelectedLine = bAvailable && I == SelectedLine;
		const float RowY = TopY + 18.0f + (I - Start) * RowPitch;
		if (bIsSelectedLine)
		{
			HUD.DrawRect(FLinearColor(0.24f, 0.15f, 0.05f, 0.92f), LeftX + 8.0f, RowY - 3.0f, AvailableWidth - 16.0f, RowPitch - 2.0f);
			HUD.DrawRect(AmberAccent, LeftX + 8.0f, RowY - 3.0f, 3.0f, RowPitch - 2.0f);
		}
		const FLinearColor RowColor = I == 0 ? AmberAccent : (bIsSelectedLine ? AmberAccent : Primary);
		HUD.DrawText(Wrapped[I], RowColor, LeftX + 18.0f, RowY, Font, LineScale);
	}

	// Right-hand Controls Reference frosted-steel panel with 2px cyan top accent bar.
	const float CtrlX = Canvas.SizeX * 0.58f;
	const float CtrlW = Canvas.SizeX * 0.37f;
	const float CtrlH = PanelH;
	HUD.DrawRect(DropShadow, CtrlX + 5.0f, TopY + 6.0f, CtrlW, CtrlH);
	HUD.DrawRect(SteelBorder, CtrlX - 1.0f, TopY - 1.0f, CtrlW + 2.0f, CtrlH + 2.0f);
	HUD.DrawRect(FrostedSteel, CtrlX, TopY, CtrlW, CtrlH);
	HUD.DrawRect(TacticalCyan, CtrlX, TopY, CtrlW, 2.0f);

	auto DrawFit = [&HUD, Font](const FString& Text, const FLinearColor& Color, float X, float Y, float MaxW, float DesiredScale)
	{
		float Tw = 0.0f, Th = 0.0f;
		HUD.GetTextSize(Text, Tw, Th, Font);
		const float FitScale = (Tw > 0.0f && MaxW > 8.0f) ? FMath::Min(DesiredScale, MaxW / Tw) : DesiredScale;
		HUD.DrawText(Text, Color, X, Y, Font, FitScale);
	};

	DrawFit(TEXT("CONTROLS REFERENCE"), TacticalCyan, CtrlX + 16.0f, TopY + 14.0f, CtrlW - 32.0f, UiScale * 1.25f);
	DrawFit(TEXT("KEYBOARD / MOUSE  &  GAMEPAD CONTROLLER"), Muted, CtrlX + 16.0f, TopY + 46.0f * UiScale, CtrlW - 32.0f, UiScale * 0.95f);
	HUD.DrawRect(FLinearColor(0.18f, 0.30f, 0.38f, 0.85f), CtrlX + 14.0f, TopY + 72.0f * UiScale, CtrlW - 28.0f, 1.5f);

	float Cy = TopY + 84.0f * UiScale;
	const float RowStep = FMath::Min(38.0f * UiScale, (CtrlH - 98.0f * UiScale) / static_cast<float>(UE_ARRAY_COUNT(ShipboardControls)));
	const float KeyColW = CtrlW * 0.36f;
	const float ActionColX = CtrlX + CtrlW * 0.41f;
	const float ActionColW = CtrlW * 0.55f;
	for (int32 Idx = 0; Idx < UE_ARRAY_COUNT(ShipboardControls); ++Idx)
	{
		if (Cy + RowStep > TopY + CtrlH - 10.0f) { break; }
		if (Idx % 2 == 0)
		{
			HUD.DrawRect(FLinearColor(0.032f, 0.052f, 0.072f, 0.72f), CtrlX + 10.0f, Cy - 3.0f, CtrlW - 20.0f, RowStep - 2.0f);
		}
		DrawFit(ShipboardControls[Idx].Key, AmberAccent, CtrlX + 16.0f, Cy, KeyColW, UiScale * 0.98f);
		DrawFit(ShipboardControls[Idx].Action, Primary, ActionColX, Cy, ActionColW, UiScale * 0.98f);
		Cy += RowStep;
	}
}

#undef LOCTEXT_NAMESPACE

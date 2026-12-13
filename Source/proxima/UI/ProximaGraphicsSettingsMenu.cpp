#include "UI/ProximaGraphicsSettingsMenu.h"

#include "Components/InputComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Player/ProximaCharacter.h"
#include "UI/ProximaRaidHUD.h"

#define LOCTEXT_NAMESPACE "ProximaGraphicsSettingsMenu"

namespace
{
	// Convenient choices, not limits on the value supported by the settings subsystem.
	constexpr float FrameLimits[] = { 0.0f, 30.0f, 60.0f, 120.0f, 144.0f, 240.0f };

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
}

void FProximaGraphicsMenuState::Reset(const FProximaPlayerGraphicsSettings& Current)
{
	Original = Edited = Current;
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
		Edited.bVSync = !Edited.bVSync;
		break;
	case EProximaGraphicsMenuRow::FrameLimit:
	{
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
		if (Edited.OverallQuality < 0 || Edited.OverallQuality > 4)
		{
			Edited.OverallQuality = Step > 0 ? 0 : 4;
		}
		else
		{
			Edited.OverallQuality = (Edited.OverallQuality + Step + 5) % 5;
		}
		break;
	default:
		break;
	}
}

bool FProximaGraphicsMenuState::HasChanges() const
{
	return Edited.bVSync != Original.bVSync || !SameFrameLimit(Edited.FrameRateLimit, Original.FrameRateLimit) ||
		Edited.OverallQuality != Original.OverallQuality;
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
	Bind(EKeys::Gamepad_Special_Left, &UProximaGraphicsSettingsMenu::ToggleLoot, true);
	Bind(EKeys::Escape, &UProximaGraphicsSettingsMenu::Dismiss, false);
	Bind(EKeys::Gamepad_FaceButton_Right, &UProximaGraphicsSettingsMenu::Dismiss, false);
	Bind(EKeys::Up, &UProximaGraphicsSettingsMenu::Up, false);
	Bind(EKeys::Down, &UProximaGraphicsSettingsMenu::Down, false);
	Bind(EKeys::Left, &UProximaGraphicsSettingsMenu::Left, false);
	Bind(EKeys::Right, &UProximaGraphicsSettingsMenu::Right, false);
	Bind(EKeys::Gamepad_DPad_Up, &UProximaGraphicsSettingsMenu::Up, false);
	Bind(EKeys::Gamepad_DPad_Down, &UProximaGraphicsSettingsMenu::Down, false);
	Bind(EKeys::Gamepad_DPad_Left, &UProximaGraphicsSettingsMenu::Left, false);
	Bind(EKeys::Gamepad_DPad_Right, &UProximaGraphicsSettingsMenu::Right, false);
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
	}
	CancelHeldRunInput();
	bOpen = true;
	bDiscardConfirmationPending = false;
	MenuInput->bBlockInput = true;
	FProximaPlayerGraphicsSettings Current;
	UProximaPlayerSettingsSubsystem* Settings = GetSettings();
	bAvailable = Settings && Settings->ReadGraphicsSettings(Current);
	if (bAvailable)
	{
		State.Reset(Current);
		Feedback = LOCTEXT("NotPaused", "The raid continues while this menu is open.");
	}
	else
	{
		Feedback = LOCTEXT("Unavailable", "Graphics settings unavailable. Close and try again.");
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
		MenuInput->bBlockInput = bOpen;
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
		HUD->ToggleLootView();
		if (HUD->IsLootViewOpen()) { CancelHeldRunInput(); }
		MenuInput->bBlockInput = HUD->IsLootViewOpen();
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
		HUD->CloseLootView();
	}
	if (MenuInput)
	{
		MenuInput->bBlockInput = false;
	}
}

void UProximaGraphicsSettingsMenu::Close()
{
	bOpen = false;
	bAvailable = false;
	bDiscardConfirmationPending = false;
	if (MenuInput)
	{
		MenuInput->bBlockInput = false;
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
	else if (!bOpen) { if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner())) { HUD->MoveLootSelection(-1); } }
}
void UProximaGraphicsSettingsMenu::Down()
{
	CancelDiscardConfirmation();
	if (bOpen && bAvailable) { State.Move(1); }
	else if (!bOpen) { if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner())) { HUD->MoveLootSelection(1); } }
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
		if (AProximaRaidHUD* HUD = Cast<AProximaRaidHUD>(GetOwner())) { HUD->RequestSelectedLootTake(); }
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
	if (!Settings || !Settings->ReadGraphicsSettings(Current))
	{
		Feedback = LOCTEXT("ReadFailed", "Settings unavailable; changes not applied.");
		return;
	}
	if (!State.BuildRequest(Current, Request))
	{
		Feedback = LOCTEXT("Conflict", "Settings changed elsewhere. Close and reopen to reload.");
		return;
	}
	if (!Settings->ApplyAndSaveGraphicsSettings(Request))
	{
		Feedback = LOCTEXT("ApplyFailed", "Request rejected; check the values and try again.");
		return;
	}
	if (Settings->ReadGraphicsSettings(Current))
	{
		State.Reset(Current);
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
	UFont* Font = GEngine->GetMediumFont();
	TArray<FText> Lines;
	Lines.Add(LOCTEXT("Title", "GRAPHICS SETTINGS"));
	if (!bOpen)
	{
		Lines.Add(LOCTEXT("OpenHint", "F1 / Menu button: open settings"));
	}
	else
	{
		Lines.Add(LOCTEXT("Controls", "Arrows / D-pad: select and change"));
		Lines.Add(LOCTEXT("Actions", "Enter / South: select   Esc / East: close"));
		if (bAvailable)
		{
			const FText Values[] = {
				FText::Format(LOCTEXT("VSyncValue", "VSync: {0}"), State.Edited.bVSync ? LOCTEXT("On", "On") : LOCTEXT("Off", "Off")),
				FText::Format(LOCTEXT("FrameValue", "Frame limit: {0}"),
					!FMath::IsFinite(State.Edited.FrameRateLimit) || State.Edited.FrameRateLimit < 0.0f ||
					(State.Edited.FrameRateLimit > 0.0f && State.Edited.FrameRateLimit < 1.0f)
					? LOCTEXT("InvalidFrameLimit", "Invalid - change to repair")
					: State.Edited.FrameRateLimit == 0.0f ? LOCTEXT("Unlimited", "Unlimited")
					: FText::Format(LOCTEXT("FramesPerSecond", "{0} FPS"), FText::AsNumber(State.Edited.FrameRateLimit))),
				FText::Format(LOCTEXT("QualityValue", "Quality: {0}"), QualityText(State.Edited.OverallQuality)),
				LOCTEXT("Apply", "Apply changes")
			};
			for (int32 I = 0; I < UE_ARRAY_COUNT(Values); ++I)
			{
				Lines.Add(FText::Format(LOCTEXT("Selection", "{0} {1}"),
					I == static_cast<int32>(State.Selected) ? LOCTEXT("Selected", ">") : LOCTEXT("NotSelected", " "), Values[I]));
			}
			Lines.Add(State.HasChanges() ? LOCTEXT("Unsaved", "Changes not applied.") : LOCTEXT("Unchanged", "No pending changes."));
		}
		if (!Feedback.IsEmpty())
		{
			Lines.Add(Feedback);
		}
		Lines.Add(LOCTEXT("CloseHint", "F1 / Menu button also closes without applying."));
	}

	const float AvailableWidth = Canvas.SizeX * 0.53f;
	const float AvailableHeight = Canvas.SizeY * 0.9f;
	float MaxWidth = 0.0f;
	float LineHeight = 0.0f;
	for (const FText& Line : Lines)
	{
		float Width = 0.0f;
		float Height = 0.0f;
		HUD.GetTextSize(Line.ToString(), Width, Height, Font);
		MaxWidth = FMath::Max(MaxWidth, Width);
		LineHeight = FMath::Max(LineHeight, Height);
	}
	if (MaxWidth <= 0.0f || LineHeight <= 0.0f || AvailableWidth <= 0.0f || AvailableHeight <= 0.0f)
	{
		return;
	}
	const float Scale = FMath::Min(1.0f, FMath::Min((AvailableWidth - 16.0f) / MaxWidth,
		(AvailableHeight - 16.0f) / (LineHeight * Lines.Num())));
	if (Scale <= 0.0f)
	{
		return;
	}
	const float X = Canvas.SizeX - AvailableWidth;
	const float Y = Canvas.SizeY * 0.05f;
	HUD.DrawRect(FLinearColor(0.0f, 0.0f, 0.0f, 0.95f), X, Y, AvailableWidth,
		LineHeight * Scale * Lines.Num() + 16.0f);
	for (int32 I = 0; I < Lines.Num(); ++I)
	{
		HUD.DrawText(Lines[I].ToString(), FLinearColor::White, X + 8.0f, Y + 8.0f + I * LineHeight * Scale, Font, Scale);
	}
}

#undef LOCTEXT_NAMESPACE

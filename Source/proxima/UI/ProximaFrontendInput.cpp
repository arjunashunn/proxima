#include "UI/ProximaRaidHUD.h"

#include "AI/ProximaCivilianActor.h"
#include "Audio/ProximaAudioSubsystem.h"
#include "Components/InputComponent.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaRaidMapCatalog.h"
#include "UI/ProximaGraphicsSettingsMenu.h"
#include "UI/ProximaLoadingScreenSubsystem.h"

namespace
{
	void PlayMenuInputSound(const APlayerController* Controller, EProximaAudioEvent Event)
	{
		if (!IsValid(Controller) || !Controller->IsLocalController() || !Controller->GetLocalPlayer())
		{
			return;
		}
		UGameInstance* Instance = Controller->GetGameInstance();
		UProximaAudioSubsystem* Audio = Instance ? Instance->GetSubsystem<UProximaAudioSubsystem>() : nullptr;
		if (Audio)
		{
			Audio->PostLocal(Event, FGuid::NewGuid().ToString(EGuidFormats::Digits));
		}
	}

	void ArmLocalTravelScreen(UWorld* World, const FString& DestinationPackage)
	{
		UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
		UProximaLoadingScreenSubsystem* Loading = Instance
			? Instance->GetSubsystem<UProximaLoadingScreenSubsystem>() : nullptr;
		if (Loading)
		{
			Loading->ArmLocalTravel(World, DestinationPackage);
		}
	}
}

void AProximaRaidHUD::HandleFrontendTravelFailure(UWorld* FailedWorld, ETravelFailure::Type FailureType, const FString& Error)
{
	if (FailedWorld != GetWorld() ||
		(Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Loading && !Frontend.bFrontendReturnTravelPending))
	{
		return;
	}
	Frontend.bWaitingExitConfirmation = false;
	Frontend.bFrontendTravelFailureObserved = true;
	Frontend.PrimaryMenuFeedback = Error.IsEmpty()
		? TEXT("Travel error reported; this request's outcome is unconfirmed and it may still complete.")
		: FString::Printf(TEXT("Travel error: %s. This request's outcome is unconfirmed and it may still complete."), *Error.Left(160));
}

void AProximaRaidHUD::HandleFrontendNetworkFailure(UWorld* FailedWorld, UNetDriver* FailedDriver,
	ENetworkFailure::Type FailureType, const FString& Error)
{
	UWorld* World = GetWorld();
	if (!World || FailedWorld != World || World->GetNetMode() != NM_Client || !IsValid(FailedDriver) ||
		World->GetNetDriver() != FailedDriver || !IsPrimaryMenuContext() || !IsFrontendAdmissionPending())
	{
		return;
	}
	Frontend.bWaitingExitConfirmation = false;
	Frontend.PrimaryMenuFeedback = Error.IsEmpty()
		? TEXT("Network error; the session outcome is unconfirmed and requests may still complete.")
		: FString::Printf(TEXT("Network error: %s. The session outcome is unconfirmed and requests may still complete."), *Error.Left(160));
}

void AProximaRaidHUD::RefreshPrimaryMenuInput()
{
	if (bMissionProviderOverlayOpen && !IsMissionProviderOverlayValid())
	{
		CloseMissionProviderOverlay();
		LastInteractionFeedback = TEXT("Mission provider unavailable; the view was closed. Submitted requests may still complete.");
	}
	if (!IsPrimaryMenuContext())
	{
		if (IsValid(PrimaryMenuInput))
		{
			if (GraphicsSettingsMenu)
			{
				GraphicsSettingsMenu->CloseFromMenu();
			}
		}
		if (IsValid(PrimaryMenuInput) || Frontend.bFrontendRequestPending ||
			Frontend.bFrontendDataAvailable || Frontend.bFrontendRaidMapsAvailable)
		{
			ClearFrontendData();
		}
		RemovePrimaryMenuInput();
		return;
	}
	const bool bAdmissionPending = IsFrontendAdmissionPending();
	if (!bAdmissionPending && Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Loading &&
		!Frontend.bFrontendReturnTravelPending)
	{
		if (Frontend.bWaitingExitConfirmation || Frontend.bWasAdmissionPending)
		{
			Frontend.PrimaryMenuFeedback.Reset();
		}
		Frontend.bWaitingExitConfirmation = false;
	}
	Frontend.bWasAdmissionPending = bAdmissionPending;
	if (bLootViewOpen)
	{
		if (GraphicsSettingsMenu)
		{
			GraphicsSettingsMenu->CloseFromMenu();
		}
		CloseLootView();
	}
	APlayerController* Controller = PlayerOwner;
	if (IsRunningDedicatedServer() || !FApp::CanEverRender() || !GEngine || !GEngine->GetSmallFont() ||
		!bShowHUD || bShowDebugInfo ||
		!IsValid(Controller) || !Controller->IsLocalController() ||
		!Controller->GetLocalPlayer() || !Controller->PlayerInput)
	{
		if (bMissionProviderOverlayOpen)
		{
			CloseMissionProviderOverlay();
			LastInteractionFeedback = TEXT("Mission provider view closed: local display or input unavailable. Submitted requests may still complete.");
			return;
		}
		RemovePrimaryMenuInput();
		return;
	}

	if (PrimaryMenuInputOwner.Get() == Controller && IsValid(PrimaryMenuInput))
	{
		if (!Controller->IsInputComponentInStack(PrimaryMenuInput))
		{
			if (AProximaCharacter* Character = Cast<AProximaCharacter>(Controller->GetPawn()))
			{
				Character->CancelHeldRunInput();
			}
			Controller->PushInputComponent(PrimaryMenuInput);
		}
		PrimaryMenuInput->bBlockInput = !IsGraphicsSettingsOpen();
		return;
	}

	RemovePrimaryMenuInput();
	PrimaryMenuInput = NewObject<UInputComponent>(this);
	PrimaryMenuInput->Priority = 2;
	PrimaryMenuInput->RegisterComponent();
	auto Bind = [this](const FKey& Key, void (AProximaRaidHUD::*Handler)(), bool bConsumeInput)
	{
		FInputKeyBinding& Binding = PrimaryMenuInput->BindKey(Key, IE_Pressed, this, Handler);
		Binding.bConsumeInput = bConsumeInput;
		Binding.bExecuteWhenPaused = true;
	};
	Bind(EKeys::Up, &AProximaRaidHUD::PrimaryMenuUp, false);
	Bind(EKeys::Gamepad_DPad_Up, &AProximaRaidHUD::PrimaryMenuUp, false);
	Bind(EKeys::Down, &AProximaRaidHUD::PrimaryMenuDown, false);
	Bind(EKeys::Gamepad_DPad_Down, &AProximaRaidHUD::PrimaryMenuDown, false);
	Bind(EKeys::Left, &AProximaRaidHUD::PrimaryMenuLeft, false);
	Bind(EKeys::Gamepad_DPad_Left, &AProximaRaidHUD::PrimaryMenuLeft, false);
	Bind(EKeys::Right, &AProximaRaidHUD::PrimaryMenuRight, false);
	Bind(EKeys::Gamepad_DPad_Right, &AProximaRaidHUD::PrimaryMenuRight, false);
	Bind(EKeys::Delete, &AProximaRaidHUD::PrimaryMenuClearSlot, true);
	Bind(EKeys::Gamepad_FaceButton_Left, &AProximaRaidHUD::PrimaryMenuClearSlot, true);
	Bind(EKeys::F5, &AProximaRaidHUD::PrimaryMenuRefresh, false);
	Bind(EKeys::Gamepad_FaceButton_Top, &AProximaRaidHUD::PrimaryMenuRefresh, false);
	Bind(EKeys::LeftMouseButton, &AProximaRaidHUD::PrimaryMenuPointerClick, true);
	{
		FInputKeyBinding& ReleaseBinding = PrimaryMenuInput->BindKey(EKeys::LeftMouseButton, IE_Released,
			this, &AProximaRaidHUD::PrimaryMenuPointerRelease);
		ReleaseBinding.bConsumeInput = false;
		ReleaseBinding.bExecuteWhenPaused = true;
	}
	Bind(EKeys::Q, &AProximaRaidHUD::PrimaryMenuRotatePreviewLeft, true);
	Bind(EKeys::E, &AProximaRaidHUD::PrimaryMenuInteractKey, true);
	Bind(EKeys::Enter, &AProximaRaidHUD::PrimaryMenuAccept, false);
	Bind(EKeys::Gamepad_FaceButton_Bottom, &AProximaRaidHUD::PrimaryMenuAccept, false);
	Bind(EKeys::Escape, &AProximaRaidHUD::PrimaryMenuBack, false);
	Bind(EKeys::Gamepad_FaceButton_Right, &AProximaRaidHUD::PrimaryMenuBack, false);
	Bind(EKeys::F1, &AProximaRaidHUD::PrimaryMenuSettings, true);
	Bind(EKeys::Gamepad_Special_Right, &AProximaRaidHUD::PrimaryMenuSettings, true);
	PrimaryMenuInputOwner = Controller;
	bFrontendPreviousMouseCursor = Controller->bShowMouseCursor;
	Controller->bShowMouseCursor = true;
	PrimaryMenuInput->bBlockInput = !IsGraphicsSettingsOpen();
	if (AProximaCharacter* Character = Cast<AProximaCharacter>(Controller->GetPawn()))
	{
		Character->CancelHeldRunInput();
	}
	Controller->PushInputComponent(PrimaryMenuInput);
}

bool AProximaRaidHUD::IsMissionProviderOverlayValid() const
{
	const AProximaGameState* State = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	const AProximaCivilianActor* Provider = MissionProviderActor.Get();
	const UProximaInteractionComponent* Interaction = GetLocalInteraction();
	return bMissionProviderOverlayOpen && State && State->FrontendMode == EProximaFrontendMode::Raid &&
		Interaction && MissionProviderSessionId.IsValid() &&
		Interaction->GetLocalInteractionSessionId() == MissionProviderSessionId &&
		IsValid(PlayerOwner) && PlayerOwner->GetPawn() == MissionProviderPawn.Get() &&
		IsValid(Provider) && !ExpectedMissionProviderId.IsEmpty() &&
		Provider->GetMissionProviderId() == ExpectedMissionProviderId;
}

void AProximaRaidHUD::OpenMissionProviderOverlay(AProximaCivilianActor* Provider)
{
	const AProximaGameState* State = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	const FString ProviderId = IsValid(Provider) ? Provider->GetMissionProviderId() : FString();
	const UProximaInteractionComponent* Interaction = GetLocalInteraction();
	const FGuid SessionId = Interaction ? Interaction->GetLocalInteractionSessionId() : FGuid();
	if (bMissionProviderOverlayOpen || !State || State->FrontendMode != EProximaFrontendMode::Raid ||
		!SessionId.IsValid() || !IsValid(PlayerOwner) || !PlayerOwner->GetLocalPlayer() || !PlayerOwner->PlayerInput ||
		!FApp::CanEverRender() || !GEngine || !GEngine->GetSmallFont() || !bShowHUD || bShowDebugInfo ||
		IsGraphicsSettingsOpen() || !IsValid(Provider) || ProviderId.TrimStartAndEnd().IsEmpty() || ProviderId.Len() > 128)
	{
		LastInteractionFeedback = TEXT("Mission provider view unavailable. Try interacting again.");
		return;
	}
	CloseLootView();
	ClearFrontendData();
	Frontend.PrimaryMenuState = FProximaPrimaryMenuState();
	Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	MissionProviderActor = Provider;
	MissionProviderPawn = PlayerOwner->GetPawn();
	MissionProviderSessionId = SessionId;
	ExpectedMissionProviderId = ProviderId;
	bMissionProviderOverlayOpen = true;
	RefreshPrimaryMenuInput();
	RequestFrontendData();
}

void AProximaRaidHUD::CloseMissionProviderOverlay()
{
	bMissionProviderOverlayOpen = false;
	MissionProviderActor.Reset();
	MissionProviderPawn.Reset();
	MissionProviderSessionId.Invalidate();
	ExpectedMissionProviderId.Reset();
	if (GraphicsSettingsMenu)
	{
		GraphicsSettingsMenu->CloseFromMenu();
	}
	RemovePrimaryMenuInput();
	ClearFrontendData();
	Frontend.PrimaryMenuState = FProximaPrimaryMenuState();
}

void AProximaRaidHUD::RemovePrimaryMenuInput()
{
	bDraggingCharacterPreview = false;
	if (APlayerController* Controller = PrimaryMenuInputOwner.Get())
	{
		Controller->PopInputComponent(PrimaryMenuInput);
		Controller->bShowMouseCursor = bFrontendPreviousMouseCursor;
	}
	if (IsValid(PrimaryMenuInput))
	{
		PrimaryMenuInput->DestroyComponent();
	}
	PrimaryMenuInput = nullptr;
	PrimaryMenuInputOwner.Reset();
	FrontendLayout.Reset();
}

void AProximaRaidHUD::MovePrimaryMenu(int32 Direction)
{
	FrontendLayout.Reset();
	if (IsGraphicsSettingsOpen() || IsFrontendAdmissionPending() || Frontend.bFrontendRequestPending ||
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading ||
		Frontend.bFrontendReturnTravelPending || Direction == 0)
	{
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection && !Frontend.bFrontendRaidMapsAvailable)
	{
		return;
	}
	Frontend.DiscardConfirmation.Reset();
	const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	if (GameState && (GameState->FrontendMode == EProximaFrontendMode::Results ||
		GameState->FrontendMode == EProximaFrontendMode::Rejected))
	{
		return;
	}
	Frontend.PrimaryMenuFeedback.Reset();
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Main)
	{
		Frontend.PrimaryMenuState.Move(Direction);
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection)
	{
		const int32 OptionCount = Frontend.bFrontendRaidMapsAvailable ? Frontend.FrontendRaidMaps.Maps.Num() : 0;
		Frontend.PrimaryMenuState.Move(Direction, OptionCount);
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
	{
		Frontend.PrimaryMenuState.Move(Direction, Frontend.bFrontendDataAvailable ? Frontend.FrontendProfile.EditableSlotIds().Num() + 2 : 1);
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders)
	{
		Frontend.PendingMissionRetry.bConfirmRetry = false;
		const int32 Count = Frontend.bFrontendDataAvailable ? Frontend.FrontendMissions.Missions.Num() : 0;
		Frontend.FrontendItemOffset = FMath::Clamp(Frontend.FrontendItemOffset + (Direction > 0 ? 1 : -1), 0, FMath::Max(0, Count - 1));
		Frontend.FrontendObjectiveOffset = 0;
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social && !SocialView.bPending)
	{
		SocialView.MoveSelection(Direction);
	}
}

void AProximaRaidHUD::AcceptPrimaryMenuSelection()
{
	FrontendLayout.Reset();
	if (IsGraphicsSettingsOpen())
	{
		return;
	}
	if (IsFrontendAdmissionPending() || Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading ||
		Frontend.bFrontendReturnTravelPending)
	{
		RequestExitWhileWaiting();
		return;
	}
	if (Frontend.bFrontendRequestPending)
	{
		return;
	}
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout ||
		(Frontend.bFrontendDataAvailable && Frontend.PrimaryMenuState.SelectedOption != Frontend.FrontendProfile.EditableSlotIds().Num()))
	{
		Frontend.DiscardConfirmation.Reset();
	}
	const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	if (GameState && (GameState->FrontendMode == EProximaFrontendMode::Results ||
		GameState->FrontendMode == EProximaFrontendMode::Rejected))
	{
		Frontend.PrimaryMenuFeedback.Reset();
		AProximaGameMode* GameMode = GetWorld()->GetAuthGameMode<AProximaGameMode>();
		if (!GameMode)
		{
			Frontend.PrimaryMenuFeedback = TEXT("Return unavailable. Only the local host can return after a terminal or rejected session.");
			return;
		}
		Frontend.bFrontendReturnTravelPending = true;
		Frontend.bFrontendTravelFailureObserved = false;
		Frontend.bWaitingExitConfirmation = false;
		Frontend.PrimaryMenuFeedback = TEXT("Return requested; waiting for the title world.");
		FProximaRaidMapOption StartupMap;
		if (UProximaRaidMapCatalog::TryGetRaidMapOption(FName(TEXT("ship_maintenance_bay")), StartupMap))
		{
			ArmLocalTravelScreen(GetWorld(), StartupMap.LongPackageName);
		}
		Frontend.FinishReturnTravelDispatch(GameMode->RequestReturnToLocalFrontend());
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection)
	{
		if (Frontend.bFrontendRaidMapsAvailable)
		{
			RequestSelectedLocalRaidMap();
		}
		else
		{
			RequestFrontendRaidMaps();
		}
		return;
	}
	Frontend.PrimaryMenuFeedback.Reset();
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
	{
		const int32 SlotCount = Frontend.FrontendProfile.EditableSlotIds().Num();
		if (!Frontend.bFrontendDataAvailable || Frontend.PrimaryMenuState.SelectedOption == SlotCount)
		{
			RequestFrontendData();
		}
		else if (Frontend.PrimaryMenuState.SelectedOption == SlotCount + 1)
		{
			Frontend.DiscardConfirmation.Reset();
			SaveFrontendLoadout();
		}
		else if (Frontend.FrontendProfile.EditableSlotIds().IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
		{
			if (Frontend.FrontendProfile.Stash.IsValidIndex(Frontend.SelectedStashItem))
			{
				AssignFrontendStashItem(Frontend.SelectedStashItem);
			}
			else
			{
				Frontend.PrimaryMenuFeedback = TEXT("Select a stash item with Left / Right before assigning.");
			}
		}
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders)
	{
		if (Frontend.bFrontendDataAvailable && Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
		{
			AcceptFrontendMission();
		}
		else
		{
			RequestFrontendData();
		}
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social)
	{
		AcceptSocialSelection();
		return;
	}

	switch (Frontend.PrimaryMenuState.Confirm())
	{
	case EProximaPrimaryMenuAction::CharacterLoadout:
		ClearFrontendData();
		EnsureFrontendCharacterPreview(FString());
		RequestFrontendData();
		break;
	case EProximaPrimaryMenuAction::MissionProviders:
		ClearFrontendData();
		RequestFrontendData();
		break;
	case EProximaPrimaryMenuAction::RaidSelection:
		RequestFrontendRaidMaps();
		break;
	case EProximaPrimaryMenuAction::Social:
		ClearFrontendData();
		RequestSocialView();
		break;
	case EProximaPrimaryMenuAction::OpenGraphicsSettings:
		OpenGraphicsSettingsFromMenu();
		break;
	case EProximaPrimaryMenuAction::Exit:
		if (IsValid(PlayerOwner) && PlayerOwner->IsLocalController())
		{
			UKismetSystemLibrary::QuitGame(this, PlayerOwner, EQuitPreference::Quit, false);
		}
		break;
	default:
		break;
	}
}

void AProximaRaidHUD::BackPrimaryMenu()
{
	FrontendLayout.Reset();
	if (IsGraphicsSettingsOpen())
	{
		return;
	}
	if (IsFrontendAdmissionPending() || Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading ||
		Frontend.bFrontendReturnTravelPending)
	{
		RequestExitWhileWaiting();
		return;
	}
	if (bMissionProviderOverlayOpen)
	{
		CloseMissionProviderOverlay();
		LastInteractionFeedback = TEXT("Mission provider closed. Submitted requests may still complete.");
		return;
	}
	const AProximaGameState* GameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	if (GameState && (GameState->FrontendMode == EProximaFrontendMode::Results ||
		GameState->FrontendMode == EProximaFrontendMode::Rejected))
	{
		return;
	}
	Frontend.PrimaryMenuFeedback.Reset();
	const bool bHasUnsavedEdits = Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout &&
		Frontend.bFrontendProfileEdited;
	const bool bSocialPending = Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social && SocialView.bPending;
	if (!Frontend.DiscardConfirmation.Confirm(EProximaDiscardAction::Back, bHasUnsavedEdits || Frontend.bFrontendRequestPending || bSocialPending))
	{
		Frontend.PrimaryMenuFeedback = (Frontend.bFrontendRequestPending || bSocialPending)
			? (bHasUnsavedEdits
				? TEXT("A request is pending and may complete. Press Back again to leave; unsaved edits will be discarded.")
				: TEXT("A request is pending and may complete. Press Back again to leave."))
			: TEXT("Unsaved loadout edits will be discarded. Press Back again to confirm.");
		return;
	}
	const bool bRequestMayStillComplete = Frontend.bFrontendRequestPending || bSocialPending;
	ClearFrontendData();
	Frontend.PrimaryMenuState.Back();
	if (bRequestMayStillComplete)
	{
		Frontend.PrimaryMenuFeedback = TEXT("The submitted request may still complete. Refresh the relevant view to reconcile.");
	}
}

void AProximaRaidHUD::RequestExitWhileWaiting()
{
	if (!IsPrimaryMenuContext() || !IsValid(PlayerOwner) || !PlayerOwner->IsLocalController() ||
		(!IsFrontendAdmissionPending() && Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::Loading &&
			!Frontend.bFrontendReturnTravelPending))
	{
		return;
	}
	if (!Frontend.bWaitingExitConfirmation)
	{
		Frontend.bWaitingExitConfirmation = true;
		Frontend.PrimaryMenuFeedback = TEXT("Waiting cannot be cancelled here; a submitted request may still complete. Select EXIT GAME or press Back again to quit.");
		return;
	}
	Frontend.bWaitingExitConfirmation = false;
	UKismetSystemLibrary::QuitGame(this, PlayerOwner, EQuitPreference::Quit, false);
}

void AProximaRaidHUD::OpenGraphicsSettingsFromMenu()
{
	Frontend.PendingMissionRetry.bConfirmRetry = false;
	if (!GraphicsSettingsMenu)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Graphics settings are unavailable.");
		return;
	}
	GraphicsSettingsMenu->OpenFromMenu();
}

void AProximaRaidHUD::ToggleGraphicsSettingsFromMenu()
{
	if (IsGraphicsSettingsOpen())
	{
		if (GraphicsSettingsMenu->RequestCloseFromMenu() && PrimaryMenuInput)
		{
			PrimaryMenuInput->bBlockInput = true;
		}
	}
	else
	{
		OpenGraphicsSettingsFromMenu();
	}
}

bool AProximaRaidHUD::IsGraphicsSettingsOpen() const
{
	return GraphicsSettingsMenu && GraphicsSettingsMenu->IsOpen();
}

bool AProximaRaidHUD::IsFrontendAdmissionPending() const
{
	const UWorld* World = GetWorld();
	const AProximaGameState* State = World ? World->GetGameState<AProximaGameState>() : nullptr;
	return !State || State->FrontendMode == EProximaFrontendMode::AdmissionPending;
}

bool AProximaRaidHUD::HasUnresolvedLocalRaidTravel() const
{
	UGameInstance* GameInstance = GetGameInstance();
	const UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	return Api && Api->IsLocalRaidTravelContext();
}

void AProximaRaidHUD::RequestSelectedLocalRaidMap()
{
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection || IsFrontendAdmissionPending())
	{
		return;
	}
	if (HasUnresolvedLocalRaidTravel())
	{
		Frontend.PrimaryMenuFeedback = TEXT("A previous local raid request remains unresolved. Another launch is unavailable.");
		return;
	}
	if (!Frontend.bFrontendRaidMapsAvailable ||
		!Frontend.FrontendRaidMaps.Maps.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
	{
		Frontend.PrimaryMenuFeedback = TEXT("No authenticated ship raid destination is selected.");
		return;
	}
	const FProximaFrontendRaidMapChoice& Choice = Frontend.FrontendRaidMaps.Maps[Frontend.PrimaryMenuState.SelectedOption];
	FProximaRaidMapOption Option;
	if (!UProximaRaidMapCatalog::TryGetRaidMapOption(Choice.MapId, Option))
	{
		Frontend.PrimaryMenuFeedback = TEXT("The selected ship destination is not in the native map allowlist.");
		return;
	}
	if (!Option.bAvailable)
	{
		Frontend.PrimaryMenuFeedback = Option.AvailabilityError.IsEmpty()
			? TEXT("This ship interior is not available in this build.")
			: Option.AvailabilityError.ToString();
		return;
	}

	if (!FParse::Param(FCommandLine::Get(), TEXT("ProximaLocalRaid")))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Local raid launch requires explicit -ProximaLocalRaid mode. Online admission is unavailable.");
		return;
	}

	UWorld* World = GetWorld();
	AProximaGameMode* GameMode = World ? World->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!GameMode)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Local raid travel requires the authoritative local host.");
		return;
	}
	Frontend.PrimaryMenuState.Page = EProximaPrimaryMenuPage::Loading;
	Frontend.bFrontendTravelFailureObserved = false;
	Frontend.bWaitingExitConfirmation = false;
	Frontend.PrimaryMenuFeedback = TEXT("Travel requested; waiting for the ship map. This is not a load confirmation.");
	ArmLocalTravelScreen(World, Option.LongPackageName);
	Frontend.FinishRaidTravelDispatch(GameMode->RequestLocalRaidMapTravel(Option.MapId));
}

void AProximaRaidHUD::PrimaryMenuUp()
{
	MovePrimaryMenu(-1);
}

void AProximaRaidHUD::PrimaryMenuDown()
{
	MovePrimaryMenu(1);
}

void AProximaRaidHUD::PrimaryMenuLeft()
{
	FrontendLayout.Reset();
	if (IsGraphicsSettingsOpen() || IsFrontendAdmissionPending() || Frontend.bFrontendRequestPending) { return; }
	Frontend.DiscardConfirmation.Reset();
	Frontend.PendingMissionRetry.bConfirmRetry = false;
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social)
	{
		ChangeSocialTab(-1);
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders &&
		Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
	{
		Frontend.FrontendObjectiveOffset = FMath::Max(0, Frontend.FrontendObjectiveOffset - 1);
	}
	else
	{
		AdjustFrontendSlot(-1);
	}
}

void AProximaRaidHUD::PrimaryMenuRight()
{
	FrontendLayout.Reset();
	if (IsGraphicsSettingsOpen() || IsFrontendAdmissionPending() || Frontend.bFrontendRequestPending) { return; }
	Frontend.DiscardConfirmation.Reset();
	Frontend.PendingMissionRetry.bConfirmRetry = false;
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social)
	{
		ChangeSocialTab(1);
	}
	else if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders &&
		Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
	{
		const int32 Count = Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].Objectives.Num();
		Frontend.FrontendObjectiveOffset = FMath::Min(Frontend.FrontendObjectiveOffset + 1,
			FMath::Max(0, Count - FProximaFrontendLayout::ObjectivePageSize));
	}
	else
	{
		AdjustFrontendSlot(1);
	}
}

void AProximaRaidHUD::PrimaryMenuClearSlot()
{
	if (IsGraphicsSettingsOpen() || IsFrontendAdmissionPending() || Frontend.bFrontendRequestPending)
	{
		return;
	}
	FrontendLayout.Reset();
	Frontend.DiscardConfirmation.Reset();
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders)
	{
		if (bMissionProviderOverlayOpen && !IsMissionProviderOverlayValid())
		{
			Frontend.PendingMissionRetry.bConfirmRetry = false;
			Frontend.PrimaryMenuFeedback = TEXT("Mission provider session changed; refresh the original provider view.");
		}
		else if (Frontend.PrepareMissionRetry())
		{
			AcceptFrontendMission();
		}
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social)
	{
		RetrySocialMutation();
		return;
	}
	Frontend.ClearSelectedSlot();
}

void AProximaRaidHUD::PrimaryMenuRefresh()
{
	if (!IsGraphicsSettingsOpen() && !IsFrontendAdmissionPending() &&
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Social)
	{
		RequestSocialView();
	}
	else if (!IsGraphicsSettingsOpen() && !IsFrontendAdmissionPending() &&
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection)
	{
		RequestFrontendRaidMaps();
	}
	else if (!IsGraphicsSettingsOpen() && !IsFrontendAdmissionPending() &&
		(Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout ||
			Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders))
	{
		RequestFrontendData();
	}
}

void AProximaRaidHUD::PrimaryMenuPointerClick()
{
	APlayerController* Controller = PrimaryMenuInputOwner.Get();
	ULocalPlayer* LocalPlayer = Controller ? Controller->GetLocalPlayer() : nullptr;
	const AProximaGameState* State = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	if (!Controller || !LocalPlayer || !IsPrimaryMenuContext() || IsGraphicsSettingsOpen() ||
		!FrontendLayout.IsCurrent(
			static_cast<int32>(Frontend.PrimaryMenuState.Page),
			State ? static_cast<int32>(State->FrontendMode) : INDEX_NONE))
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
		!FProximaFrontendLayout::ViewportToCanvas(FVector2D(MouseX, MouseY), FVector2D(ViewportX, ViewportY),
			LocalPlayer->Origin, LocalPlayer->Size, FrontendLayout.CanvasSize, Local))
	{
		return;
	}
	const FProximaFrontendHitRegion* Hit = FrontendLayout.HitTest(Local);
	if (!Hit)
	{
		if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout &&
			FrontendLayout.PreviewViewportBounds.bIsValid &&
			FrontendLayout.PreviewViewportBounds.IsInside(Local))
		{
			bDraggingCharacterPreview = true;
			LastPreviewDragMouseX = MouseX;
		}
		return;
	}
	const FProximaFrontendHitRegion Selected = *Hit;
	if (IsFrontendAdmissionPending() && Selected.Action != EProximaFrontendHitAction::ExitWhileWaiting)
	{
		return;
	}
	PlayMenuInputSound(Controller, Selected.Action == EProximaFrontendHitAction::Back
		? EProximaAudioEvent::UiCancel : EProximaAudioEvent::UiConfirm);
	FrontendLayout.Reset();
	if (Selected.Action != EProximaFrontendHitAction::Back && Selected.Action != EProximaFrontendHitAction::Refresh)
	{
		Frontend.DiscardConfirmation.Reset();
	}
	if (Selected.Action != EProximaFrontendHitAction::MissionRetry)
	{
		Frontend.PendingMissionRetry.bConfirmRetry = false;
	}
	switch (Selected.Action)
	{
	case EProximaFrontendHitAction::MainOption:
		if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::Main && Selected.Index >= 0 && Selected.Index < 6)
		{
			Frontend.PrimaryMenuState.SelectedOption = Selected.Index;
			AcceptPrimaryMenuSelection();
		}
		break;
	case EProximaFrontendHitAction::Back: BackPrimaryMenu(); break;
	case EProximaFrontendHitAction::Slot:
		if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout &&
			Frontend.FrontendProfile.EditableSlotIds().IsValidIndex(Selected.Index))
		{
			Frontend.PrimaryMenuState.SelectedOption = Selected.Index;
		}
		break;
	case EProximaFrontendHitAction::SlotClear:
		PrimaryMenuClearSlot();
		break;
	case EProximaFrontendHitAction::EquipSelected:
		if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout &&
			Frontend.FrontendProfile.Stash.IsValidIndex(Frontend.SelectedStashItem))
		{
			AssignFrontendStashItem(Frontend.SelectedStashItem);
		}
		break;
	case EProximaFrontendHitAction::StashItem:
		if (Frontend.SelectedStashItem == Selected.Index)
		{
			AssignFrontendStashItem(Selected.Index);
		}
		else
		{
			Frontend.SelectStashItem(Selected.Index);
		}
		break;
	case EProximaFrontendHitAction::StashPrevious:
		Frontend.FrontendItemOffset = FMath::Max(0, Frontend.FrontendItemOffset - 1); break;
	case EProximaFrontendHitAction::StashNext:
		Frontend.FrontendItemOffset = FMath::Min(Frontend.FrontendItemOffset + 1,
			FMath::Max(0, Frontend.FrontendProfile.Stash.Num() - FProximaFrontendLayout::StashPageSize)); break;
	case EProximaFrontendHitAction::Refresh: PrimaryMenuRefresh(); break;
	case EProximaFrontendHitAction::Save: SaveFrontendLoadout(); break;
	case EProximaFrontendHitAction::MissionPrevious: MovePrimaryMenu(-1); break;
	case EProximaFrontendHitAction::MissionNext: MovePrimaryMenu(1); break;
	case EProximaFrontendHitAction::ObjectivePrevious: PrimaryMenuLeft(); break;
	case EProximaFrontendHitAction::ObjectiveNext: PrimaryMenuRight(); break;
	case EProximaFrontendHitAction::MissionAccept: AcceptFrontendMission(); break;
	case EProximaFrontendHitAction::MissionRetry: PrimaryMenuClearSlot(); break;
	case EProximaFrontendHitAction::SocialPreviousTab: ChangeSocialTab(-1); break;
	case EProximaFrontendHitAction::SocialNextTab: ChangeSocialTab(1); break;
	case EProximaFrontendHitAction::SocialPreviousEntry: MovePrimaryMenu(-1); break;
	case EProximaFrontendHitAction::SocialNextEntry: MovePrimaryMenu(1); break;
	case EProximaFrontendHitAction::SocialAccept: AcceptSocialSelection(); break;
	case EProximaFrontendHitAction::SocialRetry: RetrySocialMutation(); break;
	case EProximaFrontendHitAction::RaidOption:
		if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection &&
			Frontend.bFrontendRaidMapsAvailable && Frontend.FrontendRaidMaps.Maps.IsValidIndex(Selected.Index))
		{
			Frontend.PrimaryMenuState.SelectedOption = Selected.Index;
		}
		break;
	case EProximaFrontendHitAction::RaidLaunch: RequestSelectedLocalRaidMap(); break;
	case EProximaFrontendHitAction::ReturnToTitle: AcceptPrimaryMenuSelection(); break;
	case EProximaFrontendHitAction::ExitWhileWaiting: RequestExitWhileWaiting(); break;
	default: break;
	}
}

void AProximaRaidHUD::PrimaryMenuAccept()
{
	if (!IsGraphicsSettingsOpen())
	{
		PlayMenuInputSound(PrimaryMenuInputOwner.Get(), EProximaAudioEvent::UiConfirm);
	}
	AcceptPrimaryMenuSelection();
}

void AProximaRaidHUD::PrimaryMenuBack()
{
	if (!IsGraphicsSettingsOpen())
	{
		PlayMenuInputSound(PrimaryMenuInputOwner.Get(), EProximaAudioEvent::UiCancel);
	}
	BackPrimaryMenu();
}

void AProximaRaidHUD::PrimaryMenuSettings()
{
	Frontend.DiscardConfirmation.Reset();
	if (Frontend.bWaitingExitConfirmation)
	{
		Frontend.PrimaryMenuFeedback.Reset();
	}
	Frontend.bWaitingExitConfirmation = false;
	ToggleGraphicsSettingsFromMenu();
}

void AProximaRaidHUD::PrimaryMenuPointerRelease()
{
	bDraggingCharacterPreview = false;
}

void AProximaRaidHUD::PrimaryMenuRotatePreviewLeft()
{
	if (!IsGraphicsSettingsOpen() && Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
	{
		RotateFrontendCharacterPreview(-22.5f);
	}
}

void AProximaRaidHUD::PrimaryMenuRotatePreviewRight()
{
	if (!IsGraphicsSettingsOpen() && Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
	{
		RotateFrontendCharacterPreview(22.5f);
	}
}

void AProximaRaidHUD::PrimaryMenuInteractKey()
{
	if (IsGraphicsSettingsOpen())
	{
		return;
	}
	if (bMissionProviderOverlayOpen)
	{
		PlayMenuInputSound(PrimaryMenuInputOwner.Get(), EProximaAudioEvent::UiCancel);
		BackPrimaryMenu();
		return;
	}
	if (Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
	{
		RotateFrontendCharacterPreview(22.5f);
	}
}

void AProximaRaidHUD::UpdatePreviewPointerDrag()
{
	if (!bDraggingCharacterPreview)
	{
		return;
	}
	APlayerController* Controller = PrimaryMenuInputOwner.Get();
	if (!IsValid(Controller) || !IsPrimaryMenuContext() || IsGraphicsSettingsOpen() ||
		Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout ||
		!Controller->IsInputKeyDown(EKeys::LeftMouseButton))
	{
		bDraggingCharacterPreview = false;
		return;
	}
	float MouseX = 0.0f;
	float MouseY = 0.0f;
	if (Controller->GetMousePosition(MouseX, MouseY))
	{
		const float DeltaX = MouseX - LastPreviewDragMouseX;
		LastPreviewDragMouseX = MouseX;
		if (FMath::Abs(DeltaX) > 0.25f)
		{
			RotateFrontendCharacterPreview(DeltaX * 0.55f);
		}
	}
}


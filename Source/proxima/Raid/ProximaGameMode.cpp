#include "Raid/ProximaGameMode.h"

#include "Core/ProximaLog.h"
#include "Components/SphereComponent.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "UI/ProximaRaidHUD.h"

namespace
{
	bool HasConfiguredExtractionEndpoint(UWorld* World)
	{
		if (!World || !World->PersistentLevel)
		{
			return false;
		}

		for (TActorIterator<AProximaExtractionZone> It(World); It; ++It)
		{
			const AProximaExtractionZone* Zone = *It;
			if (IsValid(Zone) && Zone->HasAuthority() && Zone->EndpointId.IsValid() &&
				FMath::IsFinite(Zone->ZoneRadius) && Zone->ZoneRadius > 0.0f &&
				FMath::IsFinite(Zone->HoldDurationSeconds) && Zone->HoldDurationSeconds > 0.0f &&
				IsValid(Zone->TriggerVolume.Get()))
			{
				return true;
			}
		}

		return false;
	}
}

AProximaGameMode::AProximaGameMode()
{
	DefaultPawnClass = AProximaCharacter::StaticClass();
	GameStateClass = AProximaGameState::StaticClass();
	HUDClass = AProximaRaidHUD::StaticClass();
}

void AProximaGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (!HasAuthority())
	{
		return;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		UE_LOG(LogProxima, Error, TEXT("Raid GameState is unavailable; raid lifecycle cannot start."));
		return;
	}

	FProximaRaidId NewRaidId;
	NewRaidId.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	RaidGameState->SetAuthoritativeRaidState(NewRaidId, EProximaRaidPhase::WaitingPlayers, 1);
}

void AProximaGameMode::Logout(AController* Exiting)
{
	if (HasAuthority())
	{
		if (APlayerController* PlayerController = Cast<APlayerController>(Exiting))
		{
			const TWeakObjectPtr<APlayerController> ControllerKey(PlayerController);
			if (const FProximaParticipantId* RegisteredParticipantId = ParticipantIdsByController.Find(ControllerKey))
			{
				const FProximaParticipantId ParticipantId = *RegisteredParticipantId;
				FinalizeParticipantOutcomeById(ParticipantId, EProximaRaidOutcome::Disconnected, TEXT("PlayerDisconnected"));
				ParticipantIdsByController.Remove(ControllerKey);
			}
		}
	}

	Super::Logout(Exiting);
}

bool AProximaGameMode::TransitionRaidPhase(EProximaRaidPhase NewPhase)
{
	if (!HasAuthority() || NewPhase == EProximaRaidPhase::Complete || NewPhase == EProximaRaidPhase::Aborted)
	{
		return false;
	}

	if (NewPhase == EProximaRaidPhase::Closing)
	{
		return BeginRaidClosing();
	}

	if (NewPhase == EProximaRaidPhase::Active && !HasEligibleParticipant())
	{
		return false;
	}

	return TransitionRaidPhaseInternal(NewPhase, TEXT("RaidClosing"));
}

bool AProximaGameMode::ActivateRaid()
{
	return TransitionRaidPhase(EProximaRaidPhase::Active);
}

bool AProximaGameMode::BeginRaidClosing()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Complete)
	{
		return true;
	}

	if (RegisteredParticipants.IsEmpty())
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidClosed")))
		{
			return false;
		}
	}
	else if (RaidGameState->RaidPhase != EProximaRaidPhase::Closing)
	{
		return false;
	}

	if (!FinalizeUnresolvedParticipants(EProximaRaidOutcome::Abandoned, TEXT("RaidClosedUnextracted")))
	{
		return false;
	}

	UpdateRaidCompletionState();
	return GetProximaGameState() && GetProximaGameState()->RaidPhase == EProximaRaidPhase::Complete;
}

bool AProximaGameMode::CompleteRaid()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Closing ||
		!CanFinalizeRaid(RegisteredParticipants.Num(), FinalizedResults.Num()))
	{
		return false;
	}

	return TransitionRaidPhaseInternal(EProximaRaidPhase::Complete, TEXT("RaidClosed"));
}

bool AProximaGameMode::AbortRaid()
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || RaidGameState->RaidPhase == EProximaRaidPhase::Complete || RaidGameState->RaidPhase == EProximaRaidPhase::Aborted)
	{
		return false;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidAborted")))
		{
			return false;
		}
	}
	else if (RaidGameState->RaidPhase != EProximaRaidPhase::Creating &&
		RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers &&
		RaidGameState->RaidPhase != EProximaRaidPhase::Closing)
	{
		return false;
	}

	if (!FinalizeUnresolvedParticipants(EProximaRaidOutcome::Aborted, TEXT("RaidAborted")))
	{
		return false;
	}

	return TransitionRaidPhaseInternal(EProximaRaidPhase::Aborted, TEXT("RaidAborted"));
}

bool AProximaGameMode::BootstrapAuthenticatedParticipant(
	AProximaCharacter* Character,
	const FProximaParticipantId& AuthenticatedParticipantId,
	const FGuid& WeaponInstanceId,
	const FProximaRaidParticipantAdmissionPolicy& AdmissionPolicy,
	const FProximaWeaponEligibilityCheck& WeaponPolicy,
	const FProximaHitscanShotValidator& ShotPolicy,
	const FProximaExtractionEligibilityCheck& ExtractionPolicy)
{
	UWorld* World = GetWorld();
	AProximaGameState* RaidGameState = GetProximaGameState();
	FGuid RaidInstanceId;
	APlayerController* PlayerController = IsValid(Character) ? Cast<APlayerController>(Character->GetController()) : nullptr;
	UProximaExtractionComponent* Extraction = IsValid(Character) ? Character->FindComponentByClass<UProximaExtractionComponent>() : nullptr;
	UProximaInteractionComponent* Interaction = IsValid(Character) ? Character->GetInteractionComponent() : nullptr;
	UProximaInventoryComponent* Inventory = IsValid(Character) ? Character->GetInventoryComponent() : nullptr;
	UProximaInventoryContainerComponent* Destination = IsValid(Character) ? Character->GetRaidInventoryDestination() : nullptr;

	if (!HasAuthority() || !World || World->GetAuthGameMode<AProximaGameMode>() != this ||
		!HasConfiguredExtractionEndpoint(World) ||
		!IsValid(Character) || Character->GetWorld() != World || !Character->HasAuthority() ||
		!PlayerController || !PlayerController->HasAuthority() || PlayerController->GetPawn() != Character ||
		!PlayerController->GetPlayerState<APlayerState>() || !IsValid(Extraction) ||
		!IsValid(Extraction->GetOwner()) || Extraction->GetOwner() != Character || !Extraction->GetOwner()->HasAuthority() ||
		!IsValid(Interaction) || Interaction->GetOwner() != Character ||
		!IsValid(Inventory) || Inventory->GetOwner() != Character || Inventory->IsInitialized() ||
		!IsValid(Destination) || Destination->GetOwner() != Character || Destination->GetContainerId().IsValid() ||
		ParticipantInventoryMaxItemSlots < 1 || ParticipantInventoryMaxItemSlots > 100 ||
		!AuthenticatedParticipantId.IsValid() || !WeaponInstanceId.IsValid() ||
		!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RaidGameState->RaidInstanceId.TryToGuid(RaidInstanceId) ||
		!AdmissionPolicy.IsBound() || !WeaponPolicy.IsBound() || !ShotPolicy.IsBound() || !ExtractionPolicy.IsBound() ||
		RegisteredParticipants.Contains(AuthenticatedParticipantId.Value) ||
		FinalizedResults.Contains(AuthenticatedParticipantId.Value) ||
		ParticipantIdsByController.Contains(TWeakObjectPtr<APlayerController>(PlayerController)) ||
		Extraction->bParticipantIdentityBound || Extraction->bParticipantEligible ||
		Extraction->ExtractionState != EProximaExtractionState::Inactive ||
		Extraction->FinalizedResult.ParticipantId.IsValid() ||
		Extraction->bRequiresInjectedExtractionPolicy || Extraction->InjectedExtractionPolicy.IsBound())
	{
		return false;
	}

	FGuid RevalidatedRaidInstanceId;
	if (!AdmissionPolicy.Execute(RaidGameState->RaidInstanceId, AuthenticatedParticipantId) ||
		!HasAuthority() || GetWorld() != World || !IsValid(World) ||
		World->GetAuthGameMode<AProximaGameMode>() != this || GetProximaGameState() != RaidGameState ||
		!IsValid(RaidGameState) || RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers ||
		!RaidGameState->RaidInstanceId.TryToGuid(RevalidatedRaidInstanceId) || RevalidatedRaidInstanceId != RaidInstanceId ||
		!HasConfiguredExtractionEndpoint(World) || !IsValid(Character) || !Character->HasAuthority() ||
		!IsValid(PlayerController) || Character->GetController() != PlayerController || !PlayerController->HasAuthority() ||
		PlayerController->GetPawn() != Character || !PlayerController->GetPlayerState<APlayerState>() ||
		!IsValid(Extraction) || !IsValid(Extraction->GetOwner()) || Extraction->GetOwner() != Character ||
		!Extraction->GetOwner()->HasAuthority() ||
		!AuthenticatedParticipantId.IsValid() || !WeaponInstanceId.IsValid() ||
		!AdmissionPolicy.IsBound() || !WeaponPolicy.IsBound() || !ShotPolicy.IsBound() || !ExtractionPolicy.IsBound() ||
		RegisteredParticipants.Contains(AuthenticatedParticipantId.Value) ||
		FinalizedResults.Contains(AuthenticatedParticipantId.Value) ||
		ParticipantIdsByController.Contains(TWeakObjectPtr<APlayerController>(PlayerController)) ||
		Extraction->bParticipantIdentityBound || Extraction->bParticipantEligible ||
		Extraction->ExtractionState != EProximaExtractionState::Inactive ||
		Extraction->FinalizedResult.ParticipantId.IsValid() ||
		Extraction->bRequiresInjectedExtractionPolicy || Extraction->InjectedExtractionPolicy.IsBound())
	{
		return false;
	}

	if (!Character->InstallRaidWeaponPolicies(RaidInstanceId, WeaponInstanceId, WeaponPolicy, ShotPolicy))
	{
		return false;
	}

	if (!Extraction->InstallExtractionEligibilityPolicyOnServer(ExtractionPolicy))
	{
		return false;
	}

	Interaction->SetLootRequestValidator(FProximaLootRequestValidator::CreateUObject(
		this, &AProximaGameMode::ValidateLootRequestOnServer));
	Inventory->SetTransferValidator(FProximaInventoryTransferValidator::CreateUObject(
		this, &AProximaGameMode::ValidateInventoryTransferOnServer));
	if (!Interaction->ConfigureLootInteractionOnServer(250.0f, 6.0f, 3.0f) ||
		!Character->InitializeRaidInventoryOnServer(RaidInstanceId, ParticipantInventoryMaxItemSlots))
	{
		return false;
	}

	return Character->BindRaidParticipantIdentity(AuthenticatedParticipantId);
}

bool AProximaGameMode::IsLootItemDefinitionApprovedOnServer(const FName DefinitionId, const int32 Quantity) const
{
	if (!HasAuthority() || DefinitionId.IsNone() || Quantity <= 0)
	{
		return false;
	}

	const FProximaLootItemDefinition* Match = nullptr;
	for (const FProximaLootItemDefinition& Definition : LootItemDefinitions)
	{
		if (Definition.DefinitionId != DefinitionId)
		{
			continue;
		}
		if (Match)
		{
			return false;
		}
		Match = &Definition;
	}
	return Match && Match->MaxStackQuantity > 0 && Quantity <= Match->MaxStackQuantity;
}

bool AProximaGameMode::ConfigureLootSourceOnServer(AProximaLootSource* LootSource)
{
	if (!HasAuthority() || !GetWorld() || GetWorld()->GetAuthGameMode<AProximaGameMode>() != this ||
		!IsValid(LootSource) || LootSource->GetWorld() != GetWorld() || !LootSource->HasAuthority())
	{
		return false;
	}
	LootSource->SetLootAccessValidator(FProximaLootAccessValidator::CreateUObject(
		this, &AProximaGameMode::ValidateLootAccessOnServer));
	return true;
}

bool AProximaGameMode::ValidateLootRequestOnServer(const APawn* Pawn) const
{
	const UProximaInteractionComponent* Interaction = IsValid(Pawn)
		? Pawn->FindComponentByClass<UProximaInteractionComponent>() : nullptr;
	return IsActiveParticipant(Pawn) && IsValid(Interaction) && Interaction->GetOwner() == Pawn &&
		Interaction->HasValidLootInteractionConfigurationOnServer();
}

bool AProximaGameMode::ValidateLootAccessOnServer(const APawn* Pawn, const AProximaLootSource* LootSource) const
{
	const AProximaGameState* RaidState = GetProximaGameState();
	FGuid RaidId;
	return IsActiveParticipant(Pawn) && IsValid(LootSource) && LootSource->GetWorld() == GetWorld() &&
		RaidState && RaidState->RaidPhase == EProximaRaidPhase::Active &&
		RaidState->RaidInstanceId.TryToGuid(RaidId) && LootSource->GetLootRaidInstanceId() == RaidId;
}

bool AProximaGameMode::ValidateInventoryTransferOnServer(const AActor* Participant,
	const UProximaInventoryContainerComponent* Source,
	const UProximaInventoryContainerComponent* Destination,
	const FProximaInventoryItem& Item) const
{
	const APawn* Pawn = Cast<APawn>(Participant);
	const UProximaInventoryComponent* Inventory = IsValid(Pawn)
		? Pawn->FindComponentByClass<UProximaInventoryComponent>() : nullptr;
	const AProximaGameState* RaidState = GetProximaGameState();
	FGuid RaidId;
	return IsActiveParticipant(Pawn) && IsValid(Inventory) && Inventory->IsInitialized() &&
		Inventory->GetRaidInstanceId().IsValid() && IsValid(Source) && IsValid(Destination) &&
		RaidState && RaidState->RaidPhase == EProximaRaidPhase::Active &&
		RaidState->RaidInstanceId.TryToGuid(RaidId) && Inventory->GetRaidInstanceId() == RaidId &&
		Source->GetRaidInstanceId() == RaidId && Destination->GetRaidInstanceId() == RaidId &&
		Destination->GetOwner() == Pawn && !Destination->IsLootClaimOnly() &&
		Source->CanParticipantAccess(Pawn) && Destination->CanParticipantAccess(Pawn) &&
		Destination->CanFitItemOnServer(Item) &&
		Item.RaidInstanceId == RaidId && IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity);
}

bool AProximaGameMode::FinalizeParticipantOutcome(UProximaExtractionComponent* Participant, EProximaRaidOutcome Outcome, const FString& Reason)
{
	FProximaParticipantId ParticipantId;
	return FindParticipantId(Participant, ParticipantId) && FinalizeParticipantOutcomeById(ParticipantId, Outcome, Reason);
}

bool AProximaGameMode::FinalizeParticipantOutcomeById(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason)
{
	if (!HasAuthority() || !ParticipantId.IsValid() ||
		(Outcome != EProximaRaidOutcome::Killed && Outcome != EProximaRaidOutcome::Abandoned && Outcome != EProximaRaidOutcome::Disconnected))
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || (RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers &&
		RaidGameState->RaidPhase != EProximaRaidPhase::Active && RaidGameState->RaidPhase != EProximaRaidPhase::Paused &&
		RaidGameState->RaidPhase != EProximaRaidPhase::Closing) ||
		(RaidGameState->RaidPhase == EProximaRaidPhase::WaitingPlayers && Outcome != EProximaRaidOutcome::Disconnected) ||
		!RegisteredParticipants.Contains(ParticipantId.Value) || FinalizedResults.Contains(ParticipantId.Value))
	{
		return false;
	}

	FProximaIdempotencyKey IdempotencyKey;
	IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	if (!StoreFinalizedResult(ParticipantId, Outcome, Reason, IdempotencyKey))
	{
		return false;
	}

	if (TWeakObjectPtr<UProximaExtractionComponent>* ParticipantPtr = RegisteredParticipants.Find(ParticipantId.Value))
	{
		if (UProximaExtractionComponent* Participant = ParticipantPtr->Get())
		{
			Participant->bParticipantEligible = false;
			Participant->CancelOnServer(TEXT("ParticipantTerminal"));
		}
	}

	UpdateRaidCompletionState();
	return true;
}

bool AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase CurrentPhase, EProximaRaidPhase NewPhase)
{
	switch (CurrentPhase)
	{
	case EProximaRaidPhase::Creating:
		return NewPhase == EProximaRaidPhase::WaitingPlayers || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::WaitingPlayers:
		return NewPhase == EProximaRaidPhase::Active || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::Active:
		return NewPhase == EProximaRaidPhase::Paused || NewPhase == EProximaRaidPhase::Closing;
	case EProximaRaidPhase::Paused:
		return NewPhase == EProximaRaidPhase::Active || NewPhase == EProximaRaidPhase::Closing;
	case EProximaRaidPhase::Closing:
		return NewPhase == EProximaRaidPhase::Complete || NewPhase == EProximaRaidPhase::Aborted;
	case EProximaRaidPhase::Complete:
	case EProximaRaidPhase::Aborted:
	default:
		return false;
	}
}

bool AProximaGameMode::CanFinalizeRaid(int32 RegisteredParticipantCount, int32 FinalizedParticipantCount)
{
	return RegisteredParticipantCount > 0 && FinalizedParticipantCount == RegisteredParticipantCount;
}

AProximaGameState* AProximaGameMode::GetProximaGameState() const
{
	return GetGameState<AProximaGameState>();
}

bool AProximaGameMode::RegisterParticipant(UProximaExtractionComponent* Participant)
{
	if (!HasAuthority() || !IsValid(Participant) || Participant->GetWorld() != GetWorld() ||
		!Participant->GetOwner() || !Participant->GetOwner()->HasAuthority())
	{
		return false;
	}

	const APawn* OwnerPawn = Cast<APawn>(Participant->GetOwner());
	APlayerController* PlayerController = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr;
	const APlayerState* PlayerState = PlayerController ? PlayerController->GetPlayerState<APlayerState>() : nullptr;
	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!Participant->bParticipantIdentityBound || !Participant->BoundParticipantId.IsValid() ||
		!PlayerController || !PlayerController->HasAuthority() || !PlayerState || !RaidGameState ||
		(RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers && RaidGameState->RaidPhase != EProximaRaidPhase::Active &&
			RaidGameState->RaidPhase != EProximaRaidPhase::Paused))
	{
		return false;
	}

	const FString ParticipantKey = Participant->BoundParticipantId.Value;
	if (FinalizedResults.Contains(ParticipantKey))
	{
		return false;
	}

	if (TWeakObjectPtr<UProximaExtractionComponent>* ExistingParticipant = RegisteredParticipants.Find(ParticipantKey))
	{
		if (ExistingParticipant->Get() != Participant)
		{
			return false;
		}

		ParticipantIdsByController.Add(TWeakObjectPtr<APlayerController>(PlayerController), Participant->BoundParticipantId);
		return true;
	}

	if (RaidGameState->RaidPhase != EProximaRaidPhase::WaitingPlayers)
	{
		return false;
	}

	RegisteredParticipants.Add(ParticipantKey, Participant);
	ParticipantIdsByController.Add(TWeakObjectPtr<APlayerController>(PlayerController), Participant->BoundParticipantId);
	return true;
}

bool AProximaGameMode::HasEligibleParticipant() const
{
	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (!FinalizedResults.Contains(Entry.Key))
		{
			if (const UProximaExtractionComponent* Participant = Entry.Value.Get(); Participant && Participant->bParticipantEligible)
			{
				return true;
			}
		}
	}

	return false;
}

bool AProximaGameMode::FindParticipantId(const UProximaExtractionComponent* Participant, FProximaParticipantId& OutParticipantId) const
{
	if (!IsValid(Participant) || !Participant->bParticipantIdentityBound || !Participant->BoundParticipantId.IsValid())
	{
		return false;
	}

	const TWeakObjectPtr<UProximaExtractionComponent>* RegisteredParticipant = RegisteredParticipants.Find(Participant->BoundParticipantId.Value);
	if (!RegisteredParticipant || RegisteredParticipant->Get() != Participant)
	{
		return false;
	}

	OutParticipantId = Participant->BoundParticipantId;
	return true;
}

bool AProximaGameMode::IsActiveParticipant(const APawn* Pawn) const
{
	const AProximaGameState* RaidState = GetProximaGameState();
	if (!HasAuthority() || !IsValid(Pawn) || !Pawn->HasAuthority() || Pawn->GetWorld() != GetWorld() ||
		!RaidState || RaidState->RaidPhase != EProximaRaidPhase::Active)
	{
		return false;
	}

	APlayerController* Controller = Cast<APlayerController>(Pawn->GetController());
	const UProximaExtractionComponent* Participant = Pawn->FindComponentByClass<UProximaExtractionComponent>();
	FProximaParticipantId ParticipantId;
	const FProximaParticipantId* ControllerId = Controller ? ParticipantIdsByController.Find(TWeakObjectPtr<APlayerController>(Controller)) : nullptr;
	return Controller && Controller->HasAuthority() && Controller->GetPawn() == Pawn &&
		Controller->GetPlayerState<APlayerState>() && IsValid(Participant) && Participant->bParticipantEligible &&
		FindParticipantId(Participant, ParticipantId) && ControllerId && ControllerId->Value == ParticipantId.Value &&
		!FinalizedResults.Contains(ParticipantId.Value);
}

bool AProximaGameMode::RegisterLootInstanceOnServer(const FGuid& RaidId, const FGuid& ItemInstanceId)
{
	const AProximaGameState* RaidState = GetProximaGameState();
	FGuid CurrentRaidId;
	if (!HasAuthority() || !ItemInstanceId.IsValid() || !RaidState ||
		(RaidState->RaidPhase != EProximaRaidPhase::WaitingPlayers && RaidState->RaidPhase != EProximaRaidPhase::Active) ||
		!RaidState->RaidInstanceId.TryToGuid(CurrentRaidId) || CurrentRaidId != RaidId ||
		LootInstanceIds.Contains(ItemInstanceId))
	{
		return false;
	}
	LootInstanceIds.Add(ItemInstanceId);
	return true;
}

bool AProximaGameMode::RecordExtractionOutcome(UProximaExtractionComponent* Participant)
{
	if (!HasAuthority() || !IsValid(Participant) || !Participant->bParticipantEligible ||
		Participant->ExtractionState != EProximaExtractionState::Holding)
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	FProximaParticipantId ParticipantId;
	if (!RaidGameState || RaidGameState->RaidPhase != EProximaRaidPhase::Active ||
		!FindParticipantId(Participant, ParticipantId) || FinalizedResults.Contains(ParticipantId.Value) ||
		!Participant->IdempotencyKey.IsValid())
	{
		return false;
	}

	if (!StoreFinalizedResult(ParticipantId, EProximaRaidOutcome::Extracted, TEXT("ExtractionCompleted"), Participant->IdempotencyKey))
	{
		return false;
	}

	Participant->bParticipantEligible = false;
	return true;
}

bool AProximaGameMode::StoreFinalizedResult(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason, const FProximaIdempotencyKey& IdempotencyKey)
{
	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!HasAuthority() || !ParticipantId.IsValid() || !RaidGameState || !RaidGameState->RaidInstanceId.IsValid() ||
		FinalizedResults.Contains(ParticipantId.Value))
	{
		return false;
	}

	FProximaRaidResult Result;
	Result.RaidInstanceId = RaidGameState->RaidInstanceId;
	Result.ParticipantId = ParticipantId;
	Result.Outcome = Outcome;
	Result.Reason = Reason.IsEmpty() ? TEXT("Unspecified") : Reason.Left(128);
	Result.FinalizedSequence = RaidGameState->RaidSequence + FinalizedResults.Num() + 1;
	Result.IdempotencyKey = IdempotencyKey.IsValid() ? IdempotencyKey : FProximaIdempotencyKey();
	if (!Result.IdempotencyKey.IsValid())
	{
		Result.IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}
	Result.FinalizedAtServerTime = GetWorld() ? static_cast<double>(GetWorld()->GetTimeSeconds()) : 0.0;

	if (TWeakObjectPtr<UProximaExtractionComponent>* RegisteredParticipant = RegisteredParticipants.Find(ParticipantId.Value))
	{
		if (UProximaExtractionComponent* Participant = RegisteredParticipant->Get())
		{
			if (!Participant->SetFinalizedResultOnServer(Result))
			{
				return false;
			}
		}
	}

	if (!RaidGameState->AddAuthoritativeRaidResult(Result))
	{
		return false;
	}

	FinalizedResults.Add(ParticipantId.Value, Result);
	return true;
}

bool AProximaGameMode::TransitionRaidPhaseInternal(EProximaRaidPhase NewPhase, const TCHAR* ExtractionCancellationReason)
{
	if (!HasAuthority())
	{
		return false;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState || !IsTransitionAllowed(RaidGameState->RaidPhase, NewPhase))
	{
		return false;
	}

	RaidGameState->SetAuthoritativeRaidState(RaidGameState->RaidInstanceId, NewPhase, RaidGameState->RaidSequence + 1);
	if (NewPhase == EProximaRaidPhase::Closing || NewPhase == EProximaRaidPhase::Aborted)
	{
		CancelActiveExtractions(ExtractionCancellationReason);
	}
	return true;
}

void AProximaGameMode::UpdateRaidCompletionState()
{
	if (!HasAuthority() || !CanFinalizeRaid(RegisteredParticipants.Num(), FinalizedResults.Num()))
	{
		return;
	}

	AProximaGameState* RaidGameState = GetProximaGameState();
	if (!RaidGameState)
	{
		return;
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Active || RaidGameState->RaidPhase == EProximaRaidPhase::Paused)
	{
		if (!TransitionRaidPhaseInternal(EProximaRaidPhase::Closing, TEXT("RaidClosed")))
		{
			return;
		}
	}

	if (RaidGameState->RaidPhase == EProximaRaidPhase::Closing)
	{
		CompleteRaid();
	}
}

bool AProximaGameMode::FinalizeUnresolvedParticipants(EProximaRaidOutcome Outcome, const FString& Reason)
{
	if (!HasAuthority() || (Outcome != EProximaRaidOutcome::Abandoned && Outcome != EProximaRaidOutcome::Aborted))
	{
		return false;
	}

	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (FinalizedResults.Contains(Entry.Key))
		{
			continue;
		}

		FProximaParticipantId ParticipantId;
		ParticipantId.Value = Entry.Key;
		FProximaIdempotencyKey IdempotencyKey;
		IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!StoreFinalizedResult(ParticipantId, Outcome, Reason, IdempotencyKey))
		{
			return false;
		}

		if (UProximaExtractionComponent* Participant = Entry.Value.Get())
		{
			Participant->bParticipantEligible = false;
			Participant->CancelOnServer(Outcome == EProximaRaidOutcome::Aborted ? TEXT("RaidAborted") : TEXT("RaidClosed"));
		}
	}

	return true;
}

void AProximaGameMode::CancelActiveExtractions(const TCHAR* Reason)
{
	for (const TPair<FString, TWeakObjectPtr<UProximaExtractionComponent>>& Entry : RegisteredParticipants)
	{
		if (UProximaExtractionComponent* Participant = Entry.Value.Get())
		{
			Participant->bParticipantEligible = false;
			Participant->CancelOnServer(Reason);
		}
	}
}

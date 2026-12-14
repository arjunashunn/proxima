#include "Raid/ProximaExtractionComponent.h"

#include "Combat/ProximaHealthComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Raid/ProximaExtractionZone.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

UProximaExtractionComponent::UProximaExtractionComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	SetIsReplicatedByDefault(true);
}

void UProximaExtractionComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		AdvanceOnServer();
	}
}

bool UProximaExtractionComponent::BindParticipantIdentity(const FProximaParticipantId& ParticipantId)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !ParticipantId.IsValid())
	{
		return false;
	}

	if (bParticipantIdentityBound)
	{
		return BoundParticipantId.Value == ParticipantId.Value;
	}

	if (bParticipantEligible || ExtractionState != EProximaExtractionState::Inactive || FinalizedResult.ParticipantId.IsValid())
	{
		return false;
	}

	BoundParticipantId = ParticipantId;
	bParticipantIdentityBound = true;
	return true;
}

bool UProximaExtractionComponent::SetParticipantEligible(bool bIsEligible)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return false;
	}

	if (!bIsEligible)
	{
		bParticipantEligible = false;
		if (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
		{
			CancelOnServer(TEXT("EligibilityLost"));
		}
		return true;
	}

	AProximaGameMode* RaidGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	if (!bParticipantIdentityBound || !BoundParticipantId.IsValid() || !RaidGameMode || !RaidGameMode->RegisterParticipant(this))
	{
		bParticipantEligible = false;
		if (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
		{
			CancelOnServer(TEXT("EligibilityRejected"));
		}
		return false;
	}

	bParticipantEligible = true;
	return true;
}

bool UProximaExtractionComponent::SetFinalizedResultOnServer(const FProximaRaidResult& Result)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !bParticipantIdentityBound ||
		Result.ParticipantId.Value != BoundParticipantId.Value || !Result.RaidInstanceId.IsValid() ||
		!Result.IdempotencyKey.IsValid() || FinalizedResult.ParticipantId.IsValid())
	{
		return false;
	}

	FinalizedResult = Result;
	return true;
}

bool UProximaExtractionComponent::InstallExtractionEligibilityPolicyOnServer(FProximaExtractionEligibilityCheck Policy)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !Policy.IsBound() ||
		bParticipantIdentityBound || bParticipantEligible ||
		ExtractionState != EProximaExtractionState::Inactive || FinalizedResult.ParticipantId.IsValid() ||
		bRequiresInjectedExtractionPolicy || InjectedExtractionPolicy.IsBound())
	{
		return false;
	}

	InjectedExtractionPolicy = MoveTemp(Policy);
	bRequiresInjectedExtractionPolicy = true;
	return true;
}

void UProximaExtractionComponent::ServerRequestBeginExtraction_Implementation(AProximaExtractionZone* Zone)
{
	BeginExtractionOnServer(Zone);
}

void UProximaExtractionComponent::ServerRequestCancelExtraction_Implementation()
{
	if (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
	{
		CancelOnServer(TEXT("ParticipantCancelled"));
	}
}

bool UProximaExtractionComponent::CanInteractWithZoneOnServer(const AProximaExtractionZone* Zone) const
{
	if (!IsEligibleOnServer(Zone)) return false;
	if (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
		return ActiveZone == Zone;
	return ExtractionState == EProximaExtractionState::Inactive || ExtractionState == EProximaExtractionState::Cancelled;
}

bool UProximaExtractionComponent::InteractWithZoneOnServer(AProximaExtractionZone* Zone)
{
	if (!CanInteractWithZoneOnServer(Zone)) return false;
	if (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
	{
		CancelOnServer(TEXT("ParticipantCancelled"));
		return ExtractionState == EProximaExtractionState::Cancelled;
	}
	return BeginExtractionOnServer(Zone);
}

bool UProximaExtractionComponent::BeginExtractionOnServer(AProximaExtractionZone* Zone)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsValid(Zone) || Zone->GetWorld() != GetWorld() || !Zone->IsConfigured())
	{
		return false;
	}

	if (ExtractionState == EProximaExtractionState::Complete || ExtractionState == EProximaExtractionState::Settling ||
		ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
	{
		return false;
	}

	if (ExtractionState == EProximaExtractionState::Cancelled)
	{
		ResetCancelledOnServer();
	}

	ActiveZone = Zone;
	ActiveHoldDurationSeconds = Zone->HoldDurationSeconds;
	EndpointId = Zone->EndpointId;
	AttemptId.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
	StartedAtServerTime = GetServerTime();
	HoldStartedAtServerTime = 0.0f;
	CompletedAtServerTime = 0.0f;
	CancellationReason.Reset();

	if (!IsEligibleOnServer(Zone))
	{
		ExtractionState = EProximaExtractionState::Cancelled;
		CancellationReason = TEXT("Ineligible");
		++Sequence;
		GetOwner()->ForceNetUpdate();
		return false;
	}

	ExtractionState = EProximaExtractionState::Starting;
	++Sequence;
	GetOwner()->ForceNetUpdate();
	return true;
}

bool UProximaExtractionComponent::IsEligibleOnServer(const AProximaExtractionZone* Zone) const
{
	const auto HasNativeEligibility = [this, Zone]()
	{
		if (!GetOwner() || !GetOwner()->HasAuthority() || !bParticipantEligible ||
			!IsValid(Zone) || !Zone->IsActorInside(GetOwner()))
		{
			return false;
		}

		const APawn* OwnerPawn = Cast<APawn>(GetOwner());
		const APlayerController* PlayerController = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr;
		const APlayerState* PlayerState = PlayerController ? PlayerController->GetPlayerState<APlayerState>() : nullptr;
		const AProximaGameState* RaidGameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
		const AProximaGameMode* RaidGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
		const UProximaHealthComponent* Health = OwnerPawn ? OwnerPawn->FindComponentByClass<UProximaHealthComponent>() : nullptr;
		const UProximaInteractionComponent* Interaction = OwnerPawn ? OwnerPawn->FindComponentByClass<UProximaInteractionComponent>() : nullptr;
		return bParticipantIdentityBound && BoundParticipantId.IsValid() && PlayerController && PlayerState &&
			RaidGameState && RaidGameState->RaidPhase == EProximaRaidPhase::Active && RaidGameMode &&
			RaidGameMode->IsActiveParticipant(OwnerPawn) && Health && Health->HasAuthoritativeHealthPolicy() &&
			!Health->IsEliminated() &&
			FMath::IsFinite(Health->GetHealth()) && Health->GetHealth() > 0.0f && Interaction &&
			!UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(OwnerPawn) &&
			Interaction->IsTargetReachableOnServer(const_cast<AProximaExtractionZone*>(Zone));
	};

	if (!HasNativeEligibility())
	{
		return false;
	}

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	return bRequiresInjectedExtractionPolicy && InjectedExtractionPolicy.IsBound() &&
		InjectedExtractionPolicy.Execute(OwnerPawn, Zone) && HasNativeEligibility();
}

void UProximaExtractionComponent::AdvanceOnServer()
{
	if (ExtractionState != EProximaExtractionState::Starting && ExtractionState != EProximaExtractionState::Holding)
	{
		return;
	}

	if (!IsEligibleOnServer(ActiveZone))
	{
		CancelOnServer(TEXT("EligibilityLost"));
		return;
	}

	if (ExtractionState == EProximaExtractionState::Starting)
	{
		HoldStartedAtServerTime = GetServerTime();
		ExtractionState = EProximaExtractionState::Holding;
		++Sequence;
		return;
	}

	const float Now = GetServerTime();
	if (Now >= HoldStartedAtServerTime && Now - HoldStartedAtServerTime >= ActiveHoldDurationSeconds)
	{
		AProximaGameMode* RaidGameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
		if (!RaidGameMode || !RaidGameMode->RecordExtractionOutcome(this))
		{
			CancelOnServer(CancellationReason.IsEmpty() ? TEXT("FinalizationRejected") : *CancellationReason);
			return;
		}
		return;
	}
}

void UProximaExtractionComponent::CancelOnServer(const TCHAR* Reason)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || (ExtractionState != EProximaExtractionState::Starting && ExtractionState != EProximaExtractionState::Holding))
	{
		return;
	}

	ExtractionState = EProximaExtractionState::Cancelled;
	CancellationReason = Reason;
	++Sequence;
	GetOwner()->ForceNetUpdate();
}

void UProximaExtractionComponent::ResetCancelledOnServer()
{
	if (ExtractionState != EProximaExtractionState::Cancelled)
	{
		return;
	}

	ExtractionState = EProximaExtractionState::Inactive;
	EndpointId = FProximaExtractionId();
	AttemptId = FProximaAttemptId();
	IdempotencyKey = FProximaIdempotencyKey();
	StartedAtServerTime = 0.0f;
	HoldStartedAtServerTime = 0.0f;
	CompletedAtServerTime = 0.0f;
	CancellationReason.Reset();
	ActiveZone = nullptr;
	ActiveHoldDurationSeconds = 0.0f;
	++Sequence;
}

float UProximaExtractionComponent::GetServerTime() const
{
	return GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
}

void UProximaExtractionComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UProximaExtractionComponent, ExtractionState);
	DOREPLIFETIME(UProximaExtractionComponent, EndpointId);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, AttemptId, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, IdempotencyKey, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, StartedAtServerTime, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, HoldStartedAtServerTime, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, CompletedAtServerTime, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, CancellationReason, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, Sequence, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UProximaExtractionComponent, FinalizedResult, COND_OwnerOnly);
}

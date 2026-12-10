#include "Raid/ProximaExtractionComponent.h"

#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "Raid/ProximaExtractionZone.h"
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

void UProximaExtractionComponent::SetParticipantEligible(bool bIsEligible)
{
	if (!GetOwner() || !GetOwner()->HasAuthority())
	{
		return;
	}

	bParticipantEligible = bIsEligible;
	if (!bParticipantEligible && (ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding))
	{
		CancelOnServer(TEXT("EligibilityLost"));
	}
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

void UProximaExtractionComponent::BeginExtractionOnServer(AProximaExtractionZone* Zone)
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !IsValid(Zone) || Zone->GetWorld() != GetWorld() || !Zone->IsConfigured())
	{
		return;
	}

	if (ExtractionState == EProximaExtractionState::Complete || ExtractionState == EProximaExtractionState::Starting || ExtractionState == EProximaExtractionState::Holding)
	{
		return;
	}

	if (ExtractionState == EProximaExtractionState::Cancelled)
	{
		ResetCancelledOnServer();
	}

	ActiveZone = Zone;
	ActiveHoldDurationSeconds = Zone->HoldDurationSeconds;
	EndpointId = Zone->EndpointId;
	AttemptId.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IdempotencyKey.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	StartedAtServerTime = GetServerTime();
	HoldStartedAtServerTime = 0.0f;
	CompletedAtServerTime = 0.0f;
	CancellationReason.Reset();

	if (!IsEligibleOnServer(Zone))
	{
		ExtractionState = EProximaExtractionState::Cancelled;
		CancellationReason = TEXT("Ineligible");
		++Sequence;
		return;
	}

	ExtractionState = EProximaExtractionState::Starting;
	++Sequence;
}

bool UProximaExtractionComponent::IsEligibleOnServer(const AProximaExtractionZone* Zone) const
{
	if (!GetOwner() || !GetOwner()->HasAuthority() || !bParticipantEligible || !IsValid(Zone) || !Zone->IsActorInside(GetOwner()))
	{
		return false;
	}

	const APawn* OwnerPawn = Cast<APawn>(GetOwner());
	const APlayerController* PlayerController = OwnerPawn ? Cast<APlayerController>(OwnerPawn->GetController()) : nullptr;
	const APlayerState* PlayerState = PlayerController ? PlayerController->GetPlayerState<APlayerState>() : nullptr;
	const AProximaGameState* RaidGameState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	return PlayerController && PlayerState && PlayerState->GetPlayerId() >= 0 && RaidGameState && RaidGameState->RaidPhase == EProximaRaidPhase::Active;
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
		CompletedAtServerTime = Now;
		ExtractionState = EProximaExtractionState::Complete;
		++Sequence;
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
	DOREPLIFETIME(UProximaExtractionComponent, AttemptId);
	DOREPLIFETIME(UProximaExtractionComponent, IdempotencyKey);
	DOREPLIFETIME(UProximaExtractionComponent, StartedAtServerTime);
	DOREPLIFETIME(UProximaExtractionComponent, HoldStartedAtServerTime);
	DOREPLIFETIME(UProximaExtractionComponent, CompletedAtServerTime);
	DOREPLIFETIME(UProximaExtractionComponent, CancellationReason);
	DOREPLIFETIME(UProximaExtractionComponent, Sequence);
}

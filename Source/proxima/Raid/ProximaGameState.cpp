#include "Raid/ProximaGameState.h"

#include "Net/UnrealNetwork.h"

AProximaGameState::AProximaGameState()
{
	bReplicates = true;
}

void AProximaGameState::SetAuthoritativeRaidState(const FProximaRaidId& NewRaidInstanceId, EProximaRaidPhase NewPhase, int32 NewSequence)
{
	if (!HasAuthority())
	{
		return;
	}

	const bool bRaidChanged = RaidInstanceId.Value != NewRaidInstanceId.Value;
	if (bRaidChanged || NewPhase != EProximaRaidPhase::Active)
	{
		ProviderReadiness = FProximaProviderReadiness();
		ActiveProviderId.Reset();
		ActiveProviderDisplayName.Reset();
	}
	if (bRaidChanged)
	{
		bCivilianHarmAlertActive = false;
		CivilianHarmAlertMessage.Reset();
	}
	RaidInstanceId = NewRaidInstanceId;
	RaidPhase = NewPhase;
	RaidSequence = NewSequence;
	ForceNetUpdate();
}

void AProximaGameState::SetAuthoritativeProviderReadiness(const FProximaProviderReadiness& Value)
{
	if (!HasAuthority()) return;
	ProviderReadiness = Value;
	ProviderReadiness.Reason = Value.Reason.Left(256);
	ActiveProviderId = ProviderReadiness.ProviderId;
	ActiveProviderDisplayName = ProviderReadiness.DisplayName;
	ForceNetUpdate();
}

void AProximaGameState::SetAuthoritativeCivilianHarmAlert(const bool bActive, const FString& Message)
{
	if (!HasAuthority()) return;
	bCivilianHarmAlertActive = bActive;
	CivilianHarmAlertMessage = bActive ? Message.Left(256) : FString();
	ForceNetUpdate();
}

void AProximaGameState::SetAuthoritativeFrontendMode(
	const EProximaFrontendMode NewMode,
	const FString& FailureReason,
	const FString& StatusMessage)
{
	if (!HasAuthority())
	{
		return;
	}

	FrontendMode = NewMode;
	FrontendFailureReason = FailureReason.Left(256);
	FrontendStatusMessage = StatusMessage.Left(256);
	ForceNetUpdate();
}

bool AProximaGameState::AddAuthoritativeRaidResult(const FProximaRaidResult& Result)
{
	if (!HasAuthority() || !Result.ParticipantId.IsValid())
	{
		return false;
	}

	for (const FProximaRaidResult& ExistingResult : FinalizedRaidResults)
	{
		if (ExistingResult.ParticipantId.Value == Result.ParticipantId.Value)
		{
			return false;
		}
	}

	FinalizedRaidResults.Add(Result);
	return true;
}

void AProximaGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProximaGameState, RaidInstanceId);
	DOREPLIFETIME(AProximaGameState, RaidPhase);
	DOREPLIFETIME(AProximaGameState, RaidSequence);
	DOREPLIFETIME(AProximaGameState, FrontendMode);
	DOREPLIFETIME(AProximaGameState, FrontendFailureReason);
	DOREPLIFETIME(AProximaGameState, FrontendStatusMessage);
	DOREPLIFETIME(AProximaGameState, ProviderReadiness);
	DOREPLIFETIME(AProximaGameState, ActiveProviderId);
	DOREPLIFETIME(AProximaGameState, ActiveProviderDisplayName);
	DOREPLIFETIME(AProximaGameState, bCivilianHarmAlertActive);
	DOREPLIFETIME(AProximaGameState, CivilianHarmAlertMessage);
}

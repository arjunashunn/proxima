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
		ActiveBosses.Reset();
		ActiveDynamicEvent = FProximaActiveDynamicEvent();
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

bool AProximaGameState::HasActiveBoss() const
{
	for (const FProximaActiveBossStatus& Boss : ActiveBosses)
	{
		if (Boss.bAlive && !Boss.BossId.IsNone())
		{
			return true;
		}
	}
	return false;
}

FProximaActiveBossStatus AProximaGameState::GetPrimaryActiveBoss() const
{
	for (const FProximaActiveBossStatus& Boss : ActiveBosses)
	{
		if (Boss.bAlive && !Boss.BossId.IsNone())
		{
			return Boss;
		}
	}
	return ActiveBosses.IsEmpty() ? FProximaActiveBossStatus() : ActiveBosses[0];
}

void AProximaGameState::SetAuthoritativeActiveBosses(const TArray<FProximaActiveBossStatus>& InBosses)
{
	if (!HasAuthority()) return;
	ActiveBosses = InBosses;
	for (FProximaActiveBossStatus& Boss : ActiveBosses)
	{
		Boss.DisplayName = Boss.DisplayName.Left(128);
		Boss.Title = Boss.Title.Left(160);
	}
	ForceNetUpdate();
}

void AProximaGameState::SetAuthoritativeActiveDynamicEvent(const FProximaActiveDynamicEvent& InEvent)
{
	if (!HasAuthority()) return;
	ActiveDynamicEvent = InEvent;
	ActiveDynamicEvent.DisplayName = ActiveDynamicEvent.DisplayName.Left(128);
	ActiveDynamicEvent.Description = ActiveDynamicEvent.Description.Left(256);
	ActiveDynamicEvent.RemainingSeconds = FMath::Max(0.0f, ActiveDynamicEvent.RemainingSeconds);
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
	DOREPLIFETIME(AProximaGameState, ActiveBosses);
	DOREPLIFETIME(AProximaGameState, ActiveDynamicEvent);
}

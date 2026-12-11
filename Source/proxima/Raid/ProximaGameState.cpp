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

	RaidInstanceId = NewRaidInstanceId;
	RaidPhase = NewPhase;
	RaidSequence = NewSequence;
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
}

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
}

void AProximaGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AProximaGameState, RaidInstanceId);
	DOREPLIFETIME(AProximaGameState, RaidPhase);
	DOREPLIFETIME(AProximaGameState, RaidSequence);
}

#include "Raid/ProximaGameMode.h"

#include "Core/ProximaLog.h"
#include "Engine/World.h"

AProximaGameMode::AProximaGameMode()
{
	GameStateClass = AProximaGameState::StaticClass();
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

bool AProximaGameMode::TransitionRaidPhase(EProximaRaidPhase NewPhase)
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
	return true;
}

bool AProximaGameMode::ActivateRaid()
{
	return TransitionRaidPhase(EProximaRaidPhase::Active);
}

bool AProximaGameMode::BeginRaidClosing()
{
	return TransitionRaidPhase(EProximaRaidPhase::Closing);
}

bool AProximaGameMode::CompleteRaid()
{
	return TransitionRaidPhase(EProximaRaidPhase::Complete);
}

bool AProximaGameMode::AbortRaid()
{
	return TransitionRaidPhase(EProximaRaidPhase::Aborted);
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

AProximaGameState* AProximaGameMode::GetProximaGameState() const
{
	return GetGameState<AProximaGameState>();
}

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "Core/ProximaTypes.h"
#include "Raid/ProximaRaidResult.h"
#include "ProximaGameState.generated.h"

UENUM(BlueprintType)
enum class EProximaRaidPhase : uint8
{
	Creating,
	WaitingPlayers,
	Active,
	Paused,
	Closing,
	Complete,
	Aborted
};

UCLASS()
class PROXIMA_API AProximaGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AProximaGameState();

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	FProximaRaidId RaidInstanceId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	EProximaRaidPhase RaidPhase = EProximaRaidPhase::Creating;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Raid")
	int32 RaidSequence = 0;

	// Server-local result history; intentionally not reflected or replicated.
	TArray<FProximaRaidResult> FinalizedRaidResults;

private:
	friend class AProximaGameMode;

	void SetAuthoritativeRaidState(const FProximaRaidId& NewRaidInstanceId, EProximaRaidPhase NewPhase, int32 NewSequence);
	bool AddAuthoritativeRaidResult(const FProximaRaidResult& Result);

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

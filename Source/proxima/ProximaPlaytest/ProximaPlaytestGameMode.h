#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "ProximaPlaytestGameMode.generated.h"

class AProximaPlaytestNpc;

UCLASS()
class PROXIMA_API AProximaPlaytestGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AProximaPlaytestGameMode();
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;

protected:
	UPROPERTY(EditDefaultsOnly, Category = "Playtest")
	TSubclassOf<AProximaPlaytestNpc> CivilianClass;

	UPROPERTY(EditDefaultsOnly, Category = "Playtest")
	TSubclassOf<AProximaPlaytestNpc> EnemyClass;
};

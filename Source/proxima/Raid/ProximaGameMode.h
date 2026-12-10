#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Raid/ProximaGameState.h"
#include "ProximaGameMode.generated.h"

UCLASS()
class PROXIMA_API AProximaGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AProximaGameMode();

	virtual void BeginPlay() override;

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool TransitionRaidPhase(EProximaRaidPhase NewPhase);

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool ActivateRaid();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool BeginRaidClosing();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool CompleteRaid();

	UFUNCTION(BlueprintCallable, Category = "Proxima|Raid")
	bool AbortRaid();

private:
	static bool IsTransitionAllowed(EProximaRaidPhase CurrentPhase, EProximaRaidPhase NewPhase);
	AProximaGameState* GetProximaGameState() const;
};

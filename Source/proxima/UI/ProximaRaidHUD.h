#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameState.h"
#include "ProximaRaidHUD.generated.h"

class APlayerController;
class UProximaThreatWarningComponent;

// A local presentation snapshot, never a source of gameplay decisions.
struct PROXIMA_API FProximaRaidHUDStatus
{
	bool bHasRaidState = false;
	EProximaRaidPhase RaidPhase = EProximaRaidPhase::Creating;
	bool bHasExtractionState = false;
	EProximaExtractionState ExtractionState = EProximaExtractionState::Inactive;
	bool bHasHealth = false;
	float Health = 0.0f;
	bool bEliminated = false;

	static FProximaRaidHUDStatus ReadLocal(const APlayerController* Controller);
	FString RaidText() const;
	FString ExtractionText() const;
	FString HealthText() const;
};

UCLASS()
class PROXIMA_API AProximaRaidHUD : public AHUD
{
	GENERATED_BODY()

public:
	AProximaRaidHUD();
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void DrawHUD() override;

	// Dispatches a search through the local interaction component; not a success result.
	UFUNCTION(BlueprintCallable, Category = "Proxima|UI|Loot")
	bool RequestLootSearch();

private:
	friend class FProximaRaidHUDThreatTest;
	friend class FProximaRaidHUDInteractionTest;

	TWeakObjectPtr<UProximaThreatWarningComponent> BoundThreatWarning;
	bool bThreatWarningActive = false;
	TWeakObjectPtr<UProximaInteractionComponent> BoundInteraction;
	FString LastInteractionFeedback;
	FString LastLootFeedback;

	UProximaThreatWarningComponent* GetLocalThreatWarning() const;
	void RefreshThreatWarningBinding();
	void ClearThreatWarningBinding();
	UProximaInteractionComponent* GetLocalInteraction() const;
	void RefreshInteractionBinding();
	void ClearInteractionBinding();

	UFUNCTION()
	void HandleThreatWarningChanged(bool bActive);

	UFUNCTION()
	void HandleInteractionResult(AActor* Target, EProximaInteractionResult Result);

	UFUNCTION()
	void HandleLootSearchResult(AProximaLootSource* Target, bool bAccepted, const TArray<FProximaInventoryItem>& Items);

	UFUNCTION()
	void HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason);
};

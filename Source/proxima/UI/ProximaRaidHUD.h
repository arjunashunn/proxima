#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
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

private:
	friend class FProximaRaidHUDThreatTest;

	TWeakObjectPtr<UProximaThreatWarningComponent> BoundThreatWarning;
	bool bThreatWarningActive = false;

	UProximaThreatWarningComponent* GetLocalThreatWarning() const;
	void RefreshThreatWarningBinding();
	void ClearThreatWarningBinding();

	UFUNCTION()
	void HandleThreatWarningChanged(bool bActive);
};

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameState.h"
#include "ProximaRaidHUD.generated.h"

class APlayerController;
class UCanvas;
class UProximaGraphicsSettingsMenu;
class UProximaThreatWarningComponent;
class UProximaWeaponComponent;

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
	FString WeaponStatus = TEXT("Weapon: unavailable");

	static FProximaRaidHUDStatus ReadLocal(const APlayerController* Controller);
	FString RaidText() const;
	FString ExtractionText() const;
	FString HealthText() const;
	FString WeaponText() const { return WeaponStatus; }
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

	UFUNCTION(BlueprintCallable, Category = "Proxima|UI|Loot")
	bool RequestLootTake(int32 ItemIndex);

	UFUNCTION(BlueprintPure, Category = "Proxima|UI|Loot")
	bool GetLootSnapshot(TArray<FProximaLootViewItem>& OutItems) const;

	void ToggleLootView();
	void CloseLootView();
	bool IsLootViewOpen() const { return bLootViewOpen; }
	void MoveLootSelection(int32 Direction);
	void RequestSelectedLootTake();

private:
	friend class FProximaRaidHUDThreatTest;
	friend class FProximaRaidHUDInteractionTest;
	friend class FProximaRaidHUDWeaponTest;
	friend class FProximaGraphicsMenuInputTest;

	UPROPERTY(VisibleAnywhere, Category = "Proxima|Settings")
	TObjectPtr<UProximaGraphicsSettingsMenu> GraphicsSettingsMenu;

	TWeakObjectPtr<UProximaThreatWarningComponent> BoundThreatWarning;
	bool bThreatWarningActive = false;
	TWeakObjectPtr<UProximaInteractionComponent> BoundInteraction;
	TWeakObjectPtr<UProximaWeaponComponent> BoundWeapon;
	FString LastInteractionFeedback;
	FString LastLootFeedback;
	TArray<FProximaLootViewItem> LootSnapshotItems;
	TWeakObjectPtr<AProximaLootSource> LootSnapshotTarget;
	FString LastWeaponFeedback;
	bool bLootViewOpen = false;
	FGuid SelectedLootItemId;
	FGuid PendingLootOperationId;

	UProximaThreatWarningComponent* GetLocalThreatWarning() const;
	void RefreshThreatWarningBinding();
	void ClearThreatWarningBinding();
	UProximaInteractionComponent* GetLocalInteraction() const;
	void RefreshInteractionBinding();
	void ClearInteractionBinding();
	UProximaWeaponComponent* GetLocalWeapon() const;
	void RefreshWeaponBinding();
	void ClearWeaponBinding();
	bool DispatchLootTake(int32 ItemIndex, FGuid OperationId);
	void DrawLootView(UCanvas& InCanvas);

	UFUNCTION()
	void HandleThreatWarningChanged(bool bActive);

	UFUNCTION()
	void HandleInteractionResult(AActor* Target, EProximaInteractionResult Result);

	UFUNCTION()
	void HandleLootSearchResult(AProximaLootSource* Target, bool bAccepted, bool bCurrentAtServerResponse, const TArray<FProximaLootViewItem>& Items);

	UFUNCTION()
	void HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason);

	UFUNCTION()
	void HandleWeaponActionResolved(FGuid RequestId, FName Result);
};

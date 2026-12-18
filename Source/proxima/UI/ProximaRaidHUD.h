#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "GameFramework/HUD.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameState.h"
#include "UI/ProximaFrontendViewModel.h"
#include "UI/ProximaFrontendLayout.h"
#include "UI/ProximaFrontendBetaApi.h"
#include "UI/ProximaFrontendHeliosMap.h"
#include "UI/ProximaSocialView.h"
#include "ProximaRaidHUD.generated.h"

class APlayerController;
class AProximaCivilianActor;
class APawn;
class UCanvas;
class UInputComponent;
class UNetDriver;
class UProximaGraphicsSettingsMenu;
class UProximaCaptionsComponent;
class UProximaFrontendIconRegistry;
class UProximaThreatWarningComponent;
class UProximaWeaponComponent;
class UProximaSocialSubsystem;
class UTexture;
class UTexture2D;

enum class EProximaShipboardNpcStatus : uint8
{
	Unknown,
	OnStation,
	Eliminated
};

struct PROXIMA_API FProximaRaidBossStatus
{
	bool bActive = false;
	FString BossName;
	float Health = 0.0f;
	float MaxHealth = 100.0f;
	int32 Phase = 1;
};

// A local presentation snapshot, never a source of gameplay decisions.
struct PROXIMA_API FProximaRaidHUDStatus
{
	bool bHasRaidState = false;
	EProximaRaidPhase RaidPhase = EProximaRaidPhase::Creating;
	bool bHasExtractionState = false;
	EProximaExtractionState ExtractionState = EProximaExtractionState::Inactive;
	bool bHasHealth = false;
	float Health = 0.0f;
	float MaxHealth = 100.0f;
	bool bEliminated = false;
	bool bLocalViewUnavailable = false;
	bool bHasUnresolvedReload = false;
	FString ExtractionSettlementFeedback;
	FString WeaponStatus = TEXT("Weapon: unavailable");
	FString StanceStatus = TEXT("Stance: unavailable");

	static FProximaRaidHUDStatus ReadLocal(const APlayerController* Controller);
	FString RaidText() const;
	FString ExtractionText() const;
	FString ExtractionHintText() const;
	FString ExtractionSettlementText() const;
	FString HealthText() const;
	FString WeaponText() const { return WeaponStatus; }
	FString StanceText() const { return StanceStatus; }
	FString ReloadResolutionText() const;
	static FString FormatStance(uint8 Stance, bool bPredicted);
	static FString WeaponActionText(FName Result);
	static FString ProviderReadinessText(const AProximaGameState* State);
	static EProximaShipboardNpcStatus QueryShipboardNpcStatus(const UWorld* World, const FString& ExpectedProviderId = FString());
	static FString ShipboardNpcStatusText(EProximaShipboardNpcStatus Status);
	static FString FormatDeckIndicator(float PawnZ);
	static FString FormatBossPhase(float HealthRatio);
	static FProximaRaidBossStatus QueryActiveBossStatus(const UWorld* World, const FVector& ViewerLocation);
	static FString ResolveCurrentSectorName(const UWorld* World);
};

UCLASS()
class PROXIMA_API AProximaRaidHUD : public AHUD
{
	GENERATED_BODY()

public:
	AProximaRaidHUD();
	virtual void BeginPlay() override;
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

	UFUNCTION(BlueprintPure, Category = "Proxima|UI|Loot")
	bool GetLootRecoveryUpdates(TArray<FProximaLootRecoveryUpdate>& OutUpdates) const;

	void ToggleLootView();
	void CloseLootView();
	bool IsLootViewOpen() const { return bLootViewOpen; }
	void MoveLootSelection(int32 Direction);
	void MoveLootRecoveryPage(int32 Direction);
	void RequestSelectedLootTake();
	void RequestClaimAllLoot();
	void HandleLootViewClick();

	void TogglePauseMenu();
	void ClosePauseMenu();
	bool IsPauseMenuOpen() const { return bPauseMenuOpen; }
	void MovePauseMenu(int32 Direction);
	void AcceptPauseMenuSelection();
	void HandlePauseMenuClick();
	void CycleInRaidVoiceChannel();

	void ApplyUiMouseInputMode(APlayerController* Controller, bool bUiActive);
	bool IsAnyUiOverlayOpen() const;
	void EnsureUiMouseInputModeActive();
	void UpdateCanvasMousePosition(UCanvas& InCanvas);
	bool IsCanvasRectHovered(float X, float Y, float W, float H) const;
	bool IsCanvasBoxHovered(const FBox2D& Bounds) const;
	FVector2D GetCanvasMousePosition() const { return FrontendLayout.LastCanvasMousePos; }
	bool HasCanvasMousePosition() const { return FrontendLayout.bHasCanvasMousePos; }

private:
	struct FProximaLootHitRegion
	{
		FBox2D Bounds;
		int32 Action = 0; // 0=ItemRow, 1=ClaimSelected, 2=ClaimAll, 3=Close, 4=RecoveryPrev, 5=RecoveryNext
		int32 Index = INDEX_NONE;
	};

	friend class UProximaGraphicsSettingsMenu;
	friend class FProximaRaidHUDThreatTest;
	friend class FProximaRaidHUDInteractionTest;
	friend class FProximaRaidHUDWeaponTest;
	friend class FProximaGraphicsMenuInputTest;
	friend class FProximaPrimaryMenuNavigationTest;
	friend class FProximaFrontendModeInputTest;
	friend class FProximaHeliosArcMapMetadataTest;
	friend class FProximaUiMouseAndHoverTest;

	UPROPERTY(VisibleAnywhere, Category = "Proxima|Settings")
	TObjectPtr<UProximaGraphicsSettingsMenu> GraphicsSettingsMenu;

	UPROPERTY(VisibleAnywhere, Category = "Proxima|Accessibility")
	TObjectPtr<UProximaCaptionsComponent> Captions;

	UPROPERTY(VisibleAnywhere, Category = "Proxima|UI")
	TObjectPtr<UProximaFrontendIconRegistry> FrontendIconRegistry;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> HeliosHeldTextures;
	FProximaHeliosTextureCache HeliosTextureCache;
	int32 LastClickedRaidOptionIndex = INDEX_NONE;
	double LastClickedRaidOptionTime = 0.0;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> PrimaryMenuInput;
	TWeakObjectPtr<APlayerController> PrimaryMenuInputOwner;
	FProximaFrontendViewModel Frontend;
	FProximaFrontendLayout FrontendLayout;
	FProximaFrontendBetaState Beta;
	FProximaSocialView SocialView;
	TWeakObjectPtr<UProximaSocialSubsystem> SocialViewOwner;
	bool bFrontendPreviousMouseCursor = false;
	bool bDraggingCharacterPreview = false;
	float LastPreviewDragMouseX = 0.0f;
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
	bool bLootPreviousMouseCursor = false;
	bool bLootClaimAllActive = false;
	FGuid SelectedLootItemId;
	FGuid PendingLootOperationId;
	FGuid PendingLootItemId;
	TWeakObjectPtr<AProximaLootSource> PendingLootSource;
	bool bLootTakeRetryable = false;
	bool bLootRetrySnapshotReady = false;
	bool bLootOperationConflict = false;
	int32 LootRecoveryOffset = 0;
	TArray<FProximaLootHitRegion> LootHitRegions;
	FVector2D LootCanvasSize = FVector2D::ZeroVector;
	bool bMissionProviderOverlayOpen = false;
	TWeakObjectPtr<AProximaCivilianActor> MissionProviderActor;
	TWeakObjectPtr<APawn> MissionProviderPawn;
	FGuid MissionProviderSessionId;
	FString ExpectedMissionProviderId;

	// Raid-scoped UI presentation state (reset on world/raid change).
	TWeakObjectPtr<UWorld> TrackedRaidWorld;
	FString TrackedRaidInstanceId;
	bool bCivilianEliminatedThisRaid = false;
	float CrosshairFireImpulse = 0.0f;
	float HitConfirmTimer = 0.0f;
	float ReloadElapsedSeconds = 0.0f;
	bool bWasWeaponReloading = false;
	bool bPauseMenuOpen = false;
	bool bPauseMenuShowControls = false;
	bool bPauseReturnConfirm = false;
	bool bPausePreviousMouseCursor = false;
	int32 PauseMenuSelectedOption = 0;
	FString PauseMenuFeedback;
	TArray<FBox2D> PauseMenuButtonBounds;
	FVector2D PauseMenuCanvasSize = FVector2D::ZeroVector;
	int32 AppliedMouseSensitivityPercent = INDEX_NONE;

	UProximaThreatWarningComponent* GetLocalThreatWarning() const;
	void RefreshThreatWarningBinding();
	void ClearThreatWarningBinding();
	UProximaInteractionComponent* GetLocalInteraction() const;
	void RefreshInteractionBinding();
	void ClearInteractionBinding();
	UProximaWeaponComponent* GetLocalWeapon() const;
	void RefreshWeaponBinding();
	void ClearWeaponBinding();
	void RefreshRaidScopedStatus(float DeltaSeconds);
	void ApplySavedMouseSensitivity();
	bool DispatchLootTake(int32 ItemIndex, FGuid OperationId);
	bool RetryPendingLootTake();
	void DrawLootView(UCanvas& InCanvas);
	void DrawTacticalRaidHud(UCanvas& InCanvas, const FProximaRaidHUDStatus& Status);
	void DrawCrosshair(UCanvas& InCanvas, const FProximaRaidHUDStatus& Status);
	void DrawPauseMenu(UCanvas& InCanvas);
	void DrawLoadingFallbackBanner(UCanvas& InCanvas);
	void DrawPrimaryMenu();
	void DrawHeliosRaidSelectionScreen(UFont& Font, float Scale);
	void DrawFrontendTopNavBar(UFont& Font, float Scale);
	void DrawFrontendWalletStrip(UFont& Font, float Scale, float X, float Y, float W);
	void DrawOperationsBriefingRightPanel(UFont& Font, float Scale, const TCHAR* ContextTitle, const FString& ContextDetail, bool bIsAlert = false, bool bShowSectors = false);
	void DrawTradersMarketplacePage(UFont& Font, float Scale);
	void DrawHideoutCraftingPage(UFont& Font, float Scale);
	void DrawFactionsQuestsSubPage(UFont& Font, float Scale);
	void DrawVoiceCommsSidePanel(UFont& Font, float Scale);
	void RefreshPrimaryMenuInput();
	void RemovePrimaryMenuInput();
	void MovePrimaryMenu(int32 Direction);
	void AcceptPrimaryMenuSelection();
	void BackPrimaryMenu();
	void OpenGraphicsSettingsFromMenu();
	void ToggleGraphicsSettingsFromMenu();
	void RequestSelectedLocalRaidMap();
	void RequestFrontendRaidMaps();
	void RequestFrontendData();
	void RequestFrontendCatalog();
	void RequestFrontendSecurityStatus();
	void RequestFrontendDeployMissions();
	bool IsSocialContext() const;
	UProximaSocialSubsystem* GetLocalSocialSubsystem() const;
	UProximaSocialSubsystem* SynchronizeSocialSession();
	void RequestSocialView();
	void ChangeSocialTab(int32 Direction);
	void AcceptSocialSelection();
	void RetrySocialMutation();
	void SubmitSocialMutation(bool bRetry);
	void SaveFrontendLoadout();
	void AcceptFrontendMission();
	void AdjustFrontendSlot(int32 Direction);
	void AssignFrontendStashItem(int32 ItemIndex);
	void HandleFrontendDataResponse(const FProximaGameApiResponse& Response, bool bProfile, bool bPreserveEditsOnFailure = false);
	void OpenMissionProviderOverlay(AProximaCivilianActor* Provider);
	void CloseMissionProviderOverlay();
	bool IsMissionProviderOverlayValid() const;
	void ClearFrontendData();
	void PrimaryMenuLeft();
	void PrimaryMenuRight();
	void PrimaryMenuClearSlot();
	void PrimaryMenuRefresh();
	void PrimaryMenuPointerClick();
	void PrimaryMenuPointerRelease();
	void PrimaryMenuRotatePreviewLeft();
	void PrimaryMenuRotatePreviewRight();
	void PrimaryMenuInteractKey();
	void UpdatePreviewPointerDrag();
	void HandleFrontendTravelFailure(UWorld* FailedWorld, ETravelFailure::Type FailureType, const FString& Error);
	void HandleFrontendNetworkFailure(UWorld* FailedWorld, UNetDriver* FailedDriver,
		ENetworkFailure::Type FailureType, const FString& Error);
	void RequestExitWhileWaiting();
	bool IsFrontendAdmissionPending() const;
	bool HasUnresolvedLocalRaidTravel() const;
	bool IsGraphicsSettingsOpen() const;

	void PrimaryMenuUp();
	void PrimaryMenuDown();
	void PrimaryMenuScrollUp();
	void PrimaryMenuScrollDown();
	void PrimaryMenuAccept();
	void PrimaryMenuBack();
	void PrimaryMenuSettings();
	void PrimaryMenuPrevHubTab();
	void PrimaryMenuNextHubTab();
	void PrimaryMenuPrevSubTab();
	void PrimaryMenuNextSubTab();
	void PrimaryMenuInsureHotkey();
	void PrimaryMenuMatchmakeHotkey();
	void PrimaryMenuVoiceHotkey();

	void SwitchFrontendHubTab(int32 TabIndex);
	void CycleFrontendHubTab(int32 Direction);
	void CycleFrontendSubTab(int32 Direction);
	void EnsureBetaBootstrapSync(float DeltaSeconds = 0.0f);
	void RequestBetaWallet();
	void RequestBetaSectors();
	void RequestBetaWorldEvents();
	void RequestBetaInsurance();
	void ToggleLoadoutInsurance();
	void ClaimInsuranceRecovery();
	void RequestBetaMatchmakingStatus();
	void ToggleMatchmakingQueue();
	void RequestBetaTraders();
	void BuySelectedTraderItem();
	void SellSelectedStashToTrader();
	void RequestBetaMarketplace();
	void BuySelectedMarketListing();
	void ListSelectedStashOnMarket();
	void CancelSelectedMarketListing();
	void RequestBetaHideout(bool bSilent = false);
	void UpgradeSelectedHideoutStation();
	void RequestBetaCraftingRecipes();
	void ExecuteSelectedCraftingRecipe();
	void RequestBetaFactions(bool bSilent = false);
	void RequestBetaQuests();
	void AcceptSelectedBetaQuest();
	void ClaimSelectedBetaQuest();
	void RequestBetaSocialOverview();
	void QuickAddBetaFriend();
	void QuickCreateBetaGuild();
	void RequestBetaVoiceSession();
	void CycleVoiceChannel();
	void ToggleVoicePtt();

protected:
	bool IsMissionProviderOverlayOpen() const { return bMissionProviderOverlayOpen; }
	virtual bool IsPrimaryMenuContext() const { return bMissionProviderOverlayOpen; }
	virtual UTexture* GetFrontendPreviewTexture(const FString& AccountId) const { return nullptr; }
	virtual void EnsureFrontendCharacterPreview(const FString& AccountId) {}
	virtual void RotateFrontendCharacterPreview(float DeltaDegrees) {}

	UFUNCTION()
	void HandleThreatWarningChanged(bool bActive);

	UFUNCTION()
	void HandleInteractionResult(AActor* Target, EProximaInteractionResult Result);

	UFUNCTION()
	void HandleLootSearchResult(AProximaLootSource* Target, bool bAccepted, bool bCurrentAtServerResponse, const TArray<FProximaLootViewItem>& Items);

	UFUNCTION()
	void HandleLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason);

	UFUNCTION()
	void HandleLootTakeProgress(FGuid OperationId, FName Reason);

	UFUNCTION()
	void HandleLootRecoveryUpdate(FGuid OperationId, FGuid ItemId, EProximaLootRecoveryStatus Status, FName Reason);

	UFUNCTION()
	void HandleWeaponActionResolved(FGuid RequestId, FName Result);
};

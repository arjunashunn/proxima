#pragma once

#include "CoreMinimal.h"
#include "Ballistics/ProximaHitscanComponent.h"
#include "Combat/ProximaCombatEvent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "GameFramework/GameModeBase.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Raid/ProximaExtractionComponent.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidResult.h"
#include "Weapons/ProximaWeaponComponent.h"
#include "ProximaGameMode.generated.h"

class AController;
class AProximaCharacter;
class APlayerController;
class APawn;
class AProximaLootSource;
class FJsonValue;
struct FProximaRaidRuntimeCatalog;
struct FProximaRaidBossAndEventRuntime;

// Server-only, synchronous, side-effect-free admission policy for an identity already authenticated by its issuer.
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaRaidParticipantAdmissionPolicy, const FProximaRaidId&, const FProximaParticipantId&);
DECLARE_DELEGATE_TwoParams(FProximaLocalRaidAdmissionCompletion, const FProximaParticipantId&, const FString&);
DECLARE_DELEGATE_ThreeParams(FProximaLocalRaidStartupCompletion, bool, const FProximaParticipantId&, const FString&);
DECLARE_MULTICAST_DELEGATE_TwoParams(
	FProximaNpcDeathCommitted,
	const FProximaNpcDeathEvent&,
	const FProximaNpcDeathReceipt&);

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaLootItemDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Proxima|Loot")
	FName DefinitionId;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Proxima|Loot", meta = (ClampMin = "1"))
	int32 MaxStackQuantity = 1;
};

UCLASS()
class PROXIMA_API AProximaGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AProximaGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Logout(AController* Exiting) override;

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

	// Available only to an explicitly opted-in local listen/standalone host. Production dedicated
	// servers select their map through the authenticated allocation/startup path, never a player request.
	bool RequestLocalRaidMapTravel(FName MapId);
	bool RequestReturnToLocalFrontend();
	bool RequestLocalRaidAdmission(FName MapId, FProximaLocalRaidAdmissionCompletion Completion, FString& OutFailureReason);
	bool StartLocalRaidForParticipant(AProximaCharacter* Character, FName MapId,
		FProximaLocalRaidStartupCompletion Completion, FString& OutFailureReason);
	FProximaRaidParticipantAdmissionPolicy MakeCurrentServiceAdmissionPolicy();
	// World-loot async stages must check this before issuing work or publishing actors.
	bool IsLocalRaidStartupPendingForWorldLoot(FName MapId, const FGuid& RaidId,
		const FProximaParticipantId& ParticipantId, const FString& AdmissionId) const;
	bool IsPendingLocalRaidStartupParticipant(const AProximaCharacter* Character,
		const FProximaParticipantId& ParticipantId) const;

	FProximaNpcDeathReceipt HandleNpcDeathOnServer(const FProximaNpcDeathEvent& DeathEvent);
	FProximaNpcDeathHandler MakeNpcDeathHandlerOnServer();
	FProximaNpcDeathInstigatorResolver MakeNpcDeathInstigatorResolverOnServer();
	FProximaNpcDeathCommitted& OnNpcDeathCommitted() { return NpcDeathCommitted; }

	// Trusted C++ server composition entry point. The caller supplies an identity already authenticated
	// by its issuer; this method checks raid admission but does not authenticate or derive that identity.
	// All admission, weapon, shot, and extraction policies are required and server-injected. A configured
	// extraction endpoint must exist in the current map. This bootstrap also composes server loot policy,
	// interaction limits, and a participant-owned inventory destination; approved item definitions remain
	// server-configured and fail closed when absent.
	// Weapon and extraction delegates are retained by their owning objects, so captured state must outlive them.
	bool BootstrapAuthenticatedParticipant(
		AProximaCharacter* Character,
		const FProximaParticipantId& AuthenticatedParticipantId,
		const FGuid& WeaponInstanceId,
		const FProximaRaidParticipantAdmissionPolicy& AdmissionPolicy,
		const FProximaWeaponEligibilityCheck& WeaponPolicy,
		const FProximaHitscanShotValidator& ShotPolicy,
		const FProximaExtractionEligibilityCheck& ExtractionPolicy,
		TArray<FProximaInventoryItem> InitialItems = TArray<FProximaInventoryItem>());

	// Server-authored item catalog. An empty or ambiguous catalog fails closed.
	UPROPERTY(EditDefaultsOnly, Category = "Proxima|Loot")
	TArray<FProximaLootItemDefinition> LootItemDefinitions;

	UPROPERTY(EditDefaultsOnly, Category = "Proxima|Loot", meta = (ClampMin = "1", ClampMax = "100"))
	int32 ParticipantInventoryMaxItemSlots = 20;

	UPROPERTY(EditDefaultsOnly, Category = "Proxima|Loot")
	float LootInteractionRangeCm = 0;
	UPROPERTY(EditDefaultsOnly, Category = "Proxima|Loot")
	float LootRequestBurstCapacity = 0;
	UPROPERTY(EditDefaultsOnly, Category = "Proxima|Loot")
	float LootRequestsPerSecond = 0;

	bool IsLootItemDefinitionApprovedOnServer(FName DefinitionId, int32 Quantity) const;
	bool ConfigureLootSourceOnServer(AProximaLootSource* LootSource);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Raid")
	bool FinalizeParticipantOutcome(UProximaExtractionComponent* Participant, EProximaRaidOutcome Outcome, const FString& Reason);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Raid", meta = (DisplayName = "Finalize Participant Outcome By Id"))
	bool FinalizeParticipantOutcomeById(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason);

	// Server-side membership and current eligibility, derived from the possessed pawn.
	bool IsActiveParticipant(const APawn* Pawn) const;
	bool RegisterLootInstanceOnServer(const FGuid& RaidId, const FGuid& ItemInstanceId);
	bool ReserveLootInstancesOnServer(const FGuid& RaidId, const TArray<FGuid>& ItemInstanceIds,
		FGuid& OutReservationId);
	bool CommitLootInstanceReservationOnServer(const FGuid& ReservationId);
	bool RollbackLootInstanceReservationOnServer(const FGuid& ReservationId);
	bool RequestLiveLootClaimRecoveryOnServer(APawn* Pawn, const FGuid& OperationId, const FGuid& ItemId);
	void CompleteLiveLootClaimRecoveryOnServer(const FGuid& OperationId);
	void RecordAppliedLootTransferOnServer(const FProximaInventoryDurableTransferRequest& Request);

private:
	friend class UProximaExtractionComponent;
	friend class FProximaRaidLifecycleTest;
	friend class FProximaNpcReceiptParsingTest;
	friend class FProximaLocalRaidStartupTimeoutTest;

	static bool TryParseNpcEquipmentItem(const TSharedPtr<FJsonValue>& Value,
		const FGuid& ExpectedRaidId, const TArray<FProximaInventoryItem>& ExpectedItems,
		FProximaInventoryItem& OutItem);
	static bool IsTransitionAllowed(EProximaRaidPhase CurrentPhase, EProximaRaidPhase NewPhase);
	static bool CanFinalizeRaid(int32 RegisteredParticipantCount, int32 FinalizedParticipantCount);
	AProximaGameState* GetProximaGameState() const;
	bool RegisterParticipant(UProximaExtractionComponent* Participant);
	bool HasEligibleParticipant() const;
	bool FindParticipantId(const UProximaExtractionComponent* Participant, FProximaParticipantId& OutParticipantId) const;
	bool ResolveNpcDeathInstigatorOnServer(const AActor* InstigatorActor, FProximaParticipantId& OutParticipantId) const;
	bool ValidateServiceIssuedAdmission(const FProximaRaidId& RaidId, const FProximaParticipantId& ParticipantId) const;
	bool RecordExtractionOutcome(UProximaExtractionComponent* Participant);
	bool StoreFinalizedResult(const FProximaParticipantId& ParticipantId, EProximaRaidOutcome Outcome, const FString& Reason,
		const FProximaIdempotencyKey& IdempotencyKey, const FString& LootSnapshotRef = FString(),
		int32 FinalizedSequence = 0);
	bool TransitionRaidPhaseInternal(EProximaRaidPhase NewPhase, const TCHAR* ExtractionCancellationReason);
	void UpdateRaidCompletionState();
	void HandleLocalStartupTimeout();
	void TryStartConfiguredLocalRaid();
	bool LoadRuntimeCatalog(FString& OutFailure);
	bool CanContinueLocalRaidStartup() const;
	bool ComposeAdmittedLocalParticipant(AProximaCharacter* Character, FName MapId, FString& OutFailure);
	void RecoverAndComposeAdmittedLocalParticipant(AProximaCharacter* Character, FName MapId,
		const FProximaParticipantId& ParticipantId);
	void ContinueAdmittedLocalParticipantComposition(AProximaCharacter* Character, FName MapId,
		const FGuid& RaidId, const FProximaParticipantId& ParticipantId);
	void FinishLocalRaidStartup(bool bSucceeded, const FProximaParticipantId& ParticipantId,
		const FString& Failure);
	void RouteLootRecoveryNotices();
	void RefreshProviderReadiness();
	void InitializeMapBossesAndDynamicEventsOnServer(FName MapId);
	void StopMapBossesAndDynamicEventsOnServer();
	void TickBossStatusSyncOnServer();
	void TickDynamicRaidEventsOnServer();
	void EmitRaidTelemetryMilestoneOnServer(const FString& EventName, const FString& Detail = FString());
	void NotifyCivilianHarmOnServer(const FProximaNpcDeathEvent& DeathEvent);
	void RetryLiveLootClaimRecovery();
	void RetryAppliedLootReconciliation();
	void ScheduleNpcDeathRetry(const FProximaNpcDeathEvent& DeathEvent);
	bool FinalizeUnresolvedParticipants(EProximaRaidOutcome Outcome, const FString& Reason);
	void CancelActiveExtractions(const TCHAR* Reason);
	UFUNCTION()
	void HandleParticipantDamageTransaction(const FProximaDamageResult& DamageResult);
	bool ValidateLootRequestOnServer(const APawn* Pawn) const;
	bool ValidateLootAccessOnServer(const APawn* Pawn, const AProximaLootSource* LootSource) const;
	bool ValidateInventoryTransferOnServer(const AActor* Participant,
		const UProximaInventoryContainerComponent* Source,
		const UProximaInventoryContainerComponent* Destination,
		const FProximaInventoryItem& Item) const;

	TMap<FString, TWeakObjectPtr<UProximaExtractionComponent>> RegisteredParticipants;
	TMap<TWeakObjectPtr<APlayerController>, FProximaParticipantId> ParticipantIdsByController;
	TMap<FString, FProximaRaidResult> FinalizedResults;
	TMap<FString, FProximaRaidResult> PendingParticipantLosses;
	TSet<FString> InFlightParticipantLosses;
	TSet<FGuid> LootInstanceIds;
	TMap<FGuid, TArray<FGuid>> LootInstanceReservations;
	TMap<FGuid, TWeakObjectPtr<AActor>> ProcessedNpcDeathEventIds;
	TMap<FGuid, FProximaNpcDeathReceipt> AcceptedNpcDeathReceipts;
	FProximaNpcDeathCommitted NpcDeathCommitted;
	TMap<FGuid, FProximaNpcDeathEvent> PendingNpcDeathEvents;
	TMap<FGuid, int32> NpcDeathRetryAttempts;
	TSet<FGuid> PendingNpcDeathEventIds;
	TArray<FProximaInventoryItem> AdmittedLoadoutItems;
	FGuid AdmittedPrimaryWeaponId;
	TSharedPtr<FProximaRaidRuntimeCatalog> RuntimeCatalog;
	TSharedPtr<FProximaRaidBossAndEventRuntime> BossAndEventRuntime;
	TMap<FGuid, TSharedPtr<FJsonObject>> AdmittedLoadoutProvenance;
	FTimerHandle LocalStartupTimeoutTimer;
	FTimerHandle LocalPossessionTimer;
	FTimerHandle LootRecoveryNoticeTimer;
	FTimerHandle BossStatusSyncTimer;
	FTimerHandle DynamicEventTimer;
	TMap<FGuid, TPair<FGuid, int32>> LootRecoveryNoticeRefusals;
	TMap<FGuid, FGuid> LiveLootRecoveryRequests;
	TMap<FGuid, int32> LiveLootRecoveryAttempts;
	TMap<FGuid, FProximaInventoryDurableTransferRequest> AppliedLootReconciliationPending;
	double NextLiveLootRecoveryTime = 0;
	double NextLootAcknowledgmentTime = 0;
	uint32 LiveLootRecoveryCursor = 0;
	bool bLiveLootRecoveryInFlight = false;
	FProximaRaidId ServiceAdmittedRaidInstanceId;
	FProximaParticipantId ServiceAdmittedParticipantId;
	FName ServiceAdmittedMapId = NAME_None;
	FString ServiceAdmissionId;
	FString ServiceAdmittedAccountId;
	FString ServiceAdmittedCharacterId;
	int32 AdmittedWeaponLoadedRounds = -1;
	bool bServiceAdmissionConfirmed = false;
	bool bServiceAdmissionResumed = false;
	bool bServiceWeaponStateVerified = false;
	bool bNativeMapRuntimeBindingsValidated = false;
	bool bLocalRaidStartupFlowStarted = false;
	bool bLocalRaidStartupFinished = false;
	bool bLocalRaidStartupTimedOut = false;
	TWeakObjectPtr<AProximaCharacter> LocalRaidStartupCharacter;
	FProximaLocalRaidStartupCompletion LocalRaidStartupCompletion;
};

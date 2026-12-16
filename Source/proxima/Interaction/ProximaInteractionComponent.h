#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootViewItem.h"
#include "ProximaInteractionComponent.generated.h"

class AProximaLootSource;
class APawn;
class APlayerController;
class UNetConnection;
class ULocalPlayer;

UENUM(BlueprintType)
enum class EProximaInteractionResult : uint8
{
	Success UMETA(DisplayName = "Success"),
	InvalidTarget UMETA(DisplayName = "Invalid Target"),
	OutOfRange UMETA(DisplayName = "Out Of Range"),
	LineOfSightBlocked UMETA(DisplayName = "Line Of Sight Blocked"),
	Unavailable UMETA(DisplayName = "Unavailable"),
	Unauthorized UMETA(DisplayName = "Unauthorized"),
	DuplicateRequest UMETA(DisplayName = "Duplicate Request"),
	Obstructed UMETA(DisplayName = "Obstructed")
};

UENUM(BlueprintType)
enum class EProximaLootRecoveryStatus : uint8
{
	Pending,
	Committed,
	Rejected,
	Conflict
};

USTRUCT(BlueprintType)
struct FProximaLootRecoveryUpdate
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Interaction|Loot")
	FGuid OperationId;
	UPROPERTY(BlueprintReadOnly, Category = "Interaction|Loot")
	FGuid ItemId;
	UPROPERTY(BlueprintReadOnly, Category = "Interaction|Loot")
	EProximaLootRecoveryStatus Status = EProximaLootRecoveryStatus::Pending;
	UPROPERTY(BlueprintReadOnly, Category = "Interaction|Loot")
	FName Reason;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FProximaInteractionResultDelegate, AActor*, Target, EProximaInteractionResult, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FProximaLootSearchResultDelegate, AProximaLootSource*, Target, bool, bAccepted, bool, bCurrentAtServerResponse, const TArray<FProximaLootViewItem>&, Items);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FProximaLootTakeResultDelegate, FGuid, OperationId, bool, bAccepted, FName, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FProximaLootTakeProgressDelegate, FGuid, OperationId, FName, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FProximaLootRecoveryUpdateDelegate, FGuid, OperationId, FGuid, ItemId,
	EProximaLootRecoveryStatus, Status, FName, Reason);
DECLARE_DELEGATE_RetVal_OneParam(bool, FProximaLootRequestValidator, const APawn*);

UCLASS(ClassGroup=(Interaction), meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaInteractionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaInteractionComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void SetInteractionTarget(AActor* Target);

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void UseAutomaticInteractionTarget();

	// Clears the local suggestion without changing authoritative request history.
	void ClearInteractionTarget();
	void ClearInteractionForOwnershipLoss();

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void RequestInteraction();

	// Input bindings use the camera suggestion without overriding explicit selection.
	void RequestAutomaticInteraction();

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	FText GetInteractionPrompt() const;

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	FText GetSelectedInteractionPrompt() const;

	UFUNCTION(BlueprintCallable, Category = "Interaction|Loot")
	void RequestLootSearch();

	UFUNCTION(BlueprintCallable, Category = "Interaction|Loot")
	void RequestLootTake(FGuid ItemId, FGuid OperationId);

	// Trusted raid reconciliation only: this API does not verify or apply a receipt.
	bool QueueLootRecoveryUpdateOnServer(FGuid OperationId, FGuid ItemId, EProximaLootRecoveryStatus Status, FName Reason);
	FGuid GetLootRecoverySessionIdOnServer() const;
	// Local possession epoch only; never use this token as authorization.
	FGuid GetLocalInteractionSessionId() const;

	UFUNCTION(BlueprintCallable, Category = "Interaction|Loot")
	void GetCurrentLootRecoveryUpdates(TArray<FProximaLootRecoveryUpdate>& OutUpdates) const;

	bool GetServerConfirmedLootSnapshot(AProximaLootSource*& OutTarget, TArray<FProximaLootViewItem>& OutItems) const;

	bool IsTargetReachableOnServer(AActor* Target) const;
	// Server-owned bounded request/rate policy; an unbound policy denies loot requests.
	void SetLootRequestValidator(FProximaLootRequestValidator Validator);
	bool ConfigureLootInteractionOnServer(float InRange, float RequestBurstCapacity, float RequestsPerSecond);
	bool HasValidLootInteractionConfigurationOnServer() const;

	UPROPERTY(BlueprintAssignable, Category = "Interaction")
	FProximaInteractionResultDelegate OnInteractionResult;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootSearchResultDelegate OnLootSearchResult;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootTakeResultDelegate OnLootTakeResult;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootTakeProgressDelegate OnLootTakeProgress;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootRecoveryUpdateDelegate OnLootRecoveryUpdate;

protected:
	friend class FProximaLootClaimTest;
	friend class FProximaNpcCorpseLootIntegrationTest;
	friend class FProximaInteractionAcquisitionTest;
	friend class FProximaDoorObstructionTest;
	friend class FProximaInteractionReplayTest;
	friend class FProximaInteractionOwnershipTest;
	friend class FProximaInteractionTakeResultsTest;
	friend class FProximaInteractionDeferredTakeTest;
	friend class FProximaLootRecoveryNotificationTest;
	friend class FProximaRaidTrustedBootstrapTest;
	friend class FProximaRaidHUDInteractionTest;
	friend class FProximaGraphicsMenuInputTest;
	friend class AProximaLootSource;
	UPROPERTY(Replicated, EditAnywhere, BlueprintReadOnly, Category = "Interaction", meta=(ClampMin="0"))
	float MaxInteractionRange;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction")
	TEnumAsByte<ECollisionChannel> InteractionTraceChannel;

	TWeakObjectPtr<AActor> InteractionTarget;
	TWeakObjectPtr<AActor> AutomaticTarget;
	bool bHasExplicitTarget = false;
	uint32 NextRequestId;
	uint32 LastInteractionRequestId = 0;
	uint32 NextLootRequestId = 1;
	uint32 LastLootRequestId = 0;
	uint32 PendingLootSearchRequestId = 0;
	bool bPendingSearchAutomatic = false;
	struct FPendingInteraction
	{
		TWeakObjectPtr<AActor> Target;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<ULocalPlayer> LocalPlayer;
	};
	TMap<uint32, FPendingInteraction> PendingInteractions;
	struct FPendingLootTake
	{
		FGuid OperationId;
		FGuid ItemId;
		FGuid LastAttemptSnapshotId;
		TWeakObjectPtr<AProximaLootSource> Source;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<ULocalPlayer> LocalPlayer;
		bool bRetryable = false;
	};
	TMap<uint32, FPendingLootTake> PendingLootTakes;
	struct FDeferredLootTake
	{
		FGuid OperationId;
		FGuid ItemId;
		FGuid SessionId;
		FGuid LastAttemptSnapshotId;
		TWeakObjectPtr<AProximaLootSource> Source;
		bool bRetryable = false;
		bool bSourceLossReported = false;
	};
	TMap<uint32, FDeferredLootTake> DeferredLootTakes;
	struct FQueuedLootRecoveryUpdate
	{
		FProximaLootRecoveryUpdate Update;
		bool bNeedsDelivery = true;
	};
	TMap<FGuid, FQueuedLootRecoveryUpdate> QueuedLootRecoveryUpdates;
	TMap<FGuid, FProximaLootRecoveryUpdate> CurrentLootRecoveryUpdates;
	bool bRecoveryClientReady = false;
	double LastRecoveryConfirmationTime = -1.0;
	FGuid ConfirmedRecoverySession;
	TWeakObjectPtr<APlayerController> RecoveryReadyController;
	TWeakObjectPtr<ULocalPlayer> RecoveryReadyLocalPlayer;
	double NextRecoveryReadySend = 0.0;
	FGuid ActiveLootTransactionSession;
	TSet<TWeakObjectPtr<AProximaLootSource>> SessionSearchedSources;
	TMap<TWeakObjectPtr<AProximaLootSource>, FGuid> SessionLootSnapshotIds;
	TWeakObjectPtr<AProximaLootSource> CurrentLootSnapshotTarget;
	TArray<FProximaLootViewItem> CurrentLootSnapshotItems;
	FGuid CurrentLootSnapshotId;
	TWeakObjectPtr<APlayerController> SessionController;
	TWeakObjectPtr<UNetConnection> SessionConnection;
	bool bLocalSession = false;
	uint32 IssuedSessionSerial = 0;
	bool bReportedSessionExhaustion = false;
	UPROPERTY(ReplicatedUsing=OnRep_InteractionSession)
	FGuid InteractionSessionId;
	FProximaLootRequestValidator LootRequestValidator;
	float LootRequestBurstCapacity = 0.0f;
	float LootRequestsPerSecond = 0.0f;
	float LootRequestTokens = 0.0f;
	double LootRequestLastRefillTime = 0.0;
	bool bLootRequestBudgetInitialized = false;

	UFUNCTION(Server, Reliable)
	void ServerRequestLootSearch(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId);
	void ServerRequestLootSearch_Implementation(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestLootTake(AProximaLootSource* Target, FGuid ItemId, FGuid SnapshotId,
		FGuid OperationId, FGuid SessionId, uint32 RequestId);
	void ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId, FGuid SnapshotId,
		FGuid OperationId, FGuid SessionId, uint32 RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRetryLootTake(AProximaLootSource* Target, FGuid ItemId, FGuid SnapshotId,
		FGuid OperationId, FGuid SessionId, uint32 OriginalRequestId, uint32 RetryRequestId);

	UFUNCTION(Client, Reliable)
	void ClientLootSearchResult(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId, bool bAccepted,
		bool bCurrentAtServerResponse, FGuid SnapshotId, const TArray<FProximaLootViewItem>& Items);
	void ClientLootSearchResult_Implementation(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId,
		bool bAccepted, bool bCurrentAtServerResponse, FGuid SnapshotId, const TArray<FProximaLootViewItem>& Items);

	UFUNCTION(Client, Reliable)
	void ClientLootSnapshotInvalidated(AProximaLootSource* Target, FGuid SessionId, FGuid SnapshotId);
	void ClientLootSnapshotInvalidated_Implementation(AProximaLootSource* Target, FGuid SessionId, FGuid SnapshotId);

	UFUNCTION(Client, Reliable)
	void ClientLootTakeResult(FGuid SessionId, uint32 RequestId, FGuid OperationId, bool bAccepted, FName Reason);

	UFUNCTION(Client, Reliable)
	void ClientLootTakeProgress(FGuid SessionId, uint32 RequestId, FGuid OperationId, FName Reason);

	UFUNCTION(Server, Reliable)
	void ServerAcknowledgeRecoverySession(FGuid SessionId);
	UFUNCTION(Client, Reliable)
	void ClientConfirmRecoverySession(FGuid SessionId);
	UFUNCTION(Client, Reliable)
	void ClientLootRecoveryUpdate(FGuid SessionId, FGuid OperationId, FGuid ItemId,
		EProximaLootRecoveryStatus Status, FName Reason);

	void ResolveDeferredLootTakeOnServer(FGuid SessionId, uint32 RequestId, FGuid OperationId, bool bAccepted, FName Reason);
	void ProgressDeferredLootTakeOnServer(FGuid SessionId, uint32 RequestId, FGuid OperationId, FName Reason);
	bool AcceptLootRequestId(uint32 RequestId);
	bool AcceptInteractionRequestId(uint32 RequestId);
	bool CanProcessLootRequest(APawn* Pawn, FGuid SessionId, uint32 RequestId);
	bool ConsumeLootRequestBudget();

	UFUNCTION(Server, Reliable)
	void ServerRequestInteraction(AActor* Target, FGuid SessionId, uint32 RequestId);
	void ServerRequestInteraction_Implementation(AActor* Target, FGuid SessionId, uint32 RequestId);

	UFUNCTION(Client, Reliable)
	void ClientInteractionResult(AActor* Target, FGuid SessionId, uint32 RequestId, EProximaInteractionResult Result);

	UFUNCTION()
	void OnRep_InteractionSession();
	UFUNCTION()
	void OnSessionControllerPawnChanged(APawn* OldPawn, APawn* NewPawn);
	void SynchronizeAuthoritySession();
	bool IsCurrentAuthoritySession(const FGuid& SessionId);
	bool IsAuthoritySessionBound() const;
	void InvalidateAuthoritySession();
	void ResetLocalSessionState();
	AActor* ResolveTarget(bool bAutomaticOnly) const;
	void SetAutomaticTarget(AActor* Target);
	void RequestInteractionForTarget(bool bAutomaticOnly);
	static EProximaInteractionResult GetFailedInteractionResult(AActor* Target);
	void DispatchInteractionForTarget(bool bAutomaticOnly);
	void RequestLootSearchForTarget(AProximaLootSource* Target, bool bAutomaticOnly);
	void TrackLootTakeRequest(uint32 RequestId, const FGuid& OperationId, APlayerController* Controller,
		const FGuid& ItemId = FGuid(), AProximaLootSource* Source = nullptr);
	void ClearCurrentLootSnapshot(AProximaLootSource* ExpectedTarget = nullptr, const FGuid& ExpectedSnapshotId = FGuid());
	void InvalidateLootBrowseSnapshot(AProximaLootSource* Target);
	void ValidateLootBrowseSnapshotsOnServer();
	void NotifyUnavailableDeferredSourcesOnServer();
	void UpdateRecoverySessionReadiness();
	void FlushLootRecoveryUpdatesOnServer();
	bool IsRecoveryClientSessionBound(FGuid SessionId) const;

	// Trusted native test adapters, not remotely callable.
	void ServerRequestInteraction_Implementation(AActor* Target, uint32 RequestId);
	void ServerRequestLootSearch_Implementation(AProximaLootSource* Target, uint32 RequestId);
	void ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId, FGuid SnapshotId, FGuid OperationId, uint32 RequestId);

	bool IsServerObservedTargetReachable(AActor* Target) const;
	bool HasLineOfSight(AActor* Target) const;
	bool GetServerInteractionPoint(AActor* Target, FVector& OutPoint) const;
	bool HasLocalViewportFocus() const;
	void RefreshLocalInteractionTarget();
	AActor* FindCurrentAutomaticTarget() const;
	FText PromptForTarget(AActor* Target) const;
	AActor* FindSuggestedTarget(const FVector& Start, const FVector& Direction) const;
	bool bReportedMissingRange = false;

	friend class FProximaNpcCorpseLootIntegrationTest;
};

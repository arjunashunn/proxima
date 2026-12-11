#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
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
	DuplicateRequest UMETA(DisplayName = "Duplicate Request")
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FProximaInteractionResultDelegate, AActor*, Target, EProximaInteractionResult, Result);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FProximaLootSearchResultDelegate, AProximaLootSource*, Target, bool, bAccepted, const TArray<FProximaInventoryItem>&, Items);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FProximaLootTakeResultDelegate, FGuid, OperationId, bool, bAccepted, FName, Reason);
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
	void RequestLootTake(FGuid ItemId, FGuid DestinationId, FGuid OperationId);

	bool IsTargetReachableOnServer(AActor* Target) const;
	// Server-owned bounded request/rate policy; an unbound policy denies loot requests.
	void SetLootRequestValidator(FProximaLootRequestValidator Validator);

	UPROPERTY(BlueprintAssignable, Category = "Interaction")
	FProximaInteractionResultDelegate OnInteractionResult;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootSearchResultDelegate OnLootSearchResult;

	UPROPERTY(BlueprintAssignable, Category = "Interaction|Loot")
	FProximaLootTakeResultDelegate OnLootTakeResult;

protected:
	friend class FProximaLootClaimTest;
	friend class FProximaInteractionAcquisitionTest;
	friend class FProximaInteractionReplayTest;
	friend class FProximaInteractionOwnershipTest;
	friend class FProximaInteractionTakeResultsTest;
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction", meta=(ClampMin="0"))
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
	uint32 PendingInteractionRequestId = 0;
	bool bPendingInteractionAutomatic = false;
	TWeakObjectPtr<AActor> PendingInteractionTarget;
	struct FPendingLootTake
	{
		FGuid OperationId;
		TWeakObjectPtr<APlayerController> Controller;
		TWeakObjectPtr<ULocalPlayer> LocalPlayer;
	};
	TMap<uint32, FPendingLootTake> PendingLootTakes;
	FGuid ActiveLootTransactionSession;
	TSet<TWeakObjectPtr<AProximaLootSource>> SessionSearchedSources;
	TWeakObjectPtr<APlayerController> SessionController;
	TWeakObjectPtr<UNetConnection> SessionConnection;
	bool bLocalSession = false;
	uint32 IssuedSessionSerial = 0;
	bool bReportedSessionExhaustion = false;
	UPROPERTY(ReplicatedUsing=OnRep_InteractionSession)
	FGuid InteractionSessionId;
	FProximaLootRequestValidator LootRequestValidator;

	UFUNCTION(Server, Reliable)
	void ServerRequestLootSearch(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId);
	void ServerRequestLootSearch_Implementation(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestLootTake(AProximaLootSource* Target, FGuid ItemId, FGuid DestinationId,
		FGuid OperationId, FGuid SessionId, uint32 RequestId);
	void ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId, FGuid DestinationId,
		FGuid OperationId, FGuid SessionId, uint32 RequestId);

	UFUNCTION(Client, Reliable)
	void ClientLootSearchResult(AProximaLootSource* Target, FGuid SessionId, uint32 RequestId, bool bAccepted, const TArray<FProximaInventoryItem>& Items);

	UFUNCTION(Client, Reliable)
	void ClientLootTakeResult(FGuid SessionId, uint32 RequestId, FGuid OperationId, bool bAccepted, FName Reason);

	bool AcceptLootRequestId(uint32 RequestId);
	bool AcceptInteractionRequestId(uint32 RequestId);
	bool CanProcessLootRequest(APawn* Pawn, FGuid SessionId, uint32 RequestId);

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
	void DispatchInteractionForTarget(bool bAutomaticOnly);
	void RequestLootSearchForTarget(AProximaLootSource* Target, bool bAutomaticOnly);
	void TrackLootTakeRequest(uint32 RequestId, const FGuid& OperationId, APlayerController* Controller);

	// Trusted native test adapters, not remotely callable.
	void ServerRequestInteraction_Implementation(AActor* Target, uint32 RequestId);
	void ServerRequestLootSearch_Implementation(AProximaLootSource* Target, uint32 RequestId);
	void ServerRequestLootTake_Implementation(AProximaLootSource* Target, FGuid ItemId, FGuid DestinationId, FGuid OperationId, uint32 RequestId);

	bool IsServerObservedTargetReachable(AActor* Target) const;
	bool HasLineOfSight(AActor* Target) const;
	bool HasLocalViewportFocus() const;
	void RefreshLocalInteractionTarget();
	AActor* FindCurrentAutomaticTarget() const;
	FText PromptForTarget(AActor* Target) const;
	AActor* FindSuggestedTarget(const FVector& Start, const FVector& Direction) const;
	bool bReportedMissingRange = false;
};

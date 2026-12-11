#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "ProximaInteractionComponent.generated.h"

class AProximaLootSource;
class APawn;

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

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void SetInteractionTarget(AActor* Target);

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void RequestInteraction();

	UFUNCTION(BlueprintCallable, Category = "Interaction")
	FText GetInteractionPrompt() const;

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
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction", meta=(ClampMin="0"))
	float MaxInteractionRange;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction")
	TEnumAsByte<ECollisionChannel> InteractionTraceChannel;

	TWeakObjectPtr<AActor> InteractionTarget;
	uint32 NextRequestId;
	TMap<TWeakObjectPtr<AActor>, uint32> LastRequestIds;
	uint32 NextLootRequestId = 1;
	uint32 LastLootRequestId = 0;
	FProximaLootRequestValidator LootRequestValidator;

	UFUNCTION(Server, Reliable)
	void ServerRequestLootSearch(AProximaLootSource* Target, uint32 RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestLootTake(AProximaLootSource* Target, FGuid ItemId, FGuid DestinationId,
		FGuid OperationId, uint32 RequestId);

	UFUNCTION(Client, Reliable)
	void ClientLootSearchResult(AProximaLootSource* Target, bool bAccepted, const TArray<FProximaInventoryItem>& Items);

	UFUNCTION(Client, Reliable)
	void ClientLootTakeResult(FGuid OperationId, bool bAccepted, FName Reason);

	bool AcceptLootRequestId(uint32 RequestId);
	bool CanProcessLootRequest(APawn* Pawn, uint32 RequestId);

	UFUNCTION(Server, Reliable)
	void ServerRequestInteraction(AActor* Target, uint32 RequestId);
	bool ServerRequestInteraction_Validate(AActor* Target, uint32 RequestId);
	void ServerRequestInteraction_Implementation(AActor* Target, uint32 RequestId);

	UFUNCTION(Client, Reliable)
	void ClientInteractionResult(AActor* Target, EProximaInteractionResult Result);
	void ClientInteractionResult_Implementation(AActor* Target, EProximaInteractionResult Result);

	bool IsServerObservedTargetReachable(AActor* Target) const;
	bool HasLineOfSight(AActor* Target) const;
};

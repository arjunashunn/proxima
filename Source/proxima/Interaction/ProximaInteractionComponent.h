#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaInteractionComponent.generated.h"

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

	UPROPERTY(BlueprintAssignable, Category = "Interaction")
	FProximaInteractionResultDelegate OnInteractionResult;

protected:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction", meta=(ClampMin="0"))
	float MaxInteractionRange;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Interaction")
	TEnumAsByte<ECollisionChannel> InteractionTraceChannel;

	TWeakObjectPtr<AActor> InteractionTarget;
	uint32 NextRequestId;
	TMap<TWeakObjectPtr<AActor>, uint32> LastRequestIds;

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

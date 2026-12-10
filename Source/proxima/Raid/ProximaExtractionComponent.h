#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Core/ProximaTypes.h"
#include "ProximaExtractionComponent.generated.h"

class AProximaExtractionZone;

UENUM(BlueprintType)
enum class EProximaExtractionState : uint8
{
	Inactive,
	Starting,
	Holding,
	Complete,
	Cancelled
};

UCLASS(ClassGroup = (Proxima), BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class PROXIMA_API UProximaExtractionComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaExtractionComponent();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	EProximaExtractionState ExtractionState = EProximaExtractionState::Inactive;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	FProximaExtractionId EndpointId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	FProximaAttemptId AttemptId;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	FProximaIdempotencyKey IdempotencyKey;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	float StartedAtServerTime = 0.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	float HoldStartedAtServerTime = 0.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	float CompletedAtServerTime = 0.0f;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	FString CancellationReason;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "Proxima|Extraction")
	int32 Sequence = 0;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Extraction")
	void SetParticipantEligible(bool bIsEligible);

	UFUNCTION(Server, Reliable)
	void ServerRequestBeginExtraction(AProximaExtractionZone* Zone);

	UFUNCTION(Server, Reliable)
	void ServerRequestCancelExtraction();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(Transient)
	TObjectPtr<AProximaExtractionZone> ActiveZone;

	UPROPERTY(Transient)
	float ActiveHoldDurationSeconds = 0.0f;

	// This fail-closed gate is set only by server-side participant validation.
	bool bParticipantEligible = false;

	void BeginExtractionOnServer(AProximaExtractionZone* Zone);
	bool IsEligibleOnServer(const AProximaExtractionZone* Zone) const;
	void AdvanceOnServer();
	void CancelOnServer(const TCHAR* Reason);
	void ResetCancelledOnServer();
	float GetServerTime() const;

	void ServerRequestBeginExtraction_Implementation(AProximaExtractionZone* Zone);
	void ServerRequestCancelExtraction_Implementation();
};


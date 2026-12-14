#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Core/ProximaTypes.h"
#include "Interaction/ProximaInteractable.h"
#include "ProximaExtractionZone.generated.h"

class USphereComponent;

UCLASS()
class PROXIMA_API AProximaExtractionZone : public AActor, public IProximaInteractable
{
	GENERATED_BODY()

public:
	AProximaExtractionZone();

	virtual void OnConstruction(const FTransform& Transform) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Proxima|Extraction")
	TObjectPtr<USphereComponent> TriggerVolume;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Replicated, Category = "Proxima|Extraction")
	FProximaExtractionId EndpointId;

	// Zero tuning values keep this endpoint unconfigured and fail closed.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_ZoneRadius, Category = "Proxima|Extraction", meta = (ClampMin = "0.0"))
	float ZoneRadius = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Replicated, Category = "Proxima|Extraction", meta = (ClampMin = "0.0"))
	float HoldDurationSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Replicated, Category = "Proxima|Extraction")
	bool bAvailable = false;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "Proxima|Extraction")
	void SetAvailable(bool bNewAvailable);

	bool IsConfigured() const;
	bool IsActorInside(const AActor* Actor) const;

	virtual FText GetInteractionPrompt_Implementation() const override;
	virtual bool CanInteract_Implementation(AActor* InteractingActor) const override;
	virtual bool Interact_Implementation(AActor* InteractingActor) override;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UFUNCTION()
	void OnRep_ZoneRadius();
};




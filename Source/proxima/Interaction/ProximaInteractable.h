#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"
#include "ProximaInteractable.generated.h"

UINTERFACE(MinimalAPI, Blueprintable)
class UProximaInteractable : public UInterface
{
	GENERATED_BODY()
};

class PROXIMA_API IProximaInteractable
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interaction")
	FText GetInteractionPrompt() const;

	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interaction")
	bool CanInteract(AActor* InteractingActor) const;

	UFUNCTION(BlueprintNativeEvent, BlueprintCallable, Category = "Interaction")
	bool Interact(AActor* InteractingActor);
};

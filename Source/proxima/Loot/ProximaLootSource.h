#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "ProximaLootSource.generated.h"

class APawn;
class UProximaInteractionComponent;
class AProximaLootSource;

DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaLootAccessValidator, const APawn*, const AProximaLootSource*);

UCLASS()
class PROXIMA_API AProximaLootSource : public AActor
{
	GENERATED_BODY()

public:
	AProximaLootSource();

	// Server-authored placement and a synchronous, side-effect-free approved access policy are required.
	bool InitializeLootOnServer(const FProximaInventoryItem& Item);
	void SetLootAccessValidator(FProximaLootAccessValidator Validator);

private:
	friend class UProximaInteractionComponent;
	friend class FProximaLootClaimTest;

	bool IsParticipantAllowed(const APawn* Participant) const;
	bool SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, TArray<FProximaInventoryItem>& OutItems);
	bool TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
		const FGuid& ItemId, const FGuid& DestinationId, const FGuid& OperationId,
		FName& OutReason);

	UPROPERTY()
	TObjectPtr<UProximaInventoryContainerComponent> Contents;

	FProximaLootAccessValidator AccessValidator;
	TSet<TWeakObjectPtr<AActor>> Searchers;
};

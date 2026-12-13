#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootViewItem.h"
#include "ProximaLootSource.generated.h"

class APawn;
class UProximaInteractionComponent;
class AProximaLootSource;

DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaLootAccessValidator, const APawn*, const AProximaLootSource*);

struct FProximaLootBrowseSnapshot
{
	FGuid SessionId;
	FGuid SnapshotId;
	uint64 ContentRevision = 0;
	TSet<FGuid> ItemIds;
};

UCLASS()
class PROXIMA_API AProximaLootSource : public AActor
{
	GENERATED_BODY()

public:
	AProximaLootSource();

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Server-authored placement and a synchronous, side-effect-free approved access policy are required.
	bool InitializeLootOnServer(const FProximaInventoryItem& Item);
	void SetLootAccessValidator(FProximaLootAccessValidator Validator);
	FGuid GetLootRaidInstanceId() const { return Contents ? Contents->GetRaidInstanceId() : FGuid(); }

private:
	friend class UProximaInteractionComponent;
	friend class FProximaLootClaimTest;
	friend class FProximaRaidTrustedBootstrapTest;

	bool IsParticipantAllowed(const APawn* Participant) const;
	bool SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId,
		TArray<FProximaLootViewItem>& OutItems, FGuid& OutSnapshotId);
	bool IsBrowseSnapshotCurrent(APawn* Participant, UProximaInteractionComponent* Interaction,
		const FGuid& SessionId, const FGuid& SnapshotId) const;
	void ForgetBrowseSnapshot(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId);
	bool TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
		const FGuid& ItemId, const FGuid& SnapshotId, const FGuid& OperationId,
		FName& OutReason);
	void HandleContentsChanged(UProximaInventoryContainerComponent* Container, uint64 Revision);

	UPROPERTY()
	TObjectPtr<UProximaInventoryContainerComponent> Contents;

	FProximaLootAccessValidator AccessValidator;
	TMap<TWeakObjectPtr<AActor>, FProximaLootBrowseSnapshot> BrowseSnapshots;
	FDelegateHandle ContentsChangedHandle;
};

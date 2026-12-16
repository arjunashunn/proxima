#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootViewItem.h"
#include "ProximaLootSource.generated.h"

class APawn;
class USphereComponent;
class UStaticMeshComponent;
class UProximaInteractionComponent;
class AProximaLootSource;

DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaLootAccessValidator, const APawn*, const AProximaLootSource*);
// Reports retryable progress and the eventual terminal result. Retryable results retain the operation and callback.
DECLARE_DELEGATE_ThreeParams(FProximaLootTakeCompletion, FGuid, EProximaInventoryDurableTransferStatus, FName);

struct FProximaLootBrowseSnapshot
{
	FGuid SessionId;
	FGuid SnapshotId;
	uint64 ContentRevision = 0;
	TSet<FGuid> ItemIds;
};

struct FProximaLootCustodyCommitReceipt
{
	FGuid EventId;
	FGuid LootCustodyId;
	FGuid CorpseContainerId;
	uint64 SnapshotRevision = 0;
	bool bClaimAvailable = false;
	TArray<FProximaInventoryItem> Items;
};

struct FProximaWorldLootCustodySnapshot
{
	FGuid LootCustodyId;
	FGuid ContainerId;
	FGuid RaidInstanceId;
	uint64 SnapshotRevision = 0;
	bool bClaimAvailable = false;
	TArray<FProximaInventoryItem> Items;
};

UCLASS()
class PROXIMA_API AProximaLootSource : public AActor
{
	GENERATED_BODY()

public:
	AProximaLootSource();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// Server-authored placement and a synchronous, side-effect-free approved access policy are required.
	bool InitializeLootOnServer(const FProximaInventoryItem& Item);
	// Call only after the durable death receipt is validated; moves exact equipment records into corpse custody.
	bool InitializeNpcCorpseLootOnServer(const FProximaLootCustodyCommitReceipt& Receipt,
		UProximaInventoryContainerComponent* NpcEquipmentContainer);
	// Rehydrates from a trusted current service snapshot after restart; it does not create local item identities.
	bool InitializeLootFromDurableCustodySnapshotOnServer(const FProximaLootCustodyCommitReceipt& Snapshot);
	// Initializes catalog-authored world loot from the server-validated open-source response; no death event is synthesized.
	bool InitializeWorldLootFromDurableCustodySnapshotOnServer(const FProximaWorldLootCustodySnapshot& Snapshot);
	// Stages this source under a caller-owned reservation so a multi-source raid can commit or roll back as one batch.
	bool InitializeWorldLootFromDurableCustodySnapshotOnServer(const FProximaWorldLootCustodySnapshot& Snapshot,
		const FGuid& ReservationId);
	void SetLootAccessValidator(FProximaLootAccessValidator Validator);
	USphereComponent* GetLootInteractionCollision() const { return LootCollision; }
	FGuid GetLootRaidInstanceId() const { return Contents ? Contents->GetRaidInstanceId() : FGuid(); }
	FGuid GetLootCustodyId() const { return LootCustodyId; }
	uint64 GetLootCustodyRevision() const { return LootCustodyRevision; }

private:
	friend class UProximaInteractionComponent;
	friend class FProximaLootClaimTest;
	friend class FProximaNpcCorpseLootIntegrationTest;
	friend class FProximaRaidTrustedBootstrapTest;

	bool IsParticipantAllowed(const APawn* Participant) const;
	bool SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId,
		TArray<FProximaLootViewItem>& OutItems, FGuid& OutSnapshotId);
	bool IsBrowseSnapshotCurrent(const APawn* Participant, UProximaInteractionComponent* Interaction,
		const FGuid& SessionId, const FGuid& SnapshotId) const;
	void ForgetBrowseSnapshot(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId);
	bool InitializeCorpseLootFromReceiptOnServer(const FProximaLootCustodyCommitReceipt& Receipt,
		UProximaInventoryContainerComponent* NpcEquipmentContainer, bool bRetireNpcEquipment);
	bool InitializeDurableLootOnServer(const FGuid& EventId, const FGuid& LootCustodyId,
		const FGuid& ContainerId, const FGuid& SnapshotRaidId, uint64 SnapshotRevision, bool bClaimAvailable,
		const TArray<FProximaInventoryItem>& Items, FName ExpectedProvenance,
		UProximaInventoryContainerComponent* NpcEquipmentContainer, bool bRetireNpcEquipment,
		bool bRequireEventId, const FGuid& SharedReservationId);
	// Completion is deferred for queued claims and runs only after a committed local mutation or terminal rejection.
	bool TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
		const FGuid& ItemId, const FGuid& SnapshotId, const FGuid& OperationId,
		FName& OutReason, FProximaLootTakeCompletion Completion = FProximaLootTakeCompletion());
	void HandleContentsChanged(UProximaInventoryContainerComponent* Container, uint64 Revision);
	void HandleDurableTakeCompletionOnServer(const FGuid& ItemId, const FGuid& OperationId,
		EProximaInventoryDurableTransferStatus Status, const FProximaInventoryDurableTransferReceipt& Receipt,
		FName Reason);
	void ResolveDurableTakeCallbackOnServer(const FGuid& ItemId);

	UPROPERTY()
	TObjectPtr<UProximaInventoryContainerComponent> Contents;

	UPROPERTY(VisibleAnywhere, Category="Loot")
	TObjectPtr<USphereComponent> LootCollision;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Loot", meta=(AllowPrivateAccess="true"))
	TObjectPtr<UStaticMeshComponent> LootMesh;

	void EnsureLootCrateMeshLoaded();

	FProximaLootAccessValidator AccessValidator;
	FGuid LootEventId;
	FGuid LootCustodyId;
	uint64 LootCustodyRevision = 0;
	TArray<FProximaInventoryItem> CommittedCustodyItems;
	TSet<FGuid> RegisteredLootInstanceIds;
	TMap<TWeakObjectPtr<AActor>, FProximaLootBrowseSnapshot> BrowseSnapshots;
	struct FPendingLootTake
	{
		FGuid OperationId;
		FGuid SessionId;
		uint64 ExpectedCustodyRevision = 0;
		TWeakObjectPtr<APawn> Participant;
		TWeakObjectPtr<UProximaInteractionComponent> Interaction;
		FProximaLootTakeCompletion Completion;
		bool bRequestReturned = false;
		bool bDeferred = false;
		bool bHasRetryableResult = false;
		FName RetryableReason;
		bool bHasTerminalResult = false;
		EProximaInventoryDurableTransferStatus TerminalStatus = EProximaInventoryDurableTransferStatus::Rejected;
		FName TerminalReason;
	};
	TMap<FGuid, FPendingLootTake> PendingLootTakes;
	FDelegateHandle ContentsChangedHandle;
	void ResolveDurableTakeProgressOnServer(const FGuid& ItemId);
};

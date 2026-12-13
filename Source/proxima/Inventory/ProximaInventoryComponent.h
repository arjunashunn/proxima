#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaInventoryComponent.generated.h"

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaInventoryItem
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly)
    FGuid InstanceId;

    UPROPERTY(BlueprintReadOnly)
    FName DefinitionId;

    UPROPERTY(BlueprintReadOnly)
    int32 Quantity = 0;

    UPROPERTY(BlueprintReadOnly)
    FGuid RaidInstanceId;

    UPROPERTY(BlueprintReadOnly)
    FName ProvenanceSource;

    UPROPERTY(BlueprintReadOnly)
    TArray<FGuid> TransferHistory;
};

class UProximaInventoryContainerComponent;
class AProximaLootSource;

// Batch bookkeeping shared by an inventory and its open batches; plain C++ state, never replicated.
struct FProximaInventoryNotificationState
{
    int32 Depth = 0;
    TArray<TWeakObjectPtr<UProximaInventoryContainerComponent>> Pending;
};

// Server-only, non-replicated. Fired after a successful content mutation completes (never mid-transaction).
// Coalesced: listeners get the latest revision and must re-read state; a listener that mutates a container
// does not cause nested broadcasts, the outer broadcast drains to the newest revision.
DECLARE_MULTICAST_DELEGATE_TwoParams(FProximaContainerContentChanged, UProximaInventoryContainerComponent*, uint64);

DECLARE_DELEGATE_RetVal_FourParams(bool, FProximaInventoryTransferValidator, const AActor*, const UProximaInventoryContainerComponent*, const UProximaInventoryContainerComponent*, const FProximaInventoryItem&);

UCLASS(ClassGroup=(Inventory), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaInventoryContainerComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaInventoryContainerComponent();

    bool InitializeContainer(const FGuid& InContainerId, const FGuid& InRaidInstanceId, AActor* InContainerOwner);
    bool AddItem(const FProximaInventoryItem& Item);
    const TArray<FProximaInventoryItem>& GetItems() const { return Items; }
    bool SetMaxItemSlotsOnServer(int32 InMaxItemSlots);
    bool CanFitItemOnServer(const FProximaInventoryItem& Item) const;
    int32 GetMaxItemSlots() const { return MaxItemSlots; }
    FGuid GetContainerId() const { return ContainerId; }
    FGuid GetRaidInstanceId() const { return RaidInstanceId; }
    bool CanParticipantAccess(const AActor* Participant) const;
    bool IsLootClaimOnly() const { return bLootClaimOnly; }

    // Server-only content revision: incremented once per successful content mutation (AddItem, transfer
    // source/destination, ammo commit). Starts at 0, never replicated, never changed by failed operations.
    // When it would exceed MAX_uint64 the container refuses further mutations instead of wrapping.
    uint64 GetContentRevision() const { return ContentRevision; }
    FProximaContainerContentChanged& OnContentChanged() { return ContentChanged; }

    UPROPERTY(EditDefaultsOnly, Category="Inventory|Access")
    bool bAllowParticipantAccess = false;

    UPROPERTY(Replicated, EditDefaultsOnly, BlueprintReadOnly, Category="Inventory|Capacity", meta=(ClampMin="1", ClampMax="100"))
    int32 MaxItemSlots = 20;

protected:
    UPROPERTY(Replicated, BlueprintReadOnly, Category="Inventory")
    FGuid ContainerId;

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Inventory")
    FGuid RaidInstanceId;

    UPROPERTY(ReplicatedUsing=OnRep_Items, BlueprintReadOnly, Category="Inventory")
    TArray<FProximaInventoryItem> Items;

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Inventory")
    int64 StateVersion = 0;

    UPROPERTY()
    TObjectPtr<AActor> ContainerOwner;

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    friend class UProximaInventoryComponent;
    friend class AProximaLootSource;
    friend struct FProximaInventoryNotificationBatch;
    friend struct FProximaInventoryTestAccess;

    bool CanMutateContent() const { return ContentRevision < MAX_uint64; }
    void MarkContentMutated() { ++ContentRevision; }
    void PublishContentChanged();
    uint64 ContentRevision = 0;
    uint64 LastPublishedRevision = 0;
    bool bPublishingContentChange = false;
    bool bContentListenersClosed = false;
    FProximaContainerContentChanged ContentChanged;

    bool MarkLootClaimOnly();
    bool BeginLootClaim(AActor* Participant);
    void EndLootClaim();
    bool bLootClaimOnly = false;
    TWeakObjectPtr<AActor> LootClaimant;

    UFUNCTION()
    void OnRep_Items();
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FProximaInventoryTransferResolved, FGuid, OperationId, bool, bAccepted, FName, Reason, int64, StateVersion);

UCLASS(ClassGroup=(Inventory), BlueprintType, Blueprintable, meta=(BlueprintSpawnableComponent))
class PROXIMA_API UProximaInventoryComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UProximaInventoryComponent();

    bool InitializeInventory(const FGuid& InRaidInstanceId);
    bool IsInitialized() const { return RaidInstanceId.IsValid(); }
    FGuid GetRaidInstanceId() const { return RaidInstanceId; }
    void SetTransferValidator(FProximaInventoryTransferValidator Validator);
    bool RegisterContainer(UProximaInventoryContainerComponent* Container);
    bool ReserveAmmo(FName DefinitionId, int32 RequestedQuantity, const FGuid& OperationId, int32& OutReservedQuantity);
    bool CommitAmmoReservation(const FGuid& OperationId, int32& OutCommittedQuantity);
    bool ReleaseAmmoReservation(const FGuid& OperationId);
    bool GetNextTransferSequenceOnServer(int64& OutSequence) const;

    // Server-only. Designates the participant-owned container that receives taken items.
    // Fails closed (keeping any previous assignment) unless the inventory is initialized and the
    // container is same-raid, owned by this inventory's owner, and not loot-claim-only.
    // Registers the container as a side effect. Reassignment to another eligible container is allowed.
    bool AssignPrimaryDestination(UProximaInventoryContainerComponent* Container);
    // Server-only. Re-validates the assigned destination; if it is no longer eligible the assignment
    // (and its replicated hint) is cleared. Ownership/eligibility loss is not observed by events, so this runs
    // lazily on resolve, assign and transfer; the owner hint can be stale until then.
    bool ResolvePrimaryDestinationOnServer(FGuid& OutContainerId);
    void RevalidatePrimaryDestinationOnServer();
    // Owner-only hint for UI display only: it can be stale and never authorizes anything; the server revalidates on every use.
    FGuid GetPrimaryDestinationId() const { return PrimaryDestinationContainerId; }

    // Server game-thread only. The bound validator must enforce raid membership,
    // eligibility, item/schema and global instance policy, and destination capacity;
    // an unbound validator denies. Validators must be synchronous and side-effect-free.
    // Shares operation IDs and sequences with ServerTransferItem and sends no RPC.
    bool TransferItemOnServer(const FGuid& SourceContainerId, const FGuid& DestinationContainerId,
        const FGuid& ItemInstanceId, const FGuid& OperationId, int64 RequestSequence,
        FName& OutReason, int64& OutStateVersion,
        FProximaInventoryTransferValidator PreCommitValidator = FProximaInventoryTransferValidator());

    UFUNCTION(Server, Reliable)
    void ServerTransferItem(FGuid SourceContainerId, FGuid DestinationContainerId, FGuid ItemInstanceId, FGuid OperationId, int64 RequestSequence);

    UPROPERTY(BlueprintAssignable, Category="Inventory")
    FProximaInventoryTransferResolved OnTransferResolved;

private:
    enum class EReservationState : uint8
    {
        Reserved,
        Committed,
        Released
    };

    struct FAmmoReservation
    {
        FName DefinitionId;
        int32 Quantity = 0;
        EReservationState State = EReservationState::Reserved;
    };

    struct FTransferRecord
    {
        FGuid SourceContainerId;
        FGuid DestinationContainerId;
        FGuid ItemInstanceId;
        int64 RequestSequence = 0;
        int64 StateVersion = 0;
        FName Reason;
        bool bAccepted = false;
    };

    UPROPERTY()
    TArray<TObjectPtr<UProximaInventoryContainerComponent>> Containers;

    TMap<FGuid, FAmmoReservation> AmmoReservations;
    TMap<FGuid, FTransferRecord> TransferOperations;
    friend struct FProximaInventoryNotificationBatch;
    // Shared with open batches so held notifications survive this component being destroyed before the outermost batch ends.
    TSharedPtr<FProximaInventoryNotificationState> NotificationState;
    void PublishOrDefer(UProximaInventoryContainerComponent* Container);
    TSharedRef<FProximaInventoryNotificationState> BeginNotificationBatch();
    FGuid RaidInstanceId;
    UPROPERTY(Replicated)
    FGuid PrimaryDestinationContainerId;
    bool IsEligiblePrimaryDestination(const UProximaInventoryContainerComponent* Container) const;
    bool IsRegisterableContainer(const UProximaInventoryContainerComponent* Container) const;
    FProximaInventoryTransferValidator TransferValidator;
    int64 LastTransferSequence = -1;
    bool bTransferInProgress = false;

    UProximaInventoryContainerComponent* FindContainer(const FGuid& Id) const;
    void NotifyTransferResolved(FGuid OperationId, bool bAccepted, FName Reason, int64 StateVersion);

    UFUNCTION(Client, Reliable)
    void ClientTransferResolved(FGuid OperationId, bool bAccepted, FName Reason, int64 StateVersion);
    int32 GetUnreservedAmmo(FName DefinitionId) const;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

// Defers container content notifications from ammo commits until the scope ends, so a caller can finish
// its own state transition before listeners run. Server game-thread only; nests; safe if the inventory dies.
struct PROXIMA_API FProximaInventoryNotificationBatch
{
    explicit FProximaInventoryNotificationBatch(UProximaInventoryComponent* InInventory);
    ~FProximaInventoryNotificationBatch();
    FProximaInventoryNotificationBatch(const FProximaInventoryNotificationBatch&) = delete;
    FProximaInventoryNotificationBatch& operator=(const FProximaInventoryNotificationBatch&) = delete;

    // Ends the scope early and publishes held notifications. Idempotent; the destructor then does nothing.
    void Flush();

private:
    TSharedPtr<FProximaInventoryNotificationState> State;
};


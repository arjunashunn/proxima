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
    FGuid GetContainerId() const { return ContainerId; }
    FGuid GetRaidInstanceId() const { return RaidInstanceId; }
    bool CanParticipantAccess(const AActor* Participant) const;
    bool IsLootClaimOnly() const { return bLootClaimOnly; }

    UPROPERTY(EditDefaultsOnly, Category="Inventory|Access")
    bool bAllowParticipantAccess = false;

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

private:
    friend class UProximaInventoryComponent;
    friend class AProximaLootSource;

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


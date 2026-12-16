#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Core/ProximaTypes.h"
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
class UProximaWeaponComponent;
namespace ProximaWeaponAmmoAuthority { struct FSnapshot; }

enum class EProximaInventoryAmmoProjectionPhase : uint8
{
    Unavailable,
    Prepared,
    Applied,
    RolledBack
};

// Server-local point-in-time pair, not a replicated object or a service receipt.
struct PROXIMA_API FProximaInventoryJointAmmoView
{
    FGuid OperationId;
    FGuid RaidInstanceId;
    FString ParticipantId;
    FGuid WeaponInstanceId;
    int32 LoadedRounds = 0;
    int64 MagazineRevision = 0;
    int64 LeaseEpoch = 0;
    int64 CustodyRevision = 0;
    FString SnapshotDigest;
    TArray<FProximaInventoryItem> Items;
};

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

enum class EProximaInventoryDurableTransferStatus : uint8
{
	Committed,
	RetryableFailure,
	Rejected
};

enum class EProximaInventoryDurableTransferRequestResult : uint8
{
	Rejected,
	Queued,
	CommittedReplay
};

struct FProximaInventoryDurableTransferRequest
{
	int32 SchemaVersion = 1;
	FGuid OperationId;
	FGuid LootCustodyId;
	uint64 ExpectedCustodyRevision = 0;
	FGuid RaidInstanceId;
	FGuid SourceContainerId;
	FGuid DestinationContainerId;
	FProximaParticipantId ParticipantId;
	// Server-local object for trusted adapter checks only; never serialize it into the service request.
	AActor* Participant = nullptr;
	FProximaInventoryItem Item;
};

struct FProximaInventoryDurableTransferReceipt
{
	FGuid OperationId;
	FGuid LootCustodyId;
	uint64 CommittedCustodyRevision = 0;
	FGuid SourceContainerId;
	FGuid DestinationContainerId;
	FProximaInventoryItem Item;
	bool bReplayed = false;
};

// Server-local notification emitted only after the committed receipt has been applied or
// the exact item is verified in the participant's authoritative destination. Never replicated.
DECLARE_MULTICAST_DELEGATE_TwoParams(FProximaInventoryDurableLootTransferApplied,
	const FProximaInventoryDurableTransferRequest&, const FProximaInventoryDurableTransferReceipt&);
// Server-local hint only; the listener must recover and verify the journal/service outcome.
DECLARE_MULTICAST_DELEGATE_TwoParams(FProximaInventoryLootRecoveryNeeded, FGuid, FGuid);

DECLARE_DELEGATE_TwoParams(FProximaInventoryDurableTransferCompletion,
	EProximaInventoryDurableTransferStatus, const FProximaInventoryDurableTransferReceipt&);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaInventoryDurableTransferCommitter,
	const FProximaInventoryDurableTransferRequest&, FProximaInventoryDurableTransferCompletion);
DECLARE_DELEGATE_RetVal_TwoParams(EProximaInventoryDurableTransferStatus,
	FProximaInventoryDurableTransferReceiptVerifier, const FProximaInventoryDurableTransferRequest&,
	FProximaInventoryDurableTransferReceipt&);
DECLARE_DELEGATE_ThreeParams(FProximaInventoryDurableTransferCompletionHandler,
	EProximaInventoryDurableTransferStatus, const FProximaInventoryDurableTransferReceipt&, FName);

// Server-local proposal; the service and coordinator must authenticate every field.
struct PROXIMA_API FProximaInventoryMedicalOperation
{
    FGuid ActionId;
    FGuid ReservationId;
    FString RaidId;
    FGuid RaidInstanceId;
    FString ParticipantId;
    FString AccountId;
    FString CharacterId;
    FGuid ItemInstanceId;
    FName ItemDefinitionId;
    FName EffectDefinitionId;
    FName EffectVersion;
    float HealthRecovery = 0.0f;
    float DurationSeconds = 0.0f;
    int32 ExpectedItemQuantity = 0;
    int64 LeaseEpoch = 0;
    int64 ExpectedCustodyRevision = 0;
    FString BeforeSnapshotDigest;

    bool operator==(const FProximaInventoryMedicalOperation& Other) const;
};

struct PROXIMA_API FProximaInventoryMedicalReceipt
{
    FProximaInventoryMedicalOperation Operation;
    FGuid ReceiptId;
    int64 CommittedCustodyRevision = 0;
    int32 RemainingItemQuantity = 0;
    FString PayloadDigest;
    FString AfterSnapshotDigest;

    bool operator==(const FProximaInventoryMedicalReceipt& Other) const;
};

// Must independently authenticate an immutable durable receipt, full operation, current lease,
// exact request and complete service postimage; never a client-supplied boolean.
DECLARE_DELEGATE_RetVal_TwoParams(bool, FProximaInventoryMedicalReceiptVerifier,
    const FProximaInventoryMedicalReceipt&, const TArray<uint8>&);

// Kept on the participant actor independently of the inventory component while a local fence is held.
UCLASS(NotBlueprintable, Transient)
class PROXIMA_API UProximaInventoryFenceGuardComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    bool HasActiveFence() const { return OperationId.IsValid(); }
private:
    friend class UProximaInventoryComponent;
    FGuid OperationId;
    bool bSubmitted = false;
    TArray<uint8> BoundRequestBytes;
};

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

    UPROPERTY(Replicated, BlueprintReadOnly, Category="Inventory")
    int64 StateVersion = 0;

    UPROPERTY()
    TObjectPtr<AActor> ContainerOwner;

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    friend class UProximaInventoryComponent;
    friend class AProximaLootSource;
    friend class FProximaNpcCorpseLootIntegrationTest;
    friend struct FProximaInventoryNotificationBatch;
    friend struct FProximaInventoryTestAccess;

    UPROPERTY(ReplicatedUsing=OnRep_Items, BlueprintReadOnly, Category="Inventory", meta=(AllowPrivateAccess="true"))
    TArray<FProximaInventoryItem> Items;

    bool IsContentMutationFenced() const;
    bool CanMutateContent() const;
    void MarkContentMutated() { ++ContentRevision; }
    FGuid MutationFenceId;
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
    // Bound once by trusted raid admission; never replicated or populated from an RPC.
    bool SetAuthenticatedParticipantIdOnServer(const FProximaParticipantId& ParticipantId);
    // The provider must complete asynchronously after a committed service receipt; an unbound provider denies durable loot.
    bool SetDurableTransferCommitterOnServer(FProximaInventoryDurableTransferCommitter Committer);
    bool HasDurableTransferCommitterOnServer() const;
    FProximaInventoryDurableLootTransferApplied& OnDurableLootTransferApplied() { return DurableLootTransferApplied; }
    FProximaInventoryLootRecoveryNeeded& OnLootRecoveryNeeded() { return LootRecoveryNeeded; }
    void NotifyLootSourceUnavailableOnServer(const FGuid& OperationId, const FGuid& ItemId);
    // Enumerate server-owned pending IDs after possession changes; these are hints, not receipts or grants.
    void GetPendingLootRecoveryOperationsOnServer(TArray<TPair<FGuid, FGuid>>& OutOperations) const;
    // Capture before the service request. The caller must validate the current admitted participant,
    // exact journal request and receipt, catalog, and complete current carried snapshot.
    bool CaptureLootRecoveryDestinationOnServer(FGuid& OutDestinationId, uint64& OutContentRevision) const;
    bool ReconcileLootFromCurrentSnapshotOnServer(const FProximaInventoryDurableTransferRequest& Request,
        const FProximaInventoryDurableTransferReceipt& Receipt, const TArray<FProximaInventoryItem>& CurrentItems,
        uint64 ExpectedDestinationRevision, FName& OutReason);
    bool IsInitialized() const { return RaidInstanceId.IsValid(); }
    FGuid GetRaidInstanceId() const { return RaidInstanceId; }
    void SetTransferValidator(FProximaInventoryTransferValidator Validator);
    bool RegisterContainer(UProximaInventoryContainerComponent* Container);
    // Point-in-time server snapshot only; caller must separately freeze and durably settle custody.
    bool GatherAllCarriedItemsOnServer(TArray<FProximaInventoryItem>& OutItems, FName& OutReason) const;
    // Local fence only. Exact retries return the immutable original preimage even after projection.
    // Mark submitted before dispatch; submitted fences cannot be locally cancelled.
    // A durable journal, service epoch and verified terminal reconciliation are still required.
    bool BeginInventoryMutationFenceOnServer(const FGuid& OperationId, TArray<FProximaInventoryItem>& OutPreimage, FName& OutReason);
    // Opaque exact bytes, not proof of identity, preimage correctness, journaling or service submission.
    bool BindInventoryMutationFenceRequestOnServer(const FGuid& OperationId, const TArray<uint8>& ExactRequestBytes);
    bool CopyInventoryMutationFenceRequestOnServer(const FGuid& OperationId, TArray<uint8>& OutRequestBytes) const;
    bool MarkInventoryMutationFenceSubmittedOnServer(const FGuid& OperationId);
    bool CancelUnsubmittedInventoryMutationFenceOnServer(const FGuid& OperationId);
    // A recovery hint, not a durable journal or evidence of any service outcome. After projection,
    // bOutPreimageIntact checks the latest local checkpoint, not equality with the original preimage.
    bool InspectInventoryMutationFenceOnServer(FGuid& OutOperationId, bool& bOutSubmitted, bool& bOutPreimageIntact) const;
    bool HasInventoryMutationFenceOnServer() const { return InventoryFenceOperationId.IsValid(); }
    // See Inventory/README.md: these methods mutate only inventory, never the weapon or service.
    bool PrepareAmmoProjectionOnServer(const FGuid& OperationId,
        const ProximaWeaponAmmoAuthority::FSnapshot& Before,
        const ProximaWeaponAmmoAuthority::FSnapshot& After,
        const FGuid& WeaponInstanceId, FName& OutReason);
    bool CommitAmmoProjectionOnServer(const FGuid& OperationId, FName& OutReason);
    bool RollbackAmmoProjectionOnServer(const FGuid& OperationId, FName& OutReason);
    // Point-in-time local postimage only, not service verification or joint weapon proof.
    bool CopyAppliedAmmoProjectionItemsOnServer(const FGuid& OperationId,
        TArray<FProximaInventoryItem>& OutItems, FName& OutReason) const;
    // Both are local hints only. Neither authenticates service state, provides durable recovery,
    // or fences other readers or replication.
    bool InspectAmmoProjectionPhaseOnServer(const FGuid& OperationId,
        EProximaInventoryAmmoProjectionPhase& OutPhase, FName& OutReason) const;
    bool ReadCoherentAmmoProjectionOnServer(const FGuid& OperationId,
        const ProximaWeaponAmmoAuthority::FSnapshot& ExpectedSnapshot,
        const UProximaWeaponComponent* Weapon, FProximaInventoryJointAmmoView& OutView, FName& OutReason) const;
    // Server-only local fence/projection; see README for mandatory durable authority and recovery.
    bool SetMedicalReceiptVerifierOnServer(FProximaInventoryMedicalReceiptVerifier Verifier);
    bool ReserveMedicalItemOnServer(const FProximaInventoryMedicalOperation& Operation, FName& OutReason);
    bool IsMedicalReservationCurrentOnServer(const FProximaInventoryMedicalOperation& Operation) const;
    bool MarkMedicalConsumptionSubmittedOnServer(const FProximaInventoryMedicalOperation& Operation,
        const TArray<uint8>& ExactRequestBytes, FName& OutReason);
    bool CancelUnsubmittedMedicalReservationOnServer(const FProximaInventoryMedicalOperation& Operation, FName& OutReason);
    bool ApplyMedicalConsumptionReceiptOnServer(const FProximaInventoryMedicalReceipt& Receipt, FName& OutReason);
    bool IsMedicalConsumptionReceiptCurrentOnServer(const FProximaInventoryMedicalReceipt& Receipt);
    // Actor-level gate also observes orphaned process-local records. It does not survive actor replacement or restart.
    // Invalid/non-authoritative callers fail closed.
    static bool IsActorInventoryMutationFencedOnServer(const AActor* Actor);
    bool ReserveAmmo(FName DefinitionId, int32 RequestedQuantity, const FGuid& OperationId, int32& OutReservedQuantity);
    // Legacy local-only mutation: unavailable once participant custody is bound. Never use as a durable reload.
    bool CommitAmmoReservation(const FGuid& OperationId, int32& OutCommittedQuantity);
    // Server-authoritative commit for verified local/admitted raid weapon reload.
    bool CommitVerifiedAmmoReservationOnServer(const FGuid& OperationId, int32& OutCommittedQuantity);
    // Server-authoritative consumption for verified in-raid consumable use (e.g. medical seal patches).
    bool ConsumeVerifiedItemQuantityOnServer(FName DefinitionId, int32 RequestedQuantity, int32& OutConsumedQuantity);
    // Read-only count of an item definition across registered accessible containers.
    int32 GetAccessibleItemQuantity(FName DefinitionId) const;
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
    // Shares operation IDs and sequences with ServerTransferItem and sends no RPC. Durable custody claims
    // use RequestDurableTransferOnServer so no local item is granted before service confirmation.
    bool TransferItemOnServer(const FGuid& SourceContainerId, const FGuid& DestinationContainerId,
        const FGuid& ItemInstanceId, const FGuid& OperationId, int64 RequestSequence,
        FName& OutReason, int64& OutStateVersion,
        FProximaInventoryTransferValidator PreCommitValidator = FProximaInventoryTransferValidator(),
        FProximaInventoryDurableTransferReceiptVerifier ReceiptVerifier = FProximaInventoryDurableTransferReceiptVerifier(),
        FGuid LootCustodyId = FGuid(), uint64 ExpectedCustodyRevision = 0,
        FProximaInventoryDurableTransferReceipt* OutDurableReceipt = nullptr,
        bool bServiceAlreadyCommitted = false);
    // Starts a service-authoritative loot claim. Queued means pending, not accepted; success notifications
    // occur only after the committed receipt is verified and the local mutation succeeds. Retryable failures
    // retain the same operation payload and sequence without publishing a terminal result.
    EProximaInventoryDurableTransferRequestResult RequestDurableTransferOnServer(
        const FGuid& SourceContainerId, const FGuid& DestinationContainerId,
        const FGuid& ItemInstanceId, const FGuid& OperationId, int64 RequestSequence,
        const FGuid& LootCustodyId, uint64 ExpectedCustodyRevision,
        FProximaInventoryTransferValidator PreflightValidator,
        FProximaInventoryTransferValidator CommitValidator,
        FProximaInventoryDurableTransferCompletionHandler CompletionHandler,
        FName& OutReason, int64& OutStateVersion);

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
        int32 RequestedQuantity = 0;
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
        bool bRetryable = false;
        FGuid LootCustodyId;
        uint64 ExpectedCustodyRevision = 0;
        FProximaInventoryDurableTransferReceipt DurableReceipt;
    };

    struct FPendingDurableTransfer
    {
        FProximaInventoryDurableTransferRequest Request;
        int64 RequestSequence = 0;
        int64 StateVersion = 0;
        FProximaInventoryTransferValidator PreflightValidator;
        FProximaInventoryTransferValidator CommitValidator;
        FProximaInventoryDurableTransferCompletionHandler CompletionHandler;
        uint64 AttemptGeneration = 0;
        bool bInFlight = false;
    };

    struct FFencedContainerPreimage
    {
        TWeakObjectPtr<UProximaInventoryContainerComponent> Container;
        FGuid ContainerId;
        uint64 Revision = 0;
        int64 StateVersion = 0;
        int32 Capacity = 0;
        bool bAllowParticipantAccess = false;
        TArray<FProximaInventoryItem> Items;
    };

    UPROPERTY()
    TArray<TObjectPtr<UProximaInventoryContainerComponent>> Containers;

    // Containers is append-only. Preserve the registration classification if a loot source is destroyed.
    TSet<int32> LootContainerIndexes;
    FGuid InventoryFenceOperationId;
    bool bInventoryFenceSubmitted = false;
    TWeakObjectPtr<UProximaInventoryFenceGuardComponent> InventoryFenceGuard;
    TWeakObjectPtr<AActor> InventoryFenceOwner;
    FGuid InventoryFenceRaidId;
    FGuid InventoryFenceDestinationId;
    FString InventoryFenceParticipantId;
    TArray<FFencedContainerPreimage> InventoryFencePreimages;
    TArray<FProximaInventoryItem> InventoryFenceOriginalItems;
    enum class EAmmoProjectionState : uint8 { None, Prepared, Applied, RolledBack };
    EAmmoProjectionState AmmoProjectionState = EAmmoProjectionState::None;
    TSharedPtr<bool> AmmoProjectionTransition;
    TArray<TArray<FProximaInventoryItem>> AmmoProjectionOriginalItems;
    TArray<TArray<FProximaInventoryItem>> AmmoProjectionTargetItems;
    TSharedPtr<ProximaWeaponAmmoAuthority::FSnapshot> AmmoProjectionBeforeSnapshot;
    TSharedPtr<ProximaWeaponAmmoAuthority::FSnapshot> AmmoProjectionAfterSnapshot;
    FGuid AmmoProjectionWeaponId;
    bool ApplyAmmoProjectionItemsOnServer(const TArray<TArray<FProximaInventoryItem>>& Items,
        bool bReserveRollbackRevision, FName& OutReason);
    enum class EMedicalReservationState : uint8 { None, Reserved, Submitted, Applied, Cancelled };
    EMedicalReservationState MedicalReservationState = EMedicalReservationState::None;
    FProximaInventoryMedicalOperation MedicalOperation;
    FProximaInventoryMedicalReceipt MedicalReceipt;
    FProximaInventoryMedicalReceiptVerifier MedicalReceiptVerifier;
    TSharedPtr<bool> MedicalTransition;
    TSet<FGuid> UsedMedicalActionIds;
    TSet<FGuid> UsedMedicalReservationIds;
    TSet<FGuid> CancelledInventoryFenceOperations;
    bool HasUnregisteredOwnedContainers() const;
    bool IsInventoryFencePreimageIntact() const;
    TMap<FGuid, FAmmoReservation> AmmoReservations;
    TMap<FGuid, FTransferRecord> TransferOperations;
    TMap<FGuid, FTransferRecord> RetryableTransferOperations;
    TMap<FGuid, FPendingDurableTransfer> PendingDurableTransfers;
    friend struct FProximaInventoryNotificationBatch;
    friend struct FProximaInventoryTestAccess;
    // Shared with open batches so held notifications survive this component being destroyed before the outermost batch ends.
    TSharedPtr<FProximaInventoryNotificationState> NotificationState;
    void PublishOrDefer(UProximaInventoryContainerComponent* Container);
    TSharedRef<FProximaInventoryNotificationState> BeginNotificationBatch();
    FGuid RaidInstanceId;
    FProximaParticipantId AuthenticatedParticipantId;
    FProximaInventoryDurableTransferCommitter DurableTransferCommitter;
    FProximaInventoryDurableLootTransferApplied DurableLootTransferApplied;
    FProximaInventoryLootRecoveryNeeded LootRecoveryNeeded;
    UPROPERTY(Replicated)
    FGuid PrimaryDestinationContainerId;
    bool IsEligiblePrimaryDestination(const UProximaInventoryContainerComponent* Container) const;
    bool IsRegisterableContainer(const UProximaInventoryContainerComponent* Container) const;
    FProximaInventoryTransferValidator TransferValidator;
    int64 LastTransferSequence = -1;
    bool bTransferInProgress = false;

    UProximaInventoryContainerComponent* FindContainer(const FGuid& Id) const;
    void NotifyTransferResolved(FGuid OperationId, bool bAccepted, FName Reason, int64 StateVersion);
    bool ApplyCommittedLootTransferOnServer(const FPendingDurableTransfer& Pending,
        const FProximaInventoryDurableTransferReceipt& Receipt);
    void HandleDurableTransferCompletionOnServer(FGuid OperationId, uint64 AttemptGeneration, EProximaInventoryDurableTransferStatus Status,
        const FProximaInventoryDurableTransferReceipt& Receipt);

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


#include "ProximaInventoryComponent.h"
#include "Async/Async.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

namespace
{
    struct FActorInventoryFenceRecord
    {
        FGuid OperationId;
        bool bSubmitted = false;
        TArray<uint8> BoundRequestBytes;
    };

    // Survives component destruction while this actor lives; not a restart or possession journal.
    TMap<TWeakObjectPtr<AActor>, FActorInventoryFenceRecord> ActorInventoryFences;

    FActorInventoryFenceRecord* FindActorInventoryFence(const AActor* Actor)
    {
        return IsValid(Actor) ? ActorInventoryFences.Find(TWeakObjectPtr<AActor>(const_cast<AActor*>(Actor))) : nullptr;
    }

    bool HasOwnedInventoryFence(const AActor* Actor)
    {
        if (!IsValid(Actor))
        {
            return false;
        }
        if (const FActorInventoryFenceRecord* Record = FindActorInventoryFence(Actor))
        {
            if (Record->OperationId.IsValid())
            {
                return true;
            }
        }
        TArray<UProximaInventoryFenceGuardComponent*> Guards;
        Actor->GetComponents<UProximaInventoryFenceGuardComponent>(Guards);
        for (const UProximaInventoryFenceGuardComponent* Guard : Guards)
        {
            if (IsValid(Guard) && Guard->HasActiveFence())
            {
                return true;
            }
        }
        TArray<UProximaInventoryComponent*> Inventories;
        Actor->GetComponents<UProximaInventoryComponent>(Inventories);
        for (const UProximaInventoryComponent* Inventory : Inventories)
        {
            if (IsValid(Inventory) && Inventory->HasInventoryMutationFenceOnServer())
            {
                return true;
            }
        }
        return false;
    }

	bool AreProximaInventoryItemsEqual(const FProximaInventoryItem& Left, const FProximaInventoryItem& Right)
	{
		return Left.InstanceId == Right.InstanceId && Left.DefinitionId == Right.DefinitionId &&
			Left.Quantity == Right.Quantity && Left.RaidInstanceId == Right.RaidInstanceId &&
			Left.ProvenanceSource == Right.ProvenanceSource && Left.TransferHistory == Right.TransferHistory;
	}
}

UProximaInventoryContainerComponent::UProximaInventoryContainerComponent()
{
    SetIsReplicatedByDefault(true);
}

bool UProximaInventoryContainerComponent::InitializeContainer(const FGuid& InContainerId, const FGuid& InRaidInstanceId, AActor* InContainerOwner)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || !InContainerId.IsValid() || !InRaidInstanceId.IsValid() ||
        !IsValid(InContainerOwner) || ContainerId.IsValid() || MutationFenceId.IsValid() ||
        HasOwnedInventoryFence(GetOwner()) || HasOwnedInventoryFence(InContainerOwner))
    {
        return false;
    }

    ContainerId = InContainerId;
    RaidInstanceId = InRaidInstanceId;
    ContainerOwner = InContainerOwner;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaInventoryContainerComponent::SetMaxItemSlotsOnServer(const int32 InMaxItemSlots)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || ContainerId.IsValid() ||
        InMaxItemSlots < 1 || InMaxItemSlots > 100 || MutationFenceId.IsValid() || HasOwnedInventoryFence(GetOwner()))
    {
        return false;
    }
    MaxItemSlots = InMaxItemSlots;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaInventoryContainerComponent::IsContentMutationFenced() const
{
    return MutationFenceId.IsValid() || HasOwnedInventoryFence(GetOwner()) || HasOwnedInventoryFence(ContainerOwner);
}

bool UProximaInventoryContainerComponent::CanMutateContent() const
{
    return IsInGameThread() && ContentRevision < MAX_uint64 && !IsContentMutationFenced();
}

bool UProximaInventoryContainerComponent::CanFitItemOnServer(const FProximaInventoryItem& Item) const
{
    return IsInGameThread() && GetOwner() && GetOwner()->HasAuthority() && Item.InstanceId.IsValid() && !Item.DefinitionId.IsNone() &&
        Item.Quantity > 0 && Item.RaidInstanceId.IsValid() && Item.RaidInstanceId == RaidInstanceId &&
        MaxItemSlots > 0 && Items.Num() < MaxItemSlots &&
        !Items.ContainsByPredicate([&Item](const FProximaInventoryItem& Existing) { return Existing.InstanceId == Item.InstanceId; });
}

bool UProximaInventoryContainerComponent::AddItem(const FProximaInventoryItem& Item)
{
    if (!CanFitItemOnServer(Item) || !CanMutateContent())
    {
        return false;
    }

    Items.Add(Item);
    ++StateVersion;
    MarkContentMutated();
    GetOwner()->ForceNetUpdate();
    PublishContentChanged();
    return true;
}

void UProximaInventoryContainerComponent::PublishContentChanged()
{
    if (bPublishingContentChange || bContentListenersClosed)
    {
        return;
    }
    {
        TGuardValue<bool> Guard(bPublishingContentChange, true);
        while (!bContentListenersClosed && LastPublishedRevision < ContentRevision && IsValid(this))
        {
            LastPublishedRevision = ContentRevision;
            ContentChanged.Broadcast(this, LastPublishedRevision);
        }
    }
    if (bContentListenersClosed)
    {
        ContentChanged.Clear();
    }
}

void UProximaInventoryContainerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    bContentListenersClosed = true;
    // A running listener may be what triggered this; its owner clears the delegate once the broadcast returns.
    if (!bPublishingContentChange)
    {
        ContentChanged.Clear();
    }
    Super::EndPlay(EndPlayReason);
}

bool UProximaInventoryContainerComponent::CanParticipantAccess(const AActor* Participant) const
{
    if (bLootClaimOnly)
    {
        return IsValid(Participant) && LootClaimant.Get() == Participant;
    }
    return IsValid(Participant) && (ContainerOwner == Participant || bAllowParticipantAccess);
}

bool UProximaInventoryContainerComponent::MarkLootClaimOnly()
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || ContainerId.IsValid() || bLootClaimOnly)
    {
        return false;
    }
    bLootClaimOnly = true;
    return true;
}

bool UProximaInventoryContainerComponent::BeginLootClaim(AActor* Participant)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !bLootClaimOnly || !IsValid(Participant) || LootClaimant.IsValid())
    {
        return false;
    }
    LootClaimant = Participant;
    return true;
}

void UProximaInventoryContainerComponent::EndLootClaim()
{
    LootClaimant.Reset();
}

void UProximaInventoryContainerComponent::OnRep_Items()
{
}

void UProximaInventoryContainerComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UProximaInventoryContainerComponent, ContainerId, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaInventoryContainerComponent, RaidInstanceId, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaInventoryContainerComponent, Items, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaInventoryContainerComponent, StateVersion, COND_OwnerOnly);
    DOREPLIFETIME_CONDITION(UProximaInventoryContainerComponent, MaxItemSlots, COND_OwnerOnly);
}

UProximaInventoryComponent::UProximaInventoryComponent()
{
    SetIsReplicatedByDefault(true);
}

bool UProximaInventoryComponent::IsActorInventoryMutationFencedOnServer(const AActor* Actor)
{
    return !IsInGameThread() || !IsValid(Actor) || !Actor->HasAuthority() || HasOwnedInventoryFence(Actor);
}

bool UProximaInventoryComponent::InitializeInventory(const FGuid& InRaidInstanceId)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()) ||
        !InRaidInstanceId.IsValid() || RaidInstanceId.IsValid())
    {
        return false;
    }
    RaidInstanceId = InRaidInstanceId;
    return true;
}

bool UProximaInventoryComponent::SetAuthenticatedParticipantIdOnServer(const FProximaParticipantId& ParticipantId)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()) ||
        !RaidInstanceId.IsValid() || !ParticipantId.IsValid())
    {
        return false;
    }
    if (AuthenticatedParticipantId.IsValid())
    {
        return AuthenticatedParticipantId.Value == ParticipantId.Value;
    }
    // A prior local-only debit cannot be represented in durable participant custody.
    for (const TPair<FGuid, FAmmoReservation>& Reservation : AmmoReservations)
    {
        if (Reservation.Value.State == EReservationState::Committed)
        {
            return false;
        }
    }
    AuthenticatedParticipantId = ParticipantId;
    return true;
}

bool UProximaInventoryComponent::SetDurableTransferCommitterOnServer(FProximaInventoryDurableTransferCommitter Committer)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()) ||
        !RaidInstanceId.IsValid() || bTransferInProgress)
    {
        return false;
    }
    DurableTransferCommitter = MoveTemp(Committer);
    return true;
}

bool UProximaInventoryComponent::HasDurableTransferCommitterOnServer() const
{
    return GetOwner() && GetOwner()->HasAuthority() && DurableTransferCommitter.IsBound();
}

void UProximaInventoryComponent::SetTransferValidator(FProximaInventoryTransferValidator Validator)
{
    if (IsInGameThread() && GetOwner() && GetOwner()->HasAuthority() && !HasOwnedInventoryFence(GetOwner()))
    {
        TransferValidator = MoveTemp(Validator);
    }
}

bool UProximaInventoryComponent::RegisterContainer(UProximaInventoryContainerComponent* Container)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()) ||
        !RaidInstanceId.IsValid() || !IsValid(Container) ||
        !Container->GetContainerId().IsValid() || Container->GetRaidInstanceId() != RaidInstanceId || !Container->GetOwner())
    {
        return false;
    }

    for (const UProximaInventoryContainerComponent* Existing : Containers)
    {
        if (Existing != Container && IsValid(Existing) && Existing->GetContainerId() == Container->GetContainerId())
        {
            return false;
        }
    }
    if (!Containers.Contains(Container))
    {
        if (Container->IsLootClaimOnly())
        {
            LootContainerIndexes.Add(Containers.Num());
        }
        Containers.Add(Container);
    }
    return true;
}

bool UProximaInventoryComponent::HasUnregisteredOwnedContainers() const
{
    const AActor* Owner = GetOwner();
    UWorld* World = IsValid(Owner) ? Owner->GetWorld() : nullptr;
    if (!World)
    {
        return true;
    }
    for (TActorIterator<AActor> Actor(World); Actor; ++Actor)
    {
        TArray<UProximaInventoryContainerComponent*> Found;
        Actor->GetComponents<UProximaInventoryContainerComponent>(Found);
        for (const UProximaInventoryContainerComponent* Container : Found)
        {
            if (IsValid(Container) && Container->GetContainerId().IsValid() &&
                (Container->GetOwner() == Owner || Container->ContainerOwner == Owner) &&
                !Containers.Contains(Container))
            {
                return true;
            }
        }
    }
    return false;
}

bool UProximaInventoryComponent::GatherAllCarriedItemsOnServer(
    TArray<FProximaInventoryItem>& OutItems, FName& OutReason) const
{
    OutItems.Reset();
    OutReason = FName(TEXT("CarriedInventoryUnavailable"));
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
        !RaidInstanceId.IsValid() || !AuthenticatedParticipantId.IsValid() || bTransferInProgress ||
        HasOwnedInventoryFence(GetOwner()) || !PendingDurableTransfers.IsEmpty() ||
        !IsEligiblePrimaryDestination(FindContainer(PrimaryDestinationContainerId)))
    {
        return false;
    }
    for (const TPair<FGuid, FAmmoReservation>& Reservation : AmmoReservations)
    {
        if (Reservation.Value.State == EReservationState::Reserved)
        {
            OutReason = FName(TEXT("CarriedInventoryBusy"));
            return false;
        }
    }
    if (HasUnregisteredOwnedContainers())
    {
        return false;
    }

    TArray<FProximaInventoryItem> Items;
    TSet<FGuid> ItemIds;
    for (int32 Index = 0; Index < Containers.Num(); ++Index)
    {
        const UProximaInventoryContainerComponent* Container = Containers[Index];
        if (LootContainerIndexes.Contains(Index))
        {
            if (IsValid(Container) && !Container->IsLootClaimOnly())
            {
                return false;
            }
            continue;
        }
        if (!IsValid(Container) || !IsValid(Container->GetOwner()) || Container->IsLootClaimOnly() ||
            Container->GetOwner() != GetOwner() || Container->ContainerOwner != GetOwner() ||
            Container->GetRaidInstanceId() != RaidInstanceId || !Container->CanParticipantAccess(GetOwner()))
        {
            return false;
        }
        for (const FProximaInventoryItem& Item : Container->Items)
        {
            if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
                Item.RaidInstanceId != RaidInstanceId || Item.ProvenanceSource.IsNone() || ItemIds.Contains(Item.InstanceId))
            {
                OutReason = FName(TEXT("CarriedInventoryInvalid"));
                return false;
            }
            TSet<FGuid> History;
            for (const FGuid& OperationId : Item.TransferHistory)
            {
                if (!OperationId.IsValid() || History.Contains(OperationId))
                {
                    OutReason = FName(TEXT("CarriedInventoryInvalid"));
                    return false;
                }
                History.Add(OperationId);
            }
            ItemIds.Add(Item.InstanceId);
            Items.Add(Item);
        }
    }
    OutItems = MoveTemp(Items);
    OutReason = NAME_None;
    return true;
}

bool UProximaInventoryComponent::IsInventoryFencePreimageIntact() const
{
    const FActorInventoryFenceRecord* Record = FindActorInventoryFence(GetOwner());
    if (!InventoryFenceOperationId.IsValid() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
        !Record || Record->OperationId != InventoryFenceOperationId ||
        Record->bSubmitted != bInventoryFenceSubmitted ||
        !InventoryFenceGuard.IsValid() || InventoryFenceGuard->GetOwner() != GetOwner() ||
        InventoryFenceGuard->OperationId != InventoryFenceOperationId ||
        InventoryFenceGuard->bSubmitted != bInventoryFenceSubmitted ||
        Record->BoundRequestBytes != InventoryFenceGuard->BoundRequestBytes ||
        (bInventoryFenceSubmitted && InventoryFenceGuard->BoundRequestBytes.IsEmpty()) ||
        InventoryFenceOwner.Get() != GetOwner() || RaidInstanceId != InventoryFenceRaidId ||
        PrimaryDestinationContainerId != InventoryFenceDestinationId ||
        AuthenticatedParticipantId.Value != InventoryFenceParticipantId ||
        !IsEligiblePrimaryDestination(FindContainer(PrimaryDestinationContainerId)))
    {
        return false;
    }
    if (HasUnregisteredOwnedContainers())
    {
        return false;
    }
    for (const FFencedContainerPreimage& Saved : InventoryFencePreimages)
    {
        const UProximaInventoryContainerComponent* Container = Saved.Container.Get();
        if (!IsValid(Container) || !IsValid(Container->GetOwner()) || Container->GetOwner() != GetOwner() ||
            Container->ContainerOwner != GetOwner() || Container->GetRaidInstanceId() != RaidInstanceId ||
            Container->GetContainerId() != Saved.ContainerId || Container->MutationFenceId != InventoryFenceOperationId ||
            Container->GetContentRevision() != Saved.Revision || Container->StateVersion != Saved.StateVersion ||
            Container->MaxItemSlots != Saved.Capacity || Container->bAllowParticipantAccess != Saved.bAllowParticipantAccess ||
            !Containers.Contains(Container) ||
            Container->Items.Num() != Saved.Items.Num())
        {
            return false;
        }
        for (int32 Index = 0; Index < Saved.Items.Num(); ++Index)
        {
            if (!AreProximaInventoryItemsEqual(Container->Items[Index], Saved.Items[Index]))
            {
                return false;
            }
        }
    }
    return true;
}

bool UProximaInventoryComponent::BeginInventoryMutationFenceOnServer(
    const FGuid& OperationId, TArray<FProximaInventoryItem>& OutPreimage, FName& OutReason)
{
    OutPreimage.Reset();
    OutReason = FName(TEXT("InventoryFenceUnavailable"));
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() || !OperationId.IsValid())
    {
        return false;
    }
    if (InventoryFenceOperationId.IsValid())
    {
        if (InventoryFenceOperationId != OperationId || !IsInventoryFencePreimageIntact())
        {
            return false;
        }
        for (const FFencedContainerPreimage& Saved : InventoryFencePreimages)
        {
            OutPreimage.Append(Saved.Items);
        }
        OutReason = NAME_None;
        return true;
    }
    if (CancelledInventoryFenceOperations.Contains(OperationId) ||
        !GatherAllCarriedItemsOnServer(OutPreimage, OutReason))
    {
        OutPreimage.Reset();
        return false;
    }
    for (auto It = ActorInventoryFences.CreateIterator(); It; ++It)
    {
        if (!It.Key().IsValid())
        {
            It.RemoveCurrent();
        }
    }
    UProximaInventoryFenceGuardComponent* Guard = GetOwner()->FindComponentByClass<UProximaInventoryFenceGuardComponent>();
    if (!IsValid(Guard))
    {
        Guard = NewObject<UProximaInventoryFenceGuardComponent>(GetOwner());
        if (!IsValid(Guard))
        {
            OutPreimage.Reset();
            OutReason = FName(TEXT("InventoryFenceUnavailable"));
            return false;
        }
        GetOwner()->AddInstanceComponent(Guard);
        Guard->RegisterComponent();
        if (!IsValid(this) || !IsValid(Guard) || !GatherAllCarriedItemsOnServer(OutPreimage, OutReason))
        {
            OutPreimage.Reset();
            return false;
        }
    }
    TArray<UProximaInventoryComponent*> SiblingInventories;
    GetOwner()->GetComponents<UProximaInventoryComponent>(SiblingInventories);
    for (const UProximaInventoryComponent* Sibling : SiblingInventories)
    {
        if (IsValid(Sibling) && Sibling != this)
        {
            OutPreimage.Reset();
            OutReason = FName(TEXT("InventoryFenceUnavailable"));
            return false;
        }
    }

    TArray<FFencedContainerPreimage> SavedContainers;
    for (int32 Index = 0; Index < Containers.Num(); ++Index)
    {
        if (LootContainerIndexes.Contains(Index))
        {
            continue;
        }
        UProximaInventoryContainerComponent* Container = Containers[Index];
        if (!IsValid(Container) || !Container->CanMutateContent())
        {
            OutPreimage.Reset();
            OutReason = FName(TEXT("InventoryFenceUnavailable"));
            return false;
        }
        FFencedContainerPreimage& Saved = SavedContainers.AddDefaulted_GetRef();
        Saved.Container = Container;
        Saved.ContainerId = Container->GetContainerId();
        Saved.Revision = Container->GetContentRevision();
        Saved.StateVersion = Container->StateVersion;
        Saved.Capacity = Container->MaxItemSlots;
        Saved.bAllowParticipantAccess = Container->bAllowParticipantAccess;
        Saved.Items = Container->Items;
    }
    InventoryFenceOperationId = OperationId;
    InventoryFenceGuard = Guard;
    InventoryFenceOwner = GetOwner();
    InventoryFenceRaidId = RaidInstanceId;
    InventoryFenceDestinationId = PrimaryDestinationContainerId;
    InventoryFenceParticipantId = AuthenticatedParticipantId.Value;
    InventoryFencePreimages = MoveTemp(SavedContainers);
    bInventoryFenceSubmitted = false;
    FActorInventoryFenceRecord& Record = ActorInventoryFences.Add(TWeakObjectPtr<AActor>(GetOwner()));
    Record.OperationId = OperationId;
    Record.bSubmitted = false;
    Record.BoundRequestBytes.Reset();
    Guard->bSubmitted = false;
    Guard->BoundRequestBytes.Reset();
    Guard->OperationId = OperationId;
    for (const FFencedContainerPreimage& Saved : InventoryFencePreimages)
    {
        Saved.Container.Get()->MutationFenceId = OperationId;
    }
    OutReason = NAME_None;
    return true;
}

bool UProximaInventoryComponent::BindInventoryMutationFenceRequestOnServer(
    const FGuid& OperationId, const TArray<uint8>& ExactRequestBytes)
{
    constexpr int32 MaxRequestBytes = 1024 * 1024;
    if (!IsInGameThread() || !OperationId.IsValid() || OperationId != InventoryFenceOperationId ||
        ExactRequestBytes.IsEmpty() || ExactRequestBytes.Num() > MaxRequestBytes || !IsInventoryFencePreimageIntact())
    {
        return false;
    }
    TArray<uint8>& Bound = InventoryFenceGuard->BoundRequestBytes;
    if (!Bound.IsEmpty())
    {
        return Bound == ExactRequestBytes;
    }
    if (bInventoryFenceSubmitted)
    {
        return false;
    }
    Bound = ExactRequestBytes;
    FindActorInventoryFence(GetOwner())->BoundRequestBytes = ExactRequestBytes;
    return true;
}

bool UProximaInventoryComponent::CopyInventoryMutationFenceRequestOnServer(
    const FGuid& OperationId, TArray<uint8>& OutRequestBytes) const
{
    OutRequestBytes.Reset();
    if (!IsInGameThread() || !IsValid(this) || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() ||
        !OperationId.IsValid())
    {
        return false;
    }
    const FActorInventoryFenceRecord* Record = FindActorInventoryFence(GetOwner());
    if (Record && Record->OperationId == OperationId && !Record->BoundRequestBytes.IsEmpty())
    {
        OutRequestBytes = Record->BoundRequestBytes;
        return true;
    }
    const UProximaInventoryFenceGuardComponent* Guard = GetOwner()->FindComponentByClass<UProximaInventoryFenceGuardComponent>();
    if (!IsValid(Guard) || Guard->OperationId != OperationId || Guard->BoundRequestBytes.IsEmpty())
    {
        return false;
    }
    OutRequestBytes = Guard->BoundRequestBytes;
    return true;
}

bool UProximaInventoryComponent::MarkInventoryMutationFenceSubmittedOnServer(const FGuid& OperationId)
{
    if (!IsInGameThread() || OperationId != InventoryFenceOperationId || !IsInventoryFencePreimageIntact() ||
        InventoryFenceGuard->BoundRequestBytes.IsEmpty())
    {
        return false;
    }
    bInventoryFenceSubmitted = true;
    InventoryFenceGuard->bSubmitted = true;
    FindActorInventoryFence(GetOwner())->bSubmitted = true;
    return true;
}

bool UProximaInventoryComponent::InspectInventoryMutationFenceOnServer(
    FGuid& OutOperationId, bool& bOutSubmitted, bool& bOutPreimageIntact) const
{
    OutOperationId.Invalidate();
    bOutSubmitted = false;
    bOutPreimageIntact = false;
    if (!IsInGameThread() || !IsValid(this) || !IsValid(GetOwner()) || !GetOwner()->HasAuthority())
    {
        return false;
    }
    if (InventoryFenceOperationId.IsValid())
    {
        OutOperationId = InventoryFenceOperationId;
        bOutSubmitted = bInventoryFenceSubmitted;
        bOutPreimageIntact = IsInventoryFencePreimageIntact();
        return true;
    }
    const FActorInventoryFenceRecord* Record = FindActorInventoryFence(GetOwner());
    if (Record && Record->OperationId.IsValid())
    {
        OutOperationId = Record->OperationId;
        bOutSubmitted = Record->bSubmitted;
        return true;
    }
    const UProximaInventoryFenceGuardComponent* Guard = GetOwner()->FindComponentByClass<UProximaInventoryFenceGuardComponent>();
    if (IsValid(Guard) && Guard->HasActiveFence())
    {
        OutOperationId = Guard->OperationId;
        bOutSubmitted = Guard->bSubmitted;
        return true;
    }
    return false;
}

bool UProximaInventoryComponent::CancelUnsubmittedInventoryMutationFenceOnServer(const FGuid& OperationId)
{
    if (!IsInGameThread() || !OperationId.IsValid() || OperationId != InventoryFenceOperationId ||
        bInventoryFenceSubmitted || !IsInventoryFencePreimageIntact())
    {
        return false;
    }
    for (const FFencedContainerPreimage& Saved : InventoryFencePreimages)
    {
        Saved.Container.Get()->MutationFenceId.Invalidate();
    }
    InventoryFenceGuard->OperationId.Invalidate();
    InventoryFenceGuard->bSubmitted = false;
    InventoryFenceGuard->BoundRequestBytes.Reset();
    ActorInventoryFences.Remove(TWeakObjectPtr<AActor>(GetOwner()));
    CancelledInventoryFenceOperations.Add(OperationId);
    InventoryFencePreimages.Reset();
    InventoryFenceOperationId.Invalidate();
    InventoryFenceGuard.Reset();
    InventoryFenceOwner.Reset();
    InventoryFenceRaidId.Invalidate();
    InventoryFenceDestinationId.Invalidate();
    InventoryFenceParticipantId.Reset();
    return true;
}

bool UProximaInventoryComponent::IsRegisterableContainer(const UProximaInventoryContainerComponent* Container) const
{
    if (!RaidInstanceId.IsValid() || !IsValid(Container) || !IsValid(Container->GetOwner()) ||
        !Container->GetContainerId().IsValid() || Container->GetRaidInstanceId() != RaidInstanceId)
    {
        return false;
    }
    return !Containers.ContainsByPredicate([Container](const UProximaInventoryContainerComponent* Existing)
    {
        return Existing != Container && IsValid(Existing) && Existing->GetContainerId() == Container->GetContainerId();
    });
}

bool UProximaInventoryComponent::IsEligiblePrimaryDestination(const UProximaInventoryContainerComponent* Container) const
{
    return IsRegisterableContainer(Container) && Container->ContainerOwner == GetOwner() && Container->GetOwner() == GetOwner() &&
        !Container->IsLootClaimOnly() && Containers.Contains(Container);
}

bool UProximaInventoryComponent::AssignPrimaryDestination(UProximaInventoryContainerComponent* Container)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress ||
        HasOwnedInventoryFence(GetOwner()) || !IsRegisterableContainer(Container) ||
        Container->ContainerOwner != GetOwner() || Container->GetOwner() != GetOwner() || Container->IsLootClaimOnly())
    {
        return false;
    }
    // Every precondition passed above, so registration cannot reject; verify anyway before publishing.
    if (!RegisterContainer(Container) || !IsEligiblePrimaryDestination(Container))
    {
        return false;
    }
    if (PrimaryDestinationContainerId != Container->GetContainerId())
    {
        PrimaryDestinationContainerId = Container->GetContainerId();
        GetOwner()->ForceNetUpdate();
    }
    return true;
}

void UProximaInventoryComponent::RevalidatePrimaryDestinationOnServer()
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()) ||
        !PrimaryDestinationContainerId.IsValid())
    {
        return;
    }
    if (!IsEligiblePrimaryDestination(FindContainer(PrimaryDestinationContainerId)))
    {
        PrimaryDestinationContainerId.Invalidate();
        GetOwner()->ForceNetUpdate();
    }
}

bool UProximaInventoryComponent::ResolvePrimaryDestinationOnServer(FGuid& OutContainerId)
{
    OutContainerId.Invalidate();
    if (!IsInGameThread())
    {
        return false;
    }
    RevalidatePrimaryDestinationOnServer();
    if (!GetOwner() || !GetOwner()->HasAuthority() || !PrimaryDestinationContainerId.IsValid() ||
        !IsEligiblePrimaryDestination(FindContainer(PrimaryDestinationContainerId)))
    {
        return false;
    }
    OutContainerId = PrimaryDestinationContainerId;
    return true;
}

UProximaInventoryContainerComponent* UProximaInventoryComponent::FindContainer(const FGuid& Id) const
{
    for (UProximaInventoryContainerComponent* Container : Containers)
    {
        if (IsValid(Container) && Container->GetContainerId() == Id)
        {
            return Container;
        }
    }
    return nullptr;
}

int32 UProximaInventoryComponent::GetUnreservedAmmo(const FName DefinitionId) const
{
    int64 Available = 0;
    const AActor* Participant = GetOwner();
    for (const UProximaInventoryContainerComponent* Container : Containers)
    {
        if (!IsValid(Container) || Container->IsLootClaimOnly() || !Container->CanMutateContent() || !Container->CanParticipantAccess(Participant))
        {
            continue;
        }
        for (const FProximaInventoryItem& Item : Container->Items)
        {
            if (Item.DefinitionId == DefinitionId)
            {
                Available = FMath::Min<int64>(MAX_int32, Available + Item.Quantity);
            }
        }
    }

    for (const TPair<FGuid, FAmmoReservation>& Pair : AmmoReservations)
    {
        if (Pair.Value.DefinitionId == DefinitionId && Pair.Value.State == EReservationState::Reserved)
        {
            Available -= Pair.Value.Quantity;
        }
    }
    return static_cast<int32>(FMath::Max<int64>(0, Available));
}

bool UProximaInventoryComponent::ReserveAmmo(const FName DefinitionId, const int32 RequestedQuantity, const FGuid& OperationId, int32& OutReservedQuantity)
{
    OutReservedQuantity = 0;
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress || HasOwnedInventoryFence(GetOwner()) ||
        DefinitionId.IsNone() || RequestedQuantity <= 0 || !OperationId.IsValid())
    {
        return false;
    }

    if (const FAmmoReservation* Existing = AmmoReservations.Find(OperationId))
    {
        if (Existing->DefinitionId != DefinitionId || Existing->RequestedQuantity != RequestedQuantity)
        {
            return false;
        }
        OutReservedQuantity = Existing->State == EReservationState::Reserved ? Existing->Quantity :
            (Existing->State == EReservationState::Committed ? Existing->Quantity : 0);
        return Existing->State != EReservationState::Released;
    }

    const int32 Reserved = FMath::Min(RequestedQuantity, GetUnreservedAmmo(DefinitionId));
    if (Reserved <= 0)
    {
        return false;
    }

    FAmmoReservation Reservation;
    Reservation.DefinitionId = DefinitionId;
    Reservation.RequestedQuantity = RequestedQuantity;
    Reservation.Quantity = Reserved;
    AmmoReservations.Add(OperationId, Reservation);
    OutReservedQuantity = Reserved;
    return true;
}

bool UProximaInventoryComponent::CommitAmmoReservation(const FGuid& OperationId, int32& OutCommittedQuantity)
{
    OutCommittedQuantity = 0;
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress ||
        HasOwnedInventoryFence(GetOwner()) || AuthenticatedParticipantId.IsValid())
    {
        return false;
    }

    FAmmoReservation* Reservation = AmmoReservations.Find(OperationId);
    if (!Reservation || Reservation->State == EReservationState::Released)
    {
        return false;
    }
    if (Reservation->State == EReservationState::Committed)
    {
        OutCommittedQuantity = Reservation->Quantity;
        return true;
    }

    int32 Remaining = Reservation->Quantity;
    const AActor* Participant = GetOwner();
    int64 Available = 0;
    for (const UProximaInventoryContainerComponent* Container : Containers)
    {
        if (IsValid(Container) && !Container->IsLootClaimOnly() && Container->CanMutateContent() && Container->CanParticipantAccess(Participant))
        {
            for (const FProximaInventoryItem& Item : Container->Items)
            {
                if (Item.DefinitionId == Reservation->DefinitionId)
                {
                    Available = FMath::Min<int64>(MAX_int32, Available + Item.Quantity);
                }
            }
        }
    }
    if (Available < Reservation->Quantity)
    {
        return false;
    }

    TArray<TWeakObjectPtr<UProximaInventoryContainerComponent>> Mutated;
    for (UProximaInventoryContainerComponent* Container : Containers)
    {
        if (!IsValid(Container) || Container->IsLootClaimOnly() || !Container->CanMutateContent() || !Container->CanParticipantAccess(Participant))
        {
            continue;
        }

        bool bTouched = false;
        for (int32 Index = Container->Items.Num() - 1; Index >= 0 && Remaining > 0; --Index)
        {
            FProximaInventoryItem& Item = Container->Items[Index];
            if (Item.DefinitionId != Reservation->DefinitionId)
            {
                continue;
            }
            const int32 Removed = FMath::Min(Item.Quantity, Remaining);
            Item.Quantity -= Removed;
            Remaining -= Removed;
            if (Item.Quantity == 0)
            {
                Container->Items.RemoveAt(Index);
            }
            ++Container->StateVersion;
            bTouched = true;
        }
        if (bTouched)
        {
            // One revision per container per atomic commit; the preflight above guarantees it can be applied.
            Container->MarkContentMutated();
            Mutated.AddUnique(Container);
            Container->GetOwner()->ForceNetUpdate();
        }
    }

    const bool bCommitted = Remaining == 0;
    if (bCommitted)
    {
        Reservation->State = EReservationState::Committed;
        OutCommittedQuantity = Reservation->Quantity;
    }
    // Reservation must not be touched past this point; listeners may re-enter this component.
    for (const TWeakObjectPtr<UProximaInventoryContainerComponent>& Weak : Mutated)
    {
        PublishOrDefer(Weak.Get());
    }
    return bCommitted;
}

void UProximaInventoryComponent::PublishOrDefer(UProximaInventoryContainerComponent* Container)
{
    if (!IsValid(Container))
    {
        return;
    }
    if (NotificationState.IsValid() && NotificationState->Depth > 0)
    {
        NotificationState->Pending.AddUnique(Container);
        return;
    }
    Container->PublishContentChanged();
}

TSharedRef<FProximaInventoryNotificationState> UProximaInventoryComponent::BeginNotificationBatch()
{
    if (!NotificationState.IsValid())
    {
        NotificationState = MakeShared<FProximaInventoryNotificationState>();
    }
    ++NotificationState->Depth;
    return NotificationState.ToSharedRef();
}

FProximaInventoryNotificationBatch::FProximaInventoryNotificationBatch(UProximaInventoryComponent* InInventory)
{
    if (IsValid(InInventory))
    {
        State = InInventory->BeginNotificationBatch();
    }
}

FProximaInventoryNotificationBatch::~FProximaInventoryNotificationBatch()
{
    Flush();
}

void FProximaInventoryNotificationBatch::Flush()
{
    if (!State.IsValid())
    {
        return;
    }
    TSharedPtr<FProximaInventoryNotificationState> Held = MoveTemp(State);
    State.Reset();
    if (Held->Depth <= 0 || --Held->Depth > 0)
    {
        return;
    }
    TArray<TWeakObjectPtr<UProximaInventoryContainerComponent>> Pending = MoveTemp(Held->Pending);
    Held->Pending.Reset();
    for (const TWeakObjectPtr<UProximaInventoryContainerComponent>& Weak : Pending)
    {
        if (UProximaInventoryContainerComponent* Container = Weak.Get())
        {
            Container->PublishContentChanged();
        }
    }
}

bool UProximaInventoryComponent::ReleaseAmmoReservation(const FGuid& OperationId)
{
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || HasOwnedInventoryFence(GetOwner()))
    {
        return false;
    }

    FAmmoReservation* Reservation = AmmoReservations.Find(OperationId);
    if (!Reservation)
    {
        return false;
    }
    if (Reservation->State == EReservationState::Released)
    {
        return true;
    }
    if (Reservation->State == EReservationState::Committed)
    {
        return false;
    }
    Reservation->State = EReservationState::Released;
    return true;
}

bool UProximaInventoryComponent::GetNextTransferSequenceOnServer(int64& OutSequence) const
{
    OutSequence = -1;
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress ||
        HasOwnedInventoryFence(GetOwner()) || LastTransferSequence == MAX_int64)
    {
        return false;
    }
    OutSequence = LastTransferSequence + 1;
    return true;
}

void UProximaInventoryComponent::ServerTransferItem_Implementation(const FGuid SourceContainerId, const FGuid DestinationContainerId, const FGuid ItemInstanceId, const FGuid OperationId, const int64 RequestSequence)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !OperationId.IsValid())
    {
        return;
    }

    const UProximaInventoryContainerComponent* Source = FindContainer(SourceContainerId);
    const UProximaInventoryContainerComponent* Destination = FindContainer(DestinationContainerId);
    if ((Source && Source->IsLootClaimOnly()) || (Destination && Destination->IsLootClaimOnly()))
    {
        NotifyTransferResolved(OperationId, false, FName(TEXT("LootClaimRequired")), 0);
        return;
    }

    FName Reason;
    int64 StateVersion = 0;
    const bool bAccepted = TransferItemOnServer(SourceContainerId, DestinationContainerId, ItemInstanceId,
        OperationId, RequestSequence, Reason, StateVersion);
    NotifyTransferResolved(OperationId, bAccepted, Reason, StateVersion);
}

bool UProximaInventoryComponent::TransferItemOnServer(const FGuid& SourceContainerId, const FGuid& DestinationContainerId,
    const FGuid& ItemInstanceId, const FGuid& OperationId, const int64 RequestSequence,
    FName& OutReason, int64& OutStateVersion, FProximaInventoryTransferValidator PreCommitValidator,
    FProximaInventoryDurableTransferReceiptVerifier ReceiptVerifier, const FGuid LootCustodyId,
    const uint64 ExpectedCustodyRevision, FProximaInventoryDurableTransferReceipt* OutDurableReceipt,
    const bool bServiceAlreadyCommitted)
{
    OutReason = NAME_None;
    OutStateVersion = 0;
    if (OutDurableReceipt)
    {
        *OutDurableReceipt = FProximaInventoryDurableTransferReceipt();
    }
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority())
    {
        OutReason = FName(TEXT("NotAuthority"));
        return false;
    }
    if (!OperationId.IsValid())
    {
        OutReason = FName(TEXT("InvalidOperation"));
        return false;
    }
    if (HasOwnedInventoryFence(GetOwner()))
    {
        OutReason = FName(TEXT("InventoryMutationFenced"));
        return false;
    }
    if (bTransferInProgress)
    {
        OutReason = FName(TEXT("TransferInProgress"));
        return false;
    }
    if (!PendingDurableTransfers.IsEmpty() && !PendingDurableTransfers.Contains(OperationId))
    {
        OutReason = FName(TEXT("DurableTransferPending"));
        return false;
    }
    RevalidatePrimaryDestinationOnServer();
    TGuardValue<bool> TransferGuard(bTransferInProgress, true);

    if (const FTransferRecord* Existing = TransferOperations.Find(OperationId))
    {
        const bool bSamePayload = Existing->SourceContainerId == SourceContainerId && Existing->DestinationContainerId == DestinationContainerId &&
            Existing->ItemInstanceId == ItemInstanceId && Existing->RequestSequence == RequestSequence &&
            Existing->LootCustodyId == LootCustodyId && Existing->ExpectedCustodyRevision == ExpectedCustodyRevision;
        OutReason = bSamePayload ? Existing->Reason : FName(TEXT("IdempotencyPayloadMismatch"));
        OutStateVersion = Existing->StateVersion;
        if (bSamePayload && OutDurableReceipt)
        {
            *OutDurableReceipt = Existing->DurableReceipt;
        }
        return bSamePayload && Existing->bAccepted;
    }

    UProximaInventoryContainerComponent* Source = FindContainer(SourceContainerId);
    UProximaInventoryContainerComponent* Destination = FindContainer(DestinationContainerId);
    if ((Source && Source->IsContentMutationFenced()) || (Destination && Destination->IsContentMutationFenced()))
    {
        OutReason = FName(TEXT("InventoryMutationFenced"));
        return false;
    }

    bool bRetrying = false;
    if (const FTransferRecord* Pending = RetryableTransferOperations.Find(OperationId))
    {
        const bool bSamePayload = Pending->SourceContainerId == SourceContainerId && Pending->DestinationContainerId == DestinationContainerId &&
            Pending->ItemInstanceId == ItemInstanceId && Pending->RequestSequence == RequestSequence &&
            Pending->LootCustodyId == LootCustodyId && Pending->ExpectedCustodyRevision == ExpectedCustodyRevision;
        if (!bSamePayload)
        {
            OutReason = FName(TEXT("IdempotencyPayloadMismatch"));
            OutStateVersion = Pending->StateVersion;
            return false;
        }
        bRetrying = true;
    }

    FTransferRecord Record;
    Record.SourceContainerId = SourceContainerId;
    Record.DestinationContainerId = DestinationContainerId;
    Record.ItemInstanceId = ItemInstanceId;
    Record.RequestSequence = RequestSequence;
    Record.LootCustodyId = LootCustodyId;
    Record.ExpectedCustodyRevision = ExpectedCustodyRevision;
    Record.Reason = NAME_None;

    const AActor* Participant = GetOwner();
    if (Source && Destination)
    {
        Record.StateVersion = FMath::Max(Source->StateVersion, Destination->StateVersion);
    }
    if (!bRetrying && RequestSequence <= LastTransferSequence)
    {
        Record.Reason = FName(TEXT("StaleSequence"));
    }
    else if (!Source || !Destination)
    {
        Record.Reason = FName(TEXT("ContainerUnavailable"));
    }
    else if (Source == Destination)
    {
        Record.Reason = FName(TEXT("SameContainer"));
    }
    else if (!RaidInstanceId.IsValid() || Source->GetRaidInstanceId() != RaidInstanceId || Destination->GetRaidInstanceId() != RaidInstanceId || Source->GetRaidInstanceId() != Destination->GetRaidInstanceId())
    {
        Record.Reason = FName(TEXT("RaidMismatch"));
    }
    else if (!Source->CanParticipantAccess(Participant) || !Destination->CanParticipantAccess(Participant))
    {
        Record.Reason = FName(TEXT("Unauthorized"));
    }

    int32 ItemIndex = INDEX_NONE;
    TWeakObjectPtr<UProximaInventoryContainerComponent> MutatedSource;
    TWeakObjectPtr<UProximaInventoryContainerComponent> MutatedDestination;
    if (Record.Reason.IsNone() && Source)
    {
        ItemIndex = Source->Items.IndexOfByPredicate([&ItemInstanceId](const FProximaInventoryItem& Item) { return Item.InstanceId == ItemInstanceId; });
        if (ItemIndex == INDEX_NONE)
        {
            Record.Reason = FName(TEXT("ItemUnavailable"));
        }
    }

    if (Record.Reason.IsNone())
    {
        const FProximaInventoryItem Item = Source->Items[ItemIndex];
        const int64 SourceVersion = Source->StateVersion;
        const int64 DestinationVersion = Destination->StateVersion;
        if (!Item.RaidInstanceId.IsValid() || Item.RaidInstanceId != Source->GetRaidInstanceId() || Item.Quantity <= 0 || Item.DefinitionId.IsNone())
        {
            Record.Reason = FName(TEXT("InvalidItem"));
        }
        else if (!TransferValidator.IsBound())
        {
            Record.Reason = FName(TEXT("PolicyUnavailable"));
        }
        else if (!Destination->CanFitItemOnServer(Item))
        {
            Record.Reason = FName(TEXT("DestinationFull"));
        }
        else if (!TransferValidator.Execute(Participant, Source, Destination, Item))
        {
            Record.Reason = FName(TEXT("TransferPolicyRejected"));
        }
        else if ((Source->IsLootClaimOnly() || Destination->IsLootClaimOnly()) && !PreCommitValidator.IsBound())
        {
            Record.Reason = FName(TEXT("LootClaimRequired"));
        }
        else if (PreCommitValidator.IsBound() && !PreCommitValidator.Execute(Participant, Source, Destination, Item))
        {
            Record.Reason = FName(TEXT("PreCommitRejected"));
        }
        else if (!Source->CanMutateContent() || !Destination->CanMutateContent())
        {
            Record.Reason = FName(TEXT("ContentRevisionExhausted"));
        }
        else if (Containers.ContainsByPredicate([&Item, Source](const UProximaInventoryContainerComponent* Other)
        {
            return Other != Source && IsValid(Other) && Other->Items.ContainsByPredicate([&Item](const FProximaInventoryItem& ExistingItem) { return ExistingItem.InstanceId == Item.InstanceId; });
        }))
        {
            Record.Reason = FName(TEXT("DuplicateItemInstance"));
        }
        else if (!IsValid(Participant) || !IsValid(Source) || !IsValid(Destination) ||
            !IsValid(Source->GetOwner()) || !IsValid(Destination->GetOwner()) ||
            Source->StateVersion != SourceVersion || Destination->StateVersion != DestinationVersion ||
            !Source->CanParticipantAccess(Participant) || !Destination->CanParticipantAccess(Participant) ||
            !Destination->CanFitItemOnServer(Item))
        {
            Record.Reason = FName(TEXT("TransferStateChanged"));
        }
        else
        {
            FProximaInventoryItem MovedItem = Item;
            MovedItem.TransferHistory.Add(OperationId);
            bool bRetryableCommitFailure = false;
            if (Source->IsLootClaimOnly() && LootCustodyId.IsValid())
            {
                if (!AuthenticatedParticipantId.IsValid())
                {
                    Record.Reason = FName(TEXT("ParticipantIdentityUnavailable"));
                    bRetryableCommitFailure = true;
                }
                else if (!ReceiptVerifier.IsBound())
                {
                    Record.Reason = FName(TEXT("DurableProviderUnavailable"));
                    bRetryableCommitFailure = true;
                }
                else
                {
                    FProximaInventoryDurableTransferRequest Request;
                    Request.OperationId = OperationId;
                    Request.LootCustodyId = LootCustodyId;
                    Request.ExpectedCustodyRevision = ExpectedCustodyRevision;
                    Request.RaidInstanceId = RaidInstanceId;
                    Request.SourceContainerId = SourceContainerId;
                    Request.DestinationContainerId = DestinationContainerId;
                    Request.ParticipantId = AuthenticatedParticipantId;
                    Request.Participant = const_cast<AActor*>(Participant);
                    Request.Item = MovedItem;

                    FProximaInventoryDurableTransferReceipt DurableReceipt;
                    const EProximaInventoryDurableTransferStatus CommitStatus =
                        ReceiptVerifier.Execute(Request, DurableReceipt);
                    if (CommitStatus == EProximaInventoryDurableTransferStatus::RetryableFailure)
                    {
                        Record.Reason = FName(TEXT("DurableCommitRetryable"));
                        bRetryableCommitFailure = true;
                    }
                    else if (CommitStatus == EProximaInventoryDurableTransferStatus::Rejected)
                    {
                        Record.Reason = FName(TEXT("DurableCommitRejected"));
                    }
                    else if (DurableReceipt.OperationId != OperationId ||
                        DurableReceipt.LootCustodyId != LootCustodyId ||
                        DurableReceipt.SourceContainerId != SourceContainerId ||
                        DurableReceipt.DestinationContainerId != DestinationContainerId ||
                        DurableReceipt.CommittedCustodyRevision <= ExpectedCustodyRevision ||
                        DurableReceipt.Item.InstanceId != MovedItem.InstanceId ||
                        DurableReceipt.Item.DefinitionId != MovedItem.DefinitionId ||
                        DurableReceipt.Item.Quantity != MovedItem.Quantity ||
                        DurableReceipt.Item.RaidInstanceId != MovedItem.RaidInstanceId ||
                        DurableReceipt.Item.ProvenanceSource != MovedItem.ProvenanceSource ||
                        DurableReceipt.Item.TransferHistory != MovedItem.TransferHistory)
                    {
                        Record.Reason = FName(TEXT("DurableReceiptMismatch"));
                        bRetryableCommitFailure = true;
                    }
                    else
                    {
                        Record.DurableReceipt = DurableReceipt;
                    }
                }
            }

            if (bServiceAlreadyCommitted && LootCustodyId.IsValid() && !Record.bAccepted)
            {
                Record.bRetryable = true;
                Record.Reason = FName(TEXT("LocalCommitPending"));
                RetryableTransferOperations.Add(OperationId, Record);
                OutReason = Record.Reason;
                OutStateVersion = Record.StateVersion;
                return false;
            }

            if (Record.Reason.IsNone() &&
                (!IsValid(Participant) || !IsValid(Source) || !IsValid(Destination) ||
                    !IsValid(Source->GetOwner()) || !IsValid(Destination->GetOwner()) ||
                    Source->StateVersion != SourceVersion || Destination->StateVersion != DestinationVersion ||
                    !Source->CanMutateContent() || !Destination->CanMutateContent() ||
                    !Source->CanParticipantAccess(Participant) || !Destination->CanParticipantAccess(Participant) ||
                    !Destination->CanFitItemOnServer(Item)))
            {
                Record.Reason = FName(TEXT("TransferStateChanged"));
                bRetryableCommitFailure = Record.DurableReceipt.OperationId.IsValid();
            }

            if (bRetryableCommitFailure)
            {
                Record.bRetryable = true;
                RetryableTransferOperations.Add(OperationId, Record);
                OutReason = Record.Reason;
                OutStateVersion = Record.StateVersion;
                return false;
            }

            if (Record.Reason.IsNone())
            {
                Source->Items.RemoveAt(ItemIndex);
                Destination->Items.Add(MovedItem);
                ++Source->StateVersion;
                ++Destination->StateVersion;
                Source->MarkContentMutated();
                Destination->MarkContentMutated();
                MutatedSource = Source;
                MutatedDestination = Destination;
                Source->GetOwner()->ForceNetUpdate();
                Destination->GetOwner()->ForceNetUpdate();
                Record.StateVersion = FMath::Max(Source->StateVersion, Destination->StateVersion);
                Record.bAccepted = true;
            }
        }
    }

    if (RequestSequence > LastTransferSequence)
    {
        LastTransferSequence = RequestSequence;
    }
    RetryableTransferOperations.Remove(OperationId);
    TransferOperations.Add(OperationId, Record);
    OutReason = Record.Reason;
    OutStateVersion = Record.StateVersion;
    if (Record.bAccepted && OutDurableReceipt)
    {
        *OutDurableReceipt = Record.DurableReceipt;
    }
    // Published only after the full transaction and its idempotency record are committed.
    if (UProximaInventoryContainerComponent* Changed = MutatedSource.Get())
    {
        Changed->PublishContentChanged();
    }
    if (UProximaInventoryContainerComponent* Changed = MutatedDestination.Get())
    {
        Changed->PublishContentChanged();
    }
    return Record.bAccepted;
}

EProximaInventoryDurableTransferRequestResult UProximaInventoryComponent::RequestDurableTransferOnServer(
    const FGuid& SourceContainerId, const FGuid& DestinationContainerId, const FGuid& ItemInstanceId,
    const FGuid& OperationId, const int64 RequestSequence, const FGuid& LootCustodyId,
    const uint64 ExpectedCustodyRevision, FProximaInventoryTransferValidator PreflightValidator,
    FProximaInventoryTransferValidator CommitValidator,
    FProximaInventoryDurableTransferCompletionHandler CompletionHandler,
    FName& OutReason, int64& OutStateVersion)
{
    OutReason = FName(TEXT("Unavailable"));
    OutStateVersion = 0;
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority())
    {
        OutReason = FName(TEXT("NotAuthority"));
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }
    if (HasOwnedInventoryFence(GetOwner()))
    {
        OutReason = FName(TEXT("InventoryMutationFenced"));
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }
    if (!OperationId.IsValid() || !LootCustodyId.IsValid() || !AuthenticatedParticipantId.IsValid() ||
        !DurableTransferCommitter.IsBound())
    {
        OutReason = !DurableTransferCommitter.IsBound()
            ? FName(TEXT("DurableProviderUnavailable")) : FName(TEXT("InvalidDurableTransferRequest"));
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }
    if (bTransferInProgress)
    {
        OutReason = FName(TEXT("TransferInProgress"));
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }

    if (const FTransferRecord* Existing = TransferOperations.Find(OperationId))
    {
        const bool bSamePayload = Existing->SourceContainerId == SourceContainerId &&
            Existing->DestinationContainerId == DestinationContainerId &&
            Existing->ItemInstanceId == ItemInstanceId && Existing->LootCustodyId == LootCustodyId &&
            Existing->ExpectedCustodyRevision == ExpectedCustodyRevision;
        if (!bSamePayload)
        {
            OutReason = FName(TEXT("IdempotencyPayloadMismatch"));
            OutStateVersion = Existing->StateVersion;
            return EProximaInventoryDurableTransferRequestResult::Rejected;
        }
        OutReason = Existing->Reason;
        OutStateVersion = Existing->StateVersion;
        if (Existing->bAccepted)
        {
            CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::Committed,
                Existing->DurableReceipt, NAME_None);
            return EProximaInventoryDurableTransferRequestResult::CommittedReplay;
        }
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }

    const bool bHadPendingOperation = PendingDurableTransfers.Contains(OperationId);
    UProximaInventoryContainerComponent* Source = FindContainer(SourceContainerId);
    UProximaInventoryContainerComponent* Destination = FindContainer(DestinationContainerId);
    FGuid PrimaryDestinationId;
    if (!Source || !Destination || !Source->IsLootClaimOnly() ||
        !ResolvePrimaryDestinationOnServer(PrimaryDestinationId) ||
        PrimaryDestinationId != DestinationContainerId)
    {
        OutReason = bHadPendingOperation ? FName(TEXT("DurableCommitRetryable")) : FName(TEXT("ContainerUnavailable"));
        if (bHadPendingOperation)
        {
            NotifyLootSourceUnavailableOnServer(OperationId, ItemInstanceId);
            return EProximaInventoryDurableTransferRequestResult::Queued;
        }
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }

    for (const TPair<FGuid, FPendingDurableTransfer>& Pair : PendingDurableTransfers)
    {
        if (Pair.Key != OperationId)
        {
            OutReason = FName(TEXT("DurableOperationPending"));
            return EProximaInventoryDurableTransferRequestResult::Rejected;
        }
    }

    int64 EffectiveRequestSequence = RequestSequence;
    FPendingDurableTransfer Pending;
    if (const FPendingDurableTransfer* ExistingPending = PendingDurableTransfers.Find(OperationId))
    {
        Pending = *ExistingPending;
        const FProximaInventoryItem* CurrentItem = Source->GetItems().FindByPredicate(
            [&ItemInstanceId](const FProximaInventoryItem& Item) { return Item.InstanceId == ItemInstanceId; });
        FProximaInventoryItem ExpectedItem;
        if (CurrentItem)
        {
            ExpectedItem = *CurrentItem;
            ExpectedItem.TransferHistory.Add(OperationId);
        }
        if (!CurrentItem || Pending.Request.LootCustodyId != LootCustodyId ||
            Pending.Request.ExpectedCustodyRevision != ExpectedCustodyRevision ||
            Pending.Request.SourceContainerId != SourceContainerId ||
            Pending.Request.DestinationContainerId != DestinationContainerId ||
            Pending.Request.ParticipantId.Value != AuthenticatedParticipantId.Value ||
            Pending.Request.Participant != GetOwner() ||
            Pending.Request.Item.InstanceId != ItemInstanceId ||
            !AreProximaInventoryItemsEqual(Pending.Request.Item, ExpectedItem))
        {
            OutReason = FName(TEXT("IdempotencyPayloadMismatch"));
            return EProximaInventoryDurableTransferRequestResult::Rejected;
        }
        if (Pending.bInFlight)
        {
            OutReason = FName(TEXT("DurableCommitPending"));
            OutStateVersion = Pending.StateVersion;
            return EProximaInventoryDurableTransferRequestResult::Queued;
        }
        EffectiveRequestSequence = Pending.RequestSequence;
        Pending.PreflightValidator = PreflightValidator;
        Pending.CommitValidator = CommitValidator;
        Pending.CompletionHandler = CompletionHandler;
    }
    else
    {
        const FProximaInventoryItem* Item = Source->GetItems().FindByPredicate(
            [&ItemInstanceId](const FProximaInventoryItem& Candidate) { return Candidate.InstanceId == ItemInstanceId; });
        if (!Item || Item->TransferHistory.Contains(OperationId))
        {
            OutReason = FName(TEXT("ItemUnavailable"));
            return EProximaInventoryDurableTransferRequestResult::Rejected;
        }
        Pending.Request.OperationId = OperationId;
        Pending.Request.LootCustodyId = LootCustodyId;
        Pending.Request.ExpectedCustodyRevision = ExpectedCustodyRevision;
        Pending.Request.RaidInstanceId = RaidInstanceId;
        Pending.Request.SourceContainerId = SourceContainerId;
        Pending.Request.DestinationContainerId = DestinationContainerId;
        Pending.Request.ParticipantId = AuthenticatedParticipantId;
        Pending.Request.Participant = GetOwner();
        Pending.Request.Item = *Item;
        Pending.Request.Item.TransferHistory.Add(OperationId);
        Pending.RequestSequence = RequestSequence;
        Pending.PreflightValidator = PreflightValidator;
        Pending.CommitValidator = CommitValidator;
        Pending.CompletionHandler = CompletionHandler;
    }

    FProximaInventoryDurableTransferReceiptVerifier PreflightReceipt =
        FProximaInventoryDurableTransferReceiptVerifier::CreateLambda(
            [](const FProximaInventoryDurableTransferRequest&, FProximaInventoryDurableTransferReceipt&)
            {
                return EProximaInventoryDurableTransferStatus::RetryableFailure;
            });
    FProximaInventoryDurableTransferReceipt PreflightReceiptResult;
    FName PreflightReason;
    int64 PreflightStateVersion = 0;
    const bool bAlreadyCommitted = TransferItemOnServer(SourceContainerId, DestinationContainerId,
        ItemInstanceId, OperationId, EffectiveRequestSequence, PreflightReason, PreflightStateVersion,
        Pending.PreflightValidator, PreflightReceipt, LootCustodyId, ExpectedCustodyRevision,
        &PreflightReceiptResult);
    if (bAlreadyCommitted)
    {
        CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::Committed,
            PreflightReceiptResult, NAME_None);
        return EProximaInventoryDurableTransferRequestResult::CommittedReplay;
    }
    if (PreflightReason != FName(TEXT("DurableCommitRetryable")))
    {
        if (bHadPendingOperation)
        {
            OutReason = FName(TEXT("DurableCommitRetryable"));
            OutStateVersion = Pending.StateVersion;
            NotifyLootSourceUnavailableOnServer(OperationId, Pending.Request.Item.InstanceId);
            return EProximaInventoryDurableTransferRequestResult::Queued;
        }
        OutReason = PreflightReason;
        OutStateVersion = PreflightStateVersion;
        return EProximaInventoryDurableTransferRequestResult::Rejected;
    }

    if (Pending.AttemptGeneration == MAX_uint64)
    {
        OutReason = FName(TEXT("DurableCommitRetryable"));
        OutStateVersion = Pending.StateVersion;
        NotifyLootSourceUnavailableOnServer(OperationId, Pending.Request.Item.InstanceId);
        return EProximaInventoryDurableTransferRequestResult::Queued;
    }
    Pending.StateVersion = PreflightStateVersion;
    const uint64 AttemptGeneration = ++Pending.AttemptGeneration;
    Pending.bInFlight = true;
    PendingDurableTransfers.Add(OperationId, Pending);
    const TWeakObjectPtr<UProximaInventoryComponent> WeakInventory(this);
    FProximaInventoryDurableTransferCompletion Completion =
        FProximaInventoryDurableTransferCompletion::CreateLambda(
        [WeakInventory, OperationId, AttemptGeneration](const EProximaInventoryDurableTransferStatus Status,
            const FProximaInventoryDurableTransferReceipt& Receipt)
        {
            FProximaInventoryDurableTransferReceipt ReceiptCopy = Receipt;
            if (IsInGameThread())
            {
                if (UProximaInventoryComponent* Inventory = WeakInventory.Get())
                {
                    Inventory->HandleDurableTransferCompletionOnServer(OperationId, AttemptGeneration, Status, ReceiptCopy);
                }
                return;
            }
            AsyncTask(ENamedThreads::GameThread, [WeakInventory, OperationId, AttemptGeneration, Status, ReceiptCopy]()
            {
                if (UProximaInventoryComponent* Inventory = WeakInventory.Get())
                {
                    Inventory->HandleDurableTransferCompletionOnServer(OperationId, AttemptGeneration, Status, ReceiptCopy);
                }
            });
        });

    const bool bQueued = DurableTransferCommitter.Execute(Pending.Request, MoveTemp(Completion));
    if (!WeakInventory.IsValid())
    {
        OutReason = FName(TEXT("DurableCommitRetryable"));
        return EProximaInventoryDurableTransferRequestResult::Queued;
    }

    if (const FTransferRecord* Completed = TransferOperations.Find(OperationId))
    {
        OutReason = Completed->Reason;
        OutStateVersion = Completed->StateVersion;
        return Completed->bAccepted
            ? EProximaInventoryDurableTransferRequestResult::CommittedReplay
            : EProximaInventoryDurableTransferRequestResult::Rejected;
    }
    if (!bQueued)
    {
        FPendingDurableTransfer* Retained = PendingDurableTransfers.Find(OperationId);
        if (Retained && Retained->AttemptGeneration == AttemptGeneration && Retained->bInFlight)
        {
            Retained->bInFlight = false;
            Pending.CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::RetryableFailure,
                FProximaInventoryDurableTransferReceipt(), FName(TEXT("DurableCommitRetryable")));
            if (WeakInventory.IsValid())
            {
                WeakInventory->NotifyLootSourceUnavailableOnServer(OperationId, Pending.Request.Item.InstanceId);
            }
        }
        OutReason = FName(TEXT("DurableCommitRetryable"));
        OutStateVersion = PreflightStateVersion;
        return EProximaInventoryDurableTransferRequestResult::Queued;
    }
    OutReason = FName(TEXT("DurableCommitPending"));
    OutStateVersion = PreflightStateVersion;
    return EProximaInventoryDurableTransferRequestResult::Queued;
}

void UProximaInventoryComponent::HandleDurableTransferCompletionOnServer(const FGuid OperationId, const uint64 AttemptGeneration,
    const EProximaInventoryDurableTransferStatus Status, const FProximaInventoryDurableTransferReceipt& Receipt)
{
    if (!IsInGameThread())
    {
        const TWeakObjectPtr<UProximaInventoryComponent> WeakInventory(this);
        AsyncTask(ENamedThreads::GameThread, [WeakInventory, OperationId, AttemptGeneration, Status, Receipt]()
        {
            if (UProximaInventoryComponent* Inventory = WeakInventory.Get())
            {
                Inventory->HandleDurableTransferCompletionOnServer(OperationId, AttemptGeneration, Status, Receipt);
            }
        });
        return;
    }
    if (!GetOwner() || !GetOwner()->HasAuthority())
    {
        return;
    }
    FPendingDurableTransfer* PendingPtr = PendingDurableTransfers.Find(OperationId);
    if (!PendingPtr || !PendingPtr->bInFlight || PendingPtr->AttemptGeneration != AttemptGeneration)
    {
        return;
    }
    FPendingDurableTransfer Pending = *PendingPtr;
    PendingPtr->bInFlight = false;
    if (Status == EProximaInventoryDurableTransferStatus::Committed)
    {
        const UProximaInventoryContainerComponent* Source = FindContainer(Pending.Request.SourceContainerId);
        if (!Receipt.bReplayed && IsValid(Source) && IsValid(Source->GetOwner()) &&
            ApplyCommittedLootTransferOnServer(Pending, Receipt))
        {
            return;
        }
        Pending.CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::RetryableFailure,
            Receipt, FName(TEXT("LocalCommitPending")));
        if (IsValid(this))
        {
            NotifyLootSourceUnavailableOnServer(OperationId, Pending.Request.Item.InstanceId);
        }
        return;
    }
    // A provider rejection is not a durable no-commit tombstone. Retain the original operation.
    Pending.CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::RetryableFailure,
        Receipt, FName(TEXT("DurableCommitRetryable")));
    if (IsValid(this))
    {
        NotifyLootSourceUnavailableOnServer(OperationId, Pending.Request.Item.InstanceId);
    }
}

void UProximaInventoryComponent::NotifyLootSourceUnavailableOnServer(const FGuid& OperationId, const FGuid& ItemId)
{
    const FPendingDurableTransfer* Pending = PendingDurableTransfers.Find(OperationId);
    if (IsInGameThread() && IsValid(GetOwner()) && GetOwner()->HasAuthority() && Pending &&
        Pending->Request.Participant == GetOwner() && Pending->Request.Item.InstanceId == ItemId)
    {
        LootRecoveryNeeded.Broadcast(OperationId, ItemId);
    }
}

void UProximaInventoryComponent::GetPendingLootRecoveryOperationsOnServer(
    TArray<TPair<FGuid, FGuid>>& OutOperations) const
{
    OutOperations.Reset();
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority())
    {
        return;
    }
    for (const TPair<FGuid, FPendingDurableTransfer>& Entry : PendingDurableTransfers)
    {
        if (Entry.Value.Request.Participant == GetOwner() && Entry.Value.Request.Item.InstanceId.IsValid())
        {
            OutOperations.Emplace(Entry.Key, Entry.Value.Request.Item.InstanceId);
        }
    }
}

bool UProximaInventoryComponent::ApplyCommittedLootTransferOnServer(const FPendingDurableTransfer& Pending,
    const FProximaInventoryDurableTransferReceipt& Receipt)
{
    const FProximaInventoryDurableTransferRequest& Request = Pending.Request;
    AActor* Participant = GetOwner();
    if (!IsInGameThread() || !IsValid(Participant) || !Participant->HasAuthority() || bTransferInProgress ||
        HasOwnedInventoryFence(Participant) ||
        Request.SchemaVersion != 1 || Request.Participant != Participant || !AuthenticatedParticipantId.IsValid() ||
        Request.ParticipantId.Value != AuthenticatedParticipantId.Value ||
        Request.OperationId != Receipt.OperationId || !Request.OperationId.IsValid() ||
        !RaidInstanceId.IsValid() || Request.RaidInstanceId != RaidInstanceId ||
        Request.Item.RaidInstanceId != RaidInstanceId ||
        !Request.SourceContainerId.IsValid() || !Request.DestinationContainerId.IsValid() ||
        Request.SourceContainerId == Request.DestinationContainerId ||
        !Request.LootCustodyId.IsValid() || Request.ExpectedCustodyRevision == 0 ||
        !Request.Item.InstanceId.IsValid() || Request.Item.DefinitionId.IsNone() || Request.Item.Quantity <= 0 ||
        (Request.Item.ProvenanceSource != FName(TEXT("NpcEquipment")) &&
            Request.Item.ProvenanceSource != FName(TEXT("WorldLoot"))) ||
        Request.Item.TransferHistory.IsEmpty() ||
        Request.Item.TransferHistory.Last() != Request.OperationId ||
        Receipt.LootCustodyId != Request.LootCustodyId ||
        Receipt.SourceContainerId != Request.SourceContainerId ||
        Receipt.DestinationContainerId != Request.DestinationContainerId ||
        Receipt.CommittedCustodyRevision <= Request.ExpectedCustodyRevision)
    {
        return false;
    }
    TGuardValue<bool> TransferGuard(bTransferInProgress, true);

    UWorld* World = Participant->GetWorld();
    if (!World)
    {
        return false;
    }
    AProximaGameMode* GameMode = World->GetAuthGameMode<AProximaGameMode>();
    APawn* Pawn = Cast<APawn>(Participant);
    AProximaGameState* GameState = World->GetGameState<AProximaGameState>();
    FGuid CurrentRaidId;
    FProximaParticipantId CurrentParticipantId;
    FProximaNpcDeathInstigatorResolver IdentityResolver = IsValid(GameMode)
        ? GameMode->MakeNpcDeathInstigatorResolverOnServer() : FProximaNpcDeathInstigatorResolver();
    if (!IsValid(GameMode) || !IsValid(Pawn) || !GameMode->IsActiveParticipant(Pawn) ||
        !IsValid(GameState) || GameState->RaidPhase != EProximaRaidPhase::Active ||
        !GameState->RaidInstanceId.TryToGuid(CurrentRaidId) || CurrentRaidId != Request.RaidInstanceId ||
        !IdentityResolver.IsBound() || !IdentityResolver.Execute(Pawn, CurrentParticipantId) ||
        CurrentParticipantId.Value != Request.ParticipantId.Value)
    {
        return false;
    }

    FProximaInventoryItem SourceItem = Request.Item;
    SourceItem.TransferHistory.Pop();
    if (SourceItem.TransferHistory.Contains(Request.OperationId) ||
        !AreProximaInventoryItemsEqual(Request.Item, Receipt.Item))
    {
        return false;
    }
    if (const FTransferRecord* Existing = TransferOperations.Find(Request.OperationId))
    {
        if (!Existing->bAccepted || Existing->SourceContainerId != Request.SourceContainerId ||
            Existing->DestinationContainerId != Request.DestinationContainerId ||
            Existing->ItemInstanceId != Request.Item.InstanceId ||
            Existing->RequestSequence != Pending.RequestSequence ||
            Existing->LootCustodyId != Request.LootCustodyId ||
            Existing->ExpectedCustodyRevision != Request.ExpectedCustodyRevision ||
            !AreProximaInventoryItemsEqual(Existing->DurableReceipt.Item, Receipt.Item))
        {
            return false;
        }
    }

    FGuid PrimaryDestinationId;
    UProximaInventoryContainerComponent* Destination = FindContainer(Request.DestinationContainerId);
    if (!Destination || !ResolvePrimaryDestinationOnServer(PrimaryDestinationId) ||
        PrimaryDestinationId != Request.DestinationContainerId ||
        !IsEligiblePrimaryDestination(Destination) ||
        Destination->GetRaidInstanceId() != RaidInstanceId)
    {
        return false;
    }

    UProximaInventoryContainerComponent* Source = FindContainer(Request.SourceContainerId);
    if (IsValid(Source) && !IsValid(Source->GetOwner()))
    {
        Source = nullptr;
    }
    if (IsValid(Source) && (!Source->IsLootClaimOnly() ||
        Source->GetRaidInstanceId() != RaidInstanceId))
    {
        return false;
    }

    const int32 DestinationIndex = Destination->Items.IndexOfByPredicate(
        [&Request](const FProximaInventoryItem& Item) { return Item.InstanceId == Request.Item.InstanceId; });
    const int32 SourceIndex = IsValid(Source)
        ? Source->Items.IndexOfByPredicate(
            [&Request](const FProximaInventoryItem& Item) { return Item.InstanceId == Request.Item.InstanceId; })
        : INDEX_NONE;
    if (DestinationIndex != INDEX_NONE &&
        !AreProximaInventoryItemsEqual(Destination->Items[DestinationIndex], Receipt.Item))
    {
        return false;
    }
    if (SourceIndex != INDEX_NONE &&
        !AreProximaInventoryItemsEqual(Source->Items[SourceIndex], SourceItem))
    {
        return false;
    }
    if (Containers.ContainsByPredicate([&Request, Source, Destination](const UProximaInventoryContainerComponent* Other)
    {
        return IsValid(Other) && IsValid(Other->GetOwner()) && Other != Source && Other != Destination &&
            Other->Items.ContainsByPredicate([&Request](const FProximaInventoryItem& Item)
            {
                return Item.InstanceId == Request.Item.InstanceId;
            });
    }))
    {
        return false;
    }

    const bool bAlreadyInDestination = DestinationIndex != INDEX_NONE;
    if (SourceIndex != INDEX_NONE && bAlreadyInDestination)
    {
        return false;
    }
    if (!bAlreadyInDestination &&
        (!Destination->CanFitItemOnServer(Receipt.Item) || !Destination->CanMutateContent() ||
            Destination->StateVersion == MAX_int64 ||
            (SourceIndex != INDEX_NONE && (!Source->CanMutateContent() || Source->StateVersion == MAX_int64))))
    {
        return false;
    }

    if (!bAlreadyInDestination)
    {
        if (SourceIndex != INDEX_NONE)
        {
            Source->Items.RemoveAt(SourceIndex);
            ++Source->StateVersion;
            Source->MarkContentMutated();
            if (IsValid(Source->GetOwner()))
            {
                Source->GetOwner()->ForceNetUpdate();
            }
        }
        Destination->Items.Add(Receipt.Item);
        ++Destination->StateVersion;
        Destination->MarkContentMutated();
        Destination->GetOwner()->ForceNetUpdate();
    }

    FTransferRecord Record;
    Record.SourceContainerId = Request.SourceContainerId;
    Record.DestinationContainerId = Request.DestinationContainerId;
    Record.ItemInstanceId = Request.Item.InstanceId;
    Record.RequestSequence = Pending.RequestSequence;
    Record.StateVersion = Destination->StateVersion;
    if (IsValid(Source))
    {
        Record.StateVersion = FMath::Max(Record.StateVersion, Source->StateVersion);
    }
    Record.bAccepted = true;
    Record.LootCustodyId = Request.LootCustodyId;
    Record.ExpectedCustodyRevision = Request.ExpectedCustodyRevision;
    Record.DurableReceipt = Receipt;
    TransferOperations.Add(Request.OperationId, Record);
    RetryableTransferOperations.Remove(Request.OperationId);
    PendingDurableTransfers.Remove(Request.OperationId);
    LastTransferSequence = FMath::Max(LastTransferSequence, Pending.RequestSequence);

    DurableLootTransferApplied.Broadcast(Request, Receipt);
    if (!IsValid(this))
    {
        return true;
    }

    if (!bAlreadyInDestination)
    {
        if (IsValid(Source))
        {
            Source->PublishContentChanged();
        }
        if (IsValid(Destination))
        {
            Destination->PublishContentChanged();
        }
    }

    if (!IsValid(this))
    {
        return true;
    }
    Pending.CompletionHandler.ExecuteIfBound(EProximaInventoryDurableTransferStatus::Committed, Receipt, NAME_None);
    if (IsValid(this))
    {
        NotifyTransferResolved(Request.OperationId, true, NAME_None, Record.StateVersion);
    }
    return true;
}

bool UProximaInventoryComponent::CaptureLootRecoveryDestinationOnServer(
    FGuid& OutDestinationId, uint64& OutContentRevision) const
{
    OutDestinationId.Invalidate();
    OutContentRevision = 0;
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() || bTransferInProgress ||
        !AuthenticatedParticipantId.IsValid())
    {
        return false;
    }
    const UProximaInventoryContainerComponent* Destination = FindContainer(PrimaryDestinationContainerId);
    if (!IsEligiblePrimaryDestination(Destination))
    {
        return false;
    }
    OutDestinationId = Destination->GetContainerId();
    OutContentRevision = Destination->GetContentRevision();
    return true;
}

bool UProximaInventoryComponent::ReconcileLootFromCurrentSnapshotOnServer(
    const FProximaInventoryDurableTransferRequest& Request,
    const FProximaInventoryDurableTransferReceipt& Receipt,
    const TArray<FProximaInventoryItem>& CurrentItems,
    const uint64 ExpectedDestinationRevision, FName& OutReason)
{
    OutReason = FName(TEXT("LootRecoveryUnavailable"));
    if (!IsInGameThread() || !IsValid(GetOwner()) || !GetOwner()->HasAuthority() || bTransferInProgress)
    {
        return false;
    }
    const FPendingDurableTransfer* PendingPtr = PendingDurableTransfers.Find(Request.OperationId);
    if (!PendingPtr)
    {
        OutReason = FName(TEXT("LootRecoveryPendingOperationUnavailable"));
        return false;
    }
    const FPendingDurableTransfer Pending = *PendingPtr;
    const FProximaInventoryDurableTransferRequest& Original = Pending.Request;
    if (Request.SchemaVersion != Original.SchemaVersion || Request.Participant != GetOwner() || Original.Participant != GetOwner() ||
        Request.ParticipantId.Value != AuthenticatedParticipantId.Value ||
        Request.ParticipantId.Value != Original.ParticipantId.Value ||
        Request.RaidInstanceId != RaidInstanceId || Request.RaidInstanceId != Original.RaidInstanceId ||
        Request.OperationId != Original.OperationId || Request.LootCustodyId != Original.LootCustodyId ||
        Request.ExpectedCustodyRevision != Original.ExpectedCustodyRevision ||
        Request.SourceContainerId != Original.SourceContainerId ||
        Request.DestinationContainerId != Original.DestinationContainerId ||
        !AreProximaInventoryItemsEqual(Request.Item, Original.Item) ||
        Receipt.OperationId != Request.OperationId || Receipt.LootCustodyId != Request.LootCustodyId ||
        Receipt.SourceContainerId != Request.SourceContainerId ||
        Receipt.DestinationContainerId != Request.DestinationContainerId ||
        Receipt.CommittedCustodyRevision <= Request.ExpectedCustodyRevision ||
        !AreProximaInventoryItemsEqual(Receipt.Item, Request.Item))
    {
        OutReason = FName(TEXT("LootRecoveryBindingMismatch"));
        return false;
    }

    FGuid DestinationId;
    uint64 CurrentRevision = 0;
    if (!CaptureLootRecoveryDestinationOnServer(DestinationId, CurrentRevision) ||
        DestinationId != Request.DestinationContainerId || CurrentRevision != ExpectedDestinationRevision)
    {
        OutReason = FName(TEXT("LootRecoveryInventoryChanged"));
        return false;
    }
    for (const TPair<FGuid, FAmmoReservation>& Reservation : AmmoReservations)
    {
        if (Reservation.Value.State == EReservationState::Reserved)
        {
            OutReason = FName(TEXT("LootRecoveryInventoryBusy"));
            return false;
        }
    }

    const UProximaInventoryContainerComponent* Destination = FindContainer(DestinationId);
    const FProximaInventoryItem* SnapshotClaimed = nullptr;
    TMap<FGuid, const FProximaInventoryItem*> SnapshotItems;
    for (const FProximaInventoryItem& Item : CurrentItems)
    {
        if (!Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() || Item.Quantity <= 0 ||
            Item.RaidInstanceId != RaidInstanceId || SnapshotItems.Contains(Item.InstanceId))
        {
            OutReason = FName(TEXT("LootRecoverySnapshotInvalid"));
            return false;
        }
        SnapshotItems.Add(Item.InstanceId, &Item);
        if (Item.InstanceId == Request.Item.InstanceId)
        {
            SnapshotClaimed = &Item;
        }
    }
    if (!SnapshotClaimed || !AreProximaInventoryItemsEqual(*SnapshotClaimed, Receipt.Item))
    {
        OutReason = FName(TEXT("LootRecoveryClaimNotCurrentlyCarried"));
        return false;
    }

    TSet<FGuid> LocalItemIds;
    for (const UProximaInventoryContainerComponent* Container : Containers)
    {
        if (!IsValid(Container) || !IsValid(Container->GetOwner()) || Container->IsLootClaimOnly())
        {
            continue;
        }
        if (!Container->CanParticipantAccess(GetOwner()) || Container->GetRaidInstanceId() != RaidInstanceId)
        {
            OutReason = FName(TEXT("LootRecoveryInventoryChanged"));
            return false;
        }
        for (const FProximaInventoryItem& Item : Container->GetItems())
        {
            const FProximaInventoryItem* const* SnapshotItem = SnapshotItems.Find(Item.InstanceId);
            if (LocalItemIds.Contains(Item.InstanceId) || !SnapshotItem ||
                !AreProximaInventoryItemsEqual(Item, **SnapshotItem) ||
                (Item.InstanceId == Request.Item.InstanceId && Container != Destination))
            {
                OutReason = FName(TEXT("LootRecoveryInventoryChanged"));
                return false;
            }
            LocalItemIds.Add(Item.InstanceId);
        }
    }
    for (const TPair<FGuid, const FProximaInventoryItem*>& Pair : SnapshotItems)
    {
        if (Pair.Key != Request.Item.InstanceId && !LocalItemIds.Contains(Pair.Key))
        {
            OutReason = FName(TEXT("LootRecoveryInventoryChanged"));
            return false;
        }
    }
    if (!ApplyCommittedLootTransferOnServer(Pending, Receipt))
    {
        OutReason = FName(TEXT("LootRecoveryLocalCommitPending"));
        return false;
    }
    OutReason = NAME_None;
    return true;
}


void UProximaInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME_CONDITION(UProximaInventoryComponent, PrimaryDestinationContainerId, COND_OwnerOnly);
}

void UProximaInventoryComponent::NotifyTransferResolved(const FGuid OperationId, const bool bAccepted, const FName Reason, const int64 InStateVersion)
{
    OnTransferResolved.Broadcast(OperationId, bAccepted, Reason, InStateVersion);
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        ClientTransferResolved(OperationId, bAccepted, Reason, InStateVersion);
    }
}

void UProximaInventoryComponent::ClientTransferResolved_Implementation(const FGuid OperationId, const bool bAccepted, const FName Reason, const int64 InStateVersion)
{
    OnTransferResolved.Broadcast(OperationId, bAccepted, Reason, InStateVersion);
}

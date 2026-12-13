#include "ProximaInventoryComponent.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Actor.h"
UProximaInventoryContainerComponent::UProximaInventoryContainerComponent()
{
    SetIsReplicatedByDefault(true);
}

bool UProximaInventoryContainerComponent::InitializeContainer(const FGuid& InContainerId, const FGuid& InRaidInstanceId, AActor* InContainerOwner)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !InContainerId.IsValid() || !InRaidInstanceId.IsValid() || !IsValid(InContainerOwner) || ContainerId.IsValid())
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
    if (!GetOwner() || !GetOwner()->HasAuthority() || ContainerId.IsValid() ||
        InMaxItemSlots < 1 || InMaxItemSlots > 100)
    {
        return false;
    }
    MaxItemSlots = InMaxItemSlots;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaInventoryContainerComponent::CanFitItemOnServer(const FProximaInventoryItem& Item) const
{
    return GetOwner() && GetOwner()->HasAuthority() && Item.InstanceId.IsValid() && !Item.DefinitionId.IsNone() &&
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

bool UProximaInventoryComponent::InitializeInventory(const FGuid& InRaidInstanceId)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !InRaidInstanceId.IsValid() || RaidInstanceId.IsValid())
    {
        return false;
    }
    RaidInstanceId = InRaidInstanceId;
    return true;
}

void UProximaInventoryComponent::SetTransferValidator(FProximaInventoryTransferValidator Validator)
{
    if (GetOwner() && GetOwner()->HasAuthority())
    {
        TransferValidator = MoveTemp(Validator);
    }
}

bool UProximaInventoryComponent::RegisterContainer(UProximaInventoryContainerComponent* Container)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !RaidInstanceId.IsValid() || !IsValid(Container) ||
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
        Containers.Add(Container);
    }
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
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress || !IsRegisterableContainer(Container) ||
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
    if (!GetOwner() || !GetOwner()->HasAuthority() || !PrimaryDestinationContainerId.IsValid())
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
    RevalidatePrimaryDestinationOnServer();
    if (!GetOwner() || !GetOwner()->HasAuthority() || !PrimaryDestinationContainerId.IsValid())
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
    if (!GetOwner() || !GetOwner()->HasAuthority() || DefinitionId.IsNone() || RequestedQuantity <= 0 || !OperationId.IsValid())
    {
        return false;
    }

    if (const FAmmoReservation* Existing = AmmoReservations.Find(OperationId))
    {
        if (Existing->DefinitionId != DefinitionId)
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
    Reservation.Quantity = Reserved;
    AmmoReservations.Add(OperationId, Reservation);
    OutReservedQuantity = Reserved;
    return true;
}

bool UProximaInventoryComponent::CommitAmmoReservation(const FGuid& OperationId, int32& OutCommittedQuantity)
{
    OutCommittedQuantity = 0;
    if (!GetOwner() || !GetOwner()->HasAuthority())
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
    if (!GetOwner() || !GetOwner()->HasAuthority())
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
    if (!IsInGameThread() || !GetOwner() || !GetOwner()->HasAuthority() || bTransferInProgress || LastTransferSequence == MAX_int64)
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
    FName& OutReason, int64& OutStateVersion, FProximaInventoryTransferValidator PreCommitValidator)
{
    OutReason = NAME_None;
    OutStateVersion = 0;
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
    if (bTransferInProgress)
    {
        OutReason = FName(TEXT("TransferInProgress"));
        return false;
    }
    RevalidatePrimaryDestinationOnServer();
    TGuardValue<bool> TransferGuard(bTransferInProgress, true);

    if (const FTransferRecord* Existing = TransferOperations.Find(OperationId))
    {
        const bool bSamePayload = Existing->SourceContainerId == SourceContainerId && Existing->DestinationContainerId == DestinationContainerId &&
            Existing->ItemInstanceId == ItemInstanceId && Existing->RequestSequence == RequestSequence;
        OutReason = bSamePayload ? Existing->Reason : FName(TEXT("IdempotencyPayloadMismatch"));
        OutStateVersion = Existing->StateVersion;
        return bSamePayload && Existing->bAccepted;
    }

    FTransferRecord Record;
    Record.SourceContainerId = SourceContainerId;
    Record.DestinationContainerId = DestinationContainerId;
    Record.ItemInstanceId = ItemInstanceId;
    Record.RequestSequence = RequestSequence;
    Record.Reason = NAME_None;

    UProximaInventoryContainerComponent* Source = FindContainer(SourceContainerId);
    UProximaInventoryContainerComponent* Destination = FindContainer(DestinationContainerId);
    const AActor* Participant = GetOwner();
    if (Source && Destination)
    {
        Record.StateVersion = FMath::Max(Source->StateVersion, Destination->StateVersion);
    }
    if (RequestSequence <= LastTransferSequence)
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
        else if (!IsValid(Participant) || !IsValid(Source) || !IsValid(Destination) || !IsValid(Source->GetOwner()) || !IsValid(Destination->GetOwner()) ||
            Source->StateVersion != SourceVersion || Destination->StateVersion != DestinationVersion ||
            !Source->CanParticipantAccess(Participant) || !Destination->CanParticipantAccess(Participant) ||
            !Destination->CanFitItemOnServer(Item))
        {
            Record.Reason = FName(TEXT("TransferStateChanged"));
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
        else
        {
            FProximaInventoryItem MovedItem = Item;
            MovedItem.TransferHistory.Add(OperationId);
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

    if (RequestSequence > LastTransferSequence)
    {
        LastTransferSequence = RequestSequence;
    }
    TransferOperations.Add(OperationId, Record);
    OutReason = Record.Reason;
    OutStateVersion = Record.StateVersion;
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

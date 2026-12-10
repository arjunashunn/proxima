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

bool UProximaInventoryContainerComponent::AddItem(const FProximaInventoryItem& Item)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() ||
        Item.Quantity <= 0 || !Item.RaidInstanceId.IsValid() || Item.RaidInstanceId != RaidInstanceId ||
        Items.ContainsByPredicate([&Item](const FProximaInventoryItem& Existing) { return Existing.InstanceId == Item.InstanceId; }))
    {
        return false;
    }

    Items.Add(Item);
    ++StateVersion;
    GetOwner()->ForceNetUpdate();
    return true;
}

bool UProximaInventoryContainerComponent::CanParticipantAccess(const AActor* Participant) const
{
    return IsValid(Participant) && (ContainerOwner == Participant || bAllowParticipantAccess);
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
        if (!IsValid(Container) || !Container->CanParticipantAccess(Participant))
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
        if (IsValid(Container) && Container->CanParticipantAccess(Participant))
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

    for (UProximaInventoryContainerComponent* Container : Containers)
    {
        if (!IsValid(Container) || !Container->CanParticipantAccess(Participant))
        {
            continue;
        }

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
            Container->GetOwner()->ForceNetUpdate();
        }
    }

    if (Remaining > 0)
    {
        return false;
    }
    Reservation->State = EReservationState::Committed;
    OutCommittedQuantity = Reservation->Quantity;
    return true;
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

void UProximaInventoryComponent::ServerTransferItem_Implementation(const FGuid SourceContainerId, const FGuid DestinationContainerId, const FGuid ItemInstanceId, const FGuid OperationId, const int64 RequestSequence)
{
    if (!GetOwner() || !GetOwner()->HasAuthority() || !OperationId.IsValid())
    {
        return;
    }

    if (const FTransferRecord* Existing = TransferOperations.Find(OperationId))
    {
        const bool bSamePayload = Existing->SourceContainerId == SourceContainerId && Existing->DestinationContainerId == DestinationContainerId &&
            Existing->ItemInstanceId == ItemInstanceId && Existing->RequestSequence == RequestSequence;
        NotifyTransferResolved(OperationId, bSamePayload && Existing->bAccepted, bSamePayload ? Existing->Reason : FName(TEXT("IdempotencyPayloadMismatch")), Existing->StateVersion);
        return;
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
    else if (Source->GetRaidInstanceId() != RaidInstanceId || Destination->GetRaidInstanceId() != RaidInstanceId || Source->GetRaidInstanceId() != Destination->GetRaidInstanceId())
    {
        Record.Reason = FName(TEXT("RaidMismatch"));
    }
    else if (!Source->CanParticipantAccess(Participant) || !Destination->CanParticipantAccess(Participant))
    {
        Record.Reason = FName(TEXT("Unauthorized"));
    }

    int32 ItemIndex = INDEX_NONE;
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
        if (!Item.RaidInstanceId.IsValid() || Item.RaidInstanceId != Source->GetRaidInstanceId() || Item.Quantity <= 0 || Item.DefinitionId.IsNone())
        {
            Record.Reason = FName(TEXT("InvalidItem"));
        }
        else if (!TransferValidator.IsBound())
        {
            Record.Reason = FName(TEXT("PolicyUnavailable"));
        }
        else if (!TransferValidator.Execute(Participant, Source, Destination, Item))
        {
            Record.Reason = FName(TEXT("TransferPolicyRejected"));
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
    NotifyTransferResolved(OperationId, Record.bAccepted, Record.Reason, Record.StateVersion);
}


void UProximaInventoryComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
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

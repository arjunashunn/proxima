#include "Loot/ProximaLootSource.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"

AProximaLootSource::AProximaLootSource()
{
	bReplicates = true;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("LootRoot")));
	Contents = CreateDefaultSubobject<UProximaInventoryContainerComponent>(TEXT("LootContents"));
	Contents->SetIsReplicated(false);
}

bool AProximaLootSource::InitializeLootOnServer(const FProximaInventoryItem& Item)
{
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	FGuid RaidId;
	if (!HasAuthority() || !IsValid(Contents) || !RaidState || !RaidState->RaidInstanceId.TryToGuid(RaidId) ||
		Item.RaidInstanceId != RaidId || !Item.InstanceId.IsValid() || Item.DefinitionId.IsNone() ||
		Item.Quantity <= 0 || Item.ProvenanceSource.IsNone() || !Item.TransferHistory.IsEmpty() ||
		Contents->GetContainerId().IsValid() || !GameMode ||
		!GameMode->IsLootItemDefinitionApprovedOnServer(Item.DefinitionId, Item.Quantity) ||
		!GameMode->ConfigureLootSourceOnServer(this))
	{
		return false;
	}
	const bool bInitialized = GameMode->RegisterLootInstanceOnServer(RaidId, Item.InstanceId) &&
		Contents->MarkLootClaimOnly() && Contents->InitializeContainer(FGuid::NewGuid(), RaidId, this) && Contents->AddItem(Item);
	if (bInitialized)
	{
		ContentsChangedHandle = Contents->OnContentChanged().AddUObject(this, &AProximaLootSource::HandleContentsChanged);
	}
	return bInitialized;
}

void AProximaLootSource::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (IsValid(Contents) && ContentsChangedHandle.IsValid())
	{
		Contents->OnContentChanged().Remove(ContentsChangedHandle);
		ContentsChangedHandle.Reset();
	}
	BrowseSnapshots.Reset();
	Super::EndPlay(EndPlayReason);
}

void AProximaLootSource::SetLootAccessValidator(FProximaLootAccessValidator Validator)
{
	if (HasAuthority())
	{
		AccessValidator = MoveTemp(Validator);
	}
}

bool AProximaLootSource::IsParticipantAllowed(const APawn* Participant) const
{
	const AProximaGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AProximaGameMode>() : nullptr;
	const AProximaGameState* RaidState = GetWorld() ? GetWorld()->GetGameState<AProximaGameState>() : nullptr;
	FGuid RaidId;
	if (!HasAuthority() || !IsValid(Participant) || Participant->GetWorld() != GetWorld() ||
		!IsValid(Contents) || !Contents->GetContainerId().IsValid() || !RaidState ||
		!RaidState->RaidInstanceId.TryToGuid(RaidId) || Contents->GetRaidInstanceId() != RaidId ||
		!GameMode || !GameMode->IsActiveParticipant(Participant) || !AccessValidator.IsBound())
	{
		return false;
	}

	// The policy is server-bound; recheck authoritative state after calling it.
	return AccessValidator.Execute(Participant, this) && IsValid(this) && IsValid(Participant) && IsValid(Contents) &&
		IsValid(GameMode) && IsValid(RaidState) &&
		GameMode->IsActiveParticipant(Participant) && RaidState->RaidInstanceId.TryToGuid(RaidId) &&
		Contents->GetRaidInstanceId() == RaidId;
}

bool AProximaLootSource::SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId,
	TArray<FProximaLootViewItem>& OutItems, FGuid& OutSnapshotId)
{
	OutItems.Reset();
	OutSnapshotId.Invalidate();
	if (!SessionId.IsValid() || !IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this) || !IsParticipantAllowed(Participant) ||
		!IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this))
	{
		return false;
	}

	FProximaLootBrowseSnapshot Snapshot;
	Snapshot.SessionId = SessionId;
	Snapshot.SnapshotId = FGuid::NewGuid();
	Snapshot.ContentRevision = Contents->GetContentRevision();
	for (const FProximaInventoryItem& Item : Contents->GetItems())
	{
		if (!Item.InstanceId.IsValid())
		{
			OutItems.Reset();
			return false;
		}
		Snapshot.ItemIds.Add(Item.InstanceId);
		FProximaLootViewItem& ViewItem = OutItems.AddDefaulted_GetRef();
		ViewItem.ItemId = Item.InstanceId;
		ViewItem.DefinitionId = Item.DefinitionId;
		ViewItem.Quantity = Item.Quantity;
	}
	if (!IsParticipantAllowed(Participant) || !IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!Interaction->IsTargetReachableOnServer(this) ||
		Contents->GetContentRevision() != Snapshot.ContentRevision)
	{
		OutItems.Reset();
		return false;
	}

	BrowseSnapshots.Add(TWeakObjectPtr<AActor>(Participant), MoveTemp(Snapshot));
	OutSnapshotId = BrowseSnapshots.FindChecked(TWeakObjectPtr<AActor>(Participant)).SnapshotId;
	return true;
}

bool AProximaLootSource::IsBrowseSnapshotCurrent(APawn* Participant, UProximaInteractionComponent* Interaction,
	const FGuid& SessionId, const FGuid& SnapshotId) const
{
	if (!HasAuthority() || !IsValid(Contents) || !SessionId.IsValid() || !SnapshotId.IsValid())
	{
		return false;
	}
	const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(TWeakObjectPtr<AActor>(Participant));
	if (!Snapshot || Snapshot->SessionId != SessionId || Snapshot->SnapshotId != SnapshotId ||
		Contents->GetContentRevision() != Snapshot->ContentRevision ||
		Snapshot->ItemIds.Num() != Contents->GetItems().Num() ||
		!IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		Interaction->InteractionSessionId != SessionId || !Interaction->IsAuthoritySessionBound() ||
		!Interaction->IsTargetReachableOnServer(const_cast<AProximaLootSource*>(this)))
	{
		return false;
	}
	return IsParticipantAllowed(Participant) && IsValid(Interaction) && Interaction->GetOwner() == Participant &&
		Interaction->InteractionSessionId == SessionId && Interaction->IsAuthoritySessionBound() &&
		Interaction->IsTargetReachableOnServer(const_cast<AProximaLootSource*>(this));
}

void AProximaLootSource::ForgetBrowseSnapshot(APawn* Participant, UProximaInteractionComponent* Interaction, const FGuid& SessionId)
{
	if (!IsValid(Participant) || !IsValid(Interaction) || Interaction->GetOwner() != Participant)
	{
		return;
	}
	const TWeakObjectPtr<AActor> Key(Participant);
	if (const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(Key))
	{
		if (!SessionId.IsValid() || Snapshot->SessionId == SessionId)
		{
			BrowseSnapshots.Remove(Key);
		}
	}
}

bool AProximaLootSource::TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
	const FGuid& ItemId, const FGuid& SnapshotId, const FGuid& OperationId,
	FName& OutReason)
{
	OutReason = FName(TEXT("Unavailable"));
	const FProximaLootBrowseSnapshot* Snapshot = BrowseSnapshots.Find(TWeakObjectPtr<AActor>(Participant));
	if (!IsValid(Interaction) || Interaction->GetOwner() != Participant || !ItemId.IsValid() ||
		!SnapshotId.IsValid() || !OperationId.IsValid() || !Snapshot || !Snapshot->ItemIds.Contains(ItemId) ||
		!IsBrowseSnapshotCurrent(Participant, Interaction, Interaction->InteractionSessionId, SnapshotId))
	{
		return false;
	}
	if (!Contents->GetItems().ContainsByPredicate([&ItemId](const FProximaInventoryItem& Item) { return Item.InstanceId == ItemId; }))
	{
		return false;
	}

	UProximaInventoryComponent* Inventory = Participant->FindComponentByClass<UProximaInventoryComponent>();
	FGuid DestinationId;
	int64 RequestSequence = -1;
	if (!IsValid(Inventory) || !Inventory->ResolvePrimaryDestinationOnServer(DestinationId) ||
		!Inventory->RegisterContainer(Contents) ||
		!Inventory->GetNextTransferSequenceOnServer(RequestSequence) || !Contents->BeginLootClaim(Participant))
	{
		return false;
	}

	FProximaInventoryTransferValidator PreCommit = FProximaInventoryTransferValidator::CreateLambda(
		[this, Participant, Interaction, SnapshotId, Inventory](const AActor* TransferParticipant, const UProximaInventoryContainerComponent* Source,
			const UProximaInventoryContainerComponent* Destination, const FProximaInventoryItem& Item)
		{
			FGuid CurrentDestinationId;
			return TransferParticipant == Participant && Source == Contents && Destination != Contents &&
				IsValid(Interaction) && Interaction->GetOwner() == Participant &&
				IsBrowseSnapshotCurrent(Participant, Interaction, Interaction->InteractionSessionId, SnapshotId) &&
				IsValid(Inventory) && IsValid(Destination) &&
				Inventory->ResolvePrimaryDestinationOnServer(CurrentDestinationId) &&
				Destination->GetContainerId() == CurrentDestinationId;
		});
	int64 StateVersion = 0;
	const bool bTransferred = Inventory->TransferItemOnServer(Contents->GetContainerId(), DestinationId, ItemId,
		OperationId, RequestSequence, OutReason, StateVersion, MoveTemp(PreCommit));
	if (IsValid(Contents))
	{
		Contents->EndLootClaim();
	}
	return bTransferred;
}

void AProximaLootSource::HandleContentsChanged(UProximaInventoryContainerComponent* Container, uint64 Revision)
{
	if (Container != Contents || !HasAuthority())
	{
		return;
	}
	TArray<TWeakObjectPtr<AActor>> Participants;
	BrowseSnapshots.GetKeys(Participants);
	for (const TWeakObjectPtr<AActor>& ParticipantKey : Participants)
	{
		APawn* Participant = Cast<APawn>(ParticipantKey.Get());
		UProximaInteractionComponent* Interaction = IsValid(Participant)
			? Participant->FindComponentByClass<UProximaInteractionComponent>() : nullptr;
		if (IsValid(Interaction))
		{
			Interaction->InvalidateLootBrowseSnapshot(this);
		}
		else
		{
			BrowseSnapshots.Remove(ParticipantKey);
		}
	}
}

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
		Contents->GetContainerId().IsValid())
	{
		return false;
	}
	return GameMode && GameMode->RegisterLootInstanceOnServer(RaidId, Item.InstanceId) && Contents->MarkLootClaimOnly() &&
		Contents->InitializeContainer(FGuid::NewGuid(), RaidId, this) && Contents->AddItem(Item);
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

bool AProximaLootSource::SearchOnServer(APawn* Participant, UProximaInteractionComponent* Interaction, TArray<FProximaInventoryItem>& OutItems)
{
	OutItems.Reset();
	if (!IsValid(Interaction) || Interaction->GetOwner() != Participant ||
		!IsParticipantAllowed(Participant) || !Interaction->IsTargetReachableOnServer(this))
	{
		return false;
	}
	Searchers.Add(TWeakObjectPtr<AActor>(Participant));
	OutItems = Contents->GetItems();
	return true;
}

bool AProximaLootSource::TakeOnServer(APawn* Participant, UProximaInteractionComponent* Interaction,
	const FGuid& ItemId, const FGuid& DestinationId, const FGuid& OperationId,
	FName& OutReason)
{
	OutReason = FName(TEXT("Unavailable"));
	if (!IsValid(Interaction) || Interaction->GetOwner() != Participant || !ItemId.IsValid() ||
		!DestinationId.IsValid() || !OperationId.IsValid() || !Searchers.Contains(TWeakObjectPtr<AActor>(Participant)) ||
		!IsParticipantAllowed(Participant) || !Interaction->IsTargetReachableOnServer(this))
	{
		return false;
	}
	if (!Contents->GetItems().ContainsByPredicate([&ItemId](const FProximaInventoryItem& Item) { return Item.InstanceId == ItemId; }))
	{
		return false;
	}

	UProximaInventoryComponent* Inventory = Participant->FindComponentByClass<UProximaInventoryComponent>();
	int64 RequestSequence = -1;
	if (!IsValid(Inventory) || !Inventory->RegisterContainer(Contents) ||
		!Inventory->GetNextTransferSequenceOnServer(RequestSequence) || !Contents->BeginLootClaim(Participant))
	{
		return false;
	}

	FProximaInventoryTransferValidator PreCommit = FProximaInventoryTransferValidator::CreateLambda(
		[this, Participant, Interaction](const AActor* TransferParticipant, const UProximaInventoryContainerComponent* Source,
			const UProximaInventoryContainerComponent* Destination, const FProximaInventoryItem& Item)
		{
			return TransferParticipant == Participant && Source == Contents && Destination != Contents &&
				IsValid(Interaction) && Interaction->GetOwner() == Participant &&
				IsParticipantAllowed(Participant) && Interaction->IsTargetReachableOnServer(this);
		});
	int64 StateVersion = 0;
	const bool bTransferred = Inventory->TransferItemOnServer(Contents->GetContainerId(), DestinationId, ItemId,
		OperationId, RequestSequence, OutReason, StateVersion, MoveTemp(PreCommit));
	Contents->EndLootClaim();
	return bTransferred;
}

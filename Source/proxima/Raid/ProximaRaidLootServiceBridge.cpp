#include "Raid/ProximaRaidLootServiceBridge.h"

#include "Async/Async.h"
#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Interaction/ProximaInteractionComponent.h"
#include "Inventory/ProximaInventoryComponent.h"
#include "Loot/ProximaLootSource.h"
#include "Player/ProximaCharacter.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Raid/ProximaRaidMapCatalog.h"

namespace
{
	bool ResolveClaimAuthority(AProximaGameMode* GameMode, AProximaCharacter* Character,
		const FProximaParticipantId& ExpectedParticipantId,
		const FProximaInventoryDurableTransferRequest& Request, FName& OutMapId)
	{
		OutMapId = NAME_None;
		if (!IsValid(GameMode) || !GameMode->HasAuthority() || !IsValid(Character) ||
			Request.SchemaVersion != 1 || Request.Participant != Character ||
			!GameMode->IsActiveParticipant(Character) ||
			Request.ParticipantId.Value != ExpectedParticipantId.Value ||
			!Request.OperationId.IsValid() || !Request.LootCustodyId.IsValid() ||
			!Request.SourceContainerId.IsValid() || !Request.DestinationContainerId.IsValid() ||
			!Request.RaidInstanceId.IsValid() || Request.Item.RaidInstanceId != Request.RaidInstanceId ||
			(Request.Item.ProvenanceSource.ToString() != TEXT("NpcEquipment") &&
				Request.Item.ProvenanceSource.ToString() != TEXT("WorldLoot")) ||
			Request.Item.TransferHistory.Num() != 1 || Request.Item.TransferHistory[0] != Request.OperationId ||
			!GameMode->IsLootItemDefinitionApprovedOnServer(Request.Item.DefinitionId, Request.Item.Quantity))
		{
			return false;
		}

		FProximaParticipantId ResolvedParticipantId;
		FProximaNpcDeathInstigatorResolver IdentityResolver = GameMode->MakeNpcDeathInstigatorResolverOnServer();
		if (!IdentityResolver.IsBound() || !IdentityResolver.Execute(Character, ResolvedParticipantId) ||
			ResolvedParticipantId.Value != ExpectedParticipantId.Value)
		{
			return false;
		}

		UWorld* World = GameMode->GetWorld();
		AProximaGameState* State = World ? World->GetGameState<AProximaGameState>() : nullptr;
		UProximaInventoryComponent* Inventory = Character->GetInventoryComponent();
		UProximaInventoryContainerComponent* Destination = Character->GetRaidInventoryDestination();
		UProximaInteractionComponent* Interaction = Character->GetInteractionComponent();
		FGuid CurrentRaidId;
		FGuid DestinationId;
		if (!World || Character->GetWorld() != World || World->GetAuthGameMode() != GameMode ||
			!State || State->RaidPhase != EProximaRaidPhase::Active ||
			!State->RaidInstanceId.TryToGuid(CurrentRaidId) || CurrentRaidId != Request.RaidInstanceId ||
			!IsValid(Inventory) || Inventory->GetRaidInstanceId() != CurrentRaidId ||
			!Inventory->ResolvePrimaryDestinationOnServer(DestinationId) ||
			DestinationId != Request.DestinationContainerId || !IsValid(Destination) ||
			Destination->GetOwner() != Character || Destination->GetContainerId() != DestinationId ||
			!IsValid(Interaction) || !World->GetOutermost() ||
			!UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(World->GetOutermost()->GetName(), OutMapId))
		{
			return false;
		}

		for (TActorIterator<AProximaLootSource> It(World); It; ++It)
		{
			AProximaLootSource* Source = *It;
			if (!IsValid(Source) || !Source->HasAuthority() ||
				Source->GetLootCustodyId() != Request.LootCustodyId ||
				Source->GetLootCustodyRevision() != Request.ExpectedCustodyRevision ||
				Source->GetLootRaidInstanceId() != CurrentRaidId ||
				!Interaction->IsTargetReachableOnServer(Source))
			{
				continue;
			}
			const UProximaInventoryContainerComponent* Contents =
				Source->FindComponentByClass<UProximaInventoryContainerComponent>();
			if (!IsValid(Contents) || Contents->GetContainerId() != Request.SourceContainerId)
			{
				continue;
			}
			return Contents->GetItems().ContainsByPredicate([&Request](const FProximaInventoryItem& Item)
			{
				return Item.InstanceId == Request.Item.InstanceId &&
					Item.DefinitionId == Request.Item.DefinitionId && Item.Quantity == Request.Item.Quantity &&
					Item.RaidInstanceId == Request.RaidInstanceId &&
					Item.ProvenanceSource == Request.Item.ProvenanceSource && Item.TransferHistory.IsEmpty();
			});
		}
		return false;
	}
}

bool ProximaRaidServices::BindDurableLootTransfer(
	AProximaGameMode* GameMode, AProximaCharacter* Character,
	const FProximaParticipantId& AuthenticatedParticipantId)
{
	UProximaInventoryComponent* Inventory = IsValid(Character) ? Character->GetInventoryComponent() : nullptr;
	if (!IsValid(GameMode) || !GameMode->HasAuthority() || !IsValid(Inventory) ||
		!Inventory->SetAuthenticatedParticipantIdOnServer(AuthenticatedParticipantId))
	{
		return false;
	}
	const TWeakObjectPtr<AProximaGameMode> WeakGameMode(GameMode);
	const TWeakObjectPtr<AProximaCharacter> WeakCharacter(Character);
	if (!Inventory->SetDurableTransferCommitterOnServer(FProximaInventoryDurableTransferCommitter::CreateLambda(
		[WeakGameMode, WeakCharacter, AuthenticatedParticipantId](
			const FProximaInventoryDurableTransferRequest& Request,
			FProximaInventoryDurableTransferCompletion Completion)
		{
			AProximaGameMode* Mode = WeakGameMode.Get();
			AProximaCharacter* Participant = WeakCharacter.Get();
			FName MapId;
			if (!Completion.IsBound() ||
				!ResolveClaimAuthority(Mode, Participant, AuthenticatedParticipantId, Request, MapId))
			{
				return false;
			}
			UGameInstance* Instance = Mode->GetGameInstance();
			UProximaGameApiSubsystem* Api = Instance ? Instance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
			if (!Api)
			{
				return false;
			}
			FString FailureReason;
			return Api->ClaimLootCustodyItem(MapId.ToString(),
				Request.LootCustodyId.ToString(EGuidFormats::DigitsLower), AuthenticatedParticipantId,
				Request.OperationId, Request.ExpectedCustodyRevision, Request.SourceContainerId,
				Request.DestinationContainerId, Request.Item,
				FProximaGameApiCompletion::CreateLambda(
					[Request, Completion](const FProximaGameApiResponse& Response)
					{
						FProximaInventoryDurableTransferReceipt Receipt;
						EProximaInventoryDurableTransferStatus Status =
							EProximaInventoryDurableTransferStatus::RetryableFailure;
						if (Response.bSucceeded)
						{
							double Revision = 0.0;
							bool bReplayed = false;
							if (Response.Body.IsValid() &&
								Response.Body->TryGetNumberField(TEXT("committed_custody_revision"), Revision) &&
								Response.Body->TryGetBoolField(TEXT("replayed"), bReplayed))
							{
								Receipt.OperationId = Request.OperationId;
								Receipt.LootCustodyId = Request.LootCustodyId;
								Receipt.SourceContainerId = Request.SourceContainerId;
								Receipt.DestinationContainerId = Request.DestinationContainerId;
								Receipt.Item = Request.Item;
								Receipt.CommittedCustodyRevision = static_cast<uint64>(Revision);
								Receipt.bReplayed = bReplayed;
								Status = EProximaInventoryDurableTransferStatus::Committed;
							}
						}
						const auto Deliver = [Completion, Status, Receipt]()
						{
							Completion.ExecuteIfBound(Status, Receipt);
						};
						if (IsInGameThread())
						{
							Deliver();
						}
						else
						{
							AsyncTask(ENamedThreads::GameThread, Deliver);
						}
					}),
				FailureReason);
		}))) return false;
	Inventory->OnDurableLootTransferApplied().AddWeakLambda(GameMode,
		[WeakGameMode, WeakCharacter, AuthenticatedParticipantId](
			const FProximaInventoryDurableTransferRequest& Request,
			const FProximaInventoryDurableTransferReceipt& Receipt)
		{
			AProximaGameMode* Mode = WeakGameMode.Get();
			AProximaCharacter* Participant = WeakCharacter.Get();
			if (!IsInGameThread() || !IsValid(Mode) || !Mode->HasAuthority() || !IsValid(Participant) ||
				Request.Participant != Participant || !Mode->IsActiveParticipant(Participant) ||
				Request.ParticipantId.Value != AuthenticatedParticipantId.Value ||
				Request.OperationId != Receipt.OperationId || Request.LootCustodyId != Receipt.LootCustodyId ||
				Request.SourceContainerId != Receipt.SourceContainerId ||
				Request.DestinationContainerId != Receipt.DestinationContainerId ||
				Request.Item.InstanceId != Receipt.Item.InstanceId) return;
			Mode->RecordAppliedLootTransferOnServer(Request);
		});
	Inventory->OnLootRecoveryNeeded().AddWeakLambda(GameMode,
		[WeakGameMode, WeakCharacter](const FGuid OperationId, const FGuid ItemId)
		{
			if (AProximaGameMode* Mode = WeakGameMode.Get())
				Mode->RequestLiveLootClaimRecoveryOnServer(WeakCharacter.Get(), OperationId, ItemId);
		});
	return true;
}

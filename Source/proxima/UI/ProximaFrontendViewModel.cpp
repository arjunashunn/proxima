#include "UI/ProximaFrontendViewModel.h"
#include "Raid/ProximaGameState.h"
#include "UI/ProximaFrontendLayout.h"

FProximaFrontendTerminalView FProximaFrontendTerminalView::FromState(
	const AProximaGameState* State, const FProximaRaidResult* PlayerResult)
{
	FProximaFrontendTerminalView View;
	if (!IsValid(State) || (State->FrontendMode != EProximaFrontendMode::Results &&
		State->FrontendMode != EProximaFrontendMode::Rejected))
	{
		return View;
	}
	View.bVisible = true;
	View.bRejected = State->FrontendMode == EProximaFrontendMode::Rejected;
	View.Title = View.bRejected ? TEXT("RAID STARTUP REJECTED") : TEXT("SESSION RESULTS");
	if (View.bRejected)
	{
		View.Status = State->FrontendFailureReason.IsEmpty()
			? FString(TEXT("The server did not provide a failure reason.")) : State->FrontendFailureReason.Left(180);
	}
	else
	{
		View.Status = State->FrontendStatusMessage.IsEmpty()
			? FString(TEXT("The server reports this session has reached results.")) : State->FrontendStatusMessage.Left(256);
		View.Outcome = TEXT("Player outcome unavailable or awaiting replication.");
		if (PlayerResult && PlayerResult->SchemaVersion == 1 && PlayerResult->ResultVersion == 1 &&
			PlayerResult->FinalizedSequence > 0 && PlayerResult->IdempotencyKey.IsValid() &&
			PlayerResult->ParticipantId.IsValid() && PlayerResult->RaidInstanceId.IsValid() &&
			State->RaidInstanceId.IsValid() && PlayerResult->RaidInstanceId.Value == State->RaidInstanceId.Value)
		{
			switch (PlayerResult->Outcome)
			{
			case EProximaRaidOutcome::Extracted: View.Outcome = TEXT("Outcome: extracted"); break;
			case EProximaRaidOutcome::Killed: View.Outcome = TEXT("Outcome: killed"); break;
			case EProximaRaidOutcome::Abandoned: View.Outcome = TEXT("Outcome: abandoned"); break;
			case EProximaRaidOutcome::Disconnected: View.Outcome = TEXT("Outcome: disconnected"); break;
			case EProximaRaidOutcome::Aborted: View.Outcome = TEXT("Outcome: aborted"); break;
			case EProximaRaidOutcome::ServerStopped: View.Outcome = TEXT("Outcome: server stopped"); break;
			default: break;
			}
		}
		View.ItemDetails = TEXT("Retained/lost item details are unavailable.");
	}
	return View;
}

void FProximaFrontendViewModel::ClearData()
{
	DiscardConfirmation.Reset();
	++FrontendRequestGeneration;
	bFrontendRequestPending = false;
	bFrontendDataAvailable = false;
	bFrontendRaidMapsAvailable = false;
	bFrontendProfileEdited = false;
	FrontendProfile = FProximaFrontendProfile();
	FrontendMissions = FProximaFrontendMissions();
	FrontendRaidMaps = FProximaFrontendRaidMapChoices();
	SecurityStatus = FProximaFrontendSecurityStatus();
	PendingMissionRetry.bConfirmRetry = false;
	bMissionRetryDispatch = false;
	bMissionViewStale = false;
	bMissionAcceptanceNeedsRefresh = false;
	CatalogStatus.Reset();
	FrontendItemOffset = 0;
	SelectedStashItem = INDEX_NONE;
	FrontendObjectiveOffset = 0;
	ConfirmedSlots.Reset();
}

void FProximaFrontendViewModel::BeginRequest(const FString& Feedback)
{
	++FrontendRequestGeneration;
	bFrontendRequestPending = true;
	PrimaryMenuFeedback = Feedback;
}

bool FProximaFrontendViewModel::IsCurrentRequest(uint64 Generation, bool bVisible) const
{
	return bVisible && bFrontendRequestPending && FrontendRequestGeneration == Generation;
}

void FProximaFrontendViewModel::HandleDispatchFailure(bool bQueued, uint64 Generation, const FString& Feedback)
{
	if (!bQueued && bFrontendRequestPending && FrontendRequestGeneration == Generation)
	{
		bFrontendRequestPending = false;
		PrimaryMenuFeedback = Feedback;
	}
}

void FProximaFrontendViewModel::FinishRaidTravelDispatch(bool bAccepted)
{
	if (!bAccepted && PrimaryMenuState.Page == EProximaPrimaryMenuPage::Loading && !bFrontendTravelFailureObserved)
	{
		PrimaryMenuFeedback = TEXT("The host could not confirm travel. The request outcome is unconfirmed; do not retry before recovery.");
	}
}

void FProximaFrontendViewModel::FinishReturnTravelDispatch(bool bAccepted)
{
	if (!bAccepted && bFrontendReturnTravelPending && !bFrontendTravelFailureObserved)
	{
		PrimaryMenuFeedback = TEXT("The host could not confirm return travel. The outcome is unconfirmed; do not retry before recovery.");
	}
}

FString FProximaFrontendViewModel::MissionAcceptanceFailure(const FProximaGameApiResponse& Response)
{
	if (Response.ErrorCode == FName(TEXT("ACCOUNT_IDENTITY_MISMATCH")) ||
		Response.ErrorCode == FName(TEXT("ACCOUNT_OR_MISSION_MISMATCH")))
	{
		return TEXT("Account or mission changed; prior acceptance is unconfirmed. Refresh the provider view.");
	}
	if (Response.HttpStatus == 409 && Response.ErrorCode == FName(TEXT("SECURITY_PROBATION_ACTIVE")))
	{
		return TEXT("This attempt was denied: security probation active. An earlier attempt may remain unconfirmed.");
	}
	if (Response.ErrorCode == FName(TEXT("SECURITY_PROBATION_UNAVAILABLE")))
	{
		return TEXT("Security status could not be verified. Acceptance remains unconfirmed; retry the same request or refresh.");
	}
	return TEXT("Mission acceptance unconfirmed; it may have completed. Retry the same request or refresh.");
}

FString FProximaFrontendViewModel::MissionReceiptText(const FProximaMissionReceipt& Receipt)
{
	if (Receipt.Outcome == EProximaMissionReceiptOutcome::Accepted)
	{
		return Receipt.bReplayed
			? TEXT("Prior mission acceptance confirmed by replay. Refresh the provider view.")
			: TEXT("Mission acceptance confirmed. Refresh the provider view.");
	}
	if (Receipt.Outcome == EProximaMissionReceiptOutcome::Denied)
	{
		if (Receipt.DenialReason == TEXT("AlreadyActive"))
		{
			return TEXT("Mission not accepted: already active. Refresh the provider view.");
		}
		if (Receipt.DenialReason == TEXT("PrerequisitesNotMet"))
		{
			return TEXT("Mission not accepted: prerequisites not met. Refresh the provider view.");
		}
		return TEXT("Mission not accepted. Refresh the provider view.");
	}
	return TEXT("Mission acceptance unconfirmed; it may have completed. Retry the same request or refresh.");
}

bool FProximaFrontendViewModel::ApplySecurityResponse(const FProximaGameApiResponse& Response,
	uint64 Generation, const FString& AccountId, bool bVisible)
{
	if (!bVisible || Generation != FrontendRequestGeneration || !bFrontendDataAvailable ||
		PrimaryMenuState.Page != EProximaPrimaryMenuPage::MissionProviders ||
		AccountId.IsEmpty() || FrontendMissions.AccountId != AccountId)
	{
		return false;
	}
	SecurityStatus.Probation = EProximaFrontendProbation::Unknown;
	if (Response.bSucceeded)
	{
		SecurityStatus.Read(Response.Body, AccountId);
	}
	return true;
}

bool FProximaFrontendViewModel::CanAcceptSelectedMission() const
{
	if (bFrontendRequestPending || bMissionAcceptanceNeedsRefresh ||
		PendingMissionRetry.IsPending() || !bFrontendDataAvailable ||
		SecurityStatus.Probation == EProximaFrontendProbation::Active ||
		!FrontendMissions.Missions.IsValidIndex(FrontendItemOffset))
	{
		return false;
	}
	return FrontendMissions.Missions[FrontendItemOffset].Availability == EProximaMissionAvailability::Available;
}

bool FProximaFrontendViewModel::CanRetryMissionAcceptance() const
{
	return !bFrontendRequestPending && bFrontendDataAvailable &&
		PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders &&
		PendingMissionRetry.MatchesView(FrontendMissions.AccountId, FrontendMissions.ProviderId);
}

bool FProximaFrontendViewModel::PrepareMissionRetry()
{
	bMissionRetryDispatch = false;
	if (!PendingMissionRetry.IsPending())
	{
		PendingMissionRetry.bConfirmRetry = false;
		PrimaryMenuFeedback = TEXT("No pending acceptance is tracked in this view.");
		return false;
	}
	if (!CanRetryMissionAcceptance())
	{
		PendingMissionRetry.bConfirmRetry = false;
		PrimaryMenuFeedback = TEXT("Refresh the original account and provider view before retrying this acceptance.");
		return false;
	}
	if (!PendingMissionRetry.bConfirmRetry)
	{
		PendingMissionRetry.bConfirmRetry = true;
		PrimaryMenuFeedback = TEXT("Retry the previous acceptance? It may still complete. Repeat to confirm.");
		return false;
	}
	PendingMissionRetry.bConfirmRetry = false;
	bMissionRetryDispatch = true;
	return true;
}

void FProximaFrontendViewModel::ApplyDataResponse(
	const FProximaGameApiResponse& Response, bool bProfile, bool bPreserveEditsOnFailure)
{
	const TArray<FString> PreviousSlots = bProfile && bPreserveEditsOnFailure
		? FrontendProfile.EditableSlotIds() : TArray<FString>();
	const int32 PreviousOption = PrimaryMenuState.SelectedOption;
	const FString PreviousSlot = PreviousSlots.IsValidIndex(PreviousOption) ? PreviousSlots[PreviousOption] : FString();
	const FString PreviousItem = bProfile && bPreserveEditsOnFailure && FrontendProfile.Stash.IsValidIndex(SelectedStashItem)
		? FrontendProfile.Stash[SelectedStashItem].InstanceId : FString();
	const int32 PreviousOffset = FrontendItemOffset;
	bFrontendRequestPending = false;
	if (!Response.bSucceeded)
	{
		if (!bPreserveEditsOnFailure)
		{
			bFrontendDataAvailable = false;
			bFrontendProfileEdited = false;
		}
		const FString Message = Response.ErrorMessage.IsEmpty() ? TEXT("Game service rejected the request.") : Response.ErrorMessage.Left(160);
		PrimaryMenuFeedback = FString::Printf(TEXT("%s%s%s"),
			*Message, Response.CorrelationId.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (Ref: %s)"), *Response.CorrelationId.Left(64)),
			bPreserveEditsOnFailure ? TEXT(" Save was not confirmed; refresh on conflict or retry your edits.")
				: Response.bRetryable ? TEXT(" Enter retries.") : TEXT(" Check configuration; Enter retries."));
		return;
	}
	bFrontendProfileEdited = false;
	bFrontendDataAvailable = bProfile ? FrontendProfile.Read(Response.Body) : FrontendMissions.Read(Response.Body);
	PrimaryMenuState.SelectedOption = 0;
	if (!bFrontendDataAvailable)
	{
		PrimaryMenuFeedback = TEXT("Game service returned an invalid response. Enter retries.");
		return;
	}
	if (bProfile)
	{
		ConfirmedSlots = FrontendProfile.Slots;
		SelectedStashItem = INDEX_NONE;
		FrontendItemOffset = 0;
		if (bPreserveEditsOnFailure)
		{
			const TArray<FString> NewSlots = FrontendProfile.EditableSlotIds();
			if (!PreviousSlot.IsEmpty())
			{
				const int32 NewSelection = NewSlots.IndexOfByKey(PreviousSlot);
				PrimaryMenuState.SelectedOption = NewSelection == INDEX_NONE ? 0 : NewSelection;
			}
			else if (PreviousOption == PreviousSlots.Num() || PreviousOption == PreviousSlots.Num() + 1)
			{
				PrimaryMenuState.SelectedOption = NewSlots.Num() + PreviousOption - PreviousSlots.Num();
			}
			FrontendItemOffset = FMath::Clamp(PreviousOffset, 0,
				FMath::Max(0, FrontendProfile.Stash.Num() - FProximaFrontendLayout::StashPageSize));
			if (!PreviousItem.IsEmpty())
			{
				SelectedStashItem = FrontendProfile.Stash.IndexOfByPredicate(
					[&PreviousItem](const FProximaFrontendItem& Item) { return Item.InstanceId == PreviousItem; });
				if (SelectedStashItem != INDEX_NONE)
				{
					FrontendItemOffset = FMath::Clamp(FrontendItemOffset,
						FMath::Max(0, SelectedStashItem - FProximaFrontendLayout::StashPageSize + 1), SelectedStashItem);
				}
			}
		}
	}
	if (!bProfile && FrontendMissions.bHasSecurityProbation)
	{
		SecurityStatus = FrontendMissions.EmbeddedSecurityStatus;
	}
	PrimaryMenuFeedback = bProfile
		? TEXT("Profile loaded from service. Changes are saved only after confirmation.")
		: TEXT("Mission provider data loaded.");
}

void FProximaFrontendViewModel::AdjustSlot(int32 Direction)
{
	if (bFrontendRequestPending ||
		PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout || !bFrontendDataAvailable || Direction == 0)
	{
		return;
	}
	const TArray<FString> SlotIds = FrontendProfile.EditableSlotIds();
	if (!SlotIds.IsValidIndex(PrimaryMenuState.SelectedOption) &&
		PrimaryMenuState.SelectedOption != SlotIds.Num())
	{
		return;
	}
	if (FrontendProfile.Stash.IsEmpty())
	{
		PrimaryMenuFeedback = TEXT("No stash items available to select.");
		return;
	}
	const int32 Next = SelectedStashItem == INDEX_NONE
		? (Direction > 0 ? 0 : FrontendProfile.Stash.Num() - 1)
		: FMath::Clamp(SelectedStashItem + (Direction > 0 ? 1 : -1), 0, FrontendProfile.Stash.Num() - 1);
	SelectStashItem(Next);
}

void FProximaFrontendViewModel::SelectStashItem(int32 ItemIndex)
{
	if (bFrontendRequestPending || !bFrontendDataAvailable ||
		PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout ||
		!FrontendProfile.Stash.IsValidIndex(ItemIndex))
	{
		return;
	}
	SelectedStashItem = ItemIndex;
	if (ItemIndex < FrontendItemOffset)
	{
		FrontendItemOffset = ItemIndex;
	}
	else if (ItemIndex >= FrontendItemOffset + FProximaFrontendLayout::StashPageSize)
	{
		FrontendItemOffset = ItemIndex - FProximaFrontendLayout::StashPageSize + 1;
	}
	PrimaryMenuFeedback = TEXT("Stash item selected. Select a slot, then Enter / South or click again to assign.");
}

void FProximaFrontendViewModel::UpdateLoadoutEdited()
{
	bFrontendProfileEdited = FrontendProfile.Slots.Num() != ConfirmedSlots.Num();
	if (!bFrontendProfileEdited)
	{
		for (const FProximaFrontendSlot& Slot : FrontendProfile.Slots)
		{
			if (!ConfirmedSlots.ContainsByPredicate([&Slot](const FProximaFrontendSlot& Original)
				{ return Original.SlotId == Slot.SlotId && Original.InstanceId == Slot.InstanceId; }))
			{
				bFrontendProfileEdited = true;
				break;
			}
		}
	}
}

void FProximaFrontendViewModel::ClearSelectedSlot()
{
	if (bFrontendRequestPending || !bFrontendDataAvailable ||
		PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout)
	{
		return;
	}
	const TArray<FString> SlotIds = FrontendProfile.EditableSlotIds();
	if (!SlotIds.IsValidIndex(PrimaryMenuState.SelectedOption))
	{
		PrimaryMenuFeedback = TEXT("Select an equipment slot before clearing it.");
		return;
	}
	const FString SlotId = SlotIds[PrimaryMenuState.SelectedOption];
	const int32 Removed = FrontendProfile.Slots.RemoveAll(
		[&SlotId](const FProximaFrontendSlot& Slot) { return Slot.SlotId == SlotId; });
	if (Removed == 0)
	{
		PrimaryMenuFeedback = TEXT("Selected slot is already empty.");
		return;
	}
	UpdateLoadoutEdited();
	PrimaryMenuFeedback = bFrontendProfileEdited
		? TEXT("Slot cleared locally. Select Save to submit.")
		: TEXT("Slot restored to the last confirmed loadout.");
}

void FProximaFrontendViewModel::AssignStashItem(int32 ItemIndex)
{
	if (bFrontendRequestPending || !bFrontendDataAvailable ||
		PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout ||
		!FrontendProfile.Stash.IsValidIndex(ItemIndex))
	{
		return;
	}
	const TArray<FString> SlotIds = FrontendProfile.EditableSlotIds();
	const EProximaFrontendItemAvailability Availability =
		FrontendProfile.ItemAvailability(PrimaryMenuState.SelectedOption, ItemIndex);
	if (Availability == EProximaFrontendItemAvailability::NoSlot)
	{
		PrimaryMenuFeedback = TEXT("Select an equipment slot before choosing a stash item.");
		return;
	}
	const FString SlotId = SlotIds[PrimaryMenuState.SelectedOption];
	const FProximaFrontendItem& Item = FrontendProfile.Stash[ItemIndex];
	if (Availability == EProximaFrontendItemAvailability::Incompatible)
	{
		PrimaryMenuFeedback = TEXT("The service has not approved this item for the selected slot.");
		return;
	}
	if (Availability == EProximaFrontendItemAvailability::AssignedElsewhere)
	{
		PrimaryMenuFeedback = TEXT("This item is already assigned to another slot.");
		return;
	}
	if (Availability == EProximaFrontendItemAvailability::EquippedHere)
	{
		PrimaryMenuFeedback = TEXT("This item is already equipped in the selected slot.");
		return;
	}
	const int32 Existing = FrontendProfile.Slots.IndexOfByPredicate(
		[&SlotId](const FProximaFrontendSlot& Slot) { return Slot.SlotId == SlotId; });
	if (Existing != INDEX_NONE && FrontendProfile.Slots[Existing].InstanceId == Item.InstanceId)
	{
		return;
	}
	if (Existing != INDEX_NONE)
	{
		FrontendProfile.Slots[Existing].InstanceId = Item.InstanceId;
	}
	else
	{
		FProximaFrontendSlot Slot;
		Slot.SlotId = SlotId;
		Slot.InstanceId = Item.InstanceId;
		FrontendProfile.Slots.Add(MoveTemp(Slot));
	}
	UpdateLoadoutEdited();
	PrimaryMenuFeedback = bFrontendProfileEdited
		? TEXT("Item assigned locally. Select Save to submit.")
		: TEXT("Loadout restored to the last confirmed state.");
}


bool FProximaDiscardConfirmation::Confirm(EProximaDiscardAction Action, bool bHasEdits)
{
	if (Action == EProximaDiscardAction::None)
	{
		Reset();
		return false;
	}
	if (!bHasEdits || Pending == Action)
	{
		Reset();
		return true;
	}
	Pending = Action;
	return false;
}

void FProximaPrimaryMenuState::Move(int32 Direction, int32 OptionCount)
{
	if (Page == EProximaPrimaryMenuPage::Loading || Direction == 0)
	{
		return;
	}
	if (OptionCount <= 0)
	{
		SelectedOption = 0;
		return;
	}

	const int32 Step = Direction > 0 ? 1 : -1;
	SelectedOption = ((SelectedOption % OptionCount) + OptionCount + Step) % OptionCount;
}

EProximaPrimaryMenuAction FProximaPrimaryMenuState::Confirm()
{
	if (Page != EProximaPrimaryMenuPage::Main)
	{
		return EProximaPrimaryMenuAction::None;
	}

	switch (SelectedOption)
	{
	case 0:
		Page = EProximaPrimaryMenuPage::RaidSelection;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::RaidSelection;
	case 1:
		Page = EProximaPrimaryMenuPage::CharacterLoadout;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::CharacterLoadout;
	case 2:
		Page = EProximaPrimaryMenuPage::TradersMarketplace;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::TradersMarketplace;
	case 3:
		Page = EProximaPrimaryMenuPage::HideoutCrafting;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::HideoutCrafting;
	case 4:
		Page = EProximaPrimaryMenuPage::MissionProviders;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::MissionProviders;
	case 5:
		Page = EProximaPrimaryMenuPage::Social;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::Social;
	case 6:
		return EProximaPrimaryMenuAction::OpenGraphicsSettings;
	case 7:
		return EProximaPrimaryMenuAction::Exit;
	default:
		return EProximaPrimaryMenuAction::None;
	}
}

void FProximaPrimaryMenuState::Back()
{
	if (Page != EProximaPrimaryMenuPage::Main && Page != EProximaPrimaryMenuPage::Loading)
	{
		Page = EProximaPrimaryMenuPage::Main;
		SelectedOption = 0;
	}
}

int32 FProximaPrimaryMenuState::GetActiveHubTab() const
{
	switch (Page)
	{
	case EProximaPrimaryMenuPage::RaidSelection: return 0;
	case EProximaPrimaryMenuPage::CharacterLoadout: return 1;
	case EProximaPrimaryMenuPage::TradersMarketplace: return 2;
	case EProximaPrimaryMenuPage::HideoutCrafting: return 3;
	case EProximaPrimaryMenuPage::MissionProviders: return 4;
	case EProximaPrimaryMenuPage::Social: return 5;
	default: return INDEX_NONE;
	}
}

EProximaPrimaryMenuAction FProximaPrimaryMenuState::SelectHubTab(int32 TabIndex)
{
	if (Page == EProximaPrimaryMenuPage::Loading)
	{
		return EProximaPrimaryMenuAction::None;
	}
	const int32 Wrapped = ((TabIndex % HubTabCount) + HubTabCount) % HubTabCount;
	switch (Wrapped)
	{
	case 0:
		Page = EProximaPrimaryMenuPage::RaidSelection;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::RaidSelection;
	case 1:
		Page = EProximaPrimaryMenuPage::CharacterLoadout;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::CharacterLoadout;
	case 2:
		Page = EProximaPrimaryMenuPage::TradersMarketplace;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::TradersMarketplace;
	case 3:
		Page = EProximaPrimaryMenuPage::HideoutCrafting;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::HideoutCrafting;
	case 4:
		Page = EProximaPrimaryMenuPage::MissionProviders;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::MissionProviders;
	case 5:
		Page = EProximaPrimaryMenuPage::Social;
		SelectedOption = 0;
		return EProximaPrimaryMenuAction::Social;
	case 6:
		return EProximaPrimaryMenuAction::OpenGraphicsSettings;
	default:
		return EProximaPrimaryMenuAction::None;
	}
}


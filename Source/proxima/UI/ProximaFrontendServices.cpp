#include "UI/ProximaRaidHUD.h"

#include "Core/ProximaGameApiSubsystem.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Raid/ProximaRaidMapCatalog.h"

void AProximaRaidHUD::ClearFrontendData()
{
	FrontendLayout.Reset();
	Frontend.ClearData();
	Beta.InvalidateRequests();
	SocialView.Reset();
	SocialViewOwner.Reset();
}

void AProximaRaidHUD::RequestFrontendRaidMaps()
{
	FrontendLayout.Reset();
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection || Frontend.bFrontendRequestPending)
	{
		return;
	}
	ClearFrontendData();
	Frontend.PrimaryMenuState.SelectedOption = 0;
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Game service unavailable; Enter retries the raid catalog.");
		return;
	}
	Frontend.BeginRequest(TEXT("Checking authenticated profile and shipboard sector destinations..."));
	const uint64 Generation = Frontend.FrontendRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	const bool bQueued = Api->GetProfileLoadout(FProximaGameApiCompletion::CreateLambda(
		[WeakHud, Generation](const FProximaGameApiResponse& ProfileResponse)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || !HUD->Frontend.IsCurrentRequest(Generation, HUD->IsPrimaryMenuContext()) ||
				HUD->Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection)
			{
				return;
			}
			HUD->Frontend.bFrontendRequestPending = false;
			FProximaFrontendProfile Profile;
			if (!ProfileResponse.bSucceeded || !Profile.Read(ProfileResponse.Body))
			{
				HUD->Frontend.PrimaryMenuFeedback = ProfileResponse.bSucceeded
					? TEXT("Authenticated profile is invalid; raid destinations unavailable. Enter retries.")
					: FString::Printf(TEXT("Profile unavailable: %s. Enter retries."),
						ProfileResponse.ErrorMessage.IsEmpty() ? TEXT("service request failed") : *ProfileResponse.ErrorMessage.Left(160));
				return;
			}
			HUD->Frontend.FrontendProfile = Profile;
			HUD->Frontend.ConfirmedSlots = Profile.Slots;
			HUD->Frontend.bFrontendDataAvailable = true;
			HUD->Frontend.CatalogStatus = TEXT("Item names unavailable; showing IDs.");

			// Populate vetted native shipboard sectors bound to the authenticated shipboard catalog.
			if (Profile.CatalogId == TEXT("proxima.shipboard.first_playable") &&
				Profile.CatalogVersion == TEXT("1.0.0"))
			{
				FProximaFrontendRaidMapChoices Choices;
				Choices.AccountId = Profile.AccountId;
				Choices.CatalogId = Profile.CatalogId;
				Choices.CatalogVersion = Profile.CatalogVersion;
				TArray<FProximaBetaSectorInfo> NativeSectors;
				int32 SectorNum = 1;
				for (const FProximaRaidMapOption& Option : UProximaRaidMapCatalog::GetRaidMapOptions())
				{
					FProximaFrontendRaidMapChoice Choice;
					Choice.MapId = Option.MapId;
					Choice.DisplayName = Option.DisplayName.ToString();
					Choices.Maps.Add(MoveTemp(Choice));

					FProximaBetaSectorInfo Sec;
					Sec.MapId = Option.MapId;
					Sec.DisplayName = Option.DisplayName.ToString();
					Sec.SectorNumber = SectorNum++;
					Sec.Tier = Option.ProgressionTier == EProximaRaidProgressionTier::EndGame ? TEXT("end")
						: Option.ProgressionTier == EProximaRaidProgressionTier::MidGame ? TEXT("mid")
						: TEXT("beginning");
					Sec.AreaKm2 = Option.SizeLabel.IsEmpty() ? (0.26f + 0.015f * (Sec.SectorNumber - 1)) : FCString::Atof(*Option.SizeLabel);
					if (Sec.AreaKm2 <= 0.01f) { Sec.AreaKm2 = 0.26f + 0.015f * (Sec.SectorNumber - 1); }
					Sec.VerticalityLabel = FString::Printf(TEXT("%d Decks / Ramps / Gantries / Vents"), FMath::Max(3, Option.StoryCount));
					Sec.BossCount = Option.ProgressionTier == EProximaRaidProgressionTier::Beginning ? 1 : 2;
					NativeSectors.Add(MoveTemp(Sec));
				}
				HUD->Frontend.FrontendRaidMaps = MoveTemp(Choices);
				HUD->Frontend.bFrontendRaidMapsAvailable = !HUD->Frontend.FrontendRaidMaps.Maps.IsEmpty();
				if (HUD->Beta.Sectors.IsEmpty())
				{
					HUD->Beta.Sectors = MoveTemp(NativeSectors);
				}
				HUD->Frontend.PrimaryMenuState.SelectedOption = 0;
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(
					TEXT("Authenticated profile & %d shipboard sectors ready. Select a sector to deploy."),
					HUD->Frontend.FrontendRaidMaps.Maps.Num());
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = TEXT("Profile catalog identity does not match approved shipboard sectors; Enter retries.");
			}

			HUD->RequestFrontendCatalog();
			HUD->RequestFrontendDeployMissions();
			HUD->RequestBetaWallet();
			HUD->RequestBetaSectors();
			HUD->RequestBetaInsurance();
			HUD->RequestBetaMatchmakingStatus();
			HUD->RequestBetaWorldEvents();
		}), Failure);
	Frontend.HandleDispatchFailure(bQueued, Generation,
		FString::Printf(TEXT("%s Enter retries the raid catalog."), *Failure.Left(160)));
}

void AProximaRaidHUD::RequestFrontendDeployMissions()
{
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection ||
		!Frontend.bFrontendDataAvailable || Frontend.FrontendProfile.AccountId.IsEmpty())
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api)
	{
		return;
	}
	const FString AccountId = Frontend.FrontendProfile.AccountId;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	Api->GetMissionProviderViews(FProximaGameApiCompletion::CreateLambda(
		[WeakHud, AccountId](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || !HUD->IsPrimaryMenuContext() ||
				HUD->Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection ||
				!HUD->Frontend.bFrontendDataAvailable || HUD->Frontend.FrontendProfile.AccountId != AccountId)
			{
				return;
			}
			FProximaFrontendMissions Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body) && Parsed.AccountId == AccountId)
			{
				HUD->Frontend.FrontendMissions = MoveTemp(Parsed);
				if (HUD->Frontend.FrontendMissions.bHasSecurityProbation)
				{
					HUD->Frontend.SecurityStatus = HUD->Frontend.FrontendMissions.EmbeddedSecurityStatus;
				}
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::RequestFrontendData()
{
	FrontendLayout.Reset();
	if (bMissionProviderOverlayOpen && !IsMissionProviderOverlayValid())
	{
		CloseMissionProviderOverlay();
		LastInteractionFeedback = TEXT("Mission provider unavailable; the view was closed.");
		return;
	}
	if (Frontend.bFrontendRequestPending)
	{
		return;
	}
	const bool bProfile = Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout;
	if (!bProfile && Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::MissionProviders)
	{
		return;
	}
	if (!Frontend.DiscardConfirmation.Confirm(EProximaDiscardAction::Refresh, bProfile && Frontend.bFrontendProfileEdited))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Refreshing discards unsaved loadout edits. Refresh again to confirm.");
		return;
	}
	ClearFrontendData();
	Frontend.PrimaryMenuState.SelectedOption = 0;
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Game service subsystem unavailable; Enter retries.");
		return;
	}

	Frontend.BeginRequest(TEXT("Request sent; waiting for game service."));
	const uint64 Generation = Frontend.FrontendRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FProximaGameApiCompletion Completion = FProximaGameApiCompletion::CreateLambda(
		[WeakHud, Generation, bProfile](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (HUD && HUD->Frontend.IsCurrentRequest(Generation, HUD->IsPrimaryMenuContext()))
			{
				HUD->HandleFrontendDataResponse(Response, bProfile);
			}
		});
	FString Failure;
	const bool bQueued = bProfile
		? Api->GetProfileLoadout(MoveTemp(Completion), Failure)
		: Api->GetMissionProviderViews(MoveTemp(Completion), Failure);
	Frontend.HandleDispatchFailure(bQueued, Generation, FString::Printf(TEXT("%s Enter retries."), *Failure.Left(180)));
}

void AProximaRaidHUD::HandleFrontendDataResponse(
	const FProximaGameApiResponse& Response, bool bProfile, bool bPreserveEditsOnFailure)
{
	FrontendLayout.Reset();
	if (!bProfile && bMissionProviderOverlayOpen)
	{
		if (!IsMissionProviderOverlayValid())
		{
			CloseMissionProviderOverlay();
			LastInteractionFeedback = TEXT("Mission provider unavailable; the response was not shown.");
			return;
		}
		FProximaFrontendMissions ProviderView;
		if (Response.bSucceeded && (!ProviderView.Read(Response.Body) || !ProviderView.MatchesProvider(ExpectedMissionProviderId)))
		{
			FProximaGameApiResponse Rejected = Response;
			Rejected.bSucceeded = false;
			Rejected.bRetryable = true;
			Rejected.ErrorMessage = TEXT("Authenticated mission provider response did not match this provider.");
			Frontend.ApplyDataResponse(Rejected, false);
			return;
		}
	}
	Frontend.ApplyDataResponse(Response, bProfile, bPreserveEditsOnFailure);
	if (bProfile && Response.bSucceeded && Frontend.bFrontendDataAvailable)
	{
		EnsureFrontendCharacterPreview(Frontend.FrontendProfile.AccountId);
		RequestFrontendCatalog();
		RequestBetaWallet();
		RequestBetaInsurance();
	}
	if (!bProfile && Response.bSucceeded && Frontend.bFrontendDataAvailable)
	{
		RequestFrontendSecurityStatus();
		if (!bMissionProviderOverlayOpen)
		{
			RequestBetaFactions();
			RequestBetaQuests();
		}
	}
}

void AProximaRaidHUD::RequestFrontendSecurityStatus()
{
	Frontend.SecurityStatus.Probation = EProximaFrontendProbation::Unknown;
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::MissionProviders ||
		!Frontend.bFrontendDataAvailable || Frontend.FrontendMissions.AccountId.TrimStartAndEnd().IsEmpty() ||
		(bMissionProviderOverlayOpen && !IsMissionProviderOverlayValid()))
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api) { return; }
	const FString AccountId = Frontend.FrontendMissions.AccountId;
	const uint64 Generation = Frontend.FrontendRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	Frontend.SecurityStatus.Probation = EProximaFrontendProbation::Loading;
	FString Failure;
	const bool bQueued = Api->GetProfileSecurityIncidents(
		FProximaGameApiCompletion::CreateLambda([WeakHud, AccountId, Generation](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || (HUD->bMissionProviderOverlayOpen && !HUD->IsMissionProviderOverlayValid()))
			{
				return;
			}
			if (HUD->Frontend.ApplySecurityResponse(Response, Generation, AccountId, HUD->IsPrimaryMenuContext()))
			{
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
	if (!bQueued && Frontend.FrontendRequestGeneration == Generation &&
		Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Loading)
	{
		Frontend.SecurityStatus.Probation = EProximaFrontendProbation::Unknown;
	}
}

void AProximaRaidHUD::RequestFrontendCatalog()
{
	const FProximaFrontendProfile& Profile = Frontend.FrontendProfile;
	Frontend.CatalogStatus = TEXT("Item names unavailable; showing IDs.");
	if (!Frontend.bFrontendDataAvailable || Profile.AccountId.IsEmpty() ||
		Profile.CatalogId.IsEmpty() || Profile.CatalogVersion.IsEmpty())
	{
		return;
	}
	const bool bLoadoutPage = Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout ||
		Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::RaidSelection;
	if (!bLoadoutPage)
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	if (!Api)
	{
		return;
	}
	const FString AccountId = Profile.AccountId;
	const FString CatalogId = Profile.CatalogId;
	const FString Version = Profile.CatalogVersion;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	Frontend.CatalogStatus = TEXT("Loading item names...");
	FString Failure;
	const bool bQueued = Api->GetGameplayCatalog(
		FProximaGameApiCompletion::CreateLambda([WeakHud, AccountId, CatalogId, Version](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || !HUD->IsPrimaryMenuContext() || !HUD->Frontend.bFrontendDataAvailable ||
				(HUD->Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout &&
					HUD->Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::RaidSelection) ||
				HUD->Frontend.FrontendProfile.AccountId != AccountId ||
				HUD->Frontend.FrontendProfile.CatalogId != CatalogId ||
				HUD->Frontend.FrontendProfile.CatalogVersion != Version)
			{
				return;
			}
			FProximaFrontendCatalog Catalog;
			const bool bApplied = Response.bSucceeded && Catalog.Read(Response.Body) &&
				HUD->Frontend.FrontendProfile.ApplyCatalog(Catalog);
			HUD->Frontend.CatalogStatus = (bApplied || !HUD->Frontend.FrontendProfile.ItemDisplayNames.IsEmpty()) &&
				HUD->Frontend.FrontendProfile.HasAllItemDisplayNames()
				? FString() : TEXT("Some item names unavailable; showing IDs.");
			HUD->FrontendLayout.Reset();
		}), Failure);
	if (!bQueued && Frontend.CatalogStatus == TEXT("Loading item names...") &&
		Frontend.FrontendProfile.AccountId == AccountId && Frontend.FrontendProfile.CatalogId == CatalogId &&
		Frontend.FrontendProfile.CatalogVersion == Version)
	{
		Frontend.CatalogStatus = TEXT("Item names unavailable; showing IDs.");
	}
}

void AProximaRaidHUD::AcceptFrontendMission()
{
	const bool bRetry = Frontend.bMissionRetryDispatch;
	Frontend.bMissionRetryDispatch = false;
	if (!bRetry) { Frontend.PendingMissionRetry.bConfirmRetry = false; }
	if (bMissionProviderOverlayOpen &&
		(!IsMissionProviderOverlayValid() || !Frontend.FrontendMissions.MatchesProvider(ExpectedMissionProviderId)))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Mission provider identity unavailable or changed. Refresh or close this view.");
		return;
	}
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::MissionProviders ||
		Frontend.bFrontendRequestPending || !Frontend.bFrontendDataAvailable)
	{
		return;
	}
	if (bRetry && !Frontend.CanRetryMissionAcceptance())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Refresh the original account and provider view before retrying this acceptance.");
		return;
	}
	if (!bRetry && Frontend.PendingMissionRetry.IsPending())
	{
		Frontend.PrimaryMenuFeedback = TEXT("A previous acceptance remains unresolved. Return to its account and provider to retry.");
		return;
	}
	if (!bRetry && !Frontend.FrontendMissions.Missions.IsValidIndex(Frontend.FrontendItemOffset))
	{
		return;
	}
	if (!bRetry && Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Mission acceptance suspended by confirmed security probation. Extract in a later-started raid to recover.");
		return;
	}
	if (!bRetry && Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].Availability != EProximaMissionAvailability::Available)
	{
		const FString& Reason = Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].UnavailableReason;
		Frontend.PrimaryMenuFeedback = Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].Availability == EProximaMissionAvailability::Unknown
			? TEXT("Mission acceptance unavailable: provider availability is unknown.")
			: Reason == TEXT("SECURITY_PROBATION_ACTIVE")
			? TEXT("Mission unavailable: security probation active. Extract in a later-started raid to recover.")
			: FString::Printf(TEXT("Mission unavailable: %s"), *Reason.Left(128));
		return;
	}
	if (!bRetry && Frontend.bMissionAcceptanceNeedsRefresh)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Refresh the provider view before another acceptance request.");
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	const FString AccountId = bRetry ? Frontend.PendingMissionRetry.AccountId : Frontend.FrontendMissions.AccountId;
	const FString ProviderId = bRetry ? Frontend.PendingMissionRetry.ProviderId : Frontend.FrontendMissions.ProviderId;
	const FString MissionId = bRetry ? Frontend.PendingMissionRetry.MissionId
		: Frontend.FrontendMissions.Missions[Frontend.FrontendItemOffset].MissionId;
	if (!Api || AccountId.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Mission acceptance unavailable: authenticated provider identity or service is missing.");
		return;
	}
	FString RequestKey = bRetry ? Frontend.PendingMissionRetry.RequestKey : FString();
	FString Failure;
	if (!bRetry && !Api->GetOrCreateMissionAcceptIdempotencyKey(AccountId, MissionId, RequestKey, Failure))
	{
		Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("%s Mission acceptance was not sent."), *Failure.Left(160));
		return;
	}
	if (!bRetry)
	{
		Frontend.PendingMissionRetry.AccountId = AccountId;
		Frontend.PendingMissionRetry.ProviderId = ProviderId;
		Frontend.PendingMissionRetry.MissionId = MissionId;
		Frontend.PendingMissionRetry.RequestKey = RequestKey;
	}
	Frontend.PendingMissionRetry.bConfirmRetry = false;
	Frontend.BeginRequest(bRetry ? TEXT("Retrying the original mission acceptance; it may still complete.")
		: TEXT("Requesting mission acceptance; awaiting confirmation."));
	Frontend.bMissionViewStale = true;
	Frontend.SecurityStatus.Probation = EProximaFrontendProbation::Unknown;
	const uint64 Generation = Frontend.FrontendRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	const bool bQueued = Api->AcceptMission(MissionId, AccountId, RequestKey,
		FProximaGameApiCompletion::CreateLambda([WeakHud, Generation, AccountId, MissionId, RequestKey](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || !HUD->Frontend.IsCurrentRequest(Generation, HUD->IsPrimaryMenuContext()))
			{
				return;
			}
			if (HUD->bMissionProviderOverlayOpen && !HUD->IsMissionProviderOverlayValid())
			{
				HUD->CloseMissionProviderOverlay();
				HUD->LastInteractionFeedback = TEXT("Mission provider session changed. Submitted requests may still complete.");
				return;
			}
			HUD->FrontendLayout.Reset();
			HUD->Frontend.bFrontendRequestPending = false;
			FProximaMissionReceipt Receipt;
			if (!Response.bSucceeded || !Receipt.Read(Response.Body, AccountId, MissionId))
			{
				HUD->Frontend.bMissionAcceptanceNeedsRefresh =
					Response.ErrorCode == FName(TEXT("ACCOUNT_IDENTITY_MISMATCH")) ||
					Response.ErrorCode == FName(TEXT("ACCOUNT_OR_MISSION_MISMATCH"));
				HUD->Frontend.PrimaryMenuFeedback = FProximaFrontendViewModel::MissionAcceptanceFailure(Response);
				HUD->RequestFrontendSecurityStatus();
				return;
			}
			UGameInstance* CurrentGameInstance = HUD->GetGameInstance();
			UProximaGameApiSubsystem* CurrentApi = CurrentGameInstance
				? CurrentGameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
			if (!CurrentApi || !CurrentApi->ClearMissionAcceptIdempotencyKey(AccountId, MissionId, RequestKey))
			{
				HUD->Frontend.PrimaryMenuFeedback = Receipt.Outcome == EProximaMissionReceiptOutcome::Accepted
					? TEXT("Acceptance confirmed, but local retry key cleanup failed. Retry the same request to reconcile.")
					: TEXT("Mission was not accepted; local retry key cleanup failed. Retry the same request to reconcile.");
				HUD->RequestFrontendSecurityStatus();
				return;
			}
			if (HUD->Frontend.PendingMissionRetry.MatchesRequest(AccountId, MissionId, RequestKey))
			{
				HUD->Frontend.PendingMissionRetry.Reset();
			}
			HUD->Frontend.bMissionAcceptanceNeedsRefresh = true;
			HUD->Frontend.PrimaryMenuFeedback = FProximaFrontendViewModel::MissionReceiptText(Receipt);
			HUD->RequestFrontendSecurityStatus();
		}), Failure);
	if (!bQueued && !bRetry && Frontend.IsCurrentRequest(Generation, IsPrimaryMenuContext()) &&
		Frontend.PendingMissionRetry.MatchesRequest(AccountId, MissionId, RequestKey))
	{
		Frontend.PendingMissionRetry.Reset();
	}
	Frontend.HandleDispatchFailure(bQueued, Generation, bRetry
		? FString::Printf(TEXT("%s Delete / West retries the original request."), *Failure.Left(160))
		: FString::Printf(TEXT("%s Enter retries."), *Failure.Left(160)));
}

void AProximaRaidHUD::AdjustFrontendSlot(int32 Direction)
{
	if (!IsGraphicsSettingsOpen() && !IsFrontendAdmissionPending())
	{
		Frontend.AdjustSlot(Direction);
	}
}

void AProximaRaidHUD::AssignFrontendStashItem(int32 ItemIndex)
{
	Frontend.AssignStashItem(ItemIndex);
}

void AProximaRaidHUD::SaveFrontendLoadout()
{
	if (Frontend.bFrontendRequestPending)
	{
		return;
	}
	if (Frontend.PrimaryMenuState.Page != EProximaPrimaryMenuPage::CharacterLoadout ||
		!Frontend.bFrontendDataAvailable || !Frontend.bFrontendProfileEdited)
	{
		Frontend.PrimaryMenuFeedback = TEXT("No loadout changes to save.");
		return;
	}
	TArray<FProximaGameApiLoadoutSlot> Slots;
	FString Failure;
	if (!Frontend.FrontendProfile.BuildSaveRequest(Slots, Failure))
	{
		Frontend.PrimaryMenuFeedback = Failure;
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	UProximaGameApiSubsystem* Api = GameInstance ? GameInstance->GetSubsystem<UProximaGameApiSubsystem>() : nullptr;
	const FString AccountId = Frontend.FrontendProfile.AccountId;
	if (!Api || AccountId.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Authenticated profile service unavailable; changes not sent.");
		return;
	}
	Frontend.BeginRequest(TEXT("Saving loadout; waiting for service confirmation."));
	const FProximaFrontendProfile Submitted = Frontend.FrontendProfile;
	const uint64 Generation = Frontend.FrontendRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	const bool bQueued = Api->SaveProfileLoadout(AccountId, Frontend.FrontendProfile.Revision,
		Frontend.FrontendProfile.CatalogVersion, Slots,
		FProximaGameApiCompletion::CreateLambda([WeakHud, Generation, Submitted](const FProximaGameApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || !HUD->Frontend.IsCurrentRequest(Generation, HUD->IsPrimaryMenuContext()))
			{
				return;
			}
			HUD->FrontendLayout.Reset();
			FProximaFrontendProfile Returned;
			if (Response.bSucceeded && (!Returned.Read(Response.Body) || !Returned.ConfirmsSavedLoadout(Submitted)))
			{
				HUD->Frontend.bFrontendRequestPending = false;
				HUD->Frontend.PrimaryMenuFeedback = TEXT("Save response could not confirm this loadout; refresh to reconcile.");
				return;
			}
			HUD->HandleFrontendDataResponse(Response, true, true);
			if (Response.bSucceeded && HUD->Frontend.bFrontendDataAvailable)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Loadout save confirmed at revision %lld."),
					static_cast<long long>(HUD->Frontend.FrontendProfile.Revision));
			}
		}), Failure);
	Frontend.HandleDispatchFailure(bQueued, Generation, FString::Printf(TEXT("%s Changes were not sent."), *Failure.Left(180)));
}


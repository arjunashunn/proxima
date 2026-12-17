#include "UI/ProximaRaidHUD.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Raid/ProximaRaidMapCatalog.h"

namespace
{
	const TCHAR* CraftStationFilterIds[] = {
		TEXT(""), TEXT("workbench"), TEXT("medbay"), TEXT("air_scrubber"),
		TEXT("power_tap"), TEXT("stash_rack"), TEXT("armory_lathe"),
		TEXT("hydro_synth"), TEXT("comms_array")
	};

	const TCHAR* QuestTierFilterValues[] = {
		TEXT(""), TEXT("Beginning"), TEXT("Mid%20Game"), TEXT("End%20Game")
	};

	FString NewIdempotencyKey(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%s-%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	}
}

void AProximaRaidHUD::EnsureBetaBootstrapSync(float DeltaSeconds)
{
	if (!FProximaBetaApiBridge::IsAvailable())
	{
		return;
	}

	if (!Beta.bBootstrapDispatched)
	{
		Beta.bBootstrapDispatched = true;
		Beta.BootstrapRetryElapsed = 0.0f;
		RequestBetaWallet();
		RequestBetaSectors();
		RequestBetaHideout(true);
		RequestBetaFactions(true);
		RequestBetaInsurance();
		RequestBetaWorldEvents();
		RequestBetaVoiceSession();
		return;
	}

	// Rate-limited retry only if initial startup raced the local game-api listener.
	if (!Beta.Wallet.bLoaded && !Beta.bWalletRequestInFlight && Beta.BootstrapRetryCount < 3 && DeltaSeconds > 0.0f)
	{
		Beta.BootstrapRetryElapsed += DeltaSeconds;
		if (Beta.BootstrapRetryElapsed >= 4.0f)
		{
			Beta.BootstrapRetryElapsed = 0.0f;
			++Beta.BootstrapRetryCount;
			RequestBetaWallet();
			if (Beta.Sectors.IsEmpty()) { RequestBetaSectors(); }
			if (!Beta.bHideoutLoaded) { RequestBetaHideout(true); }
			if (!Beta.bFactionsLoaded) { RequestBetaFactions(true); }
			if (!Beta.Insurance.bLoaded) { RequestBetaInsurance(); }
		}
	}
}

void AProximaRaidHUD::RequestBetaWallet()
{
	if (Beta.bWalletRequestInFlight)
	{
		return;
	}
	Beta.bWalletRequestInFlight = true;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/economy/wallet"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			HUD->Beta.bWalletRequestInFlight = false;
			if (Response.bSucceeded)
			{
				FProximaBetaWallet Parsed;
				if (Parsed.Read(Response.Body))
				{
					HUD->Beta.Wallet = MoveTemp(Parsed);
					HUD->FrontendLayout.Reset();
				}
			}
		}), Failure))
	{
		Beta.bWalletRequestInFlight = false;
	}
}

void AProximaRaidHUD::RequestBetaSectors()
{
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/catalog/raids"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			TArray<FProximaBetaSectorInfo> Parsed;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseSectorCatalog(Response.Body, Parsed))
			{
				HUD->Beta.Sectors = MoveTemp(Parsed);
				// Keep FrontendRaidMaps synchronized with all authenticated sectors.
				FProximaFrontendRaidMapChoices Choices;
				Choices.AccountId = HUD->Frontend.FrontendProfile.AccountId;
				Choices.CatalogId = HUD->Frontend.FrontendProfile.CatalogId;
				Choices.CatalogVersion = HUD->Frontend.FrontendProfile.CatalogVersion;
				for (const FProximaBetaSectorInfo& Sector : HUD->Beta.Sectors)
				{
					FProximaFrontendRaidMapChoice Choice;
					Choice.MapId = Sector.MapId;
					Choice.DisplayName = Sector.DisplayName;
					Choices.Maps.Add(MoveTemp(Choice));
				}
				if (!Choices.Maps.IsEmpty())
				{
					HUD->Frontend.FrontendRaidMaps = MoveTemp(Choices);
					HUD->Frontend.bFrontendRaidMapsAvailable = true;
				}
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::RequestBetaWorldEvents()
{
	Beta.WorldEventsPollElapsed = 0.0f;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/world/events"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			TArray<FProximaBetaWorldEvent> Parsed;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseWorldEvents(Response.Body, Parsed))
			{
				HUD->Beta.WorldEvents = MoveTemp(Parsed);
			}
		}), Failure);
}

void AProximaRaidHUD::RequestBetaInsurance()
{
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/insurance/policies"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			FProximaBetaInsuranceState Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.Insurance = MoveTemp(Parsed);
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::ToggleLoadoutInsurance()
{
	if (Beta.bBusy) { return; }

	TArray<TSharedPtr<FJsonValue>> InstanceIds;
	for (const FProximaFrontendSlot& Slot : Frontend.FrontendProfile.Slots)
	{
		if (!Slot.InstanceId.IsEmpty())
		{
			InstanceIds.Add(MakeShared<FJsonValueString>(Slot.InstanceId));
		}
	}
	if (InstanceIds.IsEmpty() && Frontend.bFrontendDataAvailable)
	{
		for (const FProximaFrontendItem& Item : Frontend.FrontendProfile.Stash)
		{
			if (!Item.InstanceId.IsEmpty())
			{
				InstanceIds.Add(MakeShared<FJsonValueString>(Item.InstanceId));
				if (InstanceIds.Num() >= 4) { break; }
			}
		}
	}
	if (InstanceIds.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Load your operator profile & equip loadout items before insuring.");
		return;
	}

	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	Beta.StatusFeedback = TEXT("Submitting loadout insurance coverage request...");
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetArrayField(TEXT("instance_ids"), InstanceIds);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("insure")));

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/insurance/policies"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				FProximaBetaInsuranceState Parsed;
				if (Parsed.Read(Response.Body))
				{
					HUD->Beta.Insurance = MoveTemp(Parsed);
				}
				HUD->Beta.StatusFeedback = HUD->Beta.Insurance.bLoadoutInsured
					? TEXT("Loadout insurance active and recorded in shipboard ledger.")
					: TEXT("Insurance policy state updated.");
				HUD->RequestBetaWallet();
				HUD->RequestBetaInsurance();
			}
			else
			{
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Insurance request failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Beta.StatusFeedback = Failure;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::ClaimInsuranceRecovery()
{
	if (Beta.bBusy) { return; }
	FString ClaimPolicyId;
	for (const FProximaBetaInsurancePolicy& Policy : Beta.Insurance.Policies)
	{
		if (Policy.bClaimable && !Policy.PolicyId.IsEmpty())
		{
			ClaimPolicyId = Policy.PolicyId;
			break;
		}
	}
	if (ClaimPolicyId.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("No returned insured gear is currently ready to claim.");
		return;
	}

	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("ins-claim")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/insurance/policies/%s/claim"), *ClaimPolicyId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			HUD->Frontend.PrimaryMenuFeedback = Response.bSucceeded
				? TEXT("Insured gear recovered into durable shipboard stash.")
				: FString::Printf(TEXT("Insurance recovery claim failed: %s"), *Response.ErrorMessage.Left(140));
			HUD->RequestBetaInsurance();
			if (HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::CharacterLoadout)
			{
				HUD->RequestFrontendData();
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaMatchmakingStatus()
{
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/matchmaking/queue"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			FProximaBetaMatchmakingState Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.Matchmaking = MoveTemp(Parsed);
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::ToggleMatchmakingQueue()
{
	if (Beta.bBusy) { return; }
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;

	const bool bLeaving = Beta.Matchmaking.bInQueue;
	FString SelectedMapId = TEXT("ship_maintenance_bay");
	FString SelectedTier = TEXT("beginning");
	const TArray<FProximaBetaSectorInfo> Filtered = Beta.GetFilteredSectors();
	if (Filtered.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
	{
		SelectedMapId = Filtered[Frontend.PrimaryMenuState.SelectedOption].MapId.ToString();
		SelectedTier = Filtered[Frontend.PrimaryMenuState.SelectedOption].Tier;
	}
	else if (Frontend.FrontendRaidMaps.Maps.IsValidIndex(Frontend.PrimaryMenuState.SelectedOption))
	{
		SelectedMapId = Frontend.FrontendRaidMaps.Maps[Frontend.PrimaryMenuState.SelectedOption].MapId.ToString();
	}

	TSharedPtr<FJsonObject> Payload;
	if (!bLeaving)
	{
		Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("map_id"), SelectedMapId);
		Payload->SetStringField(TEXT("tier"), SelectedTier);
		Payload->SetBoolField(TEXT("insured"), Beta.Insurance.bLoadoutInsured);
		Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("mmq")));
	}

	const FString Endpoint = bLeaving && !Beta.Matchmaking.TicketId.IsEmpty()
		? FString::Printf(TEXT("/v1/matchmaking/tickets/%s"), *Beta.Matchmaking.TicketId)
		: FString(TEXT("/v1/matchmaking/queue"));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(bLeaving ? TEXT("DELETE") : TEXT("POST"),
		Endpoint, Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, bLeaving](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				FProximaBetaMatchmakingState Parsed;
				if (Parsed.Read(Response.Body))
				{
					HUD->Beta.Matchmaking = MoveTemp(Parsed);
				}
				else if (bLeaving)
				{
					HUD->Beta.Matchmaking.bInQueue = false;
					HUD->Beta.Matchmaking.Status = TEXT("IDLE");
				}
				HUD->Frontend.PrimaryMenuFeedback = bLeaving
					? TEXT("Removed from shipboard matchmaking queue.")
					: FString::Printf(TEXT("Matchmaking queue active: %s (%d waiting)"),
						*HUD->Beta.Matchmaking.Status, HUD->Beta.Matchmaking.PlayersQueued);
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Matchmaking request failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaTraders()
{
	const uint64 Gen = ++Beta.TradersRequestGeneration;
	Beta.StatusFeedback = TEXT("Loading live shipboard traders...");
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/economy/traders?page=1&page_size=100"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.TradersRequestGeneration != Gen) { return; }
			TArray<FProximaBetaTraderItem> Items;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseTraderItems(Response.Body, Items))
			{
				HUD->Beta.TraderItems = MoveTemp(Items);
				HUD->Beta.bTradersLoaded = true;
				HUD->Beta.TraderSelected = FMath::Clamp(HUD->Beta.TraderSelected, 0, FMath::Max(0, HUD->Beta.TraderItems.Num() - 1));
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Loaded %d live trader offers."), HUD->Beta.TraderItems.Num());
			}
			else
			{
				HUD->Beta.bTradersLoaded = false;
				HUD->Beta.TraderItems.Reset();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Traders unavailable: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.StatusFeedback = Failure;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::BuySelectedTraderItem()
{
	if (Beta.bBusy) { return; }
	const TArray<FProximaBetaTraderItem> Filtered = Beta.GetFilteredTraderItems();
	if (!Filtered.IsValidIndex(Beta.TraderSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select a trader offer to purchase.");
		return;
	}
	const FProximaBetaTraderItem Offer = Filtered[Beta.TraderSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("trader_id"), Offer.TraderId);
	Payload->SetStringField(TEXT("item_id"), Offer.ItemId);
	Payload->SetStringField(TEXT("definition_id"), Offer.DefinitionId);
	Payload->SetNumberField(TEXT("quantity"), 1);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("buy")));

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/economy/buy"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Offer](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Purchased %s for %lld Scrip — added to durable stash."),
					*Offer.DisplayName, static_cast<long long>(Offer.BuyCredits));
				HUD->RequestBetaWallet();
				HUD->RequestBetaTraders();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Purchase failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::SellSelectedStashToTrader()
{
	if (Beta.bBusy) { return; }
	const TArray<FProximaBetaTraderItem> Filtered = Beta.GetFilteredTraderItems();
	const FString TraderId = Filtered.IsValidIndex(Beta.TraderSelected)
		? Filtered[Beta.TraderSelected].TraderId : FString(TEXT("shipboard_quartermaster"));
	if (!Frontend.bFrontendDataAvailable || Frontend.FrontendProfile.Stash.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Load your profile stash first to sell an unequipped item.");
		return;
	}
	const int32 StashIdx = Frontend.FrontendProfile.Stash.IsValidIndex(Frontend.SelectedStashItem)
		? Frontend.SelectedStashItem : 0;
	const FProximaFrontendItem StashItem = Frontend.FrontendProfile.Stash[StashIdx];

	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("trader_id"), TraderId);
	Payload->SetStringField(TEXT("instance_id"), StashItem.InstanceId);
	Payload->SetStringField(TEXT("definition_id"), StashItem.DefinitionId);
	Payload->SetNumberField(TEXT("quantity"), 1);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("sell")));

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/economy/sell"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = TEXT("Sold stash item to ship trader — Ship Scrip credited.");
				HUD->RequestBetaWallet();
				HUD->RequestBetaTraders();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Sale failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaMarketplace()
{
	const uint64 Gen = ++Beta.MarketRequestGeneration;
	Beta.StatusFeedback = TEXT("Loading live player marketplace listings...");
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/marketplace/listings"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.MarketRequestGeneration != Gen) { return; }
			TArray<FProximaBetaMarketListing> Listings;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseMarketListings(Response.Body, Listings))
			{
				HUD->Beta.MarketListings = MoveTemp(Listings);
				HUD->Beta.bMarketLoaded = true;
				HUD->Beta.MarketSelected = FMath::Clamp(HUD->Beta.MarketSelected, 0, FMath::Max(0, HUD->Beta.MarketListings.Num() - 1));
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Loaded %d live marketplace listings."), HUD->Beta.MarketListings.Num());
			}
			else
			{
				HUD->Beta.bMarketLoaded = false;
				HUD->Beta.MarketListings.Reset();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Marketplace unavailable: %s"), *Response.ErrorMessage.Left(140));
			}
			if (HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::TradersMarketplace && HUD->Beta.CommerceSubTab == 1)
			{
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.StatusFeedback = Failure;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::BuySelectedMarketListing()
{
	if (Beta.bBusy || !Beta.MarketListings.IsValidIndex(Beta.MarketSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select an active marketplace listing to buy.");
		return;
	}
	const FProximaBetaMarketListing Listing = Beta.MarketListings[Beta.MarketSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("listing_id"), Listing.ListingId);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("mkt-buy")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/marketplace/listings/%s/buy"), *Listing.ListingId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Listing](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Settled purchase of %s (%lld Scrip)."),
					*Listing.DisplayName, static_cast<long long>(Listing.PriceCredits));
				HUD->RequestBetaWallet();
				HUD->RequestBetaMarketplace();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Marketplace purchase failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::ListSelectedStashOnMarket()
{
	if (Beta.bBusy) { return; }
	if (!Frontend.bFrontendDataAvailable || Frontend.FrontendProfile.Stash.IsEmpty())
	{
		Frontend.PrimaryMenuFeedback = TEXT("Open Character & Stash first to select an item to list.");
		return;
	}
	const int32 StashIdx = Frontend.FrontendProfile.Stash.IsValidIndex(Frontend.SelectedStashItem)
		? Frontend.SelectedStashItem : 0;
	const FProximaFrontendItem StashItem = Frontend.FrontendProfile.Stash[StashIdx];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("instance_id"), StashItem.InstanceId);
	Payload->SetStringField(TEXT("definition_id"), StashItem.DefinitionId);
	Payload->SetNumberField(TEXT("quantity"), 1);
	Payload->SetNumberField(TEXT("unit_price"), 250);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("mkt-list")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/marketplace/listings"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = TEXT("Listed stash item on Player Marketplace.");
				HUD->RequestBetaMarketplace();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Create listing failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::CancelSelectedMarketListing()
{
	if (Beta.bBusy || !Beta.MarketListings.IsValidIndex(Beta.MarketSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select one of your active listings to cancel.");
		return;
	}
	const FProximaBetaMarketListing Listing = Beta.MarketListings[Beta.MarketSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("mkt-cancel")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/marketplace/listings/%s/cancel"), *Listing.ListingId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = TEXT("Listing cancelled — item returned to stash.");
				HUD->RequestBetaMarketplace();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Cancel listing failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaHideout(bool bSilent)
{
	const uint64 Gen = ++Beta.HideoutRequestGeneration;
	if (!bSilent)
	{
		Beta.StatusFeedback = TEXT("Loading shipboard hideout stations...");
	}
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/hideout/state"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, bSilent](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.HideoutRequestGeneration != Gen) { return; }
			TArray<FProximaBetaHideoutStation> Stations;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseHideoutStations(Response.Body, Stations))
			{
				HUD->Beta.HideoutStations = MoveTemp(Stations);
				HUD->Beta.bHideoutLoaded = true;
				HUD->Beta.HideoutSelected = FMath::Clamp(HUD->Beta.HideoutSelected, 0, FMath::Max(0, HUD->Beta.HideoutStations.Num() - 1));
				if (!bSilent)
				{
					HUD->Beta.StatusFeedback = FString::Printf(TEXT("Loaded %d hideout stations."), HUD->Beta.HideoutStations.Num());
					HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
				}
			}
			else if (!bSilent)
			{
				HUD->Beta.bHideoutLoaded = false;
				HUD->Beta.HideoutStations.Reset();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Hideout state unavailable: %s"), *Response.ErrorMessage.Left(140));
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		if (!bSilent)
		{
			Beta.StatusFeedback = Failure;
			Frontend.PrimaryMenuFeedback = Failure;
		}
	}
}

void AProximaRaidHUD::UpgradeSelectedHideoutStation()
{
	if (Beta.bBusy || !Beta.HideoutStations.IsValidIndex(Beta.HideoutSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select a hideout station to upgrade.");
		return;
	}
	const FProximaBetaHideoutStation Station = Beta.HideoutStations[Beta.HideoutSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("station_id"), Station.StationId);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("hid-up")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/hideout/stations/%s/upgrade"), *Station.StationId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Station](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Upgraded %s — passive shipboard bonus active."), *Station.DisplayName);
				HUD->RequestBetaWallet();
				HUD->RequestBetaHideout();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Hideout upgrade failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaCraftingRecipes()
{
	const uint64 Gen = ++Beta.CraftingRequestGeneration;
	const int32 StationIdx = FMath::Clamp(Beta.CraftStationFilter, 0, static_cast<int32>(UE_ARRAY_COUNT(CraftStationFilterIds)) - 1);
	const FString StationQuery = FCString::Strlen(CraftStationFilterIds[StationIdx]) > 0
		? FString::Printf(TEXT("&station_id=%s"), CraftStationFilterIds[StationIdx]) : FString();
	const FString Path = FString::Printf(TEXT("/v1/crafting/recipes?page=%d&limit=8%s"),
		FMath::Max(1, Beta.CraftPage), *StationQuery);

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), Path, nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.CraftingRequestGeneration != Gen) { return; }
			FProximaBetaCraftingCatalog Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.Crafting = MoveTemp(Parsed);
				HUD->Beta.CraftSelected = FMath::Clamp(HUD->Beta.CraftSelected, 0, FMath::Max(0, HUD->Beta.Crafting.Recipes.Num() - 1));
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Crafting catalog: %d recipes (page %d/%d)."),
					HUD->Beta.Crafting.TotalCount, HUD->Beta.Crafting.Page, HUD->Beta.Crafting.TotalPages);
			}
			else
			{
				HUD->Beta.Crafting = FProximaBetaCraftingCatalog();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Crafting recipes unavailable: %s"), *Response.ErrorMessage.Left(140));
			}
			if (HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::HideoutCrafting && HUD->Beta.HideoutSubTab == 1)
			{
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.StatusFeedback = Failure;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::ExecuteSelectedCraftingRecipe()
{
	if (Beta.bBusy || !Beta.Crafting.Recipes.IsValidIndex(Beta.CraftSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select a crafting recipe to execute.");
		return;
	}
	const FProximaBetaCraftingRecipe Recipe = Beta.Crafting.Recipes[Beta.CraftSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("recipe_id"), Recipe.RecipeId);
	Payload->SetNumberField(TEXT("quantity"), 1);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("craft")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/crafting/execute"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Recipe](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Crafted %s x%d into durable stash."),
					*Recipe.OutputName, Recipe.OutputQuantity);
				HUD->RequestBetaWallet();
				HUD->RequestBetaCraftingRecipes();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Crafting failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaFactions(bool bSilent)
{
	const uint64 Gen = ++Beta.FactionsRequestGeneration;
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/factions/standing"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, bSilent](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.FactionsRequestGeneration != Gen) { return; }
			TArray<FProximaBetaFactionStanding> Parsed;
			if (Response.bSucceeded && FProximaBetaApiBridge::ParseFactionStandings(Response.Body, Parsed))
			{
				HUD->Beta.Factions = MoveTemp(Parsed);
				HUD->Beta.bFactionsLoaded = true;
				HUD->Beta.FactionSelected = FMath::Clamp(HUD->Beta.FactionSelected, 0, FMath::Max(0, HUD->Beta.Factions.Num() - 1));
				if (!bSilent)
				{
					HUD->Beta.StatusFeedback = FString::Printf(TEXT("Loaded standing across %d shipboard factions."), HUD->Beta.Factions.Num());
					if (HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders && HUD->Beta.FactionsQuestsSubTab == 2)
					{
						HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
					}
				}
			}
			else if (!bSilent)
			{
				HUD->Beta.bFactionsLoaded = false;
				HUD->Beta.Factions.Reset();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Faction standing unavailable: %s"), *Response.ErrorMessage.Left(140));
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		if (!bSilent)
		{
			Frontend.PrimaryMenuFeedback = Failure;
		}
	}
}

void AProximaRaidHUD::RequestBetaQuests()
{
	const uint64 Gen = ++Beta.QuestsRequestGeneration;
	const int32 TierIdx = FMath::Clamp(Beta.QuestTierFilter, 0, static_cast<int32>(UE_ARRAY_COUNT(QuestTierFilterValues)) - 1);
	const FString TierQuery = FCString::Strlen(QuestTierFilterValues[TierIdx]) > 0
		? FString::Printf(TEXT("&tier=%s"), QuestTierFilterValues[TierIdx]) : FString();
	const FString Path = FString::Printf(TEXT("/v1/quests/catalog?page=%d&limit=8%s"),
		FMath::Max(1, Beta.QuestPage), *TierQuery);

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("GET"), Path, nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.QuestsRequestGeneration != Gen) { return; }
			FProximaBetaQuestCatalog Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.Quests = MoveTemp(Parsed);
				HUD->Beta.QuestSelected = FMath::Clamp(HUD->Beta.QuestSelected, 0, FMath::Max(0, HUD->Beta.Quests.Quests.Num() - 1));
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Quest catalog: %d shipboard quests (page %d/%d)."),
					HUD->Beta.Quests.TotalCount, HUD->Beta.Quests.Page, HUD->Beta.Quests.TotalPages);
			}
			else
			{
				HUD->Beta.Quests = FProximaBetaQuestCatalog();
				HUD->Beta.StatusFeedback = FString::Printf(TEXT("Quest catalog unavailable: %s"), *Response.ErrorMessage.Left(140));
			}
			if (HUD->Frontend.PrimaryMenuState.Page == EProximaPrimaryMenuPage::MissionProviders && HUD->Beta.FactionsQuestsSubTab == 1)
			{
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.StatusFeedback;
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::AcceptSelectedBetaQuest()
{
	if (Beta.bBusy || !Beta.Quests.Quests.IsValidIndex(Beta.QuestSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select a quest to accept.");
		return;
	}
	if (Frontend.SecurityStatus.Probation == EProximaFrontendProbation::Active)
	{
		Frontend.PrimaryMenuFeedback = TEXT("Quest acceptance blocked: Security Probation active.");
		return;
	}
	const FProximaBetaQuestEntry Quest = Beta.Quests.Quests[Beta.QuestSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("quest_id"), Quest.QuestId);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("quest-acc")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/quests/%s/accept"), *Quest.QuestId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Quest](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			HUD->Frontend.PrimaryMenuFeedback = Response.bSucceeded
				? FString::Printf(TEXT("Accepted quest: %s"), *Quest.Title)
				: FString::Printf(TEXT("Quest acceptance failed: %s"), *Response.ErrorMessage.Left(140));
			HUD->RequestBetaQuests();
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::ClaimSelectedBetaQuest()
{
	if (Beta.bBusy || !Beta.Quests.Quests.IsValidIndex(Beta.QuestSelected))
	{
		Frontend.PrimaryMenuFeedback = TEXT("Select a completed quest to claim rewards.");
		return;
	}
	const FProximaBetaQuestEntry Quest = Beta.Quests.Quests[Beta.QuestSelected];
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("quest_id"), Quest.QuestId);
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("quest-clm")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"),
		FString::Printf(TEXT("/v1/quests/%s/claim"), *Quest.QuestId), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen, Quest](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			if (Response.bSucceeded)
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Claimed rewards for %s (%s)."),
					*Quest.Title, *Quest.RewardSummary);
				HUD->RequestBetaWallet();
				HUD->RequestBetaFactions();
				HUD->RequestBetaQuests();
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Quest claim failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaSocialOverview()
{
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/social/overview"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			FProximaBetaSocialOverview Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.SocialOverview = MoveTemp(Parsed);
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::QuickAddBetaFriend()
{
	if (Beta.bBusy) { return; }
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("friend_account_id"), TEXT("shipboard-watch-ally"));
	Payload->SetStringField(TEXT("display_name"), TEXT("Shipboard Watch Ally"));
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("friend")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/social/friends"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			HUD->Frontend.PrimaryMenuFeedback = Response.bSucceeded
				? TEXT("Friend request transmitted to shipboard crew registry.")
				: FString::Printf(TEXT("Friend request failed: %s"), *Response.ErrorMessage.Left(140));
			HUD->RequestBetaSocialOverview();
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::QuickCreateBetaGuild()
{
	if (Beta.bBusy) { return; }
	const uint64 Gen = ++Beta.RequestGeneration;
	Beta.bBusy = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("name"), TEXT("Deck 04 Salvage Syndicate"));
	Payload->SetStringField(TEXT("tag"), TEXT("D04"));
	Payload->SetStringField(TEXT("idempotency_key"), NewIdempotencyKey(TEXT("guild")));
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/social/guilds"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, Gen](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD || HUD->Beta.RequestGeneration != Gen) { return; }
			HUD->Beta.bBusy = false;
			HUD->Frontend.PrimaryMenuFeedback = Response.bSucceeded
				? TEXT("Shipboard guild charter registered.")
				: FString::Printf(TEXT("Guild creation failed: %s"), *Response.ErrorMessage.Left(140));
			HUD->RequestBetaSocialOverview();
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Beta.bBusy = false;
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::RequestBetaVoiceSession()
{
	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	FProximaBetaApiBridge::SendRequest(TEXT("GET"), TEXT("/v1/voice/session"), nullptr,
		FProximaBetaApiCompletion::CreateLambda([WeakHud](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			FProximaBetaVoiceState Parsed;
			if (Response.bSucceeded && Parsed.Read(Response.Body))
			{
				HUD->Beta.Voice = MoveTemp(Parsed);
				HUD->FrontendLayout.Reset();
			}
		}), Failure);
}

void AProximaRaidHUD::CycleVoiceChannel()
{
	const FString NextChannel = Beta.Voice.NextChannel();
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("channel"), NextChannel);
	Payload->SetBoolField(TEXT("push_to_talk"), Beta.Voice.bPushToTalk);

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/voice/channel"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, NextChannel](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			if (Response.bSucceeded)
			{
				FProximaBetaVoiceState Parsed;
				if (Parsed.Read(Response.Body))
				{
					HUD->Beta.Voice = MoveTemp(Parsed);
				}
				else
				{
					HUD->Beta.Voice.Channel = NextChannel;
					HUD->Beta.Voice.bLoaded = true;
				}
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Voice channel switched to %s."), *HUD->Beta.Voice.DisplayChannelUpper());
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Voice channel switch failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::ToggleVoicePtt()
{
	const bool bNewPtt = !Beta.Voice.bPushToTalk;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("channel"), Beta.Voice.Channel);
	Payload->SetBoolField(TEXT("push_to_talk"), bNewPtt);

	const TWeakObjectPtr<AProximaRaidHUD> WeakHud(this);
	FString Failure;
	if (!FProximaBetaApiBridge::SendRequest(TEXT("POST"), TEXT("/v1/voice/channel"), Payload,
		FProximaBetaApiCompletion::CreateLambda([WeakHud, bNewPtt](const FProximaBetaApiResponse& Response)
		{
			AProximaRaidHUD* HUD = WeakHud.Get();
			if (!HUD) { return; }
			if (Response.bSucceeded)
			{
				FProximaBetaVoiceState Parsed;
				if (Parsed.Read(Response.Body))
				{
					HUD->Beta.Voice = MoveTemp(Parsed);
				}
				else
				{
					HUD->Beta.Voice.bPushToTalk = bNewPtt;
				}
				HUD->Frontend.PrimaryMenuFeedback = HUD->Beta.Voice.bPushToTalk
					? TEXT("Voice mode set to Push-To-Talk [V].")
					: TEXT("Voice mode set to Open Mic.");
			}
			else
			{
				HUD->Frontend.PrimaryMenuFeedback = FString::Printf(TEXT("Voice update failed: %s"), *Response.ErrorMessage.Left(140));
			}
			HUD->FrontendLayout.Reset();
		}), Failure))
	{
		Frontend.PrimaryMenuFeedback = Failure;
	}
}

void AProximaRaidHUD::CycleInRaidVoiceChannel()
{
	CycleVoiceChannel();
}

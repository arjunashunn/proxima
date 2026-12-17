#include "UI/ProximaFrontendBetaApi.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	FString EnvVar(const TCHAR* Name)
	{
		return FPlatformMisc::GetEnvironmentVariable(Name).TrimStartAndEnd();
	}

	FString ReadStringAny(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Keys, const FString& Default = FString())
	{
		if (!Obj.IsValid()) { return Default; }
		for (const TCHAR* Key : Keys)
		{
			FString Value;
			if (Obj->HasTypedField<EJson::String>(Key) && Obj->TryGetStringField(Key, Value))
			{
				return Value;
			}
		}
		return Default;
	}

	int64 ReadIntAny(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Keys, int64 Default = 0)
	{
		if (!Obj.IsValid()) { return Default; }
		for (const TCHAR* Key : Keys)
		{
			double Num = 0.0;
			if (Obj->HasTypedField<EJson::Number>(Key) && Obj->TryGetNumberField(Key, Num) && FMath::IsFinite(Num))
			{
				return static_cast<int64>(FMath::RoundToDouble(Num));
			}
		}
		return Default;
	}

	double ReadDoubleAny(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Keys, double Default = 0.0)
	{
		if (!Obj.IsValid()) { return Default; }
		for (const TCHAR* Key : Keys)
		{
			double Num = 0.0;
			if (Obj->HasTypedField<EJson::Number>(Key) && Obj->TryGetNumberField(Key, Num) && FMath::IsFinite(Num))
			{
				return Num;
			}
		}
		return Default;
	}

	bool ReadBoolAny(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Keys, bool Default = false)
	{
		if (!Obj.IsValid()) { return Default; }
		for (const TCHAR* Key : Keys)
		{
			bool Val = false;
			if (Obj->HasTypedField<EJson::Boolean>(Key) && Obj->TryGetBoolField(Key, Val))
			{
				return Val;
			}
		}
		return Default;
	}

	const TArray<TSharedPtr<FJsonValue>>* FindArrayAny(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Keys)
	{
		if (!Obj.IsValid()) { return nullptr; }
		for (const TCHAR* Key : Keys)
		{
			const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
			if (Obj->TryGetArrayField(Key, Arr) && Arr)
			{
				return Arr;
			}
		}
		return nullptr;
	}

	bool CheckOkIfPresent(const TSharedPtr<FJsonObject>& Body)
	{
		if (!Body.IsValid()) { return false; }
		if (Body->HasField(TEXT("ok")))
		{
			bool bOk = false;
			return Body->TryGetBoolField(TEXT("ok"), bOk) && bOk;
		}
		return true;
	}

	FString PrettifyIdentifier(const FString& RawId)
	{
		if (RawId.IsEmpty()) { return FString(); }
		FString Tail = RawId;
		int32 LastDot = INDEX_NONE;
		if (Tail.FindLastChar(TEXT('.'), LastDot) && LastDot + 1 < Tail.Len())
		{
			Tail = Tail.Mid(LastDot + 1);
		}
		Tail.ReplaceInline(TEXT("_"), TEXT(" "));
		Tail.TrimStartAndEndInline();
		bool bCapNext = true;
		for (int32 Idx = 0; Idx < Tail.Len(); ++Idx)
		{
			if (Tail[Idx] == TEXT(' '))
			{
				bCapNext = true;
			}
			else if (bCapNext)
			{
				Tail[Idx] = FChar::ToUpper(Tail[Idx]);
				bCapNext = false;
			}
		}
		return Tail;
	}

	int32 StandingTierToRank(const FString& TierName)
	{
		if (TierName.Equals(TEXT("Command"), ESearchCase::IgnoreCase)) { return 3; }
		if (TierName.Equals(TEXT("Trusted"), ESearchCase::IgnoreCase)) { return 2; }
		return 1;
	}

	FString FormatBonusObject(const TSharedPtr<FJsonObject>& BonusObj)
	{
		if (!BonusObj.IsValid() || BonusObj->Values.IsEmpty()) { return FString(); }
		TArray<FString> Parts;
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : BonusObj->Values)
		{
			if (!Pair.Value.IsValid()) { continue; }
			const FString Label = PrettifyIdentifier(Pair.Key);
			if (Pair.Value->Type == EJson::Number)
			{
				const int64 Val = static_cast<int64>(FMath::RoundToDouble(Pair.Value->AsNumber()));
				const bool bIsPct = Pair.Key.EndsWith(TEXT("_pct"), ESearchCase::IgnoreCase);
				Parts.Add(bIsPct
					? FString::Printf(TEXT("%s: +%lld%%"), *Label, static_cast<long long>(Val))
					: FString::Printf(TEXT("%s: %lld"), *Label, static_cast<long long>(Val)));
			}
			else if (Pair.Value->Type == EJson::String)
			{
				Parts.Add(FString::Printf(TEXT("%s: %s"), *Label, *Pair.Value->AsString()));
			}
		}
		return FString::Join(Parts, TEXT(" | "));
	}

	FString FormatIngredientsArray(const TArray<TSharedPtr<FJsonValue>>* Arr)
	{
		if (!Arr || Arr->IsEmpty()) { return TEXT("No item inputs"); }
		TArray<FString> Parts;
		for (const TSharedPtr<FJsonValue>& Val : *Arr)
		{
			if (!Val.IsValid()) { continue; }
			if (Val->Type == EJson::String)
			{
				Parts.Add(Val->AsString());
			}
			else if (const TSharedPtr<FJsonObject> Ing = Val->AsObject())
			{
				FString Name = ReadStringAny(Ing, { TEXT("display_name"), TEXT("name"), TEXT("item_name") });
				if (Name.IsEmpty())
				{
					Name = PrettifyIdentifier(ReadStringAny(Ing, { TEXT("definition_id"), TEXT("item_id") }, TEXT("Material")));
				}
				const int64 Qty = FMath::Max<int64>(1, ReadIntAny(Ing, { TEXT("quantity"), TEXT("count"), TEXT("required") }, 1));
				if (Ing->HasTypedField<EJson::Number>(TEXT("owned")))
				{
					const int64 Owned = FMath::Max<int64>(0, ReadIntAny(Ing, { TEXT("owned") }, 0));
					Parts.Add(FString::Printf(TEXT("%s %lld/%lld"), *Name, static_cast<long long>(Owned), static_cast<long long>(Qty)));
				}
				else
				{
					Parts.Add(FString::Printf(TEXT("%s x%lld"), *Name, static_cast<long long>(Qty)));
				}
			}
		}
		return Parts.IsEmpty() ? TEXT("No item inputs") : FString::Join(Parts, TEXT(", "));
	}
}

bool FProximaBetaApiBridge::IsAvailable()
{
	FString BaseUrl;
	FString Token;
	FString Failure;
	return ResolvePlayerServiceConfig(BaseUrl, Token, Failure);
}

bool FProximaBetaApiBridge::ResolvePlayerServiceConfig(FString& OutBaseUrl, FString& OutBearerToken, FString& OutFailure)
{
	OutBaseUrl.Reset();
	OutBearerToken.Reset();
	OutFailure.Reset();

	const FString Mode = EnvVar(TEXT("PROXIMA_SERVICE_MODE"));
	OutBaseUrl = EnvVar(TEXT("PROXIMA_SERVICE_BASE_URL"));

	if (Mode == TEXT("local-listen-server"))
	{
		const FString LoopbackPrefix = TEXT("http://127.0.0.1:");
		const FString PortText = OutBaseUrl.StartsWith(LoopbackPrefix)
			? OutBaseUrl.Mid(LoopbackPrefix.Len()) : FString();
		int32 Port = 0;
		if (PortText.IsEmpty() || PortText.Contains(TEXT("/")) || PortText.Contains(TEXT("@")) ||
			PortText.Contains(TEXT("?")) || PortText.Contains(TEXT("#")) ||
			!LexTryParseString(Port, *PortText) || Port < 1 || Port > 65535)
		{
			OutFailure = TEXT("Local service requires PROXIMA_SERVICE_BASE_URL=http://127.0.0.1:<port>.");
			return false;
		}
		OutBearerToken = EnvVar(TEXT("PROXIMA_LOCAL_PLAYER_TOKEN"));
	}
	else if (Mode == TEXT("dedicated-server"))
	{
		if (!OutBaseUrl.StartsWith(TEXT("https://")) ||
			OutBaseUrl.Contains(TEXT("@")) || OutBaseUrl.Contains(TEXT("?")) || OutBaseUrl.Contains(TEXT("#")))
		{
			OutFailure = TEXT("Dedicated service requires an explicit HTTPS base URL.");
			return false;
		}
		OutBearerToken = EnvVar(TEXT("PROXIMA_LOCAL_PLAYER_TOKEN"));
	}
	else
	{
		OutFailure = TEXT("PROXIMA_SERVICE_MODE must be local-listen-server or dedicated-server.");
		return false;
	}

	if (OutBaseUrl.IsEmpty() || OutBearerToken.Len() < 32)
	{
		OutFailure = TEXT("Authenticated player service URL or token unavailable.");
		return false;
	}
	while (OutBaseUrl.EndsWith(TEXT("/")))
	{
		OutBaseUrl.LeftChopInline(1, EAllowShrinking::No);
	}
	return true;
}

bool FProximaBetaApiBridge::SendRequest(
	const FString& Method,
	const FString& Path,
	const TSharedPtr<FJsonObject>& Body,
	FProximaBetaApiCompletion Completion,
	FString& OutFailure)
{
	FString BaseUrl;
	FString Token;
	if (!ResolvePlayerServiceConfig(BaseUrl, Token, OutFailure))
	{
		return false;
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(BaseUrl + Path);
	Request->SetVerb(Method);
	Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetTimeout(12.0f);

	if (Body.IsValid())
	{
		FString Payload;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Payload);
		if (!FJsonSerializer::Serialize(Body.ToSharedRef(), Writer))
		{
			OutFailure = TEXT("Failed to serialize request payload.");
			return false;
		}
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json; charset=utf-8"));
		Request->SetContentAsString(Payload);
	}

	Request->OnProcessRequestComplete().BindLambda(
		[Completion = MoveTemp(Completion)](FHttpRequestPtr, FHttpResponsePtr HttpResponse, bool bConnected)
		{
			FProximaBetaApiResponse Result;
			if (!bConnected || !HttpResponse.IsValid())
			{
				Result.bSucceeded = false;
				Result.ErrorCode = TEXT("SERVICE_UNREACHABLE");
				Result.ErrorMessage = TEXT("Game API unreachable. Ensure local game-api server is running.");
				Completion.ExecuteIfBound(Result);
				return;
			}
			Result.HttpStatus = HttpResponse->GetResponseCode();
			const FString Content = HttpResponse->GetContentAsString();
			TSharedPtr<FJsonObject> Parsed;
			if (!Content.IsEmpty())
			{
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Content), Parsed);
			}
			Result.Body = Parsed;
			if (Result.HttpStatus >= 200 && Result.HttpStatus < 300 && Parsed.IsValid() && CheckOkIfPresent(Parsed))
			{
				Result.bSucceeded = true;
			}
			else
			{
				Result.bSucceeded = false;
				const TSharedPtr<FJsonObject>* ErrorObjPtr = nullptr;
				const TSharedPtr<FJsonObject> ErrorSource = (Parsed.IsValid() && Parsed->TryGetObjectField(TEXT("error"), ErrorObjPtr) && ErrorObjPtr && ErrorObjPtr->IsValid())
					? *ErrorObjPtr : Parsed;
				Result.ErrorCode = ReadStringAny(ErrorSource, { TEXT("code"), TEXT("error_code"), TEXT("error") },
					FString::Printf(TEXT("HTTP_%d"), Result.HttpStatus));
				Result.ErrorMessage = ReadStringAny(ErrorSource, { TEXT("message"), TEXT("error_message"), TEXT("reason") },
					FString::Printf(TEXT("Service request failed (HTTP %d)."), Result.HttpStatus));
			}
			Completion.ExecuteIfBound(Result);
		});

	if (!Request->ProcessRequest())
	{
		OutFailure = TEXT("Unable to queue HTTP request.");
		return false;
	}
	return true;
}

bool FProximaBetaWallet::Read(const TSharedPtr<FJsonObject>& Body)
{
	if (!CheckOkIfPresent(Body)) { return false; }
	const TSharedPtr<FJsonObject>* WalletObjPtr = nullptr;
	const TSharedPtr<FJsonObject> Source = (Body->TryGetObjectField(TEXT("wallet"), WalletObjPtr) && WalletObjPtr && WalletObjPtr->IsValid())
		? *WalletObjPtr : Body;
	if (!Source.IsValid()) { return false; }

	const bool bHasCredits = Source->HasTypedField<EJson::Number>(TEXT("credits")) ||
		Source->HasTypedField<EJson::Number>(TEXT("balance")) ||
		Source->HasTypedField<EJson::Number>(TEXT("ship_scrip"));
	if (!bHasCredits) { return false; }

	Credits = ReadIntAny(Source, { TEXT("credits"), TEXT("balance"), TEXT("ship_scrip") }, 0);
	OperatorLevel = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Source, { TEXT("level"), TEXT("operator_level") }, 1)));
	CurrentXp = FMath::Max<int64>(0, ReadIntAny(Source, { TEXT("xp"), TEXT("current_xp"), TEXT("experience") }, 0));
	const int64 DefaultNextXp = FMath::Max<int64>(50, static_cast<int64>(50) * OperatorLevel * OperatorLevel);
	NextLevelXp = FMath::Max<int64>(50, ReadIntAny(Source, { TEXT("next_level_xp"), TEXT("xp_to_next_level"), TEXT("next_xp") }, DefaultNextXp));
	ProgressionTier = ReadStringAny(Source, { TEXT("progression_tier"), TEXT("tier") },
		OperatorLevel >= 40 ? TEXT("End Game") : OperatorLevel >= 20 ? TEXT("Mid Game") : TEXT("Beginning"));
	FString RawCurrency = ReadStringAny(Source, { TEXT("currency_name"), TEXT("currency_label"), TEXT("currency") }, TEXT("SHIP SCRIP"));
	RawCurrency.ReplaceInline(TEXT("_"), TEXT(" "));
	CurrencyLabel = RawCurrency.TrimStartAndEnd().ToUpper();
	if (CurrencyLabel.IsEmpty()) { CurrencyLabel = TEXT("SHIP SCRIP"); }
	bLoaded = true;
	return true;
}

bool FProximaBetaApiBridge::ParseTraderItems(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaTraderItem>& OutItems)
{
	OutItems.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }

	TMap<FString, TPair<FString, FString>> FactionToTrader;
	const TArray<TSharedPtr<FJsonValue>>* Traders = FindArrayAny(Body, { TEXT("traders"), TEXT("vendors") });
	if (Traders)
	{
		for (const TSharedPtr<FJsonValue>& TraderVal : *Traders)
		{
			const TSharedPtr<FJsonObject> Trader = TraderVal.IsValid() ? TraderVal->AsObject() : nullptr;
			if (!Trader.IsValid()) { continue; }
			const FString FactionId = ReadStringAny(Trader, { TEXT("faction_id") });
			const FString TraderId = ReadStringAny(Trader, { TEXT("trader_id"), TEXT("id") },
				FactionId.IsEmpty() ? TEXT("shipboard_quartermaster") : FString::Printf(TEXT("trader.%s"), *FactionId));
			const FString TraderName = ReadStringAny(Trader, { TEXT("display_name"), TEXT("name") }, TEXT("Ship Quartermaster"));
			if (!FactionId.IsEmpty())
			{
				FactionToTrader.Add(FactionId, TPair<FString, FString>(TraderId, TraderName));
			}
		}
	}

	auto ParseOffer = [&OutItems, &FactionToTrader](const TSharedPtr<FJsonObject>& Obj, const FString& FallbackTraderId, const FString& FallbackTraderName)
	{
		if (!Obj.IsValid()) { return; }
		FProximaBetaTraderItem Item;
		const FString FactionId = ReadStringAny(Obj, { TEXT("faction_id") });
		FString ResolvedTraderId = FallbackTraderId;
		FString ResolvedTraderName = FallbackTraderName;
		if (const TPair<FString, FString>* Mapped = FactionToTrader.Find(FactionId))
		{
			ResolvedTraderId = Mapped->Key;
			ResolvedTraderName = Mapped->Value;
		}
		else if (!FactionId.IsEmpty())
		{
			ResolvedTraderId = FString::Printf(TEXT("trader.%s"), *FactionId);
			ResolvedTraderName = PrettifyIdentifier(FactionId);
		}
		Item.TraderId = ReadStringAny(Obj, { TEXT("trader_id"), TEXT("vendor_id") }, ResolvedTraderId);
		Item.TraderName = ReadStringAny(Obj, { TEXT("trader_name"), TEXT("vendor_name") }, ResolvedTraderName);
		Item.ItemId = ReadStringAny(Obj, { TEXT("item_id"), TEXT("offer_id"), TEXT("id"), TEXT("definition_id") });
		Item.DefinitionId = ReadStringAny(Obj, { TEXT("definition_id"), TEXT("item_definition_id"), TEXT("item_id") }, Item.ItemId);
		Item.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("name"), TEXT("title") }, PrettifyIdentifier(Item.DefinitionId));
		Item.Category = ReadStringAny(Obj, { TEXT("category"), TEXT("type") }, TEXT("utility"));
		Item.Rarity = ReadStringAny(Obj, { TEXT("rarity"), TEXT("tier") }, TEXT("Common"));
		Item.StatsSummary = ReadStringAny(Obj, { TEXT("stats_summary"), TEXT("stats"), TEXT("description") }, TEXT("Shipboard issue gear"));
		Item.BuyCredits = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("base_price"), TEXT("price_credits"), TEXT("buy_price"), TEXT("price"), TEXT("cost") }, 0));
		Item.SellCredits = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("sell_price"), TEXT("sell_credits") }, Item.BuyCredits / 2));
		Item.Stock = static_cast<int32>(ReadIntAny(Obj, { TEXT("stock"), TEXT("quantity"), TEXT("available_stock"), TEXT("max_stack_quantity") }, 99));
		const FString RequiredStanding = ReadStringAny(Obj, { TEXT("required_standing_tier") });
		Item.RequiredRank = static_cast<int32>(ReadIntAny(Obj, { TEXT("required_rank"), TEXT("trader_tier"), TEXT("tier_required") },
			RequiredStanding.IsEmpty() ? 1 : StandingTierToRank(RequiredStanding)));
		Item.bUnlocked = ReadBoolAny(Obj, { TEXT("unlocked") }, true);
		if (!Item.DefinitionId.IsEmpty() && !Item.DisplayName.IsEmpty())
		{
			OutItems.Add(MoveTemp(Item));
		}
	};

	// Backend /v1/economy/traders returns top-level `items` alongside `traders` metadata.
	if (const TArray<TSharedPtr<FJsonValue>>* Items = FindArrayAny(Body, { TEXT("items"), TEXT("offers"), TEXT("catalog") }))
	{
		for (const TSharedPtr<FJsonValue>& Val : *Items)
		{
			ParseOffer(Val.IsValid() ? Val->AsObject() : nullptr, TEXT("shipboard_quartermaster"), TEXT("Ship Quartermaster"));
		}
		return true;
	}

	if (Traders)
	{
		for (const TSharedPtr<FJsonValue>& TraderVal : *Traders)
		{
			const TSharedPtr<FJsonObject> Trader = TraderVal.IsValid() ? TraderVal->AsObject() : nullptr;
			if (!Trader.IsValid()) { continue; }
			const FString TraderId = ReadStringAny(Trader, { TEXT("trader_id"), TEXT("id") }, TEXT("shipboard_quartermaster"));
			const FString TraderName = ReadStringAny(Trader, { TEXT("display_name"), TEXT("name") }, TEXT("Ship Quartermaster"));
			if (const TArray<TSharedPtr<FJsonValue>>* Inventory = FindArrayAny(Trader, { TEXT("inventory"), TEXT("items"), TEXT("offers"), TEXT("catalog") }))
			{
				for (const TSharedPtr<FJsonValue>& OfferVal : *Inventory)
				{
					ParseOffer(OfferVal.IsValid() ? OfferVal->AsObject() : nullptr, TraderId, TraderName);
				}
			}
			else if (Trader->HasField(TEXT("definition_id")) || Trader->HasField(TEXT("base_price")) || Trader->HasField(TEXT("price_credits")))
			{
				ParseOffer(Trader, TraderId, TraderName);
			}
		}
		return true;
	}
	return false;
}

bool FProximaBetaApiBridge::ParseMarketListings(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaMarketListing>& OutListings)
{
	OutListings.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Listings = FindArrayAny(Body, { TEXT("listings"), TEXT("items"), TEXT("orders") });
	if (!Listings) { return false; }

	const FString ViewerAccount = ReadStringAny(Body, { TEXT("account_id"), TEXT("viewer_account_id") });
	for (const TSharedPtr<FJsonValue>& Val : *Listings)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaMarketListing Listing;
		Listing.ListingId = ReadStringAny(Obj, { TEXT("listing_id"), TEXT("id") });
		Listing.SellerId = ReadStringAny(Obj, { TEXT("seller_account_id"), TEXT("seller_id"), TEXT("seller_name") }, TEXT("Operator"));
		Listing.DefinitionId = ReadStringAny(Obj, { TEXT("definition_id"), TEXT("item_definition_id"), TEXT("item_id") });
		Listing.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("item_name"), TEXT("name") }, PrettifyIdentifier(Listing.DefinitionId));
		Listing.Category = ReadStringAny(Obj, { TEXT("category") }, TEXT("salvage"));
		Listing.Rarity = ReadStringAny(Obj, { TEXT("rarity") }, TEXT("Common"));
		Listing.Quantity = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("quantity"), TEXT("count") }, 1)));
		Listing.PriceCredits = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("total_price"), TEXT("unit_price"), TEXT("price_credits"), TEXT("price"), TEXT("ask_credits") }, 0));
		Listing.Status = ReadStringAny(Obj, { TEXT("status") }, TEXT("ACTIVE"));
		Listing.bOwnedByPlayer = ReadBoolAny(Obj, { TEXT("is_own_listing"), TEXT("owned_by_player"), TEXT("is_seller"), TEXT("mine") },
			!ViewerAccount.IsEmpty() && Listing.SellerId == ViewerAccount);
		if (!Listing.ListingId.IsEmpty())
		{
			OutListings.Add(MoveTemp(Listing));
		}
	}
	return true;
}

bool FProximaBetaApiBridge::ParseHideoutStations(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaHideoutStation>& OutStations)
{
	OutStations.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Stations = FindArrayAny(Body, { TEXT("stations"), TEXT("facilities"), TEXT("modules") });
	if (!Stations) { return false; }

	for (const TSharedPtr<FJsonValue>& Val : *Stations)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaHideoutStation Station;
		Station.StationId = ReadStringAny(Obj, { TEXT("station_id"), TEXT("id") });
		Station.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("name") }, PrettifyIdentifier(Station.StationId));
		Station.Level = static_cast<int32>(FMath::Clamp<int64>(ReadIntAny(Obj, { TEXT("level"), TEXT("current_level") }, 0), 0, 10));
		Station.MaxLevel = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("max_level") }, 5)));

		Station.PassiveBonus = ReadStringAny(Obj, { TEXT("passive_bonus"), TEXT("bonus_summary"), TEXT("current_bonus") });
		if (Station.PassiveBonus.IsEmpty())
		{
			const TSharedPtr<FJsonObject>* BonusObjPtr = nullptr;
			if (Station.Level > 0 && Obj->TryGetObjectField(TEXT("passive_bonuses"), BonusObjPtr) && BonusObjPtr && BonusObjPtr->IsValid())
			{
				Station.PassiveBonus = FormatBonusObject(*BonusObjPtr);
			}
			if (Station.PassiveBonus.IsEmpty())
			{
				Station.PassiveBonus = ReadStringAny(Obj, { TEXT("description") }, TEXT("Operational"));
			}
		}

		Station.NextBonus = ReadStringAny(Obj, { TEXT("next_bonus"), TEXT("next_level_bonus") });

		const TSharedPtr<FJsonObject>* NextUpgradePtr = nullptr;
		const bool bHasNextUpgradeObj = Obj->TryGetObjectField(TEXT("next_upgrade"), NextUpgradePtr) && NextUpgradePtr && NextUpgradePtr->IsValid();
		if (bHasNextUpgradeObj)
		{
			const TSharedPtr<FJsonObject>& NextUpgrade = *NextUpgradePtr;
			Station.UpgradeCostCredits = FMath::Max<int64>(0, ReadIntAny(NextUpgrade, { TEXT("credit_cost"), TEXT("upgrade_cost_credits"), TEXT("upgrade_cost"), TEXT("cost_credits") }, 0));
			if (const TArray<TSharedPtr<FJsonValue>>* NextMats = FindArrayAny(NextUpgrade, { TEXT("materials"), TEXT("required_materials"), TEXT("upgrade_materials") }))
			{
				Station.RequiredMaterials = FormatIngredientsArray(NextMats);
			}
			if (Station.NextBonus.IsEmpty())
			{
				const int64 TargetLvl = ReadIntAny(NextUpgrade, { TEXT("target_level") }, Station.Level + 1);
				Station.NextBonus = FString::Printf(TEXT("Unlocks Tier %lld station bonuses"), static_cast<long long>(TargetLvl));
			}
		}
		else
		{
			Station.UpgradeCostCredits = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("upgrade_cost_credits"), TEXT("upgrade_cost"), TEXT("cost_credits"), TEXT("next_upgrade_cost") }, 0));
			if (const TArray<TSharedPtr<FJsonValue>>* Mats = FindArrayAny(Obj, { TEXT("required_materials"), TEXT("upgrade_materials"), TEXT("materials") }))
			{
				Station.RequiredMaterials = FormatIngredientsArray(Mats);
			}
			else
			{
				Station.RequiredMaterials = ReadStringAny(Obj, { TEXT("required_materials_summary"), TEXT("materials_summary") });
			}
		}

		Station.bCanUpgrade = ReadBoolAny(Obj, { TEXT("can_upgrade"), TEXT("upgradeable") },
			Station.Level < Station.MaxLevel && (!Obj->HasField(TEXT("next_upgrade")) || bHasNextUpgradeObj));
		if (!Station.StationId.IsEmpty())
		{
			OutStations.Add(MoveTemp(Station));
		}
	}
	return true;
}

bool FProximaBetaCraftingCatalog::Read(const TSharedPtr<FJsonObject>& Body)
{
	Recipes.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Items = FindArrayAny(Body, { TEXT("recipes"), TEXT("items") });
	if (!Items) { return false; }

	const TSharedPtr<FJsonObject>* PaginationPtr = nullptr;
	const TSharedPtr<FJsonObject> Pagination = (Body->TryGetObjectField(TEXT("pagination"), PaginationPtr) && PaginationPtr && PaginationPtr->IsValid())
		? *PaginationPtr : nullptr;

	TotalCount = static_cast<int32>(Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("total_items"), TEXT("total"), TEXT("total_count") },
			ReadIntAny(Body, { TEXT("total_catalog_recipes"), TEXT("total"), TEXT("total_count"), TEXT("total_recipes") }, Items->Num()))
		: ReadIntAny(Body, { TEXT("total"), TEXT("total_count"), TEXT("total_recipes"), TEXT("total_catalog_recipes") }, Items->Num()));
	Page = static_cast<int32>(FMath::Max<int64>(1, Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("page") }, ReadIntAny(Body, { TEXT("page") }, 1))
		: ReadIntAny(Body, { TEXT("page") }, 1)));
	TotalPages = static_cast<int32>(FMath::Max<int64>(1, Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("total_pages"), TEXT("pages") }, ReadIntAny(Body, { TEXT("total_pages"), TEXT("pages") }, 1))
		: ReadIntAny(Body, { TEXT("total_pages"), TEXT("pages") }, 1)));

	for (const TSharedPtr<FJsonValue>& Val : *Items)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaCraftingRecipe Recipe;
		Recipe.RecipeId = ReadStringAny(Obj, { TEXT("recipe_id"), TEXT("id") });
		Recipe.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("name"), TEXT("title") }, PrettifyIdentifier(Recipe.RecipeId));
		Recipe.StationId = ReadStringAny(Obj, { TEXT("station_id"), TEXT("station") }, TEXT("workbench"));
		Recipe.StationName = ReadStringAny(Obj, { TEXT("station_name") }, PrettifyIdentifier(Recipe.StationId));
		Recipe.OutputDefinitionId = ReadStringAny(Obj, { TEXT("output_definition_id"), TEXT("output_item_id") });
		Recipe.OutputName = ReadStringAny(Obj, { TEXT("output_name"), TEXT("output_display_name") },
			Recipe.OutputDefinitionId.IsEmpty() ? Recipe.DisplayName : PrettifyIdentifier(Recipe.OutputDefinitionId));
		Recipe.OutputQuantity = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("output_quantity"), TEXT("yield") }, 1)));
		Recipe.CreditCost = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("credit_cost"), TEXT("cost_credits"), TEXT("fee_credits") }, 0));
		if (const TArray<TSharedPtr<FJsonValue>>* Inputs = FindArrayAny(Obj, { TEXT("ingredients"), TEXT("inputs"), TEXT("materials") }))
		{
			Recipe.IngredientsSummary = FormatIngredientsArray(Inputs);
		}
		else
		{
			Recipe.IngredientsSummary = ReadStringAny(Obj, { TEXT("ingredients_summary") }, TEXT("Check stash inputs"));
		}
		Recipe.bCraftable = ReadBoolAny(Obj, { TEXT("craftable"), TEXT("can_craft"), TEXT("eligible") }, true);
		Recipe.IneligibleReason = ReadStringAny(Obj, { TEXT("ineligible_reason"), TEXT("unavailable_reason"), TEXT("reason") });
		if (!Recipe.bCraftable && Recipe.IneligibleReason.IsEmpty())
		{
			if (!ReadBoolAny(Obj, { TEXT("station_level_met") }, true))
			{
				const int64 ReqLvl = ReadIntAny(Obj, { TEXT("required_station_level") }, 1);
				Recipe.IneligibleReason = FString::Printf(TEXT("Requires %s LV %lld"), *Recipe.StationName, static_cast<long long>(ReqLvl));
			}
			else if (!ReadBoolAny(Obj, { TEXT("credits_met") }, true))
			{
				Recipe.IneligibleReason = TEXT("Insufficient Ship Scrip");
			}
			else if (!ReadBoolAny(Obj, { TEXT("materials_met") }, true))
			{
				Recipe.IneligibleReason = TEXT("Missing required stash materials");
			}
			else
			{
				Recipe.IneligibleReason = TEXT("Requirements not met");
			}
		}
		if (!Recipe.RecipeId.IsEmpty())
		{
			Recipes.Add(MoveTemp(Recipe));
		}
	}
	bLoaded = true;
	return true;
}

bool FProximaBetaInsuranceState::Read(const TSharedPtr<FJsonObject>& Body)
{
	Policies.Reset();
	ActivePolicyCount = 0;
	ClaimableCount = 0;
	if (!CheckOkIfPresent(Body)) { return false; }

	EstimatedPremiumCredits = FMath::Max<int64>(0, ReadIntAny(Body, { TEXT("estimated_premium_credits"), TEXT("loadout_premium_credits"), TEXT("quote_credits"), TEXT("total_premium"), TEXT("premium_credits") }, 0));
	bLoadoutInsured = ReadBoolAny(Body, { TEXT("loadout_insured"), TEXT("insured"), TEXT("active") }, false);

	if (const TArray<TSharedPtr<FJsonValue>>* Arr = FindArrayAny(Body, { TEXT("policies"), TEXT("items") }))
	{
		for (const TSharedPtr<FJsonValue>& Val : *Arr)
		{
			const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
			if (!Obj.IsValid()) { continue; }
			FProximaBetaInsurancePolicy Policy;
			Policy.PolicyId = ReadStringAny(Obj, { TEXT("policy_id"), TEXT("id") });
			Policy.SlotId = ReadStringAny(Obj, { TEXT("slot_id"), TEXT("scope"), TEXT("instance_id") }, TEXT("loadout"));
			FString RawName = ReadStringAny(Obj, { TEXT("item_name"), TEXT("display_name") });
			if (RawName.IsEmpty())
			{
				RawName = PrettifyIdentifier(ReadStringAny(Obj, { TEXT("definition_id") }, TEXT("Insured Loadout")));
			}
			Policy.ItemName = RawName;
			Policy.Status = ReadStringAny(Obj, { TEXT("status"), TEXT("state") }, TEXT("ACTIVE"));
			Policy.PremiumCredits = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("premium_paid"), TEXT("premium_credits"), TEXT("premium"), TEXT("cost_credits") }, 0));
			Policy.bClaimable = ReadBoolAny(Obj, { TEXT("claimable"), TEXT("recoverable") },
				Policy.Status.Equals(TEXT("RETURNED"), ESearchCase::IgnoreCase) ||
				Policy.Status.Equals(TEXT("CLAIMABLE"), ESearchCase::IgnoreCase) ||
				Policy.Status.Equals(TEXT("RECOVERABLE"), ESearchCase::IgnoreCase));
			if (Policy.Status.Equals(TEXT("ACTIVE"), ESearchCase::IgnoreCase))
			{
				++ActivePolicyCount;
				bLoadoutInsured = true;
			}
			if (Policy.bClaimable)
			{
				++ClaimableCount;
			}
			if (!Policy.PolicyId.IsEmpty())
			{
				Policies.Add(MoveTemp(Policy));
			}
		}
	}
	bLoaded = true;
	return true;
}

bool FProximaBetaMatchmakingState::Read(const TSharedPtr<FJsonObject>& Body)
{
	if (!CheckOkIfPresent(Body)) { return false; }
	const TSharedPtr<FJsonObject>* TicketObj = nullptr;
	TSharedPtr<FJsonObject> Source = Body;
	if (Body->TryGetObjectField(TEXT("ticket"), TicketObj) && TicketObj && TicketObj->IsValid())
	{
		Source = *TicketObj;
	}
	else if (Body->TryGetObjectField(TEXT("active_ticket"), TicketObj) && TicketObj && TicketObj->IsValid())
	{
		Source = *TicketObj;
	}
	Status = ReadStringAny(Source, { TEXT("status"), TEXT("state") }, TEXT("IDLE"));
	TicketId = ReadStringAny(Source, { TEXT("ticket_id"), TEXT("id") });
	MapId = ReadStringAny(Source, { TEXT("map_id"), TEXT("sector_id") });
	Region = ReadStringAny(Source, { TEXT("region") }, TEXT("local-loopback"));
	PlayersQueued = static_cast<int32>(FMath::Max<int64>(0, ReadIntAny(Source, { TEXT("players_queued"), TEXT("queue_size"), TEXT("players_waiting") },
		Status.Equals(TEXT("ALLOCATED"), ESearchCase::IgnoreCase) || Status.Equals(TEXT("QUEUED"), ESearchCase::IgnoreCase) ? 1 : 0)));
	EstimatedWaitSeconds = static_cast<int32>(FMath::Max<int64>(0, ReadIntAny(Source, { TEXT("estimated_wait_sec"), TEXT("eta_seconds"), TEXT("estimated_wait") }, 0)));
	bInQueue = ReadBoolAny(Source, { TEXT("in_queue"), TEXT("queued") },
		Status.Equals(TEXT("QUEUED"), ESearchCase::IgnoreCase) ||
		Status.Equals(TEXT("ALLOCATED"), ESearchCase::IgnoreCase) ||
		Status.Equals(TEXT("MATCHING"), ESearchCase::IgnoreCase) ||
		Status.Equals(TEXT("SEARCHING"), ESearchCase::IgnoreCase) ||
		Status.Equals(TEXT("MATCHED"), ESearchCase::IgnoreCase));
	bLoaded = true;
	return true;
}

bool FProximaBetaApiBridge::ParseFactionStandings(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaFactionStanding>& OutFactions)
{
	OutFactions.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Arr = FindArrayAny(Body, { TEXT("factions"), TEXT("standings"), TEXT("items") });
	if (!Arr) { return false; }

	for (const TSharedPtr<FJsonValue>& Val : *Arr)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaFactionStanding Faction;
		Faction.FactionId = ReadStringAny(Obj, { TEXT("faction_id"), TEXT("id") });
		Faction.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("name") }, PrettifyIdentifier(Faction.FactionId));
		Faction.Standing = static_cast<int32>(ReadIntAny(Obj, { TEXT("reputation"), TEXT("standing"), TEXT("rep"), TEXT("points") }, 0));
		const int64 DefaultThreshold = Faction.Standing >= 1500 ? FMath::Max<int64>(1500, Faction.Standing) : (Faction.Standing >= 500 ? 1500 : 500);
		Faction.NextRankThreshold = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("next_tier_reputation"), TEXT("next_rank_threshold"), TEXT("next_threshold"), TEXT("rank_max") }, DefaultThreshold)));
		Faction.RankLabel = ReadStringAny(Obj, { TEXT("tier"), TEXT("rank_label"), TEXT("rank"), TEXT("tier_name") }, TEXT("Neutral"));
		Faction.UnlockedTraderTier = static_cast<int32>(FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("tier_level"), TEXT("unlocked_trader_tier"), TEXT("trader_tier") },
			StandingTierToRank(Faction.RankLabel))));
		Faction.Summary = ReadStringAny(Obj, { TEXT("description"), TEXT("summary"), TEXT("sector_focus") });
		if (!Faction.FactionId.IsEmpty())
		{
			OutFactions.Add(MoveTemp(Faction));
		}
	}
	return true;
}

bool FProximaBetaQuestCatalog::Read(const TSharedPtr<FJsonObject>& Body)
{
	Quests.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Arr = FindArrayAny(Body, { TEXT("quests"), TEXT("missions"), TEXT("items") });
	if (!Arr) { return false; }

	const TSharedPtr<FJsonObject>* PaginationPtr = nullptr;
	const TSharedPtr<FJsonObject> Pagination = (Body->TryGetObjectField(TEXT("pagination"), PaginationPtr) && PaginationPtr && PaginationPtr->IsValid())
		? *PaginationPtr : nullptr;

	TotalCount = static_cast<int32>(Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("total_items"), TEXT("total"), TEXT("total_count") },
			ReadIntAny(Body, { TEXT("total_quests"), TEXT("total"), TEXT("total_count") }, Arr->Num()))
		: ReadIntAny(Body, { TEXT("total"), TEXT("total_count"), TEXT("total_quests") }, Arr->Num()));
	Page = static_cast<int32>(FMath::Max<int64>(1, Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("page") }, ReadIntAny(Body, { TEXT("page") }, 1))
		: ReadIntAny(Body, { TEXT("page") }, 1)));
	TotalPages = static_cast<int32>(FMath::Max<int64>(1, Pagination.IsValid()
		? ReadIntAny(Pagination, { TEXT("total_pages"), TEXT("pages") }, ReadIntAny(Body, { TEXT("total_pages"), TEXT("pages") }, 1))
		: ReadIntAny(Body, { TEXT("total_pages"), TEXT("pages") }, 1)));

	for (const TSharedPtr<FJsonValue>& Val : *Arr)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaQuestEntry Quest;
		Quest.QuestId = ReadStringAny(Obj, { TEXT("quest_id"), TEXT("mission_id"), TEXT("id") });
		Quest.Title = ReadStringAny(Obj, { TEXT("title"), TEXT("display_name"), TEXT("name") }, Quest.QuestId);
		Quest.Tier = ReadStringAny(Obj, { TEXT("tier"), TEXT("phase"), TEXT("stage") }, TEXT("Beginning")).ToLower();
		Quest.FactionId = ReadStringAny(Obj, { TEXT("faction_id") });
		Quest.FactionName = ReadStringAny(Obj, { TEXT("faction_name") }, PrettifyIdentifier(Quest.FactionId));
		Quest.SectorId = ReadStringAny(Obj, { TEXT("map_id"), TEXT("sector_id") });
		Quest.Status = ReadStringAny(Obj, { TEXT("status") }, TEXT("AVAILABLE"));
		Quest.bAvailable = ReadBoolAny(Obj, { TEXT("available"), TEXT("can_accept") },
			Quest.Status.Equals(TEXT("available"), ESearchCase::IgnoreCase));
		Quest.bClaimable = ReadBoolAny(Obj, { TEXT("claimable"), TEXT("can_claim"), TEXT("ready_to_claim") },
			Quest.Status.Equals(TEXT("completed"), ESearchCase::IgnoreCase) ||
			Quest.Status.Equals(TEXT("claimable"), ESearchCase::IgnoreCase) ||
			Quest.Status.Equals(TEXT("ready_to_claim"), ESearchCase::IgnoreCase));
		Quest.UnavailableReason = ReadStringAny(Obj, { TEXT("unavailable_reason"), TEXT("reason") });

		const TSharedPtr<FJsonObject>* RewardsObjPtr = nullptr;
		const TSharedPtr<FJsonObject> RewardsObj = (Obj->TryGetObjectField(TEXT("rewards"), RewardsObjPtr) && RewardsObjPtr && RewardsObjPtr->IsValid())
			? *RewardsObjPtr : nullptr;
		const int64 RewardXp = RewardsObj.IsValid()
			? ReadIntAny(RewardsObj, { TEXT("xp"), TEXT("reward_xp") }, 0)
			: ReadIntAny(Obj, { TEXT("reward_xp"), TEXT("xp_reward") }, 0);
		const int64 RewardCredits = RewardsObj.IsValid()
			? ReadIntAny(RewardsObj, { TEXT("credits"), TEXT("reward_credits") }, 0)
			: ReadIntAny(Obj, { TEXT("reward_credits"), TEXT("credits_reward") }, 0);
		const int64 RewardRep = RewardsObj.IsValid()
			? ReadIntAny(RewardsObj, { TEXT("standing"), TEXT("reputation"), TEXT("faction_standing_delta") }, 0)
			: ReadIntAny(Obj, { TEXT("reward_rep"), TEXT("faction_rep_reward"), TEXT("reputation_reward") }, 0);
		Quest.RewardSummary = ReadStringAny(Obj, { TEXT("reward_summary") });
		if (Quest.RewardSummary.IsEmpty())
		{
			TArray<FString> Rewards;
			if (RewardCredits > 0) { Rewards.Add(FString::Printf(TEXT("+%lld Scrip"), static_cast<long long>(RewardCredits))); }
			if (RewardXp > 0) { Rewards.Add(FString::Printf(TEXT("+%lld XP"), static_cast<long long>(RewardXp))); }
			if (RewardRep > 0) { Rewards.Add(FString::Printf(TEXT("+%lld Rep"), static_cast<long long>(RewardRep))); }
			Quest.RewardSummary = Rewards.IsEmpty() ? TEXT("Faction Standing & Ship Scrip") : FString::Join(Rewards, TEXT("  |  "));
		}

		if (const TArray<TSharedPtr<FJsonValue>>* Objs = FindArrayAny(Obj, { TEXT("objectives"), TEXT("steps") }))
		{
			for (const TSharedPtr<FJsonValue>& ObjVal : *Objs)
			{
				if (!ObjVal.IsValid()) { continue; }
				if (ObjVal->Type == EJson::String)
				{
					Quest.Objectives.Add(ObjVal->AsString());
				}
				else if (const TSharedPtr<FJsonObject> Step = ObjVal->AsObject())
				{
					const FString Desc = ReadStringAny(Step, { TEXT("description"), TEXT("text"), TEXT("title") });
					if (!Desc.IsEmpty()) { Quest.Objectives.Add(Desc); }
				}
			}
		}
		if (Quest.Objectives.IsEmpty())
		{
			const FString Desc = ReadStringAny(Obj, { TEXT("description") });
			if (!Desc.IsEmpty()) { Quest.Objectives.Add(Desc); }
			const int64 Progress = FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("progress") }, 0));
			const int64 Required = FMath::Max<int64>(1, ReadIntAny(Obj, { TEXT("required_count") }, 1));
			Quest.Objectives.Add(FString::Printf(TEXT("Progress: %lld / %lld (%s)"),
				static_cast<long long>(Progress), static_cast<long long>(Required), *PrettifyIdentifier(Quest.SectorId)));
		}

		if (!Quest.QuestId.IsEmpty())
		{
			Quests.Add(MoveTemp(Quest));
		}
	}
	bLoaded = true;
	return true;
}

bool FProximaBetaVoiceState::Read(const TSharedPtr<FJsonObject>& Body)
{
	if (!CheckOkIfPresent(Body)) { return false; }
	const TSharedPtr<FJsonObject>* SessPtr = nullptr;
	const TSharedPtr<FJsonObject> Source = (Body->TryGetObjectField(TEXT("session"), SessPtr) && SessPtr && SessPtr->IsValid())
		? *SessPtr : Body;
	Channel = ReadStringAny(Source, { TEXT("channel"), TEXT("active_channel"), TEXT("mode") }, TEXT("proximity")).ToLower();
	SessionId = ReadStringAny(Source, { TEXT("session_id"), TEXT("channel_token"), TEXT("id") });
	const bool bDefaultConnected = !Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) && !ReadBoolAny(Source, { TEXT("deafened") }, false);
	bConnected = ReadBoolAny(Source, { TEXT("connected"), TEXT("active") }, bDefaultConnected);
	bPushToTalk = ReadBoolAny(Source, { TEXT("push_to_talk"), TEXT("ptt") }, true);
	bTransmitting = ReadBoolAny(Source, { TEXT("transmitting"), TEXT("speaking") }, false);
	ActiveSpeakers = static_cast<int32>(FMath::Max<int64>(0, ReadIntAny(Source, { TEXT("active_speakers"), TEXT("participants") }, 0)));
	bLoaded = true;
	return true;
}

FString FProximaBetaVoiceState::DisplayChannelUpper() const
{
	if (Channel.Equals(TEXT("squad"), ESearchCase::IgnoreCase)) { return TEXT("SQUAD"); }
	if (Channel.Equals(TEXT("guild"), ESearchCase::IgnoreCase)) { return TEXT("GUILD"); }
	if (Channel.Equals(TEXT("muted"), ESearchCase::IgnoreCase) || Channel.Equals(TEXT("mute"), ESearchCase::IgnoreCase)) { return TEXT("MUTED"); }
	return TEXT("PROXIMITY");
}

FString FProximaBetaVoiceState::NextChannel() const
{
	if (Channel.Equals(TEXT("proximity"), ESearchCase::IgnoreCase)) { return TEXT("squad"); }
	if (Channel.Equals(TEXT("squad"), ESearchCase::IgnoreCase)) { return TEXT("guild"); }
	if (Channel.Equals(TEXT("guild"), ESearchCase::IgnoreCase)) { return TEXT("muted"); }
	return TEXT("proximity");
}

bool FProximaBetaSocialOverview::Read(const TSharedPtr<FJsonObject>& Body)
{
	Friends.Reset();
	Guilds.Reset();
	ActiveGuildId.Reset();
	ActiveGuildName.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }

	if (const TArray<TSharedPtr<FJsonValue>>* FriendArr = FindArrayAny(Body, { TEXT("friends") }))
	{
		for (const TSharedPtr<FJsonValue>& Val : *FriendArr)
		{
			if (!Val.IsValid()) { continue; }
			if (Val->Type == EJson::String)
			{
				Friends.Add(Val->AsString());
			}
			else if (const TSharedPtr<FJsonObject> Obj = Val->AsObject())
			{
				const FString Name = ReadStringAny(Obj, { TEXT("display_name"), TEXT("friend_account_id"), TEXT("account_id"), TEXT("accountId"), TEXT("name") });
				const FString Status = ReadStringAny(Obj, { TEXT("status"), TEXT("presence") });
				if (!Name.IsEmpty())
				{
					Friends.Add(Status.IsEmpty() ? Name : FString::Printf(TEXT("%s (%s)"), *Name, *Status));
				}
			}
		}
	}
	if (const TArray<TSharedPtr<FJsonValue>>* GuildArr = FindArrayAny(Body, { TEXT("guilds") }))
	{
		for (const TSharedPtr<FJsonValue>& Val : *GuildArr)
		{
			const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
			if (!Obj.IsValid()) { continue; }
			const FString Id = ReadStringAny(Obj, { TEXT("guild_id"), TEXT("guildId"), TEXT("id") });
			const FString Name = ReadStringAny(Obj, { TEXT("name"), TEXT("display_name") }, Id);
			const FString Role = ReadStringAny(Obj, { TEXT("role") });
			if (!Name.IsEmpty())
			{
				if (ActiveGuildId.IsEmpty())
				{
					ActiveGuildId = Id;
					ActiveGuildName = Name;
				}
				Guilds.Add(Role.IsEmpty() ? Name : FString::Printf(TEXT("%s [%s]"), *Name, *Role));
			}
		}
	}
	bLoaded = true;
	return true;
}

bool FProximaBetaApiBridge::ParseSectorCatalog(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaSectorInfo>& OutSectors)
{
	OutSectors.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Arr = FindArrayAny(Body, { TEXT("maps"), TEXT("sectors"), TEXT("raids") });
	if (!Arr) { return false; }

	int32 Index = 1;
	for (const TSharedPtr<FJsonValue>& Val : *Arr)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		const FString MapIdStr = ReadStringAny(Obj, { TEXT("map_id"), TEXT("sector_id"), TEXT("id") });
		if (MapIdStr.IsEmpty()) { continue; }
		FProximaBetaSectorInfo Sector;
		Sector.MapId = FName(*MapIdStr);
		Sector.DisplayName = ReadStringAny(Obj, { TEXT("display_name"), TEXT("name") }, MapIdStr);
		Sector.SectorNumber = static_cast<int32>(ReadIntAny(Obj, { TEXT("sector_number"), TEXT("index") }, Index));
		Sector.Tier = ReadStringAny(Obj, { TEXT("tier"), TEXT("phase") },
			Sector.SectorNumber <= 4 ? TEXT("beginning") : Sector.SectorNumber <= 8 ? TEXT("mid") : TEXT("end")).ToLower();
		Sector.AreaKm2 = static_cast<float>(ReadDoubleAny(Obj, { TEXT("size_km"), TEXT("area_km2"), TEXT("size_km2") }, 0.26 + 0.015 * (Index - 1)));
		const int32 Decks = static_cast<int32>(ReadIntAny(Obj, { TEXT("stories"), TEXT("decks"), TEXT("deck_count") }, Sector.SectorNumber <= 4 ? 3 : 4));
		Sector.VerticalityLabel = ReadStringAny(Obj, { TEXT("verticality"), TEXT("verticality_label") },
			FString::Printf(TEXT("%d Decks / Ramps / Gantries / Vents"), Decks));
		Sector.BossCount = static_cast<int32>(ReadIntAny(Obj, { TEXT("boss_count"), TEXT("bosses") }, Sector.SectorNumber <= 4 ? 1 : 2));
		Sector.ActiveQuestCount = static_cast<int32>(ReadIntAny(Obj, { TEXT("active_quests"), TEXT("quest_count") }, 0));
		Sector.Description = ReadStringAny(Obj, { TEXT("description"), TEXT("briefing") });
		OutSectors.Add(MoveTemp(Sector));
		++Index;
	}
	return !OutSectors.IsEmpty();
}

bool FProximaBetaApiBridge::ParseWorldEvents(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaWorldEvent>& OutEvents)
{
	OutEvents.Reset();
	if (!CheckOkIfPresent(Body)) { return false; }
	const TArray<TSharedPtr<FJsonValue>>* Arr = FindArrayAny(Body, { TEXT("events"), TEXT("active_events"), TEXT("world_events") });
	if (!Arr) { return false; }

	for (const TSharedPtr<FJsonValue>& Val : *Arr)
	{
		const TSharedPtr<FJsonObject> Obj = Val.IsValid() ? Val->AsObject() : nullptr;
		if (!Obj.IsValid()) { continue; }
		FProximaBetaWorldEvent Event;
		Event.EventId = ReadStringAny(Obj, { TEXT("event_id"), TEXT("id") });
		Event.Title = ReadStringAny(Obj, { TEXT("title"), TEXT("name"), TEXT("display_name") });
		Event.SectorId = ReadStringAny(Obj, { TEXT("map_id"), TEXT("sector_id"), TEXT("sector") }, TEXT("SHIPWIDE"));
		Event.Severity = ReadStringAny(Obj, { TEXT("severity"), TEXT("category"), TEXT("level") }, TEXT("ALERT"));
		Event.Description = ReadStringAny(Obj, { TEXT("notice"), TEXT("description"), TEXT("summary") });
		const int64 DurationMs = ReadIntAny(Obj, { TEXT("duration_ms") }, 0);
		const int64 DefaultRemSec = DurationMs > 0 ? FMath::Max<int64>(1, DurationMs / 1000) : 0;
		Event.RemainingSeconds = static_cast<int32>(FMath::Max<int64>(0, ReadIntAny(Obj, { TEXT("remaining_seconds"), TEXT("ttl_seconds"), TEXT("countdown_sec") }, DefaultRemSec)));
		Event.bActive = ReadBoolAny(Obj, { TEXT("active") }, true);
		if (!Event.Title.IsEmpty() && Event.bActive)
		{
			OutEvents.Add(MoveTemp(Event));
		}
	}
	return true;
}

void FProximaFrontendBetaState::InvalidateRequests()
{
	++RequestGeneration;
	++TradersRequestGeneration;
	++MarketRequestGeneration;
	++HideoutRequestGeneration;
	++CraftingRequestGeneration;
	++FactionsRequestGeneration;
	++QuestsRequestGeneration;
	bBusy = false;
	bWalletRequestInFlight = false;
}

TArray<FProximaBetaSectorInfo> FProximaFrontendBetaState::GetFilteredSectors() const
{
	TArray<FProximaBetaSectorInfo> Result;
	for (const FProximaBetaSectorInfo& Sector : Sectors)
	{
		if (SectorTierFilter == 0 ||
			(SectorTierFilter == 1 && (Sector.Tier.Contains(TEXT("begin")) || Sector.SectorNumber <= 4)) ||
			(SectorTierFilter == 2 && (Sector.Tier.Contains(TEXT("mid")) || (Sector.SectorNumber >= 5 && Sector.SectorNumber <= 8))) ||
			(SectorTierFilter == 3 && (Sector.Tier.Contains(TEXT("end")) || Sector.SectorNumber >= 9)))
		{
			Result.Add(Sector);
		}
	}
	return Result;
}

TArray<FProximaBetaTraderItem> FProximaFrontendBetaState::GetFilteredTraderItems() const
{
	static const TCHAR* CategoryFilters[] = {
		TEXT(""), TEXT("weapon"), TEXT("ammo"), TEXT("armor"), TEXT("medical"), TEXT("utility"), TEXT("salvage")
	};
	const int32 SafeFilter = FMath::Clamp(TraderCategoryFilter, 0, static_cast<int32>(UE_ARRAY_COUNT(CategoryFilters)) - 1);
	if (SafeFilter == 0)
	{
		return TraderItems;
	}
	const FString Needle(CategoryFilters[SafeFilter]);
	TArray<FProximaBetaTraderItem> Filtered;
	for (const FProximaBetaTraderItem& Item : TraderItems)
	{
		if (Item.Category.Contains(Needle, ESearchCase::IgnoreCase) ||
			Item.DefinitionId.Contains(Needle, ESearchCase::IgnoreCase))
		{
			Filtered.Add(Item);
		}
	}
	return Filtered;
}

#include "Core/ProximaGameApiSubsystem.h"

#include "Core/ProximaLog.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/DateTime.h"

namespace
{
	TSharedPtr<FJsonObject> MakeBetaBody()
	{
		TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetNumberField(TEXT("schema_version"), 1);
		return Body;
	}

	bool IsValidVerb(const FString& Verb)
	{
		return Verb == TEXT("GET") || Verb == TEXT("POST") || Verb == TEXT("PUT") ||
			Verb == TEXT("DELETE") || Verb == TEXT("PATCH");
	}

	bool IsValidApiPath(const FString& Path)
	{
		if (Path.IsEmpty() || !Path.StartsWith(TEXT("/")) || Path.Len() > 512)
		{
			return false;
		}
		for (const TCHAR Ch : Path)
		{
			if (Ch <= 0x20 || Ch == TEXT('#'))
			{
				return false;
			}
		}
		return true;
	}

	FString ResolveIdempotencyKey(const FString& Provided)
	{
		const FString Trimmed = Provided.TrimStartAndEnd();
		return Trimmed.IsEmpty() ? FGuid::NewGuid().ToString(EGuidFormats::DigitsLower) : Trimmed;
	}
}

bool UProximaGameApiSubsystem::SendAuthenticatedJsonRequest(
	const FString& Verb,
	const FString& Path,
	const TSharedPtr<FJsonObject>& BodyJson,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason,
	const ECredentialScope CredentialScope)
{
	OutFailureReason.Reset();
	if (!IsValidVerb(Verb) || !IsValidApiPath(Path))
	{
		OutFailureReason = TEXT("Authenticated service request requires a valid HTTP verb and canonical API path.");
		return false;
	}
	return QueueRequest(Verb, Path, BodyJson, CredentialScope, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetEconomyWallet(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/economy/wallet"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetTraderCatalog(
	const FString& TraderId,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Trimmed = TraderId.TrimStartAndEnd();
	if (!Trimmed.IsEmpty() && !IsValidServiceId(Trimmed))
	{
		OutFailureReason = TEXT("Trader ID is invalid.");
		return false;
	}
	const FString Path = Trimmed.IsEmpty()
		? TEXT("/v1/economy/traders")
		: FString::Printf(TEXT("/v1/economy/traders?trader_id=%s"), *Trimmed);
	return SendAuthenticatedJsonRequest(TEXT("GET"), Path, nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::BuyTraderItem(
	const FString& TraderId,
	const FString& OfferId,
	const int32 Quantity,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(TraderId) || !IsValidServiceId(OfferId) || Quantity < 1 || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Trader purchase requires valid trader ID, offer ID, quantity >= 1, and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("trader_id"), TraderId);
	Body->SetStringField(TEXT("offer_id"), OfferId);
	Body->SetStringField(TEXT("item_id"), OfferId);
	Body->SetNumberField(TEXT("quantity"), Quantity);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/economy/buy"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::SellStashItem(
	const FString& TraderId,
	const FGuid& InstanceId,
	const int32 Quantity,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(TraderId) || !InstanceId.IsValid() || Quantity < 1 || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Stash sale requires valid trader ID, item instance ID, quantity >= 1, and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("trader_id"), TraderId);
	Body->SetStringField(TEXT("instance_id"), InstanceId.ToString(EGuidFormats::DigitsLower));
	Body->SetNumberField(TEXT("quantity"), Quantity);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/economy/sell"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetMarketplaceListings(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/marketplace/listings"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::CreateMarketplaceListing(
	const FGuid& InstanceId,
	const int32 Quantity,
	const int64 UnitPrice,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!InstanceId.IsValid() || Quantity < 1 || UnitPrice < 1 || UnitPrice > 9007199254740991LL || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Marketplace listing requires valid item instance, quantity >= 1, unit price >= 1, and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("instance_id"), InstanceId.ToString(EGuidFormats::DigitsLower));
	Body->SetNumberField(TEXT("quantity"), Quantity);
	Body->SetNumberField(TEXT("unit_price"), static_cast<double>(UnitPrice));
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/marketplace/listings"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::PurchaseMarketplaceListing(
	const FString& ListingId,
	const int32 Quantity,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(ListingId) || Quantity < 1 || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Marketplace purchase requires valid listing ID, quantity >= 1, and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetNumberField(TEXT("quantity"), Quantity);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(
		TEXT("POST"),
		FString::Printf(TEXT("/v1/marketplace/listings/%s/purchase"), *ListingId),
		Body,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::CancelMarketplaceListing(
	const FString& ListingId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(ListingId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Marketplace cancellation requires valid listing ID and idempotency key.");
		return false;
	}
	return SendAuthenticatedJsonRequest(
		TEXT("DELETE"),
		FString::Printf(TEXT("/v1/marketplace/listings/%s"), *ListingId),
		nullptr,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::GetHideoutState(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/hideout/state"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::UpgradeHideoutStation(
	const FString& StationId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(StationId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Hideout upgrade requires valid station ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(
		TEXT("POST"),
		FString::Printf(TEXT("/v1/hideout/stations/%s/upgrade"), *StationId),
		Body,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::GetCraftingRecipes(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/crafting/recipes"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::ExecuteCraftingRecipe(
	const FString& RecipeId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(RecipeId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Crafting requires valid recipe ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("recipe_id"), RecipeId);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/crafting/execute"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetInsurancePolicies(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/insurance/policies"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::InsureLoadoutItems(
	const TArray<FGuid>& ItemInstanceIds,
	const FString& InsurerId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (ItemInstanceIds.IsEmpty() || ItemInstanceIds.Num() > 128 || !IsValidServiceId(InsurerId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Insurance requires 1-128 valid item instance IDs, insurer ID, and idempotency key.");
		return false;
	}
	TArray<TSharedPtr<FJsonValue>> ItemValues;
	TSet<FGuid> Seen;
	for (const FGuid& ItemId : ItemInstanceIds)
	{
		if (!ItemId.IsValid() || Seen.Contains(ItemId))
		{
			OutFailureReason = TEXT("Insurance item list contains an invalid or duplicate item instance ID.");
			return false;
		}
		Seen.Add(ItemId);
		ItemValues.Add(MakeShared<FJsonValueString>(ItemId.ToString(EGuidFormats::DigitsLower)));
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("insurer_id"), InsurerId);
	Body->SetArrayField(TEXT("item_instance_ids"), ItemValues);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/insurance/insure"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::ClaimInsuranceReturns(
	const FString& PolicyId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(PolicyId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Insurance claim requires valid policy ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("policy_id"), PolicyId);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/insurance/claim"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetFactionStandings(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/factions/standing"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetQuestCatalog(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/quests/catalog"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::AcceptQuest(
	const FString& QuestId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(QuestId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Quest acceptance requires valid quest ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(
		TEXT("POST"),
		FString::Printf(TEXT("/v1/quests/%s/accept"), *QuestId),
		Body,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::ClaimQuestReward(
	const FString& QuestId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(QuestId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Quest reward claim requires valid quest ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(
		TEXT("POST"),
		FString::Printf(TEXT("/v1/quests/%s/claim"), *QuestId),
		Body,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::EnqueueMatchmaking(
	const FName MapId,
	const FString& QueueMode,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString MapIdText = MapId.ToString();
	const FString Mode = QueueMode.TrimStartAndEnd().IsEmpty() ? TEXT("solo") : QueueMode.TrimStartAndEnd();
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (MapId.IsNone() || !IsValidServiceId(MapIdText) || !IsValidServiceId(Mode) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Matchmaking enqueue requires valid map ID, queue mode, and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("map_id"), MapIdText);
	Body->SetStringField(TEXT("queue_mode"), Mode);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/matchmaking/queue"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetMatchmakingTicket(
	const FString& TicketId,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsValidServiceId(TicketId))
	{
		OutFailureReason = TEXT("Matchmaking ticket ID is invalid.");
		return false;
	}
	return SendAuthenticatedJsonRequest(
		TEXT("GET"),
		FString::Printf(TEXT("/v1/matchmaking/tickets/%s"), *TicketId),
		nullptr,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::CancelMatchmakingTicket(
	const FString& TicketId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(TicketId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Matchmaking cancellation requires valid ticket ID and idempotency key.");
		return false;
	}
	return SendAuthenticatedJsonRequest(
		TEXT("DELETE"),
		FString::Printf(TEXT("/v1/matchmaking/tickets/%s"), *TicketId),
		nullptr,
		MoveTemp(Completion),
		OutFailureReason);
}

bool UProximaGameApiSubsystem::GetSocialOverview(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/social/overview"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::AddFriend(
	const FString& RecipientAccountId,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (!IsValidServiceId(RecipientAccountId) || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Friend request requires valid recipient account ID and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("recipient_account_id"), RecipientAccountId);
	Body->SetStringField(TEXT("friend_account_id"), RecipientAccountId);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/social/friends"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::CreateGuild(
	const FString& GuildName,
	const FString& GuildTag,
	const FString& IdempotencyKey,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString CleanName = GuildName.TrimStartAndEnd();
	const FString CleanTag = GuildTag.TrimStartAndEnd();
	const FString Key = ResolveIdempotencyKey(IdempotencyKey);
	if (CleanName.IsEmpty() || CleanName.Len() > 64 || CleanTag.IsEmpty() || CleanTag.Len() > 8 || !IsValidServiceId(Key))
	{
		OutFailureReason = TEXT("Guild creation requires a valid name (1-64 chars), tag (1-8 chars), and idempotency key.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("name"), CleanName);
	Body->SetStringField(TEXT("tag"), CleanTag);
	Body->SetStringField(TEXT("idempotency_key"), Key);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/social/guilds"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::GetVoiceSession(FProximaGameApiCompletion Completion, FString& OutFailureReason)
{
	return SendAuthenticatedJsonRequest(TEXT("GET"), TEXT("/v1/voice/session"), nullptr, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::SetVoiceChannel(
	const FString& ChannelId,
	const bool bMuted,
	const bool bDeafened,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	if (!IsValidServiceId(ChannelId))
	{
		OutFailureReason = TEXT("Voice channel ID is invalid.");
		return false;
	}
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("channel_id"), ChannelId);
	Body->SetBoolField(TEXT("muted"), bMuted);
	Body->SetBoolField(TEXT("deafened"), bDeafened);
	return SendAuthenticatedJsonRequest(TEXT("POST"), TEXT("/v1/voice/channel"), Body, MoveTemp(Completion), OutFailureReason);
}

bool UProximaGameApiSubsystem::SubmitTelemetryEvent(
	const FString& EventName,
	const FString& Category,
	const TSharedPtr<FJsonObject>& Payload,
	FProximaGameApiCompletion Completion,
	FString& OutFailureReason)
{
	const FString CleanEvent = EventName.TrimStartAndEnd();
	const FString CleanCategory = Category.TrimStartAndEnd().IsEmpty() ? TEXT("runtime") : Category.TrimStartAndEnd();
	if (!IsValidServiceId(CleanEvent) || !IsValidServiceId(CleanCategory))
	{
		OutFailureReason = TEXT("Telemetry event name or category is invalid.");
		return false;
	}
	const FString Timestamp = FDateTime::UtcNow().ToIso8601();
	TSharedPtr<FJsonObject> Body = MakeBetaBody();
	Body->SetStringField(TEXT("event_id"), FGuid::NewGuid().ToString(EGuidFormats::DigitsLower));
	Body->SetStringField(TEXT("event_type"), CleanEvent);
	Body->SetStringField(TEXT("event_name"), CleanEvent);
	Body->SetStringField(TEXT("category"), CleanCategory);
	Body->SetStringField(TEXT("severity"), CleanCategory == TEXT("crash") ? TEXT("error") : TEXT("info"));
	Body->SetStringField(TEXT("timestamp"), Timestamp);
	Body->SetStringField(TEXT("timestamp_utc"), Timestamp);
	if (Payload.IsValid())
	{
		Body->SetObjectField(TEXT("payload"), Payload);
	}
	else
	{
		Body->SetObjectField(TEXT("payload"), MakeShared<FJsonObject>());
	}

	const ECredentialScope Scope = IsDedicatedServerMode()
		? ECredentialScope::Server
		: ECredentialScope::Player;
	FProximaGameApiCompletion SafeCompletion = Completion.IsBound()
		? MoveTemp(Completion)
		: FProximaGameApiCompletion::CreateLambda([](const FProximaGameApiResponse&) {});
	return SendAuthenticatedJsonRequest(
		TEXT("POST"),
		TEXT("/v1/telemetry/events"),
		Body,
		MoveTemp(SafeCompletion),
		OutFailureReason,
		Scope);
}

void UProximaGameApiSubsystem::HandleSystemError()
{
	if (bHandlingSystemError)
	{
		return;
	}
	bHandlingSystemError = true;
	TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("error_message"), FString(GErrorHist).Left(512));
	Payload->SetBoolField(TEXT("dedicated_server"), IsRunningDedicatedServer());
	Payload->SetStringField(TEXT("travel_map_id"), LocalRaidTravelMapId.IsNone() ? TEXT("") : LocalRaidTravelMapId.ToString());
	FString Failure;
	if (!SubmitTelemetryEvent(TEXT("system.error"), TEXT("crash"), Payload, FProximaGameApiCompletion(), Failure))
	{
		UE_LOG(LogProxima, Warning, TEXT("System error telemetry could not be dispatched: %s"), *Failure);
	}
	bHandlingSystemError = false;
}

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

struct PROXIMA_API FProximaBetaApiResponse
{
	bool bSucceeded = false;
	int32 HttpStatus = 0;
	FString ErrorCode;
	FString ErrorMessage;
	TSharedPtr<FJsonObject> Body;
};

DECLARE_DELEGATE_OneParam(FProximaBetaApiCompletion, const FProximaBetaApiResponse&);

struct PROXIMA_API FProximaBetaWallet
{
	bool bLoaded = false;
	int64 Credits = 0;
	int32 OperatorLevel = 1;
	int64 CurrentXp = 0;
	int64 NextLevelXp = 1000;
	FString ProgressionTier = TEXT("Beginning");
	FString CurrencyLabel = TEXT("SHIP SCRIP");

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaTraderItem
{
	FString TraderId;
	FString TraderName;
	FString ItemId;
	FString DefinitionId;
	FString DisplayName;
	FString Category;
	FString Rarity;
	FString StatsSummary;
	int64 BuyCredits = 0;
	int64 SellCredits = 0;
	int32 Stock = 0;
	int32 RequiredRank = 0;
	bool bUnlocked = true;
};

struct PROXIMA_API FProximaBetaMarketListing
{
	FString ListingId;
	FString SellerId;
	FString DefinitionId;
	FString DisplayName;
	FString Category;
	FString Rarity;
	int32 Quantity = 1;
	int64 PriceCredits = 0;
	FString Status;
	bool bOwnedByPlayer = false;
};

struct PROXIMA_API FProximaBetaHideoutStation
{
	FString StationId;
	FString DisplayName;
	int32 Level = 0;
	int32 MaxLevel = 5;
	FString PassiveBonus;
	FString NextBonus;
	int64 UpgradeCostCredits = 0;
	FString RequiredMaterials;
	bool bCanUpgrade = false;
};

struct PROXIMA_API FProximaBetaCraftingRecipe
{
	FString RecipeId;
	FString DisplayName;
	FString StationId;
	FString StationName;
	FString OutputDefinitionId;
	FString OutputName;
	int32 OutputQuantity = 1;
	FString IngredientsSummary;
	int64 CreditCost = 0;
	bool bCraftable = false;
	FString IneligibleReason;
};

struct PROXIMA_API FProximaBetaCraftingCatalog
{
	bool bLoaded = false;
	int32 TotalCount = 0;
	int32 Page = 1;
	int32 TotalPages = 1;
	TArray<FProximaBetaCraftingRecipe> Recipes;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaInsurancePolicy
{
	FString PolicyId;
	FString SlotId;
	FString ItemName;
	FString Status;
	int64 PremiumCredits = 0;
	bool bClaimable = false;
};

struct PROXIMA_API FProximaBetaInsuranceState
{
	bool bLoaded = false;
	bool bLoadoutInsured = false;
	int64 EstimatedPremiumCredits = 0;
	int32 ActivePolicyCount = 0;
	int32 ClaimableCount = 0;
	TArray<FProximaBetaInsurancePolicy> Policies;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaMatchmakingState
{
	bool bLoaded = false;
	bool bInQueue = false;
	FString TicketId;
	FString Status;
	FString MapId;
	FString Region;
	int32 PlayersQueued = 0;
	int32 EstimatedWaitSeconds = 0;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaFactionStanding
{
	FString FactionId;
	FString DisplayName;
	int32 Standing = 0;
	int32 NextRankThreshold = 100;
	FString RankLabel;
	int32 UnlockedTraderTier = 1;
	FString Summary;
};

struct PROXIMA_API FProximaBetaQuestEntry
{
	FString QuestId;
	FString Title;
	FString Tier;
	FString FactionId;
	FString FactionName;
	FString SectorId;
	FString Status;
	bool bAvailable = false;
	bool bClaimable = false;
	FString UnavailableReason;
	FString RewardSummary;
	TArray<FString> Objectives;
};

struct PROXIMA_API FProximaBetaQuestCatalog
{
	bool bLoaded = false;
	int32 TotalCount = 0;
	int32 Page = 1;
	int32 TotalPages = 1;
	TArray<FProximaBetaQuestEntry> Quests;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaVoiceState
{
	bool bLoaded = false;
	bool bConnected = false;
	bool bPushToTalk = true;
	bool bTransmitting = false;
	int32 ActiveSpeakers = 0;
	FString Channel = TEXT("proximity");
	FString SessionId;

	bool Read(const TSharedPtr<FJsonObject>& Body);
	FString DisplayChannelUpper() const;
	FString NextChannel() const;
};

struct PROXIMA_API FProximaBetaSocialOverview
{
	bool bLoaded = false;
	TArray<FString> Friends;
	TArray<FString> Guilds;
	FString ActiveGuildId;
	FString ActiveGuildName;

	bool Read(const TSharedPtr<FJsonObject>& Body);
};

struct PROXIMA_API FProximaBetaSectorInfo
{
	FName MapId = NAME_None;
	FString DisplayName;
	FString Tier = TEXT("beginning"); // beginning | mid | end
	int32 SectorNumber = 1;
	float AreaKm2 = 0.28f;
	FString VerticalityLabel;
	int32 BossCount = 1;
	int32 ActiveQuestCount = 0;
	FString Description;
};

struct PROXIMA_API FProximaBetaWorldEvent
{
	FString EventId;
	FString Title;
	FString SectorId;
	FString Severity;
	FString Description;
	int32 RemainingSeconds = 0;
	bool bActive = true;
};

// Direct player-scoped HTTP bridge to services/game-api using the exact environment
// contract as UProximaGameApiSubsystem (PROXIMA_SERVICE_MODE, PROXIMA_SERVICE_BASE_URL,
// PROXIMA_LOCAL_PLAYER_TOKEN). Zero mock data; fails closed if unconfigured or offline.
class PROXIMA_API FProximaBetaApiBridge
{
public:
	static bool IsAvailable();
	static bool ResolvePlayerServiceConfig(FString& OutBaseUrl, FString& OutBearerToken, FString& OutFailure);

	static bool SendRequest(
		const FString& Method,
		const FString& Path,
		const TSharedPtr<FJsonObject>& Body,
		FProximaBetaApiCompletion Completion,
		FString& OutFailure);

	static bool ParseTraderItems(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaTraderItem>& OutItems);
	static bool ParseMarketListings(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaMarketListing>& OutListings);
	static bool ParseHideoutStations(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaHideoutStation>& OutStations);
	static bool ParseFactionStandings(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaFactionStanding>& OutFactions);
	static bool ParseSectorCatalog(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaSectorInfo>& OutSectors);
	static bool ParseWorldEvents(const TSharedPtr<FJsonObject>& Body, TArray<FProximaBetaWorldEvent>& OutEvents);
};

struct PROXIMA_API FProximaFrontendBetaState
{
	uint64 RequestGeneration = 0;
	uint64 TradersRequestGeneration = 0;
	uint64 MarketRequestGeneration = 0;
	uint64 HideoutRequestGeneration = 0;
	uint64 CraftingRequestGeneration = 0;
	uint64 FactionsRequestGeneration = 0;
	uint64 QuestsRequestGeneration = 0;
	bool bBusy = false;
	bool bWalletRequestInFlight = false;
	bool bBootstrapDispatched = false;
	int32 BootstrapRetryCount = 0;
	float BootstrapRetryElapsed = 0.0f;
	FString StatusFeedback;

	// Wallet & Insurance & Matchmaking
	FProximaBetaWallet Wallet;
	FProximaBetaInsuranceState Insurance;
	FProximaBetaMatchmakingState Matchmaking;

	// 12 Ship Sectors & World Events
	int32 SectorTierFilter = 0; // 0=All, 1=Beginning (1-4), 2=Mid (5-8), 3=End (9-12)
	int32 SectorScrollOffset = 0;
	TArray<FProximaBetaSectorInfo> Sectors;
	TArray<FProximaBetaWorldEvent> WorldEvents;
	float WorldEventsPollElapsed = 999.0f;

	// Traders & Marketplace
	int32 CommerceSubTab = 0; // 0=Traders, 1=Marketplace
	int32 SelectedVendorIndex = 1; // 0=Elara, 1=Marek, 2=Iris, 3=Rook, 4=Tamsin
	int32 TraderCategoryFilter = 0; // 0=All, 1=Weapons, 2=Ammo, 3=Armor, 4=Medical, 5=Utility, 6=Salvage
	int32 TraderPage = 0;
	int32 TraderSelected = 0;
	bool bTradersLoaded = false;
	TArray<FProximaBetaTraderItem> TraderItems;
	int32 MarketPage = 0;
	int32 MarketSelected = 0;
	bool bMarketLoaded = false;
	TArray<FProximaBetaMarketListing> MarketListings;

	// Hideout & Crafting
	int32 HideoutSubTab = 0; // 0=Hideout Stations (8), 1=Crafting Bench (1000+ recipes)
	int32 HideoutSelected = 0;
	bool bHideoutLoaded = false;
	TArray<FProximaBetaHideoutStation> HideoutStations;
	int32 CraftStationFilter = 0; // 0=All, 1..8=Station
	int32 CraftPage = 1;
	int32 CraftSelected = 0;
	FProximaBetaCraftingCatalog Crafting;

	// Factions & Quests (sub-tabs on MissionProviders when in Hub)
	int32 FactionsQuestsSubTab = 0; // 0=Dispatch (Iven Daro), 1=Quests (500+), 2=Factions (12)
	int32 QuestTierFilter = 0; // 0=All, 1=Beginning, 2=Mid, 3=End
	int32 QuestPage = 1;
	int32 QuestSelected = 0;
	FProximaBetaQuestCatalog Quests;
	int32 FactionSelected = 0;
	bool bFactionsLoaded = false;
	TArray<FProximaBetaFactionStanding> Factions;

	// Crew, Guilds & Voice
	FProximaBetaSocialOverview SocialOverview;
	FProximaBetaVoiceState Voice;

	void InvalidateRequests();
	TArray<FProximaBetaSectorInfo> GetFilteredSectors() const;
	TArray<FProximaBetaTraderItem> GetFilteredTraderItems() const;
};

#pragma once

#include "CoreMinimal.h"
#include "Raid/ProximaRaidMapCatalog.h"

class UTexture2D;

struct PROXIMA_API FProximaHeliosSectorNode
{
	FName MapId = NAME_None;
	const TCHAR* DisplayName = TEXT("");
	const TCHAR* TagCode = TEXT("");
	float NormX = 0.5f;
	float NormY = 0.5f;
	EProximaRaidProgressionTier Tier = EProximaRaidProgressionTier::Beginning;
	int32 UnlockLevel = 1;
	const TCHAR* SectorIconAssetName = TEXT("");
	const TCHAR* ThreatLabel = TEXT("");
	const TCHAR* RaidSizeLabel = TEXT("1 - 4 Operators");
	int32 ExtractCount = 2;
	int32 BossCount = 1;
	const TCHAR* KeyLoot = TEXT("");
	const TCHAR* Description = TEXT("");
};

struct PROXIMA_API FProximaHeliosConduit
{
	FName FromMapId = NAME_None;
	FName ToMapId = NAME_None;
};

struct PROXIMA_API FProximaHeliosVendorInfo
{
	const TCHAR* VendorId = TEXT("");
	const TCHAR* DisplayName = TEXT("");
	const TCHAR* ShortName = TEXT("");
	const TCHAR* Role = TEXT("");
	const TCHAR* ShortRole = TEXT("");
	const TCHAR* Location = TEXT("");
	const TCHAR* Bio = TEXT("");
	const TCHAR* ServicesSummary = TEXT("");
	const TCHAR* AccentColorHex = TEXT("#38BDF8");
	FLinearColor AccentColor = FLinearColor(0.22f, 0.74f, 0.97f, 1.0f);
	int32 TraderCategoryFilter = 0;
	const TCHAR* PortraitAssetPath = TEXT("");
	const TCHAR* LocationAssetPath = TEXT("");
};

struct PROXIMA_API FProximaHeliosMapRegistry
{
	static const TArray<FProximaHeliosSectorNode>& GetAllSectors();
	static const FProximaHeliosSectorNode* FindSector(FName MapId);
	static const TArray<FProximaHeliosConduit>& GetConduits();
	static const TArray<FProximaHeliosVendorInfo>& GetAllVendors();
	static const FProximaHeliosVendorInfo* FindVendorById(const FString& VendorId);
	static int32 GetVendorIndexForTraderCategory(int32 TraderCategoryFilter);
	static TArray<FString> ResolveFactionCardPaths(const FString& FactionId, const FString& FactionName = FString());
	static TArray<FString> ResolveQuestGiverPortraitPaths(const FString& ProviderOrFactionId,
		const FString& FactionName, const FString& SectorId, FString& OutGiverName);
	static FString GetOperatorFallbackPortraitPath();
	static FString GetTextureObjectPath(const FString& AssetName);
	static FString GetSectorPreviewAssetName(FName MapId);
	static FString GetHeliosArcHeroBannerPath();
	static FString GetHeliosArcCutawayMapPath();
	static FString GetHeliosArcEmblemPath();
	static FString GetHeliosArcSectorPreviewPath(FName MapId);
};

struct PROXIMA_API FProximaHeliosTextureCache
{
	UTexture2D* LoadOrGet(const FString& AssetName, TArray<TObjectPtr<UTexture2D>>& HeldTextures);
	UTexture2D* LoadOrGetFromPaths(FName CacheKey, const TArray<FString>& CandidateObjectPaths, TArray<TObjectPtr<UTexture2D>>& HeldTextures);
	void Reset();

private:
	TMap<FName, TWeakObjectPtr<UTexture2D>> CachedTextures;
	TSet<FName> AttemptedAssets;
};

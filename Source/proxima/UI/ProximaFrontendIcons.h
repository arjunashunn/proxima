#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaFrontendIcons.generated.h"

class AHUD;
class UFont;
class UTexture2D;
struct FProximaFrontendProfile;

struct FProximaFrontendIconContract
{
	static bool Matches(const FString& CatalogId, const FString& CatalogVersion,
		const FString& ManifestId, const FString& ManifestVersion);
};

struct FProximaApprovedIconEntry
{
	FString DefinitionId;
	FString IconKey;
	FString ManifestVersion;
	TArray<FString> CandidateAssetPaths;
	mutable TWeakObjectPtr<UTexture2D> Texture;
	mutable bool bLoadAttempted = false;
};

UCLASS()
class PROXIMA_API UProximaFrontendIconRegistry : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaFrontendIconRegistry();
	UTexture2D* Resolve(const FProximaFrontendProfile& Profile, const FString& DefinitionId) const;
	UTexture2D* ResolveForRaidDefinition(FName DefinitionId) const;
	UTexture2D* ResolveHeliosGearTexture(const FString& DefinitionId, const FString& Category = FString()) const;
	static FString ResolveHeliosGearAssetPath(const FString& DefinitionId, const FString& Category = FString());

	// Soft-resolving art-sheet icon & portrait helpers (100% NullRHI-safe, GC-cached).
	UTexture2D* ResolveExtendedItemIcon(const FString& DefinitionId, const FString& Category = FString()) const;
	UTexture2D* ResolveNpcPortrait(const FString& FactionOrArchetypeKey) const;
	UTexture2D* ResolveOperatorSheetPortrait() const;
	static FString ResolveExtendedItemIconPath(const FString& DefinitionId, const FString& Category = FString());
	static TArray<FString> ResolveExtendedItemIconCandidatePaths(const FString& DefinitionId, const FString& Category = FString());
	static FString ResolveNpcPortraitPath(const FString& FactionOrArchetypeKey);
	static FString ResolveOperatorSheetPortraitPath();

	int32 GetAllowlistCount() const { return Entries.Num(); }
	bool HasAllowlistEntry(const FString& DefinitionId, const FString& IconKey) const;
	FString GetPrimaryAssetPath(const FString& DefinitionId) const;

	// Draws the resolved item icon texture, or a crisp hard-sci-fi category badge if the texture is unavailable.
	// Preserves the texture's natural aspect ratio (centered letterboxed/pillarboxed, never squished).
	static void DrawItemIconOrBadge(AHUD& HUD, UFont& Font, UTexture2D* Icon,
		const FString& DefinitionId, const FString& CategoryHint,
		float X, float Y, float Size);
	static void DrawItemIconOrBadgeRect(AHUD& HUD, UFont& Font, UTexture2D* Icon,
		const FString& DefinitionId, const FString& CategoryHint,
		float X, float Y, float Width, float Height);

	static FString FriendlyShipboardDisplayName(FName DefinitionId);
	static FString FriendlyShipboardCategory(const FString& DefinitionId, const FString& CategoryHint = FString());

private:
	friend class FProximaFrontendIconTest;

	// Only native reviewed hard references or vetted native allowlist paths may be registered; never service paths.
	void RegisterApprovedIcon(const FString& DefinitionId, const FString& IconKey, const FString& ManifestVersion,
		UTexture2D* Texture);
	void RegisterApprovedAllowlistAsset(const FString& DefinitionId, const FString& IconKey,
		const FString& ItemToken, const FString& PascalName,
		const TArray<FString>& PreferredArtSheetPaths = TArray<FString>());
	UTexture2D* ResolveEntryTexture(const FProximaApprovedIconEntry& Entry) const;
	UTexture2D* LoadAndCacheExtendedTexture(const TArray<FString>& CandidateObjectPaths) const;

	UPROPERTY(Transient)
	mutable TArray<TObjectPtr<UTexture2D>> HeldTextures;
	UPROPERTY(Transient)
	mutable TMap<FString, TObjectPtr<UTexture2D>> ExtendedTextureCache;
	TArray<FProximaApprovedIconEntry> Entries;
	mutable TMap<FName, TWeakObjectPtr<UTexture2D>> HeliosGearCache;
	mutable TSet<FName> HeliosGearAttempted;
	mutable TSet<FString> ExtendedTextureAttempted;
};

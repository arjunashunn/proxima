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
	int32 GetAllowlistCount() const { return Entries.Num(); }
	bool HasAllowlistEntry(const FString& DefinitionId, const FString& IconKey) const;
	FString GetPrimaryAssetPath(const FString& DefinitionId) const;

	// Draws the resolved item icon texture, or a crisp hard-sci-fi category badge if the texture is unavailable.
	static void DrawItemIconOrBadge(AHUD& HUD, UFont& Font, UTexture2D* Icon,
		const FString& DefinitionId, const FString& CategoryHint,
		float X, float Y, float Size);

	static FString FriendlyShipboardDisplayName(FName DefinitionId);
	static FString FriendlyShipboardCategory(const FString& DefinitionId, const FString& CategoryHint = FString());

private:
	friend class FProximaFrontendIconTest;

	// Only native reviewed hard references or vetted native allowlist paths may be registered; never service paths.
	void RegisterApprovedIcon(const FString& DefinitionId, const FString& IconKey, const FString& ManifestVersion,
		UTexture2D* Texture);
	void RegisterApprovedAllowlistAsset(const FString& DefinitionId, const FString& IconKey,
		const FString& ItemToken, const FString& PascalName);
	UTexture2D* ResolveEntryTexture(const FProximaApprovedIconEntry& Entry) const;

	UPROPERTY(Transient)
	mutable TArray<TObjectPtr<UTexture2D>> HeldTextures;
	TArray<FProximaApprovedIconEntry> Entries;
};

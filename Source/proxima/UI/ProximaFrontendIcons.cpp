#include "UI/ProximaFrontendIcons.h"

#include "Engine/Texture2D.h"
#include "UI/ProximaFrontendData.h"

bool FProximaFrontendIconContract::Matches(const FString& CatalogId, const FString& CatalogVersion,
	const FString& ManifestId, const FString& ManifestVersion)
{
	return CatalogId.Equals(TEXT("proxima.shipboard.first_playable"), ESearchCase::CaseSensitive) &&
		CatalogVersion.Equals(TEXT("1.0.0"), ESearchCase::CaseSensitive) &&
		ManifestId.Equals(TEXT("proxima.shipboard.item_icons"), ESearchCase::CaseSensitive) &&
		ManifestVersion.Equals(TEXT("1.2.0"), ESearchCase::CaseSensitive);
}

UProximaFrontendIconRegistry::UProximaFrontendIconRegistry()
{
	PrimaryComponentTick.bCanEverTick = false;
	// No reviewed, imported and cooked texture references have been registered.
}

void UProximaFrontendIconRegistry::RegisterApprovedIcon(
	const FString& DefinitionId, const FString& IconKey, const FString& ManifestVersion, UTexture2D* Texture)
{
	if (!IsValid(Texture) || DefinitionId.IsEmpty() || IconKey.IsEmpty() || ManifestVersion.IsEmpty())
	{
		return;
	}
	HeldTextures.Add(Texture);
	FProximaApprovedIconEntry Entry;
	Entry.DefinitionId = DefinitionId;
	Entry.IconKey = IconKey;
	Entry.ManifestVersion = ManifestVersion;
	Entry.Texture = Texture;
	Entries.Add(MoveTemp(Entry));
}

UTexture2D* UProximaFrontendIconRegistry::Resolve(
	const FProximaFrontendProfile& Profile, const FString& DefinitionId) const
{
	if (!FProximaFrontendIconContract::Matches(Profile.CatalogId, Profile.CatalogVersion,
		Profile.IconManifestId, Profile.IconManifestVersion))
	{
		return nullptr;
	}
	const FString* Key = Profile.ItemIconKeys.Find(DefinitionId);
	if (!Key)
	{
		return nullptr;
	}
	for (const FProximaApprovedIconEntry& Entry : Entries)
	{
		if (Entry.DefinitionId.Equals(DefinitionId, ESearchCase::CaseSensitive) &&
			Entry.IconKey.Equals(*Key, ESearchCase::CaseSensitive) &&
			Entry.ManifestVersion.Equals(Profile.IconManifestVersion, ESearchCase::CaseSensitive))
		{
			return Entry.Texture.Get();
		}
	}
	return nullptr;
}

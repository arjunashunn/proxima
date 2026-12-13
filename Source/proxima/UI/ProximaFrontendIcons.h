#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "ProximaFrontendIcons.generated.h"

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
	TWeakObjectPtr<UTexture2D> Texture;
};

UCLASS()
class UProximaFrontendIconRegistry : public UActorComponent
{
	GENERATED_BODY()

public:
	UProximaFrontendIconRegistry();
	UTexture2D* Resolve(const FProximaFrontendProfile& Profile, const FString& DefinitionId) const;

private:
	friend class FProximaFrontendIconTest;

	// Only native reviewed hard references may be registered; never service paths.
	void RegisterApprovedIcon(const FString& DefinitionId, const FString& IconKey, const FString& ManifestVersion,
		UTexture2D* Texture);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> HeldTextures;
	TArray<FProximaApprovedIconEntry> Entries;
};

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ProximaRaidMapCatalog.generated.h"

UENUM(BlueprintType)
enum class EProximaRaidProgressionTier : uint8
{
	Beginning,
	MidGame,
	EndGame
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaRaidMapOption
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	FName MapId = NAME_None;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	FText DisplayName;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	FString LongPackageName;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	bool bAvailable = false;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	FText AvailabilityError;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	EProximaRaidProgressionTier ProgressionTier = EProximaRaidProgressionTier::Beginning;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	FString SizeLabel;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	int32 StoryCount = 3;

	UPROPERTY(BlueprintReadOnly, Category = "Proxima|Raid Map")
	int32 RecommendedLevel = 1;
};

UCLASS()
class PROXIMA_API UProximaRaidMapCatalog : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Proxima|Raid Map")
	static TArray<FProximaRaidMapOption> GetRaidMapOptions();

	UFUNCTION(BlueprintPure, Category = "Proxima|Raid Map")
	static bool TryGetRaidMapOption(FName MapId, FProximaRaidMapOption& OutOption);

	UFUNCTION(BlueprintPure, Category = "Proxima|Raid Map")
	static bool IsApprovedRaidMapPackage(const FString& LongPackageName);

	UFUNCTION(BlueprintPure, Category = "Proxima|Raid Map")
	static bool TryGetRaidMapIdForPackage(const FString& LongPackageName, FName& OutMapId);

	UFUNCTION(BlueprintPure, Category = "Proxima|Raid Map")
	static FString GetProgressionTierLabel(EProximaRaidProgressionTier Tier);

	static bool IsRaidMapPackageAvailable(const FString& LongPackageName);
};

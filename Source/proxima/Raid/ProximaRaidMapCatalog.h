#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "ProximaRaidMapCatalog.generated.h"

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

	static bool IsRaidMapPackageAvailable(const FString& LongPackageName);
};

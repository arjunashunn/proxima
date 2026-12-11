#pragma once

#include "CoreMinimal.h"
#include "ProximaTypes.generated.h"

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaGameplayTag
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Tags")
	FName Value = NAME_None;

	bool IsValid() const { return !Value.IsNone(); }
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaRaidId
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Identity")
	FString Value;

	bool IsValid() const { return !Value.TrimStartAndEnd().IsEmpty(); }

	// Only the canonical, non-zero FGuid Digits representation maps to Inventory.
	// Conversion does not establish raid membership or authorize an operation.
	bool TryToGuid(FGuid& OutGuid) const;
	static bool TryFromGuid(const FGuid& Guid, FProximaRaidId& OutRaidId);
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaParticipantId
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Identity")
	FString Value;

	bool IsValid() const { return !Value.TrimStartAndEnd().IsEmpty(); }
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaExtractionId
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Identity")
	FString Value;

	bool IsValid() const { return !Value.TrimStartAndEnd().IsEmpty(); }
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaAttemptId
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Identity")
	FString Value;

	bool IsValid() const { return !Value.TrimStartAndEnd().IsEmpty(); }
};

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaIdempotencyKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Proxima|Identity")
	FString Value;

	bool IsValid() const { return !Value.TrimStartAndEnd().IsEmpty(); }
};


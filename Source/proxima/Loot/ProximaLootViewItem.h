#pragma once

#include "CoreMinimal.h"
#include "ProximaLootViewItem.generated.h"

USTRUCT(BlueprintType)
struct PROXIMA_API FProximaLootViewItem
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FGuid ItemId;

	UPROPERTY(BlueprintReadOnly)
	FName DefinitionId;

	UPROPERTY(BlueprintReadOnly)
	int32 Quantity = 0;
};

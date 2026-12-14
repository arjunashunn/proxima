#pragma once

#include "CoreMinimal.h"

struct FProximaPlayerHealthPolicy
{
	float InitialHealth = 0.0f;
	float MaxHealth = 0.0f;
	float MaxAcceptedDamage = 0.0f;

	static bool Load(const FString& CatalogId, const FString& CatalogVersion,
		FProximaPlayerHealthPolicy& OutPolicy, FString& OutFailure);
	static bool Parse(const FString& Json, const FString& CatalogId, const FString& CatalogVersion,
		FProximaPlayerHealthPolicy& OutPolicy, FString& OutFailure);
};

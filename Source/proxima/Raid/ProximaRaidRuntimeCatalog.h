#pragma once

#include "CoreMinimal.h"
#include "Raid/ProximaPlayerHealthPolicy.h"

class FJsonObject;
class UWorld;
class AProximaExtractionZone;

struct FProximaCatalogWeapon
{
	FName DefinitionId;
	FName AmmoDefinitionId;
	int32 Capacity = 0;
	int32 InitialAmmo = 0;
	int32 MaxTransactions = 0;
	float FireInterval = 0;
	float ReloadDuration = 0;
	float Range = 0;
	float Damage = 0;
};

struct FProximaCatalogExtraction
{
	FName MapId;
	FName MarkerId;
	FString EndpointId;
	float Radius = 0;
	float HoldSeconds = 0;
};

struct FProximaRaidRuntimeCatalog
{
	TSharedPtr<FJsonObject> Document;
	FString CatalogId;
	FString CatalogVersion;
	FProximaPlayerHealthPolicy PlayerHealthPolicy;
	TMap<FName, int32> ItemLimits;
	TMap<FName, FString> CanonicalItemIds;
	TMap<FName, FProximaCatalogWeapon> Weapons;
	FName SelectedWeaponSlotId;
	TMap<FName, TSet<FName>> SlotDefinitions;
	TArray<FProximaCatalogExtraction> Extractions;
	int32 InventorySlots = 0;
	float InteractionRange = 0;
	float RequestBurstCapacity = 0;
	float RequestsPerSecond = 0;

	static bool Load(FProximaRaidRuntimeCatalog& OutCatalog, FString& OutFailure);
	static bool Parse(const FString& Json, FProximaRaidRuntimeCatalog& OutCatalog, FString& OutFailure);
	bool ConfigureExtractionEndpoints(UWorld* World, FName MapId, FString& OutFailure) const;
	bool IsConfiguredExtractionZone(FName MapId, const AProximaExtractionZone* Zone) const;
	bool CanComposeEncounters(FName MapId, bool bResumedAdmission, FString& OutFailure) const;

private:
	mutable TMap<FName, TArray<TWeakObjectPtr<AProximaExtractionZone>>> ConfiguredExtractionZones;
};

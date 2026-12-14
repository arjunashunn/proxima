#include "Raid/ProximaRaidMapCatalog.h"

#include "Misc/PackageName.h"

namespace
{
	struct FProximaRaidMapDefinition
	{
		FName MapId;
		const TCHAR* DisplayName;
		const TCHAR* LongPackageName;
	};

	const FProximaRaidMapDefinition RaidMapDefinitions[] =
	{
		{ FName(TEXT("ship_maintenance_bay")), TEXT("Maintenance Bay"), TEXT("/Game/ShipLayouts/Maps/L_MaintenanceBayRaid") },
		{ FName(TEXT("ship_transit_concourse")), TEXT("Transit Concourse"), TEXT("/Game/ShipLayouts/Maps/L_TransitConcourseRaid") },
		{ FName(TEXT("ship_reclamation_plant")), TEXT("Reclamation Plant"), TEXT("/Game/ShipLayouts/Maps/L_ReclamationPlantRaid") }
	};

	FProximaRaidMapOption MakeOption(const FProximaRaidMapDefinition& Definition)
	{
		FProximaRaidMapOption Option;
		Option.MapId = Definition.MapId;
		Option.DisplayName = FText::FromString(Definition.DisplayName);
		Option.LongPackageName = Definition.LongPackageName;
		Option.bAvailable = UProximaRaidMapCatalog::IsRaidMapPackageAvailable(Option.LongPackageName);
		if (!Option.bAvailable)
		{
			Option.AvailabilityError = FText::FromString(FString::Printf(
				TEXT("Raid map asset is missing or not cooked: %s"),
				*Option.LongPackageName));
		}
		return Option;
	}
}

TArray<FProximaRaidMapOption> UProximaRaidMapCatalog::GetRaidMapOptions()
{
	TArray<FProximaRaidMapOption> Options;
	Options.Reserve(UE_ARRAY_COUNT(RaidMapDefinitions));
	for (const FProximaRaidMapDefinition& Definition : RaidMapDefinitions)
	{
		Options.Add(MakeOption(Definition));
	}
	return Options;
}

bool UProximaRaidMapCatalog::TryGetRaidMapOption(const FName MapId, FProximaRaidMapOption& OutOption)
{
	OutOption = FProximaRaidMapOption();
	if (MapId.IsNone())
	{
		return false;
	}

	for (const FProximaRaidMapDefinition& Definition : RaidMapDefinitions)
	{
		if (Definition.MapId == MapId)
		{
			OutOption = MakeOption(Definition);
			return true;
		}
	}
	return false;
}

bool UProximaRaidMapCatalog::IsApprovedRaidMapPackage(const FString& LongPackageName)
{
	for (const FProximaRaidMapDefinition& Definition : RaidMapDefinitions)
	{
		if (LongPackageName.Equals(Definition.LongPackageName, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

bool UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(const FString& LongPackageName, FName& OutMapId)
{
	OutMapId = NAME_None;
	const FString PackageDirectory = TEXT("/Game/ShipLayouts/Maps/");
	if (!LongPackageName.StartsWith(PackageDirectory, ESearchCase::CaseSensitive))
	{
		return false;
	}

	FString ShortPackageName = LongPackageName.Mid(PackageDirectory.Len());
	if (ShortPackageName.StartsWith(TEXT("UEDPIE_"), ESearchCase::CaseSensitive))
	{
		const int32 DigitsStart = 7;
		int32 Index = DigitsStart;
		while (Index < ShortPackageName.Len() && FChar::IsDigit(ShortPackageName[Index])) ++Index;
		if (Index == DigitsStart || Index >= ShortPackageName.Len() || ShortPackageName[Index] != TEXT('_'))
			return false;
		ShortPackageName = ShortPackageName.Mid(Index + 1);
	}
	for (const FProximaRaidMapDefinition& Definition : RaidMapDefinitions)
	{
		const FString ExpectedShortName = FPackageName::GetShortName(Definition.LongPackageName);
		if (ShortPackageName.Equals(ExpectedShortName, ESearchCase::CaseSensitive))
		{
			OutMapId = Definition.MapId;
			return true;
		}
	}
	return false;
}

bool UProximaRaidMapCatalog::IsRaidMapPackageAvailable(const FString& LongPackageName)
{
	return IsApprovedRaidMapPackage(LongPackageName) &&
		FPackageName::DoesPackageExist(LongPackageName);
}

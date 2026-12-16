#include "Raid/ProximaRaidMapCatalog.h"

#include "Misc/PackageName.h"

namespace
{
	struct FProximaRaidMapDefinition
	{
		FName MapId;
		const TCHAR* DisplayName;
		const TCHAR* LongPackageName;
		EProximaRaidProgressionTier ProgressionTier;
		const TCHAR* SizeLabel;
		int32 StoryCount;
		int32 RecommendedLevel;
	};

	const FProximaRaidMapDefinition RaidMapDefinitions[] =
	{
		{ FName(TEXT("ship_maintenance_bay")),   TEXT("Maintenance Bay"),   TEXT("/Game/ShipLayouts/Maps/L_MaintenanceBayRaid"),   EProximaRaidProgressionTier::Beginning, TEXT("0.29 x 0.26 km"), 3, 1 },
		{ FName(TEXT("ship_transit_concourse")), TEXT("Transit Concourse"), TEXT("/Game/ShipLayouts/Maps/L_TransitConcourseRaid"), EProximaRaidProgressionTier::Beginning, TEXT("0.31 x 0.26 km"), 3, 3 },
		{ FName(TEXT("ship_reclamation_plant")), TEXT("Reclamation Plant"), TEXT("/Game/ShipLayouts/Maps/L_ReclamationPlantRaid"), EProximaRaidProgressionTier::Beginning, TEXT("0.26 x 0.30 km"), 3, 5 },
		{ FName(TEXT("ship_hydroponics_ring")),  TEXT("Hydroponics Ring"),  TEXT("/Game/ShipLayouts/Maps/L_HydroponicsRingRaid"),  EProximaRaidProgressionTier::Beginning, TEXT("0.30 x 0.28 km"), 3, 8 },
		{ FName(TEXT("ship_cargo_spine")),       TEXT("Cargo Spine"),       TEXT("/Game/ShipLayouts/Maps/L_CargoSpineRaid"),       EProximaRaidProgressionTier::MidGame,   TEXT("0.42 x 0.28 km"), 4, 14 },
		{ FName(TEXT("ship_hab_terrace")),       TEXT("Habitat Terrace"),   TEXT("/Game/ShipLayouts/Maps/L_HabTerraceRaid"),       EProximaRaidProgressionTier::MidGame,   TEXT("0.34 x 0.31 km"), 4, 18 },
		{ FName(TEXT("ship_medbay_quarantine")), TEXT("Medbay Quarantine"), TEXT("/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid"), EProximaRaidProgressionTier::MidGame,   TEXT("0.28 x 0.28 km"), 3, 22 },
		{ FName(TEXT("ship_agronomy_vault")),    TEXT("Agronomy Vault"),    TEXT("/Game/ShipLayouts/Maps/L_AgronomyVaultRaid"),    EProximaRaidProgressionTier::MidGame,   TEXT("0.36 x 0.34 km"), 3, 26 },
		{ FName(TEXT("ship_reactor_annulus")),   TEXT("Reactor Annulus"),   TEXT("/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid"),   EProximaRaidProgressionTier::EndGame,   TEXT("0.40 x 0.40 km"), 4, 34 },
		{ FName(TEXT("ship_security_citadel")),  TEXT("Security Citadel"),  TEXT("/Game/ShipLayouts/Maps/L_SecurityCitadelRaid"),  EProximaRaidProgressionTier::EndGame,   TEXT("0.36 x 0.36 km"), 4, 40 },
		{ FName(TEXT("ship_cryo_vaults")),       TEXT("Cryo Vaults"),       TEXT("/Game/ShipLayouts/Maps/L_CryoVaultsRaid"),       EProximaRaidProgressionTier::EndGame,   TEXT("0.37 x 0.31 km"), 3, 46 },
		{ FName(TEXT("ship_command_deck")),      TEXT("Command Deck"),      TEXT("/Game/ShipLayouts/Maps/L_CommandDeckRaid"),      EProximaRaidProgressionTier::EndGame,   TEXT("0.43 x 0.36 km"), 4, 52 }
	};

	FProximaRaidMapOption MakeOption(const FProximaRaidMapDefinition& Definition)
	{
		FProximaRaidMapOption Option;
		Option.MapId = Definition.MapId;
		Option.DisplayName = FText::FromString(Definition.DisplayName);
		Option.LongPackageName = Definition.LongPackageName;
		Option.ProgressionTier = Definition.ProgressionTier;
		Option.SizeLabel = Definition.SizeLabel;
		Option.StoryCount = Definition.StoryCount;
		Option.RecommendedLevel = Definition.RecommendedLevel;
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

FString UProximaRaidMapCatalog::GetProgressionTierLabel(const EProximaRaidProgressionTier Tier)
{
	switch (Tier)
	{
	case EProximaRaidProgressionTier::Beginning:
		return TEXT("Beginning");
	case EProximaRaidProgressionTier::MidGame:
		return TEXT("Mid Game");
	case EProximaRaidProgressionTier::EndGame:
		return TEXT("End Game");
	default:
		return TEXT("Unknown");
	}
}

bool UProximaRaidMapCatalog::IsRaidMapPackageAvailable(const FString& LongPackageName)
{
	return IsApprovedRaidMapPackage(LongPackageName) &&
		FPackageName::DoesPackageExist(LongPackageName);
}

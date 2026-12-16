#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Raid/ProximaRaidMapCatalog.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidMapCatalogContractTest,
	"Proxima.Raid.Maps.ApprovedInteriorCatalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidMapCatalogContractTest::RunTest(const FString& Parameters)
{
	const TArray<FProximaRaidMapOption> Options = UProximaRaidMapCatalog::GetRaidMapOptions();
	TestEqual(TEXT("Exactly twelve approved generation-ship interior maps are exposed"), Options.Num(), 12);
	if (Options.Num() != 12)
	{
		return false;
	}

	struct FExpectedMap
	{
		FName MapId;
		FString PackageName;
		EProximaRaidProgressionTier Tier;
		int32 Stories;
		int32 Level;
	};

	const FExpectedMap ExpectedMaps[] =
	{
		{ FName(TEXT("ship_maintenance_bay")),   TEXT("/Game/ShipLayouts/Maps/L_MaintenanceBayRaid"),   EProximaRaidProgressionTier::Beginning, 3, 1 },
		{ FName(TEXT("ship_transit_concourse")), TEXT("/Game/ShipLayouts/Maps/L_TransitConcourseRaid"), EProximaRaidProgressionTier::Beginning, 3, 3 },
		{ FName(TEXT("ship_reclamation_plant")), TEXT("/Game/ShipLayouts/Maps/L_ReclamationPlantRaid"), EProximaRaidProgressionTier::Beginning, 3, 5 },
		{ FName(TEXT("ship_hydroponics_ring")),  TEXT("/Game/ShipLayouts/Maps/L_HydroponicsRingRaid"),  EProximaRaidProgressionTier::Beginning, 3, 8 },
		{ FName(TEXT("ship_cargo_spine")),       TEXT("/Game/ShipLayouts/Maps/L_CargoSpineRaid"),       EProximaRaidProgressionTier::MidGame,   4, 14 },
		{ FName(TEXT("ship_hab_terrace")),       TEXT("/Game/ShipLayouts/Maps/L_HabTerraceRaid"),       EProximaRaidProgressionTier::MidGame,   4, 18 },
		{ FName(TEXT("ship_medbay_quarantine")), TEXT("/Game/ShipLayouts/Maps/L_MedbayQuarantineRaid"), EProximaRaidProgressionTier::MidGame,   3, 22 },
		{ FName(TEXT("ship_agronomy_vault")),    TEXT("/Game/ShipLayouts/Maps/L_AgronomyVaultRaid"),    EProximaRaidProgressionTier::MidGame,   3, 26 },
		{ FName(TEXT("ship_reactor_annulus")),   TEXT("/Game/ShipLayouts/Maps/L_ReactorAnnulusRaid"),   EProximaRaidProgressionTier::EndGame,   4, 34 },
		{ FName(TEXT("ship_security_citadel")),  TEXT("/Game/ShipLayouts/Maps/L_SecurityCitadelRaid"),  EProximaRaidProgressionTier::EndGame,   4, 40 },
		{ FName(TEXT("ship_cryo_vaults")),       TEXT("/Game/ShipLayouts/Maps/L_CryoVaultsRaid"),       EProximaRaidProgressionTier::EndGame,   3, 46 },
		{ FName(TEXT("ship_command_deck")),      TEXT("/Game/ShipLayouts/Maps/L_CommandDeckRaid"),      EProximaRaidProgressionTier::EndGame,   4, 52 }
	};

	for (const FExpectedMap& Expected : ExpectedMaps)
	{
		FProximaRaidMapOption Option;
		TestTrue(FString::Printf(TEXT("Map ID %s is known"), *Expected.MapId.ToString()),
			UProximaRaidMapCatalog::TryGetRaidMapOption(Expected.MapId, Option));
		TestEqual(FString::Printf(TEXT("Map ID %s resolves to its approved package"), *Expected.MapId.ToString()),
			Option.LongPackageName, Expected.PackageName);
		TestEqual(FString::Printf(TEXT("Map ID %s has expected tier"), *Expected.MapId.ToString()),
			Option.ProgressionTier, Expected.Tier);
		TestEqual(FString::Printf(TEXT("Map ID %s has expected story count"), *Expected.MapId.ToString()),
			Option.StoryCount, Expected.Stories);
		TestEqual(FString::Printf(TEXT("Map ID %s has expected recommended level"), *Expected.MapId.ToString()),
			Option.RecommendedLevel, Expected.Level);
		TestFalse(FString::Printf(TEXT("Map ID %s exposes a non-empty size label"), *Expected.MapId.ToString()),
			Option.SizeLabel.IsEmpty());
		TestTrue(FString::Printf(TEXT("Map ID %s is included in map selection"), *Expected.MapId.ToString()),
			Options.ContainsByPredicate([&Expected](const FProximaRaidMapOption& Entry)
			{
				return Entry.MapId == Expected.MapId;
			}));
	}

	FProximaRaidMapOption UnknownOption;
	TestFalse(TEXT("Unknown map IDs never resolve to a package"),
		UProximaRaidMapCatalog::TryGetRaidMapOption(FName(TEXT("engine_default_planet")), UnknownOption));
	TestFalse(TEXT("Engine maps are not approved raid interiors"),
		UProximaRaidMapCatalog::IsApprovedRaidMapPackage(TEXT("/Engine/Maps/Templates/Entry")));
	FName Resolved;
	TestTrue(TEXT("Approved PIE package resolves"),
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			TEXT("/Game/ShipLayouts/Maps/UEDPIE_12_L_MaintenanceBayRaid"), Resolved));
	TestTrue(TEXT("PIE package maps to maintenance"), Resolved == FName(TEXT("ship_maintenance_bay")));
	TestFalse(TEXT("Nested impostor package is rejected"),
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			TEXT("/Game/ShipLayouts/Maps/Planet/L_MaintenanceBayRaid"), Resolved));
	TestFalse(TEXT("Malformed PIE prefix is rejected"),
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			TEXT("/Game/ShipLayouts/Maps/UEDPIE_bad_L_MaintenanceBayRaid"), Resolved));
	TestFalse(TEXT("PIE suffix impostor is rejected"),
		UProximaRaidMapCatalog::TryGetRaidMapIdForPackage(
			TEXT("/Game/ShipLayouts/Maps/UEDPIE_1_extraL_MaintenanceBayRaid"), Resolved));

	for (const FProximaRaidMapOption& Option : Options)
	{
		TestEqual(FString::Printf(TEXT("Map availability for %s reflects the actual cooked/package asset"),
			*Option.MapId.ToString()),
			Option.bAvailable,
			UProximaRaidMapCatalog::IsRaidMapPackageAvailable(Option.LongPackageName));
		if (!Option.bAvailable)
		{
			TestFalse(FString::Printf(TEXT("Missing map %s exposes an actionable reason"), *Option.MapId.ToString()),
				Option.AvailabilityError.IsEmpty());
		}
	}

	return true;
}

#endif

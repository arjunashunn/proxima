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
	TestEqual(TEXT("Exactly three approved ship interior maps are exposed"), Options.Num(), 3);
	if (Options.Num() != 3)
	{
		return false;
	}

	const TPair<FName, FString> ExpectedMaps[] =
	{
		{ FName(TEXT("ship_maintenance_bay")), TEXT("/Game/ShipLayouts/Maps/L_MaintenanceBayRaid") },
		{ FName(TEXT("ship_transit_concourse")), TEXT("/Game/ShipLayouts/Maps/L_TransitConcourseRaid") },
		{ FName(TEXT("ship_reclamation_plant")), TEXT("/Game/ShipLayouts/Maps/L_ReclamationPlantRaid") }
	};

	for (const TPair<FName, FString>& Expected : ExpectedMaps)
	{
		FProximaRaidMapOption Option;
		TestTrue(FString::Printf(TEXT("Map ID %s is known"), *Expected.Key.ToString()),
			UProximaRaidMapCatalog::TryGetRaidMapOption(Expected.Key, Option));
		TestEqual(FString::Printf(TEXT("Map ID %s resolves to its approved package"), *Expected.Key.ToString()),
			Option.LongPackageName, Expected.Value);
		TestTrue(FString::Printf(TEXT("Map ID %s is included in map selection"), *Expected.Key.ToString()),
			Options.ContainsByPredicate([&Expected](const FProximaRaidMapOption& Entry)
			{
				return Entry.MapId == Expected.Key;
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

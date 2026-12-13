#if WITH_DEV_AUTOMATION_TESTS

#include "Core/ProximaTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaRaidIdConversionTest,
	"Proxima.Loot.RaidId.CanonicalGuidConversion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidIdConversionTest::RunTest(const FString& Parameters)
{
	const FGuid Original(0x01234567, 0x89ABCDEF, 0x13579BDF, 0x2468ACE0);
	FProximaRaidId RaidId;
	TestTrue(TEXT("Valid GUID converts to raid identity"), FProximaRaidId::TryFromGuid(Original, RaidId));
	const FString Canonical = Original.ToString(EGuidFormats::DigitsLower);
	TestEqual(TEXT("Raid identity uses canonical lowercase Digits format"), RaidId.Value, Canonical);

	FGuid Parsed;
	TestTrue(TEXT("Canonical identity converts back to GUID"), RaidId.TryToGuid(Parsed));
	TestTrue(TEXT("Round trip preserves the complete GUID"), Parsed == Original);
	FProximaRaidId Reencoded;
	TestTrue(TEXT("Parsed GUID can be re-encoded"), FProximaRaidId::TryFromGuid(Parsed, Reencoded));
	TestEqual(TEXT("String round trip is exact"), Reencoded.Value, Canonical);

	const TArray<FString> InvalidIds = {
		TEXT(""),
		TEXT(" "),
		TEXT("00000000000000000000000000000000"),
		Original.ToString(EGuidFormats::DigitsWithHyphens),
		TEXT("{") + Canonical + TEXT("}"),
		TEXT(" ") + Canonical,
		Canonical + TEXT(" "),
		Canonical.LeftChop(1),
		Canonical + TEXT("0"),
		TEXT("Z") + Canonical.Mid(1),
		Canonical.ToUpper()
	};
	for (const FString& InvalidId : InvalidIds)
	{
		RaidId.Value = InvalidId;
		Parsed = Original;
		TestFalse(FString::Printf(TEXT("Noncanonical raid id is rejected: '%s'"), *InvalidId), RaidId.TryToGuid(Parsed));
		TestFalse(TEXT("Rejected conversion clears output"), Parsed.IsValid());
	}

	RaidId.Value = TEXT("legacy-raid-id");
	TestTrue(TEXT("General string identity validity remains unchanged"), RaidId.IsValid());
	TestFalse(TEXT("General string identity is not implicitly a GUID"), RaidId.TryToGuid(Parsed));
	RaidId.Value = Canonical;
	TestFalse(TEXT("Zero GUID cannot become a raid identity"), FProximaRaidId::TryFromGuid(FGuid(), RaidId));
	TestTrue(TEXT("Rejected GUID conversion clears output"), RaidId.Value.IsEmpty());
	return true;
}

#endif

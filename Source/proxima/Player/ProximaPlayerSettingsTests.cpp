#if WITH_DEV_AUTOMATION_TESTS

#include "Player/ProximaPlayerSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/AutomationTest.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlayerGraphicsSettingsTest,
	"Proxima.Player.Settings.ValidationAndStaging",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerGraphicsSettingsTest::RunTest(const FString& Parameters)
{
	UGameUserSettings* Settings = NewObject<UGameUserSettings>();
	if (!TestNotNull(TEXT("Transient user settings created"), Settings))
	{
		return false;
	}
	Settings->SetVSyncEnabled(false);
	Settings->SetFrameRateLimit(75.0f);
	Settings->SetOverallScalabilityLevel(2);
	Settings->SetViewDistanceQuality(0);
	const int32 OriginalViewDistance = Settings->GetViewDistanceQuality();
	const int32 OriginalShadows = Settings->GetShadowQuality();

	FProximaPlayerGraphicsSettings Request;
	Request.bVSync = true;
	Request.FrameRateLimit = 0.0f;
	Request.OverallQuality = -1;
	TestTrue(TEXT("Custom settings can be preserved"), ProximaPlayerSettings::Stage(*Settings, Request));
	const FProximaPlayerGraphicsSettings ReadBack = ProximaPlayerSettings::Read(*Settings);
	TestTrue(TEXT("VSync staged"), ReadBack.bVSync);
	TestEqual(TEXT("Zero disables frame limit"), ReadBack.FrameRateLimit, 0.0f);
	TestEqual(TEXT("Custom quality reported"), ReadBack.OverallQuality, -1);
	TestEqual(TEXT("Custom view distance preserved"), Settings->GetViewDistanceQuality(), OriginalViewDistance);
	TestEqual(TEXT("Custom shadow quality preserved"), Settings->GetShadowQuality(), OriginalShadows);

	Request.bVSync = false;
	Request.FrameRateLimit = 144.0f;
	Request.OverallQuality = 0;
	TestTrue(TEXT("Engine preset accepted"), ProximaPlayerSettings::Stage(*Settings, Request));
	const FProximaPlayerGraphicsSettings Preset = ProximaPlayerSettings::Read(*Settings);
	TestFalse(TEXT("VSync changed"), Preset.bVSync);
	TestEqual(TEXT("Frame limit staged"), Preset.FrameRateLimit, 144.0f);
	TestEqual(TEXT("Preset staged"), Preset.OverallQuality, 0);

	auto RejectWithoutMutation = [this, Settings, &Request, &Preset](const TCHAR* Label)
	{
		TestFalse(Label, ProximaPlayerSettings::Stage(*Settings, Request));
		const FProximaPlayerGraphicsSettings After = ProximaPlayerSettings::Read(*Settings);
		TestEqual(TEXT("Rejected request leaves VSync unchanged"), After.bVSync, Preset.bVSync);
		TestEqual(TEXT("Rejected request leaves frame limit unchanged"), After.FrameRateLimit, Preset.FrameRateLimit);
		TestEqual(TEXT("Rejected request leaves quality unchanged"), After.OverallQuality, Preset.OverallQuality);
	};
	Request.bVSync = true;
	Request.FrameRateLimit = -1.0f;
	RejectWithoutMutation(TEXT("Negative frame limit rejected"));
	Request.FrameRateLimit = 0.5f;
	RejectWithoutMutation(TEXT("Sub-one frame limit rejected"));
	Request.FrameRateLimit = std::numeric_limits<float>::min();
	RejectWithoutMutation(TEXT("Near-zero frame limit rejected"));
	Request.FrameRateLimit = std::numeric_limits<float>::infinity();
	RejectWithoutMutation(TEXT("Infinite frame limit rejected"));
	Request.FrameRateLimit = std::numeric_limits<float>::quiet_NaN();
	RejectWithoutMutation(TEXT("NaN frame limit rejected"));
	Request.FrameRateLimit = 60.0f;
	Request.OverallQuality = -2;
	RejectWithoutMutation(TEXT("Unknown negative preset rejected"));
	Request.OverallQuality = 5;
	RejectWithoutMutation(TEXT("Out-of-range preset rejected"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlayerSettingsLocalBoundaryTest,
	"Proxima.Player.Settings.LocalBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlayerSettingsLocalBoundaryTest::RunTest(const FString& Parameters)
{
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UProximaPlayerSettingsSubsystem* Subsystem = NewObject<UProximaPlayerSettingsSubsystem>(GameInstance);
	if (!TestNotNull(TEXT("Subsystem created"), Subsystem))
	{
		return false;
	}
	FProximaPlayerGraphicsSettings Request;
	Request.FrameRateLimit = 60.0f;
	TestFalse(TEXT("Read without a local player is rejected"), Subsystem->ReadGraphicsSettings(Request));
	TestEqual(TEXT("Failed read leaves output untouched"), Request.FrameRateLimit, 60.0f);
	TestFalse(TEXT("Apply without a local player is rejected"), Subsystem->ApplyAndSaveGraphicsSettings(Request));

	const float OriginalSensitivity = Subsystem->GetMouseSensitivity();
	TestTrue(TEXT("Default mouse sensitivity is within valid bounds"),
		OriginalSensitivity >= ProximaPlayerSettings::MinMouseSensitivity &&
		OriginalSensitivity <= ProximaPlayerSettings::MaxMouseSensitivity);
	TestTrue(TEXT("Valid mouse sensitivity is accepted"), Subsystem->SetMouseSensitivity(2.25f));
	TestTrue(TEXT("Updated mouse sensitivity reads back"), FMath::IsNearlyEqual(Subsystem->GetMouseSensitivity(), 2.25f));
	TestTrue(TEXT("Low sensitivity clamps to minimum"), Subsystem->SetMouseSensitivity(0.01f));
	TestTrue(TEXT("Clamped minimum reads back"), FMath::IsNearlyEqual(Subsystem->GetMouseSensitivity(), 0.1f));
	TestTrue(TEXT("High sensitivity clamps to maximum"), Subsystem->SetMouseSensitivity(12.0f));
	TestTrue(TEXT("Clamped maximum reads back"), FMath::IsNearlyEqual(Subsystem->GetMouseSensitivity(), 5.0f));
	TestFalse(TEXT("NaN mouse sensitivity is rejected"), Subsystem->SetMouseSensitivity(std::numeric_limits<float>::quiet_NaN()));
	TestFalse(TEXT("Infinite mouse sensitivity is rejected"), Subsystem->SetMouseSensitivity(std::numeric_limits<float>::infinity()));
	TestTrue(TEXT("Rejected sensitivity leaves prior value intact"), FMath::IsNearlyEqual(Subsystem->GetMouseSensitivity(), 5.0f));
	Subsystem->SetMouseSensitivity(OriginalSensitivity);
	return true;
}

#endif

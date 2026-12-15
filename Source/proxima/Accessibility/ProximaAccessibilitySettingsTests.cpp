#if WITH_DEV_AUTOMATION_TESTS

#include "Accessibility/ProximaAccessibilitySettings.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaFieldOfViewSettingsTest,
	"Proxima.Accessibility.FieldOfView.LocalOnly", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaFieldOfViewSettingsTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Default preserves the camera"), ProximaAccessibility::ResolveFieldOfView(83.0f, true, 0), 83.0f);
	TestEqual(TEXT("Local camera uses selected FOV"), ProximaAccessibility::ResolveFieldOfView(83.0f, true, 100), 100.0f);
	TestEqual(TEXT("Non-local view is unchanged"), ProximaAccessibility::ResolveFieldOfView(83.0f, false, 100), 83.0f);
	TestEqual(TEXT("Invalid stored preference leaves view unchanged"), ProximaAccessibility::ResolveFieldOfView(83.0f, true, 999), 83.0f);
	TestFalse(TEXT("Unsupported field of view is invalid"), ProximaAccessibility::IsValidFieldOfView(999));
	return true;
}

#endif

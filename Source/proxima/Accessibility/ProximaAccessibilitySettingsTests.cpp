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
	TestTrue(TEXT("Supported mouse sensitivity preset is valid"), ProximaAccessibility::IsValidMouseSensitivity(125));
	TestFalse(TEXT("Unsupported mouse sensitivity preset is rejected"), ProximaAccessibility::IsValidMouseSensitivity(137));
	TestEqual(TEXT("Default mouse sensitivity resolves to UE baseline"), ProximaAccessibility::ResolveMouseSensitivity(100), 0.07f);
	TestEqual(TEXT("Invalid mouse sensitivity falls back to baseline"), ProximaAccessibility::ResolveMouseSensitivity(999), 0.07f);
	TestTrue(TEXT("Colorblind modes 0..3 are valid"),
		ProximaAccessibility::IsValidColorblindMode(0) && ProximaAccessibility::IsValidColorblindMode(3));
	TestFalse(TEXT("Invalid colorblind mode is rejected"), ProximaAccessibility::IsValidColorblindMode(7));
	FLinearColor Primary, Accent, Cyan, Emerald, Danger;
	ProximaAccessibility::ResolveSemanticColors(1, true, Primary, Accent, Cyan, Emerald, Danger);
	TestTrue(TEXT("High contrast forces full white primary text"), Primary.R == 1.0f && Primary.G == 1.0f && Primary.B == 1.0f);
	return true;
}

#endif

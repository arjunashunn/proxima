#if WITH_DEV_AUTOMATION_TESTS

#include "Accessibility/ProximaAccessibleLayout.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAccessibleLayoutTest,
	"Proxima.Accessibility.Layout.Selection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAccessibleLayoutTest::RunTest(const FString& Parameters)
{
	int32 Start = -1, End = -1;
	ProximaAccessibility::VisibleRange(6, 5, 2, Start, End);
	TestEqual(TEXT("Last selection remains visible"), Start, 4);
	TestEqual(TEXT("Last page end"), End, 6);
	ProximaAccessibility::VisibleRange(6, 0, 3, Start, End);
	TestEqual(TEXT("First page starts at zero"), Start, 0);
	TestEqual(TEXT("First page capacity"), End, 3);
	ProximaAccessibility::VisibleRange(6, 3, 0, Start, End);
	TestEqual(TEXT("Zero capacity has no rows"), End - Start, 0);
	ProximaAccessibility::VisibleRange(2, 100, 8, Start, End);
	TestEqual(TEXT("Out-of-range selection and capacity clamp safely"), End - Start, 2);
	TestEqual(TEXT("Enlargement applies when height permits"),
		ProximaAccessibility::HudTextScale(2.0f, 600.0f, 20.0f, 10), 2.0f);
	TestEqual(TEXT("Height constrains enlargement"),
		ProximaAccessibility::HudTextScale(2.0f, 300.0f, 20.0f, 10), 1.5f);
	TestEqual(TEXT("Original size is preserved on small viewports"),
		ProximaAccessibility::HudTextScale(2.0f, 100.0f, 20.0f, 10), 1.0f);
	TestEqual(TEXT("Loot text enlarges when all lines fit"),
		ProximaAccessibility::FitContentScale(2.0f, 1000.0f, 800.0f, 400.0f, 300.0f), 2.0f);
	TestEqual(TEXT("Default loot text retains its prior size"),
		ProximaAccessibility::FitContentScale(1.0f, 1000.0f, 800.0f, 400.0f, 300.0f), 1.0f);
	TestEqual(TEXT("Loot text remains visible when width is constrained"),
		ProximaAccessibility::FitContentScale(2.0f, 300.0f, 800.0f, 400.0f, 300.0f), 0.75f);
	TestEqual(TEXT("Loot text remains visible when height is constrained"),
		ProximaAccessibility::FitContentScale(2.0f, 1000.0f, 150.0f, 400.0f, 300.0f), 0.5f);
	TestEqual(TEXT("Invalid content geometry is rejected"),
		ProximaAccessibility::FitContentScale(2.0f, 300.0f, 800.0f, 0.0f, 300.0f), 0.0f);
	TestEqual(TEXT("Frontend captions fit below actionable area"),
		ProximaAccessibility::CaptionCapacity(720.0f, 604.8f, 44.0f, 3), 2);
	TestEqual(TEXT("Small frontend suppresses captions instead of covering controls"),
		ProximaAccessibility::CaptionCapacity(320.0f, 268.8f, 44.0f, 3), 0);
	return true;
}

#endif

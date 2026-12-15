#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/StringOutputDevice.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlaytestConsoleGuardTest,
	"Proxima.Playtest.Console.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlaytestConsoleGuardTest::RunTest(const FString& Parameters)
{
	FStringOutputDevice Output;
	TestTrue(TEXT("Raid command is registered"),
		IConsoleManager::Get().ProcessUserConsoleInput(TEXT("raid"), Output, nullptr));
	TestTrue(TEXT("Missing option prints usage"), Output.Contains(TEXT("raid restart | raid end")));

	Output.Empty();
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("raid restart extra"), Output, nullptr);
	TestTrue(TEXT("Extra arguments are rejected"), Output.Contains(TEXT("Usage:")));

	Output.Empty();
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("raid end"), Output, nullptr);
	TestTrue(TEXT("Commands outside the standalone playtest are rejected"),
		Output.Contains(TEXT("only in the standalone playtest")));
	return true;
}

#endif

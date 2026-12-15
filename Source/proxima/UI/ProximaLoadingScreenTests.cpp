#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaLoadingScreenSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaLoadingScreenIntentTest, "Proxima.UI.LoadingScreenIntent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLoadingScreenIntentTest::RunTest(const FString& Parameters)
{
	UWorld* First = ProximaAutomation::CreateTestWorld(TEXT("ProximaLoadingFirst"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false));
	UWorld* Second = ProximaAutomation::CreateTestWorld(TEXT("ProximaLoadingSecond"), UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false));
	if (!TestNotNull(TEXT("First world exists"), First) || !TestNotNull(TEXT("Second world exists"), Second))
	{
		if (First) { First->DestroyWorld(false); }
		if (Second) { Second->DestroyWorld(false); }
		return false;
	}
	const FString Destination(TEXT("/Game/Ship/Interior"));
	FProximaLoadingScreenIntent Intent;
	TestFalse(TEXT("Unarmed loads do not show the screen"), Intent.Consume(First, Destination));
	TestFalse(TEXT("An invalid package cannot arm the screen"), Intent.Arm(First, TEXT("not a package")));
	TestFalse(TEXT("A missing source world cannot arm the screen"), Intent.Arm(nullptr, Destination));
	TestTrue(TEXT("A valid source and destination arm the screen"), Intent.Arm(First, Destination));
	TestFalse(TEXT("Another world cannot consume the intent"), Intent.Consume(Second, Destination));
	TestTrue(TEXT("The matching world and package consume it"), Intent.Consume(First, Destination));
	TestFalse(TEXT("An intent is consumed only once"), Intent.Consume(First, Destination));
	TestTrue(TEXT("A new travel can be armed"), Intent.Arm(First, Destination));
	TestFalse(TEXT("A different destination does not show the screen"), Intent.Consume(First, TEXT("/Game/Ship/Other")));
	TestFalse(TEXT("A different load from the source clears the old intent"), Intent.Consume(First, Destination));
	TestTrue(TEXT("A further travel can be armed"), Intent.Arm(First, Destination));
	TestFalse(TEXT("Package matching is exact"), Intent.Consume(First, TEXT("/Game/Ship/interior")));
	TestTrue(TEXT("An intent can be armed before invalid rearming"), Intent.Arm(First, Destination));
	TestFalse(TEXT("Invalid rearming clears any previous intent"), Intent.Arm(First, TEXT("not a package")));
	TestFalse(TEXT("The previous intent is not retained"), Intent.Consume(First, Destination));
	TestTrue(TEXT("Travel can be armed after invalid input"), Intent.Arm(First, Destination));
	Intent.Reset();
	TestFalse(TEXT("Reset clears pending presentation"), Intent.Consume(First, Destination));
	First->DestroyWorld(false);
	Second->DestroyWorld(false);
	return true;
}

#endif

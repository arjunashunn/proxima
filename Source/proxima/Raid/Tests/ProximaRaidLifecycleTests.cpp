#if WITH_DEV_AUTOMATION_TESTS

#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "UObject/UnrealType.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidLifecycleTest, "Proxima.Raid.Lifecycle.TerminalFinalizationGate", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidLifecycleTest::RunTest(const FString& Parameters)
{
	TestFalse(TEXT("An empty raid cannot complete vacuously"), AProximaGameMode::CanFinalizeRaid(0, 0));
	TestFalse(TEXT("A participant without a result keeps the raid open"), AProximaGameMode::CanFinalizeRaid(1, 0));
	TestFalse(TEXT("A partially finalized roster keeps the raid open"), AProximaGameMode::CanFinalizeRaid(2, 1));
	TestTrue(TEXT("A fully finalized non-empty roster can complete"), AProximaGameMode::CanFinalizeRaid(2, 2));
	TestFalse(TEXT("Result count cannot exceed roster size"), AProximaGameMode::CanFinalizeRaid(1, 2));

	TestTrue(TEXT("Active raids may enter closing"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Closing));
	TestFalse(TEXT("Active raids cannot skip directly to complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Active, EProximaRaidPhase::Complete));
	TestTrue(TEXT("Only closing raids may complete"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Closing, EProximaRaidPhase::Complete));
	TestFalse(TEXT("Terminal raids cannot transition again"), AProximaGameMode::IsTransitionAllowed(EProximaRaidPhase::Complete, EProximaRaidPhase::Active));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaRaidResultPrivacyTest, "Proxima.Raid.Security.ParticipantResultsNotGloballyReflected", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaRaidResultPrivacyTest::RunTest(const FString& Parameters)
{
	const FArrayProperty* GlobalResults = FindFProperty<FArrayProperty>(AProximaGameState::StaticClass(), TEXT("FinalizedRaidResults"));
	TestNull(TEXT("Participant results are not reflected on the globally replicated GameState"), GlobalResults);
	return true;
}
#endif

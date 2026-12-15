#if WITH_DEV_AUTOMATION_TESTS

#include "UI/ProximaMissionRetry.h"
#include "UI/ProximaFrontendViewModel.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaMissionRetryTest, "Proxima.UI.MissionRetryBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaMissionRetryTest::RunTest(const FString& Parameters)
{
	FProximaMissionRetry Retry;
	TestFalse(TEXT("No request means no retry"), Retry.IsPending());
	Retry.AccountId = TEXT("account-a");
	Retry.ProviderId = TEXT("provider-a");
	Retry.MissionId = TEXT("mission-a");
	Retry.RequestKey = TEXT("request-key");
	TestTrue(TEXT("Retry is bound to the source account and provider"),
		Retry.MatchesView(TEXT("account-a"), TEXT("provider-a")));
	TestFalse(TEXT("A changed account cannot replay the request"),
		Retry.MatchesView(TEXT("account-b"), TEXT("provider-a")));
	TestFalse(TEXT("A different provider cannot replay the request"),
		Retry.MatchesView(TEXT("account-a"), TEXT("provider-b")));
	TestTrue(TEXT("Matching receipt can clear the tracked request"),
		Retry.MatchesRequest(TEXT("account-a"), TEXT("mission-a"), TEXT("request-key")));
	TestFalse(TEXT("A different key cannot clear the tracked request"),
		Retry.MatchesRequest(TEXT("account-a"), TEXT("mission-a"), TEXT("other-key")));
	FProximaFrontendViewModel View;
	View.PendingMissionRetry = Retry;
	View.PrimaryMenuState.Page = EProximaPrimaryMenuPage::MissionProviders;
	View.bFrontendDataAvailable = true;
	View.FrontendMissions.AccountId = TEXT("account-a");
	View.FrontendMissions.ProviderId = TEXT("provider-a");
	FProximaFrontendMission OtherMission;
	OtherMission.Availability = EProximaMissionAvailability::Available;
	View.FrontendMissions.Missions.Add(OtherMission);
	TestFalse(TEXT("An unresolved acceptance prevents a different new acceptance"), View.CanAcceptSelectedMission());
	View.SecurityStatus.Probation = EProximaFrontendProbation::Active;
	TestTrue(TEXT("Prior attempt can be retried even when current probation is active"), View.CanRetryMissionAcceptance());
	TestFalse(TEXT("Retry requires explicit confirmation"), View.PrepareMissionRetry());
	TestTrue(TEXT("Second retry activates only the prior request"), View.PrepareMissionRetry() && View.bMissionRetryDispatch);
	View.FrontendMissions.AccountId = TEXT("account-b");
	TestFalse(TEXT("A different authenticated account cannot retry"), View.PrepareMissionRetry());
	TestFalse(TEXT("Rejected retry does not leave a dispatch flag"), View.bMissionRetryDispatch);
	View.FrontendMissions.AccountId = TEXT("account-a");
	TestFalse(TEXT("Returning to the account starts a new confirmation"), View.PrepareMissionRetry());
	View.ClearData();
	TestTrue(TEXT("Refreshing the view preserves the in-memory retry binding"), View.PendingMissionRetry.IsPending());
	TestFalse(TEXT("Refreshing clears retry confirmation"), View.PendingMissionRetry.bConfirmRetry);
	TestFalse(TEXT("An unloaded view cannot replay"), View.CanRetryMissionAcceptance());
	Retry.Reset();
	TestFalse(TEXT("Reset removes replay eligibility"), Retry.IsPending());
	return true;
}

#endif

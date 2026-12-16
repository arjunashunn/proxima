#if WITH_DEV_AUTOMATION_TESTS

#include "Voice/ProximaVoiceSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaVoiceControlsTest, "Proxima.Voice.LocalControlsFailClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaVoiceControlsTest::RunTest(const FString&)
{
	ULocalPlayer* Player = NewObject<ULocalPlayer>(GEngine);
	UProximaVoiceSubsystem* Voice = NewObject<UProximaVoiceSubsystem>(Player);
	TestTrue(TEXT("Self muted by default"), Voice->GetVoiceSnapshot().bSelfMuted);
	Voice->SetSelfMuted(false);
	Voice->SetDevicePermission(true);
	Voice->SetSendConsent(true);
	Voice->SetReceiveConsent(true);
	Voice->SetPushToTalkHeld(true);
	TestFalse(TEXT("No PTT while not authorized"), Voice->GetVoiceSnapshot().bPushToTalkHeld);
	TestFalse(TEXT("No media sending"), Voice->GetVoiceSnapshot().bSending);
	TestFalse(TEXT("No media receiving"), Voice->GetVoiceSnapshot().bReceiving);
	TestFalse(TEXT("Reject empty participant"), Voice->SetParticipantMuted(TEXT(""), true));
	TestTrue(TEXT("Mute local participant"), Voice->SetParticipantMuted(TEXT("account-2"), true));
	Voice->SetDeafened(true);
	Voice->LeaveVoice();
	const FProximaVoiceSnapshot Snapshot = Voice->GetVoiceSnapshot();
	TestFalse(TEXT("Leave clears device access intent"), Snapshot.bDevicePermission);
	TestFalse(TEXT("Leave clears send consent"), Snapshot.bSendConsent);
	TestFalse(TEXT("Leave clears receive consent"), Snapshot.bReceiveConsent);
	TestTrue(TEXT("Leave preserves local deafen"), Snapshot.bDeafened);
	TestTrue(TEXT("Leave preserves participant mute"), Voice->IsParticipantMuted(TEXT("account-2")));
	const uint64 PriorGeneration = Voice->GetSessionGeneration();
	Voice->ClearAuthenticatedSession();
	TestTrue(TEXT("Clearing increments context generation"), Voice->GetSessionGeneration() > PriorGeneration);
	TestFalse(TEXT("Account changes clear local participant mutes"), Voice->IsParticipantMuted(TEXT("account-2")));
	FName Failure;
	TestFalse(TEXT("Unauthenticated check is rejected"),
		Voice->RequestRaidCheck(TEXT("allocation-1"), true, FProximaVoiceCompletion(), Failure));
	TestEqual(TEXT("No credential fallback"), Failure, FName(TEXT("UNAUTHENTICATED")));
	return true;
}

#endif

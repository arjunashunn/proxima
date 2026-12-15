#if WITH_DEV_AUTOMATION_TESTS

#include "Audio/ProximaAudioSubsystem.h"
#include "Audio/ProximaGameplayAudioSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaAudioContractTest,
	"Proxima.Audio.Contract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaAudioContractTest::RunTest(const FString& Parameters)
{
	FProximaAudioSettings Settings;
	Settings.Master = 0.5f;
	Settings.World = 0.4f;
	TestTrue(TEXT("Valid gains accepted"), ProximaAudio::IsValidSettings(Settings));
	TestEqual(TEXT("Category multiplied by master"), ProximaAudio::Gain(Settings, EProximaAudioCategory::World), 0.2f);
	Settings.UI = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("NaN rejected"), ProximaAudio::IsValidSettings(Settings));
	Settings.UI = 1.01f;
	TestFalse(TEXT("Out of range rejected"), ProximaAudio::IsValidSettings(Settings));
	Settings.UI = -0.01f;
	TestFalse(TEXT("Negative gain rejected"), ProximaAudio::IsValidSettings(Settings));

	UProximaAudioBank* Bank = NewObject<UProximaAudioBank>();
	TestFalse(TEXT("Empty bank rejected"), ProximaAudio::IsValidBank(Bank));
	FProximaAudioBinding Local;
	Local.Sound = NewObject<USoundWave>();
	Bank->Bindings.Add(Local);
	TestTrue(TEXT("Local one shot accepted"), ProximaAudio::IsValidBank(Bank));
	CastChecked<USoundWave>(Local.Sound)->bLooping = true;
	TestFalse(TEXT("Looping sound rejected"), ProximaAudio::IsValidBank(Bank));
	CastChecked<USoundWave>(Local.Sound)->bLooping = false;
	Bank->Bindings.Add(Local);
	TestFalse(TEXT("Duplicate event rejected"), ProximaAudio::IsValidBank(Bank));
	Bank->Bindings.RemoveAt(1);

	FProximaAudioBinding World;
	World.Event = EProximaAudioEvent::Footstep;
	World.Route = EProximaAudioRoute::World3D;
	World.Category = EProximaAudioCategory::World;
	World.Sound = NewObject<USoundWave>();
	Bank->Bindings.Add(World);
	TestFalse(TEXT("World audio requires attenuation"), ProximaAudio::IsValidBank(Bank));
	USoundAttenuation* Attenuation = NewObject<USoundAttenuation>();
	Attenuation->Attenuation.bAttenuate = true;
	Attenuation->Attenuation.bSpatialize = true;
	Bank->Bindings[1].Attenuation = Attenuation;
	TestTrue(TEXT("Spatial world binding accepted"), ProximaAudio::IsValidBank(Bank));
	Attenuation->Attenuation.bSpatialize = false;
	TestFalse(TEXT("Unspatialized world audio rejected"), ProximaAudio::IsValidBank(Bank));
	Attenuation->Attenuation.bSpatialize = true;
	Bank->Bindings[1].Route = EProximaAudioRoute::Local2D;
	TestFalse(TEXT("Wrong semantic route rejected"), ProximaAudio::IsValidBank(Bank));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGameplayAudioTrackingTest,
	"Proxima.Audio.GameplayTracking",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGameplayAudioTrackingTest::RunTest(const FString& Parameters)
{
	using namespace ProximaGameplayAudio;
	FFootstepTracker Feet;
	TestFalse(TEXT("First sample initializes"), Feet.Sample(FVector::ZeroVector, true, 0.1f));
	TestFalse(TEXT("Short movement is silent"), Feet.Sample(FVector(60, 0, 0), true, 0.1f));
	TestTrue(TEXT("Walked stride produces one step"), Feet.Sample(FVector(120, 0, 0), true, 0.1f));
	TestFalse(TEXT("Teleport does not step"), Feet.Sample(FVector(2000, 0, 0), true, 0.1f));
	TestFalse(TEXT("Airborne resets distance"), Feet.Sample(FVector(2050, 0, 0), false, 0.1f));
	TestFalse(TEXT("Landing only establishes baseline"), Feet.Sample(FVector(2050, 0, 0), true, 0.1f));

	FExtractionTracker Tracker;
	const FString Attempt = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString NextAttempt = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FProximaIdempotencyKey Key;
	FProximaRaidId Raid;
	FProximaRaidResult Result;
	TestTrue(TEXT("First observation never replays"), Tracker.Sample(EProximaExtractionState::Inactive,
		0, FString(), Key, Raid, Result) == EExtractionNotice::None);
	TestTrue(TEXT("Hold needs an attempt identity"), Tracker.Sample(EProximaExtractionState::Holding,
		1, FString(), Key, Raid, Result) == EExtractionNotice::None);
	TestTrue(TEXT("Confirmed hold emits once"), Tracker.Sample(EProximaExtractionState::Holding,
		1, Attempt, Key, Raid, Result) == EExtractionNotice::Hold);
	TestTrue(TEXT("Duplicate sequence does not replay"), Tracker.Sample(EProximaExtractionState::Holding,
		1, Attempt, Key, Raid, Result) == EExtractionNotice::None);
	TestTrue(TEXT("Matching cancellation emits"), Tracker.Sample(EProximaExtractionState::Cancelled,
		2, Attempt, Key, Raid, Result) == EExtractionNotice::Cancel);
	TestTrue(TEXT("Stale attempt identity cannot start a second hold"), Tracker.Sample(EProximaExtractionState::Holding,
		3, Attempt, Key, Raid, Result) == EExtractionNotice::None);
	TestTrue(TEXT("New attempt can start"), Tracker.Sample(EProximaExtractionState::Holding,
		3, NextAttempt, Key, Raid, Result) == EExtractionNotice::Hold);
	TestTrue(TEXT("Completion waits for finalized evidence"), Tracker.Sample(EProximaExtractionState::Complete,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::None);
	TestTrue(TEXT("Settling alone is not success"), Tracker.Sample(EProximaExtractionState::Settling,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::None);
	Key.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Result.IdempotencyKey = Key;
	Result.RaidInstanceId.Value = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	Result.ParticipantId.Value = TEXT("participant");
	Result.FinalizedSequence = 1;
	Result.Outcome = EProximaRaidOutcome::Extracted;
	TestTrue(TEXT("Wrong raid never completes"), Tracker.Sample(EProximaExtractionState::Settling,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::None);
	Raid = Result.RaidInstanceId;
	TestTrue(TEXT("Matching independently replicated result completes"), Tracker.Sample(EProximaExtractionState::Settling,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::Complete);
	TestTrue(TEXT("Completion does not replay"), Tracker.Sample(EProximaExtractionState::Complete,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::None);
	FExtractionTracker Reconnected;
	TestTrue(TEXT("First observed completed result is not replayed"), Reconnected.Sample(EProximaExtractionState::Complete,
		4, NextAttempt, Key, Raid, Result) == EExtractionNotice::None);
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "Accessibility/ProximaCaptionsComponent.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCaptionsQueueTest,
	"Proxima.Accessibility.Captions.Queue", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCaptionsQueueTest::RunTest(const FString& Parameters)
{
	FProximaCaptionQueue Queue;
	TArray<EProximaAudioEvent> Events;
	Queue.Add(EProximaAudioEvent::UiConfirm, 10.0);
	Queue.Add(EProximaAudioEvent::UiConfirm, 11.0);
	Queue.Read(13.5, Events);
	TestEqual(TEXT("Repeated cue refreshes rather than duplicates"), Events.Num(), 1);
	Queue.Read(14.0, Events);
	TestEqual(TEXT("Cue expires"), Events.Num(), 0);
	Queue.Add(EProximaAudioEvent::UiConfirm, 20.0);
	Queue.Add(EProximaAudioEvent::UiCancel, 20.0);
	Queue.Add(EProximaAudioEvent::ExtractionHoldStart, 20.0);
	Queue.Add(EProximaAudioEvent::ExtractionCompleted, 20.0);
	Queue.Add(static_cast<EProximaAudioEvent>(255), 20.0);
	TestTrue(TEXT("Unknown event has no caption"), FProximaCaptionQueue::Label(static_cast<EProximaAudioEvent>(255)).IsEmpty());
	Queue.Read(21.0, Events);
	TestEqual(TEXT("Queue is bounded"), Events.Num(), 3);
	if (Events.Num() == 3)
	{
		TestTrue(TEXT("Oldest cue is evicted"), Events[0] == EProximaAudioEvent::UiCancel);
		TestTrue(TEXT("Newest cue is retained"), Events[2] == EProximaAudioEvent::ExtractionCompleted);
	}
	Queue.Clear();
	Queue.Read(21.0, Events);
	TestEqual(TEXT("Clear removes cues"), Events.Num(), 0);
	TestTrue(TEXT("Local UI cues are supported"), FProximaCaptionQueue::IsSupported(
		EProximaAudioCategory::UI, EProximaAudioRoute::Local2D));
	TestFalse(TEXT("World cues are not exposed"), FProximaCaptionQueue::IsSupported(
		EProximaAudioCategory::World, EProximaAudioRoute::World3D));
	TestFalse(TEXT("Non-UI local audio is not exposed"), FProximaCaptionQueue::IsSupported(
		EProximaAudioCategory::World, EProximaAudioRoute::Local2D));
	TestFalse(TEXT("Spatial UI audio is not exposed"), FProximaCaptionQueue::IsSupported(
		EProximaAudioCategory::UI, EProximaAudioRoute::World3D));
	TestTrue(TEXT("World events have no caption"), FProximaCaptionQueue::Label(EProximaAudioEvent::Footstep).IsEmpty());
	return true;
}

#endif

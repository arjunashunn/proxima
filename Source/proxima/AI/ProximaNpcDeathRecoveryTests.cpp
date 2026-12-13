#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaNpcDeathRecoverySubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaNpcDeathRecoveryTrackingTest,
    "Proxima.AI.Death.ActorIndependentRecoveryTracking",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaNpcDeathRecoveryTrackingTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaNpcRecoveryTrackingWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world"), World)) return false;
    UProximaNpcDeathRecoverySubsystem* Recovery = World->GetSubsystem<UProximaNpcDeathRecoverySubsystem>();
    AActor* Victim = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("World recovery subsystem"), Recovery) || !TestNotNull(TEXT("Victim"), Victim))
    {
        World->DestroyWorld(false);
        return false;
    }

    FProximaNpcDeathEvent Event;
    Event.EventId = FGuid::NewGuid();
    Event.RaidInstanceId = FGuid::NewGuid();
    Event.VictimEntityId = FGuid::NewGuid();
    Event.VictimRole = EProximaNpcRole::Civilian;
    Event.VictimActor = Victim;
    TestTrue(TEXT("Death tracking starts before service dispatch"), Recovery->TrackDeathOnServer(Event));
    TestTrue(TEXT("Identical registration is idempotent"), Recovery->TrackDeathOnServer(Event));
    TArray<FProximaNpcDeathRecoveryStatus> Statuses;
    Recovery->GetStatusesOnServer(Statuses);
    if (TestEqual(TEXT("One tracked event"), Statuses.Num(), 1))
    {
        TestTrue(TEXT("Tracking alone never asserts persistence"),
            Statuses[0].State == EProximaNpcDeathRecoveryState::NotJournaled);
        TestTrue(TEXT("Exact event and raid identities retained"), Statuses[0].EventId == Event.EventId &&
            Statuses[0].RaidInstanceId == Event.RaidInstanceId && Statuses[0].NpcEntityId == Event.VictimEntityId);
    }
    TestTrue(TEXT("Unjournaled event blocks recovery"), Recovery->HasUnresolvedDeathsOnServer());
    Recovery->NotifyActorLostOnServer(Event.EventId, Victim);
    Victim->Destroy();
    Recovery->RefreshOnServer();
    Recovery->GetStatusesOnServer(Statuses);
    if (TestEqual(TEXT("Actor loss preserves the record"), Statuses.Num(), 1))
    {
        TestTrue(TEXT("Actor loss is surfaced"), Statuses[0].bActorLost);
        TestTrue(TEXT("Unavailable service is not mistaken for a persisted event"),
            Statuses[0].State == EProximaNpcDeathRecoveryState::OutboxUnavailable);
        TestFalse(TEXT("Failure is visible to recovery"), Statuses[0].Failure.IsEmpty());
    }
    TestTrue(TEXT("Lost actor remains recovery blocked"), Recovery->HasUnresolvedDeathsOnServer());

    AActor* OtherVictim = World->SpawnActor<AActor>();
    if (TestNotNull(TEXT("Conflicting victim"), OtherVictim))
    {
        FProximaNpcDeathEvent Conflicting = Event;
        Conflicting.VictimEntityId = FGuid::NewGuid();
        Conflicting.VictimActor = OtherVictim;
        TestFalse(TEXT("Same event ID cannot be rebound to another victim"),
            Recovery->TrackDeathOnServer(Conflicting));
        Recovery->RefreshOnServer();
        Recovery->GetStatusesOnServer(Statuses);
        if (TestEqual(TEXT("Conflict does not create a second tracked event"), Statuses.Num(), 1))
        {
            TestTrue(TEXT("Conflict stays recovery-blocked after refresh"),
                Statuses[0].State == EProximaNpcDeathRecoveryState::OutboxUnavailable &&
                Statuses[0].Failure.Contains(TEXT("Conflicting")));
        }
    }
    World->DestroyWorld(false);
    return true;
}

#endif

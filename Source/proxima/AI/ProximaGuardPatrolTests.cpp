#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardPatrolComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "NavigationSystem.h"
#include <limits>

namespace
{
    FProximaGuardPatrolConfig MakePatrolConfig()
    {
        FProximaGuardPatrolConfig Config;
        Config.bHasPost = true;
        Config.Post = FVector::ZeroVector;
        Config.Waypoints.Add(FVector(100.0, 0.0, 0.0));
        Config.Speed = 50.0f;
        Config.AcceptanceRadius = 5.0f;
        Config.WaypointPause = 1.0f;
        Config.NavSurfaceOffset = 0.0f;
        Config.ObstacleTraceChannel = ECC_Visibility;
        return Config;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardPatrolConfigTest, "Proxima.AI.Guard.Patrol.Configuration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardPatrolConfigTest::RunTest(const FString& Parameters)
{
    TestFalse(TEXT("Unconfigured patrol fails closed"), FProximaGuardPatrolConfig().IsValid());
    FProximaGuardPatrolConfig Config = MakePatrolConfig();
    TestTrue(TEXT("Explicit route and movement settings are valid"), Config.IsValid());
    Config.bHasPost = false;
    TestFalse(TEXT("Post must be explicit"), Config.IsValid());
    Config = MakePatrolConfig();
    Config.Waypoints.Reset();
    TestFalse(TEXT("A patrol needs waypoints"), Config.IsValid());
    Config = MakePatrolConfig();
    Config.Speed = std::numeric_limits<float>::infinity();
    TestFalse(TEXT("Non-finite speed is rejected"), Config.IsValid());
    Config = MakePatrolConfig();
    Config.ObstacleTraceChannel = ECC_MAX;
    TestFalse(TEXT("A collision trace channel is required"), Config.IsValid());
    Config = MakePatrolConfig();
    Config.Waypoints[0].X = std::numeric_limits<double>::quiet_NaN();
    TestFalse(TEXT("Non-finite waypoint is rejected"), Config.IsValid());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardPatrolNoNavigationTest, "Proxima.AI.Guard.Patrol.NoNavigation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardPatrolNoNavigationTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaGuardPatrolNoNavigation"), UWorld::InitializationValues()
        .AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World created"), World))
    {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AProximaGuardActor* Actor = World->SpawnActor<AProximaGuardActor>();
    if (TestNotNull(TEXT("Guard spawned"), Actor))
    {
        UProximaGuardPatrolComponent* Patrol = Actor->FindComponentByClass<UProximaGuardPatrolComponent>();
        UProximaGuardComponent* Guard = Actor->GetGuardComponent();
        if (TestNotNull(TEXT("Patrol component exists"), Patrol) && TestNotNull(TEXT("Guard component exists"), Guard))
        {
            TestNull(TEXT("No navigation system installed"), FNavigationSystem::GetCurrent<UNavigationSystemV1>(World));
            const FVector Before = Actor->GetActorLocation();
            TestFalse(TEXT("Missing navigation prevents configuration"), Patrol->ConfigurePatrol(
                MakePatrolConfig(), Guard, FProximaGuardPatrolEligibility::CreateLambda([] { return true; })));
            Patrol->Activate(true);
            Patrol->TickComponent(1.0f, LEVELTICK_All, nullptr);
            TestTrue(TEXT("Missing navigation cannot move the guard"), Actor->GetActorLocation().Equals(Before));
        }
    }
    World->DestroyWorld(false);
    return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaCivilianRoutineComponent.h"

#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaCivilianRoutinePawnStartPenetrationTest,
    "Proxima.AI.CivilianRoutine.PawnStartPenetrationIsTransient",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaCivilianRoutinePawnStartPenetrationTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaCivilianRoutinePenetrationWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world exists"), World))
    {
        return false;
    }
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();

    APawn* Pawn = World->SpawnActor<APawn>();
    if (!TestNotNull(TEXT("Overlapping pawn exists"), Pawn))
    {
        World->DestroyWorld(false);
        return false;
    }
    USphereComponent* PawnCollision = NewObject<USphereComponent>(Pawn);
    Pawn->SetRootComponent(PawnCollision);
    Pawn->AddInstanceComponent(PawnCollision);
    PawnCollision->InitSphereRadius(20.0f);
    PawnCollision->SetCollisionObjectType(ECC_Pawn);
    PawnCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    PawnCollision->SetCollisionResponseToAllChannels(ECR_Block);
    PawnCollision->RegisterComponent();

    FHitResult PawnHit;
    const FCollisionQueryParams PawnParams(SCENE_QUERY_STAT(ProximaCivilianRoutinePawnHit), false);
    const bool bPawnHit = World->SweepSingleByChannel(PawnHit, FVector::ZeroVector, FVector(100.0f, 0.0f, 0.0f),
        FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeSphere(10.0f), PawnParams);
    TestTrue(TEXT("Sweep reports an overlapping pawn"), bPawnHit);
    TestTrue(TEXT("The pawn sweep begins in penetration"), PawnHit.bStartPenetrating);
    TestTrue(TEXT("Pawn start-penetration is treated as transient"),
        UProximaCivilianRoutineComponent::IsTransientPawnObstacleHit(PawnHit));

    Pawn->SetActorLocation(FVector(1000.0f, 0.0f, 0.0f));
    AActor* Obstacle = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Static obstacle exists"), Obstacle))
    {
        World->DestroyWorld(false);
        return false;
    }
    UBoxComponent* ObstacleCollision = NewObject<UBoxComponent>(Obstacle);
    Obstacle->SetRootComponent(ObstacleCollision);
    Obstacle->AddInstanceComponent(ObstacleCollision);
    ObstacleCollision->SetBoxExtent(FVector(20.0f));
    ObstacleCollision->SetCollisionObjectType(ECC_WorldStatic);
    ObstacleCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ObstacleCollision->SetCollisionResponseToAllChannels(ECR_Block);
    ObstacleCollision->RegisterComponent();

    FHitResult ObstacleHit;
    const FCollisionQueryParams ObstacleParams(SCENE_QUERY_STAT(ProximaCivilianRoutineStaticHit), false);
    const bool bObstacleHit = World->SweepSingleByChannel(ObstacleHit, FVector::ZeroVector,
        FVector(100.0f, 0.0f, 0.0f), FQuat::Identity, ECC_WorldStatic,
        FCollisionShape::MakeSphere(10.0f), ObstacleParams);
    TestTrue(TEXT("Sweep reports the static obstacle"), bObstacleHit);
    TestFalse(TEXT("Static start-penetration remains a permanent route failure"),
        UProximaCivilianRoutineComponent::IsTransientPawnObstacleHit(ObstacleHit));

    World->DestroyWorld(false);
    return true;
}

#endif

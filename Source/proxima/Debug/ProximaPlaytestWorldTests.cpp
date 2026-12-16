#if WITH_DEV_AUTOMATION_TESTS

#include "ProximaPlaytest/ProximaPlaytestNpc.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FProximaPlaytestWalkerTest,
	"Proxima.Playtest.Walker.RolesAndMovement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaPlaytestWalkerTest::RunTest(const FString& Parameters)
{
	UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaPlaytestWalkerTest"),
		UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
			.ShouldSimulatePhysics(false).SetTransactional(false));
	if (!TestNotNull(TEXT("World created"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	AProximaPlaytestNpc* Walker = World->SpawnActor<AProximaPlaytestNpc>();
	if (TestNotNull(TEXT("Walker spawned"), Walker))
	{
		const TArray<FVector> Route = { FVector::ZeroVector, FVector(1000.f, 0.f, 0.f) };
		Walker->SetRoute(Route, false);
		USkeletalMeshComponent* Visual = Walker->FindComponentByClass<USkeletalMeshComponent>();
		if (TestNotNull(TEXT("Walker has a skeletal visual"), Visual) &&
			TestNotNull(TEXT("Civilian rig is loaded"), Visual->GetSkeletalMeshAsset()))
		{
			TestEqual(TEXT("Civilian role selects its mesh"),
				Visual->GetSkeletalMeshAsset()->GetName(), FString(TEXT("SK_Civilian")));
		}
		Walker->Tick(1.f);
		TestTrue(TEXT("Walker advances along its route"),
			Walker->GetActorLocation().Equals(FVector(140.f, 0.f, 0.f), 0.1f));
		Walker->SetRoute(Route, true);
		if (TestNotNull(TEXT("Enemy rig is loaded"), Visual ? Visual->GetSkeletalMeshAsset() : nullptr))
		{
			TestEqual(TEXT("Enemy role selects its mesh"),
				Visual->GetSkeletalMeshAsset()->GetName(), FString(TEXT("SK_Enemy")));
		}
	}
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	return true;
}

#endif

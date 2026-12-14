#if WITH_DEV_AUTOMATION_TESTS

#include "Ballistics/ProximaHitscanComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaHitscanDurableAuthorityTest,
    "Proxima.Ballistics.Hitscan.MissingDurableAmmoAuthority",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaHitscanDurableAuthorityTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHitscanDurableAuthorityTestWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World exists"), World)) return false;
    AActor* Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Owner exists"), Owner))
    {
        World->DestroyWorld(false);
        return false;
    }
    UProximaWeaponComponent* Weapon = NewObject<UProximaWeaponComponent>(Owner);
    UProximaHitscanComponent* Hitscan = NewObject<UProximaHitscanComponent>(Owner);
    Owner->AddInstanceComponent(Weapon);
    Owner->AddInstanceComponent(Hitscan);
    Weapon->RegisterComponent();
    Hitscan->RegisterComponent();
    const FGuid Raid = FGuid::NewGuid();
    const FGuid WeaponId = FGuid::NewGuid();
    TestTrue(TEXT("Resolver can be registered without granting shot authority"),
        Hitscan->ConfigureHitscan(Weapon, Raid, WeaponId, TEXT("TestWeapon"), 100, 1, ECC_Visibility, 8,
            true, true,
            FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; }),
            FProximaHitscanTargetValidator::CreateLambda(
                [](const FProximaAcceptedShot&, const AActor*) { return true; })));
    TestFalse(TEXT("Resolver refuses a shot without durable ammo authority"),
        Hitscan->CanResolveWeaponShot(Weapon, Raid, WeaponId, TEXT("TestWeapon"),
            EProximaBallisticPolicy::ServerTrace));
    FProximaAcceptedShot Shot;
    Shot.ShotId = FGuid::NewGuid();
    Shot.RequestId = FGuid::NewGuid();
    Shot.RaidInstanceId = Raid;
    Shot.WeaponInstanceId = WeaponId;
    Shot.DefinitionId = TEXT("TestWeapon");
    Shot.Attacker = Owner;
    Shot.BallisticPolicy = EProximaBallisticPolicy::ServerTrace;
    EProximaHitscanResult Result = EProximaHitscanResult::Miss;
    Hitscan->OnHitscanResolved.AddLambda([&Result](const FGuid&, EProximaHitscanResult InResult)
        { Result = InResult; });
    Hitscan->OnAcceptedShot(Shot);
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Rejected replay never consumes the local shot ledger"),
        Result == EProximaHitscanResult::Rejected && Hitscan->ProcessedShots.IsEmpty());
    World->DestroyWorld(false);
    return true;
}

#endif

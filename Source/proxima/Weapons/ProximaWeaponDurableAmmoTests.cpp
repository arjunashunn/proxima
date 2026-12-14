#if WITH_DEV_AUTOMATION_TESTS

#include "Weapons/ProximaWeaponComponent.h"
#include "Weapons/ProximaWeaponTestObserver.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaWeaponDurableAmmoTest,
    "Proxima.Weapons.DurableAmmoFailsClosed",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWeaponDurableAmmoTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaDurableAmmoTestWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World exists"), World)) return false;
    AActor* Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Weapon owner exists"), Owner))
    {
        World->DestroyWorld(false);
        return false;
    }
    UProximaWeaponComponent* Weapon = NewObject<UProximaWeaponComponent>(Owner);
    Owner->AddInstanceComponent(Weapon);
    Weapon->RegisterComponent();
    TStrongObjectPtr<UProximaWeaponTestObserver> Observer(NewObject<UProximaWeaponTestObserver>());
    Weapon->OnActionResolved.AddDynamic(Observer.Get(), &UProximaWeaponTestObserver::HandleActionResolved);
    TestFalse(TEXT("No local operation is pending initially"), Weapon->HasUnresolvedReload());
    const FGuid Raid = FGuid::NewGuid();
    const FGuid WeaponId = FGuid::NewGuid();
    TestFalse(TEXT("Unknown initial loaded rounds are never synthesized"),
        Weapon->ConfigureWeapon(Raid, WeaponId, TEXT("TestWeapon"), 10, 4, 1, 1,
            TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
    TestEqual(TEXT("Rejected setup leaves rounds untouched"), Weapon->GetLoadedAmmo(), 0);
    TestFalse(TEXT("Unknown magazine cannot be inferred empty"),
        Weapon->ConfigureWeapon(Raid, WeaponId, TEXT("TestWeapon"), 10, 0, 1, 1,
            TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
    const FGuid UnconfiguredFireId = FGuid::NewGuid();
    Weapon->RequestFire(UnconfiguredFireId, FVector(1, 0, 0));
    TestTrue(TEXT("Unconfigured weapon reports the durable-authority failure reason"),
        Weapon->ShotRequests.Find(UnconfiguredFireId) &&
        Weapon->ShotRequests.Find(UnconfiguredFireId)->Result == FName(TEXT("DurableAmmoUnavailable")));
    Weapon->ShotRequests.Reset();

    Weapon->State = EProximaWeaponState::Ready;
    Weapon->LoadedAmmo = 3;
    const int64 PreviousSequence = Weapon->ServerSequence;
    const FGuid FireId = FGuid::NewGuid();
    Weapon->RequestFire(FireId, FVector(1, 0, 0));
    const UProximaWeaponComponent::FShotRequestRecord* Fire = Weapon->ShotRequests.Find(FireId);
    TestTrue(TEXT("Fire reports unavailable durable authority"),
        Fire && Fire->Result == FName(TEXT("DurableAmmoUnavailable")));
    Weapon->RequestFire(FireId, FVector(1, 0, 0));
    TestTrue(TEXT("Identical fire retry preserves the original rejection"),
        Weapon->ShotRequests.Num() == 1 && Weapon->ShotRequests.Find(FireId) &&
        Weapon->ShotRequests.Find(FireId)->Result == FName(TEXT("DurableAmmoUnavailable")));
    Weapon->RequestFire(FireId, FVector(0, 1, 0));
    TestTrue(TEXT("Conflicting fire replay cannot replace the original request"),
        Weapon->ShotRequests.Num() == 1 && Weapon->ShotRequests.Find(FireId) &&
        Weapon->ShotRequests.Find(FireId)->AimDirection.Equals(FVector(1, 0, 0), 0.0));
    TestEqual(TEXT("Unavailable fire preserves loaded rounds"), Weapon->GetLoadedAmmo(), 3);
    TestEqual(TEXT("Unavailable fire advances no weapon state"), Weapon->ServerSequence, PreviousSequence);
    const FGuid ReloadId = FGuid::NewGuid();
    Weapon->RequestReload(ReloadId);
    const FName* Reload = Weapon->ReloadResults.Find(ReloadId);
    TestTrue(TEXT("Reload reports unavailable durable authority"),
        Reload && *Reload == FName(TEXT("DurableAmmoUnavailable")));
    Weapon->RequestReload(ReloadId);
    TestTrue(TEXT("Identical reload retry keeps its rejection and creates no operation"),
        Weapon->ReloadResults.Num() == 1 && Weapon->ReloadResults.Find(ReloadId) &&
        *Weapon->ReloadResults.Find(ReloadId) == FName(TEXT("DurableAmmoUnavailable")) &&
        !Weapon->ActiveReloadOperationId.IsValid());
    TestEqual(TEXT("Unavailable reload preserves loaded rounds"), Weapon->GetLoadedAmmo(), 3);
    TestFalse(TEXT("Unavailable reload creates no reservation"), Weapon->ActiveReloadOperationId.IsValid());
    TestEqual(TEXT("Unavailable reload advances no weapon state"), Weapon->ServerSequence, PreviousSequence);
    Weapon->State = EProximaWeaponState::Reloading;
    Weapon->ActiveReloadOperationId = FGuid::NewGuid();
    const FGuid PendingOperation = Weapon->ActiveReloadOperationId;
    Weapon->ReservedAmmo = 2;
    TestTrue(TEXT("Retained operation is visible without claiming a durable outcome"),
        Weapon->HasUnresolvedReload());
    const FGuid PendingRequest = FGuid::NewGuid();
    Weapon->RequestReload(PendingRequest);
    TestTrue(TEXT("New reload reports existing unresolved state"),
        Observer->LastRequest == PendingRequest && Observer->LastResult == FName(TEXT("ReloadResolutionPending")));
    TestFalse(TEXT("Pending result is not recorded as a terminal reload result"),
        Weapon->ReloadResults.Contains(PendingRequest));
    Weapon->CompleteReload();
    Weapon->CompleteReload();
    TestTrue(TEXT("In-flight reload remains pending without durable authority"),
        Weapon->State == EProximaWeaponState::Reloading && Weapon->ActiveReloadOperationId.IsValid());
    TestEqual(TEXT("Pending reload does not alter magazine"), Weapon->GetLoadedAmmo(), 3);
    Weapon->RequestCancelReload(PendingOperation);
    TestTrue(TEXT("Cancellation reports reconciliation pending, not a cancellation"),
        Observer->LastRequest == PendingOperation && Observer->LastResult == FName(TEXT("ReloadResolutionPending")));
    TestTrue(TEXT("Cancellation cannot discard an unresolved reload"),
        Weapon->State == EProximaWeaponState::Reloading && Weapon->ActiveReloadOperationId == PendingOperation &&
        Weapon->ReservedAmmo == 2);
    Weapon->DisableWeapon(TEXT("Test"));
    TestTrue(TEXT("Disabling does not discard an unresolved reload"),
        Weapon->State == EProximaWeaponState::Disabled && Weapon->ActiveReloadOperationId == PendingOperation &&
        Weapon->ReservedAmmo == 2 && Weapon->GetLoadedAmmo() == 3);
    Weapon->RequestCancelReload(PendingOperation);
    TestTrue(TEXT("Cancellation after disable still reports the unresolved durable operation"),
        Observer->LastRequest == PendingOperation && Observer->LastResult == FName(TEXT("ReloadResolutionPending")));
    TestTrue(TEXT("Repeated cancellation after disable retains the exact unknown operation"),
        Weapon->ActiveReloadOperationId == PendingOperation && Weapon->ReservedAmmo == 2 &&
        Weapon->GetLoadedAmmo() == 3);
    Weapon->RequestReload(PendingRequest);
    TestTrue(TEXT("Retry after disable remains pending rather than reporting completion"),
        Observer->LastRequest == PendingRequest && Observer->LastResult == FName(TEXT("ReloadResolutionPending")) &&
        !Weapon->ReloadResults.Contains(PendingRequest));
    World->DestroyWorld(false);
    return true;
}

#endif

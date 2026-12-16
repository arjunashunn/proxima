#if WITH_DEV_AUTOMATION_TESTS

#include "Ballistics/ProximaHitscanComponent.h"
#include "Combat/ProximaHealthComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Player/ProximaCharacter.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/UnrealType.h"
#include <limits>

namespace
{
    struct FHitscanTestWorld
    {
        UWorld* World = nullptr;

        bool Initialize()
        {
            World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHitscanTestWorld"), UWorld::InitializationValues()
                .AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
            if (!World)
            {
                return false;
            }
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            return true;
        }

        ~FHitscanTestWorld()
        {
            if (World)
            {
                World->DestroyWorld(false);
                GEngine->DestroyWorldContext(World);
            }
        }

        template <typename T>
        T* Add(AActor* Owner)
        {
            T* Component = NewObject<T>(Owner);
            Owner->AddInstanceComponent(Component);
            Component->RegisterComponent();
            return Component;
        }

        AActor* AddBlocker(const FVector& Location)
        {
            AActor* Actor = World->SpawnActor<AActor>();
            USphereComponent* Sphere = NewObject<USphereComponent>(Actor);
            Actor->SetRootComponent(Sphere);
            Actor->AddInstanceComponent(Sphere);
            Sphere->InitSphereRadius(10.0f);
            Sphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Sphere->SetCollisionResponseToAllChannels(ECR_Ignore);
            Sphere->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
            Sphere->RegisterComponent();
            Actor->SetActorLocation(Location);
            return Actor;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaWeaponShotOriginTest, "Proxima.Ballistics.Hitscan.AuthoritativeViewOrigin",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaWeaponShotOriginTest::RunTest(const FString& Parameters)
{
    FHitscanTestWorld TestWorld;
    if (!TestWorld.Initialize()) return false;
    AProximaCharacter* Player = TestWorld.World->SpawnActor<AProximaCharacter>();
    AActor* NonPlayer = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Player exists"), Player) ||
        !TestNotNull(TEXT("Non-player exists"), NonPlayer)) return false;
    UProximaWeaponComponent* GuardWeapon = TestWorld.Add<UProximaWeaponComponent>(NonPlayer);
    if (!TestNotNull(TEXT("Player weapon exists"), Player->GetWeaponComponent()) ||
        !TestNotNull(TEXT("Non-player weapon exists"), GuardWeapon)) return false;
    FVector ViewOrigin, ShotOrigin;
    TestTrue(TEXT("Player view origin resolves"), Player->ResolveTrustedViewOrigin(ViewOrigin));
    TestTrue(TEXT("Player shot origin resolves"), Player->GetWeaponComponent()->ResolveAuthoritativeShotOrigin(ShotOrigin));
    TestTrue(TEXT("Player shot uses the exact trusted view origin"), ShotOrigin.Equals(ViewOrigin, 0.0));
    TestTrue(TEXT("Non-player shot origin resolves"), GuardWeapon->ResolveAuthoritativeShotOrigin(ShotOrigin));
    TestTrue(TEXT("Non-player shot remains at actor center"), ShotOrigin.Equals(NonPlayer->GetActorLocation(), 0.0));
    Player->GetCapsuleComponent()->UnregisterComponent();
    ShotOrigin = FVector(17, 18, 19);
    TestFalse(TEXT("Invalid player view origin never falls back to actor center"),
        Player->GetWeaponComponent()->ResolveAuthoritativeShotOrigin(ShotOrigin));
    TestTrue(TEXT("Failed resolution leaves the shot origin unchanged"), ShotOrigin.Equals(FVector(17, 18, 19), 0.0));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaHitscanTest, "Proxima.Ballistics.Hitscan.AuthorityAndDeduplication",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaHitscanTest::RunTest(const FString& Parameters)
{
    FHitscanTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize test world"));
        return false;
    }

    AActor* Attacker = TestWorld.World->SpawnActor<AActor>();
    AActor* Target = TestWorld.AddBlocker(FVector(100, 0, 0));
    UProximaWeaponComponent* Weapon = TestWorld.Add<UProximaWeaponComponent>(Attacker);
    UProximaHitscanComponent* Hitscan = TestWorld.Add<UProximaHitscanComponent>(Attacker);
    UProximaHealthComponent* AttackerHealth = TestWorld.Add<UProximaHealthComponent>(Attacker);
    UProximaHealthComponent* TargetHealth = TestWorld.Add<UProximaHealthComponent>(Target);
    FFloatProperty* DamageLimit = FindFProperty<FFloatProperty>(UProximaHealthComponent::StaticClass(), TEXT("MaxAcceptedDamage"));
    if (!TestNotNull(TEXT("Damage limit property exists"), DamageLimit))
    {
        return false;
    }
    DamageLimit->SetPropertyValue_InContainer(TargetHealth, 10.0f);
    TestTrue(TEXT("Attacker health initialized"), AttackerHealth->InitializeHealth(10.0f));
    TestTrue(TEXT("Target health initialized"), TargetHealth->InitializeHealth(10.0f));

    const FGuid RaidId = FGuid::NewGuid();
    const FGuid WeaponId = FGuid::NewGuid();
    const FName DefinitionId(TEXT("TestWeapon"));
    bool bTargetEligible = true;
    auto ShotPolicy = FProximaHitscanShotValidator::CreateLambda(
        [](const FProximaAcceptedShot&) { return true; });
    auto TargetPolicy = FProximaHitscanTargetValidator::CreateLambda(
        [&bTargetEligible](const FProximaAcceptedShot&, const AActor*) { return bTargetEligible; });
    TestFalse(TEXT("Missing mitigation approval fails closed"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
        DefinitionId, 200.0f, 3.0f, ECC_Visibility, 16, true, false, ShotPolicy, TargetPolicy));
    TestFalse(TEXT("Non-finite range fails closed"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
        DefinitionId, std::numeric_limits<float>::infinity(), 3.0f, ECC_Visibility, 16, true, true, ShotPolicy, TargetPolicy));
    TestFalse(TEXT("Missing aim policy fails closed"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
        DefinitionId, 200.0f, 3.0f, ECC_Visibility, 16, true, true, FProximaHitscanShotValidator(), TargetPolicy));
    TestTrue(TEXT("Explicit policies configure the server resolver"), Hitscan->ConfigureHitscan(Weapon, RaidId, WeaponId,
        DefinitionId, 200.0f, 3.0f, ECC_Visibility, 16, true, true, ShotPolicy, TargetPolicy));
    UProximaHitscanComponent* SecondResolver = TestWorld.Add<UProximaHitscanComponent>(Attacker);
    TestFalse(TEXT("Weapon cannot bind a second resolver"), SecondResolver->ConfigureHitscan(Weapon, RaidId, WeaponId,
        DefinitionId, 200.0f, 3.0f, ECC_Visibility, 16, true, true, ShotPolicy, TargetPolicy));
    Weapon->SetEligibilityValidator(FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; }));
    TestTrue(TEXT("Durable ammo authority verified on server"), Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
    TestTrue(TEXT("Weapon configured"), Weapon->ConfigureWeapon(RaidId, WeaponId, DefinitionId, 2, 2,
        1.0f, 1.0f, TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));

    FGuid LastShotId;
    EProximaHitscanResult LastResult = EProximaHitscanResult::Rejected;
    Hitscan->OnHitscanResolved.AddLambda([&](const FGuid& ShotId, EProximaHitscanResult Result)
    {
        LastShotId = ShotId;
        LastResult = Result;
    });
    Weapon->RequestFire(FGuid::NewGuid(), FVector(1, 0, 0));
    TestTrue(TEXT("Accepted weapon shot applies damage"), LastResult == EProximaHitscanResult::DamageApplied);
    TestEqual(TEXT("One hit changes health once"), TargetHealth->GetHealth(), 7.0f);

    FProximaAcceptedShot Shot;
    Shot.ShotId = LastShotId;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Duplicate accepted-shot delivery is harmless"), LastResult == EProximaHitscanResult::Duplicate);
    TestEqual(TEXT("Duplicate cannot apply damage"), TargetHealth->GetHealth(), 7.0f);

    Shot.RequestId = FGuid::NewGuid();
    Shot.RaidInstanceId = RaidId;
    Shot.WeaponInstanceId = WeaponId;
    Shot.DefinitionId = DefinitionId;
    Shot.Attacker = Attacker;
    Shot.Origin = Attacker->GetActorLocation();
    Shot.AimDirection = FVector(1, 0, 0);
    Shot.BallisticPolicy = EProximaBallisticPolicy::ServerTrace;
    Shot.ServerSequence = 2;
    Shot.ShotId = FGuid::NewGuid();
    bTargetEligible = false;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Target policy can deny damage"), LastResult == EProximaHitscanResult::Rejected);
    bTargetEligible = true;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Rejected shots cannot be retried after policy changes"), LastResult == EProximaHitscanResult::Duplicate);

    Shot.ShotId = FGuid::NewGuid();
    Shot.ServerSequence = 3;
    Shot.AimDirection = FVector::ZeroVector;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Invalid aim is rejected"), LastResult == EProximaHitscanResult::Rejected);
    Shot.AimDirection = FVector(1, 0, 0);
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Invalid shot cannot be repaired and replayed"), LastResult == EProximaHitscanResult::Duplicate);

    Shot.ShotId = FGuid::NewGuid();
    Shot.ServerSequence = 4;
    Shot.RaidInstanceId = FGuid::NewGuid();
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Wrong raid binding is rejected"), LastResult == EProximaHitscanResult::Rejected);
    Shot.RaidInstanceId = RaidId;
    Shot.ShotId = FGuid::NewGuid();
    Shot.Origin = Attacker->GetActorLocation() + FVector(0, 0, 1);
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("A forged shot origin is rejected"), LastResult == EProximaHitscanResult::Rejected);
    Shot.Origin = Attacker->GetActorLocation();
    Shot.ShotId = FGuid::NewGuid();
    Shot.BallisticPolicy = EProximaBallisticPolicy::ServerProjectile;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Projectile policy is unsupported"), LastResult == EProximaHitscanResult::Rejected);
    Shot.BallisticPolicy = EProximaBallisticPolicy::ServerTrace;
    Shot.ShotId = FGuid::NewGuid();
    Shot.AimDirection = FVector(0, 1, 0);
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Unobstructed empty line misses"), LastResult == EProximaHitscanResult::Miss);
    Shot.AimDirection = FVector(1, 0, 0);
    Shot.ShotId = FGuid::NewGuid();
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Reused server sequence is rejected"), LastResult == EProximaHitscanResult::Rejected);

    Target->SetActorLocation(FVector(300, 0, 0));
    Shot.ShotId = FGuid::NewGuid();
    Shot.ServerSequence = 5;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("A target beyond configured range is missed"), LastResult == EProximaHitscanResult::Miss);
    Target->SetActorLocation(FVector(100, 0, 0));

    AActor* Cover = TestWorld.AddBlocker(FVector(50, 0, 0));
    Shot.ShotId = FGuid::NewGuid();
    Shot.ServerSequence = 6;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("First blocking cover prevents damage"), LastResult == EProximaHitscanResult::Blocked);
    TestEqual(TEXT("Cover preserves health"), TargetHealth->GetHealth(), 7.0f);
    Cover->Destroy();

    for (int32 Sequence = 7; Sequence <= 9; ++Sequence)
    {
        Shot.ShotId = FGuid::NewGuid();
        Shot.ServerSequence = Sequence;
        Hitscan->OnAcceptedShot(Shot);
        TestTrue(TEXT("Clear shot applies damage"), LastResult == EProximaHitscanResult::DamageApplied);
    }
    TestTrue(TEXT("Lethal hit immediately eliminates"), TargetHealth->IsEliminated());
    TestEqual(TEXT("Eliminated health is zero"), TargetHealth->GetHealth(), 0.0f);
    Shot.ShotId = FGuid::NewGuid();
    Shot.ServerSequence = 10;
    Hitscan->OnAcceptedShot(Shot);
    TestTrue(TEXT("Terminal target cannot take more damage"), LastResult == EProximaHitscanResult::Blocked);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaHitscanPreconsumptionTest, "Proxima.Ballistics.Hitscan.PreconsumptionBinding",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaHitscanPreconsumptionTest::RunTest(const FString& Parameters)
{
    FHitscanTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize test world"));
        return false;
    }

    FIntProperty* AmmoProperty = FindFProperty<FIntProperty>(UProximaWeaponComponent::StaticClass(), TEXT("LoadedAmmo"));
    if (!TestNotNull(TEXT("Loaded ammo property exists"), AmmoProperty))
    {
        return false;
    }

    const FGuid RaidId = FGuid::NewGuid();
    const FGuid WeaponId = FGuid::NewGuid();
    const FName DefinitionId(TEXT("TestWeapon"));
    const auto ShotPolicy = FProximaHitscanShotValidator::CreateLambda([](const FProximaAcceptedShot&) { return true; });
    const auto TargetPolicy = FProximaHitscanTargetValidator::CreateLambda([](const FProximaAcceptedShot&, const AActor*) { return true; });
    struct FShooter
    {
        UProximaWeaponComponent* Weapon = nullptr;
        UProximaHitscanComponent* Hitscan = nullptr;
    };
    auto MakeShooter = [&](const bool bPlayer = false)
    {
        FShooter Shooter;
        AActor* Owner = nullptr;
        if (bPlayer)
        {
            APawn* Pawn = TestWorld.World->SpawnActor<APawn>();
            APlayerController* Controller = TestWorld.World->SpawnActor<APlayerController>();
            Controller->Possess(Pawn);
            Pawn->SetOwner(Controller);
            Owner = Pawn;
        }
        else
        {
            Owner = TestWorld.World->SpawnActor<AActor>();
        }
        UProximaHealthComponent* Health = TestWorld.Add<UProximaHealthComponent>(Owner);
        Shooter.Weapon = TestWorld.Add<UProximaWeaponComponent>(Owner);
        Shooter.Hitscan = TestWorld.Add<UProximaHitscanComponent>(Owner);
        TestTrue(TEXT("Shooter health initialized"), Health->InitializeHealth(10.0f));
        TestTrue(TEXT("Server shooter eligibility installed"), Shooter.Weapon->SetEligibilityValidator(
            FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; })));
        TestTrue(TEXT("Shooter durable authority verified"), Shooter.Weapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
        TestTrue(TEXT("Shooter weapon initialized"), Shooter.Weapon->ConfigureWeapon(RaidId, WeaponId, DefinitionId,
            2, 2, 1.0f, 1.0f, TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
        return Shooter;
    };
    auto Fire = [](const FShooter& Shooter)
    {
        Shooter.Weapon->RequestFire(FGuid::NewGuid(), FVector(1, 0, 0));
    };
    auto Ammo = [AmmoProperty](const FShooter& Shooter)
    {
        return AmmoProperty->GetPropertyValue_InContainer(Shooter.Weapon);
    };

    FShooter Missing = MakeShooter();
    Fire(Missing);
    TestEqual(TEXT("Missing consumer cannot consume ammo"), Ammo(Missing), 2);
    TestFalse(TEXT("Missing target validator cannot configure a consumer"), Missing.Hitscan->ConfigureHitscan(
        Missing.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8, true, true,
        ShotPolicy, FProximaHitscanTargetValidator()));
    Fire(Missing);
    TestEqual(TEXT("Failed consumer configuration cannot consume ammo"), Ammo(Missing), 2);

    for (int32 Mismatch = 0; Mismatch < 3; ++Mismatch)
    {
        FShooter Shooter = MakeShooter();
        const FGuid ConsumerRaid = Mismatch == 0 ? FGuid::NewGuid() : RaidId;
        const FGuid ConsumerWeapon = Mismatch == 1 ? FGuid::NewGuid() : WeaponId;
        const FName ConsumerDefinition = Mismatch == 2 ? FName(TEXT("OtherWeapon")) : DefinitionId;
        TestTrue(TEXT("Consumer can be provisioned before matching is checked"), Shooter.Hitscan->ConfigureHitscan(
            Shooter.Weapon, ConsumerRaid, ConsumerWeapon, ConsumerDefinition, 200.0f, 3.0f,
            ECC_Visibility, 8, true, true, ShotPolicy, TargetPolicy));
        Fire(Shooter);
        TestEqual(TEXT("Mismatched authoritative binding cannot consume ammo"), Ammo(Shooter), 2);
    }

    FShooter PlayerMismatch = MakeShooter(true);
    TestTrue(TEXT("Player consumer configured with wrong definition"), PlayerMismatch.Hitscan->ConfigureHitscan(
        PlayerMismatch.Weapon, RaidId, WeaponId, TEXT("WrongDefinition"), 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    Fire(PlayerMismatch);
    TestEqual(TEXT("Player cannot spend ammo with mismatched consumer"), Ammo(PlayerMismatch), 2);

    FShooter Player = MakeShooter(true);
    TestTrue(TEXT("Player consumer configured"), Player.Hitscan->ConfigureHitscan(
        Player.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    Fire(Player);
    TestEqual(TEXT("Authorized player with matching consumer can fire"), Ammo(Player), 1);

    AActor* ProjectileOwner = TestWorld.World->SpawnActor<AActor>();
    UProximaHealthComponent* ProjectileHealth = TestWorld.Add<UProximaHealthComponent>(ProjectileOwner);
    UProximaWeaponComponent* ProjectileWeapon = TestWorld.Add<UProximaWeaponComponent>(ProjectileOwner);
    UProximaHitscanComponent* ProjectileHitscan = TestWorld.Add<UProximaHitscanComponent>(ProjectileOwner);
    TestTrue(TEXT("Projectile test health initialized"), ProjectileHealth->InitializeHealth(10.0f));
    TestTrue(TEXT("Projectile test eligibility installed"), ProjectileWeapon->SetEligibilityValidator(
        FProximaWeaponEligibilityCheck::CreateLambda([](const AActor*) { return true; })));
    TestTrue(TEXT("Projectile weapon durable authority verified"), ProjectileWeapon->SetDurableAmmoAuthorityVerifiedOnServer(true));
    TestFalse(TEXT("Unsupported projectile configuration is rejected"), ProjectileWeapon->ConfigureWeapon(
        RaidId, WeaponId, DefinitionId, 2, 2, 1.0f, 1.0f, TEXT("TestAmmo"), EProximaBallisticPolicy::ServerProjectile));
    TestFalse(TEXT("Rejected configuration does not bind identities"), ProjectileWeapon->MatchesConfiguration(RaidId, WeaponId));
    TestEqual(TEXT("Rejected configuration does not load ammo"), AmmoProperty->GetPropertyValue_InContainer(ProjectileWeapon), 0);
    ProjectileWeapon->RequestFire(FGuid::NewGuid(), FVector(1, 0, 0));
    TestEqual(TEXT("Rejected configuration cannot fire"), AmmoProperty->GetPropertyValue_InContainer(ProjectileWeapon), 0);

    const FGuid TraceRaidId = FGuid::NewGuid();
    const FGuid TraceWeaponId = FGuid::NewGuid();
    TestTrue(TEXT("A valid trace can be configured after rejection"), ProjectileWeapon->ConfigureWeapon(
        TraceRaidId, TraceWeaponId, DefinitionId, 2, 2, 1.0f, 1.0f, TEXT("TestAmmo"), EProximaBallisticPolicy::ServerTrace));
    TestTrue(TEXT("Trace uses its own authoritative identities"), ProjectileWeapon->MatchesConfiguration(TraceRaidId, TraceWeaponId));
    TestTrue(TEXT("Trace consumer configured"), ProjectileHitscan->ConfigureHitscan(
        ProjectileWeapon, TraceRaidId, TraceWeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    ProjectileWeapon->RequestFire(FGuid::NewGuid(), FVector(1, 0, 0));
    TestEqual(TEXT("Valid trace fires normally"), AmmoProperty->GetPropertyValue_InContainer(ProjectileWeapon), 1);

    FShooter UnboundShot = MakeShooter();
    TestTrue(TEXT("Shot validator test configured"), UnboundShot.Hitscan->ConfigureHitscan(
        UnboundShot.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    UnboundShot.Hitscan->ShotValidator.Unbind();
    Fire(UnboundShot);
    TestEqual(TEXT("Expired shot validator cannot consume ammo"), Ammo(UnboundShot), 2);

    FShooter UnboundTarget = MakeShooter();
    TestTrue(TEXT("Target validator test configured"), UnboundTarget.Hitscan->ConfigureHitscan(
        UnboundTarget.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    UnboundTarget.Hitscan->TargetValidator.Unbind();
    Fire(UnboundTarget);
    TestEqual(TEXT("Expired target validator cannot consume ammo"), Ammo(UnboundTarget), 2);

    FShooter Inactive = MakeShooter();
    TestTrue(TEXT("Inactive consumer test configured"), Inactive.Hitscan->ConfigureHitscan(
        Inactive.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    Inactive.Hitscan->UnregisterComponent();
    Fire(Inactive);
    TestEqual(TEXT("Unregistered consumer cannot consume ammo"), Ammo(Inactive), 2);

    FShooter Deactivated = MakeShooter();
    TestTrue(TEXT("Deactivated consumer test configured"), Deactivated.Hitscan->ConfigureHitscan(
        Deactivated.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 8,
        true, true, ShotPolicy, TargetPolicy));
    Deactivated.Hitscan->Deactivate();
    Fire(Deactivated);
    TestEqual(TEXT("Deactivated consumer cannot consume ammo"), Ammo(Deactivated), 2);

    FShooter Guard = MakeShooter();
    bool bGuardEligible = false;
    TestTrue(TEXT("Guard eligibility policy installed"), Guard.Weapon->SetEligibilityValidator(
        FProximaWeaponEligibilityCheck::CreateLambda([&bGuardEligible](const AActor*) { return bGuardEligible; })));
    TestTrue(TEXT("Guard consumer configured"), Guard.Hitscan->ConfigureHitscan(
        Guard.Weapon, RaidId, WeaponId, DefinitionId, 200.0f, 3.0f, ECC_Visibility, 1,
        true, true, ShotPolicy, TargetPolicy));
    Fire(Guard);
    TestEqual(TEXT("Existing eligibility still denies fire"), Ammo(Guard), 2);
    bGuardEligible = true;
    Fire(Guard);
    TestEqual(TEXT("Server-authorized non-player guard can fire"), Ammo(Guard), 1);
    TestWorld.World->Tick(LEVELTICK_All, 2.0f);
    Fire(Guard);
    TestEqual(TEXT("Full transaction ledger cannot consume another round"), Ammo(Guard), 1);
    return true;
}

#endif

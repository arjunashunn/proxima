#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardActor.h"
#include "AI/ProximaGuardHealthComponent.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "UObject/UnrealType.h"

namespace
{
    struct FGuardActorTestWorld
    {
        UWorld* World = nullptr;

        bool Initialize()
        {
            World = ProximaAutomation::CreateTestWorld(TEXT("ProximaGuardActorTestWorld"), UWorld::InitializationValues()
                .AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
                .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
            if (!World)
            {
                return false;
            }
            UGameInstance* GameInstance = NewObject<UGameInstance>(GetTransientPackage());
            World->SetGameInstance(GameInstance);
            World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
            World->SetGameMode(FURL());
            World->InitializeActorsForPlay(FURL());
            World->BeginPlay();
            return true;
        }

        ~FGuardActorTestWorld()
        {
            if (World)
            {
                World->DestroyWorld(false);
            }
        }
    };

    FProximaGuardActorConfig MakeTestConfig(FGuid RaidId)
    {
        FProximaGuardActorConfig Config;
        Config.RaidId = RaidId;
        Config.WeaponId = FGuid::NewGuid();
        Config.WeaponDefinition = TEXT("TestGuardWeapon");
        Config.AmmoDefinition = TEXT("TestAmmo");
        Config.Behavior.SightRange = 300.0f;
        Config.Behavior.AttackRange = 200.0f;
        Config.Behavior.SenseInterval = 0.1f;
        Config.Behavior.AttackInterval = 1.0f;
        Config.Behavior.RetryInterval = 1.0f;
        Config.Behavior.WarningInterval = 0.2f;
        Config.Behavior.MaxCandidates = 2;
        Config.InitialHealth = 10.0f;
        Config.MaxAcceptedDamage = 10.0f;
        Config.CollisionRadius = 10.0f;
        Config.WeaponFireInterval = 1.0f;
        Config.ReloadDuration = 1.0f;
        Config.Capacity = 2;
        Config.InitialAmmo = 2;
        Config.HitscanRange = 200.0f;
        Config.HitscanDamage = 3.0f;
        Config.HitscanChannel = ECC_Visibility;
        Config.IncomingDamageChannel = ECC_Visibility;
        Config.MaxShotTransactions = 2;
        Config.bApprovedTracePolicy = true;
        Config.bApprovedNoMitigation = true;
        return Config;
    }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardActorTest, "Proxima.AI.Guard.NativeActor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardActorTest::RunTest(const FString& Parameters)
{
    FGuardActorTestWorld TestWorld;
    if (!TestWorld.Initialize())
    {
        AddError(TEXT("Could not initialize test world"));
        return false;
    }
    AProximaGameState* Raid = TestWorld.World->GetGameState<AProximaGameState>();
    AProximaGameMode* GameMode = TestWorld.World->GetAuthGameMode<AProximaGameMode>();
    AProximaGuardActor* Guard = TestWorld.World->SpawnActor<AProximaGuardActor>();
    AProximaCharacter* Player = TestWorld.World->SpawnActor<AProximaCharacter>();
    APlayerController* Controller = TestWorld.World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Raid state exists"), Raid) || !TestNotNull(TEXT("Game mode exists"), GameMode) ||
        !TestNotNull(TEXT("Native guard exists"), Guard) || !TestNotNull(TEXT("Player exists"), Player) ||
        !TestNotNull(TEXT("Controller exists"), Controller))
    {
        return false;
    }
    FGuid RaidId;
    if (!TestTrue(TEXT("Raid has a canonical identity"), Raid->RaidInstanceId.TryToGuid(RaidId)))
    {
        return false;
    }
    FProximaGuardActorConfig Config = MakeTestConfig(RaidId);
    TestFalse(TEXT("Default config fails closed"), FProximaGuardActorConfig().IsValid());
    TestFalse(TEXT("Missing server policies fail closed"), Guard->ConfigureGuard(Config, FProximaGuardActorPolicies()));
    TestFalse(TEXT("Guard remains unconfigured"), Guard->IsGuardConfigured());
    FProximaGuardActorConfig WrongRaid = Config;
    WrongRaid.RaidId = FGuid::NewGuid();
    bool bParticipantsEligible = true;
    FProximaGuardActorPolicies Policies;
    Policies.Participant = FProximaGuardParticipantCheck::CreateLambda([&](const AActor* Actor)
    {
        return bParticipantsEligible && (Actor == Guard || Actor == Player);
    });
    Policies.WeaponEligibility = FProximaWeaponEligibilityCheck::CreateLambda(
        [Guard](const AActor* Actor) { return Actor == Guard; });
    Policies.Shot = FProximaHitscanShotValidator::CreateLambda(
        [Guard](const FProximaAcceptedShot& Shot) { return Shot.Attacker == Guard; });
    Policies.Target = FProximaHitscanTargetValidator::CreateLambda(
        [Player](const FProximaAcceptedShot&, const AActor* Target) { return Target == Player; });
    TestFalse(TEXT("Wrong raid identity fails closed"), Guard->ConfigureGuard(WrongRaid, Policies));
    TestTrue(TEXT("Explicit policies configure guard"), Guard->ConfigureGuard(Config, Policies));
    TestFalse(TEXT("A configured guard cannot be reconfigured"), Guard->ConfigureGuard(Config, Policies));

    Controller->InitPlayerState();
    if (!TestNotNull(TEXT("Player state exists"), Controller->GetPlayerState<APlayerState>()))
    {
        return false;
    }
    Controller->GetPlayerState<APlayerState>()->SetPlayerId(1);
    Controller->Possess(Player);
    FProximaParticipantId ParticipantId;
    ParticipantId.Value = TEXT("GuardTestParticipant");
    TestTrue(TEXT("Player joins raid"), Player->BindRaidParticipantIdentity(ParticipantId));
    Player->SetActorLocation(FVector(100, 0, 0));
    Player->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    UProximaHealthComponent* PlayerHealth = Player->GetHealthComponent();
    FFloatProperty* DamageLimit = FindFProperty<FFloatProperty>(UProximaHealthComponent::StaticClass(), TEXT("MaxAcceptedDamage"));
    if (!TestNotNull(TEXT("Player damage limit exists"), DamageLimit))
    {
        return false;
    }
    DamageLimit->SetPropertyValue_InContainer(PlayerHealth, 10.0f);
    TestTrue(TEXT("Player health initialized"), PlayerHealth->InitializeHealth(10.0f));
    TestTrue(TEXT("Raid activated"), GameMode->ActivateRaid());

    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Only target receives a warning before firing"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Warning precedes damage"), PlayerHealth->GetHealth(), 10.0f);

    AActor* Occluder = TestWorld.World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Visibility blocker spawned"), Occluder))
    {
        return false;
    }
    UBoxComponent* OccluderCollision = NewObject<UBoxComponent>(Occluder, TEXT("GuardSightOccluder"));
    if (!TestNotNull(TEXT("Visibility blocker collision created"), OccluderCollision))
    {
        return false;
    }
    Occluder->SetRootComponent(OccluderCollision);
    OccluderCollision->SetBoxExtent(FVector(10.0f, 100.0f, 100.0f));
    OccluderCollision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    OccluderCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    OccluderCollision->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    OccluderCollision->RegisterComponent();
    Occluder->SetActorLocation(FVector(50.0f, 0.0f, 0.0f));
    TestWorld.World->Tick(LEVELTICK_All, 0.11f);
    TestFalse(TEXT("Occlusion clears awareness on the next sensing sample"),
        Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Occlusion prevents the guard from applying damage"), PlayerHealth->GetHealth(), 10.0f);
    Occluder->Destroy();

    TestWorld.World->Tick(LEVELTICK_All, 0.11f);
    TestTrue(TEXT("Visible target is reacquired after cover is removed"),
        Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestEqual(TEXT("Reacquisition restarts warning before damage"), PlayerHealth->GetHealth(), 10.0f);

    bParticipantsEligible = false;
    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Ineligibility clears warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    bParticipantsEligible = true;
    Guard->GetGuardComponent()->TickComponent(0.0f, LEVELTICK_All, nullptr);
    TestTrue(TEXT("Reacquisition restores warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestWorld.World->Tick(LEVELTICK_All, 0.3f);
    TestEqual(TEXT("Server hitscan applies configured damage after warning"), PlayerHealth->GetHealth(), 7.0f);

    TestTrue(TEXT("Lethal server damage accepted"),
        Guard->GetGuardHealthComponent()->ApplyDamageTransaction(FGuid::NewGuid(), Player, 10.0f));
    TestFalse(TEXT("Guard death clears target warning"), Player->GetThreatWarningComponent()->IsThreatWarningActive());
    TestFalse(TEXT("Guard death disables configured actor"), Guard->IsGuardConfigured());
    return true;
}

#endif

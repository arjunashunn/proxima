#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardComponent.h"
#include "AI/ProximaGuardDecision.h"
#include "Combat/ProximaHealthComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"
#include "Player/ProximaCharacter.h"
#include "Player/ProximaThreatSources.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "Raid/ProximaGameMode.h"
#include "Raid/ProximaGameState.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/UnrealType.h"
#include "Weapons/ProximaWeaponComponent.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardConfigTest, "Proxima.AI.Guard.Configuration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardConfigTest::RunTest(const FString& Parameters)
{
    using namespace ProximaGuardDecision;
    TestFalse(TEXT("Unconfigured guard fails closed"), IsConfigurationValid(0, 0, 0, 0, 0, 0, 0));
    TestTrue(TEXT("Explicit positive settings are valid"), IsConfigurationValid(100, 50, 1, 1, 1, 1, 2));
    TestFalse(TEXT("Attack range cannot exceed sight"), IsConfigurationValid(100, 101, 1, 1, 1, 1, 2));
    TestFalse(TEXT("A warning is required"), IsConfigurationValid(100, 50, 1, 1, 1, 0, 2));
    TestFalse(TEXT("Candidate cap is bounded"), IsConfigurationValid(100, 50, 1, 1, 1, 1, MaxSupportedCandidates + 1));
    TestFalse(TEXT("Non-finite settings fail closed"), IsConfigurationValid(
        std::numeric_limits<float>::quiet_NaN(), 50, 1, 1, 1, 1, 2));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardDecisionTest, "Proxima.AI.Guard.RangeAndOrdering",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardDecisionTest::RunTest(const FString& Parameters)
{
    using namespace ProximaGuardDecision;
    const FVector Origin(0, 0, 0);
    const FVector Boundary(100, 0, 0);
    TestTrue(TEXT("Range includes boundary"), IsWithinRange(Origin, Boundary, 100));
    TestFalse(TEXT("Outside range is rejected"), IsWithinRange(Origin, Boundary, 99));
    TestFalse(TEXT("Non-finite range is rejected"), IsWithinRange(Origin, Boundary, std::numeric_limits<float>::infinity()));
    TestFalse(TEXT("Warning blocks an attack"), CanRequestAttack(4, 5, 0, Origin, Boundary, 100));
    TestFalse(TEXT("Attempt cadence blocks an attack"), CanRequestAttack(5, 5, 6, Origin, Boundary, 100));
    TestTrue(TEXT("Attack may be requested after both deadlines"), CanRequestAttack(6, 5, 6, Origin, Boundary, 100));
    TestTrue(TEXT("Player ID determines ordering"), ComesBefore(1, TEXT("Z"), 2, TEXT("A")));
    TestTrue(TEXT("Path breaks ID ties"), ComesBefore(1, TEXT("A"), 1, TEXT("B")));
    TestFalse(TEXT("Ordering is independent of enumeration order"), ComesBefore(2, TEXT("A"), 1, TEXT("Z")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardCivilianAlertDecisionTest, "Proxima.AI.Guard.CivilianAlertPriority",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardCivilianAlertDecisionTest::RunTest(const FString& Parameters)
{
    using namespace ProximaGuardDecision;
    const AActor* Culprit = GetDefault<AActor>();
    const AActor* Other = GetDefault<APawn>();
    TestTrue(TEXT("Alert identifies the responsible participant before expiry"),
        IsAlertPriority(Culprit, Culprit, 19.0, 20.0));
    TestFalse(TEXT("Alert does not prioritize an unrelated participant"),
        IsAlertPriority(Other, Culprit, 19.0, 20.0));
    TestFalse(TEXT("Alert expires at its deadline"), IsAlertPriority(Culprit, Culprit, 20.0, 20.0));
    TestTrue(TEXT("Responsible participant sorts ahead of lower player IDs"),
        CandidateComesBefore(true, 10, TEXT("B"), false, 1, TEXT("A")));
    TestFalse(TEXT("Unrelated participant cannot displace alerted participant"),
        CandidateComesBefore(false, 1, TEXT("A"), true, 10, TEXT("B")));
    TestTrue(TEXT("Equal alert status retains deterministic player ordering"),
        CandidateComesBefore(false, 1, TEXT("A"), false, 10, TEXT("B")));
    TestEqual(TEXT("Alerted culprit receives a shorter warning"), WarningDelay(2.0f, true), 1.0);
    TestEqual(TEXT("Normal warning is unchanged"), WarningDelay(2.0f, false), 2.0);
    TSet<FGuid> Processed;
    const FGuid EventId = FGuid::NewGuid();
    TestTrue(TEXT("A new civilian death can alert once"), TryRememberCivilianAlert(Processed, EventId));
    TestFalse(TEXT("Replayed death cannot extend alert"), TryRememberCivilianAlert(Processed, EventId));
    TestFalse(TEXT("Invalid event identity is rejected"), TryRememberCivilianAlert(Processed, FGuid()));
    while (Processed.Num() < MaxRememberedCivilianAlerts) Processed.Add(FGuid::NewGuid());
    TestFalse(TEXT("Full alert history fails closed"), TryRememberCivilianAlert(Processed, FGuid::NewGuid()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardActionCorrelationTest, "Proxima.AI.Guard.ActionCorrelation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardActionCorrelationTest::RunTest(const FString& Parameters)
{
    const FGuid PendingRequest = FGuid::NewGuid();
    TestTrue(TEXT("The current request may resolve"), ProximaGuardDecision::IsCurrentActionResolution(
        PendingRequest, PendingRequest));
    TestFalse(TEXT("An older request cannot resolve the current action"), ProximaGuardDecision::IsCurrentActionResolution(
        PendingRequest, FGuid::NewGuid()));
    TestFalse(TEXT("An invalid pending request cannot resolve"), ProximaGuardDecision::IsCurrentActionResolution(
        FGuid(), PendingRequest));
    TestFalse(TEXT("An invalid resolution cannot resolve"), ProximaGuardDecision::IsCurrentActionResolution(
        PendingRequest, FGuid()));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardWarningReplicationTest, "Proxima.AI.Guard.WarningReplication",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardWarningReplicationTest::RunTest(const FString& Parameters)
{
    const UProximaGuardComponent* Guard = GetDefault<UProximaGuardComponent>();
    TestFalse(TEXT("Guard component does not publish awareness"), Guard->GetIsReplicated());
    const UProximaThreatWarningComponent* WarningComponent = GetDefault<UProximaThreatWarningComponent>();
    TestTrue(TEXT("Player warning component enables replication"), WarningComponent->GetIsReplicated());
    TestFalse(TEXT("Warning starts inactive"), WarningComponent->IsThreatWarningActive());

    const FBoolProperty* Warning = FindFProperty<FBoolProperty>(UProximaThreatWarningComponent::StaticClass(), TEXT("bThreatWarningActive"));
    if (!TestNotNull(TEXT("Warning is a reflected boolean"), Warning))
    {
        return false;
    }
    TestTrue(TEXT("Warning replicates"), Warning->HasAnyPropertyFlags(CPF_Net));
    TestTrue(TEXT("Warning has replication notification"), Warning->HasAnyPropertyFlags(CPF_RepNotify));
    TestTrue(TEXT("Warning notification is wired"), Warning->RepNotifyFunc == FName(TEXT("OnRep_ThreatWarning")));

    UProximaThreatWarningComponent::StaticClass()->SetUpRuntimeReplicationData();
    TArray<FLifetimeProperty> LifetimeProperties;
    WarningComponent->GetLifetimeReplicatedProps(LifetimeProperties);
    bool bOwnerOnly = false;
    for (const FLifetimeProperty& Property : LifetimeProperties)
    {
        if (Property.RepIndex == Warning->RepIndex && Property.Condition == COND_OwnerOnly)
        {
            bOwnerOnly = true;
        }
    }
    TestTrue(TEXT("Warning is restricted to the owning connection"), bOwnerOnly);

    int32 GuardReplicatedPropertyCount = 0;
    for (TFieldIterator<FProperty> It(UProximaGuardComponent::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
    {
        if (It->HasAnyPropertyFlags(CPF_Net))
        {
            ++GuardReplicatedPropertyCount;
        }
    }
    TestEqual(TEXT("No guard awareness is guard-replicated"), GuardReplicatedPropertyCount, 0);
    int32 PlayerReplicatedPropertyCount = 0;
    for (TFieldIterator<FProperty> It(UProximaThreatWarningComponent::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
    {
        if (It->HasAnyPropertyFlags(CPF_Net))
        {
            ++PlayerReplicatedPropertyCount;
        }
    }
    TestEqual(TEXT("Only the anonymous warning is player-replicated"), PlayerReplicatedPropertyCount, 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaThreatSourcesTest, "Proxima.AI.Guard.OverlappingWarnings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaThreatSourcesTest::RunTest(const FString& Parameters)
{
    UObject* First = NewObject<UProximaGuardComponent>();
    UObject* Second = NewObject<UProximaGuardComponent>();
    FProximaThreatSources Sources;
    Sources.Add(First);
    Sources.Add(First);
    Sources.Add(Second);
    Sources.Remove(First);
    TestFalse(TEXT("Another source keeps the warning active"), Sources.IsEmpty());
    TestTrue(TEXT("The remaining source is retained"), Sources.Contains(Second));
    TestFalse(TEXT("Duplicate registration does not keep a removed source"), Sources.Contains(First));
    Sources.Remove(Second);
    TestTrue(TEXT("The last source clears the warning"), Sources.IsEmpty());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaGuardUnavailableWeaponTest,
    "Proxima.AI.Guard.UnavailableWeaponClearsThreat",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaGuardUnavailableWeaponTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaGuardUnavailableWeaponWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("World exists"), World)) return false;
    World->SetGameInstance(NewObject<UGameInstance>(GetTransientPackage()));
    World->GetWorldSettings()->DefaultGameMode = AProximaGameMode::StaticClass();
    World->SetGameMode(FURL());
    World->InitializeActorsForPlay(FURL());
    World->BeginPlay();
    AProximaGameState* Raid = World->GetGameState<AProximaGameState>();
    AActor* GuardOwner = World->SpawnActor<AActor>();
    AProximaCharacter* Player = World->SpawnActor<AProximaCharacter>(FVector(200, 0, 0), FRotator::ZeroRotator);
    APlayerController* Controller = World->SpawnActor<APlayerController>();
    if (!TestNotNull(TEXT("Raid exists"), Raid) || !TestNotNull(TEXT("Guard exists"), GuardOwner) ||
        !TestNotNull(TEXT("Player exists"), Player) || !TestNotNull(TEXT("Controller exists"), Controller))
    {
        World->DestroyWorld(false);
        return false;
    }
    // Isolate guard behavior without bypassing the real raid activation gate.
    Raid->RaidPhase = EProximaRaidPhase::Active;
    Controller->InitPlayerState();
    Player->SetReplicates(true);
    Controller->Possess(Player);
    if (!TestNotNull(TEXT("Controller has player state"), Controller->GetPlayerState<APlayerState>()) ||
        !TestTrue(TEXT("Controller possesses the player"), Controller->GetPawn() == Player))
    {
        World->DestroyWorld(false);
        return false;
    }
    UProximaHealthComponent* GuardHealth = NewObject<UProximaHealthComponent>(GuardOwner);
    UProximaWeaponComponent* Weapon = NewObject<UProximaWeaponComponent>(GuardOwner);
    UProximaGuardComponent* Guard = NewObject<UProximaGuardComponent>(GuardOwner);
    GuardOwner->AddInstanceComponent(GuardHealth);
    GuardOwner->AddInstanceComponent(Weapon);
    GuardOwner->AddInstanceComponent(Guard);
    GuardHealth->RegisterComponent();
    Weapon->RegisterComponent();
    Guard->RegisterComponent();
    Guard->Deactivate();
    TestTrue(TEXT("Guard health is initialized"), GuardHealth->InitializeHealth(10));
    TestTrue(TEXT("Player health is initialized"), Player->GetHealthComponent()->InitializeHealth(10));
    FProximaGuardBehaviorConfig Config;
    Config.SightRange = 500;
    Config.AttackRange = 300;
    Config.SenseInterval = Config.AttackInterval = Config.RetryInterval = Config.WarningInterval = 1;
    Config.MaxCandidates = 2;
    TestTrue(TEXT("Guard has an explicit perception configuration"), Guard->ConfigureBehavior(Config));
    Guard->SetParticipantValidator(FProximaGuardParticipantCheck::CreateLambda(
        [GuardOwner, Player](const AActor* Actor) { return Actor == GuardOwner || Actor == Player; }));
    Guard->Activate();
    UProximaThreatWarningComponent* Warning = Player->GetThreatWarningComponent();
    if (!TestNotNull(TEXT("Player warning exists"), Warning))
    {
        World->DestroyWorld(false);
        return false;
    }
    TestTrue(TEXT("Registered player warning activates automatically"), Warning->IsActive());
    TestTrue(TEXT("A prior observed threat can be registered"), Warning->AddThreatSource(Guard));
    Guard->ObservedTarget = Player;
    Guard->ObservedWarning = Warning;
    Guard->State = EProximaGuardState::Engage;
    Guard->WarningUntil = World->GetTimeSeconds() + 1;
    Guard->TickComponent(0, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Unavailable weapon clears an existing player warning"), Warning->IsThreatWarningActive());
    TestTrue(TEXT("Guard becomes inactive while weapon authority is unavailable"),
        Guard->GetGuardState() == EProximaGuardState::Inactive);
    Guard->TickComponent(0, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Unavailable weapon cannot reacquire and warn"), Warning->IsThreatWarningActive());
    World->DestroyWorld(false);
    return true;
}

#endif

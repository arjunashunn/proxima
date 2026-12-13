#if WITH_DEV_AUTOMATION_TESTS

#include "Combat/ProximaHealthComponent.h"
#include "Combat/ProximaHealthTestObserver.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Tests/ProximaAutomationWorld.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaHealthPolicyReentrancyTest,
    "Proxima.Combat.Health.PolicyAndReentrancy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaHealthPolicyReentrancyTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaHealthPolicyTestWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world"), World)) return false;

    AActor* Target = World->SpawnActor<AActor>();
    AActor* FirstSource = World->SpawnActor<AActor>();
    AActor* SecondSource = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Target"), Target) || !TestNotNull(TEXT("First source"), FirstSource) ||
        !TestNotNull(TEXT("Second source"), SecondSource))
    {
        World->DestroyWorld(false);
        return false;
    }

    UProximaHealthComponent* Health = NewObject<UProximaHealthComponent>(Target);
    Target->AddInstanceComponent(Health);
    Health->RegisterComponent();
    int32 LethalCommits = 0;
    FProximaDamageResult CommittedLethal;
    TestTrue(TEXT("Lethal commit hook installed before health initialization"),
        Health->BindLethalDamageCommitOnServer(FProximaLethalDamageCommit::CreateLambda(
            [&](const FProximaDamageResult& Result) { ++LethalCommits; CommittedLethal = Result; })));
    TStrongObjectPtr<UProximaHealthTestObserver> Observer(NewObject<UProximaHealthTestObserver>());
    Health->OnHealthChanged.AddDynamic(Observer.Get(), &UProximaHealthTestObserver::HandleHealthChanged);
    Health->OnEliminated.AddDynamic(Observer.Get(), &UProximaHealthTestObserver::HandleEliminated);
    Health->OnDamageTransactionApplied.AddDynamic(Observer.Get(), &UProximaHealthTestObserver::HandleDamageApplied);
    const float Nan = std::numeric_limits<float>::quiet_NaN();
    const float Infinity = std::numeric_limits<float>::infinity();
    TestFalse(TEXT("Reject zero health"), Health->InitializeHealthFromPolicyOnServer(0.0f, 100.0f, 100.0f));
    TestFalse(TEXT("Reject initial health above maximum"), Health->InitializeHealthFromPolicyOnServer(101.0f, 100.0f, 100.0f));
    TestFalse(TEXT("Reject nonfinite maximum"), Health->InitializeHealthFromPolicyOnServer(100.0f, Infinity, 100.0f));
    TestFalse(TEXT("Reject nonfinite initial health"), Health->InitializeHealthFromPolicyOnServer(Nan, 100.0f, 100.0f));
    TestFalse(TEXT("Reject zero damage limit"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 0.0f));
    TestFalse(TEXT("Reject nonfinite damage limit"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, Nan));
    TestFalse(TEXT("Invalid policies do not initialize"), Health->HasAuthoritativeHealthPolicy());
    TestEqual(TEXT("Invalid policies leave health unchanged"), Health->GetHealth(), 0.0f);
    TestEqual(TEXT("Invalid policies leave max unchanged"), Health->GetMaxHealth(), 0.0f);

    const FGuid InitNestedId = FGuid::NewGuid();
    bool bInitNestedAccepted = true;
    Observer->HealthCallback = [&](float)
    {
        bInitNestedAccepted = Health->ApplyDamageTransaction(InitNestedId, FirstSource, 1.0f);
    };
    TestTrue(TEXT("Approved policy initializes"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f));
    TestFalse(TEXT("Damage cannot interleave with initialization callback"), bInitNestedAccepted);
    TestTrue(TEXT("Policy is installed"), Health->HasAuthoritativeHealthPolicy());
    TestEqual(TEXT("Maximum installed"), Health->GetMaxHealth(), 100.0f);
    TestFalse(TEXT("Policy cannot be reapplied"), Health->InitializeHealthFromPolicyOnServer(100.0f, 100.0f, 100.0f));
    TestFalse(TEXT("Legacy initializer cannot reset health"), Health->InitializeHealth(100.0f));
    Observer->HealthCallback = nullptr;
    TestTrue(TEXT("Rejected nested initialization damage can be retried"),
        Health->ApplyDamageTransaction(InitNestedId, FirstSource, 1.0f));
    TestFalse(TEXT("Damage above policy cap rejected"),
        Health->ApplyDamageTransaction(FGuid::NewGuid(), FirstSource, 101.0f));

    FProximaDamageContext FirstContext;
    FirstContext.WeaponInstanceId = FGuid::NewGuid();
    FirstContext.WeaponDefinitionId = TEXT("FirstWeapon");
    FirstContext.FinalDamageSource = TEXT("FirstShot");
    FProximaDamageContext SecondContext;
    SecondContext.WeaponInstanceId = FGuid::NewGuid();
    SecondContext.WeaponDefinitionId = TEXT("SecondWeapon");
    SecondContext.FinalDamageSource = TEXT("SecondShot");
    const FGuid FirstId = FGuid::NewGuid();
    const FGuid SecondId = FGuid::NewGuid();
    bool bNestedAccepted = true;
    bool bDamageCallbackNestedAccepted = true;
    bool bExactReplayAccepted = false;
    bool bConflictingReplayAccepted = true;
    bool bCommitPrecededLethalHealthCallback = false;
    FProximaDamageResult CapturedDuringCallback;
    int32 Eliminations = 0;
    int32 PublishedDamageCount = 0;
    FProximaDamageResult PublishedDamage;
    AActor* EliminationSource = nullptr;
    Observer->EliminationCallback = [&](AActor* Source) { ++Eliminations; EliminationSource = Source; };
    Observer->DamageCallback = [&](const FProximaDamageResult& Result)
    {
        ++PublishedDamageCount;
        PublishedDamage = Result;
        if (Result.TransactionId == FirstId)
        {
            bDamageCallbackNestedAccepted = Health->ApplyDamageTransaction(SecondId, SecondSource, 60.0f, SecondContext);
        }
    };
    Observer->HealthCallback = [&](float NewHealth)
    {
        if (NewHealth == 0.0f) bCommitPrecededLethalHealthCallback = LethalCommits == 1;
        if (NewHealth != 60.0f) return;
        CapturedDuringCallback = Health->GetLastAppliedDamageResult();
        bNestedAccepted = Health->ApplyDamageTransaction(SecondId, SecondSource, 60.0f, SecondContext);
        bExactReplayAccepted = Health->ApplyDamageTransaction(FirstId, FirstSource, 39.0f, FirstContext);
        bConflictingReplayAccepted = Health->ApplyDamageTransaction(FirstId, SecondSource, 39.0f, FirstContext);
    };
    TestTrue(TEXT("First damage accepted"), Health->ApplyDamageTransaction(FirstId, FirstSource, 39.0f, FirstContext));
    TestFalse(TEXT("Distinct nested damage is rejected"), bNestedAccepted);
    TestFalse(TEXT("Damage delegate cannot interleave another transaction"), bDamageCallbackNestedAccepted);
    TestTrue(TEXT("Exact nested replay is idempotent"), bExactReplayAccepted);
    TestFalse(TEXT("Conflicting nested replay is rejected"), bConflictingReplayAccepted);
    TestTrue(TEXT("Callback observes first transaction"), CapturedDuringCallback.TransactionId == FirstId);
    TestTrue(TEXT("Callback observes first source"), CapturedDuringCallback.DamageSource == FirstSource);
    TestTrue(TEXT("Callback observes first context"), CapturedDuringCallback.DamageContext.WeaponInstanceId == FirstContext.WeaponInstanceId);
    TestEqual(TEXT("Callback observes captured resulting health"), CapturedDuringCallback.ResultingHealth, 60.0f);
    TestFalse(TEXT("First hit was not lethal"), CapturedDuringCallback.bEliminated);
    TestTrue(TEXT("Damage delegate publishes the first transaction"), PublishedDamage.TransactionId == FirstId);
    TestEqual(TEXT("Damage delegate fires once for first transaction"), PublishedDamageCount, 1);
    TestEqual(TEXT("No elimination from nested attempt"), Eliminations, 0);

    TestTrue(TEXT("Nested transaction can be retried"), Health->ApplyDamageTransaction(SecondId, SecondSource, 60.0f, SecondContext));
    const FProximaDamageResult Death = Health->GetLastAppliedDamageResult();
    TestTrue(TEXT("Lethal result retains transaction"), Death.TransactionId == SecondId);
    TestTrue(TEXT("Lethal result retains source"), Death.DamageSource == SecondSource);
    TestTrue(TEXT("Lethal result retains context"), Death.DamageContext.WeaponInstanceId == SecondContext.WeaponInstanceId);
    TestEqual(TEXT("Lethal result captures previous health"), Death.PreviousHealth, 60.0f);
    TestEqual(TEXT("Lethal result captures zero health"), Death.ResultingHealth, 0.0f);
    TestTrue(TEXT("Lethal result marked eliminated"), Death.bEliminated);
    TestTrue(TEXT("Lethal commit precedes external health callbacks"), bCommitPrecededLethalHealthCallback);
    TestTrue(TEXT("Lethal commit carries exact transaction and source"), CommittedLethal.TransactionId == SecondId &&
        CommittedLethal.DamageSource == SecondSource && CommittedLethal.DamageContext.WeaponInstanceId == SecondContext.WeaponInstanceId);
    TestTrue(TEXT("Damage delegate publishes lethal attribution"), PublishedDamage.TransactionId == SecondId &&
        PublishedDamage.DamageSource == SecondSource && PublishedDamage.bEliminated);
    TestEqual(TEXT("Damage delegate fires once per committed transaction"), PublishedDamageCount, 2);
    TestEqual(TEXT("One elimination emitted"), Eliminations, 1);
    TestTrue(TEXT("Elimination delegate retains source"), EliminationSource == SecondSource);
    TestTrue(TEXT("Lethal transaction replay accepted"), Health->ApplyDamageTransaction(SecondId, SecondSource, 60.0f, SecondContext));
    TestFalse(TEXT("New damage after death rejected"), Health->ApplyDamageTransaction(FGuid::NewGuid(), FirstSource, 1.0f));
    TestEqual(TEXT("No duplicate elimination"), Eliminations, 1);
    TestEqual(TEXT("Replay does not repeat lethal commit"), LethalCommits, 1);
    TestEqual(TEXT("Replays do not republish damage"), PublishedDamageCount, 2);
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProximaLethalCommitBeforeActorLossTest,
    "Proxima.Combat.Health.LethalCommitBeforeActorLoss",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FProximaLethalCommitBeforeActorLossTest::RunTest(const FString& Parameters)
{
    UWorld* World = ProximaAutomation::CreateTestWorld(TEXT("ProximaLethalActorLossWorld"),
        UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false));
    if (!TestNotNull(TEXT("Test world"), World)) return false;
    AActor* Victim = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Victim"), Victim))
    {
        World->DestroyWorld(false);
        return false;
    }
    UProximaHealthComponent* Health = NewObject<UProximaHealthComponent>(Victim);
    Victim->AddInstanceComponent(Health);
    Health->RegisterComponent();
    TStrongObjectPtr<UProximaHealthTestObserver> Observer(NewObject<UProximaHealthTestObserver>());
    Health->OnHealthChanged.AddDynamic(Observer.Get(), &UProximaHealthTestObserver::HandleHealthChanged);
    const FGuid DeathId = FGuid::NewGuid();
    FGuid CommittedId;
    bool bHealthCallbackRan = false;
    TestTrue(TEXT("Lethal callback installed"),
        Health->BindLethalDamageCommitOnServer(FProximaLethalDamageCommit::CreateLambda(
            [&](const FProximaDamageResult& Result) { CommittedId = Result.TransactionId; })));
    TestTrue(TEXT("Health initialized"), Health->InitializeHealthFromPolicyOnServer(10.0f, 10.0f, 10.0f));
    Observer->HealthCallback = [&](float NewHealth)
    {
        if (NewHealth == 0.0f)
        {
            bHealthCallbackRan = true;
            Victim->Destroy();
        }
    };
    TestTrue(TEXT("Lethal damage accepted"), Health->ApplyDamageTransaction(DeathId, nullptr, 10.0f));
    TestTrue(TEXT("Destructive health observer ran"), bHealthCallbackRan);
    TestTrue(TEXT("Exact lethal transaction committed before actor loss"), CommittedId == DeathId);
    World->DestroyWorld(false);
    return true;
}

#endif

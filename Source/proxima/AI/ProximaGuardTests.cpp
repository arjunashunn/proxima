#if WITH_DEV_AUTOMATION_TESTS

#include "AI/ProximaGuardComponent.h"
#include "AI/ProximaGuardDecision.h"
#include "Misc/AutomationTest.h"
#include "Net/UnrealNetwork.h"
#include "Player/ProximaThreatSources.h"
#include "Player/ProximaThreatWarningComponent.h"
#include "UObject/UnrealType.h"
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
    UObject* First = NewObject<UObject>();
    UObject* Second = NewObject<UObject>();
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

#endif
